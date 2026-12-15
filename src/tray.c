/*
 * RhinoChat - tray.c: ícono en la bandeja del sistema.
 *
 * El rinoceronte con un globito rojo y el número de mensajes sin leer.
 * Un clic muestra u oculta la ventana; el clic derecho da el estado y
 * Salir. Si hay bandeja, cerrar la ventana la oculta y RhinoChat sigue
 * conectado; sin bandeja (otro escritorio, o el panel sin el área de
 * notificación), cerrar sale como antes, para no dejarlo inalcanzable.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <math.h>
#include "i18n.h"
#include "ui.h"
#include "avatar.h"

static struct {
    GtkStatusIcon *icon;
    int unread;
    int size;
    int win_x, win_y;
    gboolean have_pos;
} T;

static void refresh_icon(void)
{
    GdkPixbuf *pb;
    char *tip;
    if (!T.icon)
        return;
    pb = app_logo(T.size > 0 ? T.size : 22);
    if (pb && T.unread > 0) {
        GdkPixbuf *b = avatar_count_badge(pb, T.unread);
        g_object_unref(pb);
        pb = b;
    }
    if (pb) {
        gtk_status_icon_set_from_pixbuf(T.icon, pb);
        g_object_unref(pb);
    }
    tip = T.unread > 0
        ? g_strdup_printf(ngettext("RhinoChat — %d unread message",
                                   "RhinoChat — %d unread messages", T.unread), T.unread)
        : g_strdup("RhinoChat");
    gtk_status_icon_set_tooltip_text(T.icon, tip);
    g_free(tip);
}

void tray_set_unread(int n)
{
    if (n == T.unread)
        return;
    T.unread = n;
    refresh_icon();
}

gboolean tray_available(void)
{
    return T.icon && gtk_status_icon_is_embedded(T.icon);
}

/* traer la ventana principal al frente (desde la bandeja o un aviso) */
void tray_show_window(void)
{
    GtkWidget *w = buddy_window();
    if (!w)
        return;
    if (!gtk_widget_get_visible(w) && T.have_pos)
        gtk_window_move(GTK_WINDOW(w), T.win_x, T.win_y);
    gtk_widget_show(w);
    gtk_window_deiconify(GTK_WINDOW(w));
    gtk_window_present(GTK_WINDOW(w));
}

void tray_hide_window(void)
{
    GtkWidget *w = buddy_window();
    if (!w || !gtk_widget_get_visible(w))
        return;
    buddy_save_geometry();
    gtk_window_get_position(GTK_WINDOW(w), &T.win_x, &T.win_y);
    T.have_pos = TRUE;
    gtk_widget_hide(w);
}

static void on_activate(GtkStatusIcon *si, gpointer ud)
{
    GtkWidget *w = buddy_window();
    (void)si; (void)ud;
    /* visible y al frente: se oculta; si no, se trae */
    if (w && gtk_widget_get_visible(w) && gtk_window_is_active(GTK_WINDOW(w)))
        tray_hide_window();
    else
        tray_show_window();
}

static void m_show(GtkMenuItem *mi, gpointer ud) { (void)mi; (void)ud; tray_show_window(); }
static void m_quit(GtkMenuItem *mi, gpointer ud) { (void)mi; (void)ud; app_quit(); }
static void m_clear(GtkMenuItem *mi, gpointer ud) { (void)mi; (void)ud; buddy_clear_alerts(); }

static void m_volume(GtkMenuItem *mi, gpointer ud)
{
    (void)ud;
    if (gtk_check_menu_item_get_active(GTK_CHECK_MENU_ITEM(mi)))
        notify_set_volume(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(mi), "vol")), TRUE);
}

/* Volumen de los avisos ▸ Silencio / 25 / 50 / 75 / 100 % */
static GtkWidget *volume_menu(void)
{
    static const int levels[] = { 0, 25, 50, 75, 100 };
    GtkWidget *item, *sub = gtk_menu_new(), *mi;
    GSList *group = NULL;
    int cur = notify_volume(), best = 0;
    guint i;
    const char *icon = cur == 0 ? "audio-volume-muted" : cur < 40 ? "audio-volume-low"
                     : cur < 75 ? "audio-volume-medium" : "audio-volume-high";
    for (i = 1; i < G_N_ELEMENTS(levels); i++)   /* el nivel más cercano */
        if (ABS(levels[i] - cur) < ABS(levels[best] - cur))
            best = i;
    for (i = 0; i < G_N_ELEMENTS(levels); i++) {
        char *t = levels[i] ? g_strdup_printf("%d%%", levels[i]) : g_strdup(_("Muted"));
        mi = gtk_radio_menu_item_new_with_label(group, t);
        g_free(t);
        group = gtk_radio_menu_item_get_group(GTK_RADIO_MENU_ITEM(mi));
        g_object_set_data(G_OBJECT(mi), "vol", GINT_TO_POINTER(levels[i]));
        if ((int)i == best)
            gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(mi), TRUE);
        g_signal_connect(mi, "toggled", G_CALLBACK(m_volume), NULL);
        gtk_menu_shell_append(GTK_MENU_SHELL(sub), mi);
    }
    {
        char *t = cur ? g_strdup_printf(_("Notification _Volume (%d%%)"), cur)
                      : g_strdup(_("Notification _Volume (muted)"));
        item = gtk_image_menu_item_new_with_mnemonic(t);
        g_free(t);
    }
    gtk_image_menu_item_set_image(GTK_IMAGE_MENU_ITEM(item),
        gtk_image_new_from_icon_name(icon, GTK_ICON_SIZE_MENU));
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(item), sub);
    return item;
}

static void m_status(GtkMenuItem *mi, gpointer ud)
{
    (void)ud;
    if (gtk_check_menu_item_get_active(GTK_CHECK_MENU_ITEM(mi)))
        buddy_set_show(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(mi), "show")));
}

static gboolean destroy_menu(gpointer m)
{
    gtk_widget_destroy(GTK_WIDGET(m));
    return FALSE;
}

static void on_menu_done(GtkMenuShell *m, gpointer ud)
{
    (void)ud;
    g_idle_add(destroy_menu, m);   /* deactivate llega antes que activate */
}

static void on_popup(GtkStatusIcon *si, guint button, guint time, gpointer ud)
{
    static const PresenceShow shows[] = {
        SHOW_AVAILABLE, SHOW_AWAY, SHOW_XA, SHOW_DND, SHOW_OFFLINE
    };
    GtkWidget *menu = gtk_menu_new(), *mi;
    GSList *group = NULL;
    PresenceShow cur = buddy_get_show();
    guint i;
    (void)ud;

    mi = gtk_image_menu_item_new_with_mnemonic(_("_Show RhinoChat"));
    {
        GdkPixbuf *pb = app_logo(16);
        if (pb) {
            gtk_image_menu_item_set_image(GTK_IMAGE_MENU_ITEM(mi),
                                          gtk_image_new_from_pixbuf(pb));
            g_object_unref(pb);
        }
    }
    g_signal_connect(mi, "activate", G_CALLBACK(m_show), NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), mi);
    mi = gtk_image_menu_item_new_with_mnemonic(_("C_lear Notifications"));
    gtk_image_menu_item_set_image(GTK_IMAGE_MENU_ITEM(mi),
        gtk_image_new_from_stock(GTK_STOCK_CLEAR, GTK_ICON_SIZE_MENU));
    gtk_widget_set_sensitive(mi, buddy_alert_count() > 0);
    g_signal_connect(mi, "activate", G_CALLBACK(m_clear), NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), mi);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), volume_menu());
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
    for (i = 0; i < G_N_ELEMENTS(shows); i++) {
        mi = gtk_radio_menu_item_new_with_label(group, core_show_label(shows[i]));
        group = gtk_radio_menu_item_get_group(GTK_RADIO_MENU_ITEM(mi));
        g_object_set_data(G_OBJECT(mi), "show", GINT_TO_POINTER(shows[i]));
        if (shows[i] == cur)
            gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(mi), TRUE);
        g_signal_connect(mi, "toggled", G_CALLBACK(m_status), NULL);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), mi);
    }
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
    mi = gtk_image_menu_item_new_from_stock(GTK_STOCK_QUIT, NULL);
    g_signal_connect(mi, "activate", G_CALLBACK(m_quit), NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), mi);
    g_signal_connect(menu, "deactivate", G_CALLBACK(on_menu_done), NULL);
    gtk_widget_show_all(menu);
    gtk_menu_popup(GTK_MENU(menu), NULL, NULL, gtk_status_icon_position_menu, si,
                   button, time);
}

static gboolean on_size(GtkStatusIcon *si, int size, gpointer ud)
{
    (void)si; (void)ud;
    T.size = size;
    refresh_icon();
    return TRUE;
}

void tray_init(void)
{
    T.icon = gtk_status_icon_new();
    gtk_status_icon_set_title(T.icon, "RhinoChat");
    gtk_status_icon_set_name(T.icon, "rhinochat");
    g_signal_connect(T.icon, "activate", G_CALLBACK(on_activate), NULL);
    g_signal_connect(T.icon, "popup-menu", G_CALLBACK(on_popup), NULL);
    g_signal_connect(T.icon, "size-changed", G_CALLBACK(on_size), NULL);
    refresh_icon();
    gtk_status_icon_set_visible(T.icon, TRUE);
}
