/*
 * RhinoChat - core_muc.c: chats grupales (MUC, XEP-0045) y marcadores de
 * grupos guardados en el servidor (XEP-0402).
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include "core_priv.h"
#include "i18n.h"

typedef struct {
    PresenceShow show;
    char *role, *affil, *jid;
} Occupant;

typedef struct {
    char *room, *nick, *password, *subject;
    gboolean joined;
    gboolean want;          /* el usuario quiere estar adentro (rejoin) */
    gboolean pending;       /* mandamos la presencia de entrada, sin respuesta */
    GHashTable *occ;        /* nick -> Occupant */
    GHashTable *members;    /* JIDs con afiliación (para OMEMO) */
} MucRoom;

static void occ_free(gpointer p)
{
    Occupant *o = p;
    g_free(o->role); g_free(o->affil); g_free(o->jid);
    g_free(o);
}

static void room_free(gpointer p)
{
    MucRoom *r = p;
    g_free(r->room); g_free(r->nick); g_free(r->password); g_free(r->subject);
    g_hash_table_destroy(r->occ);
    g_hash_table_destroy(r->members);
    g_free(r);
}

void muc_init(void)
{
    C.rooms = g_hash_table_new_full(g_str_hash, g_str_equal, NULL, room_free);
}

void muc_free(void)
{
    if (C.rooms)
        g_hash_table_destroy(C.rooms);
    C.rooms = NULL;
}

static MucRoom *room_get(const char *room)
{
    return room && C.rooms ? g_hash_table_lookup(C.rooms, room) : NULL;
}

/* ------------------------------------------------------------------ */

static void send_join(MucRoom *r)
{
    r->pending = TRUE;
    char *to = g_strdup_printf("%s/%s", r->room, r->nick);
    xmpp_stanza_t *p = xmpp_presence_new(C.ctx), *x = el("x", NS_MUC), *h;
    xmpp_stanza_set_to(p, to);
    h = el("history", NULL);
    {
        /* lo que pasó desde el último mensaje que tenemos (la sala manda
           lo que guarda; lo repetido se descarta por stanza-id) */
        gint64 last = C.cb.room_since ? C.cb.room_since(r->room) : 0;
        if (last > 0 && C.cb.room_mam_get && C.cb.room_mam_get(r->room)) {
            /* lo que falta viene del archivo de la sala, en orden */
            xmpp_stanza_set_attribute(h, "maxstanzas", "0");
        } else if (last > 0) {
            GDateTime *dt = g_date_time_new_from_unix_utc(last - 60);
            char *since = g_date_time_format(dt, "%Y-%m-%dT%H:%M:%SZ");
            xmpp_stanza_set_attribute(h, "since", since);
            xmpp_stanza_set_attribute(h, "maxstanzas", "500");
            g_free(since);
            g_date_time_unref(dt);
        } else
            xmpp_stanza_set_attribute(h, "maxstanzas", "30");
    }
    add_child_release(x, h);
    if (r->password && *r->password)
        add_text_child(x, "password", r->password);
    add_child_release(p, x);
    pep_add_caps(p);
    send_release(p);
    g_free(to);
}

void ci_muc_join(const char *room, const char *nick, const char *password)
{
    MucRoom *r;
    char *key;
    if (!room || !*room || !nick || !*nick)
        return;
    key = g_utf8_strdown(room, -1);
    r = room_get(key);
    if (!r) {
        r = g_new0(MucRoom, 1);
        r->room = key;
        r->occ = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
                                       occ_free);
        r->members = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
        g_hash_table_insert(C.rooms, r->room, r);
    } else {
        g_free(key);
    }
    if (g_strcmp0(r->nick, nick)) {
        g_free(r->nick);
        r->nick = g_strdup(nick);
    }
    if (password) {
        g_free(r->password);
        r->password = g_strdup(password);
    }
    r->want = TRUE;
    /* evita pedir dos veces la entrada (p.ej. el evento del marcador) */
    if (C.state == CORE_CONNECTED && !r->joined && !r->pending)
        send_join(r);

}

static void room_left(MucRoom *r, const char *why)
{
    gboolean was = r->joined;
    GList *nicks, *l;
    r->joined = FALSE;
    r->pending = FALSE;
    nicks = g_hash_table_get_keys(r->occ);
    for (l = nicks; l; l = l->next)
        l->data = g_strdup(l->data);
    g_hash_table_remove_all(r->occ);
    for (l = nicks; l; l = l->next) {
        if (C.cb.muc_occupant)
            C.cb.muc_occupant(r->room, l->data, SHOW_OFFLINE, NULL, NULL,
                              NULL, TRUE);
        g_free(l->data);
    }
    g_list_free(nicks);
    if ((was || why) && C.cb.muc_state)
        C.cb.muc_state(r->room, FALSE, why);
}

void ci_muc_leave(const char *room)
{
    MucRoom *r = room_get(room);
    if (!r)
        return;
    r->want = FALSE;
    if (r->joined && C.state == CORE_CONNECTED) {
        char *to = g_strdup_printf("%s/%s", r->room, r->nick);
        xmpp_stanza_t *p = xmpp_presence_new(C.ctx);
        xmpp_stanza_set_type(p, "unavailable");
        xmpp_stanza_set_to(p, to);
        send_release(p);
        g_free(to);
    }
    room_left(r, NULL);
}

void ci_muc_forget(const char *room)
{
    MucRoom *r = room_get(room);
    if (!r)
        return;
    ci_muc_leave(room);
    g_hash_table_remove(C.rooms, r->room);
}

const char *ci_muc_send(const char *room, const char *body,
                          const char *replace_id)
{
    MucRoom *r = room_get(room);
    xmpp_stanza_t *m, *x;
    char *id;
    if (!r || !r->joined || C.state != CORE_CONNECTED || !body)
        return NULL;
    id = new_id();
    m = xmpp_message_new(C.ctx, "groupchat", r->room, id);
    xmpp_message_set_body(m, body);
    add_origin_id(m, id);
    if (replace_id) {
        x = el("replace", NS_CORRECT);
        xmpp_stanza_set_attribute(x, "id", replace_id);
        add_child_release(m, x);
    }
    send_release(m);
    g_strlcpy(C.last_id, id, sizeof C.last_id);
    g_free(id);
    return C.last_id;
}

gboolean ci_muc_joined(const char *room)
{
    MucRoom *r = room_get(room);
    return r && r->joined;
}

gboolean ci_is_room(const char *bare) { return room_get(bare) != NULL; }

const char *ci_muc_nick(const char *room)
{
    MucRoom *r = room_get(room);
    return r ? r->nick : NULL;
}

const char *ci_muc_subject(const char *room)
{
    MucRoom *r = room_get(room);
    return r ? r->subject : NULL;
}

int ci_muc_count(const char *room)
{
    MucRoom *r = room_get(room);
    return r ? (int)g_hash_table_size(r->occ) : 0;
}

void ci_muc_foreach(const char *room, MucOccFn fn, gpointer ud)
{
    MucRoom *r = room_get(room);
    GHashTableIter it;
    gpointer k, v;
    if (!r)
        return;
    g_hash_table_iter_init(&it, r->occ);
    while (g_hash_table_iter_next(&it, &k, &v)) {
        Occupant *o = v;
        fn(k, o->show, o->role, o->affil, o->jid, ud);
    }
}

const char *ci_muc_real_jid(const char *room, const char *nick)
{
    MucRoom *r = room_get(room);
    Occupant *o = r && nick ? g_hash_table_lookup(r->occ, nick) : NULL;
    return o ? o->jid : NULL;
}

static void members_got(const char *room, const char *affil, char **jids,
                        char **reasons, const char *error, gpointer ud)
{
    MucRoom *r = room_get(room);
    int i;
    (void)affil; (void)reasons; (void)ud;
    if (!r || error)
        return;     /* sin permiso para ver la lista: sólo los presentes */
    for (i = 0; jids[i]; i++)
        g_hash_table_add(r->members, bare_of(jids[i]));
}

char **ci_muc_real_jids(const char *room)
{
    MucRoom *r = room_get(room);
    GHashTableIter it;
    gpointer k, v;
    GPtrArray *a;
    GHashTable *seen;
    if (!r || !r->joined)
        return NULL;
    a = g_ptr_array_new();
    seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    g_hash_table_iter_init(&it, r->occ);
    while (g_hash_table_iter_next(&it, &k, &v)) {
        Occupant *o = v;
        char *b;
        if (!o->jid) {
            /* grupo anónimo: no se puede cifrar para todos */
            g_hash_table_destroy(seen);
            g_ptr_array_free(a, TRUE);
            return NULL;
        }
        b = bare_of(o->jid);
        if (g_strcmp0(b, C.own_bare) && !g_hash_table_contains(seen, b)) {
            g_hash_table_add(seen, g_strdup(b));
            g_ptr_array_add(a, b);
        } else {
            g_free(b);
        }
    }
    g_hash_table_iter_init(&it, r->members);
    while (g_hash_table_iter_next(&it, &k, NULL))
        if (g_strcmp0(k, C.own_bare) && !g_hash_table_contains(seen, k)) {
            g_hash_table_add(seen, g_strdup(k));
            g_ptr_array_add(a, g_strdup(k));
        }
    g_hash_table_destroy(seen);
    g_ptr_array_add(a, NULL);
    return (char **)g_ptr_array_free(a, FALSE);
}

/* ------------------------------------------------------------------ */
/* administración                                                      */

static Occupant *occ_get(MucRoom *r, const char *nick)
{
    return r && nick ? g_hash_table_lookup(r->occ, nick) : NULL;
}

const char *ci_muc_role(const char *room, const char *nick)
{
    Occupant *o = occ_get(room_get(room), nick);
    return o && o->role ? o->role : "none";
}

const char *ci_muc_affil(const char *room, const char *nick)
{
    Occupant *o = occ_get(room_get(room), nick);
    return o && o->affil ? o->affil : "none";
}

const char *ci_muc_own_role(const char *room)
{
    MucRoom *r = room_get(room);
    return r && r->joined ? ci_muc_role(room, r->nick) : "none";
}

const char *ci_muc_own_affil(const char *room)
{
    MucRoom *r = room_get(room);
    return r && r->joined ? ci_muc_affil(room, r->nick) : "none";
}

typedef struct {
    char *room, *affil;
    MucAdminFn fn;
    MucListFn lfn;
    gpointer ud;
} AdminReq;

static void admin_req_free(gpointer p)
{
    AdminReq *a = p;
    g_free(a->room);
    g_free(a->affil);
    g_free(a);
}

/* traduce los errores habituales de la sala */
static char *admin_error(xmpp_stanza_t *st)
{
    char *t = stanza_error_text(st), *r;
    if (strstr(t, "forbidden") || strstr(t, "not-allowed"))
        r = g_strdup(_("you are not allowed to do that"));
    else if (strstr(t, "not-acceptable"))
        r = g_strdup(_("the group does not accept it (would it be left without an owner?)"));
    else if (strstr(t, "item-not-found"))
        r = g_strdup(_("that person or the group was not found"));
    else if (strstr(t, "conflict"))
        r = g_strdup(_("conflict with the current state"));
    else
        r = g_strdup(t);
    g_free(t);
    return r;
}

static int admin_result(xmpp_stanza_t *st, gpointer data)
{
    AdminReq *a = data;
    char *err = NULL;
    if (g_strcmp0(xmpp_stanza_get_type(st), "result"))
        err = admin_error(st);
    if (a->fn)
        a->fn(a->room, err, a->ud);
    g_free(err);
    return 0;
}

static void admin_iq(const char *room, xmpp_stanza_t *item, const char *ns,
                     const char *type, IqFn fn, AdminReq *a)
{
    xmpp_stanza_t *iq = xmpp_iq_new(C.ctx, type, NULL);
    xmpp_stanza_t *q = el("query", ns);
    char *id = new_id();
    xmpp_stanza_set_id(iq, id);
    xmpp_stanza_set_to(iq, room);
    add_child_release(q, item);
    add_child_release(iq, q);
    send_iq(iq, fn, a, admin_req_free);
    g_free(id);
}

static AdminReq *admin_req(const char *room, MucAdminFn fn, gpointer ud)
{
    AdminReq *a = g_new0(AdminReq, 1);
    a->room = g_strdup(room);
    a->fn = fn;
    a->ud = ud;
    return a;
}

void ci_muc_set_role(const char *room, const char *nick, const char *role,
                       const char *reason, MucAdminFn fn, gpointer ud)
{
    xmpp_stanza_t *item = el("item", NULL);
    xmpp_stanza_set_attribute(item, "nick", nick);
    xmpp_stanza_set_attribute(item, "role", role);
    if (reason && *reason)
        add_text_child(item, "reason", reason);
    admin_iq(room, item, NS_MUC_ADMIN, "set", admin_result,
             admin_req(room, fn, ud));
}

void ci_muc_set_affil(const char *room, const char *jid, const char *affil,
                        const char *reason, MucAdminFn fn, gpointer ud)
{
    xmpp_stanza_t *item = el("item", NULL);
    xmpp_stanza_set_attribute(item, "jid", jid);
    xmpp_stanza_set_attribute(item, "affiliation", affil);
    if (reason && *reason)
        add_text_child(item, "reason", reason);
    admin_iq(room, item, NS_MUC_ADMIN, "set", admin_result,
             admin_req(room, fn, ud));
}

static int list_result(xmpp_stanza_t *st, gpointer data)
{
    AdminReq *a = data;
    GPtrArray *jids = g_ptr_array_new_with_free_func(g_free);
    GPtrArray *reasons = g_ptr_array_new_with_free_func(g_free);
    char *err = NULL;
    if (g_strcmp0(xmpp_stanza_get_type(st), "result")) {
        err = admin_error(st);
    } else {
        xmpp_stanza_t *q = xmpp_stanza_get_child_by_ns(st, NS_MUC_ADMIN), *c;
        for (c = q ? xmpp_stanza_get_children(q) : NULL; c;
             c = xmpp_stanza_get_next(c)) {
            const char *j = xmpp_stanza_get_attribute(c, "jid");
            if (g_strcmp0(xmpp_stanza_get_name(c), "item") || !j)
                continue;
            g_ptr_array_add(jids, g_strdup(j));
            g_ptr_array_add(reasons, child_text(c, "reason"));
        }
    }
    g_ptr_array_add(jids, NULL);
    g_ptr_array_add(reasons, NULL);
    if (a->lfn)
        a->lfn(a->room, a->affil, (char **)jids->pdata,
               (char **)reasons->pdata, err, a->ud);
    g_ptr_array_free(jids, TRUE);
    g_ptr_array_free(reasons, TRUE);
    g_free(err);
    return 0;
}

void ci_muc_get_list(const char *room, const char *affil, MucListFn fn,
                       gpointer ud)
{
    xmpp_stanza_t *item = el("item", NULL);
    AdminReq *a = admin_req(room, NULL, ud);
    a->lfn = fn;
    a->affil = g_strdup(affil);
    xmpp_stanza_set_attribute(item, "affiliation", affil);
    admin_iq(room, item, NS_MUC_ADMIN, "get", list_result, a);
}

void ci_muc_set_subject(const char *room, const char *subject)
{
    MucRoom *r = room_get(room);
    xmpp_stanza_t *m;
    char *id;
    if (!r || !r->joined || C.state != CORE_CONNECTED)
        return;
    id = new_id();
    m = xmpp_message_new(C.ctx, "groupchat", r->room, id);
    add_text_child(m, "subject", subject ? subject : "");
    send_release(m);
    g_free(id);
}

void ci_muc_destroy(const char *room, const char *reason, MucAdminFn fn,
                      gpointer ud)
{
    xmpp_stanza_t *d = el("destroy", NULL);
    if (reason && *reason)
        add_text_child(d, "reason", reason);
    admin_iq(room, d, NS_MUC_OWNER, "set", admin_result,
             admin_req(room, fn, ud));
}

/* sala recién creada: aceptamos la configuración por defecto ("instant room") */
static void configure_instant(MucRoom *r)
{
    xmpp_stanza_t *iq = xmpp_iq_new(C.ctx, "set", NULL);
    xmpp_stanza_t *q = el("query", NS_MUC_OWNER), *x = el("x", NS_XDATA);
    char *id = new_id();
    xmpp_stanza_set_id(iq, id);
    xmpp_stanza_set_to(iq, r->room);
    xmpp_stanza_set_attribute(x, "type", "submit");
    add_child_release(q, x);
    add_child_release(iq, q);
    send_release(iq);
    g_free(id);
}

/* ------------------------------------------------------------------ */
/* presencias de la sala                                               */

static gboolean has_status(xmpp_stanza_t *x, const char *code)
{
    xmpp_stanza_t *c;
    if (!x)
        return FALSE;
    for (c = xmpp_stanza_get_children(x); c; c = xmpp_stanza_get_next(c)) {
        const char *n = xmpp_stanza_get_name(c);
        if (n && !strcmp(n, "status") &&
            !g_strcmp0(xmpp_stanza_get_attribute(c, "code"), code))
            return TRUE;
    }
    return FALSE;
}

gboolean muc_handle_presence(xmpp_stanza_t *st)
{
    const char *from = xmpp_stanza_get_from(st);
    const char *type = xmpp_stanza_get_type(st);
    char *bare = bare_of(from);
    MucRoom *r = room_get(bare);
    const char *nick;
    xmpp_stanza_t *x, *item;
    gboolean self;

    g_free(bare);
    if (!r)
        return FALSE;
    nick = resource_of(from);

    if (type && !strcmp(type, "error")) {
        char *txt = stanza_error_text(st);
        char *msg;
        if (strstr(txt, "conflict"))
            msg = g_strdup(_("That nickname is already in use in the group"));
        else if (strstr(txt, "not-authorized"))
            msg = g_strdup(_("The group needs a password (or it is wrong)"));
        else if (strstr(txt, "registration-required"))
            msg = g_strdup(_("The group is members-only"));
        else if (strstr(txt, "forbidden"))
            msg = g_strdup(_("You are not allowed to join this group"));
        else
            msg = g_strdup_printf(_("Could not join the group: %s"), txt);
        if (!r->joined) {
            r->want = FALSE;
            room_left(r, msg);
        }
        g_free(msg);
        g_free(txt);
        return TRUE;
    }

    if (!*nick) {
        /* presencia de la sala misma (sin apodo): trae su avatar (vCard),
           no es un participante */
        pep_handle_presence(r->room, st);
        return TRUE;
    }

    x = xmpp_stanza_get_child_by_name_and_ns(st, "x", NS_MUC_USER);
    item = x ? xmpp_stanza_get_child_by_name(x, "item") : NULL;
    self = has_status(x, "110") || !g_strcmp0(nick, r->nick);

    if (type && !strcmp(type, "unavailable")) {
        if (self && has_status(x, "303")) {
            /* cambio de apodo: llega enseguida la presencia con el nuevo */
            const char *nn = item ? xmpp_stanza_get_attribute(item, "nick") : NULL;
            if (nn) {
                g_free(r->nick);
                r->nick = g_strdup(nn);
            }
        }
        if (g_hash_table_remove(r->occ, nick) && C.cb.muc_occupant)
            C.cb.muc_occupant(r->room, nick, SHOW_OFFLINE, NULL, NULL, NULL,
                              TRUE);
        if (!self && C.cb.muc_notice &&
            (has_status(x, "307") || has_status(x, "301"))) {
            xmpp_stanza_t *rs = item ? xmpp_stanza_get_child_by_name(item, "reason") : NULL;
            char *reason = rs ? xmpp_stanza_get_text(rs) : NULL;
            char *t;
            if (has_status(x, "301"))
                t = reason ? g_strdup_printf(_("%s was banned from the group: %s"), nick, reason)
                           : g_strdup_printf(_("%s was banned from the group"), nick);
            else
                t = reason ? g_strdup_printf(_("%s was kicked out of the group: %s"), nick, reason)
                           : g_strdup_printf(_("%s was kicked out of the group"), nick);
            C.cb.muc_notice(r->room, t);
            g_free(t);
            if (reason)
                xmpp_free(C.ctx, reason);
        }
        if (self && !has_status(x, "303")) {
            const char *why = NULL;
            if (xmpp_stanza_get_child_by_name(x ? x : st, "destroy"))
                why = _("The group was deleted");
            else if (has_status(x, "307"))
                why = _("You were kicked out of the group");
            else if (has_status(x, "301"))
                why = _("You were banned from the group");
            if (why)
                r->want = FALSE;
            room_left(r, why);
        }
        return TRUE;
    }

    {
        Occupant *o = g_new0(Occupant, 1);
        char *show = child_text(st, "show");
        o->show = parse_show_str(show);
        g_free(show);
        if (item) {
            const char *j = xmpp_stanza_get_attribute(item, "jid");
            o->role = g_strdup(xmpp_stanza_get_attribute(item, "role"));
            o->affil = g_strdup(xmpp_stanza_get_attribute(item, "affiliation"));
            o->jid = j ? bare_of(j) : NULL;
        }
        {
            Occupant *prev = g_hash_table_lookup(r->occ, nick);
            if (prev && r->joined && C.cb.muc_notice &&
                (g_strcmp0(prev->role, o->role) ||
                 g_strcmp0(prev->affil, o->affil))) {
                const char *what =
                    !g_strcmp0(o->affil, "owner") ? _("owner") :
                    !g_strcmp0(o->affil, "admin") ? _("administrator") :
                    !g_strcmp0(o->role, "moderator") ? _("moderator") :
                    !g_strcmp0(o->role, "visitor") ? _("visitor (no voice)") :
                    !g_strcmp0(o->affil, "member") ? _("member") : _("participant");
                char *t = self ? g_strdup_printf(_("You are now %s"), what)
                               : g_strdup_printf(_("%s is now %s"), nick, what);
                C.cb.muc_notice(r->room, t);
                g_free(t);
            }
        }
        g_hash_table_replace(r->occ, g_strdup(nick), o);
        if (C.cb.muc_occupant)
            C.cb.muc_occupant(r->room, nick, o->show, o->role, o->affil,
                              o->jid, FALSE);
    }
    if (self && !r->joined) {
        static const char *const affs[] = { "member", "admin", "owner" };
        int i;
        r->joined = TRUE;
        r->pending = FALSE;
        if (has_status(x, "201"))
            configure_instant(r);
        else
            mam_room_sync(r->room);   /* lo que faltó, del archivo de la sala */
        /* miembros, aunque no estén conectados: a ellos también se les
           cifra con OMEMO (si el grupo deja ver la lista) */
        g_hash_table_remove_all(r->members);
        for (i = 0; i < 3; i++)
            ci_muc_get_list(r->room, affs[i], members_got, NULL);
        if (C.cb.muc_state)
            C.cb.muc_state(r->room, TRUE, NULL);
    }
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* mensajes de la sala                                                 */

/* mientras se entrega un mensaje traído del archivo de la sala: el
   <forwarded> (tiene la fecha) y el id del archivo (= stanza-id) */
static xmpp_stanza_t *arch_wrapper;
static const char *arch_sid;

void muc_deliver_archived(xmpp_stanza_t *msg, xmpp_stanza_t *wrapper,
                          const char *archive_id)
{
    const char *type = xmpp_stanza_get_type(msg);
    /* del archivo sólo interesan los mensajes de la sala, no privados */
    if (!type || strcmp(type, "groupchat"))
        return;
    arch_wrapper = wrapper;
    arch_sid = archive_id;
    muc_handle_message(msg);
    arch_wrapper = NULL;
    arch_sid = NULL;
}

gboolean muc_handle_message(xmpp_stanza_t *st)
{
    const char *from = xmpp_stanza_get_from(st);
    const char *type = xmpp_stanza_get_type(st);
    char *bare = bare_of(from), *body;
    MucRoom *r = room_get(bare);
    const char *nick, *id;
    xmpp_stanza_t *c;
    int enc = CORE_ENC_NONE;

    g_free(bare);
    if (!r)
        return FALSE;
    nick = resource_of(from);

    if (type && !strcmp(type, "groupchat") && *nick &&
        handle_reactions(st, arch_wrapper, r->room, nick,
                         r->nick && !strcmp(nick, r->nick)))
        return TRUE;
    if (type && !strcmp(type, "groupchat") && retract_id_of(st)) {
        /* borrado para todos (XEP-0424): apunta al stanza-id de la sala */
        if (C.cb.retract)
            C.cb.retract(r->room, nick, retract_id_of(st),
                         r->nick && !strcmp(nick, r->nick), TRUE);
        return TRUE;
    }
    if (type && !strcmp(type, "groupchat")) {
        xmpp_stanza_t *subj = xmpp_stanza_get_child_by_name(st, "subject");
        body = xmpp_message_get_body(st);
        if (subj && !body) {
            char *t = xmpp_stanza_get_text(subj);
            g_free(r->subject);
            r->subject = g_strdup(t ? t : "");
            if (t)
                xmpp_free(C.ctx, t);
            if (C.cb.muc_subject)
                C.cb.muc_subject(r->room, nick, r->subject);
            return TRUE;
        }
        /* id estable asignado por la sala si existe (XEP-0359) */
        id = xmpp_stanza_get_id(st);
        for (c = xmpp_stanza_get_children(st); c; c = xmpp_stanza_get_next(c)) {
            const char *n = xmpp_stanza_get_name(c);
            if (n && !strcmp(n, "stanza-id") &&
                !g_strcmp0(xmpp_stanza_get_ns(c), NS_SID) &&
                !g_strcmp0(xmpp_stanza_get_attribute(c, "by"), r->room)) {
                id = xmpp_stanza_get_attribute(c, "id");
                break;
            }
        }
        if (!c && arch_sid)
            id = arch_sid;
        /* del archivo y ya guardado: ni se descifra (OMEMO no deja hacerlo
           dos veces) */
        if (arch_wrapper && C.cb.seen && body &&
            ((id && C.cb.seen(r->room, id, FALSE)) ||
             (xmpp_stanza_get_id(st) && C.cb.seen(r->room, xmpp_stanza_get_id(st), FALSE)))) {
            xmpp_free(C.ctx, body);
            return TRUE;
        }
        {
            xmpp_stanza_t *encx = xmpp_stanza_get_child_by_name_and_ns(st,
                                      "encrypted", NS_OMEMO_LEGACY);
            if (encx && body) {
                /* OMEMO en grupo: se descifra con el JID real del autor */
                const char *own_plain = core_omemo_sent_plain(xmpp_stanza_get_id(st));
                const char *real = ci_muc_real_jid(r->room, nick);
                char *plain = NULL, *err = NULL;
                gboolean own = r->nick && !strcmp(nick, r->nick);
                xmpp_free(C.ctx, body);
                body = NULL;
                if (own && own_plain) {
                    plain = g_strdup(own_plain);
                    enc = CORE_ENC_OMEMO;
                } else if (real) {
                    char *rb = bare_of(real);
                    plain = omemo_decrypt(encx, rb, &enc, &err);
                    g_free(rb);
                } else {
                    enc = CORE_ENC_FAILED;
                    err = g_strdup(_("the real address of the sender is not known"));
                }
                if (!plain && (enc == CORE_ENC_NONE || enc == CORE_ENC_DUPLICATE)) {
                    g_free(err);
                    return TRUE;
                }
                if (!plain)
                    plain = g_strdup_printf(_("[OMEMO encrypted message that could "
                                              "not be read: %s]"), err ? err : "?");
                g_free(err);
                body = xmpp_alloc(C.ctx, strlen(plain) + 1);
                strcpy(body, plain);
                g_free(plain);
            }
        }
        if (!body)
            return TRUE;
        if (C.cb.muc_message)
            C.cb.muc_message(r->room, nick, body, stanza_time(st, arch_wrapper), id,
                             xmpp_stanza_get_id(st), replace_id_of(st),
                             r->nick && !strcmp(nick, r->nick), FALSE, enc);
        xmpp_free(C.ctx, body);
        return TRUE;
    }

    /* mensaje privado de un participante (llega desde sala/apodo) */
    body = xmpp_message_get_body(st);
    if (body && *nick) {
        if (C.cb.muc_message)
            C.cb.muc_message(r->room, nick, body, stanza_time(st, NULL),
                             xmpp_stanza_get_id(st), xmpp_stanza_get_id(st),
                             replace_id_of(st), FALSE, TRUE, CORE_ENC_NONE);
    }
    if (body)
        xmpp_free(C.ctx, body);
    return body != NULL || *nick;
}

/* ------------------------------------------------------------------ */
/* marcadores (XEP-0402)                                               */

static void bookmark_item(xmpp_stanza_t *item)
{
    const char *room = xmpp_stanza_get_attribute(item, "id");
    xmpp_stanza_t *conf = xmpp_stanza_get_child_by_name_and_ns(item,
                              "conference", NS_BOOKMARKS);
    const char *aj;
    char *nick;
    if (!room || !conf || !C.cb.bookmark)
        return;
    aj = xmpp_stanza_get_attribute(conf, "autojoin");
    nick = child_text(conf, "nick");
    C.cb.bookmark(room, xmpp_stanza_get_attribute(conf, "name"), nick,
                  aj && (!strcmp(aj, "true") || !strcmp(aj, "1")), FALSE);
    g_free(nick);
}

void muc_bookmarks_event(xmpp_stanza_t *items)
{
    xmpp_stanza_t *c;
    for (c = xmpp_stanza_get_children(items); c; c = xmpp_stanza_get_next(c)) {
        const char *n = xmpp_stanza_get_name(c);
        if (!n)
            continue;
        if (!strcmp(n, "item"))
            bookmark_item(c);
        else if (!strcmp(n, "retract") && C.cb.bookmark) {
            const char *room = xmpp_stanza_get_attribute(c, "id");
            if (room)
                C.cb.bookmark(room, NULL, NULL, FALSE, TRUE);
        }
    }
}

static int bookmarks_result(xmpp_stanza_t *st, gpointer data)
{
    xmpp_stanza_t *ps, *items;
    (void)data;
    if (g_strcmp0(xmpp_stanza_get_type(st), "result"))
        return 0; /* el servidor no tiene marcadores: usamos la lista local */
    ps = xmpp_stanza_get_child_by_name_and_ns(st, "pubsub", NS_PUBSUB);
    items = ps ? xmpp_stanza_get_child_by_name(ps, "items") : NULL;
    if (items)
        muc_bookmarks_event(items);
    return 0;
}

static xmpp_stanza_t *field(const char *var, const char *val, gboolean hidden)
{
    xmpp_stanza_t *f = el("field", NULL);
    xmpp_stanza_set_attribute(f, "var", var);
    if (hidden)
        xmpp_stanza_set_attribute(f, "type", "hidden");
    add_text_child(f, "value", val);
    return f;
}

void ci_bookmark_set(const char *room, const char *name, const char *nick,
                       gboolean autojoin)
{
    xmpp_stanza_t *iq, *ps, *pub, *item, *conf, *opts, *x;
    if (C.state != CORE_CONNECTED || !room)
        return;
    iq = xmpp_iq_new(C.ctx, "set", NULL);
    ps = el("pubsub", NS_PUBSUB);
    pub = el("publish", NULL);
    xmpp_stanza_set_attribute(pub, "node", NS_BOOKMARKS);
    item = el("item", NULL);
    xmpp_stanza_set_attribute(item, "id", room);
    conf = el("conference", NS_BOOKMARKS);
    if (name && *name)
        xmpp_stanza_set_attribute(conf, "name", name);
    xmpp_stanza_set_attribute(conf, "autojoin", autojoin ? "true" : "false");
    if (nick && *nick)
        add_text_child(conf, "nick", nick);
    add_child_release(item, conf);
    add_child_release(pub, item);
    add_child_release(ps, pub);

    /* privados: sólo nosotros podemos leerlos */
    opts = el("publish-options", NULL);
    x = el("x", NS_XDATA);
    xmpp_stanza_set_attribute(x, "type", "submit");
    add_child_release(x, field("FORM_TYPE",
        "http://jabber.org/protocol/pubsub#publish-options", TRUE));
    add_child_release(x, field("pubsub#persist_items", "true", FALSE));
    add_child_release(x, field("pubsub#max_items", "max", FALSE));
    add_child_release(x, field("pubsub#send_last_published_item", "never", FALSE));
    add_child_release(x, field("pubsub#access_model", "whitelist", FALSE));
    add_child_release(opts, x);
    add_child_release(ps, opts);
    add_child_release(iq, ps);
    send_iq(iq, NULL, NULL, NULL);
}

void ci_bookmark_remove(const char *room)
{
    xmpp_stanza_t *iq, *ps, *ret, *item;
    if (C.state != CORE_CONNECTED || !room)
        return;
    iq = xmpp_iq_new(C.ctx, "set", NULL);
    ps = el("pubsub", NS_PUBSUB);
    ret = el("retract", NULL);
    xmpp_stanza_set_attribute(ret, "node", NS_BOOKMARKS);
    xmpp_stanza_set_attribute(ret, "notify", "true");
    item = el("item", NULL);
    xmpp_stanza_set_attribute(item, "id", room);
    add_child_release(ret, item);
    add_child_release(ps, ret);
    add_child_release(iq, ps);
    send_iq(iq, NULL, NULL, NULL);
}

/* ------------------------------------------------------------------ */

void muc_on_connected(void)
{
    GHashTableIter it;
    gpointer k, v;
    xmpp_stanza_t *iq = xmpp_iq_new(C.ctx, "get", NULL);
    xmpp_stanza_t *ps = el("pubsub", NS_PUBSUB), *items = el("items", NULL);
    xmpp_stanza_set_attribute(items, "node", NS_BOOKMARKS);
    add_child_release(ps, items);
    add_child_release(iq, ps);
    send_iq(iq, bookmarks_result, NULL, NULL);

    /* volver a entrar a los grupos donde estábamos */
    g_hash_table_iter_init(&it, C.rooms);
    while (g_hash_table_iter_next(&it, &k, &v))
        if (((MucRoom *)v)->want)
            send_join(v);
}

void muc_on_disconnected(void)
{
    GHashTableIter it;
    gpointer k, v;
    if (!C.rooms)
        return;
    g_hash_table_iter_init(&it, C.rooms);
    while (g_hash_table_iter_next(&it, &k, &v))
        room_left(v, NULL);
}
