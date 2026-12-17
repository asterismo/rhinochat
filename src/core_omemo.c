/*
 * RhinoChat - core_omemo.c: cifrado de extremo a extremo con OMEMO
 * (XEP-0384 en la versión "eu.siacs.conversations.axolotl", la que usan
 * Conversations, Dino, Gajim, Monal y Profanity).
 *
 * - Al conectar se publican por PEP la lista de dispositivos y el
 *   "bundle" (claves públicas) de este dispositivo.
 * - Para cifrar: se averiguan los dispositivos del destinatario (y los
 *   nuestros), se arman sesiones con los que falten bajando su bundle, se
 *   cifra el texto con AES-128-GCM y la clave de 16 bytes (más la marca
 *   de autenticación) se cifra para cada dispositivo con libomemo-c.
 * - Para descifrar: se busca la clave dirigida a este dispositivo.
 */
#include <string.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <session_builder.h>
#include <session_cipher.h>
#include <session_pre_key.h>
#include <protocol.h>
#include <curve.h>
#include "core_priv.h"
#include "omemo_store.h"
#include "i18n.h"

#define NS_OMEMO       "eu.siacs.conversations.axolotl"
#define NODE_DEVICES   NS_OMEMO ".devicelist"
#define NODE_BUNDLES   NS_OMEMO ".bundles:"
#define NS_EME         "urn:xmpp:eme:0"
#define FALLBACK_BODY  "I sent you an OMEMO encrypted message but your client " \
                       "doesn't seem to support that. Find more information on " \
                       "https://conversations.im/omemo"
#define SEND_TIMEOUT   15   /* segundos esperando listas y bundles */

static struct {
    GHashTable *fetched;      /* jid -> 1: lista pedida en esta conexión */
    GHashTable *sent_plain;   /* id -> texto de lo que mandamos a grupos */
    guint republish;
    guint check;              /* revisión periódica de la lista propia */
    gint64 last_check;        /* última revisión pedida (monotónico, µs) */
    gboolean published;
} OM;

void omemo_register_state(void) { core_state_slot(&OM, sizeof OM); }

/* ------------------------------------------------------------------ */
/* utilidades                                                          */

static char *b64(GBytes *b)
{
    gsize n;
    const guchar *d = g_bytes_get_data(b, &n);
    return g_base64_encode(d, n);
}

static guchar *unb64(xmpp_stanza_t *st, gsize *len)
{
    char *t = st ? xmpp_stanza_get_text(st) : NULL;
    guchar *r = NULL;
    *len = 0;
    if (t) {
        g_strstrip(t);
        r = g_base64_decode(t, len);
        xmpp_free(C.ctx, t);
    }
    return r;
}

static xmpp_stanza_t *pubsub_get(const char *to, const char *node)
{
    xmpp_stanza_t *iq = xmpp_iq_new(C.ctx, "get", NULL);
    xmpp_stanza_t *ps = el("pubsub", NS_PUBSUB), *items = el("items", NULL);
    if (to)
        xmpp_stanza_set_to(iq, to);
    xmpp_stanza_set_attribute(items, "node", node);
    xmpp_stanza_set_attribute(items, "max_items", "1");
    add_child_release(ps, items);
    add_child_release(iq, ps);
    return iq;
}

static xmpp_stanza_t *first_item(xmpp_stanza_t *st, const char *name,
                                 const char *ns)
{
    xmpp_stanza_t *ps = xmpp_stanza_get_child_by_name_and_ns(st, "pubsub", NS_PUBSUB);
    xmpp_stanza_t *items = ps ? xmpp_stanza_get_child_by_name(ps, "items") : NULL;
    xmpp_stanza_t *it = items ? xmpp_stanza_get_child_by_name(items, "item") : NULL;
    return it ? xmpp_stanza_get_child_by_name_and_ns(it, name, ns) : NULL;
}

static xmpp_stanza_t *xfield(const char *var, const char *val, gboolean hidden)
{
    xmpp_stanza_t *f = el("field", NULL);
    xmpp_stanza_set_attribute(f, "var", var);
    if (hidden)
        xmpp_stanza_set_attribute(f, "type", "hidden");
    add_text_child(f, "value", val);
    return f;
}

/* publica payload en node (item "current"), legible por cualquiera, como
   piden los demás clientes; si el servidor no acepta las opciones se
   reintenta sin ellas */
typedef struct {
    char *node;
    xmpp_stanza_t *payload;
} Pub;

static void pub_free(gpointer p)
{
    Pub *pb = p;
    g_free(pb->node);
    if (pb->payload)
        xmpp_stanza_release(pb->payload);
    g_free(pb);
}

static void publish_ex(const char *node, xmpp_stanza_t *payload, gboolean opts);

static int publish_result(xmpp_stanza_t *st, gpointer data)
{
    Pub *pb = data;
    if (g_strcmp0(xmpp_stanza_get_type(st), "result")) {
        char *e = stanza_error_text(st);
        if (C.debug)
            g_message("omemo: no se pudo publicar %s (%s); sin opciones", pb->node, e);
        g_free(e);
        publish_ex(pb->node, pb->payload, FALSE);
        pb->payload = NULL;
    }
    return 0;
}

static void publish_ex(const char *node, xmpp_stanza_t *payload, gboolean opts)
{
    xmpp_stanza_t *iq = xmpp_iq_new(C.ctx, "set", NULL);
    xmpp_stanza_t *ps = el("pubsub", NS_PUBSUB), *pub = el("publish", NULL);
    xmpp_stanza_t *item = el("item", NULL);
    xmpp_stanza_set_attribute(pub, "node", node);
    xmpp_stanza_set_attribute(item, "id", "current");
    xmpp_stanza_add_child(item, payload);     /* sin soltar: lo usa el reintento */
    add_child_release(pub, item);
    add_child_release(ps, pub);
    if (opts) {
        xmpp_stanza_t *po = el("publish-options", NULL), *x = el("x", NS_XDATA);
        Pub *pb = g_new0(Pub, 1);
        xmpp_stanza_set_attribute(x, "type", "submit");
        add_child_release(x, xfield("FORM_TYPE",
            "http://jabber.org/protocol/pubsub#publish-options", TRUE));
        add_child_release(x, xfield("pubsub#access_model", "open", FALSE));
        add_child_release(po, x);
        add_child_release(ps, po);
        add_child_release(iq, ps);
        pb->node = g_strdup(node);
        pb->payload = payload;
        send_iq(iq, publish_result, pb, pub_free);
    } else {
        add_child_release(iq, ps);
        send_iq(iq, NULL, NULL, NULL);
        xmpp_stanza_release(payload);
    }
}

static void publish(const char *node, xmpp_stanza_t *payload)
{
    publish_ex(node, payload, TRUE);
}

/* ------------------------------------------------------------------ */
/* lista de dispositivos y bundle propios                              */

static GArray *parse_devices(xmpp_stanza_t *list)
{
    GArray *a = g_array_new(FALSE, FALSE, sizeof(uint32_t));
    xmpp_stanza_t *c;
    for (c = list ? xmpp_stanza_get_children(list) : NULL; c;
         c = xmpp_stanza_get_next(c)) {
        const char *id = xmpp_stanza_get_attribute(c, "id");
        if (!g_strcmp0(xmpp_stanza_get_name(c), "device") && id) {
            guint64 v = g_ascii_strtoull(id, NULL, 10);
            if (v > 0 && v <= G_MAXUINT32) {
                uint32_t d = (uint32_t)v;
                g_array_append_val(a, d);
            }
        }
    }
    return a;
}

static void publish_devices(GArray *ids)
{
    xmpp_stanza_t *list = el("list", NS_OMEMO);
    guint i;
    for (i = 0; i < ids->len; i++) {
        xmpp_stanza_t *d = el("device", NULL);
        char s[16];
        g_snprintf(s, sizeof s, "%u", g_array_index(ids, uint32_t, i));
        xmpp_stanza_set_attribute(d, "id", s);
        add_child_release(list, d);
    }
    publish(NODE_DEVICES, list);
}

static gboolean has_dev(GArray *a, uint32_t d)
{
    guint i;
    for (i = 0; i < a->len; i++)
        if (g_array_index(a, uint32_t, i) == d)
            return TRUE;
    return FALSE;
}

/* nos aseguramos de figurar en nuestra propia lista */
static void own_devices(GArray *ids)
{
    uint32_t me = omemo_own_device();
    if (!has_dev(ids, me)) {
        g_array_append_val(ids, me);
        publish_devices(ids);
    }
    omemo_devices_set(C.own_bare, (uint32_t *)ids->data, ids->len);
}

static void publish_bundle(void)
{
    OmemoBundle *b = omemo_bundle_export();
    xmpp_stanza_t *bundle, *x, *pks;
    char node[96], s[16], *t;
    guint i;
    if (!b)
        return;
    bundle = el("bundle", NS_OMEMO);
    x = el("signedPreKeyPublic", NULL);
    g_snprintf(s, sizeof s, "%u", b->spk_id);
    xmpp_stanza_set_attribute(x, "signedPreKeyId", s);
    t = b64(b->spk);
    {
        xmpp_stanza_t *tx = xmpp_stanza_new(C.ctx);
        xmpp_stanza_set_text(tx, t);
        add_child_release(x, tx);
    }
    g_free(t);
    add_child_release(bundle, x);
    t = b64(b->spk_sig);
    add_text_child(bundle, "signedPreKeySignature", t);
    g_free(t);
    t = b64(b->ik);
    add_text_child(bundle, "identityKey", t);
    g_free(t);
    pks = el("prekeys", NULL);
    for (i = 0; i < b->pk_ids->len; i++) {
        xmpp_stanza_t *pk = el("preKeyPublic", NULL), *tx = xmpp_stanza_new(C.ctx);
        g_snprintf(s, sizeof s, "%u", g_array_index(b->pk_ids, uint32_t, i));
        xmpp_stanza_set_attribute(pk, "preKeyId", s);
        t = b64(g_ptr_array_index(b->pks, i));
        xmpp_stanza_set_text(tx, t);
        g_free(t);
        add_child_release(pk, tx);
        add_child_release(pks, pk);
    }
    add_child_release(bundle, pks);
    g_snprintf(node, sizeof node, NODE_BUNDLES "%u", omemo_own_device());
    publish(node, bundle);
    omemo_bundle_free(b);
}

static gboolean republish_idle(gpointer ud)
{
    (void)ud;
    OM.republish = 0;
    if (C.state == CORE_CONNECTED && omemo_store_ready()) {
        omemo_refill_prekeys();
        publish_bundle();
    }
    return FALSE;
}

/* se usó una prekey: reponerla y republicar (agrupado, por si llegan
   varios mensajes iniciales juntos) */
static void prekey_used(void)
{
    if (!OM.republish)
        OM.republish = g_timeout_add_seconds(3, republish_idle, NULL);
}

static void devices_changed(const char *jid)
{
    if (C.cb.omemo_devices)
        C.cb.omemo_devices(jid);
}

static void check_own_list(void);

static gboolean own_retry(gpointer ud)
{
    (void)ud;
    if (C.state == CORE_CONNECTED && omemo_store_ready())
        check_own_list();
    return FALSE;
}

static int own_list_result(xmpp_stanza_t *st, gpointer data)
{
    GArray *ids;
    (void)data;
    if (!g_strcmp0(xmpp_stanza_get_type(st), "error")) {
        char *e = stanza_error_text(st);
        gboolean missing = e && strstr(e, "item-not-found");
        if (!missing) {
            /* un error pasajero no es "lista vacía": publicar sólo nuestro
               dispositivo borraría los demás (el celular, otra PC) */
            if (C.debug)
                g_message("omemo: no se pudo leer la lista propia (%s)", e ? e : "?");
            g_free(e);
            g_timeout_add_seconds(60, own_retry, NULL);
            return 0;
        }
        g_free(e);
    }
    /* sin nodo todavía (item-not-found): lista vacía */
    ids = parse_devices(first_item(st, "list", NS_OMEMO));
    own_devices(ids);
    g_array_free(ids, TRUE);
    devices_changed(C.own_bare);
    return 0;
}

/* pide la lista propia al servidor: si otro cliente la republicó sin
   nosotros, own_devices() nos vuelve a agregar */
static void check_own_list(void)
{
    OM.last_check = g_get_monotonic_time();
    send_iq(pubsub_get(NULL, NODE_DEVICES), own_list_result, NULL, NULL);
}

static gboolean own_periodic(gpointer ud)
{
    (void)ud;
    if (C.state == CORE_CONNECTED && omemo_store_ready())
        check_own_list();
    return TRUE;
}

/* llegó algo que no se cifró para este dispositivo: lo más probable es
   que los demás no nos vean en la lista. Revisamos y republicamos la
   lista y el bundle (como mucho una vez cada 5 minutos, porque al
   sincronizar el archivo pueden llegar muchos juntos) */
static void not_for_us(void)
{
    if (C.state != CORE_CONNECTED || !omemo_store_ready())
        return;
    if (OM.last_check &&
        g_get_monotonic_time() - OM.last_check < 5 * 60 * G_USEC_PER_SEC)
        return;
    check_own_list();
    publish_bundle();
}

void omemo_on_connected(void)
{
    if (!OM.fetched) {
        OM.fetched = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
        OM.sent_plain = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    }
    g_hash_table_remove_all(OM.fetched);
    if (!omemo_store_open(C.own_bare))
        return;
    omemo_refill_prekeys();
    publish_bundle();
    check_own_list();
    g_hash_table_add(OM.fetched, g_strdup(C.own_bare));
    if (!OM.check)
        OM.check = g_timeout_add_seconds(30 * 60, own_periodic, NULL);
}

void omemo_on_disconnected(void)
{
    if (OM.republish)
        g_source_remove(OM.republish);
    OM.republish = 0;
    if (OM.check)
        g_source_remove(OM.check);
    OM.check = 0;
    OM.last_check = 0;
    if (OM.fetched)
        g_hash_table_remove_all(OM.fetched);
}

/* evento PEP de una lista de dispositivos */
gboolean omemo_handle_event(const char *bare, xmpp_stanza_t *items)
{
    const char *node = xmpp_stanza_get_attribute(items, "node");
    xmpp_stanza_t *it;
    GArray *ids;
    if (g_strcmp0(node, NODE_DEVICES) || !omemo_store_ready())
        return FALSE;
    it = xmpp_stanza_get_child_by_name(items, "item");
    ids = parse_devices(it ? xmpp_stanza_get_child_by_name_and_ns(it, "list", NS_OMEMO)
                           : NULL);
    if (!g_strcmp0(bare, C.own_bare))
        own_devices(ids);
    else
        omemo_devices_set(bare, (uint32_t *)ids->data, ids->len);
    g_hash_table_add(OM.fetched, g_strdup(bare));
    g_array_free(ids, TRUE);
    devices_changed(bare);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* consultas de dispositivos y bundles ajenos                          */

typedef struct _Send Send;
static void send_step(Send *s);

struct _Send {
    char *to, *body, *replace_id, *id;
    gboolean groupchat;
    GPtrArray *jids;          /* destinatarios (sin la propia cuenta) */
    int pending;
    guint timeout;
    gboolean done;
    OmemoSentFn fn;
    gpointer ud;
};


typedef struct {
    char *jid;
    uint32_t dev;
    Send *send;
} Ask;

static void ask_free(gpointer p)
{
    Ask *a = p;
    Send *s = a->send;
    g_free(a->jid);
    g_free(a);
    /* el pedido terminó (con respuesta o porque se cortó la conexión) */
    if (s) {
        s->pending--;
        send_step(s);
    }
}

static int list_result(xmpp_stanza_t *st, gpointer data);

static void fetch_devices(const char *jid, Send *s);

/* arma la sesión con un dispositivo a partir de su bundle */
static gboolean build_session(const char *jid, uint32_t dev, xmpp_stanza_t *bundle)
{
    xmpp_stanza_t *spk = xmpp_stanza_get_child_by_name(bundle, "signedPreKeyPublic");
    xmpp_stanza_t *sig = xmpp_stanza_get_child_by_name(bundle, "signedPreKeySignature");
    xmpp_stanza_t *ik = xmpp_stanza_get_child_by_name(bundle, "identityKey");
    xmpp_stanza_t *pks = xmpp_stanza_get_child_by_name(bundle, "prekeys"), *c;
    GPtrArray *cand = g_ptr_array_new();
    guchar *spk_d = NULL, *sig_d = NULL, *ik_d = NULL, *pk_d = NULL;
    gsize spk_l, sig_l, ik_l, pk_l;
    ec_public_key *spk_k = NULL, *ik_k = NULL, *pk_k = NULL;
    session_pre_key_bundle *pb = NULL;
    session_builder *sb = NULL;
    signal_protocol_address addr = { jid, strlen(jid), (int32_t)dev };
    xmpp_stanza_t *pick;
    const char *spk_id, *pk_id;
    int rc = -1;

    for (c = pks ? xmpp_stanza_get_children(pks) : NULL; c; c = xmpp_stanza_get_next(c))
        if (!g_strcmp0(xmpp_stanza_get_name(c), "preKeyPublic") &&
            xmpp_stanza_get_attribute(c, "preKeyId"))
            g_ptr_array_add(cand, c);
    spk_id = spk ? xmpp_stanza_get_attribute(spk, "signedPreKeyId") : NULL;
    if (!spk || !sig || !ik || !spk_id || !cand->len)
        goto out;
    /* una prekey al azar, como piden los demás clientes */
    pick = g_ptr_array_index(cand, g_random_int_range(0, (gint32)cand->len));
    pk_id = xmpp_stanza_get_attribute(pick, "preKeyId");
    spk_d = unb64(spk, &spk_l);
    sig_d = unb64(sig, &sig_l);
    ik_d = unb64(ik, &ik_l);
    pk_d = unb64(pick, &pk_l);
    if (!spk_d || !sig_d || !ik_d || !pk_d ||
        curve_decode_point(&spk_k, spk_d, spk_l, omemo_ctx()) ||
        curve_decode_point(&ik_k, ik_d, ik_l, omemo_ctx()) ||
        curve_decode_point(&pk_k, pk_d, pk_l, omemo_ctx()))
        goto out;
    if (session_pre_key_bundle_create(&pb, 0, (int)dev,
            (uint32_t)g_ascii_strtoull(pk_id, NULL, 10), pk_k,
            (uint32_t)g_ascii_strtoull(spk_id, NULL, 10), spk_k,
            sig_d, sig_l, ik_k) != 0)
        goto out;
    if (session_builder_create(&sb, omemo_sctx(), &addr, omemo_ctx()) != 0)
        goto out;
    rc = session_builder_process_pre_key_bundle(sb, pb);
    if (rc != 0 && C.debug)
        g_message("omemo: sesión con %s/%u: error %d", jid, dev, rc);
out:
    if (sb) session_builder_free(sb);
    SIGNAL_UNREF(pb);
    SIGNAL_UNREF(spk_k);
    SIGNAL_UNREF(ik_k);
    SIGNAL_UNREF(pk_k);
    g_free(spk_d); g_free(sig_d); g_free(ik_d); g_free(pk_d);
    g_ptr_array_free(cand, TRUE);
    return rc == 0;
}

/* ------------------------------------------------------------------ */
/* envío                                                               */


static void send_free(Send *s)
{
    if (s->timeout)
        g_source_remove(s->timeout);
    g_free(s->to); g_free(s->body); g_free(s->replace_id); g_free(s->id);
    g_ptr_array_free(s->jids, TRUE);
    g_free(s);
}

static int list_result(xmpp_stanza_t *st, gpointer data)
{
    Ask *a = data;
    GArray *ids = parse_devices(first_item(st, "list", NS_OMEMO));
    if (!g_strcmp0(xmpp_stanza_get_type(st), "result") || ids->len)
        omemo_devices_set(a->jid, (uint32_t *)ids->data, ids->len);
    else if (!g_strcmp0(xmpp_stanza_get_type(st), "error"))
        omemo_devices_set(a->jid, NULL, 0);   /* no tiene OMEMO */
    g_array_free(ids, TRUE);
    devices_changed(a->jid);
    return 0;
}

static void fetch_devices(const char *jid, Send *s)
{
    Ask *a = g_new0(Ask, 1);
    a->jid = g_strdup(jid);
    a->send = s;
    if (s)
        s->pending++;
    g_hash_table_add(OM.fetched, g_strdup(jid));
    send_iq(pubsub_get(jid, NODE_DEVICES), list_result, a, ask_free);
}

static int bundle_result(xmpp_stanza_t *st, gpointer data)
{
    Ask *a = data;
    xmpp_stanza_t *b = first_item(st, "bundle", NS_OMEMO);
    if (b && build_session(a->jid, a->dev, b))
        devices_changed(a->jid);
    return 0;
}

static void fetch_bundle(const char *jid, uint32_t dev, Send *s)
{
    Ask *a = g_new0(Ask, 1);
    char node[96];
    a->jid = g_strdup(jid);
    a->dev = dev;
    a->send = s;
    if (s)
        s->pending++;
    g_snprintf(node, sizeof node, NODE_BUNDLES "%u", dev);
    send_iq(pubsub_get(jid, node), bundle_result, a, ask_free);
}

/* ¿se le cifra a este dispositivo? */
static gboolean usable(const char *jid, uint32_t dev)
{
    int t = omemo_trust_get(jid, dev, NULL);
    return t == OMEMO_BLIND || t == OMEMO_VERIFIED;
}

/* AES-128-GCM; out = cifrado, tag 16 bytes */
static gboolean aes_gcm(gboolean enc, const guchar *key, int key_len,
                        const guchar *iv, int iv_len,
                        const guchar *in, int in_len, guchar *out, guchar *tag)
{
    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    const EVP_CIPHER *ev = key_len == 32 ? EVP_aes_256_gcm() : EVP_aes_128_gcm();
    int l = 0, ok;
    if (!ctx)
        return FALSE;
    ok = (enc ? EVP_EncryptInit_ex(ctx, ev, NULL, NULL, NULL)
              : EVP_DecryptInit_ex(ctx, ev, NULL, NULL, NULL)) == 1 &&
         EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, iv_len, NULL) == 1 &&
         (enc ? EVP_EncryptInit_ex(ctx, NULL, NULL, key, iv)
              : EVP_DecryptInit_ex(ctx, NULL, NULL, key, iv)) == 1;
    if (ok && in_len > 0)
        ok = (enc ? EVP_EncryptUpdate(ctx, out, &l, in, in_len)
                  : EVP_DecryptUpdate(ctx, out, &l, in, in_len)) == 1;
    if (ok && !enc)
        ok = EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, 16, tag) == 1;
    if (ok)
        ok = (enc ? EVP_EncryptFinal_ex(ctx, out + l, &l)
                  : EVP_DecryptFinal_ex(ctx, out + l, &l)) == 1;
    if (ok && enc)
        ok = EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, 16, tag) == 1;
    EVP_CIPHER_CTX_free(ctx);
    return ok;
}

gboolean omemo_aes_gcm(gboolean enc, const guchar *key, int key_len,
                       const guchar *iv, int iv_len, const guchar *in,
                       int in_len, guchar *out, guchar *tag)
{
    return aes_gcm(enc, key, key_len, iv, iv_len, in, in_len, out, tag);
}

/* agrega la clave cifrada para un dispositivo; TRUE si se pudo */
static gboolean add_key(xmpp_stanza_t *header, const char *jid, uint32_t dev,
                        const guchar *keymat, gsize len)
{
    signal_protocol_address addr = { jid, strlen(jid), (int32_t)dev };
    session_cipher *sc = NULL;
    ciphertext_message *cm = NULL;
    xmpp_stanza_t *k, *tx;
    signal_buffer *ser;
    char *t, s[16];
    gboolean ok = FALSE;
    if (session_cipher_create(&sc, omemo_sctx(), &addr, omemo_ctx()) != 0)
        return FALSE;
    if (session_cipher_encrypt(sc, keymat, len, &cm) == 0) {
        ser = ciphertext_message_get_serialized(cm);
        k = el("key", NULL);
        g_snprintf(s, sizeof s, "%u", dev);
        xmpp_stanza_set_attribute(k, "rid", s);
        if (ciphertext_message_get_type(cm) == CIPHERTEXT_PREKEY_TYPE)
            xmpp_stanza_set_attribute(k, "prekey", "true");
        t = g_base64_encode(signal_buffer_data(ser), signal_buffer_len(ser));
        tx = xmpp_stanza_new(C.ctx);
        xmpp_stanza_set_text(tx, t);
        add_child_release(k, tx);
        add_child_release(header, k);
        g_free(t);
        ok = TRUE;
    }
    SIGNAL_UNREF(cm);
    session_cipher_free(sc);
    return ok;
}

/* terminó el envío (bien o mal): se libera cuando no queden pedidos */
static void finish_end(Send *s)
{
    s->done = TRUE;
    if (s->pending <= 0)
        send_free(s);
}

static void send_finish(Send *s)
{
    guchar key[16], iv[12], tag[16], keymat[32];
    gsize blen = strlen(s->body);
    guchar *ct = g_malloc(blen + 16);
    xmpp_stanza_t *m, *enc, *header, *x;
    char *t, sid[16];
    int for_them = 0, undecided = 0, distrusted = 0;
    guint i, j;
    GArray *own;

    s->done = TRUE;
    if (C.state != CORE_CONNECTED) {
        s->fn(s->to, NULL, _("the connection was lost"), s->ud);
        g_free(ct);
        finish_end(s);
        return;
    }
    RAND_bytes(key, sizeof key);
    RAND_bytes(iv, sizeof iv);
    if (!aes_gcm(TRUE, key, 16, iv, 12, (const guchar *)s->body, (int)blen, ct, tag)) {
        s->fn(s->to, NULL, _("could not encrypt"), s->ud);
        g_free(ct);
        finish_end(s);
        return;
    }
    memcpy(keymat, key, 16);
    memcpy(keymat + 16, tag, 16);

    enc = el("encrypted", NS_OMEMO);
    header = el("header", NULL);
    g_snprintf(sid, sizeof sid, "%u", omemo_own_device());
    xmpp_stanza_set_attribute(header, "sid", sid);
    for (j = 0; j < s->jids->len; j++) {
        const char *jid = g_ptr_array_index(s->jids, j);
        GArray *devs = omemo_devices_get(jid);
        for (i = 0; i < devs->len; i++) {
            uint32_t d = g_array_index(devs, uint32_t, i);
            if (!omemo_has_session(jid, d))
                continue;
            if (!usable(jid, d)) {
                int t = omemo_trust_get(jid, d, NULL);
                if (t == OMEMO_UNDECIDED)
                    undecided++;
                else if (t == OMEMO_UNTRUSTED)
                    distrusted++;
                continue;
            }
            if (add_key(header, jid, d, keymat, sizeof keymat))
                for_them++;
        }
        g_array_free(devs, TRUE);
    }
    if (!for_them) {
        const char *why = undecided
            ? _("there are new unverified devices; check the OMEMO fingerprints")
            : distrusted
            ? _("the devices are marked as not trusted; check the OMEMO fingerprints")
            : s->groupchat
            ? _("nobody in the group has a device with OMEMO available")
            : _("the contact has no devices with OMEMO available");
        s->fn(s->to, NULL, why, s->ud);
        xmpp_stanza_release(enc);
        xmpp_stanza_release(header);
        g_free(ct);
        finish_end(s);
        return;
    }
    /* también para nuestros otros dispositivos, que así ven lo enviado */
    own = omemo_devices_get(C.own_bare);
    for (i = 0; i < own->len; i++) {
        uint32_t d = g_array_index(own, uint32_t, i);
        if (d != omemo_own_device() && omemo_has_session(C.own_bare, d) &&
            usable(C.own_bare, d))
            add_key(header, C.own_bare, d, keymat, sizeof keymat);
    }
    g_array_free(own, TRUE);
    t = g_base64_encode(iv, sizeof iv);
    add_text_child(header, "iv", t);
    g_free(t);
    add_child_release(enc, header);
    t = g_base64_encode(ct, blen);
    add_text_child(enc, "payload", t);
    g_free(t);
    g_free(ct);
    memset(key, 0, sizeof key);
    memset(keymat, 0, sizeof keymat);

    s->id = new_id();
    m = xmpp_message_new(C.ctx, s->groupchat ? "groupchat" : "chat", s->to, s->id);
    add_child_release(m, enc);
    add_origin_id(m, s->id);
    x = el("encryption", NS_EME);
    xmpp_stanza_set_attribute(x, "namespace", NS_OMEMO);
    xmpp_stanza_set_attribute(x, "name", "OMEMO");
    add_child_release(m, x);
    add_child_release(m, el("store", NS_HINTS));
    xmpp_message_set_body(m, FALLBACK_BODY);
    if (!s->groupchat) {
        add_child_release(m, el("request", NS_RECEIPTS));
        add_child_release(m, el("markable", NS_MARKERS));
    }
    if (s->replace_id) {
        x = el("replace", NS_CORRECT);
        xmpp_stanza_set_attribute(x, "id", s->replace_id);
        add_child_release(m, x);
    }
    send_release(m);
    if (s->groupchat)   /* el eco del grupo no lo podemos descifrar */
        g_hash_table_replace(OM.sent_plain, g_strdup(s->id), g_strdup(s->body));
    s->fn(s->to, s->id, NULL, s->ud);
    finish_end(s);
}

/* faltan sesiones: pedir bundles; si no falta nada, cifrar y mandar */
static void send_step(Send *s)
{
    guint i, j;
    if (s->done) {
        if (s->pending <= 0)
            send_free(s);
        return;
    }
    if (s->pending > 0)
        return;
    for (j = 0; j <= s->jids->len; j++) {
        const char *jid = j < s->jids->len ? g_ptr_array_index(s->jids, j) : C.own_bare;
        GArray *devs = omemo_devices_get(jid);
        for (i = 0; i < devs->len; i++) {
            uint32_t d = g_array_index(devs, uint32_t, i);
            char key[300];
            if ((d == omemo_own_device() && !g_strcmp0(jid, C.own_bare)) ||
                omemo_has_session(jid, d) ||
                omemo_trust_get(jid, d, NULL) == OMEMO_UNTRUSTED)
                continue;
            /* cada bundle se pide una sola vez por envío */
            g_snprintf(key, sizeof key, "b:%s/%u", jid, d);
            if (g_hash_table_contains(OM.fetched, key))
                continue;
            g_hash_table_add(OM.fetched, g_strdup(key));
            fetch_bundle(jid, d, s);
        }
        g_array_free(devs, TRUE);
    }
    if (s->pending == 0)
        send_finish(s);
}

static gboolean send_timeout(gpointer p)
{
    Send *s = p;
    s->timeout = 0;
    if (!s->done)
        send_finish(s);   /* se manda con las sesiones que haya */
    return FALSE;
}

void ci_omemo_send(const char *to, const char **jids, const char *body,
                     gboolean groupchat, const char *replace_id,
                     OmemoSentFn fn, gpointer ud)
{
    Send *s;
    guint i;
    if (C.state != CORE_CONNECTED || !omemo_store_ready()) {
        fn(to, NULL, _("no connection"), ud);
        return;
    }
    s = g_new0(Send, 1);
    s->to = g_strdup(to);
    s->body = g_strdup(body);
    s->replace_id = g_strdup(replace_id);
    s->groupchat = groupchat;
    s->fn = fn;
    s->ud = ud;
    s->jids = g_ptr_array_new_with_free_func(g_free);
    for (i = 0; jids && jids[i]; i++)
        if (g_strcmp0(jids[i], C.own_bare))
            g_ptr_array_add(s->jids, g_strdup(jids[i]));
    if (!groupchat && !s->jids->len)
        g_ptr_array_add(s->jids, g_strdup(to));
    s->timeout = g_timeout_add_seconds(SEND_TIMEOUT, send_timeout, s);
    /* los bundles fallidos se vuelven a pedir en el próximo envío */
    {
        GHashTableIter it;
        gpointer k;
        g_hash_table_iter_init(&it, OM.fetched);
        while (g_hash_table_iter_next(&it, &k, NULL))
            if (!strncmp(k, "b:", 2))
                g_hash_table_iter_remove(&it);
    }
    for (i = 0; i < s->jids->len; i++) {
        const char *j = g_ptr_array_index(s->jids, i);
        if (!g_hash_table_contains(OM.fetched, j))
            fetch_devices(j, s);
    }
    send_step(s);
}

/* ------------------------------------------------------------------ */
/* recepción                                                           */

const char *core_omemo_sent_plain(const char *id)
{
    return id && OM.sent_plain ? g_hash_table_lookup(OM.sent_plain, id) : NULL;
}

/* descifra <encrypted/>; devuelve el texto (g_free) o NULL si era sólo un
   mensaje de claves. *enc queda en CORE_ENC_*; si falla, *err explica. */
char *omemo_decrypt(xmpp_stanza_t *encx, const char *sender, int *enc, char **err)
{
    xmpp_stanza_t *header = xmpp_stanza_get_child_by_name(encx, "header");
    xmpp_stanza_t *ivx, *payload, *c, *mine = NULL;
    const char *sid_s = header ? xmpp_stanza_get_attribute(header, "sid") : NULL;
    uint32_t sid, me = omemo_own_device();
    signal_protocol_address addr;
    session_cipher *sc = NULL;
    signal_buffer *keybuf = NULL;
    guchar *kd = NULL, *iv = NULL, *pl = NULL;
    gsize kl, ivl, pll;
    gboolean prekey = FALSE;
    char *plain = NULL;
    int rc;

    *enc = CORE_ENC_FAILED;
    *err = NULL;
    if (!omemo_store_ready() || !header || !sid_s || !sender) {
        *err = g_strdup(_("OMEMO is not ready"));
        return NULL;
    }
    sid = (uint32_t)g_ascii_strtoull(sid_s, NULL, 10);
    for (c = xmpp_stanza_get_children(header); c; c = xmpp_stanza_get_next(c)) {
        const char *rid = xmpp_stanza_get_attribute(c, "rid");
        if (!g_strcmp0(xmpp_stanza_get_name(c), "key") && rid &&
            (uint32_t)g_ascii_strtoull(rid, NULL, 10) == me)
            mine = c;
    }
    if (!mine && !xmpp_stanza_get_child_by_name(encx, "payload")) {
        /* sólo claves (Conversations los manda para armar o "sanar" la
           sesión con otro dispositivo): nada que mostrar */
        *enc = CORE_ENC_NONE;
        return NULL;
    }
    if (!mine) {
        not_for_us();
        *err = g_strdup(_("it was not encrypted for this device"));
        return NULL;
    }
    {
        const char *pk = xmpp_stanza_get_attribute(mine, "prekey");
        prekey = pk && (!strcmp(pk, "true") || !strcmp(pk, "1"));
    }
    kd = unb64(mine, &kl);
    addr.name = sender;
    addr.name_len = strlen(sender);
    addr.device_id = (int32_t)sid;
    if (!kd || session_cipher_create(&sc, omemo_sctx(), &addr, omemo_ctx()) != 0) {
        *err = g_strdup(_("unreadable key"));
        g_free(kd);
        return NULL;
    }
    if (prekey) {
        pre_key_signal_message *pm = NULL;
        rc = pre_key_signal_message_deserialize(&pm, kd, kl, omemo_ctx());
        if (rc == 0)
            rc = session_cipher_decrypt_pre_key_signal_message(sc, pm, NULL, &keybuf);
        SIGNAL_UNREF(pm);
        if (rc == 0)
            prekey_used();
    } else {
        signal_message *sm = NULL;
        rc = signal_message_deserialize(&sm, kd, kl, omemo_ctx());
        if (rc == 0)
            rc = session_cipher_decrypt_signal_message(sc, sm, NULL, &keybuf);
        SIGNAL_UNREF(sm);
    }
    session_cipher_free(sc);
    g_free(kd);
    if (rc != 0) {
        *err = rc == SG_ERR_DUPLICATE_MESSAGE ? g_strdup("duplicate")
             : rc == SG_ERR_NO_SESSION ? g_strdup(_("there is no session with that device"))
             : rc == SG_ERR_UNTRUSTED_IDENTITY ? g_strdup(_("the key of that device changed"))
             : g_strdup_printf(_("libomemo-c error %d"), rc);
        if (rc == SG_ERR_DUPLICATE_MESSAGE)
            *enc = CORE_ENC_DUPLICATE;
        return NULL;
    }
    /* desde acá el dispositivo existe: si no estaba en la lista, igual */
    {
        int t = omemo_trust_get(sender, sid, NULL);
        *enc = (t == OMEMO_BLIND || t == OMEMO_VERIFIED) ? CORE_ENC_OMEMO
                                                        : CORE_ENC_OMEMO_UNTRUSTED;
    }
    payload = xmpp_stanza_get_child_by_name(encx, "payload");
    ivx = xmpp_stanza_get_child_by_name(header, "iv");
    if (!payload) {        /* mensaje sólo de claves (abre o renueva sesión) */
        signal_buffer_bzero_free(keybuf);
        *enc = CORE_ENC_NONE;
        return NULL;
    }
    iv = unb64(ivx, &ivl);
    pl = unb64(payload, &pll);
    if (iv && pl && signal_buffer_len(keybuf) >= 16) {
        const guchar *k = signal_buffer_data(keybuf);
        gsize klen = signal_buffer_len(keybuf);
        guchar tag[16];
        gsize ctl = pll;
        /* clave+tag (32) es lo normal; clientes viejos ponen el tag al
           final del payload */
        if (klen >= 32) {
            memcpy(tag, k + 16, 16);
        } else if (pll >= 16) {
            ctl = pll - 16;
            memcpy(tag, pl + ctl, 16);
        }
        plain = g_malloc0(ctl + 1);
        if (!aes_gcm(FALSE, k, 16, iv, (int)ivl, pl, (int)ctl, (guchar *)plain, tag) ||
            !g_utf8_validate(plain, (gssize)ctl, NULL)) {
            g_free(plain);
            plain = NULL;
            *enc = CORE_ENC_FAILED;
            *err = g_strdup(_("the content could not be verified"));
        }
    } else {
        *enc = CORE_ENC_FAILED;
        *err = g_strdup(_("incomplete message"));
    }
    g_free(iv);
    g_free(pl);
    signal_buffer_bzero_free(keybuf);
    return plain;
}

/* ------------------------------------------------------------------ */
/* consultas para la interfaz                                          */

gboolean ci_omemo_ready(void)
{
    return omemo_store_ready() && C.state == CORE_CONNECTED;
}

/* ¿el contacto tiene OMEMO? (pide la lista si no se sabe) */
gboolean ci_omemo_supported(const char *jid)
{
    GArray *d;
    gboolean r;
    if (!omemo_store_ready() || !jid)
        return FALSE;
    if (C.state == CORE_CONNECTED && OM.fetched &&
        !g_hash_table_contains(OM.fetched, jid))
        fetch_devices(jid, NULL);
    d = omemo_devices_get(jid);
    r = d->len > 0;
    g_array_free(d, TRUE);
    return r;
}

void ci_omemo_refresh(const char *jid)
{
    if (C.state == CORE_CONNECTED && omemo_store_ready() && jid) {
        fetch_devices(jid, NULL);
        if (strcmp(jid, C.own_bare))
            fetch_devices(C.own_bare, NULL);
    }
}

/* se cerró la conversación: olvidamos que ya teníamos su lista y
   volvemos a pedir la suya y la nuestra, para que el próximo mensaje se
   cifre para los dispositivos que haya ahora (y armamos sesiones con los
   nuevos). Las sesiones y la confianza no se tocan: borrarlas obligaría a
   renegociar todo y no arregla nada */
void ci_omemo_flush(const char *jid)
{
    if (!jid || !OM.fetched)
        return;
    g_hash_table_remove(OM.fetched, jid);
    ci_omemo_refresh(jid);
}

/* arma sesiones con los dispositivos que falten (para ver sus huellas
   antes de escribirles) */
void ci_omemo_build_sessions(const char *jid)
{
    GArray *devs;
    guint i;
    if (!ci_omemo_ready() || !jid)
        return;
    devs = omemo_devices_get(jid);
    for (i = 0; i < devs->len; i++) {
        uint32_t d = g_array_index(devs, uint32_t, i);
        if (!(d == omemo_own_device() && !g_strcmp0(jid, C.own_bare)) &&
            !omemo_has_session(jid, d))
            fetch_bundle(jid, d, NULL);
    }
    g_array_free(devs, TRUE);
}
