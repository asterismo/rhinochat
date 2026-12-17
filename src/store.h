/*
 * RhinoChat - store.h: configuración (GKeyFile) e historial local (SQLite).
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef RHINO_STORE_H
#define RHINO_STORE_H

#include <glib.h>
#include "core.h"

gboolean store_init(char **error);
void store_close(void);

/* cuenta: devuelve FALSE si no hay cuenta configurada.
   Los campos de *acc deben liberarse con store_account_clear(). */
gboolean store_load_account(CoreAccount *acc, gboolean *remember_pw);
void store_save_account(const CoreAccount *acc, gboolean remember_pw);
void store_account_clear(CoreAccount *acc);
/* varias cuentas: cada una en su "ranura" del archivo de configuración */
int *store_account_slots(int *n);          /* g_free */
int store_account_new_slot(void);
gboolean store_load_account_slot(int slot, CoreAccount *acc, gboolean *remember_pw);
void store_save_account_slot(int slot, const CoreAccount *acc, gboolean remember_pw);
void store_remove_account_slot(int slot);
gboolean store_account_enabled(int slot);
void store_account_set_enabled(int slot, gboolean on);
void store_set_pinned_cert_slot(int slot, const char *sha256);
void store_set_pinned_cert(const char *sha256);

/* preferencias simples */
int  store_get_int(const char *key, int def);
void store_set_int(const char *key, int val);
char *store_get_str(const char *key);           /* g_free */
void store_set_str(const char *key, const char *val);

/* historial */
/* estado de un mensaje enviado */
enum { MSG_SENT = 0, MSG_RECEIVED = 1, MSG_READ = 2 };

typedef struct {
    gboolean outgoing;
    gint64 ts;
    const char *sender;   /* apodo en grupos, NULL en chats 1 a 1 */
    const char *body;
    const char *msg_id;   /* id que puso quien lo envió */
    int status;           /* MSG_SENT/RECEIVED/READ (sólo enviados) */
    gboolean edited;
    int encryption;       /* CORE_ENC_*: 0 sin cifrar, 1 OMEMO, ... */
    gint64 id;            /* fila en la base (sólo history_load_around) */
    gboolean retracted;   /* borrado para todos (XEP-0424) */
} HistoryRow;
typedef void (*HistoryFn)(const HistoryRow *r, gpointer ud);

/* stanza_id: id para no duplicar (en grupos, el de la sala);
   msg_id: el id del mensaje.
   Devuelve FALSE si el mensaje ya estaba (mismo stanza_id). */
/* igual que history_add, guardando si vino cifrado (CORE_ENC_*) */
gboolean history_add_enc(const char *account, const char *peer,
                         const char *sender, gboolean outgoing, gint64 ts,
                         const char *body, const char *stanza_id,
                         const char *msg_id, int encryption);
gboolean history_add(const char *account, const char *peer,
                     const char *sender, gboolean outgoing, gint64 ts,
                     const char *body, const char *stanza_id,
                     const char *msg_id);
/* corrección (XEP-0308): reemplaza el texto del mensaje msg_id del mismo
   remitente. FALSE si no se encontró. */
gboolean history_correct(const char *account, const char *peer,
                         const char *sender, gboolean outgoing,
                         const char *msg_id, const char *body);
/* recibido/leído; upto: también todos los enviados anteriores */
void history_set_status(const char *account, const char *peer,
                        const char *msg_id, int status, gboolean upto);

/* última actividad de cada conversación, de la más reciente a la más
   vieja (pestaña Recientes) */
typedef void (*RecentFn)(const char *peer, gint64 ts, const char *sender,
                         gboolean outgoing, const char *body, gpointer ud);
void history_recent(const char *account, int n, RecentFn fn, gpointer ud);

/* grupos guardados localmente (además de los marcadores del servidor) */
typedef struct {
    char *room, *nick, *name;
    char *account;    /* con qué cuenta (NULL: la primera, de antes) */
    gboolean autojoin;
} StoreRoom;
GList *store_rooms(void);                 /* lista de StoreRoom*, liberar con store_rooms_free */
void store_rooms_free(GList *l);
void store_room_set(const char *room, const char *nick, const char *name,
                    gboolean autojoin, const char *account);
void store_room_remove(const char *room);
void history_load_last(const char *account, const char *peer, int n,
                       HistoryFn fn, gpointer ud);

/* borrar para todos (XEP-0424): deja la marca sin el texto. id es el
   msg_id, o el stanza-id de la sala si by_sid. Devuelve el msg_id de la
   fila borrada (g_free) o NULL si no estaba. */
char *history_retract(const char *account, const char *peer, const char *sender,
                      gboolean outgoing, const char *id, gboolean by_sid);
/* stanza-id que la sala le dio a un mensaje propio (para borrarlo) */
char *history_stanza_id(const char *account, const char *peer, const char *msg_id);
char *history_room_sid(const char *account, const char *peer, const char *msg_id);
char *history_find_target(const char *account, const char *peer, const char *target,
                          gboolean *outgoing, char **sender);
void reaction_set(const char *account, const char *peer, const char *target,
                  const char *sender, const char *emojis, gint64 ts);
char *reaction_summary(const char *account, const char *peer, const char *target,
                       const char *me, char **mine, char **who);
/* borrar sólo de acá */
void history_delete(const char *account, const char *peer, const char *sender,
                    gboolean outgoing, const char *msg_id);

/* MAM: último mensaje 1 a 1 guardado, y si un id ya está */
gint64 history_newest_chat(const char *account);
gint64 history_oldest_peer(const char *account, const char *peer);
gint64 history_newest_peer(const char *account, const char *peer);
int history_count_since(const char *account, const char *peer, gint64 since);
gboolean history_seen(const char *account, const char *peer, const char *id);

/* adjuntos: url -> ruta relativa a la carpeta de archivos */
char *store_file_rel(const char *url);                  /* g_free o NULL */
gboolean store_file_rel_used(const char *rel);
void store_file_add(const char *url, const char *peer, gint64 ts, const char *rel);
/* todos los mensajes que son sólo un enlace (para ordenar adjuntos viejos) */
typedef void (*LinkScanFn)(const char *peer, gint64 ts, const char *body, gpointer ud);
void history_scan_links(LinkScanFn fn, gpointer ud);

/* búsqueda: minúsculas y sin tildes ("cancion" encuentra "Canción") */
char *text_fold(const char *s);                     /* g_free */
void text_fold_char(gunichar c, GString *out);

typedef struct {
    gint64 id;
    const char *peer;
    gboolean outgoing;
    gint64 ts;
    const char *sender;
    const char *body;
    int encryption;
} SearchHit;
typedef void (*SearchFn)(const SearchHit *h, gpointer ud);

/* mensajes con todas las palabras de query, del más nuevo al más viejo;
   peer NULL = en todos los chats. Devuelve cuántos encontró. */
int history_search(const char *account, const char *peer, const char *query,
                   int limit, SearchFn fn, gpointer ud);
/* el mensaje id con hasta n mensajes antes y n después */
void history_load_around(const char *account, const char *peer, gint64 id,
                         int n, HistoryFn fn, gpointer ud);

#endif
