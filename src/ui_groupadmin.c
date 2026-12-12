/*
 * RhinoChat - ui_groupadmin.c: opciones de un grupo (entrar, salir, quitar
 * de la lista, eliminar) y administración de participantes (XEP-0045):
 * echar, banear, voz, moderador, miembro, administrador y dueño, y las
 * listas de baneados, miembros, administradores y dueños.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include "ui.h"
#include "i18n.h"

/* jerarquía de afiliaciones */
static int affil_rank(const char *a)
{
    if (!g_strcmp0(a, "owner"))   return 4;
    if (!g_strcmp0(a, "admin"))   return 3;
    if (!g_strcmp0(a, "member"))  return 2;
    if (!g_strcmp0(a, "outcast")) return 0;
    return 1;
}

static const char *affil_label(const char *a)
{
    if (!g_strcmp0(a, "outcast")) return _("Banned");
    if (!g_strcmp0(a, "member"))  return _("Members");
    if (!g_strcmp0(a, "admin"))   return _("Administrators");
    if (!g_strcmp0(a, "owner"))   return _("Owners");
    return a;
}

/* respuesta del servidor a una acción: se avisa en la pestaña del grupo */
static void admin_done(const char *room, const char *error, gpointer ud)
{
    char *what = ud;
    if (error) {
        char *t = g_strdup_printf(_("Could not %s: %s"), what, error);
        chat_room_info(room, t, TRUE);
        g_free(t);
    }
    g_free(what);
}

/* pregunta confirmación con un motivo opcional; devuelve NULL si se canceló */
static char *ask_reason(const char *title, const char *question,
                        const char *button, gboolean danger)
{
    GtkWidget *d, *box, *lbl, *entry;
    char *r = NULL;
    d = gtk_dialog_new_with_buttons(title, GTK_WINDOW(buddy_window()),
                                    GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
                                    GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                                    button, GTK_RESPONSE_OK, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
    box = gtk_vbox_new(FALSE, 8);
    gtk_container_set_border_width(GTK_CONTAINER(box), 10);
    lbl = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(lbl), question);
    gtk_label_set_line_wrap(GTK_LABEL(lbl), TRUE);
    gtk_widget_set_size_request(lbl, 360, -1);
    gtk_misc_set_alignment(GTK_MISC(lbl), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(box), lbl, FALSE, FALSE, 0);
    if (danger) {
        GtkWidget *w = gtk_label_new(NULL);
        gtk_label_set_markup(GTK_LABEL(w),
            _("<span foreground=\"#b00000\">This cannot be undone.</span>"));
        gtk_misc_set_alignment(GTK_MISC(w), 0, 0.5);
        gtk_box_pack_start(GTK_BOX(box), w, FALSE, FALSE, 0);
    }
    lbl = gtk_label_new(_("Reason (optional, others will see it):"));
    gtk_misc_set_alignment(GTK_MISC(lbl), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(box), lbl, FALSE, FALSE, 0);
    entry = gtk_entry_new();
    gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);
    gtk_box_pack_start(GTK_BOX(box), entry, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(d))),
                       box, TRUE, TRUE, 0);
    gtk_widget_set_size_request(d, 380, -1);
    gtk_widget_show_all(d);
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK)
        r = g_strdup(gtk_entry_get_text(GTK_ENTRY(entry)));
    gtk_widget_destroy(d);
    return r;
}

/* ------------------------------------------------------------------ */
/* menú de un participante                                             */

typedef struct {
    char *room, *nick, *jid;
} Target;

static void target_free(gpointer p)
{
    Target *t = p;
    g_free(t->room); g_free(t->nick); g_free(t->jid);
    g_free(t);
}

static Target *tgt(GtkMenuItem *mi)
{
    return g_object_get_data(G_OBJECT(mi), "target");
}

static void act_info(GtkMenuItem *mi, gpointer ud)
{
    Target *t = tgt(mi);
    char *key = g_strdup_printf("%s/%s", t->room, t->nick);
    (void)ud;
    if (t->jid)
        profile_show(t->jid, NULL);
    else
        profile_show(NULL, key);
    g_free(key);
}

static void act_kick(GtkMenuItem *mi, gpointer ud)
{
    Target *t = tgt(mi);
    char *esc = g_markup_escape_text(t->nick, -1);
    char *q = g_strdup_printf(_("Kick <b>%s</b> out of the group? They "
                                "will be able to join again."), esc);
    char *reason = ask_reason(_("Kick Out of the Group"), q, _("_Kick"), FALSE);
    (void)ud;
    if (reason)
        core_muc_set_role(t->room, t->nick, "none", reason, admin_done,
                          g_strdup(_("kick that person out")));
    g_free(reason); g_free(q); g_free(esc);
}

static void act_ban(GtkMenuItem *mi, gpointer ud)
{
    Target *t = tgt(mi);
    char *esc = g_markup_escape_text(t->nick, -1);
    char *q = g_strdup_printf(_("Ban <b>%s</b> (%s)? They will not be able "
                                "to join again until you remove them from "
                                "the ban list."), esc, t->jid);
    char *reason = ask_reason(_("Ban from the Group"), q, _("_Ban"), FALSE);
    (void)ud;
    if (reason)
        core_muc_set_affil(t->room, t->jid, "outcast", reason, admin_done,
                           g_strdup(_("ban that person")));
    g_free(reason); g_free(q); g_free(esc);
}

static void act_role(GtkMenuItem *mi, gpointer role)
{
    Target *t = tgt(mi);
    core_muc_set_role(t->room, t->nick, role, NULL, admin_done,
                      g_strdup(_("change the role")));
}

static void act_affil(GtkMenuItem *mi, gpointer affil)
{
    Target *t = tgt(mi);
    core_muc_set_affil(t->room, t->jid, affil, NULL, admin_done,
                       g_strdup(_("change the privileges")));
}

static GtkWidget *add(GtkWidget *menu, const char *stock, const char *label,
                      GCallback cb, gpointer data, Target *t, gboolean sens)
{
    GtkWidget *mi = stock ? gtk_image_menu_item_new_from_stock(stock, NULL)
                          : gtk_menu_item_new_with_mnemonic(label);
    if (stock)
        gtk_menu_item_set_label(GTK_MENU_ITEM(mi), label);
    gtk_menu_item_set_use_underline(GTK_MENU_ITEM(mi), TRUE);
    if (t)
        g_object_set_data(G_OBJECT(mi), "target", t);
    if (cb)
        g_signal_connect(mi, "activate", cb, data);
    gtk_widget_set_sensitive(mi, sens);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), mi);
    return mi;
}

static void sep(GtkWidget *menu)
{
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
}

static gboolean destroy_idle(gpointer w)
{
    gtk_widget_destroy(w);
    g_object_unref(w);
    return FALSE;
}

void menu_destroy_later(GtkWidget *menu, gpointer ud)
{
    (void)ud;
    g_idle_add(destroy_idle, g_object_ref(menu));
}

static void popup(GtkWidget *menu, guint button, guint32 time)
{
    gtk_widget_show_all(menu);
    g_signal_connect(menu, "deactivate", G_CALLBACK(menu_destroy_later), NULL);
    gtk_menu_popup(GTK_MENU(menu), NULL, NULL, NULL, NULL, button, time);
}

void groupadmin_occupant_menu(const char *room, const char *nick,
                              guint button, guint32 time)
{
    GtkWidget *menu = gtk_menu_new(), *mi;
    Target *t = g_new0(Target, 1);
    const char *my_role = core_muc_own_role(room);
    const char *my_affil = core_muc_own_affil(room);
    const char *role = core_muc_role(room, nick);
    const char *affil = core_muc_affil(room, nick);
    const char *jid = core_muc_real_jid(room, nick);
    gboolean online = core_get_state() == CORE_CONNECTED && core_muc_joined(room);
    gboolean me = !g_strcmp0(nick, core_muc_nick(room));
    gboolean mod = online && !g_strcmp0(my_role, "moderator") && !me;
    int mine = affil_rank(my_affil), theirs = affil_rank(affil);
    /* sólo se puede actuar sobre quien está por debajo en la jerarquía
       (el dueño puede todo); el servidor tiene la última palabra */
    gboolean above = mine == 4 || theirs < mine;
    gboolean admin = online && !me && mine >= 3 && above;

    t->room = g_strdup(room);
    t->nick = g_strdup(nick);
    t->jid = g_strdup(jid);
    g_object_set_data_full(G_OBJECT(menu), "target", t, target_free);

    add(menu, GTK_STOCK_INFO, _("Show _Information"), G_CALLBACK(act_info), NULL,
        t, TRUE);
    if (!mod && !admin) {
        popup(menu, button, time);
        return;
    }
    sep(menu);
    add(menu, NULL, _("_Kick Out of the Group…"), G_CALLBACK(act_kick), NULL, t,
        mod && theirs < 3);
    mi = add(menu, NULL, _("_Ban…"), G_CALLBACK(act_ban), NULL, t,
             admin && jid);
    if (!jid)
        gtk_widget_set_tooltip_text(mi, _("The group does not show you "
                                          "their real address, so they "
                                          "cannot be banned"));
    sep(menu);
    if (!g_strcmp0(role, "visitor"))
        add(menu, NULL, _("Give _Voice"), G_CALLBACK(act_role), "participant", t,
            mod);
    else if (!g_strcmp0(role, "participant"))
        add(menu, NULL, _("Remove _Voice"), G_CALLBACK(act_role), "visitor", t,
            mod && theirs < 3);
    if (!g_strcmp0(role, "moderator"))
        add(menu, NULL, _("Remove _Moderator"), G_CALLBACK(act_role),
            "participant", t, admin && theirs < 3);
    else
        add(menu, NULL, _("Make _Moderator"), G_CALLBACK(act_role), "moderator",
            t, admin);
    if (jid) {
        sep(menu);
        if (theirs == 2)
            add(menu, NULL, _("Remove M_ember"), G_CALLBACK(act_affil), "none",
                t, admin);
        else if (theirs < 2)
            add(menu, NULL, _("Make M_ember"), G_CALLBACK(act_affil), "member",
                t, admin);
        if (theirs == 3)
            add(menu, NULL, _("Remove _Administrator"), G_CALLBACK(act_affil),
                "member", t, admin && mine == 4);
        else if (theirs < 3)
            add(menu, NULL, _("Make _Administrator"), G_CALLBACK(act_affil),
                "admin", t, admin && mine == 4);
        if (theirs == 4)
            add(menu, NULL, _("Remove _Owner"), G_CALLBACK(act_affil), "admin",
                t, online && !me && mine == 4);
        else
            add(menu, NULL, _("Make _Owner"), G_CALLBACK(act_affil), "owner",
                t, admin && mine == 4);
    }
    popup(menu, button, time);
}

/* ------------------------------------------------------------------ */
/* menú del grupo                                                      */

static const char *mroom(GtkMenuItem *mi)
{
    return g_object_get_data(G_OBJECT(mi), "room");
}

static void r_open(GtkMenuItem *mi, gpointer ud)
{
    (void)ud;
    if (core_muc_joined(mroom(mi)))
        chat_open(mroom(mi), TRUE);
    else
        groups_join(mroom(mi));
}

static void r_leave(GtkMenuItem *mi, gpointer ud)  { (void)ud; groups_leave(mroom(mi)); }
static void r_info(GtkMenuItem *mi, gpointer ud)   { (void)ud; profile_show_room(mroom(mi)); }
static void r_lists(GtkMenuItem *mi, gpointer ud)  { (void)ud; groupadmin_lists(mroom(mi)); }

static void r_autojoin(GtkCheckMenuItem *mi, gpointer ud)
{
    (void)ud;
    groups_set_autojoin(g_object_get_data(G_OBJECT(mi), "room"),
                        gtk_check_menu_item_get_active(mi));
}

static void r_subject(GtkMenuItem *mi, gpointer ud)
{
    const char *room = mroom(mi);
    const char *cur = core_muc_subject(room);
    GtkWidget *d = gtk_dialog_new_with_buttons(_("Change the Topic"),
        GTK_WINDOW(buddy_window()), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, _("_Change"), GTK_RESPONSE_OK, NULL);
    GtkWidget *e = gtk_entry_new(), *box = gtk_vbox_new(FALSE, 6);
    GtkWidget *l = gtk_label_new(_("Group topic:"));
    (void)ud;
    gtk_container_set_border_width(GTK_CONTAINER(box), 10);
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
    gtk_entry_set_text(GTK_ENTRY(e), cur ? cur : "");
    gtk_entry_set_activates_default(GTK_ENTRY(e), TRUE);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
    gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), e, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(d))),
                       box, TRUE, TRUE, 0);
    gtk_widget_set_size_request(d, 400, -1);
    gtk_widget_show_all(d);
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK)
        core_muc_set_subject(room, gtk_entry_get_text(GTK_ENTRY(e)));
    gtk_widget_destroy(d);
}

static void r_forget(GtkMenuItem *mi, gpointer ud)
{
    char *room = g_strdup(mroom(mi));
    char *esc = g_markup_escape_text(groups_name(room), -1);
    char *q = g_strdup_printf(_("Leave <b>%s</b> and remove it from your "
                                "list and your bookmarks? The group keeps "
                                "existing and you can join again whenever "
                                "you want."), esc);
    GtkWidget *d = gtk_message_dialog_new_with_markup(GTK_WINDOW(buddy_window()),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, GTK_MESSAGE_QUESTION,
        GTK_BUTTONS_NONE, "%s", q);
    (void)ud;
    gtk_dialog_add_buttons(GTK_DIALOG(d), GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                           GTK_STOCK_REMOVE, GTK_RESPONSE_OK, NULL);
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK)
        groups_forget(room);
    gtk_widget_destroy(d);
    g_free(q); g_free(esc); g_free(room);
}

static void destroyed(const char *room, const char *error, gpointer ud)
{
    (void)ud;
    if (error) {
        char *t = g_strdup_printf(_("Could not delete the group: %s"), error);
        chat_room_info(room, t, TRUE);
        g_free(t);
        return;
    }
    groups_forget(room);
}

static void r_destroy(GtkMenuItem *mi, gpointer ud)
{
    const char *room = mroom(mi);
    char *esc = g_markup_escape_text(groups_name(room), -1);
    char *q = g_strdup_printf(_("Delete the group <b>%s</b> for "
                                "everyone?\nAll participants are kicked "
                                "out and the group stops existing on the "
                                "server."), esc);
    char *reason = ask_reason(_("Delete the Group"), q, _("_Delete"), TRUE);
    (void)ud;
    if (reason)
        core_muc_destroy(room, reason, destroyed, NULL);
    g_free(reason); g_free(q); g_free(esc);
}

static GtkWidget *radd(GtkWidget *menu, const char *stock, const char *label,
                       GCallback cb, const char *room, gboolean sens)
{
    GtkWidget *mi = add(menu, stock, label, cb, NULL, NULL, sens);
    g_object_set_data_full(G_OBJECT(mi), "room", g_strdup(room), g_free);
    return mi;
}

static void r_mute(GtkCheckMenuItem *mi, gpointer ud)
{
    (void)ud;
    notify_set_muted(g_object_get_data(G_OBJECT(mi), "room"),
                     gtk_check_menu_item_get_active(mi));
}

void groupadmin_room_menu(const char *room, guint button, guint32 time)
{
    GtkWidget *menu = gtk_menu_new(), *mi;
    gboolean online = core_get_state() == CORE_CONNECTED;
    gboolean in = core_muc_joined(room);
    int mine = affil_rank(core_muc_own_affil(room));
    gboolean mod = in && !g_strcmp0(core_muc_own_role(room), "moderator");

    radd(menu, GTK_STOCK_EDIT, in ? _("_Open") : _("_Join"), G_CALLBACK(r_open),
         room, in || online);
    radd(menu, GTK_STOCK_INFO, _("Group _Information"), G_CALLBACK(r_info),
         room, TRUE);
    mi = gtk_check_menu_item_new_with_mnemonic(_("Join when _connecting"));
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(mi),
                                   groups_autojoin(room));
    g_object_set_data_full(G_OBJECT(mi), "room", g_strdup(room), g_free);
    g_signal_connect(mi, "toggled", G_CALLBACK(r_autojoin), NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), mi);
    mi = gtk_check_menu_item_new_with_mnemonic(_("_Mute Notifications"));
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(mi), notify_muted(room));
    g_object_set_data_full(G_OBJECT(mi), "room", g_strdup(room), g_free);
    g_signal_connect(mi, "toggled", G_CALLBACK(r_mute), NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), mi);

    if (in && (mod || mine >= 3)) {
        sep(menu);
        radd(menu, NULL, _("Change the _Topic…"), G_CALLBACK(r_subject), room,
             online);
        radd(menu, GTK_STOCK_PROPERTIES,
             _("_Banned, Members and Administrators…"), G_CALLBACK(r_lists),
             room, online && mine >= 3);
    }
    sep(menu);
    radd(menu, GTK_STOCK_DISCONNECT, _("_Leave the Group"), G_CALLBACK(r_leave),
         room, in);
    radd(menu, GTK_STOCK_REMOVE, _("_Remove from the List and Bookmarks…"),
         G_CALLBACK(r_forget), room, TRUE);
    if (in && mine == 4)
        radd(menu, GTK_STOCK_DELETE, _("_Delete the Group…"),
             G_CALLBACK(r_destroy), room, online);
    popup(menu, button, time);
}

/* ------------------------------------------------------------------ */
/* listas de afiliación                                                */

static struct {
    GtkWidget *dlg, *combo, *view, *status, *btn_remove;
    GtkListStore *store;
    char *room;
} L;

static const char *const list_affils[] = { "outcast", "member", "admin", "owner" };

static const char *cur_affil(void)
{
    int i = gtk_combo_box_get_active(GTK_COMBO_BOX(L.combo));
    return list_affils[CLAMP(i, 0, 3)];
}

static void list_status(const char *text, gboolean error)
{
    char *esc = g_markup_escape_text(text ? text : "", -1);
    char *m = g_strdup_printf("<small><span foreground=\"%s\">%s</span></small>",
                              error ? "#b00000" : "#606060", esc);
    gtk_label_set_markup(GTK_LABEL(L.status), m);
    g_free(m);
    g_free(esc);
}

static void list_got(const char *room, const char *affil, char **jids,
                     char **reasons, const char *error, gpointer ud)
{
    int i;
    (void)ud;
    /* el diálogo puede haberse cerrado o cambiado de lista */
    if (!L.dlg || g_strcmp0(room, L.room) || g_strcmp0(affil, cur_affil()))
        return;
    gtk_list_store_clear(L.store);
    if (error) {
        list_status(error, TRUE);
        return;
    }
    for (i = 0; jids[i]; i++) {
        GtkTreeIter it;
        gtk_list_store_append(L.store, &it);
        gtk_list_store_set(L.store, &it, 0, jids[i], 1,
                           reasons[i] ? reasons[i] : "", -1);
    }
    {
        char *t = i ? g_strdup_printf(_("%d in the list"), i)
                    : g_strdup(_("The list is empty"));
        list_status(t, FALSE);
        g_free(t);
    }
}

static void list_reload(void)
{
    gtk_list_store_clear(L.store);
    list_status(_("Loading…"), FALSE);
    core_muc_get_list(L.room, cur_affil(), list_got, NULL);
}

static void list_changed(const char *room, const char *error, gpointer ud)
{
    (void)ud;
    if (!L.dlg || g_strcmp0(room, L.room))
        return;
    if (error)
        list_status(error, TRUE);
    else
        list_reload();
}

static void on_list_combo(GtkComboBox *cb, gpointer ud)
{
    (void)cb; (void)ud;
    list_reload();
}

static void on_list_add(GtkButton *b, gpointer ud)
{
    GtkWidget *d, *box, *e, *r, *l;
    char *title;
    (void)b; (void)ud;
    title = g_strdup_printf(_("Add to %s"), affil_label(cur_affil()));
    d = gtk_dialog_new_with_buttons(title, GTK_WINDOW(L.dlg),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_ADD, GTK_RESPONSE_OK, NULL);
    box = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(box), 10);
    l = gtk_label_new(_("Address (user@server):"));
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 0);
    e = gtk_entry_new();
    gtk_entry_set_activates_default(GTK_ENTRY(e), TRUE);
    gtk_box_pack_start(GTK_BOX(box), e, FALSE, FALSE, 0);
    l = gtk_label_new(_("Reason (optional):"));
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 0);
    r = gtk_entry_new();
    gtk_entry_set_activates_default(GTK_ENTRY(r), TRUE);
    gtk_box_pack_start(GTK_BOX(box), r, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(d))),
                       box, TRUE, TRUE, 0);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
    gtk_widget_set_size_request(d, 360, -1);
    gtk_widget_show_all(d);
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK) {
        char *jid = g_strstrip(g_strdup(gtk_entry_get_text(GTK_ENTRY(e))));
        if (strchr(jid, '@') || strchr(jid, '.'))
            core_muc_set_affil(L.room, jid, cur_affil(),
                               gtk_entry_get_text(GTK_ENTRY(r)), list_changed,
                               NULL);
        else
            list_status(_("That address does not look valid"), TRUE);
        g_free(jid);
    }
    gtk_widget_destroy(d);
    g_free(title);
}

static void on_list_remove(GtkButton *b, gpointer ud)
{
    GtkTreeModel *m;
    GtkTreeIter it;
    char *jid;
    (void)b; (void)ud;
    if (!gtk_tree_selection_get_selected(
            gtk_tree_view_get_selection(GTK_TREE_VIEW(L.view)), &m, &it))
        return;
    gtk_tree_model_get(m, &it, 0, &jid, -1);
    /* quitar de la lista = volver a no tener afiliación (desbanear, etc.) */
    core_muc_set_affil(L.room, jid, "none", NULL, list_changed, NULL);
    g_free(jid);
}

static void on_list_sel(GtkTreeSelection *sel, gpointer ud)
{
    (void)ud;
    gtk_widget_set_sensitive(L.btn_remove,
                             gtk_tree_selection_count_selected_rows(sel) > 0);
}

static void on_list_destroy(GtkWidget *w, gpointer ud)
{
    (void)w; (void)ud;
    L.dlg = NULL;
    g_free(L.room);
    L.room = NULL;
}

void groupadmin_lists(const char *room)
{
    GtkWidget *box, *row, *sw, *add_b, *lbl;
    GtkCellRenderer *r;
    GtkTreeViewColumn *col;
    int i;
    char *title;

    if (L.dlg) {
        gtk_widget_destroy(L.dlg);
    }
    L.room = g_strdup(room);
    title = g_strdup_printf(_("Manage %s"), groups_name(room));
    L.dlg = gtk_dialog_new_with_buttons(title, GTK_WINDOW(buddy_window()),
                                        GTK_DIALOG_DESTROY_WITH_PARENT,
                                        GTK_STOCK_CLOSE, GTK_RESPONSE_CLOSE, NULL);
    g_free(title);
    g_signal_connect(L.dlg, "response", G_CALLBACK(gtk_widget_destroy), NULL);
    g_signal_connect(L.dlg, "destroy", G_CALLBACK(on_list_destroy), NULL);
    gtk_window_set_default_size(GTK_WINDOW(L.dlg), 460, 380);

    box = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(box), 8);
    row = gtk_hbox_new(FALSE, 6);
    lbl = gtk_label_new_with_mnemonic(_("_List:"));
    gtk_box_pack_start(GTK_BOX(row), lbl, FALSE, FALSE, 0);
    L.combo = gtk_combo_box_new_text();
    for (i = 0; i < 4; i++)
        gtk_combo_box_append_text(GTK_COMBO_BOX(L.combo),
                                  affil_label(list_affils[i]));
    gtk_combo_box_set_active(GTK_COMBO_BOX(L.combo), 0);
    gtk_label_set_mnemonic_widget(GTK_LABEL(lbl), L.combo);
    g_signal_connect(L.combo, "changed", G_CALLBACK(on_list_combo), NULL);
    gtk_box_pack_start(GTK_BOX(row), L.combo, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);

    L.store = gtk_list_store_new(2, G_TYPE_STRING, G_TYPE_STRING);
    L.view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(L.store));
    g_object_unref(L.store);
    r = gtk_cell_renderer_text_new();
    col = gtk_tree_view_column_new_with_attributes(_("Address"), r, "text", 0, NULL);
    gtk_tree_view_column_set_expand(col, TRUE);
    gtk_tree_view_append_column(GTK_TREE_VIEW(L.view), col);
    r = gtk_cell_renderer_text_new();
    g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_END, "foreground", "#707070", NULL);
    col = gtk_tree_view_column_new_with_attributes(_("Reason"), r, "text", 1, NULL);
    gtk_tree_view_column_set_expand(col, TRUE);
    gtk_tree_view_append_column(GTK_TREE_VIEW(L.view), col);
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(L.view)),
                     "changed", G_CALLBACK(on_list_sel), NULL);
    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER,
                                   GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sw), L.view);
    gtk_box_pack_start(GTK_BOX(box), sw, TRUE, TRUE, 0);

    row = gtk_hbox_new(FALSE, 6);
    L.status = gtk_label_new(NULL);
    gtk_misc_set_alignment(GTK_MISC(L.status), 0, 0.5);
    gtk_label_set_ellipsize(GTK_LABEL(L.status), PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(row), L.status, TRUE, TRUE, 0);
    add_b = gtk_button_new_from_stock(GTK_STOCK_ADD);
    gtk_button_set_label(GTK_BUTTON(add_b), _("_Add…"));
    gtk_button_set_use_underline(GTK_BUTTON(add_b), TRUE);
    g_signal_connect(add_b, "clicked", G_CALLBACK(on_list_add), NULL);
    gtk_box_pack_start(GTK_BOX(row), add_b, FALSE, FALSE, 0);
    L.btn_remove = gtk_button_new_from_stock(GTK_STOCK_REMOVE);
    gtk_button_set_label(GTK_BUTTON(L.btn_remove), _("_Remove"));
    gtk_button_set_use_underline(GTK_BUTTON(L.btn_remove), TRUE);
    gtk_widget_set_tooltip_text(L.btn_remove,
        _("Removes the person from this list (for example, unbans them)"));
    gtk_widget_set_sensitive(L.btn_remove, FALSE);
    g_signal_connect(L.btn_remove, "clicked", G_CALLBACK(on_list_remove), NULL);
    gtk_box_pack_start(GTK_BOX(row), L.btn_remove, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(L.dlg))),
                       box, TRUE, TRUE, 0);
    gtk_widget_show_all(L.dlg);
    list_reload();
}
