/*
 * RhinoChat - core_block.c: bloqueo de direcciones (XEP-0191).
 *
 * La lista la guarda el servidor: una dirección bloqueada no nos puede
 * mandar nada (ni mensajes ni presencia) y tampoco ve nuestra presencia,
 * en todos los dispositivos de la cuenta. Al conectar se pide la lista;
 * los cambios hechos desde otro dispositivo llegan como "push".
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include "core_priv.h"

static GHashTable *blocked;   /* jid -> 1 */

void block_register_state(void) { core_state_slot(&blocked, sizeof blocked); }

static void ensure(void)
{
    if (!blocked)
        blocked = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
}

static void notify(void)
{
    if (C.cb.blocklist_changed)
        C.cb.blocklist_changed();
}

static void add_items(xmpp_stanza_t *parent, gboolean add)
{
    xmpp_stanza_t *it;
    for (it = xmpp_stanza_get_children(parent); it; it = xmpp_stanza_get_next(it)) {
        const char *jid;
        if (g_strcmp0(xmpp_stanza_get_name(it), "item"))
            continue;
        jid = xmpp_stanza_get_attribute(it, "jid");
        if (!jid)
            continue;
        if (add)
            g_hash_table_replace(blocked, g_strdup(jid), GINT_TO_POINTER(1));
        else
            g_hash_table_remove(blocked, jid);
    }
}

static int list_result(xmpp_stanza_t *reply, gpointer data)
{
    xmpp_stanza_t *bl;
    (void)data;
    ensure();
    if (g_strcmp0(xmpp_stanza_get_type(reply), "result"))
        return 0;
    bl = xmpp_stanza_get_child_by_ns(reply, NS_BLOCKING);
    g_hash_table_remove_all(blocked);
    if (bl)
        add_items(bl, TRUE);
    notify();
    return 0;
}

void block_on_connected(void)
{
    xmpp_stanza_t *iq = xmpp_iq_new(C.ctx, "get", NULL);
    xmpp_stanza_set_id(iq, new_id());
    add_child_release(iq, el("blocklist", NS_BLOCKING));
    send_iq(iq, list_result, NULL, NULL);
}

gboolean block_handle_iq(xmpp_stanza_t *st)
{
    xmpp_stanza_t *b, *u;
    const char *from = xmpp_stanza_get_from(st);
    if (g_strcmp0(xmpp_stanza_get_type(st), "set"))
        return FALSE;
    b = xmpp_stanza_get_child_by_name_and_ns(st, "block", NS_BLOCKING);
    u = xmpp_stanza_get_child_by_name_and_ns(st, "unblock", NS_BLOCKING);
    if (!b && !u)
        return FALSE;
    /* sólo de nuestro propio servidor/cuenta */
    if (from) {
        char *fb = bare_of(from);
        gboolean own = C.own_bare && !strcmp(fb, C.own_bare);
        g_free(fb);
        if (!own) {
            send_release(iq_error(st, "cancel", "forbidden"));
            return TRUE;
        }
    }
    ensure();
    if (b)
        add_items(b, TRUE);
    else if (xmpp_stanza_get_children(u))
        add_items(u, FALSE);
    else
        g_hash_table_remove_all(blocked);   /* <unblock/> vacío: todo */
    send_release(iq_reply(st, "result"));
    notify();
    return TRUE;
}

static int change_result(xmpp_stanza_t *reply, gpointer data)
{
    if (g_strcmp0(xmpp_stanza_get_type(reply), "result")) {
        char *e = stanza_error_text(reply);
        if (C.cb.message_error)
            C.cb.message_error(data, e ? e : "blocking");
        g_free(e);
    }
    return 0;
}

static gboolean change(const char *jid, gboolean block)
{
    xmpp_stanza_t *iq, *op, *item;
    if (!jid || C.state != CORE_CONNECTED)
        return FALSE;
    iq = xmpp_iq_new(C.ctx, "set", NULL);
    xmpp_stanza_set_id(iq, new_id());
    op = el(block ? "block" : "unblock", NS_BLOCKING);
    item = el("item", NULL);
    xmpp_stanza_set_attribute(item, "jid", jid);
    add_child_release(op, item);
    add_child_release(iq, op);
    /* lo marcamos ya; el push del servidor lo confirma */
    ensure();
    if (block)
        g_hash_table_replace(blocked, g_strdup(jid), GINT_TO_POINTER(1));
    else
        g_hash_table_remove(blocked, jid);
    notify();
    send_iq(iq, change_result, g_strdup(jid), g_free);
    return TRUE;
}

gboolean ci_block(const char *jid)   { return change(jid, TRUE); }
gboolean ci_unblock(const char *jid) { return change(jid, FALSE); }

gboolean ci_is_blocked(const char *jid)
{
    return jid && blocked && g_hash_table_contains(blocked, jid);
}

GList *ci_blocked_list(void)
{
    GList *l = blocked ? g_hash_table_get_keys(blocked) : NULL;
    return g_list_sort(l, (GCompareFunc)g_strcmp0);
}
