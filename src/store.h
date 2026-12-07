/*
 * RhinoChat - store.h: configuración (GKeyFile) e historial local (SQLite).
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
void store_set_pinned_cert(const char *sha256);

/* preferencias simples */
int  store_get_int(const char *key, int def);
void store_set_int(const char *key, int val);
char *store_get_str(const char *key);           /* g_free */
void store_set_str(const char *key, const char *val);

/* historial */
/* sender: apodo en grupos, NULL en chats 1 a 1 */
typedef void (*HistoryFn)(gboolean outgoing, gint64 ts, const char *sender,
                          const char *body, gpointer ud);
/* devuelve FALSE si el mensaje ya estaba (mismo stanza_id) */
gboolean history_add(const char *account, const char *peer,
                     const char *sender, gboolean outgoing, gint64 ts,
                     const char *body, const char *stanza_id);

/* grupos guardados localmente (además de los marcadores del servidor) */
typedef struct {
    char *room, *nick, *name;
    gboolean autojoin;
} StoreRoom;
GList *store_rooms(void);                 /* lista de StoreRoom*, liberar con store_rooms_free */
void store_rooms_free(GList *l);
void store_room_set(const char *room, const char *nick, const char *name,
                    gboolean autojoin);
void store_room_remove(const char *room);
void history_load_last(const char *account, const char *peer, int n,
                       HistoryFn fn, gpointer ud);

#endif
