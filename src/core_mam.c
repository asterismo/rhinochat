/*
 * RhinoChat - core_mam.c: archivo de mensajes del servidor (XEP-0313).
 *
 * Las copias (XEP-0280) sólo traen lo que pasa mientras RhinoChat está
 * conectado. Lo que llegó estando desconectado, o lo que se habló desde el
 * celular, queda en el archivo del servidor: al conectar se le pide todo lo
 * que hay desde el último mensaje que tenemos (o de los últimos 30 días la
 * primera vez), de a páginas de 100, en orden. Cada mensaje pasa por el
 * mismo camino que uno recibido en vivo (OMEMO incluido); los que ya están
 * en el historial se saltean antes de descifrar.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include "core_priv.h"

#define MAM_PAGE 100
#define MAM_MAX_PAGES 50          /* hasta 5000 mensajes por conexión */
#define MAM_FIRST_DAYS 30

static struct {
    char *qid;          /* queryid de la consulta en curso */
    char *start;        /* fecha desde (ISO 8601) */
    int pages;
    int count;
    gboolean active;
    /* consulta aparte: mensajes anteriores de una conversación, o lo que
       falta de una sala al entrar (una a la vez; las salas hacen cola) */
    char *xqid, *xpeer, *xstart;
    int xkind, xpages, xcount;
    gboolean xroom, xactive;
    GQueue *rooms;      /* salas esperando su puesta al día */
    int delivering;     /* CORE_ARCH_* del mensaje que se entrega ahora */
} M;

void mam_register_state(void) { core_state_slot(&M, sizeof M); }

gboolean mam_active(void)
{
    return M.active;
}

int mam_delivery(void) { return M.delivering; }
int core_mam_delivery(void) { return M.delivering; }

static void mam_query(const char *after);

static void mam_finish(gboolean ok)
{
    M.active = FALSE;
    g_clear_pointer(&M.qid, g_free);
    g_clear_pointer(&M.start, g_free);
    if (C.cb.mam_done)
        C.cb.mam_done(ok, M.count);
}

static int mam_reply(xmpp_stanza_t *reply, gpointer data)
{
    const char *type = xmpp_stanza_get_type(reply);
    xmpp_stanza_t *fin, *set, *last;
    const char *complete;
    char *last_id = NULL;
    (void)data;
    if (!M.active)
        return 0;
    if (!type || strcmp(type, "result")) {
        /* el servidor no tiene archivo, o no para esta cuenta */
        mam_finish(FALSE);
        return 0;
    }
    fin = xmpp_stanza_get_child_by_name_and_ns(reply, "fin", NS_MAM);
    complete = fin ? xmpp_stanza_get_attribute(fin, "complete") : NULL;
    set = fin ? xmpp_stanza_get_child_by_name_and_ns(fin, "set", NS_RSM) : NULL;
    last = set ? xmpp_stanza_get_child_by_name(set, "last") : NULL;
    if (last)
        last_id = xmpp_stanza_get_text(last);
    if ((complete && (!strcmp(complete, "true") || !strcmp(complete, "1"))) ||
        !last_id || ++M.pages >= MAM_MAX_PAGES) {
        if (last_id)
            xmpp_free(C.ctx, last_id);
        mam_finish(TRUE);
        return 0;
    }
    mam_query(last_id);
    xmpp_free(C.ctx, last_id);
    return 0;
}

static xmpp_stanza_t *field(const char *var, const char *value, const char *type)
{
    xmpp_stanza_t *f = el("field", NULL);
    xmpp_stanza_set_attribute(f, "var", var);
    if (type)
        xmpp_stanza_set_attribute(f, "type", type);
    add_text_child(f, "value", value);
    return f;
}

static void mam_query(const char *after)
{
    xmpp_stanza_t *iq, *q, *x, *set;
    char *id = new_id(), max[8];
    g_free(M.qid);
    M.qid = new_id();
    iq = xmpp_iq_new(C.ctx, "set", id);
    q = el("query", NS_MAM);
    xmpp_stanza_set_attribute(q, "queryid", M.qid);
    x = el("x", NS_XDATA);
    xmpp_stanza_set_type(x, "submit");
    add_child_release(x, field("FORM_TYPE", NS_MAM, "hidden"));
    add_child_release(x, field("start", M.start, NULL));
    add_child_release(q, x);
    set = el("set", NS_RSM);
    g_snprintf(max, sizeof max, "%d", MAM_PAGE);
    add_text_child(set, "max", max);
    if (after)
        add_text_child(set, "after", after);
    add_child_release(q, set);
    add_child_release(iq, q);
    send_iq(iq, mam_reply, NULL, NULL);
    g_free(id);
}

void mam_on_connected(void)
{
    gint64 since = 0, now = g_get_real_time() / G_USEC_PER_SEC;
    GDateTime *dt;
    if (M.active || C.state != CORE_CONNECTED)
        return;
    if (C.cb.mam_since)
        since = C.cb.mam_since();
    /* con un poco de solapamiento: lo repetido se descarta */
    since = since > 0 ? since - 300 : now - MAM_FIRST_DAYS * 86400;
    since = MAX(since, now - 365 * 86400);
    dt = g_date_time_new_from_unix_utc(since);
    g_free(M.start);
    M.start = g_date_time_format(dt, "%Y-%m-%dT%H:%M:%SZ");
    g_date_time_unref(dt);
    M.pages = 0;
    M.count = 0;
    M.active = TRUE;
    mam_query(NULL);
}

static void x_finish(void);

void mam_on_disconnected(void)
{
    if (M.active)
        mam_finish(FALSE);
    if (M.xactive)
        x_finish();
    if (M.rooms) {
        g_queue_free_full(M.rooms, g_free);
        M.rooms = NULL;
    }
}

/* ------------------------------------------------------------------ */
/* consultas aparte: anteriores (hacia atrás) y salas (hacia adelante)  */

#define X_ROOM_PAGES 10           /* hasta 1000 mensajes por sala */

static void x_next_room(void);
static void x_query(const char *after);

static char *iso_time(gint64 t)
{
    GDateTime *dt = g_date_time_new_from_unix_utc(t);
    char *s = g_date_time_format(dt, "%Y-%m-%dT%H:%M:%SZ");
    g_date_time_unref(dt);
    return s;
}

static void x_finish(void)
{
    char *peer = M.xpeer;
    int kind = M.xkind, count = M.xcount;
    M.xactive = FALSE;
    M.xpeer = NULL;
    g_clear_pointer(&M.xqid, g_free);
    g_clear_pointer(&M.xstart, g_free);
    if (C.cb.archive_done && peer)
        C.cb.archive_done(peer, kind, count);
    g_free(peer);
    if (C.state == CORE_CONNECTED)
        x_next_room();
}

static int x_reply(xmpp_stanza_t *reply, gpointer data)
{
    const char *type = xmpp_stanza_get_type(reply);
    xmpp_stanza_t *fin, *set, *last;
    const char *complete;
    char *last_id = NULL;
    (void)data;
    if (!M.xactive)
        return 0;
    if (M.xroom && C.cb.room_mam_set)
        C.cb.room_mam_set(M.xpeer, type && !strcmp(type, "result"));
    if (!type || strcmp(type, "result") || M.xkind == CORE_ARCH_OLDER) {
        x_finish();          /* los anteriores: una sola página por pedido */
        return 0;
    }
    fin = xmpp_stanza_get_child_by_name_and_ns(reply, "fin", NS_MAM);
    complete = fin ? xmpp_stanza_get_attribute(fin, "complete") : NULL;
    set = fin ? xmpp_stanza_get_child_by_name_and_ns(fin, "set", NS_RSM) : NULL;
    last = set ? xmpp_stanza_get_child_by_name(set, "last") : NULL;
    if (last)
        last_id = xmpp_stanza_get_text(last);
    if ((complete && (!strcmp(complete, "true") || !strcmp(complete, "1"))) ||
        !last_id || ++M.xpages >= X_ROOM_PAGES)
        x_finish();
    else
        x_query(last_id);
    if (last_id)
        xmpp_free(C.ctx, last_id);
    return 0;
}

/* older: <end> + <before/> (la última página antes de esa fecha);
   sala: <start> + <after> de a páginas */
static void x_query(const char *after)
{
    xmpp_stanza_t *iq, *q, *x, *set;
    char *id = new_id(), max[8];
    g_free(M.xqid);
    M.xqid = new_id();
    iq = xmpp_iq_new(C.ctx, "set", id);
    if (M.xroom)
        xmpp_stanza_set_to(iq, M.xpeer);
    q = el("query", NS_MAM);
    xmpp_stanza_set_attribute(q, "queryid", M.xqid);
    x = el("x", NS_XDATA);
    xmpp_stanza_set_type(x, "submit");
    add_child_release(x, field("FORM_TYPE", NS_MAM, "hidden"));
    if (!M.xroom)
        add_child_release(x, field("with", M.xpeer, NULL));
    add_child_release(x, field(M.xkind == CORE_ARCH_OLDER ? "end" : "start",
                               M.xstart, NULL));
    add_child_release(q, x);
    set = el("set", NS_RSM);
    g_snprintf(max, sizeof max, "%d", MAM_PAGE);
    add_text_child(set, "max", max);
    if (M.xkind == CORE_ARCH_OLDER)
        add_child_release(set, el("before", NULL));
    else if (after)
        add_text_child(set, "after", after);
    add_child_release(q, set);
    add_child_release(iq, q);
    send_iq(iq, x_reply, NULL, NULL);
    g_free(id);
}

static void x_start(const char *peer, gboolean room, int kind, gint64 t)
{
    M.xactive = TRUE;
    M.xpeer = g_strdup(peer);
    M.xroom = room;
    M.xkind = kind;
    M.xpages = 0;
    M.xcount = 0;
    M.xstart = iso_time(t);
    x_query(NULL);
}

static void x_next_room(void)
{
    char *room;
    gint64 since;
    while (!M.xactive && M.rooms && (room = g_queue_pop_head(M.rooms))) {
        since = C.cb.room_since ? C.cb.room_since(room) : 0;
        /* sin nada guardado alcanza con el historial que manda la sala */
        if (since > 0)
            x_start(room, TRUE, CORE_ARCH_ROOM, since - 60);
        g_free(room);
    }
}

/* al entrar a una sala: lo que falta desde el último mensaje guardado,
   del archivo de la sala (el historial de la entrada suele ser corto,
   20 mensajes en Prosody) */
void mam_room_sync(const char *room)
{
    if (!M.rooms)
        M.rooms = g_queue_new();
    if (!g_queue_find_custom(M.rooms, room, (GCompareFunc)strcmp))
        g_queue_push_tail(M.rooms, g_strdup(room));
    x_next_room();
}

gboolean ci_mam_older(const char *peer, gboolean room, gint64 before)
{
    if (C.state != CORE_CONNECTED || !peer || M.xactive)
        return FALSE;
    x_start(peer, room, CORE_ARCH_OLDER, before > 0 ? before - 1
                                         : g_get_real_time() / G_USEC_PER_SEC);
    return TRUE;
}

/* <message><result xmlns=mam queryid id><forwarded><delay/><message/></>... */
gboolean mam_handle_message(xmpp_stanza_t *st)
{
    xmpp_stanza_t *res = xmpp_stanza_get_child_by_name_and_ns(st, "result", NS_MAM);
    xmpp_stanza_t *fwd, *inner;
    const char *from = xmpp_stanza_get_from(st), *qid, *ifrom;
    char *fb, *ib;
    gboolean outgoing;
    if (!res)
        return FALSE;
    qid = xmpp_stanza_get_attribute(res, "queryid");
    if (M.xactive && qid && !g_strcmp0(qid, M.xqid)) {
        /* respuesta a la consulta aparte: de la sala o de nuestra cuenta */
        gboolean ok;
        fb = from ? bare_of(from) : NULL;
        ok = M.xroom ? fb && !g_ascii_strcasecmp(fb, M.xpeer)
                     : !fb || !g_strcmp0(fb, C.own_bare);
        g_free(fb);
        fwd = xmpp_stanza_get_child_by_name_and_ns(res, "forwarded", NS_FORWARD);
        inner = fwd ? xmpp_stanza_get_child_by_name(fwd, "message") : NULL;
        if (!ok || !inner)
            return TRUE;
        M.xcount++;
        M.delivering = M.xkind;
        if (M.xroom)
            muc_deliver_archived(inner, fwd, xmpp_stanza_get_id(res));
        else {
            ifrom = xmpp_stanza_get_from(inner);
            ib = ifrom ? bare_of(ifrom) : g_strdup(C.own_bare);
            outgoing = !g_strcmp0(ib, C.own_bare);
            g_free(ib);
            deliver_archived(inner, fwd, outgoing, xmpp_stanza_get_id(res));
        }
        M.delivering = CORE_ARCH_LIVE;
        return TRUE;
    }
    /* sólo respuestas a nuestra consulta y de nuestra propia cuenta */
    fb = from ? bare_of(from) : NULL;
    if (!M.active || g_strcmp0(qid, M.qid) || (fb && g_strcmp0(fb, C.own_bare))) {
        g_free(fb);
        return TRUE;
    }
    g_free(fb);
    fwd = xmpp_stanza_get_child_by_name_and_ns(res, "forwarded", NS_FORWARD);
    inner = fwd ? xmpp_stanza_get_child_by_name(fwd, "message") : NULL;
    if (!inner)
        return TRUE;
    ifrom = xmpp_stanza_get_from(inner);
    ib = ifrom ? bare_of(ifrom) : g_strdup(C.own_bare);
    outgoing = !g_strcmp0(ib, C.own_bare);
    g_free(ib);
    M.count++;
    deliver_archived(inner, fwd, outgoing, xmpp_stanza_get_id(res));
    return TRUE;
}
