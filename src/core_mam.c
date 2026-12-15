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
} M;

void mam_register_state(void) { core_state_slot(&M, sizeof M); }

gboolean mam_active(void)
{
    return M.active;
}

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

void mam_on_disconnected(void)
{
    if (M.active)
        mam_finish(FALSE);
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
