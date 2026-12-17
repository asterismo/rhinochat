/*
 * RhinoChat - cliente XMPP liviano (GTK2 + libstrophe)
 * core.h: núcleo XMPP, sin dependencias de GTK (solo GLib).
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef RHINO_CORE_H
#define RHINO_CORE_H

#include <glib.h>

#define RHINO_CORE_VERSION "0.3.0"

typedef enum {
    SHOW_OFFLINE = 0,
    SHOW_DND,
    SHOW_XA,
    SHOW_AWAY,
    SHOW_AVAILABLE,
    SHOW_CHAT
} PresenceShow;

typedef enum {
    CORE_DISCONNECTED = 0,
    CORE_CONNECTING,
    CORE_CONNECTED
} CoreState;

typedef struct {
    char *jid;
    char *password;
    char *resource;
    char *host;          /* opcional: servidor alternativo (NULL = SRV) */
    unsigned short port; /* 0 = por defecto */
    char *pinned_cert;   /* huella SHA-256 aceptada manualmente, o NULL */
} CoreAccount;

/* información pública de un contacto (vcard-temp, XEP-0054) */
typedef struct {
    char *fn, *nickname, *email, *url, *bday, *desc, *org, *tel,
         *locality, *country;
    guchar *photo;
    gsize photo_len;
} CoreVCard;

typedef enum { AVATAR_SRC_PEP, AVATAR_SRC_VCARD } AvatarSource;

/* cifrado de un mensaje recibido */
enum {
    CORE_ENC_NONE = 0,
    CORE_ENC_OMEMO = 1,            /* OMEMO, de un dispositivo de confianza */
    CORE_ENC_OMEMO_UNTRUSTED = 2,  /* OMEMO, de un dispositivo sin confianza */
    CORE_ENC_FAILED = 3,           /* venía cifrado y no se pudo descifrar */
    CORE_ENC_DUPLICATE = 4         /* uso interno: ya lo habíamos descifrado */
};

/* mensaje 1 a 1 entrante o saliente */
typedef struct {
    const char *peer;        /* jid sin recurso del otro */
    const char *resource;
    const char *body;
    const char *id;          /* id del mensaje */
    const char *replace_id;  /* != NULL: corrige ese mensaje (XEP-0308) */
    gboolean outgoing;       /* enviado por nosotros (incluye carbons) */
    gboolean markable;       /* pide aviso de leído (XEP-0333) */
    int encryption;          /* CORE_ENC_* */
    gint64 ts;
    gboolean archived;       /* vino del archivo del servidor (MAM) */
} CoreMsg;

/* de dónde viene el mensaje que se está entregando (core_mam_delivery) */
enum { CORE_ARCH_LIVE = 0, CORE_ARCH_OLDER = 1, CORE_ARCH_ROOM = 2 };

typedef struct {
    void (*state_changed)(CoreState st, const char *error);
    /* item del roster agregado o modificado */
    void (*roster_item)(const char *bare, const char *name,
                        const char *group, const char *subscription);
    void (*roster_removed)(const char *bare);
    /* cambió la presencia agregada de un contacto (consultar con core_best_presence) */
    void (*presence_changed)(const char *bare);
    /* mensaje entrante o saliente (outgoing=TRUE si lo enviamos nosotros,
       incluyendo copias de carbons enviadas desde otro dispositivo) */
    void (*message)(const CoreMsg *m);
    /* MAM (XEP-0313): fecha del último mensaje 1 a 1 guardado (0 = nada),
       si un mensaje ya está en el historial, y fin de la puesta al día */
    gint64 (*mam_since)(void);
    gboolean (*seen)(const char *peer, const char *id, gboolean outgoing);
    void (*mam_done)(gboolean ok, int count);
    /* XEP-0191: cambió la lista de bloqueados */
    void (*blocklist_changed)(void);
    /* último mensaje guardado de una sala (para pedir lo que falta) */
    gint64 (*room_since)(const char *room);
    /* terminó de traer del archivo: kind CORE_ARCH_OLDER (mensajes
       anteriores pedidos para una conversación) o CORE_ARCH_ROOM (lo que
       faltaba de una sala al entrar); count = mensajes recibidos */
    void (*archive_done)(const char *peer, int kind, int count);
    /* la sala tiene archivo (MAM): se recuerda para, al entrar, pedir
       todo al archivo (en orden) y no el historial corto de la entrada */
    gboolean (*room_mam_get)(const char *room);
    void (*room_mam_set)(const char *room, gboolean has);
    /* XEP-0424: el autor borró para todos el mensaje target_id (en 1 a 1
       el id del mensaje; en grupos el stanza-id de la sala). nick: en
       grupos, quién lo pide; own: lo borramos nosotros (otro dispositivo
       o el eco de la sala) */
    void (*retract)(const char *peer, const char *nick, const char *target_id,
                    gboolean own, gboolean groupchat);
    /* reacciones (XEP-0444): el conjunto completo de sender para target
       (emojis separados por "\n"; vacío = las quitó). sender: la
       dirección en chats, el apodo en grupos */
    void (*reaction)(const char *peer, const char *sender, const char *target_id,
                     const char *emojis, gboolean own, gint64 ts);
    /* el contacto recibió (level 1, XEP-0184/0333) o leyó (level 2,
       XEP-0333) nuestro mensaje "id" y, en el caso de leído, los
       anteriores. outgoing=TRUE: lo marcamos nosotros desde otro
       dispositivo (copia por carbons) */
    void (*receipt)(const char *peer_bare, const char *id, int level,
                    gboolean outgoing);
    void (*message_error)(const char *peer_bare, const char *text);
    void (*subscribe_request)(const char *bare);
    /* certificado no válido: la UI puede preguntar y llamar a core_connect
       con pinned_cert = sha256 */
    void (*cert_failed)(const char *sha256, const char *subject,
                        const char *issuer, const char *reason);

    /* --- avatares e información pública --- */
    /* el contacto anunció su avatar: hash SHA-1 en hex, "" = no tiene */
    void (*avatar_hint)(const char *bare, const char *hash, AvatarSource src);
    void (*avatar_data)(const char *bare, const char *hash,
                        const guchar *data, gsize len);
    void (*vcard)(const char *bare, const CoreVCard *v); /* v NULL = error */
    void (*version)(const char *full, const char *name, const char *ver);

    /* --- grupos (MUC, XEP-0045) --- */
    void (*muc_state)(const char *room, gboolean joined, const char *error);
    void (*muc_occupant)(const char *room, const char *nick, PresenceShow show,
                         const char *role, const char *affiliation,
                         const char *real_jid, gboolean gone);
    /* id: estable de la sala (XEP-0359) para no duplicar;
       msg_id: el id que puso quien lo envió (al que apuntan las
       correcciones); replace_id: si es una corrección (XEP-0308) */
    void (*muc_message)(const char *room, const char *nick, const char *body,
                        gint64 ts, const char *id, const char *msg_id,
                        const char *replace_id, gboolean own,
                        gboolean priv, int encryption);
    void (*muc_subject)(const char *room, const char *nick,
                        const char *subject);
    /* marcadores (XEP-0402): lista de grupos guardada en el servidor */
    /* aviso dentro de un grupo (expulsiones, cambios de rol, etc.) */
    void (*muc_notice)(const char *room, const char *text);
    void (*bookmark)(const char *room, const char *name, const char *nick,
                     gboolean autojoin, gboolean removed);
    /* cambió lo que sabemos de los dispositivos OMEMO de jid */
    void (*omemo_devices)(const char *jid);
} CoreCallbacks;

void core_init(const CoreCallbacks *cb, gboolean debug);

/* ---- varias cuentas ----
   Cada cuenta tiene un índice estable mientras corre el programa (las
   quitadas quedan libres, con jid NULL). Las funciones de abajo que
   reciben una dirección trabajan con la cuenta de esa dirección
   (core_account_for); las que no, con la elegida (core_account_select).
   Dentro de un callback, core_account_current() es la cuenta que lo
   produjo. */
int core_account_add(const char *jid);
void core_account_set_jid(int i, const char *jid);
void core_account_remove(int i);
int core_account_count(void);
const char *core_account_jid(int i);
CoreState core_account_state(int i);
gboolean core_account_auth_failed(int i);
int core_account_current(void);
int core_account_selected(void);
void core_account_select(int i);
/* la cuenta con la que se habla con jid: la última usada con esa
   dirección, la que la tiene en el roster o la sala, o la elegida */
int core_account_for(const char *jid);
int core_account_lookup(const char *jid);   /* igual, pero -1 si no se sabe */
int core_account_bound(const char *jid);    /* sólo si se usó o eligió (-1 si no) */
void core_account_bind(const char *jid, int i);
/* para código de la UI que usa directamente datos de una cuenta (p.ej.
   las claves OMEMO): prev = enter(i); …; leave(prev) */
int core_account_enter(int i);
void core_account_leave(int prev);
gboolean core_account_connect(int i, const CoreAccount *acc, PresenceShow show,
                              const char *status);
void core_account_disconnect(int i);
/* estado de la cuenta con la que se habla con jid */
CoreState core_state_for(const char *jid);
void core_shutdown(void);

gboolean core_connect(const CoreAccount *acc, PresenceShow show,
                      const char *status);
void core_disconnect(void);
CoreState core_get_state(void);
/* ping ya al servidor (o reintentar ya si se está esperando para
   reconectar) */
void core_check_connection(void);
/* TRUE si el último intento falló al autenticar (contraseña incorrecta) */
gboolean core_auth_failed(void);
const char *core_own_bare(void);

void core_set_presence(PresenceShow show, const char *status);
/* devuelve el id del mensaje (string interna válida hasta el próximo envío).
   replace_id != NULL: corrige ese mensaje anterior (XEP-0308) */
/* borrar para todos (XEP-0424): target_id = id del mensaje en 1 a 1, o el
   stanza-id que le dio la sala en grupos */
gboolean core_send_retract(const char *to_bare, gboolean groupchat,
                           const char *target_id);
/* bloqueo (XEP-0191): la lista vive en el servidor */
gboolean core_block(const char *jid);
gboolean core_unblock(const char *jid);
gboolean core_is_blocked(const char *jid);
GList *core_blocked_list(void);
/* bloquear o desbloquear en todas las cuentas conectadas */
void core_block_all(const char *jid, gboolean block);   /* g_list_free (las cadenas son internas) */
const char *core_send_message(const char *to_bare, const char *body,
                              const char *replace_id);
/* OMEMO (core_omemo.c). core_omemo_send cifra body para los
   dispositivos de jids (en un chat 1 a 1 puede ser NULL: se usa to) y lo
   manda; fn recibe el id del mensaje o un error. */
typedef void (*OmemoSentFn)(const char *to, const char *id, const char *error,
                            gpointer ud);
void core_omemo_send(const char *to, const char **jids, const char *body,
                     gboolean groupchat, const char *replace_id,
                     OmemoSentFn fn, gpointer ud);
gboolean core_omemo_ready(void);
gboolean core_omemo_supported(const char *jid);   /* pide la lista si hace falta */
void core_omemo_refresh(const char *jid);
void core_omemo_flush(const char *jid);
/* pide al archivo del servidor (MAM) hasta 100 mensajes anteriores a
   before (unix) de esa conversación o sala; FALSE si no se pudo pedir */
gboolean core_mam_older(const char *peer, gboolean room, gint64 before);
/* durante un callback de mensaje: CORE_ARCH_* */
int core_mam_delivery(void);
/* reacciones a un mensaje (emojis separados por "\n"; vacío = ninguna) */
gboolean core_send_reactions(const char *to_bare, gboolean groupchat,
                             const char *target_id, const char *emojis);    /* al cerrar la conversación */
void core_omemo_build_sessions(const char *jid);
/* JIDs reales de los participantes (grupos no anónimos); NULL si alguno
   no se conoce. Terminado en NULL, g_strfreev. */
char **core_muc_real_jids(const char *room);

/* subir archivos (XEP-0363). core_upload_max: -1 el servidor no lo
   ofrece, -2 todavía se está averiguando, 0 sin límite conocido, si no el
   máximo en bytes. */
gint64 core_upload_max(void);
typedef void (*UploadSlotFn)(const char *put_url, const char *get_url,
                             char **headers, const char *error, gpointer ud);
void core_upload_slot(const char *filename, gint64 size, const char *ctype,
                      UploadSlotFn fn, gpointer ud);
/* manda el enlace de un archivo subido (cuerpo + jabber:x:oob) */
const char *core_send_file(const char *to, const char *url, gboolean groupchat);
/* avisa al contacto que leímos hasta su mensaje "id" (XEP-0333) */
void core_send_displayed(const char *to_bare, const char *id);

void core_roster_add(const char *bare, const char *name, const char *group);
void core_roster_remove(const char *bare);
void core_subscription_answer(const char *bare, gboolean accept);

PresenceShow core_best_presence(const char *bare, const char **status);

const char *core_show_label(PresenceShow s);

/* roster y presencia */
const char *core_subscription(const char *bare); /* NULL = no es contacto */
GList *core_resources(const char *bare);          /* g_list_free_full(g_free) */
PresenceShow core_resource_presence(const char *bare, const char *resource,
                                    const char **status);

/* información pública y avatares */
void core_fetch_vcard(const char *bare);          /* NULL = la propia */
void core_fetch_avatar_meta(const char *bare);
void core_fetch_avatar_pep(const char *bare, const char *hash);
void core_fetch_version(const char *full_jid);
void core_vcard_free(CoreVCard *v);

/* grupos */
void core_muc_join(const char *room, const char *nick, const char *password);
void core_muc_leave(const char *room);
void core_muc_forget(const char *room);           /* salir y olvidar */
const char *core_muc_send(const char *room, const char *body,
                          const char *replace_id);
gboolean core_muc_joined(const char *room);
gboolean core_is_room(const char *bare);
const char *core_muc_nick(const char *room);
const char *core_muc_subject(const char *room);
int core_muc_count(const char *room);
const char *core_muc_real_jid(const char *room, const char *nick);
typedef void (*MucOccFn)(const char *nick, PresenceShow show, const char *role,
                         const char *affil, const char *real_jid, gpointer ud);
void core_muc_foreach(const char *room, MucOccFn fn, gpointer ud);
/* administración (XEP-0045). Las respuestas llegan a fn: error == NULL si
   salió bien. role: "none" (echar), "visitor", "participant", "moderator".
   affil: "outcast" (banear), "none", "member", "admin", "owner". */
typedef void (*MucAdminFn)(const char *room, const char *error, gpointer ud);
const char *core_muc_own_role(const char *room);
const char *core_muc_own_affil(const char *room);
const char *core_muc_role(const char *room, const char *nick);
const char *core_muc_affil(const char *room, const char *nick);
void core_muc_set_role(const char *room, const char *nick, const char *role,
                       const char *reason, MucAdminFn fn, gpointer ud);
void core_muc_set_affil(const char *room, const char *jid, const char *affil,
                        const char *reason, MucAdminFn fn, gpointer ud);
/* lista de una afiliación: fn(room, jids, reasons, error, ud), arrays
   terminados en NULL (se liberan después de la llamada) */
typedef void (*MucListFn)(const char *room, const char *affil,
                          char **jids, char **reasons, const char *error,
                          gpointer ud);
void core_muc_get_list(const char *room, const char *affil, MucListFn fn,
                       gpointer ud);
void core_muc_set_subject(const char *room, const char *subject);
/* eliminar el grupo para todos (sólo el dueño) */
void core_muc_destroy(const char *room, const char *reason, MucAdminFn fn,
                      gpointer ud);
void core_bookmark_set(const char *room, const char *name, const char *nick,
                       gboolean autojoin);
void core_bookmark_remove(const char *room);

#endif
