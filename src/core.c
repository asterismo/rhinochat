/*
 * RhinoChat - cliente XMPP liviano (GTK2 + libstrophe)
 * core.c: conexión, roster, presencia y mensajes 1 a 1.
 * Avatares/vCard/caps en core_pep.c; grupos (MUC) en core_muc.c.
 *
 * libstrophe no tiene hilo propio: lo "bombeamos" desde un temporizador
 * de GLib con xmpp_run_once(). Todo corre en un solo hilo.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include <errno.h>
#include <strophe.h>
#include "core_priv.h"
#include "i18n.h"

#define TICK_MS 40

CoreCtx C;

/* ------------------------------------------------------------------ */
/* utilidades                                                          */

static void res_presence_free(gpointer p)
{
    ResPresence *r = p;
    g_free(r->status);
    g_free(r);
}

char *bare_of(const char *jid)
{
    const char *slash;
    if (!jid)
        return NULL;
    slash = strchr(jid, '/');
    return slash ? g_strndup(jid, slash - jid) : g_strdup(jid);
}

const char *resource_of(const char *jid)
{
    const char *slash = jid ? strchr(jid, '/') : NULL;
    return slash ? slash + 1 : "";
}

xmpp_stanza_t *el(const char *name, const char *ns)
{
    xmpp_stanza_t *s = xmpp_stanza_new(C.ctx);
    xmpp_stanza_set_name(s, name);
    if (ns)
        xmpp_stanza_set_ns(s, ns);
    return s;
}

void add_child_release(xmpp_stanza_t *parent, xmpp_stanza_t *child)
{
    xmpp_stanza_add_child(parent, child);
    xmpp_stanza_release(child);
}

void add_text_child(xmpp_stanza_t *parent, const char *name,
                           const char *text)
{
    xmpp_stanza_t *c = el(name, NULL);
    xmpp_stanza_t *t = xmpp_stanza_new(C.ctx);
    xmpp_stanza_set_text(t, text);
    add_child_release(c, t);
    add_child_release(parent, c);
}

/* texto de un hijo, como string de GLib (g_free) */
char *child_text(xmpp_stanza_t *st, const char *name)
{
    xmpp_stanza_t *c = xmpp_stanza_get_child_by_name(st, name);
    char *t, *r;
    if (!c)
        return NULL;
    t = xmpp_stanza_get_text(c);
    if (!t)
        return NULL;
    r = g_strdup(t);
    xmpp_free(C.ctx, t);
    return r;
}

void send_release(xmpp_stanza_t *st)
{
    if (C.conn && C.state == CORE_CONNECTED)
        xmpp_send(C.conn, st);
    xmpp_stanza_release(st);
}

char *new_id(void)
{
    char *u = xmpp_uuid_gen(C.ctx);
    char *r = g_strdup(u ? u : "rhinochat");
    if (u)
        xmpp_free(C.ctx, u);
    return r;
}

static void set_state(CoreState st, const char *err)
{
    C.state = st;
    if (C.cb.state_changed)
        C.cb.state_changed(st, err);
}

const char *ci_show_label(PresenceShow s)
{
    switch (s) {
    case SHOW_CHAT:      return _("Free for chat");
    case SHOW_AVAILABLE: return _("Available");
    case SHOW_AWAY:      return _("Away");
    case SHOW_XA:        return _("Not available");
    case SHOW_DND:       return _("Do not disturb");
    default:             return _("Offline");
    }
}

static PresenceShow parse_show(const char *s)
{
    if (!s)              return SHOW_AVAILABLE;
    if (!strcmp(s, "chat")) return SHOW_CHAT;
    if (!strcmp(s, "away")) return SHOW_AWAY;
    if (!strcmp(s, "xa"))   return SHOW_XA;
    if (!strcmp(s, "dnd"))  return SHOW_DND;
    return SHOW_AVAILABLE;
}

PresenceShow parse_show_str(const char *s) { return parse_show(s); }

static const char *show_wire(PresenceShow s)
{
    switch (s) {
    case SHOW_CHAT: return "chat";
    case SHOW_AWAY: return "away";
    case SHOW_XA:   return "xa";
    case SHOW_DND:  return "dnd";
    default:        return NULL;
    }
}

/* ------------------------------------------------------------------ */
/* presencia                                                           */

PresenceShow ci_best_presence(const char *bare, const char **status)
{
    GHashTable *res;
    GHashTableIter it;
    gpointer k, v;
    PresenceShow best = SHOW_OFFLINE;
    const char *st = NULL;

    if (status)
        *status = NULL;
    if (!C.presences || !bare)
        return SHOW_OFFLINE;
    res = g_hash_table_lookup(C.presences, bare);
    if (!res)
        return SHOW_OFFLINE;
    g_hash_table_iter_init(&it, res);
    while (g_hash_table_iter_next(&it, &k, &v)) {
        ResPresence *r = v;
        if (r->show > best || (r->show == best && !st)) {
            best = r->show;
            st = r->status;
        }
    }
    if (status)
        *status = st;
    return best;
}

static void clear_presences(void)
{
    GList *keys, *l;
    if (!C.presences)
        return;
    keys = g_hash_table_get_keys(C.presences);
    for (l = keys; l; l = l->next)
        l->data = g_strdup(l->data);
    g_hash_table_remove_all(C.presences);
    for (l = keys; l; l = l->next) {
        if (C.cb.presence_changed)
            C.cb.presence_changed(l->data);
        g_free(l->data);
    }
    g_list_free(keys);
}

static void send_own_presence(void)
{
    xmpp_stanza_t *p = xmpp_presence_new(C.ctx);
    const char *sw = show_wire(C.show);
    if (sw)
        add_text_child(p, "show", sw);
    if (C.status && *C.status)
        add_text_child(p, "status", C.status);
    pep_add_caps(p);
    send_release(p);
}

void ci_set_presence(PresenceShow show, const char *status)
{
    C.show = show;
    g_free(C.status);
    C.status = g_strdup(status);
    if (C.state == CORE_CONNECTED)
        send_own_presence();
}

static int presence_handler(xmpp_conn_t *conn, xmpp_stanza_t *st, void *ud)
{
    const char *from = xmpp_stanza_get_from(st);
    const char *type = xmpp_stanza_get_type(st);
    char *bare;
    (void)conn; (void)ud;

    if (!from)
        return 1;
    if (muc_handle_presence(st))
        return 1;
    bare = bare_of(from);

    if (type && !strcmp(type, "subscribe")) {
        if (C.cb.subscribe_request)
            C.cb.subscribe_request(bare);
    } else if (!type || !strcmp(type, "unavailable")) {
        GHashTable *res = g_hash_table_lookup(C.presences, bare);
        if (!type) {
            ResPresence *r = g_new0(ResPresence, 1);
            char *show = child_text(st, "show");
            r->show = parse_show(show);
            r->status = child_text(st, "status");
            g_free(show);
            if (!res) {
                res = g_hash_table_new_full(g_str_hash, g_str_equal,
                                            g_free, res_presence_free);
                g_hash_table_insert(C.presences, g_strdup(bare), res);
            }
            g_hash_table_replace(res, g_strdup(resource_of(from)), r);
            pep_handle_presence(bare, st);
        } else if (res) {
            g_hash_table_remove(res, resource_of(from));
            if (g_hash_table_size(res) == 0)
                g_hash_table_remove(C.presences, bare);
        }
        if (C.cb.presence_changed)
            C.cb.presence_changed(bare);
    }
    /* subscribed/unsubscribe/unsubscribed: el servidor actualiza el roster
       con un "roster push", que es lo que realmente miramos. */
    g_free(bare);
    return 1;
}

/* ------------------------------------------------------------------ */
/* roster                                                              */

static void handle_roster_query(xmpp_stanza_t *query)
{
    xmpp_stanza_t *item;
    for (item = xmpp_stanza_get_children(query); item;
         item = xmpp_stanza_get_next(item)) {
        const char *name = xmpp_stanza_get_name(item);
        const char *jid, *sub;
        char *group;
        if (!name || strcmp(name, "item"))
            continue;
        jid = xmpp_stanza_get_attribute(item, "jid");
        if (!jid)
            continue;
        sub = xmpp_stanza_get_attribute(item, "subscription");
        if (!sub)
            sub = "none";
        if (!strcmp(sub, "remove")) {
            g_hash_table_remove(C.subs, jid);
            if (C.cb.roster_removed)
                C.cb.roster_removed(jid);
            continue;
        }
        g_hash_table_replace(C.subs, g_strdup(jid), g_strdup(sub));
        group = child_text(item, "group");
        if (C.cb.roster_item)
            C.cb.roster_item(jid, xmpp_stanza_get_attribute(item, "name"),
                             group, sub);
        g_free(group);
    }
}

static void enable_carbons(void)
{
    char *id = new_id();
    xmpp_stanza_t *iq = xmpp_iq_new(C.ctx, "set", id);
    add_child_release(iq, el("enable", NS_CARBONS));
    send_release(iq);
    g_free(id);
}

static int roster_result(xmpp_conn_t *conn, xmpp_stanza_t *st, void *ud)
{
    const char *type = xmpp_stanza_get_type(st);
    (void)conn; (void)ud;
    if (type && !strcmp(type, "result")) {
        xmpp_stanza_t *q = xmpp_stanza_get_child_by_ns(st, NS_ROSTER);
        if (q)
            handle_roster_query(q);
    }
    /* presencia inicial después del roster (RFC 6121 §2.2) */
    send_own_presence();
    enable_carbons();
    pep_on_connected();
    muc_on_connected();
    upload_on_connected();
    omemo_on_connected();
    block_on_connected();
    mam_on_connected();   /* traer lo que llegó mientras no estábamos */
    return 0;
}

static void request_roster(void)
{
    xmpp_stanza_t *iq = xmpp_iq_new(C.ctx, "get", "roster1");
    add_child_release(iq, el("query", NS_ROSTER));
    xmpp_id_handler_add(C.conn, roster_result, "roster1", NULL);
    send_release(iq);
}

void ci_roster_add(const char *bare, const char *name, const char *group)
{
    char *id;
    xmpp_stanza_t *iq, *q, *item, *p;
    if (C.state != CORE_CONNECTED || !bare || !*bare)
        return;
    id = new_id();
    iq = xmpp_iq_new(C.ctx, "set", id);
    q = el("query", NS_ROSTER);
    item = el("item", NULL);
    xmpp_stanza_set_attribute(item, "jid", bare);
    if (name && *name)
        xmpp_stanza_set_attribute(item, "name", name);
    if (group && *group)
        add_text_child(item, "group", group);
    add_child_release(q, item);
    add_child_release(iq, q);
    send_release(iq);
    g_free(id);

    p = xmpp_presence_new(C.ctx);
    xmpp_stanza_set_type(p, "subscribe");
    xmpp_stanza_set_to(p, bare);
    send_release(p);
}

void ci_roster_remove(const char *bare)
{
    char *id;
    xmpp_stanza_t *iq, *q, *item;
    if (C.state != CORE_CONNECTED || !bare)
        return;
    id = new_id();
    iq = xmpp_iq_new(C.ctx, "set", id);
    q = el("query", NS_ROSTER);
    item = el("item", NULL);
    xmpp_stanza_set_attribute(item, "jid", bare);
    xmpp_stanza_set_attribute(item, "subscription", "remove");
    add_child_release(q, item);
    add_child_release(iq, q);
    send_release(iq);
    g_free(id);
}

void ci_subscription_answer(const char *bare, gboolean accept)
{
    xmpp_stanza_t *p;
    const char *sub;
    if (C.state != CORE_CONNECTED || !bare)
        return;
    p = xmpp_presence_new(C.ctx);
    xmpp_stanza_set_type(p, accept ? "subscribed" : "unsubscribed");
    xmpp_stanza_set_to(p, bare);
    send_release(p);

    /* si aceptamos y todavía no vemos su presencia, pedimos suscripción
       recíproca (lo mismo que hace Pidgin al "agregar a la lista") */
    sub = g_hash_table_lookup(C.subs, bare);
    if (accept && (!sub || !strcmp(sub, "none") || !strcmp(sub, "from"))) {
        p = xmpp_presence_new(C.ctx);
        xmpp_stanza_set_type(p, "subscribe");
        xmpp_stanza_set_to(p, bare);
        send_release(p);
    }
}

/* respuesta a un IQ. No usamos xmpp_stanza_reply(): devuelve NULL si la
   stanza no trae "from" (caso normal en los roster push del servidor). */
xmpp_stanza_t *iq_reply(xmpp_stanza_t *st, const char *type)
{
    const char *id = xmpp_stanza_get_id(st), *from = xmpp_stanza_get_from(st);
    xmpp_stanza_t *r = xmpp_iq_new(C.ctx, type, id ? id : "");
    if (from)
        xmpp_stanza_set_to(r, from);
    return r;
}

xmpp_stanza_t *iq_error(xmpp_stanza_t *st, const char *etype,
                               const char *cond)
{
    xmpp_stanza_t *r = iq_reply(st, "error"), *e = el("error", NULL);
    xmpp_stanza_set_attribute(e, "type", etype);
    add_child_release(e, el(cond, NS_STANZAS));
    add_child_release(r, e);
    return r;
}

/* ------------------------------------------------------------------ */
/* IQ: ping, disco, roster push, y error para lo que no entendemos      */

static int iq_handler(xmpp_conn_t *conn, xmpp_stanza_t *st, void *ud)
{
    const char *type = xmpp_stanza_get_type(st);
    const char *from = xmpp_stanza_get_from(st);
    xmpp_stanza_t *reply;
    (void)conn; (void)ud;

    if (!type || (strcmp(type, "get") && strcmp(type, "set")))
        return 1; /* result/error: los manejan los id handlers */
    if (pep_handle_iq(st))
        return 1;
    if (block_handle_iq(st))
        return 1;

    if (!strcmp(type, "get") && xmpp_stanza_get_child_by_ns(st, NS_PING)) {
        send_release(iq_reply(st, "result"));
        return 1;
    }

    if (!strcmp(type, "get") && xmpp_stanza_get_child_by_ns(st, NS_DISCO)) {
        const char *const *features = pep_features();
        xmpp_stanza_t *q = el("query", NS_DISCO), *idn;
        const char *node;
        int i;
        node = xmpp_stanza_get_attribute(
            xmpp_stanza_get_child_by_ns(st, NS_DISCO), "node");
        if (node)
            xmpp_stanza_set_attribute(q, "node", node);
        idn = el("identity", NULL);
        xmpp_stanza_set_attribute(idn, "category", "client");
        xmpp_stanza_set_attribute(idn, "type", "pc");
        xmpp_stanza_set_attribute(idn, "name", "RhinoChat");
        add_child_release(q, idn);
        for (i = 0; features[i]; i++) {
            xmpp_stanza_t *f = el("feature", NULL);
            xmpp_stanza_set_attribute(f, "var", features[i]);
            add_child_release(q, f);
        }
        reply = iq_reply(st, "result");
        add_child_release(reply, q);
        send_release(reply);
        return 1;
    }

    if (!strcmp(type, "set")) {
        xmpp_stanza_t *q = xmpp_stanza_get_child_by_ns(st, NS_ROSTER);
        if (q) {
            /* sólo aceptamos roster push de nuestro propio servidor/cuenta */
            char *fb = bare_of(from);
            if (!from || (C.own_bare && !strcmp(fb, C.own_bare))) {
                handle_roster_query(q);
                send_release(iq_reply(st, "result"));
            } else {
                send_release(iq_error(st, "cancel", "forbidden"));
            }
            g_free(fb);
            return 1;
        }
    }

    send_release(iq_error(st, "cancel", "service-unavailable"));
    return 1;
}

/* ------------------------------------------------------------------ */
/* mensajes                                                            */

gint64 stanza_time(xmpp_stanza_t *st, xmpp_stanza_t *alt)
{
    xmpp_stanza_t *d = xmpp_stanza_get_child_by_ns(st, NS_DELAY);
    if (!d && alt)
        d = xmpp_stanza_get_child_by_ns(alt, NS_DELAY);
    if (d) {
        const char *stamp = xmpp_stanza_get_attribute(d, "stamp");
        if (stamp) {
            GDateTime *dt = g_date_time_new_from_iso8601(stamp, NULL);
            if (dt) {
                gint64 t = g_date_time_to_unix(dt);
                g_date_time_unref(dt);
                return t;
            }
        }
    }
    return g_get_real_time() / G_USEC_PER_SEC;
}

char *stanza_error_text(xmpp_stanza_t *st)
{
    xmpp_stanza_t *err = xmpp_stanza_get_child_by_name(st, "error"), *c;
    char *text = NULL;
    const char *cond = NULL;
    if (!err)
        return g_strdup(_("unknown error"));
    for (c = xmpp_stanza_get_children(err); c; c = xmpp_stanza_get_next(c)) {
        const char *n = xmpp_stanza_get_name(c);
        if (!n)
            continue;
        if (!strcmp(n, "text")) {
            char *t = xmpp_stanza_get_text(c);
            if (t) {
                text = g_strdup(t);
                xmpp_free(C.ctx, t);
            }
        } else if (!cond) {
            cond = n;
        }
    }
    if (text) {
        char *r = g_strdup_printf("%s (%s)", text, cond ? cond : "?");
        g_free(text);
        return r;
    }
    return g_strdup(cond ? cond : _("unknown error"));
}

const char *replace_id_of(xmpp_stanza_t *msg)
{
    xmpp_stanza_t *r = xmpp_stanza_get_child_by_name_and_ns(msg, "replace",
                                                            NS_CORRECT);
    const char *id = r ? xmpp_stanza_get_attribute(r, "id") : NULL;
    return id && *id ? id : NULL;
}

const char *retract_id_of(xmpp_stanza_t *msg)
{
    xmpp_stanza_t *r = xmpp_stanza_get_child_by_name_and_ns(msg, "retract",
                                                            NS_RETRACT);
    const char *id = r ? xmpp_stanza_get_attribute(r, "id") : NULL;
    return id && *id ? id : NULL;
}

/* XEP-0359: el id con que nos van a nombrar (para borrar o corregir) */
void add_origin_id(xmpp_stanza_t *m, const char *id)
{
    xmpp_stanza_t *o = el("origin-id", NS_SID);
    xmpp_stanza_set_attribute(o, "id", id);
    add_child_release(m, o);
}

gboolean ci_send_retract(const char *to_bare, gboolean groupchat,
                           const char *target_id)
{
    xmpp_stanza_t *m, *x;
    char *id;
    if (C.state != CORE_CONNECTED || !to_bare || !target_id || !*target_id)
        return FALSE;
    id = new_id();
    m = xmpp_message_new(C.ctx, groupchat ? "groupchat" : "chat", to_bare, id);
    x = el("retract", NS_RETRACT);
    xmpp_stanza_set_attribute(x, "id", target_id);
    add_child_release(m, x);
    x = el("fallback", NS_FALLBACK);
    xmpp_stanza_set_attribute(x, "for", NS_RETRACT);
    add_child_release(m, x);
    xmpp_message_set_body(m, _("This person attempted to retract a previous "
                               "message, but it's unsupported by your client."));
    add_child_release(m, el("store", NS_HINTS));
    send_release(m);
    g_free(id);
    return TRUE;
}

/* XEP-0444: cada envío lleva el conjunto completo de nuestras reacciones
   a ese mensaje. Van sin cifrar, como en Conversations */
gboolean ci_send_reactions(const char *to_bare, gboolean groupchat,
                           const char *target_id, const char *emojis)
{
    xmpp_stanza_t *m, *x;
    char *id, **v, **p;
    if (C.state != CORE_CONNECTED || !to_bare || !target_id || !*target_id)
        return FALSE;
    id = new_id();
    m = xmpp_message_new(C.ctx, groupchat ? "groupchat" : "chat", to_bare, id);
    x = el("reactions", NS_REACTIONS);
    xmpp_stanza_set_attribute(x, "id", target_id);
    v = g_strsplit(emojis ? emojis : "", "\n", 0);
    for (p = v; *p; p++)
        if (**p)
            add_text_child(x, "reaction", *p);
    g_strfreev(v);
    add_child_release(m, x);
    add_child_release(m, el("store", NS_HINTS));
    add_origin_id(m, id);
    send_release(m);
    g_free(id);
    return TRUE;
}

gboolean handle_reactions(xmpp_stanza_t *msg, xmpp_stanza_t *wrapper,
                          const char *peer, const char *sender, gboolean own)
{
    xmpp_stanza_t *r = xmpp_stanza_get_child_by_name_and_ns(msg, "reactions",
                                                            NS_REACTIONS), *c;
    const char *target;
    GString *e;
    if (!r)
        return FALSE;
    target = xmpp_stanza_get_attribute(r, "id");
    if (!target || !*target || !sender)
        return TRUE;
    e = g_string_new(NULL);
    for (c = xmpp_stanza_get_children(r); c; c = xmpp_stanza_get_next(c)) {
        char *t;
        if (g_strcmp0(xmpp_stanza_get_name(c), "reaction"))
            continue;
        t = xmpp_stanza_get_text(c);
        if (t && *t && g_utf8_strlen(t, -1) <= 16) {   /* un emoji, no un texto */
            if (e->len)
                g_string_append_c(e, '\n');
            g_string_append(e, t);
        }
        if (t)
            xmpp_free(C.ctx, t);
    }
    if (C.cb.reaction)
        C.cb.reaction(peer, sender, target, e->str, own, stanza_time(msg, wrapper));
    g_string_free(e, TRUE);
    return TRUE;
}

/* recibos (XEP-0184) y marcadores (XEP-0333): sólo a contactos de la
   lista, para no confirmarle a desconocidos que estamos conectados */
static gboolean may_confirm(const char *bare)
{
    const char *sub = ci_subscription(bare);
    return sub && (!strcmp(sub, "from") || !strcmp(sub, "both") ||
                   !strcmp(sub, "to"));
}

static void send_receipt(const char *to_full, const char *id)
{
    xmpp_stanza_t *m, *r;
    char *mid = new_id();
    m = xmpp_message_new(C.ctx, "chat", to_full, mid);
    r = el("received", NS_RECEIPTS);
    xmpp_stanza_set_attribute(r, "id", id);
    add_child_release(m, r);
    send_release(m);
    g_free(mid);
}

/* recibos y marcadores que nos llegan */
static void handle_marks(xmpp_stanza_t *msg, const char *peer,
                         gboolean outgoing)
{
    xmpp_stanza_t *c;
    if (!C.cb.receipt)
        return;
    for (c = xmpp_stanza_get_children(msg); c; c = xmpp_stanza_get_next(c)) {
        const char *n = xmpp_stanza_get_name(c), *ns = xmpp_stanza_get_ns(c);
        const char *id = xmpp_stanza_get_attribute(c, "id");
        if (!n || !ns || !id || !*id)
            continue;
        if (!strcmp(n, "received") &&
            (!strcmp(ns, NS_RECEIPTS) || !strcmp(ns, NS_MARKERS)))
            C.cb.receipt(peer, id, 1, outgoing);
        else if (!strcmp(n, "displayed") && !strcmp(ns, NS_MARKERS))
            C.cb.receipt(peer, id, 2, outgoing);
    }
}

static gboolean archived_now;   /* deliver() llamado desde el archivo */
static const char *archived_sid; /* id en el archivo del servidor (MAM) */

static void deliver(xmpp_stanza_t *msg, xmpp_stanza_t *wrapper,
                    gboolean outgoing);

void deliver_archived(xmpp_stanza_t *msg, xmpp_stanza_t *wrapper, gboolean outgoing,
                      const char *archive_id)
{
    archived_now = TRUE;
    archived_sid = archive_id;
    deliver(msg, wrapper, outgoing);
    archived_now = FALSE;
    archived_sid = NULL;
}

/* el id que le puso nuestro servidor al guardarlo (XEP-0359): es el mismo
   que devuelve el archivo (MAM), así un mensaje sin id propio (p.ej. los
   avisos del servidor) no se duplica al traerlo de nuevo */
static const char *server_sid(xmpp_stanza_t *msg)
{
    xmpp_stanza_t *c;
    if (archived_now)
        return archived_sid;
    for (c = xmpp_stanza_get_children(msg); c; c = xmpp_stanza_get_next(c)) {
        const char *by;
        if (g_strcmp0(xmpp_stanza_get_name(c), "stanza-id") ||
            g_strcmp0(xmpp_stanza_get_ns(c), NS_SID))
            continue;
        by = xmpp_stanza_get_attribute(c, "by");
        if (by && C.own_bare && !g_ascii_strcasecmp(by, C.own_bare))
            return xmpp_stanza_get_attribute(c, "id");
    }
    return NULL;
}

/* id con que se guardó: el origin-id (XEP-0359), el id del mensaje o, si
   no tiene ninguno, el que le dio nuestro servidor */
static const char *msg_key_id(xmpp_stanza_t *msg)
{
    xmpp_stanza_t *o = xmpp_stanza_get_child_by_name_and_ns(msg, "origin-id", NS_SID);
    const char *id = o ? xmpp_stanza_get_attribute(o, "id") : NULL;
    if (id && *id)
        return id;
    id = xmpp_stanza_get_id(msg);
    return id && *id ? id : server_sid(msg);
}

static void deliver(xmpp_stanza_t *msg, xmpp_stanza_t *wrapper,
                    gboolean outgoing)
{
    const char *peer_full = outgoing ? xmpp_stanza_get_to(msg)
                                     : xmpp_stanza_get_from(msg);
    const char *type = xmpp_stanza_get_type(msg);
    char *body, *peer;
    CoreMsg m;

    if (type && (!strcmp(type, "groupchat") || !strcmp(type, "headline")))
        return; /* MUC: más adelante */
    peer = peer_full ? bare_of(peer_full)
                     : g_strdup(C.own_bare ? strchr(C.own_bare, '@') + 1 : "");
    if (archived_now && C.cb.seen &&
        ((xmpp_stanza_get_id(msg) && C.cb.seen(peer, xmpp_stanza_get_id(msg), outgoing)) ||
         (msg_key_id(msg) && C.cb.seen(peer, msg_key_id(msg), outgoing)))) {
        /* ya lo tenemos: no descifrar de nuevo (OMEMO no deja) */
        g_free(peer);
        return;
    }
    handle_marks(msg, peer, outgoing);
    if (handle_reactions(msg, wrapper, peer, outgoing ? C.own_bare : peer,
                         outgoing)) {
        g_free(peer);
        return;
    }
    if (retract_id_of(msg)) {
        /* borrado para todos: no mostrar el texto de reemplazo */
        if (C.cb.retract)
            C.cb.retract(peer, NULL, retract_id_of(msg), outgoing, FALSE);
        g_free(peer);
        return;
    }
    memset(&m, 0, sizeof m);
    {
        /* OMEMO: el texto real va cifrado; el <body> es sólo un aviso para
           clientes sin OMEMO */
        xmpp_stanza_t *encx = xmpp_stanza_get_child_by_name_and_ns(msg,
                                  "encrypted", NS_OMEMO_LEGACY);
        if (encx) {
            char *err = NULL, *plain;
            /* lo mandamos nosotros desde otro dispositivo: el remitente
               somos nosotros */
            plain = omemo_decrypt(encx, outgoing ? C.own_bare : peer,
                                  &m.encryption, &err);
            if (!plain && (m.encryption == CORE_ENC_NONE ||
                           m.encryption == CORE_ENC_DUPLICATE)) {
                g_free(err);
                g_free(peer);
                return;     /* sólo claves, o ya visto */
            }
            if (!plain)
                plain = g_strdup_printf(_("[OMEMO encrypted message that could "
                                          "not be read: %s]"), err ? err : "?");
            g_free(err);
            body = xmpp_alloc(C.ctx, strlen(plain) + 1);
            strcpy(body, plain);
            g_free(plain);
        } else {
            body = xmpp_message_get_body(msg);
        }
    }
    if (!body) {
        g_free(peer);
        return; /* chat states, recibos, etc. */
    }
    m.peer = peer;
    m.resource = resource_of(peer_full);
    m.body = body;
    m.id = xmpp_stanza_get_id(msg) && *xmpp_stanza_get_id(msg)
           ? xmpp_stanza_get_id(msg) : msg_key_id(msg);
    m.archived = archived_now;
    m.replace_id = replace_id_of(msg);
    m.outgoing = outgoing;
    m.markable = xmpp_stanza_get_child_by_name_and_ns(msg, "markable",
                                                      NS_MARKERS) != NULL;
    m.ts = stanza_time(msg, wrapper);

    /* XEP-0184: confirmar la recepción si lo piden (no a copias nuestras) */
    if (!archived_now && !outgoing && m.id && *m.id && peer_full && strchr(peer_full, '/') &&
        xmpp_stanza_get_child_by_name_and_ns(msg, "request", NS_RECEIPTS) &&
        may_confirm(peer) && C.state == CORE_CONNECTED)
        send_receipt(peer_full, m.id);

    if (C.cb.message)
        C.cb.message(&m);
    xmpp_free(C.ctx, body);
    g_free(peer);
}

static int message_handler(xmpp_conn_t *conn, xmpp_stanza_t *st, void *ud)
{
    const char *type = xmpp_stanza_get_type(st);
    const char *from = xmpp_stanza_get_from(st);
    xmpp_stanza_t *carbon;
    (void)conn; (void)ud;

    if (type && !strcmp(type, "error")) {
        char *bare = bare_of(from), *txt = stanza_error_text(st);
        if (C.cb.message_error)
            C.cb.message_error(bare, txt);
        g_free(bare);
        g_free(txt);
        return 1;
    }

    if (pep_handle_event(st) || mam_handle_message(st) || muc_handle_message(st))
        return 1;

    carbon = xmpp_stanza_get_child_by_name_and_ns(st, "received", NS_CARBONS);
    if (!carbon)
        carbon = xmpp_stanza_get_child_by_name_and_ns(st, "sent", NS_CARBONS);
    if (carbon) {
        /* XEP-0280 §11: un carbon sólo es válido si viene de nuestra
           propia cuenta; si no, alguien intenta falsificar mensajes */
        char *fb = bare_of(from);
        gboolean ok = from && C.own_bare && !strcmp(fb, C.own_bare);
        g_free(fb);
        if (ok) {
            xmpp_stanza_t *fwd = xmpp_stanza_get_child_by_name_and_ns(
                carbon, "forwarded", NS_FORWARD);
            xmpp_stanza_t *inner = fwd ? xmpp_stanza_get_child_by_name(
                                             fwd, "message") : NULL;
            if (inner)
                deliver(inner, fwd,
                        !strcmp(xmpp_stanza_get_name(carbon), "sent"));
        }
        return 1;
    }

    deliver(st, NULL, FALSE);
    return 1;
}

const char *ci_send_message(const char *to_bare, const char *body,
                              const char *replace_id)
{
    char *id;
    xmpp_stanza_t *m, *x;
    if (C.state != CORE_CONNECTED || !to_bare || !body)
        return NULL;
    id = new_id();
    m = xmpp_message_new(C.ctx, "chat", to_bare, id);
    xmpp_message_set_body(m, body);
    add_origin_id(m, id);
    add_child_release(m, el("request", NS_RECEIPTS));
    add_child_release(m, el("markable", NS_MARKERS));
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

void ci_send_displayed(const char *to_bare, const char *id)
{
    xmpp_stanza_t *m, *d;
    char *mid;
    if (C.state != CORE_CONNECTED || !to_bare || !id || !*id ||
        !may_confirm(to_bare))
        return;
    mid = new_id();
    m = xmpp_message_new(C.ctx, "chat", to_bare, mid);
    d = el("displayed", NS_MARKERS);
    xmpp_stanza_set_attribute(d, "id", id);
    add_child_release(m, d);
    /* que el servidor lo guarde si el contacto está desconectado */
    add_child_release(m, el("store", NS_HINTS));
    send_release(m);
    g_free(mid);
}

/* ------------------------------------------------------------------ */
/* IQ con respuesta asíncrona                                          */

typedef struct {
    char *id;
    IqFn fn;
    gpointer data;
    GDestroyNotify free_fn;
} IqReq;

static void iq_req_free(gpointer p)
{
    IqReq *r = p;
    if (r->free_fn && r->data)
        r->free_fn(r->data);
    g_free(r->id);
    g_free(r);
}

static int iq_req_handler(xmpp_conn_t *conn, xmpp_stanza_t *st, void *ud)
{
    IqReq *r = ud;
    (void)conn;
    if (r->fn)
        r->fn(st, r->data);
    g_ptr_array_remove(C.pending, r); /* libera r y sus datos */
    return 0;
}

void send_iq(xmpp_stanza_t *iq, IqFn fn, gpointer data, GDestroyNotify free_fn)
{
    IqReq *r;
    const char *id;
    if (!C.conn || C.state != CORE_CONNECTED) {
        if (free_fn && data)
            free_fn(data);
        xmpp_stanza_release(iq);
        return;
    }
    id = xmpp_stanza_get_id(iq);
    if (!id) {
        char *nid = new_id();
        xmpp_stanza_set_id(iq, nid);
        g_free(nid);
        id = xmpp_stanza_get_id(iq);
    }
    r = g_new0(IqReq, 1);
    r->id = g_strdup(id);
    r->fn = fn;
    r->data = data;
    r->free_fn = free_fn;
    g_ptr_array_add(C.pending, r);
    xmpp_id_handler_add(C.conn, iq_req_handler, r->id, r);
    send_release(iq);
}

const char *ci_subscription(const char *bare)
{
    return bare && C.subs ? g_hash_table_lookup(C.subs, bare) : NULL;
}

GList *ci_resources(const char *bare)
{
    GHashTable *res = bare && C.presences
        ? g_hash_table_lookup(C.presences, bare) : NULL;
    GList *keys, *l, *out = NULL;
    if (!res)
        return NULL;
    keys = g_hash_table_get_keys(res);
    for (l = keys; l; l = l->next)
        out = g_list_prepend(out, g_strdup(l->data));
    g_list_free(keys);
    return g_list_sort(out, (GCompareFunc)g_strcmp0);
}

PresenceShow ci_resource_presence(const char *bare, const char *resource,
                                    const char **status)
{
    GHashTable *res = bare && C.presences
        ? g_hash_table_lookup(C.presences, bare) : NULL;
    ResPresence *r = res ? g_hash_table_lookup(res, resource) : NULL;
    if (status)
        *status = r ? r->status : NULL;
    return r ? r->show : SHOW_OFFLINE;
}

/* ------------------------------------------------------------------ */
/* conexión                                                            */

static gboolean tick(gpointer ud)
{
    (void)ud;
    if (!C.ctx)
        return G_SOURCE_CONTINUE;
    if (C.in_run)
        return G_SOURCE_CONTINUE; /* evita reentrar si la UI anida un loop */
    C.in_run = TRUE;
    xmpp_run_once(C.ctx, 1);
    C.in_run = FALSE;
    if (C.cert_reject && C.conn) {
        C.cert_reject = FALSE;
        xmpp_disconnect(C.conn);
    }
    return G_SOURCE_CONTINUE;
}

/* keep_sm: si la conexión se cortó sola, guardar su estado de Stream
   Management (XEP-0198) para reanudarla en el próximo intento: el servidor
   reenvía lo que no llegó y libstrophe reenvía lo que mandamos sin acuse.
   El estado vive en el contexto, así que el contexto se conserva. */
static void teardown_ex(gboolean keep_sm)
{
    if (C.tick_id) {
        g_source_remove(C.tick_id);
        C.tick_id = 0;
    }
    if (C.conn) {
        if (keep_sm && !C.sm && xmpp_conn_is_disconnected(C.conn))
            C.sm = xmpp_conn_get_sm_state(C.conn);
        xmpp_conn_release(C.conn);
        C.conn = NULL;
    }
    if (C.pending)
        g_ptr_array_set_size(C.pending, 0);
    if (!C.sm && C.ctx) {
        xmpp_ctx_free(C.ctx);
        C.ctx = NULL;
    }
}

static void teardown(void)
{
    if (C.sm) {
        xmpp_free_sm_state(C.sm);
        C.sm = NULL;
    }
    teardown_ex(FALSE);
}

static void clear_cert(void)
{
    g_clear_pointer(&C.cert_sha256, g_free);
    g_clear_pointer(&C.cert_subject, g_free);
    g_clear_pointer(&C.cert_issuer, g_free);
    g_clear_pointer(&C.cert_reason, g_free);
}

static gboolean reconnect_cb(gpointer ud);

/* ------------------------------------------------------------------ */
/* mantener viva la conexión: ping al servidor (XEP-0199)               */
/*                                                                     */
/* Si la red se cae sin avisar (wifi, router, suspensión), TCP puede    */
/* tardar muchísimo en darse cuenta. Cada minuto se le hace un ping al  */
/* servidor; si no contesta al siguiente, la conexión está muerta: se   */
/* corta y se reconecta. Si el reloj saltó (la PC estuvo suspendida),  */
/* se chequea enseguida.                                               */

#ifndef KEEPALIVE_S
#define KEEPALIVE_S 60
#endif

static int ping_reply(xmpp_stanza_t *reply, gpointer data)
{
    (void)reply; (void)data;
    C.ping_pending = FALSE;   /* cualquier respuesta, aun un error, sirve */
    return 0;
}

static void send_ping(void)
{
    xmpp_stanza_t *iq, *ping;
    char *id;
    if (C.state != CORE_CONNECTED || !C.own_bare)
        return;
    id = new_id();
    iq = xmpp_iq_new(C.ctx, "get", id);
    xmpp_stanza_set_to(iq, strchr(C.own_bare, '@') + 1);
    ping = el("ping", NS_PING);
    add_child_release(iq, ping);
    C.ping_pending = TRUE;
    send_iq(iq, ping_reply, NULL, NULL);
    g_free(id);
}

static void connection_dead(void)
{
    g_free(C.disconnect_reason);
    C.disconnect_reason = g_strdup(_("The server stopped answering"));
    if (C.conn)
        xmpp_disconnect(C.conn);
}

static gboolean wake_check_cb(gpointer ud)
{
    (void)ud;
    if (C.state == CORE_CONNECTED && C.ping_pending)
        connection_dead();
    return G_SOURCE_REMOVE;
}

static gboolean keepalive_cb(gpointer ud)
{
    gint64 now = g_get_real_time() / G_USEC_PER_SEC;
    gboolean jumped = C.last_keepalive && now - C.last_keepalive > 3 * KEEPALIVE_S;
    (void)ud;
    C.last_keepalive = now;
    if (C.state != CORE_CONNECTED)
        return G_SOURCE_CONTINUE;
    if (C.ping_pending && !jumped) {
        connection_dead();
        return G_SOURCE_CONTINUE;
    }
    send_ping();
    if (jumped)   /* volvió de una suspensión: ver enseguida si sigue viva */
        g_timeout_add_seconds(15, wake_check_cb, NULL);
    return G_SOURCE_CONTINUE;
}

static void keepalive_start(void)
{
    if (C.keepalive_id)
        g_source_remove(C.keepalive_id);
    C.ping_pending = FALSE;
    C.last_keepalive = g_get_real_time() / G_USEC_PER_SEC;
    C.keepalive_id = g_timeout_add_seconds(KEEPALIVE_S, keepalive_cb, NULL);
}

static void keepalive_stop(void)
{
    if (C.keepalive_id)
        g_source_remove(C.keepalive_id);
    C.keepalive_id = 0;
    C.ping_pending = FALSE;
}

/* la UI puede pedir un chequeo ya (p.ej. volvió la red) */
void ci_check_connection(void)
{
    if (C.state == CORE_CONNECTED) {
        send_ping();
        g_timeout_add_seconds(15, wake_check_cb, NULL);
    } else if (C.state == CORE_DISCONNECTED && C.want_online && C.reconnect_id) {
        g_source_remove(C.reconnect_id);
        C.reconnect_id = 0;
        reconnect_cb(NULL);
    }
}

static gboolean after_disconnect(gpointer ud)
{
    char *reason = C.disconnect_reason;
    (void)ud;
    keepalive_stop();
    C.idle_id = 0;
    C.disconnect_reason = NULL;
    /* corte no pedido: conservar la sesión para reanudarla */
    teardown_ex(C.want_online && !C.user_disconnect && !C.auth_failed &&
                !C.no_reconnect && !C.cert_sha256);
    clear_presences();
    muc_on_disconnected();
    mam_on_disconnected();
    upload_on_disconnected();
    omemo_on_disconnected();
    g_clear_pointer(&C.own_bare, g_free);
    set_state(CORE_DISCONNECTED, reason);

    if (C.cert_sha256) {
        if (C.cb.cert_failed)
            C.cb.cert_failed(C.cert_sha256, C.cert_subject, C.cert_issuer,
                             C.cert_reason);
        clear_cert();
        C.want_online = FALSE;
    } else if (C.auth_failed || C.no_reconnect || C.user_disconnect) {
        C.want_online = FALSE;
    } else if (C.want_online && !C.reconnect_id) {
        /* se cortó (o no se pudo conectar): reintentar siempre, cada vez
           más espaciado (5, 10, 20, 40 s y después cada minuto) */
        /* primero el reintento: la etiqueta se corta al final */
        char *retry = g_strdup_printf(_("Reconnecting in %d s…"), C.reconnect_delay);
        char *msg = g_strdup_printf("%s %s", retry,
                                    reason ? reason : _("Connection lost"));
        g_free(retry);
        set_state(CORE_DISCONNECTED, msg);
        g_free(msg);
        C.reconnect_id = g_timeout_add_seconds(C.reconnect_delay,
                                               reconnect_cb, NULL);
        C.reconnect_delay = MIN(C.reconnect_delay * 2, 60);
    }
    g_free(reason);
    return G_SOURCE_REMOVE;
}

static const char *stream_error_desc(xmpp_stream_error_t *se)
{
    switch (se->type) {
    case XMPP_SE_CONFLICT:       return _("Session replaced by another "
                                          "connection with the same "
                                          "resource");
    case XMPP_SE_NOT_AUTHORIZED: return _("Not authorized");
    case XMPP_SE_HOST_UNKNOWN:   return _("The server does not host that domain");
    case XMPP_SE_SYSTEM_SHUTDOWN:return _("The server is shutting down");
    case XMPP_SE_POLICY_VIOLATION: return _("Server policy violation");
    case XMPP_SE_CONN_TIMEOUT:   return _("Connection timed out");
    default:                     return _("XMPP stream error");
    }
}

static void conn_handler(xmpp_conn_t *conn, xmpp_conn_event_t ev, int error,
                         xmpp_stream_error_t *se, void *ud)
{
    (void)ud;
    if (ev == XMPP_CONN_CONNECT && C.cert_sha256) {
        xmpp_disconnect(conn); /* nunca debería pasar: no mandamos contraseña */
        return;
    }
    if (ev == XMPP_CONN_CONNECT) {
        const char *bound = xmpp_conn_get_bound_jid(conn);
        C.was_connected = TRUE;
        C.reconnect_delay = 5;
        g_free(C.own_bare);
        C.own_bare = bare_of(bound ? bound : C.acc.jid);
        xmpp_handler_add(conn, message_handler, NULL, "message", NULL, NULL);
        xmpp_handler_add(conn, presence_handler, NULL, "presence", NULL, NULL);
        xmpp_handler_add(conn, iq_handler, NULL, "iq", NULL, NULL);
        set_state(CORE_CONNECTED, NULL);
        request_roster();
        keepalive_start();
        return;
    }

    /* XMPP_CONN_DISCONNECT o XMPP_CONN_FAIL */
    g_free(C.disconnect_reason);
    if (C.cert_sha256) {
        C.disconnect_reason = g_strdup(_("Untrusted server certificate"));
    } else if (se) {
        if (se->type == XMPP_SE_CONFLICT)
            C.no_reconnect = TRUE;
        if (se->type == XMPP_SE_CONFLICT)
            /* el texto del servidor ("Replaced by new connection") no
               agrega nada; mejor decir qué pasó y qué hacer */
            C.disconnect_reason = g_strdup_printf(
                _("Disconnected: another client logged in with the same "
                  "resource (\"%s\") and took over this session. Is RhinoChat "
                  "open on another computer? Use Reconnect in Accounts."),
                C.acc.resource ? C.acc.resource : "");
        else
            C.disconnect_reason = se->text
                ? g_strdup_printf("%s: %s", stream_error_desc(se), se->text)
                : g_strdup(stream_error_desc(se));
    } else if (error < 0) {
        /* errores internos de libstrophe (p.ej. no se pudo resolver o
           conectar): un mensaje entendible en lugar de "Unknown error" */
        C.disconnect_reason = g_strdup(_("Could not connect to the server "
                                         "(is it down, or is there no "
                                         "network?)"));
    } else if (error) {
        C.disconnect_reason = g_strdup(g_strerror(error));
    } else if (!C.was_connected && !C.user_disconnect) {
        C.auth_failed = TRUE;
        C.disconnect_reason =
            g_strdup(_("Could not log in (wrong user name or password?)"));
    } else {
        C.disconnect_reason = NULL;
    }
    /* no liberamos el contexto dentro de un callback de libstrophe */
    if (!C.idle_id)
        C.idle_id = g_idle_add(after_disconnect, NULL);
}

/*
 * Certificado no verificable.
 *
 * Lo "correcto" sería devolver 0, pero libstrophe 0.13.0 tiene un bug que
 * provoca un segfault en ese camino (se reproduce con un programa mínimo,
 * con o sin este manejador). Para no depender de la versión instalada:
 * aceptamos el handshake, pero ANTES de que libstrophe autentique le
 * borramos la contraseña a la conexión, de modo que nunca viaja por un
 * canal no verificado, y cortamos la conexión al volver de xmpp_run_once().
 * Después la UI muestra la huella y el usuario decide.
 */
static int certfail_handler(const xmpp_tlscert_t *cert, const char *const errmsg)
{
    const char *fp = xmpp_tlscert_get_string(cert, XMPP_CERT_FINGERPRINT_SHA256);
    if (fp && C.acc.pinned_cert && !g_ascii_strcasecmp(fp, C.acc.pinned_cert))
        return 1; /* el usuario ya aceptó exactamente este certificado */
    clear_cert();
    C.cert_sha256 = g_strdup(fp ? fp : "?");
    C.cert_subject = g_strdup(xmpp_tlscert_get_string(cert, XMPP_CERT_SUBJECT));
    C.cert_issuer = g_strdup(xmpp_tlscert_get_string(cert, XMPP_CERT_ISSUER));
    C.cert_reason = g_strdup(errmsg);
    if (C.conn)
        xmpp_conn_set_pass(C.conn, "");
    C.cert_reject = TRUE;
    return 1;
}

static void account_free_fields(CoreAccount *a)
{
    g_free(a->jid);
    if (a->password) {
        memset(a->password, 0, strlen(a->password));
        g_free(a->password);
    }
    g_free(a->resource);
    g_free(a->host);
    g_free(a->pinned_cert);
    memset(a, 0, sizeof *a);
}

static gboolean start_connection(void)
{
    char *full;
    if (C.sm)
        teardown_ex(FALSE);   /* deja el contexto: el estado SM vive en él */
    else
        teardown();
    clear_cert();
    if (!C.ctx)
        C.ctx = xmpp_ctx_new(NULL, C.debug
                             ? xmpp_get_default_logger(XMPP_LEVEL_DEBUG) : NULL);
    C.conn = xmpp_conn_new(C.ctx);
    xmpp_conn_set_flags(C.conn, XMPP_CONN_FLAG_MANDATORY_TLS);
    if (C.sm) {
        if (xmpp_conn_set_sm_state(C.conn, C.sm) != XMPP_EOK)
            xmpp_free_sm_state(C.sm);
        C.sm = NULL;   /* ahora es de la conexión */
    }
    full = (C.acc.resource && *C.acc.resource)
        ? g_strdup_printf("%s/%s", C.acc.jid, C.acc.resource)
        : g_strdup(C.acc.jid);
    xmpp_conn_set_jid(C.conn, full);
    g_free(full);
    xmpp_conn_set_pass(C.conn, C.acc.password ? C.acc.password : "");
    xmpp_conn_set_certfail_handler(C.conn, certfail_handler);
    xmpp_conn_set_sockopt_callback(C.conn, xmpp_sockopt_cb_keepalive);

    C.was_connected = FALSE;
    C.no_reconnect = FALSE;
    C.auth_failed = FALSE;
    C.cert_reject = FALSE;
    C.user_disconnect = FALSE;
    if (xmpp_connect_client(C.conn,
                            (C.acc.host && *C.acc.host) ? C.acc.host : NULL,
                            C.acc.port, conn_handler, NULL) != XMPP_EOK) {
        teardown();
        set_state(CORE_DISCONNECTED, _("Could not start the connection"));
        return FALSE;
    }
    C.tick_id = g_timeout_add(TICK_MS, tick, NULL);
    set_state(CORE_CONNECTING, NULL);
    return TRUE;
}

static gboolean reconnect_cb(gpointer ud)
{
    (void)ud;
    C.reconnect_id = 0;
    if (C.state == CORE_DISCONNECTED && C.acc.jid)
        start_connection();
    return G_SOURCE_REMOVE;
}

gboolean ci_connect(const CoreAccount *acc, PresenceShow show,
                      const char *status)
{
    if (!acc || !acc->jid || !strchr(acc->jid, '@'))
        return FALSE;
    if (C.reconnect_id) {
        g_source_remove(C.reconnect_id);
        C.reconnect_id = 0;
    }
    if (C.sm && g_strcmp0(C.acc.jid, acc->jid)) {
        /* otra cuenta: la sesión guardada no sirve */
        teardown();
    }
    account_free_fields(&C.acc);
    C.acc.jid = g_strdup(acc->jid);
    C.acc.password = g_strdup(acc->password);
    C.acc.resource = g_strdup(acc->resource);
    C.acc.host = g_strdup(acc->host);
    C.acc.port = acc->port;
    C.acc.pinned_cert = g_strdup(acc->pinned_cert);
    C.reconnect_delay = 5;
    C.want_online = TRUE;
    C.show = show == SHOW_OFFLINE ? SHOW_AVAILABLE : show;
    g_free(C.status);
    C.status = g_strdup(status);
    return start_connection();
}

void ci_disconnect(void)
{
    C.user_disconnect = TRUE;
    C.want_online = FALSE;
    if (C.reconnect_id) {
        g_source_remove(C.reconnect_id);
        C.reconnect_id = 0;
    }
    if (C.conn && C.state != CORE_DISCONNECTED) {
        if (C.state == CORE_CONNECTED) {
            xmpp_stanza_t *p = xmpp_presence_new(C.ctx);
            xmpp_stanza_set_type(p, "unavailable");
            xmpp_send(C.conn, p);
            xmpp_stanza_release(p);
        }
        xmpp_disconnect(C.conn);
    }
}

CoreState ci_get_state(void) { return C.state; }
gboolean ci_auth_failed(void) { return C.auth_failed; }
const char *ci_own_bare(void) { return C.own_bare; }

void ci_init(const CoreCallbacks *cb, gboolean debug)
{
    memset(&C, 0, sizeof C);
    C.cb = *cb;
    C.debug = debug;
    C.reconnect_delay = 5;
    C.presences = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
                                        (GDestroyNotify)g_hash_table_destroy);
    C.subs = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    C.pending = g_ptr_array_new_with_free_func(iq_req_free);
    muc_init();
}

void ci_shutdown(void)
{
    int i;
    memset(&C.cb, 0, sizeof C.cb); /* la UI ya se está destruyendo */
    if (C.reconnect_id)
        g_source_remove(C.reconnect_id);
    keepalive_stop();
    if (C.conn && C.state != CORE_DISCONNECTED) {
        /* despedida prolija: presencia unavailable y cierre de flujo */
        ci_disconnect();
        for (i = 0; i < 10 && C.ctx; i++)
            xmpp_run_once(C.ctx, 20);
    }
    if (C.idle_id)
        g_source_remove(C.idle_id);
    teardown();
    account_free_fields(&C.acc);
    g_free(C.status);
    g_free(C.own_bare);
    g_free(C.disconnect_reason);
    clear_cert();
    g_hash_table_destroy(C.presences);
    g_hash_table_destroy(C.subs);
    g_ptr_array_free(C.pending, TRUE);
    muc_free();
    g_free(C.caps_ver);
    memset(&C, 0, sizeof C);
}

void core_register_state(void)
{
    core_state_slot(&C, sizeof C);
}
