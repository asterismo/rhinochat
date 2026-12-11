/*
 * RhinoChat - ui_profile.c: ficha pública de un contacto (vCard, si es
 * contacto o no, dispositivos conectados y su cliente) y de un grupo.
 *
 * Las ventanas no son modales: la información llega de la red de a poco
 * y se va completando sola.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include "ui.h"
#include "avatar.h"
#include "i18n.h"

typedef struct {
    char *key;              /* jid, o "sala/apodo" si no hay jid real */
    char *jid;              /* NULL para participantes anónimos */
    GtkWidget *win, *avatar, *name, *jid_lbl, *contact, *res_lbl;
    GtkWidget *table, *vstatus, *btn_add;
    GHashTable *versions;   /* recurso -> "Cliente 1.2" */
    char *display;
} Profile;

static GHashTable *profiles; /* key -> Profile* */

static void profile_free(gpointer p)
{
    Profile *pr = p;
    g_free(pr->key);
    g_free(pr->jid);
    g_free(pr->display);
    g_hash_table_destroy(pr->versions);
    g_free(pr);
}

static void on_destroy(GtkWidget *w, Profile *p)
{
    (void)w;
    g_hash_table_remove(profiles, p->key);
}

static void set_avatar(Profile *p)
{
    GdkPixbuf *pb = avatar_get(p->key, p->display, 96);
    gtk_image_set_from_pixbuf(GTK_IMAGE(p->avatar), pb);
    g_object_unref(pb);
}

static void set_contact_line(Profile *p)
{
    const char *sub = p->jid ? core_subscription(p->jid) : NULL;
    const char *txt;
    char *m;
    if (!p->jid)
        txt = _("The group does not show their real address");
    else if (p->jid && !g_strcmp0(p->jid, app_account_jid()))
        txt = _("It's you");
    else if (!sub)
        txt = _("<span foreground=\"#b05000\">Not in your contacts</span>");
    else if (!strcmp(sub, "both"))
        txt = _("In your contacts · you see each other");
    else if (!strcmp(sub, "to"))
        txt = _("In your contacts · you see their status, but they don't see yours");
    else if (!strcmp(sub, "from"))
        txt = _("In your contacts · they see your status, you don't see theirs yet");
    else
        txt = _("In your contacts · waiting for authorization");
    m = g_strdup_printf("<small>%s</small>", txt);
    gtk_label_set_markup(GTK_LABEL(p->contact), m);
    g_free(m);
    if (p->btn_add)
        gtk_widget_set_visible(p->btn_add, p->jid && !sub &&
                               g_strcmp0(p->jid, app_account_jid()));
}

static void set_resources(Profile *p)
{
    GList *res, *l;
    GString *s = g_string_new(NULL);
    if (!p->jid) {
        gtk_label_set_text(GTK_LABEL(p->res_lbl), "");
        g_string_free(s, TRUE);
        return;
    }
    res = core_resources(p->jid);
    if (!res)
        g_string_append(s, _("<span foreground=\"#808080\">Offline (or not "
                             "sharing their status)</span>"));
    for (l = res; l; l = l->next) {
        const char *status = NULL;
        PresenceShow sh = core_resource_presence(p->jid, l->data, &status);
        const char *ver = g_hash_table_lookup(p->versions, l->data);
        char *r = g_markup_escape_text(l->data, -1);
        char *st = status && *status ? g_markup_escape_text(status, -1) : NULL;
        char *v = ver ? g_markup_escape_text(ver, -1) : NULL;
        g_string_append_printf(s, "%s<b>%s</b> — %s%s%s%s%s%s",
                               s->len ? "\n" : "", *r ? r : _("(no resource)"),
                               core_show_label(sh),
                               st ? ": " : "", st ? st : "",
                               v ? "  <span foreground=\"#808080\">(" : "",
                               v ? v : "", v ? ")</span>" : "");
        g_free(r); g_free(st); g_free(v);
    }
    gtk_label_set_markup(GTK_LABEL(p->res_lbl), s->str);
    g_string_free(s, TRUE);
    g_list_free_full(res, g_free);
}

static gboolean open_link(GtkLabel *l, const char *uri, gpointer ud)
{
    const char *browser = g_getenv("BROWSER");
    char *argv[] = { (char *)(browser && *browser ? browser : "xdg-open"),
                     (char *)uri, NULL };
    (void)l; (void)ud;
    g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL);
    return TRUE;
}

static void add_field(Profile *p, int *row, const char *label, const char *val,
                      gboolean link)
{
    GtkWidget *l, *v;
    char *m, *esc;
    if (!val || !*val)
        return;
    l = gtk_label_new(NULL);
    m = g_strdup_printf("<span foreground=\"#606060\">%s</span>", label);
    gtk_label_set_markup(GTK_LABEL(l), m);
    g_free(m);
    gtk_misc_set_alignment(GTK_MISC(l), 1, 0);
    v = gtk_label_new(NULL);
    esc = g_markup_escape_text(val, -1);
    if (link) {
        char *href = strchr(val, ':') ? g_strdup(esc)
                   : g_strdup_printf("%s%s", strchr(val, '@') ? "mailto:" : "https://", esc);
        m = g_strdup_printf("<a href=\"%s\">%s</a>", href, esc);
        g_free(href);
    } else {
        m = g_strdup(esc);
    }
    gtk_label_set_markup(GTK_LABEL(v), m);
    g_signal_connect(v, "activate-link", G_CALLBACK(open_link), NULL);
    gtk_label_set_selectable(GTK_LABEL(v), TRUE);
    gtk_label_set_line_wrap(GTK_LABEL(v), TRUE);
    gtk_widget_set_size_request(v, 260, -1);
    gtk_misc_set_alignment(GTK_MISC(v), 0, 0);
    g_free(m);
    g_free(esc);
    gtk_table_attach(GTK_TABLE(p->table), l, 0, 1, *row, *row + 1,
                     GTK_FILL, GTK_FILL, 0, 0);
    gtk_table_attach(GTK_TABLE(p->table), v, 1, 2, *row, *row + 1,
                     GTK_EXPAND | GTK_FILL, GTK_FILL, 0, 0);
    (*row)++;
}

static void on_send(GtkButton *b, Profile *p)
{
    (void)b;
    if (p->jid)
        chat_open(p->jid, TRUE);
    gtk_widget_destroy(p->win);
}

static void on_add(GtkButton *b, Profile *p)
{
    (void)b;
    dialog_add_contact(p->jid);
    set_contact_line(p);
}

static void on_close(GtkButton *b, Profile *p)
{
    (void)b;
    gtk_widget_destroy(p->win);
}

void profile_show(const char *jid, const char *nick_key)
{
    const char *key = jid ? jid : nick_key;
    Profile *p;
    GtkWidget *vb, *top, *info, *bb, *b, *sep;
    char *m, *esc;

    if (!key)
        return;
    if (!profiles)
        profiles = g_hash_table_new_full(g_str_hash, g_str_equal, NULL,
                                         profile_free);
    if ((p = g_hash_table_lookup(profiles, key))) {
        gtk_window_present(GTK_WINDOW(p->win));
        return;
    }
    p = g_new0(Profile, 1);
    p->key = g_strdup(key);
    p->jid = g_strdup(jid);
    p->versions = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    if (jid)
        p->display = g_strdup(buddy_display_name(jid));
    else {
        const char *slash = strrchr(nick_key, '/');
        p->display = g_strdup(slash ? slash + 1 : nick_key);
    }
    g_hash_table_insert(profiles, p->key, p);

    p->win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_transient_for(GTK_WINDOW(p->win), GTK_WINDOW(buddy_window()));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(p->win), TRUE);
    gtk_window_set_type_hint(GTK_WINDOW(p->win), GDK_WINDOW_TYPE_HINT_DIALOG);
    m = g_strdup_printf(_("Information about %s"), p->display);
    gtk_window_set_title(GTK_WINDOW(p->win), m);
    g_free(m);
    gtk_window_set_resizable(GTK_WINDOW(p->win), FALSE);
    g_signal_connect(p->win, "destroy", G_CALLBACK(on_destroy), p);

    vb = gtk_vbox_new(FALSE, 8);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 12);
    gtk_container_add(GTK_CONTAINER(p->win), vb);

    top = gtk_hbox_new(FALSE, 12);
    p->avatar = gtk_image_new();
    set_avatar(p);
    gtk_box_pack_start(GTK_BOX(top), p->avatar, FALSE, FALSE, 0);
    info = gtk_vbox_new(FALSE, 2);
    p->name = gtk_label_new(NULL);
    esc = g_markup_escape_text(p->display, -1);
    m = g_strdup_printf("<span size=\"x-large\" weight=\"bold\">%s</span>", esc);
    gtk_label_set_markup(GTK_LABEL(p->name), m);
    g_free(m);
    g_free(esc);
    gtk_misc_set_alignment(GTK_MISC(p->name), 0, 0.5);
    p->jid_lbl = gtk_label_new(jid ? jid : nick_key);
    gtk_label_set_selectable(GTK_LABEL(p->jid_lbl), TRUE);
    gtk_widget_set_can_focus(p->jid_lbl, FALSE); /* si no, abre todo seleccionado */
    gtk_misc_set_alignment(GTK_MISC(p->jid_lbl), 0, 0.5);
    p->contact = gtk_label_new(NULL);
    gtk_misc_set_alignment(GTK_MISC(p->contact), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(info), p->name, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(info), p->jid_lbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(info), p->contact, FALSE, FALSE, 4);
    gtk_box_pack_start(GTK_BOX(top), info, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(vb), top, FALSE, FALSE, 0);

    p->res_lbl = gtk_label_new(NULL);
    gtk_misc_set_alignment(GTK_MISC(p->res_lbl), 0, 0);
    gtk_label_set_line_wrap(GTK_LABEL(p->res_lbl), TRUE);
    gtk_box_pack_start(GTK_BOX(vb), p->res_lbl, FALSE, FALSE, 0);

    sep = gtk_hseparator_new();
    gtk_box_pack_start(GTK_BOX(vb), sep, FALSE, FALSE, 0);
    p->vstatus = gtk_label_new(NULL);
    gtk_misc_set_alignment(GTK_MISC(p->vstatus), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(vb), p->vstatus, FALSE, FALSE, 0);
    p->table = gtk_table_new(1, 2, FALSE);
    gtk_table_set_row_spacings(GTK_TABLE(p->table), 4);
    gtk_table_set_col_spacings(GTK_TABLE(p->table), 10);
    gtk_box_pack_start(GTK_BOX(vb), p->table, FALSE, FALSE, 0);

    bb = gtk_hbutton_box_new();
    gtk_button_box_set_layout(GTK_BUTTON_BOX(bb), GTK_BUTTONBOX_END);
    gtk_box_set_spacing(GTK_BOX(bb), 6);
    if (jid) {
        b = gtk_button_new_with_mnemonic(_("_Send Message"));
        gtk_button_set_image(GTK_BUTTON(b),
            gtk_image_new_from_stock(GTK_STOCK_EDIT, GTK_ICON_SIZE_BUTTON));
        g_signal_connect(b, "clicked", G_CALLBACK(on_send), p);
        gtk_container_add(GTK_CONTAINER(bb), b);
        p->btn_add = gtk_button_new_from_stock(GTK_STOCK_ADD);
        gtk_button_set_label(GTK_BUTTON(p->btn_add), _("_Add to Contacts"));
        gtk_button_set_use_underline(GTK_BUTTON(p->btn_add), TRUE);
        g_signal_connect(p->btn_add, "clicked", G_CALLBACK(on_add), p);
        gtk_container_add(GTK_CONTAINER(bb), p->btn_add);
    }
    b = gtk_button_new_from_stock(GTK_STOCK_CLOSE);
    g_signal_connect(b, "clicked", G_CALLBACK(on_close), p);
    gtk_container_add(GTK_CONTAINER(bb), b);
    gtk_box_pack_start(GTK_BOX(vb), bb, FALSE, FALSE, 4);

    gtk_widget_show_all(p->win);
    set_contact_line(p);
    set_resources(p);

    if (!jid) {
        gtk_label_set_markup(GTK_LABEL(p->vstatus),
            _("<small><i>No public information: this group is anonymous.</i></small>"));
    } else if (core_get_state() != CORE_CONNECTED) {
        gtk_label_set_markup(GTK_LABEL(p->vstatus),
            _("<small><i>Offline: the public information cannot be requested.</i></small>"));
    } else {
        GList *res = core_resources(jid), *l;
        gtk_label_set_markup(GTK_LABEL(p->vstatus),
            _("<small><i>Requesting public information…</i></small>"));
        core_fetch_vcard(jid);
        for (l = res; l; l = l->next) {
            char *full = g_strdup_printf("%s/%s", jid, (char *)l->data);
            core_fetch_version(full);
            g_free(full);
        }
        g_list_free_full(res, g_free);
    }
}

void profile_on_vcard(const char *bare, const CoreVCard *v)
{
    Profile *p = profiles && bare ? g_hash_table_lookup(profiles, bare) : NULL;
    int row = 0;
    char *loc = NULL;
    if (!p)
        return;
    if (!v) {
        gtk_label_set_markup(GTK_LABEL(p->vstatus),
            _("<small><i>Publishes no public information.</i></small>"));
        return;
    }
    if (v->fn && *v->fn) {
        char *esc = g_markup_escape_text(v->fn, -1);
        char *m = g_strdup_printf("<span size=\"x-large\" weight=\"bold\">%s</span>", esc);
        gtk_label_set_markup(GTK_LABEL(p->name), m);
        g_free(esc);
        g_free(m);
    }
    if (v->locality || v->country)
        loc = g_strjoin(v->locality && v->country ? ", " : "",
                        v->locality ? v->locality : "",
                        v->country ? v->country : "", NULL);
    add_field(p, &row, _("Nickname"), v->nickname, FALSE);
    add_field(p, &row, _("Description"), v->desc, FALSE);
    add_field(p, &row, _("Location"), loc, FALSE);
    add_field(p, &row, _("Organization"), v->org, FALSE);
    add_field(p, &row, _("Email"), v->email, TRUE);
    add_field(p, &row, _("Website"), v->url, TRUE);
    add_field(p, &row, _("Phone"), v->tel, FALSE);
    add_field(p, &row, _("Birthday"), v->bday, FALSE);
    g_free(loc);
    if (row) {
        gtk_widget_hide(p->vstatus);
        gtk_widget_show_all(p->table);
    } else {
        gtk_label_set_markup(GTK_LABEL(p->vstatus),
            _("<small><i>Their public profile is empty.</i></small>"));
    }
}

void profile_on_version(const char *full, const char *name, const char *ver)
{
    const char *slash = full ? strchr(full, '/') : NULL;
    char *bare;
    Profile *p;
    if (!slash || !name)
        return;
    bare = g_strndup(full, slash - full);
    p = profiles ? g_hash_table_lookup(profiles, bare) : NULL;
    if (p) {
        g_hash_table_replace(p->versions, g_strdup(slash + 1),
                             ver ? g_strdup_printf("%s %s", name, ver)
                                 : g_strdup(name));
        set_resources(p);
    }
    g_free(bare);
}

void profile_avatar_changed(const char *bare)
{
    Profile *p = profiles && bare ? g_hash_table_lookup(profiles, bare) : NULL;
    if (p)
        set_avatar(p);
}

void profile_presence_changed(const char *bare)
{
    Profile *p = profiles && bare ? g_hash_table_lookup(profiles, bare) : NULL;
    if (p) {
        set_resources(p);
        set_contact_line(p);
    }
}

/* ------------------------------------------------------------------ */
/* información de un grupo                                             */

static void room_response(GtkDialog *d, int resp, gpointer ud)
{
    const char *room = g_object_get_data(G_OBJECT(d), "room");
    (void)ud;
    if (resp == 1) {          /* entrar */
        char *def = app_default_nick();
        core_muc_join(room, def, NULL);
        g_free(def);
    } else if (resp == 2) {   /* salir */
        core_muc_leave(room);
    }
    gtk_widget_destroy(GTK_WIDGET(d));
}

void profile_show_room(const char *room)
{
    GtkWidget *d, *top, *img, *lbl;
    GdkPixbuf *pb;
    const char *subj = core_muc_subject(room);
    gboolean in = core_muc_joined(room);
    char *esc_n = g_markup_escape_text(groups_name(room), -1);
    char *esc_r = g_markup_escape_text(room, -1);
    char *esc_s = g_markup_escape_text(subj ? subj : _("(no topic)"), -1);
    char *esc_k = g_markup_escape_text(core_muc_nick(room) ? core_muc_nick(room) : "-", -1);
    char *m;

    d = gtk_dialog_new_with_buttons(_("Group Information"),
        GTK_WINDOW(buddy_window()), GTK_DIALOG_DESTROY_WITH_PARENT | GTK_DIALOG_NO_SEPARATOR,
        NULL, NULL);
    if (core_get_state() == CORE_CONNECTED)
        gtk_dialog_add_button(GTK_DIALOG(d), in ? _("_Leave the Group") : _("_Join"),
                              in ? 2 : 1);
    gtk_dialog_add_button(GTK_DIALOG(d), GTK_STOCK_CLOSE, GTK_RESPONSE_CLOSE);
    g_object_set_data_full(G_OBJECT(d), "room", g_strdup(room), g_free);
    top = gtk_hbox_new(FALSE, 12);
    gtk_container_set_border_width(GTK_CONTAINER(top), 12);
    pb = avatar_get_room(room, groups_name(room), 96);
    img = gtk_image_new_from_pixbuf(pb);
    g_object_unref(pb);
    gtk_box_pack_start(GTK_BOX(top), img, FALSE, FALSE, 0);
    m = g_strdup_printf(_("<span size=\"x-large\" "
                          "weight=\"bold\">%s</span>\n%s\n\n<b>Topic:</b> "
                          "%s\n<b>Participants:</b> %d\n<b>Your "
                          "nickname:</b> %s\n<b>Status:</b> %s"),
                        esc_n, esc_r, esc_s, core_muc_count(room), esc_k,
                        in ? _("in the group") : _("not in the group"));
    lbl = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(lbl), m);
    gtk_label_set_selectable(GTK_LABEL(lbl), TRUE);
    gtk_label_set_line_wrap(GTK_LABEL(lbl), TRUE);
    gtk_misc_set_alignment(GTK_MISC(lbl), 0, 0);
    gtk_box_pack_start(GTK_BOX(top), lbl, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(d)->vbox), top, TRUE, TRUE, 0);
    g_signal_connect(d, "response", G_CALLBACK(room_response), NULL);
    gtk_widget_show_all(d);
    g_free(esc_n); g_free(esc_r); g_free(esc_s); g_free(esc_k); g_free(m);
}
