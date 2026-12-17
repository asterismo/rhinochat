/*
 * RhinoChat - core_priv.h: estado y utilidades internas del núcleo XMPP,
 * compartidas entre core.c, core_pep.c y core_muc.c. No usar desde la UI.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef RHINO_CORE_PRIV_H
#define RHINO_CORE_PRIV_H

#include <strophe.h>
#include "core.h"

#define NS_ROSTER   "jabber:iq:roster"
#define NS_PING     "urn:xmpp:ping"
#define NS_DISCO    "http://jabber.org/protocol/disco#info"
#define NS_CARBONS  "urn:xmpp:carbons:2"
#define NS_FORWARD  "urn:xmpp:forward:0"
#define NS_DELAY    "urn:xmpp:delay"
#define NS_CLIENT   "jabber:client"
#define NS_STANZAS  "urn:ietf:params:xml:ns:xmpp-stanzas"
#define NS_CAPS     "http://jabber.org/protocol/caps"
#define NS_VERSION  "jabber:iq:version"
#define NS_VCARD    "vcard-temp"
#define NS_VCARD_UPDATE "vcard-temp:x:update"
#define NS_PUBSUB   "http://jabber.org/protocol/pubsub"
#define NS_PUBSUB_EVENT "http://jabber.org/protocol/pubsub#event"
#define NS_AVATAR_META "urn:xmpp:avatar:metadata"
#define NS_AVATAR_DATA "urn:xmpp:avatar:data"
#define NS_MUC      "http://jabber.org/protocol/muc"
#define NS_MUC_USER "http://jabber.org/protocol/muc#user"
#define NS_MUC_ADMIN "http://jabber.org/protocol/muc#admin"
#define NS_MUC_OWNER "http://jabber.org/protocol/muc#owner"
#define NS_BOOKMARKS "urn:xmpp:bookmarks:1"
#define NS_XDATA    "jabber:x:data"
#define NS_MAM      "urn:xmpp:mam:2"
#define NS_BLOCKING "urn:xmpp:blocking"
#define NS_RSM      "http://jabber.org/protocol/rsm"
#define NS_SID      "urn:xmpp:sid:0"
#define NS_RETRACT  "urn:xmpp:message-retract:1"
#define NS_FALLBACK "urn:xmpp:fallback:0"
#define NS_RECEIPTS "urn:xmpp:receipts"
#define NS_MARKERS  "urn:xmpp:chat-markers:0"
#define NS_CORRECT  "urn:xmpp:message-correct:0"
#define NS_HINTS    "urn:xmpp:hints"
#define NS_REACTIONS "urn:xmpp:reactions:0"
#define NS_UPLOAD   "urn:xmpp:http:upload:0"
#define NS_OOB      "jabber:x:oob"
#define NS_DISCO_ITEMS "http://jabber.org/protocol/disco#items"

#define CAPS_NODE   "https://github.com/asterismo/rhinochat"

typedef struct {
    PresenceShow show;
    char *status;
} ResPresence;

typedef struct {
    CoreCallbacks cb;
    gboolean debug;

    xmpp_ctx_t *ctx;
    xmpp_sm_state_t *sm;      /* XEP-0198: para reanudar tras un corte */
    xmpp_conn_t *conn;
    CoreState state;
    guint tick_id;
    guint reconnect_id;
    guint idle_id;
    int reconnect_delay;
    gboolean in_run;
    gboolean user_disconnect;
    gboolean was_connected;   /* el intento actual llegó a conectar */
    gboolean no_reconnect;    /* p.ej. conflicto de recurso */
    gboolean want_online;     /* el usuario quiere estar conectado: reintentar */
    guint keepalive_id;       /* ping al servidor (XEP-0199) */
    gboolean ping_pending;    /* se mandó un ping y no contestó todavía */
    gint64 last_keepalive;    /* hora real del último chequeo (detecta suspensión) */
    gboolean auth_failed;
    gboolean cert_reject;     /* cortar la conexión tras el handshake */

    CoreAccount acc;
    PresenceShow show;
    char *status;
    char *own_bare;
    char *disconnect_reason;

    /* certificado rechazado pendiente de decisión del usuario */
    char *cert_sha256, *cert_subject, *cert_issuer, *cert_reason;

    GHashTable *presences;    /* bare -> GHashTable(resource -> ResPresence) */
    GHashTable *subs;         /* bare -> subscription ("none","to","from","both") */
    char last_id[80];

    /* agregados en 0.2 */
    GPtrArray *pending;       /* pedidos IQ en curso (se liberan al desconectar) */
    GHashTable *rooms;        /* room -> MucRoom* (core_muc.c) */
    char *caps_ver;
} CoreCtx;

extern CoreCtx C;

#include "core_ci.h"

/* ---- varias cuentas (core_multi.c) ----
   El estado de cada módulo del núcleo (C, M, OM, U, O…) es el de la
   cuenta activa. Al cambiar de cuenta se guarda en la cuenta que se va y
   se trae el de la que entra. Los timers del núcleo recuerdan la cuenta
   que los creó. */
void core_state_slot(void *ptr, gsize size);
void core_register_state(void);
void mam_register_state(void);
void upload_register_state(void);
void block_register_state(void);
void omemo_register_state(void);
void omemo_store_register_state(void);
CoreCtx *core_ctx_of(int i);      /* estado (guardado o activo) de la cuenta i */
guint core_timeout_add(guint ms, GSourceFunc fn, gpointer data);
guint core_timeout_add_seconds(guint s, GSourceFunc fn, gpointer data);
guint core_idle_add(GSourceFunc fn, gpointer data);
#ifndef CORE_MULTI_IMPL
#define g_timeout_add core_timeout_add
#define g_timeout_add_seconds core_timeout_add_seconds
#define g_idle_add core_idle_add
#endif

/* utilidades (core.c) */
char *bare_of(const char *jid);
const char *resource_of(const char *jid);
xmpp_stanza_t *el(const char *name, const char *ns);
void add_child_release(xmpp_stanza_t *parent, xmpp_stanza_t *child);
void add_text_child(xmpp_stanza_t *parent, const char *name, const char *text);
char *child_text(xmpp_stanza_t *st, const char *name);
void send_release(xmpp_stanza_t *st);
char *new_id(void);
/* id del <replace/> de una corrección (XEP-0308), o NULL */
const char *replace_id_of(xmpp_stanza_t *msg);
const char *retract_id_of(xmpp_stanza_t *msg);
void add_origin_id(xmpp_stanza_t *m, const char *id);
xmpp_stanza_t *iq_reply(xmpp_stanza_t *st, const char *type);
xmpp_stanza_t *iq_error(xmpp_stanza_t *st, const char *etype, const char *cond);
gint64 stanza_time(xmpp_stanza_t *st, xmpp_stanza_t *alt);
char *stanza_error_text(xmpp_stanza_t *st);
PresenceShow parse_show_str(const char *s);

/* envía un IQ y llama a fn(conn, respuesta, data) al llegar; data se
   libera con free_fn (también si nos desconectamos antes) */
typedef int (*IqFn)(xmpp_stanza_t *reply, gpointer data);
void send_iq(xmpp_stanza_t *iq, IqFn fn, gpointer data, GDestroyNotify free_fn);

/* core_pep.c */
void pep_add_caps(xmpp_stanza_t *presence);
const char *const *pep_features(void);
gboolean pep_handle_iq(xmpp_stanza_t *st);          /* TRUE si la atendió */
gboolean pep_handle_event(xmpp_stanza_t *msg);      /* TRUE si era un evento PEP */
void pep_handle_presence(const char *bare, xmpp_stanza_t *st);
/* core_mam.c */
void mam_on_connected(void);
void mam_on_disconnected(void);
gboolean mam_handle_message(xmpp_stanza_t *st);
gboolean mam_active(void);
/* XEP-0444: si el mensaje trae <reactions>, avisa y devuelve TRUE */
gboolean handle_reactions(xmpp_stanza_t *msg, xmpp_stanza_t *wrapper,
                          const char *peer, const char *sender, gboolean own);
int mam_delivery(void);
void mam_room_sync(const char *room);          /* al entrar a una sala */
/* core_muc.c: entrega un mensaje de sala traído del archivo */
void muc_deliver_archived(xmpp_stanza_t *msg, xmpp_stanza_t *wrapper,
                          const char *archive_id);
void deliver_archived(xmpp_stanza_t *msg, xmpp_stanza_t *wrapper, gboolean outgoing,
                      const char *archive_id);
void pep_on_connected(void);
/* core_block.c */
void block_on_connected(void);
gboolean block_handle_iq(xmpp_stanza_t *st);

/* core_muc.c */
gboolean muc_handle_presence(xmpp_stanza_t *st);    /* TRUE si era de una sala */
gboolean muc_handle_message(xmpp_stanza_t *st);
void muc_on_connected(void);
void muc_on_disconnected(void);
void muc_init(void);
void muc_free(void);
void muc_bookmarks_event(xmpp_stanza_t *items);

/* core_upload.c */
/* core_omemo.c */
void omemo_on_connected(void);
void omemo_on_disconnected(void);
gboolean omemo_handle_event(const char *bare, xmpp_stanza_t *items);
char *omemo_decrypt(xmpp_stanza_t *encx, const char *sender, int *enc, char **err);
const char *core_omemo_sent_plain(const char *id);
gboolean omemo_aes_gcm(gboolean enc, const guchar *key, int key_len,
                       const guchar *iv, int iv_len, const guchar *in,
                       int in_len, guchar *out, guchar *tag);
#define NS_OMEMO_LEGACY "eu.siacs.conversations.axolotl"

void upload_on_connected(void);
void upload_on_disconnected(void);

#endif
