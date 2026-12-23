/*
 * RhinoChat - ui.h: interfaz GTK2. Una sola ventana fija:
 * a la izquierda Contactos/Grupos, a la derecha las conversaciones.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef RHINO_UI_H
#define RHINO_UI_H

#include <gtk/gtk.h>
#include <gdk/gdkkeysyms.h>
#include "core.h"

#define RHINO_NAME    "RhinoChat"
#define RHINO_VERSION RHINO_CORE_VERSION

#define LIST_AVATAR 24
#define HEAD_AVATAR 40

/* ---- main.c ---- */
void app_connect(void);
void app_quit(void);
void app_restart(void);
const char *app_account_jid(void);
char *app_default_nick(void);          /* parte local del JID (g_free) */
GdkPixbuf *app_logo(int size);         /* el ícono: el globo con el rinoceronte chico */
GdkPixbuf *app_brand_logo(int size);   /* el logo: el rinoceronte grande (nueva referencia) */
/* varias cuentas (índice = el del núcleo) */
const char *app_account_for(const char *peer);   /* cuenta para hablar con peer */
int app_account_n(void);                         /* cuántas hay configuradas */
int app_account_index(const char *jid);
int app_account_slot(int i);
const char *app_account_color(int i);
void app_set_session_password_for(int i, const char *pw);
void app_connect_account(int i);
void app_account_disconnect(int i);
void app_account_reconnect(int i);
int app_account_new(void);
void app_account_saved(int i, const char *old_jid);
void app_account_remove(int i);
void app_account_set_enabled(int i, gboolean on);
gboolean app_account_enabled(int i);
/* devolver al sistema la memoria liberada (al cerrar pestañas, ventanas) */
void app_trim_memory(void);

/* ---- ui_buddy.c: ventana, contactos y grupos ---- */
GtkWidget *buddy_window_create(void);
GtkWidget *buddy_window(void);
void buddy_save_geometry(void);
void buddy_roster_item(const char *bare, const char *name,
                       const char *group, const char *sub);
void buddy_roster_removed(const char *bare);
void buddy_presence_changed(const char *bare);
void buddy_state_changed(CoreState st, const char *error);
void buddy_clear(void);
void buddy_clear_account(int i);   /* quita los contactos de esa cuenta */
void buddy_accounts_changed(void);
void buddy_style_changed(void);
void buddy_open(const char *jid);          /* abre la conversación o el grupo */
void buddy_set_show(PresenceShow s);       /* cambia el estado (desde la bandeja) */
PresenceShow buddy_get_show(void);

/* tray.c: ícono en la bandeja */
void tray_init(void);
void tray_set_unread(int n);
gboolean tray_available(void);
void tray_show_window(void);
void tray_hide_window(void);

/* notify.c: avisos de escritorio */
void notify_init(void);
void notify_message(const char *jid, const char *name, const char *sender,
                    const char *body, gboolean room);
void notify_clear(const char *jid);
gboolean notify_muted(const char *jid);
void notify_set_muted(const char *jid, gboolean muted);
void notify_clear_all(void);
int notify_volume(void);                          /* 0–100 % del sistema */
void notify_set_volume(int vol, gboolean preview);
void buddy_volume_changed(void);
gboolean notify_mentions(const char *body, const char *nick);
char *notify_default_sound(void);   /* el sonido que viene con RhinoChat */   /* preferencias de la barra lateral */ /* se agregó, quitó o cambió una cuenta */
/* marca de color de la cuenta de jid (markup, "" con una sola cuenta) */
char *buddy_account_mark(const char *jid);
void buddy_avatar_changed(const char *bare);
void buddy_set_unread(const char *bare, int n);
int buddy_get_unread(const char *bare);
int buddy_alert_count(void);
void buddy_room_alert(const char *room);
void buddy_clear_alerts(void);
/* hubo actividad: reordenar la pestaña Recientes (se agrupa en un idle) */
void buddy_recent_changed(void);
void buddy_unclose(const char *jid);   /* vuelve a mostrarla en Recientes */
/* marca en la barra lateral la conversación que se está viendo */
void buddy_select(const char *jid);
void chat_close_account(int i);
void groups_forget_account(int i);   /* saca de la lista los grupos de esa cuenta */
void chat_accounts_changed(void);
/* cambió el roster o la lista de bloqueados */
void chat_contacts_changed(void);
void buddy_blocklist_changed(void);
void dialog_blocked(void);
void dialog_blocked_refresh(void);
const char *buddy_display_name(const char *bare);
gboolean buddy_is_contact(const char *bare);
GdkPixbuf *status_icon(PresenceShow s);

/* grupos */
void groups_load_local(void);
void groups_add(const char *room, const char *name, const char *nick,
                gboolean autojoin, gboolean save);
void groups_forget(const char *room);
void groups_update(const char *room);
void groups_bookmark(const char *room, const char *name, const char *nick,
                     gboolean autojoin, gboolean removed);
gboolean groups_has(const char *room);
void groups_join(const char *room);          /* entra y abre la pestaña */
void groups_leave(const char *room);         /* sale y deja de entrar solo */
gboolean groups_autojoin(const char *room);
void groups_set_autojoin(const char *room, gboolean on);

/* ---- ui_groupadmin.c: opciones y administración de grupos ---- */
/* para "deactivate" de un menú emergente: GTK2 emite deactivate antes que
   el activate del ítem elegido, así que se destruye recién en un idle */
void menu_destroy_later(GtkWidget *menu, gpointer ud);
void groupadmin_room_menu(const char *room, guint button, guint32 time);
void groupadmin_occupant_menu(const char *room, const char *nick,
                              guint button, guint32 time);
void groupadmin_lists(const char *room);
const char *groups_name(const char *room);

/* ---- ui_chat.c: conversaciones ---- */
GtkWidget *chat_panel_create(GtkWidget *toplevel);
void chat_open(const char *bare, gboolean focus);
const char *chat_current_peer(void);   /* pestaña elegida, o NULL */
gint64 chat_mam_since(void);
gint64 chat_room_since(const char *room);
gboolean chat_seen(const char *peer, const char *id, gboolean outgoing);
void chat_mam_done(gboolean ok, int count);
void chat_archive_done(const char *peer, int kind, int count);
void chat_reaction(const char *peer, const char *sender, const char *target,
                   const char *emojis, gboolean own, gint64 ts);
gboolean chat_room_mam_get(const char *room);
void chat_room_mam_set(const char *room, gboolean has);
void chat_retracted(const char *peer, const char *nick, const char *target,
                    gboolean own, gboolean groupchat);
void chat_close(const char *bare);
gboolean chat_uses_omemo(const char *bare);
void chat_incoming(const CoreMsg *m);
void chat_receipt(const char *bare, const char *id, int level,
                  gboolean outgoing);
void chat_error(const char *bare, const char *text);
void chat_presence_changed(const char *bare);
/* bare está en la lista de contactos: sus adjuntos ya se pueden bajar */
void chat_contact_known(const char *bare);
void chat_state_changed(CoreState st);
void chat_avatar_changed(const char *bare);
void chat_apply_style(void);
void chat_muc_state(const char *room, gboolean joined, const char *error);
void chat_muc_occupant(const char *room, const char *nick, PresenceShow show,
                       const char *role, const char *affil,
                       const char *real_jid, gboolean gone);
void chat_muc_message(const char *room, const char *nick, const char *body,
                      gint64 ts, const char *id, const char *msg_id,
                      const char *replace_id, gboolean own, gboolean priv,
                      int encryption);
/* OMEMO: cambiaron los dispositivos de jid */
void chat_omemo_devices(const char *jid);

/* ---- ui_omemo.c: huellas y confianza ---- */
void omemo_dialog_show(const char *bare, gboolean room);
void omemo_dialog_refresh(const char *jid);
void chat_muc_subject(const char *room, const char *nick, const char *subject);
void chat_muc_notice(const char *room, const char *text);
/* aviso en la pestaña del grupo (si está abierta) */
void chat_room_info(const char *room, const char *text, gboolean error);

/* ---- ui_dialogs.c ---- */
void dialog_account(int i, gboolean connect_after);   /* i = -1: nueva */
void dialog_password(int i);
void dialog_accounts(void);
void dialog_accounts_refresh(void);
/* selector de cuenta para los diálogos (NULL si hay una sola) */
GtkWidget *account_combo_new(int active);
int account_combo_get(GtkWidget *combo);
void dialog_add_contact(const char *prefill_jid);
void dialog_new_message(void);
void dialog_join_group(const char *prefill_room);
void dialog_prefs(void);
void dialog_subscribe_request(const char *bare);
void dialog_cert_failed(const char *sha256, const char *subject,
                        const char *issuer, const char *reason);
void dialog_about(void);
void dialog_error(GtkWidget *parent, const char *fmt, ...) G_GNUC_PRINTF(2, 3);

/* ---- ui_profile.c: ficha pública de un contacto o grupo ---- */
void profile_show(const char *jid, const char *nick_hint);
void profile_show_room(const char *room);
void profile_on_vcard(const char *bare, const CoreVCard *v);
void profile_on_version(const char *full, const char *name, const char *ver);
void profile_avatar_changed(const char *bare);
void profile_presence_changed(const char *bare);

#endif
