/*
 * RhinoChat - core_muc.c: chats grupales (MUC, XEP-0045) y marcadores de
 * grupos guardados en el servidor (XEP-0402).
 */
#include <string.h>
#include "core_priv.h"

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
    xmpp_stanza_set_attribute(h, "maxstanzas", "30");
    add_child_release(x, h);
    if (r->password && *r->password)
        add_text_child(x, "password", r->password);
    add_child_release(p, x);
    pep_add_caps(p);
    send_release(p);
    g_free(to);
}

void core_muc_join(const char *room, const char *nick, const char *password)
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

void core_muc_leave(const char *room)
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

void core_muc_forget(const char *room)
{
    MucRoom *r = room_get(room);
    if (!r)
        return;
    core_muc_leave(room);
    g_hash_table_remove(C.rooms, r->room);
}

const char *core_muc_send(const char *room, const char *body,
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

gboolean core_muc_joined(const char *room)
{
    MucRoom *r = room_get(room);
    return r && r->joined;
}

gboolean core_is_room(const char *bare) { return room_get(bare) != NULL; }

const char *core_muc_nick(const char *room)
{
    MucRoom *r = room_get(room);
    return r ? r->nick : NULL;
}

const char *core_muc_subject(const char *room)
{
    MucRoom *r = room_get(room);
    return r ? r->subject : NULL;
}

int core_muc_count(const char *room)
{
    MucRoom *r = room_get(room);
    return r ? (int)g_hash_table_size(r->occ) : 0;
}

void core_muc_foreach(const char *room, MucOccFn fn, gpointer ud)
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

const char *core_muc_real_jid(const char *room, const char *nick)
{
    MucRoom *r = room_get(room);
    Occupant *o = r && nick ? g_hash_table_lookup(r->occ, nick) : NULL;
    return o ? o->jid : NULL;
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
            msg = g_strdup("Ese apodo ya está en uso en el grupo");
        else if (strstr(txt, "not-authorized"))
            msg = g_strdup("El grupo pide contraseña (o es incorrecta)");
        else if (strstr(txt, "registration-required"))
            msg = g_strdup("El grupo es sólo para miembros");
        else if (strstr(txt, "forbidden"))
            msg = g_strdup("No tenés permitido entrar a este grupo");
        else
            msg = g_strdup_printf("No se pudo entrar al grupo: %s", txt);
        if (!r->joined) {
            r->want = FALSE;
            room_left(r, msg);
        }
        g_free(msg);
        g_free(txt);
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
        if (self && !has_status(x, "303")) {
            const char *why = NULL;
            if (has_status(x, "307"))
                why = "Te expulsaron del grupo";
            else if (has_status(x, "301"))
                why = "Te bloquearon en el grupo";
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
        g_hash_table_replace(r->occ, g_strdup(nick), o);
        if (C.cb.muc_occupant)
            C.cb.muc_occupant(r->room, nick, o->show, o->role, o->affil,
                              o->jid, FALSE);
    }
    if (self && !r->joined) {
        r->joined = TRUE;
        r->pending = FALSE;
        if (has_status(x, "201"))
            configure_instant(r);
        if (C.cb.muc_state)
            C.cb.muc_state(r->room, TRUE, NULL);
    }
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* mensajes de la sala                                                 */

gboolean muc_handle_message(xmpp_stanza_t *st)
{
    const char *from = xmpp_stanza_get_from(st);
    const char *type = xmpp_stanza_get_type(st);
    char *bare = bare_of(from), *body;
    MucRoom *r = room_get(bare);
    const char *nick, *id;
    xmpp_stanza_t *c;

    g_free(bare);
    if (!r)
        return FALSE;
    nick = resource_of(from);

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
        if (!body)
            return TRUE;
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
        if (C.cb.muc_message)
            C.cb.muc_message(r->room, nick, body, stanza_time(st, NULL), id,
                             xmpp_stanza_get_id(st), replace_id_of(st),
                             r->nick && !strcmp(nick, r->nick), FALSE);
        xmpp_free(C.ctx, body);
        return TRUE;
    }

    /* mensaje privado de un participante (llega desde sala/apodo) */
    body = xmpp_message_get_body(st);
    if (body && *nick) {
        if (C.cb.muc_message)
            C.cb.muc_message(r->room, nick, body, stanza_time(st, NULL),
                             xmpp_stanza_get_id(st), xmpp_stanza_get_id(st),
                             replace_id_of(st), FALSE, TRUE);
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

void core_bookmark_set(const char *room, const char *name, const char *nick,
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

void core_bookmark_remove(const char *room)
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
