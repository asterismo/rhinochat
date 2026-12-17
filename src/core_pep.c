/*
 * RhinoChat - core_pep.c: capacidades (XEP-0115), versión (XEP-0092),
 * información pública vCard (XEP-0054) y avatares por PEP (XEP-0084)
 * y por vCard (XEP-0153).
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include "core_priv.h"

/* lista ordenada (requisito del hash de caps) */
static const char *const features[] = {
    "eu.siacs.conversations.axolotl.devicelist+notify",
    "http://jabber.org/protocol/caps",
    "http://jabber.org/protocol/disco#info",
    "http://jabber.org/protocol/muc",
    "jabber:iq:version",
    "urn:xmpp:avatar:metadata+notify",
    "urn:xmpp:bookmarks:1+notify",
    "urn:xmpp:chat-markers:0",
    "urn:xmpp:message-correct:0",
    "urn:xmpp:message-retract:1",
    "urn:xmpp:ping",
    "urn:xmpp:reactions:0",
    "urn:xmpp:receipts",
    NULL
};

#define IDENTITY "client/pc//RhinoChat"

const char *const *pep_features(void) { return features; }

/* XEP-0115 §5.1: S = identidad '<' + cada feature '<' ; ver = b64(sha1(S)) */
static const char *caps_ver(void)
{
    if (!C.caps_ver) {
        GString *s = g_string_new(IDENTITY "<");
        GChecksum *ck = g_checksum_new(G_CHECKSUM_SHA1);
        guint8 dig[20];
        gsize len = sizeof dig;
        int i;
        for (i = 0; features[i]; i++)
            g_string_append_printf(s, "%s<", features[i]);
        g_checksum_update(ck, (const guchar *)s->str, s->len);
        g_checksum_get_digest(ck, dig, &len);
        C.caps_ver = g_base64_encode(dig, len);
        g_checksum_free(ck);
        g_string_free(s, TRUE);
    }
    return C.caps_ver;
}

void pep_add_caps(xmpp_stanza_t *p)
{
    xmpp_stanza_t *c = el("c", NS_CAPS);
    xmpp_stanza_set_attribute(c, "hash", "sha-1");
    xmpp_stanza_set_attribute(c, "node", CAPS_NODE);
    xmpp_stanza_set_attribute(c, "ver", caps_ver());
    add_child_release(p, c);
}

/* ------------------------------------------------------------------ */

gboolean pep_handle_iq(xmpp_stanza_t *st)
{
    const char *type = xmpp_stanza_get_type(st);
    if (!strcmp(type, "get") && xmpp_stanza_get_child_by_ns(st, NS_VERSION)) {
        xmpp_stanza_t *r = iq_reply(st, "result"), *q = el("query", NS_VERSION);
        add_text_child(q, "name", "RhinoChat");
        add_text_child(q, "version", RHINO_CORE_VERSION);
        add_child_release(r, q);
        send_release(r);
        return TRUE;
    }
    return FALSE;
}

void pep_handle_presence(const char *bare, xmpp_stanza_t *st)
{
    xmpp_stanza_t *x = xmpp_stanza_get_child_by_name_and_ns(st, "x",
                                                            NS_VCARD_UPDATE);
    xmpp_stanza_t *photo;
    char *hash = NULL;
    if (!x)
        return;
    photo = xmpp_stanza_get_child_by_name(x, "photo");
    if (!photo)
        return; /* <x/> vacío: el cliente todavía no sabe su avatar */
    hash = xmpp_stanza_get_text(photo);
    if (C.cb.avatar_hint)
        C.cb.avatar_hint(bare, hash ? g_strstrip(hash) : "", AVATAR_SRC_VCARD);
    if (hash)
        xmpp_free(C.ctx, hash);
}

/* metadata de avatar: <item id=sha1><metadata><info .../></metadata></item> */
static void avatar_meta_item(const char *bare, xmpp_stanza_t *item)
{
    const char *id = xmpp_stanza_get_attribute(item, "id");
    xmpp_stanza_t *meta = xmpp_stanza_get_child_by_name_and_ns(item, "metadata",
                                                               NS_AVATAR_META);
    gboolean has = meta && xmpp_stanza_get_child_by_name(meta, "info");
    if (C.cb.avatar_hint && meta)
        C.cb.avatar_hint(bare, (has && id) ? id : "", AVATAR_SRC_PEP);
}

gboolean pep_handle_event(xmpp_stanza_t *msg)
{
    xmpp_stanza_t *ev = xmpp_stanza_get_child_by_name_and_ns(msg, "event",
                                                             NS_PUBSUB_EVENT);
    xmpp_stanza_t *items;
    const char *node, *from;
    char *bare;
    if (!ev)
        return FALSE;
    items = xmpp_stanza_get_child_by_name(ev, "items");
    node = items ? xmpp_stanza_get_attribute(items, "node") : NULL;
    from = xmpp_stanza_get_from(msg);
    bare = from ? bare_of(from) : g_strdup(C.own_bare);
    if (node && !strcmp(node, NS_AVATAR_META)) {
        xmpp_stanza_t *it = xmpp_stanza_get_child_by_name(items, "item");
        if (it)
            avatar_meta_item(bare, it);
    } else if (node && omemo_handle_event(bare, items)) {
        /* lista de dispositivos OMEMO */
    } else if (node && !strcmp(node, NS_BOOKMARKS)) {
        /* sólo aceptamos marcadores de nuestra propia cuenta */
        if (!g_strcmp0(bare, C.own_bare))
            muc_bookmarks_event(items);
    }
    g_free(bare);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* pedidos                                                             */

typedef struct {
    char *jid;
    char *hash;
} Req;

static void req_free(gpointer p)
{
    Req *r = p;
    g_free(r->jid);
    g_free(r->hash);
    g_free(r);
}

static Req *req_new(const char *jid, const char *hash)
{
    Req *r = g_new0(Req, 1);
    r->jid = g_strdup(jid);
    r->hash = g_strdup(hash);
    return r;
}

static gboolean is_result(xmpp_stanza_t *st)
{
    return !g_strcmp0(xmpp_stanza_get_type(st), "result");
}

static xmpp_stanza_t *pubsub_items_iq(const char *to, const char *node,
                                      const char *item_id, const char *max)
{
    xmpp_stanza_t *iq = xmpp_iq_new(C.ctx, "get", NULL);
    xmpp_stanza_t *ps = el("pubsub", NS_PUBSUB), *items = el("items", NULL);
    if (to)
        xmpp_stanza_set_to(iq, to);
    xmpp_stanza_set_attribute(items, "node", node);
    if (max)
        xmpp_stanza_set_attribute(items, "max_items", max);
    if (item_id) {
        xmpp_stanza_t *it = el("item", NULL);
        xmpp_stanza_set_attribute(it, "id", item_id);
        add_child_release(items, it);
    }
    add_child_release(ps, items);
    add_child_release(iq, ps);
    return iq;
}

/* primer <item> de una respuesta pubsub, o NULL */
static xmpp_stanza_t *first_item(xmpp_stanza_t *st)
{
    xmpp_stanza_t *ps = xmpp_stanza_get_child_by_name_and_ns(st, "pubsub",
                                                             NS_PUBSUB);
    xmpp_stanza_t *items = ps ? xmpp_stanza_get_child_by_name(ps, "items") : NULL;
    return items ? xmpp_stanza_get_child_by_name(items, "item") : NULL;
}

/* --- metadata de avatar --- */
static int meta_result(xmpp_stanza_t *st, gpointer data)
{
    Req *r = data;
    xmpp_stanza_t *it;
    if (is_result(st) && (it = first_item(st)))
        avatar_meta_item(r->jid, it);
    return 0;
}

void ci_fetch_avatar_meta(const char *bare)
{
    if (C.state != CORE_CONNECTED || !bare)
        return;
    send_iq(pubsub_items_iq(bare, NS_AVATAR_META, NULL, "1"),
            meta_result, req_new(bare, NULL), req_free);
}

/* --- datos de avatar --- */
static int data_result(xmpp_stanza_t *st, gpointer data)
{
    Req *r = data;
    xmpp_stanza_t *it, *d;
    char *b64;
    if (!is_result(st) || !(it = first_item(st)))
        return 0;
    d = xmpp_stanza_get_child_by_name_and_ns(it, "data", NS_AVATAR_DATA);
    b64 = d ? xmpp_stanza_get_text(d) : NULL;
    if (b64) {
        gsize len = 0;
        guchar *raw = g_base64_decode(b64, &len);
        if (raw && len && C.cb.avatar_data)
            C.cb.avatar_data(r->jid, r->hash, raw, len);
        g_free(raw);
        xmpp_free(C.ctx, b64);
    }
    return 0;
}

void ci_fetch_avatar_pep(const char *bare, const char *hash)
{
    if (C.state != CORE_CONNECTED || !bare || !hash || !*hash)
        return;
    send_iq(pubsub_items_iq(bare, NS_AVATAR_DATA, hash, NULL),
            data_result, req_new(bare, hash), req_free);
}

/* --- vCard --- */
void ci_vcard_free(CoreVCard *v)
{
    if (!v)
        return;
    g_free(v->fn); g_free(v->nickname); g_free(v->email); g_free(v->url);
    g_free(v->bday); g_free(v->desc); g_free(v->org); g_free(v->tel);
    g_free(v->locality); g_free(v->country); g_free(v->photo);
    g_free(v);
}

/* texto de un hijo, con un nivel opcional: path "ORG/ORGNAME" */
static char *vtext(xmpp_stanza_t *vc, const char *a, const char *b)
{
    xmpp_stanza_t *c = xmpp_stanza_get_child_by_name(vc, a);
    char *raw, *r;
    if (c && b)
        c = xmpp_stanza_get_child_by_name(c, b);
    if (!c || !(raw = xmpp_stanza_get_text(c)))
        return NULL;
    r = g_strstrip(g_strdup(raw));
    xmpp_free(C.ctx, raw);
    if (!*r) {
        g_free(r);
        return NULL;
    }
    return r;
}

static int vcard_result(xmpp_stanza_t *st, gpointer data)
{
    Req *r = data;
    xmpp_stanza_t *vc = xmpp_stanza_get_child_by_name_and_ns(st, "vCard",
                                                             NS_VCARD);
    CoreVCard *v;
    if (!is_result(st)) {
        if (C.cb.vcard)
            C.cb.vcard(r->jid, NULL);
        return 0;
    }
    v = g_new0(CoreVCard, 1);
    if (vc) {
        char *b64;
        v->fn = vtext(vc, "FN", NULL);
        v->nickname = vtext(vc, "NICKNAME", NULL);
        v->url = vtext(vc, "URL", NULL);
        v->bday = vtext(vc, "BDAY", NULL);
        v->desc = vtext(vc, "DESC", NULL);
        if (!v->desc)
            v->desc = vtext(vc, "NOTE", NULL); /* Prosody convierte DESC en NOTE */
        v->org = vtext(vc, "ORG", "ORGNAME");
        v->email = vtext(vc, "EMAIL", "USERID");
        v->tel = vtext(vc, "TEL", "NUMBER");
        v->locality = vtext(vc, "ADR", "LOCALITY");
        v->country = vtext(vc, "ADR", "CTRY");
        b64 = vtext(vc, "PHOTO", "BINVAL");
        if (b64) {
            v->photo = g_base64_decode(b64, &v->photo_len);
            g_free(b64);
        }
    }
    if (C.cb.vcard)
        C.cb.vcard(r->jid, v);
    ci_vcard_free(v);
    return 0;
}

void ci_fetch_vcard(const char *bare)
{
    xmpp_stanza_t *iq;
    gboolean own = !bare || !g_strcmp0(bare, C.own_bare);
    if (C.state != CORE_CONNECTED)
        return;
    iq = xmpp_iq_new(C.ctx, "get", NULL);
    if (!own)
        xmpp_stanza_set_to(iq, bare);
    add_child_release(iq, el("vCard", NS_VCARD));
    send_iq(iq, vcard_result, req_new(own ? C.own_bare : bare, NULL), req_free);
}

/* --- versión del cliente del contacto --- */
static int version_result(xmpp_stanza_t *st, gpointer data)
{
    Req *r = data;
    xmpp_stanza_t *q = xmpp_stanza_get_child_by_ns(st, NS_VERSION);
    char *name = q && is_result(st) ? child_text(q, "name") : NULL;
    char *ver = q && is_result(st) ? child_text(q, "version") : NULL;
    if (C.cb.version)
        C.cb.version(r->jid, name, ver);
    g_free(name);
    g_free(ver);
    return 0;
}

void ci_fetch_version(const char *full)
{
    xmpp_stanza_t *iq;
    if (C.state != CORE_CONNECTED || !full)
        return;
    iq = xmpp_iq_new(C.ctx, "get", NULL);
    xmpp_stanza_set_to(iq, full);
    add_child_release(iq, el("query", NS_VERSION));
    send_iq(iq, version_result, req_new(full, NULL), req_free);
}

void pep_on_connected(void)
{
    /* nada por ahora: los avatares llegan solos gracias a +notify en caps */
}
