/*
 * RhinoChat - ui_dialogs.c: cuenta, contraseña, agregar contacto, nuevo mensaje,
 * pedidos de autorización y certificados no confiables.
 *
 * Regla: los diálogos que se abren desde callbacks del núcleo XMPP
 * (autorización, certificado, errores) NO usan gtk_dialog_run(), para
 * no anidar el main loop dentro de libstrophe.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include <stdarg.h>
#include "files.h"
#include "ui.h"
#include "store.h"
#include "msgview.h"
#include "i18n.h"


/* ------------------------------------------------------------------ */

static GtkWidget *table_row(GtkWidget *table, int row, const char *label,
                            GtkWidget *w)
{
    GtkWidget *l = gtk_label_new_with_mnemonic(label);
    gtk_misc_set_alignment(GTK_MISC(l), 1.0, 0.5);
    gtk_label_set_mnemonic_widget(GTK_LABEL(l), w);
    gtk_table_attach(GTK_TABLE(table), l, 0, 1, row, row + 1,
                     GTK_FILL, GTK_FILL, 0, 0);
    gtk_table_attach(GTK_TABLE(table), w, 1, 2, row, row + 1,
                     GTK_EXPAND | GTK_FILL, GTK_FILL, 0, 0);
    return w;
}

static GtkWidget *new_table(int rows)
{
    GtkWidget *t = gtk_table_new(rows, 2, FALSE);
    gtk_table_set_row_spacings(GTK_TABLE(t), 6);
    gtk_table_set_col_spacings(GTK_TABLE(t), 8);
    gtk_container_set_border_width(GTK_CONTAINER(t), 8);
    return t;
}

static GtkWidget *new_dialog(const char *title, const char *ok_label)
{
    GtkWidget *d = gtk_dialog_new_with_buttons(title,
        GTK_WINDOW(buddy_window()),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT | GTK_DIALOG_NO_SEPARATOR,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
        ok_label, GTK_RESPONSE_OK, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
    gtk_window_set_resizable(GTK_WINDOW(d), FALSE);
    return d;
}

static GtkWidget *activating_entry(void)
{
    GtkWidget *e = gtk_entry_new();
    gtk_entry_set_activates_default(GTK_ENTRY(e), TRUE);
    gtk_entry_set_width_chars(GTK_ENTRY(e), 28);
    return e;
}

static gboolean valid_jid(const char *j)
{
    const char *at = strchr(j, '@');
    if (!at)
        /* sólo un servidor o servicio (p.ej. "undernet.uy", que manda los
           avisos de registro): también es una dirección válida */
        return *j && strchr(j, '.') && !strchr(j, ' ') && !strchr(j, '/') &&
               j[0] != '.' && j[strlen(j) - 1] != '.';
    return at != j && at[1] && !strchr(j, ' ') && !strchr(at + 1, '@');
}

void dialog_error(GtkWidget *parent, const char *fmt, ...)
{
    va_list ap;
    char *msg;
    GtkWidget *d;
    va_start(ap, fmt);
    msg = g_strdup_vprintf(fmt, ap);
    va_end(ap);
    d = gtk_message_dialog_new(parent ? GTK_WINDOW(parent) : NULL,
                               GTK_DIALOG_DESTROY_WITH_PARENT,
                               GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE, "%s", msg);
    g_signal_connect(d, "response", G_CALLBACK(gtk_widget_destroy), NULL);
    gtk_widget_show(d);
    g_free(msg);
}

/* ------------------------------------------------------------------ */
/* cuenta                                                              */

/* i: índice de la cuenta, o -1 para una nueva */
void dialog_account(int i, gboolean connect_after)
{
    CoreAccount acc;
    gboolean remember = TRUE, have;
    GtkWidget *d, *t, *e_jid, *e_pw, *c_rem, *e_res, *exp, *t2, *e_host, *s_port;
    char *old_jid;
    int slot = i >= 0 ? app_account_slot(i) : -1;

    if (slot >= 0)
        have = store_load_account_slot(slot, &acc, &remember);
    else {
        memset(&acc, 0, sizeof acc);
        have = FALSE;
    }
    if (!have)
        remember = TRUE;
    old_jid = g_strdup(acc.jid);

    d = new_dialog(_("XMPP Account"), connect_after ? _("_Connect") : GTK_STOCK_SAVE);
    t = new_table(5);
    e_jid = table_row(t, 0, _("_Address (JID):"), activating_entry());
    e_pw = table_row(t, 1, _("_Password:"), activating_entry());
    gtk_entry_set_visibility(GTK_ENTRY(e_pw), FALSE);
    c_rem = gtk_check_button_new_with_mnemonic(_("_Remember password"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(c_rem), remember);
    gtk_widget_set_tooltip_text(c_rem,
        _("It is stored in ~/.config/rhinochat/rhinochat.conf with "
          "permissions 0600 (not encrypted)."));
    gtk_table_attach(GTK_TABLE(t), c_rem, 1, 2, 2, 3, GTK_FILL, GTK_FILL, 0, 0);
    e_res = table_row(t, 3, _("Re_source:"), activating_entry());

    exp = gtk_expander_new_with_mnemonic(_("_Advanced"));
    t2 = new_table(2);
    e_host = table_row(t2, 0, _("_Server:"), activating_entry());
    gtk_widget_set_tooltip_text(e_host,
        _("Leave empty to use the domain's DNS SRV records"));
    s_port = table_row(t2, 1, _("_Port:"),
                       gtk_spin_button_new_with_range(0, 65535, 1));
    gtk_widget_set_tooltip_text(s_port, _("0 = default port (5222)"));
    gtk_container_add(GTK_CONTAINER(exp), t2);
    gtk_table_attach(GTK_TABLE(t), exp, 0, 2, 4, 5, GTK_FILL, GTK_FILL, 0, 0);

    if (acc.jid)      gtk_entry_set_text(GTK_ENTRY(e_jid), acc.jid);
    if (acc.password) gtk_entry_set_text(GTK_ENTRY(e_pw), acc.password);
    gtk_entry_set_text(GTK_ENTRY(e_res), acc.resource ? acc.resource : "");
    if (acc.host)     gtk_entry_set_text(GTK_ENTRY(e_host), acc.host);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(s_port), acc.port);
    if (acc.host || acc.port)
        gtk_expander_set_expanded(GTK_EXPANDER(exp), TRUE);
    store_account_clear(&acc);

    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(d)->vbox), t, TRUE, TRUE, 0);
    gtk_widget_show_all(d);

    while (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK) {
        const char *jid = gtk_entry_get_text(GTK_ENTRY(e_jid));
        char *j = g_strstrip(g_strdup(jid));
        if (!valid_jid(j)) {
            GtkWidget *m = gtk_message_dialog_new(GTK_WINDOW(d), GTK_DIALOG_MODAL,
                GTK_MESSAGE_WARNING, GTK_BUTTONS_OK,
                _("The address must look like user@server"));
            gtk_dialog_run(GTK_DIALOG(m));
            gtk_widget_destroy(m);
            g_free(j);
            continue;
        }
        memset(&acc, 0, sizeof acc);
        acc.jid = j;
        acc.password = g_strdup(gtk_entry_get_text(GTK_ENTRY(e_pw)));
        acc.resource = g_strstrip(g_strdup(gtk_entry_get_text(GTK_ENTRY(e_res))));
        acc.host = g_strstrip(g_strdup(gtk_entry_get_text(GTK_ENTRY(e_host))));
        acc.port = (unsigned short)gtk_spin_button_get_value_as_int(
            GTK_SPIN_BUTTON(s_port));
        remember = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(c_rem));
        {
            int other = app_account_index(acc.jid);
            if (other >= 0 && other != i) {
                GtkWidget *m = gtk_message_dialog_new(GTK_WINDOW(d), GTK_DIALOG_MODAL,
                    GTK_MESSAGE_WARNING, GTK_BUTTONS_OK,
                    _("That account is already configured."));
                gtk_dialog_run(GTK_DIALOG(m));
                gtk_widget_destroy(m);
                store_account_clear(&acc);
                continue;
            }
        }
        if (i < 0)
            i = app_account_new();
        store_save_account_slot(app_account_slot(i), &acc, remember);
        app_set_session_password_for(i, *acc.password ? acc.password : NULL);
        store_account_clear(&acc);
        gtk_widget_destroy(d);
        app_account_saved(i, old_jid);
        if (connect_after)
            app_connect_account(i);
        g_free(old_jid);
        return;
    }
    gtk_widget_destroy(d);
    g_free(old_jid);
}

/* contraseña cuando no está guardada; devuelve TRUE si se ingresó */
void dialog_password(int i)
{
    CoreAccount acc;
    GtkWidget *d, *t, *l, *e;
    char *txt;
    if (!store_load_account_slot(app_account_slot(i), &acc, NULL))
        return;
    d = new_dialog(_("Password"), _("_Connect"));
    t = new_table(2);
    txt = g_strdup_printf(_("Enter the password for <b>%s</b>"),
                          acc.jid ? acc.jid : "");
    l = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(l), txt);
    g_free(txt);
    gtk_table_attach(GTK_TABLE(t), l, 0, 2, 0, 1, GTK_FILL, GTK_FILL, 0, 0);
    e = table_row(t, 1, _("_Password:"), activating_entry());
    gtk_entry_set_visibility(GTK_ENTRY(e), FALSE);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(d)->vbox), t, TRUE, TRUE, 0);
    gtk_widget_show_all(d);
    store_account_clear(&acc);
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK &&
        *gtk_entry_get_text(GTK_ENTRY(e))) {
        app_set_session_password_for(i, gtk_entry_get_text(GTK_ENTRY(e)));
        gtk_widget_destroy(d);
        app_connect_account(i);
        return;
    }
    gtk_widget_destroy(d);
    buddy_state_changed(core_get_state(), NULL);
}

/* ------------------------------------------------------------------ */
/* contactos                                                           */

void dialog_add_contact(const char *prefill_jid)
{
    GtkWidget *d = new_dialog(_("Add Contact"), GTK_STOCK_ADD);
    GtkWidget *t = new_table(3);
    GtkWidget *e_jid = table_row(t, 0, _("_Address (JID):"), activating_entry());
    GtkWidget *e_name = table_row(t, 1, _("_Alias (optional):"), activating_entry());
    GtkWidget *e_grp = table_row(t, 2, _("_Group (optional):"), activating_entry());
    GtkWidget *ac = account_combo_new(core_account_for(prefill_jid));
    if (ac) {
        gtk_table_resize(GTK_TABLE(t), 4, 2);
        table_row(t, 3, _("A_ccount:"), ac);
    }
    if (prefill_jid)
        gtk_entry_set_text(GTK_ENTRY(e_jid), prefill_jid);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(d)->vbox), t, TRUE, TRUE, 0);
    gtk_widget_show_all(d);
    while (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK) {
        char *j = g_strstrip(g_strdup(gtk_entry_get_text(GTK_ENTRY(e_jid))));
        if (!valid_jid(j)) {
            g_free(j);
            gtk_widget_grab_focus(e_jid);
            continue;
        }
        if (ac)
            core_account_bind(j, account_combo_get(ac));
        core_roster_add(j, gtk_entry_get_text(GTK_ENTRY(e_name)),
                        gtk_entry_get_text(GTK_ENTRY(e_grp)));
        g_free(j);
        break;
    }
    gtk_widget_destroy(d);
}

void dialog_new_message(void)
{
    GtkWidget *d = new_dialog(_("New Message"), _("_Open Conversation"));
    GtkWidget *t = new_table(1);
    GtkWidget *e = table_row(t, 0, _("_To (JID):"), activating_entry());
    GtkWidget *ac = account_combo_new(core_account_selected());
    if (ac) {
        gtk_table_resize(GTK_TABLE(t), 2, 2);
        table_row(t, 1, _("_From:"), ac);
    }
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(d)->vbox), t, TRUE, TRUE, 0);
    gtk_widget_show_all(d);
    while (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK) {
        char *j = g_strstrip(g_strdup(gtk_entry_get_text(GTK_ENTRY(e))));
        if (valid_jid(j)) {
            if (ac)
                core_account_bind(j, account_combo_get(ac));
            gtk_widget_destroy(d);
            chat_open(j, TRUE);
            g_free(j);
            return;
        }
        g_free(j);
    }
    gtk_widget_destroy(d);
}

/* ------------------------------------------------------------------ */
/* grupos                                                              */

void dialog_join_group(const char *prefill_room)
{
    GtkWidget *d = new_dialog(_("Join or Create a Group"), _("_Join"));
    GtkWidget *t = new_table(6), *hint, *c_auto;
    GtkWidget *e_room = table_row(t, 0, _("_Group:"), activating_entry());
    GtkWidget *e_nick = table_row(t, 1, _("_Your nickname:"), activating_entry());
    GtkWidget *e_name = table_row(t, 2, _("_Name in the list:"), activating_entry());
    GtkWidget *e_pw = table_row(t, 3, _("_Password:"), activating_entry());
    char *def, *domain = NULL, *tip;
    GtkWidget *ac = account_combo_new(prefill_room ? core_account_for(prefill_room)
                                                   : core_account_selected());
    const char *acc;

    if (ac) {
        gtk_table_resize(GTK_TABLE(t), 7, 2);
        table_row(t, 6, _("A_ccount:"), ac);
        core_account_select(account_combo_get(ac));
    }
    acc = core_account_jid(core_account_selected());
    def = app_default_nick();
    if (acc && strchr(acc, '@'))
        domain = g_strdup_printf("conference.%s", strchr(acc, '@') + 1);
    gtk_entry_set_visibility(GTK_ENTRY(e_pw), FALSE);
    gtk_entry_set_text(GTK_ENTRY(e_nick), def);
    if (prefill_room)
        gtk_entry_set_text(GTK_ENTRY(e_room), prefill_room);
    tip = g_strdup_printf(_("Full address (room@%s) or just the room name to use %s"), domain ? domain : _("server"),
                          domain ? domain : _("the group server of your account"));
    gtk_widget_set_tooltip_text(e_room, tip);
    g_free(tip);
    gtk_widget_set_tooltip_text(e_pw, _("Only if the group has a password"));
    c_auto = gtk_check_button_new_with_mnemonic(_("Join _automatically when connecting"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(c_auto), TRUE);
    gtk_table_attach(GTK_TABLE(t), c_auto, 1, 2, 4, 5, GTK_FILL, GTK_FILL, 0, 0);
    hint = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(hint),
        _("<small>If the group does not exist, it is created and you become its owner.</small>"));
    gtk_misc_set_alignment(GTK_MISC(hint), 0, 0.5);
    gtk_table_attach(GTK_TABLE(t), hint, 1, 2, 5, 6, GTK_FILL, GTK_FILL, 0, 0);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(d)->vbox), t, TRUE, TRUE, 0);
    gtk_widget_show_all(d);

    while (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK) {
        char *r = g_strstrip(g_strdup(gtk_entry_get_text(GTK_ENTRY(e_room))));
        char *room, *nick, *name, *pw;
        gboolean aj;
        if (!*r) {
            g_free(r);
            continue;
        }
        if (ac) {
            /* el servidor de grupos y el apodo de la cuenta elegida */
            const char *aj = core_account_jid(account_combo_get(ac));
            g_free(domain);
            domain = aj && strchr(aj, '@')
                ? g_strdup_printf("conference.%s", strchr(aj, '@') + 1) : NULL;
        }
        if (!strchr(r, '@') && domain) {
            char *full = g_strdup_printf("%s@%s", r, domain);
            g_free(r);
            r = full;
        }
        room = g_utf8_strdown(r, -1);
        g_free(r);
        if (!valid_jid(room)) {
            g_free(room);
            gtk_widget_grab_focus(e_room);
            continue;
        }
        nick = g_strstrip(g_strdup(gtk_entry_get_text(GTK_ENTRY(e_nick))));
        if (!*nick) {
            g_free(nick);
            nick = g_strdup(def);
        }
        name = g_strstrip(g_strdup(gtk_entry_get_text(GTK_ENTRY(e_name))));
        pw = g_strdup(gtk_entry_get_text(GTK_ENTRY(e_pw)));
        aj = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(c_auto));
        gtk_widget_destroy(d);

        if (ac)
            core_account_bind(room, account_combo_get(ac));
        groups_add(room, name, nick, aj, TRUE);
        core_bookmark_set(room, name, nick, aj);
        core_muc_join(room, nick, *pw ? pw : NULL);
        chat_open(room, TRUE);
        g_free(room); g_free(nick); g_free(name); g_free(pw);
        g_free(def); g_free(domain);
        return;
    }
    gtk_widget_destroy(d);
    g_free(def);
    g_free(domain);
}

/* ------------------------------------------------------------------ */
/* preferencias: fondo del chat y globos (se aplican en vivo)          */

typedef struct {
    GtkWidget *r_def, *r_color, *r_img, *color, *file, *tile, *bubble, *avatars,
              *pastel, *theme;
} Prefs;

static void color_to_store(GtkWidget *cb, const char *key)
{
    GdkColor c;
    char *s;
    gtk_color_button_get_color(GTK_COLOR_BUTTON(cb), &c);
    s = g_strdup_printf("#%02x%02x%02x", c.red >> 8, c.green >> 8, c.blue >> 8);
    store_set_str(key, s);
    g_free(s);
}

static void prefs_apply(GtkWidget *w, Prefs *p)
{
    char *f;
    (void)w;
    store_set_int("bg_mode",
        gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(p->r_img)) ? 2 :
        gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(p->r_color)) ? 1 : 0);
    color_to_store(p->color, "bg_color");
    color_to_store(p->bubble, "bubble_out");
    f = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(p->file));
    if (f)
        store_set_str("bg_image", f);
    g_free(f);
    store_set_int("bg_tile", gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(p->tile)));
    store_set_int("show_avatars",
                  gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(p->avatars)));
    store_set_int("pastel",
                  gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(p->pastel)));
    store_set_int("bubble_theme", gtk_combo_box_get_active(GTK_COMBO_BOX(p->theme)));
    gtk_widget_set_sensitive(p->color,
        gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(p->r_color)));
    gtk_widget_set_sensitive(p->file,
        gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(p->r_img)));
    gtk_widget_set_sensitive(p->tile,
        gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(p->r_img)));
    chat_apply_style();
}

static gboolean prefs_dark(int t)
{
    return t == 2 || (t == 0 && msgview_theme_is_dark());
}

/* claro <-> oscuro: si el color de los globos propios era el de fábrica,
   pasa al de fábrica del otro estilo */
static void on_theme_changed(GtkComboBox *cb, Prefs *p)
{
    gboolean dark = prefs_dark(gtk_combo_box_get_active(cb));
    GdkColor cur, other;
    gtk_color_button_get_color(GTK_COLOR_BUTTON(p->bubble), &cur);
    gdk_color_parse(dark ? MSGVIEW_DEFAULT_OUT : MSGVIEW_DEFAULT_OUT_DARK, &other);
    if ((cur.red >> 8) == (other.red >> 8) && (cur.green >> 8) == (other.green >> 8) &&
        (cur.blue >> 8) == (other.blue >> 8)) {
        GdkColor nw;
        gdk_color_parse(dark ? MSGVIEW_DEFAULT_OUT_DARK : MSGVIEW_DEFAULT_OUT, &nw);
        gtk_color_button_set_color(GTK_COLOR_BUTTON(p->bubble), &nw);
    }
    prefs_apply(NULL, p);
}

static void set_color_button(GtkWidget *cb, const char *key, const char *def)
{
    char *s = store_get_str(key);
    GdkColor c;
    if (!s || !gdk_color_parse(s, &c))
        gdk_color_parse(def, &c);
    gtk_color_button_set_color(GTK_COLOR_BUTTON(cb), &c);
    g_free(s);
}

/* avisos: cada casilla guarda su clave (data "key") */
static void on_pref_check(GtkToggleButton *tb, gpointer ud)
{
    store_set_int(g_object_get_data(G_OBJECT(tb), "key"), gtk_toggle_button_get_active(tb));
    if (ud)   /* lo que depende de esta casilla */
        gtk_widget_set_sensitive(GTK_WIDGET(ud), gtk_toggle_button_get_active(tb));
}

static GtkWidget *pref_check(const char *label, const char *key, int def)
{
    GtkWidget *c = gtk_check_button_new_with_mnemonic(label);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(c), store_get_int(key, def));
    g_object_set_data(G_OBJECT(c), "key", (gpointer)key);
    return c;
}

static void on_volume_scale(GtkRange *r, gpointer ud)
{
    (void)ud;
    notify_set_volume((int)(gtk_range_get_value(r) + 0.5), TRUE);
}

static gchar *on_volume_format(GtkScale *sc, gdouble v, gpointer ud)
{
    (void)sc; (void)ud;
    return g_strdup_printf("%d%%", (int)(v + 0.5));
}

static void on_sound_file(GtkFileChooserButton *b, gpointer ud)
{
    char *f = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(b));
    (void)ud;
    store_set_str("notify_sound_file", f ? f : "");
    g_free(f);
}

static GtkWidget *notify_page(void)
{
    GtkWidget *vb = gtk_vbox_new(FALSE, 10), *fr, *fv, *inner, *on, *c, *h, *snd, *fc, *note;
    GtkFileFilter *ff;
    char *sf;
    gtk_container_set_border_width(GTK_CONTAINER(vb), 10);

    fr = gtk_frame_new(_("Desktop notifications"));
    fv = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(fv), 8);
    on = pref_check(_("_Notify when someone writes to me"), "notify_on", 1);
    inner = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(inner), 0);
    c = pref_check(_("Show the _text of the message"), "notify_text", 1);
    gtk_widget_set_tooltip_text(c, _("Otherwise only who wrote"));
    g_signal_connect(c, "toggled", G_CALLBACK(on_pref_check), NULL);
    gtk_box_pack_start(GTK_BOX(inner), c, FALSE, FALSE, 0);
    c = pref_check(_("In groups, notify _every message"), "notify_groups_all", 0);
    gtk_widget_set_tooltip_text(c, _("Otherwise only when someone mentions your nickname"));
    g_signal_connect(c, "toggled", G_CALLBACK(on_pref_check), NULL);
    gtk_box_pack_start(GTK_BOX(inner), c, FALSE, FALSE, 0);

    h = gtk_hbox_new(FALSE, 8);
    snd = pref_check(_("Play a _sound:"), "notify_sound", 1);
    fc = gtk_file_chooser_button_new(_("Sound for new messages"),
                                     GTK_FILE_CHOOSER_ACTION_OPEN);
    ff = gtk_file_filter_new();
    gtk_file_filter_set_name(ff, _("Sounds"));
    gtk_file_filter_add_pattern(ff, "*.oga");
    gtk_file_filter_add_pattern(ff, "*.ogg");
    gtk_file_filter_add_pattern(ff, "*.wav");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), ff);
    sf = store_get_str("notify_sound_file");
    if (!sf || !*sf) {
        g_free(sf);
        sf = notify_default_sound();   /* el que viene con RhinoChat */
    }
    if (sf && *sf)
        gtk_file_chooser_set_filename(GTK_FILE_CHOOSER(fc), sf);
    g_free(sf);
    gtk_widget_set_sensitive(fc, store_get_int("notify_sound", 1));
    g_signal_connect(snd, "toggled", G_CALLBACK(on_pref_check), fc);
    g_signal_connect(fc, "file-set", G_CALLBACK(on_sound_file), NULL);
    gtk_box_pack_start(GTK_BOX(h), snd, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(h), fc, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(inner), h, FALSE, FALSE, 0);
    {
        /* volumen, relativo al del sistema */
        GtkWidget *vh = gtk_hbox_new(FALSE, 8), *vl, *sc;
        vl = gtk_label_new_with_mnemonic(_("_Volume:"));
        sc = gtk_hscale_new_with_range(0, 100, 5);
        gtk_scale_set_value_pos(GTK_SCALE(sc), GTK_POS_RIGHT);
        gtk_scale_set_digits(GTK_SCALE(sc), 0);
        gtk_range_set_value(GTK_RANGE(sc), notify_volume());
        gtk_widget_set_tooltip_text(sc, _("Relative to the system volume; 0 is silent"));
        gtk_label_set_mnemonic_widget(GTK_LABEL(vl), sc);
        g_signal_connect(sc, "value-changed", G_CALLBACK(on_volume_scale), NULL);
        g_signal_connect(sc, "format-value", G_CALLBACK(on_volume_format), NULL);
        gtk_box_pack_start(GTK_BOX(vh), vl, FALSE, FALSE, 24);
        gtk_box_pack_start(GTK_BOX(vh), sc, TRUE, TRUE, 0);
        gtk_widget_set_sensitive(vh, store_get_int("notify_sound", 1));
        g_signal_connect(snd, "toggled", G_CALLBACK(on_pref_check), vh);
        gtk_box_pack_start(GTK_BOX(inner), vh, FALSE, FALSE, 0);
    }

    gtk_widget_set_sensitive(inner, store_get_int("notify_on", 1));
    g_signal_connect(on, "toggled", G_CALLBACK(on_pref_check), inner);
    gtk_box_pack_start(GTK_BOX(fv), on, FALSE, FALSE, 0);
    {
        GtkWidget *al = gtk_alignment_new(0, 0, 1, 1);
        gtk_alignment_set_padding(GTK_ALIGNMENT(al), 0, 0, 20, 0);
        gtk_container_add(GTK_CONTAINER(al), inner);
        gtk_box_pack_start(GTK_BOX(fv), al, FALSE, FALSE, 0);
    }
    note = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(note), _("<small>In groups you are notified only when "
                                            "someone mentions your nickname, unless you "
                                            "check the box above. No notice for the "
                                            "conversation you are looking at. A contact "
                                            "or a group can be muted with a right click "
                                            "in the list.</small>"));
    gtk_label_set_line_wrap(GTK_LABEL(note), TRUE);
    gtk_misc_set_alignment(GTK_MISC(note), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(fv), note, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(fr), fv);
    gtk_box_pack_start(GTK_BOX(vb), fr, FALSE, FALSE, 0);

    fr = gtk_frame_new(_("System tray"));
    note = gtk_label_new(_("Closing the window leaves RhinoChat in the system tray, "
                           "still connected. To quit, use Quit in the tray menu (right "
                           "click) or in the RhinoChat menu (Ctrl+Q)."));
    gtk_label_set_line_wrap(GTK_LABEL(note), TRUE);
    gtk_widget_set_size_request(note, 420, -1);
    gtk_misc_set_alignment(GTK_MISC(note), 0, 0.5);
    gtk_misc_set_padding(GTK_MISC(note), 8, 8);
    gtk_container_add(GTK_CONTAINER(fr), note);
    gtk_box_pack_start(GTK_BOX(vb), fr, FALSE, FALSE, 0);
    return vb;
}

/* barra lateral: sombreado según la actividad (la clave va en "key") */
static void on_activity_toggled(GtkToggleButton *tb, gpointer ud)
{
    store_set_int(g_object_get_data(G_OBJECT(tb), "key"), gtk_toggle_button_get_active(tb));
    gtk_widget_set_sensitive(GTK_WIDGET(ud), gtk_toggle_button_get_active(tb));
    buddy_style_changed();
}

static void on_activity_color(GtkColorButton *cb, gpointer ud)
{
    (void)ud;
    color_to_store(GTK_WIDGET(cb), g_object_get_data(G_OBJECT(cb), "key"));
    buddy_style_changed();
}

/* una fila "casilla + color" en la tabla del sombreado */
static void activity_row(GtkWidget *t, int row, const char *label, const char *on_key,
                         const char *color_key, const char *def, const char *tip)
{
    GtkWidget *chk = gtk_check_button_new_with_mnemonic(label);
    GtkWidget *cb = gtk_color_button_new();
    gboolean on = store_get_int(on_key, 1);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(chk), on);
    g_object_set_data(G_OBJECT(chk), "key", (gpointer)on_key);
    set_color_button(cb, color_key, def);
    g_object_set_data(G_OBJECT(cb), "key", (gpointer)color_key);
    gtk_widget_set_tooltip_text(cb, tip);
    gtk_widget_set_sensitive(cb, on);
    g_signal_connect(chk, "toggled", G_CALLBACK(on_activity_toggled), cb);
    g_signal_connect(cb, "color-set", G_CALLBACK(on_activity_color), NULL);
    gtk_table_attach(GTK_TABLE(t), chk, 0, 1, row, row + 1, GTK_FILL, 0, 0, 0);
    gtk_table_attach(GTK_TABLE(t), cb, 1, 2, row, row + 1, 0, 0, 0, 0);
}

static void on_rows_changed(GtkSpinButton *sb, gpointer ud)
{
    (void)ud;
    store_set_int("msg_rows", gtk_spin_button_get_value_as_int(sb));
    chat_apply_style();
}

static void on_sleep_toggled(GtkToggleButton *tb, gpointer ud)
{
    store_set_int("sleep_tabs", gtk_toggle_button_get_active(tb));
    gtk_widget_set_sensitive(GTK_WIDGET(ud), gtk_toggle_button_get_active(tb));
}

static void on_sleep_minutes(GtkSpinButton *sb, gpointer ud)
{
    (void)ud;
    store_set_int("sleep_minutes", gtk_spin_button_get_value_as_int(sb));
}

static void on_files_dir(GtkFileChooserButton *b, gpointer ud)
{
    char *dir = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(b)), *err = NULL;
    (void)ud;
    if (dir && !files_set_root(dir, &err) && err)
        dialog_error(gtk_widget_get_toplevel(GTK_WIDGET(b)), "%s", err);
    g_free(err);
    g_free(dir);
}

void dialog_prefs(void)
{
    Prefs p;
    GtkWidget *d, *vb, *frame, *t, *hb, *l;
    GtkFileFilter *ff;
    int mode = store_get_int("bg_mode", 0);
    char *img;

    d = gtk_dialog_new_with_buttons(_("Preferences"), GTK_WINDOW(buddy_window()),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT | GTK_DIALOG_NO_SEPARATOR,
        GTK_STOCK_CLOSE, GTK_RESPONSE_CLOSE, NULL);
    vb = gtk_vbox_new(FALSE, 10);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 10);

    frame = gtk_frame_new(_("Conversation background"));
    t = gtk_table_new(4, 2, FALSE);
    gtk_container_set_border_width(GTK_CONTAINER(t), 8);
    gtk_table_set_row_spacings(GTK_TABLE(t), 6);
    gtk_table_set_col_spacings(GTK_TABLE(t), 8);
    p.r_def = gtk_radio_button_new_with_mnemonic(NULL, _("_Default (the theme's gray)"));
    p.r_color = gtk_radio_button_new_with_mnemonic_from_widget(
        GTK_RADIO_BUTTON(p.r_def), _("_Color:"));
    p.r_img = gtk_radio_button_new_with_mnemonic_from_widget(
        GTK_RADIO_BUTTON(p.r_def), _("_Image:"));
    p.color = gtk_color_button_new();
    set_color_button(p.color, "bg_color", MSGVIEW_DEFAULT_BG);
    p.file = gtk_file_chooser_button_new(_("Choose a background image"),
                                         GTK_FILE_CHOOSER_ACTION_OPEN);
    ff = gtk_file_filter_new();
    gtk_file_filter_set_name(ff, _("Images"));
    gtk_file_filter_add_pixbuf_formats(ff);
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(p.file), ff);
    img = store_get_str("bg_image");
    if (img)
        gtk_file_chooser_set_filename(GTK_FILE_CHOOSER(p.file), img);
    g_free(img);
    p.tile = gtk_check_button_new_with_mnemonic(_("_Tile it (instead of scaling)"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(p.tile), store_get_int("bg_tile", 0));
    gtk_table_attach(GTK_TABLE(t), p.r_def, 0, 2, 0, 1, GTK_FILL, GTK_FILL, 0, 0);
    gtk_table_attach(GTK_TABLE(t), p.r_color, 0, 1, 1, 2, GTK_FILL, GTK_FILL, 0, 0);
    gtk_table_attach(GTK_TABLE(t), p.color, 1, 2, 1, 2, GTK_FILL, GTK_FILL, 0, 0);
    gtk_table_attach(GTK_TABLE(t), p.r_img, 0, 1, 2, 3, GTK_FILL, GTK_FILL, 0, 0);
    gtk_table_attach(GTK_TABLE(t), p.file, 1, 2, 2, 3, GTK_EXPAND | GTK_FILL, GTK_FILL, 0, 0);
    gtk_table_attach(GTK_TABLE(t), p.tile, 1, 2, 3, 4, GTK_FILL, GTK_FILL, 0, 0);
    gtk_container_add(GTK_CONTAINER(frame), t);
    gtk_box_pack_start(GTK_BOX(vb), frame, FALSE, FALSE, 0);

    frame = gtk_frame_new(_("Bubbles"));
    t = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(t), 8);
    hb = gtk_hbox_new(FALSE, 8);
    l = gtk_label_new_with_mnemonic(_("_Style:"));
    p.theme = gtk_combo_box_new_text();
    gtk_combo_box_append_text(GTK_COMBO_BOX(p.theme), _("Automatic (follow the theme)"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(p.theme), _("Light"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(p.theme), _("Dark"));
    gtk_combo_box_set_active(GTK_COMBO_BOX(p.theme),
                             CLAMP(store_get_int("bubble_theme", 0), 0, 2));
    gtk_widget_set_tooltip_text(p.theme,
        _("Dark bubbles go well with dark themes. The text color always "
          "adapts to the color of each bubble."));
    gtk_label_set_mnemonic_widget(GTK_LABEL(l), p.theme);
    gtk_box_pack_start(GTK_BOX(hb), l, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), p.theme, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(t), hb, FALSE, FALSE, 0);
    hb = gtk_hbox_new(FALSE, 8);
    l = gtk_label_new(_("Color of your messages:"));
    p.bubble = gtk_color_button_new();
    set_color_button(p.bubble, "bubble_out",
                     prefs_dark(store_get_int("bubble_theme", 0)) ? MSGVIEW_DEFAULT_OUT_DARK
                                                                  : MSGVIEW_DEFAULT_OUT);
    gtk_box_pack_start(GTK_BOX(hb), l, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), p.bubble, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(t), hb, FALSE, FALSE, 0);
    p.pastel = gtk_check_button_new_with_mnemonic(
        _("Other people's bubbles in _pastel colors (one per person)"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(p.pastel),
                                 store_get_int("pastel", 1));
    gtk_box_pack_start(GTK_BOX(t), p.pastel, FALSE, FALSE, 0);
    p.avatars = gtk_check_button_new_with_mnemonic(_("Show _avatars next to the messages"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(p.avatars),
                                 store_get_int("show_avatars", 1));
    gtk_box_pack_start(GTK_BOX(t), p.avatars, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(frame), t);
    gtk_box_pack_start(GTK_BOX(vb), frame, FALSE, FALSE, 0);
    l = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(l), _("<small>Changes show right away. "
                                         "Showing or hiding avatars "
                                         "applies to new messages.</small>"));
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(vb), l, FALSE, FALSE, 0);

    {
        /* barra lateral: los grupos con más mensajes en la última hora
           tienen el fondo más coloreado */
        GtkWidget *fr = gtk_frame_new(_("Sidebar")), *fv = gtk_vbox_new(FALSE, 6);
        GtkWidget *h = gtk_table_new(2, 2, FALSE), *note;
        gtk_container_set_border_width(GTK_CONTAINER(fv), 8);
        gtk_table_set_col_spacings(GTK_TABLE(h), 8);
        gtk_table_set_row_spacings(GTK_TABLE(h), 4);
        activity_row(h, 0, _("Shade _groups by their recent activity"), "activity_shade",
                     "activity_color", "#8fd18f", _("Color for the most active groups"));
        activity_row(h, 1, _("Shade _private conversations by their recent activity"),
                     "activity_shade_chat", "activity_color_chat", "#8fbfe8",
                     _("Color for the most active conversations"));
        note = gtk_label_new(NULL);
        gtk_label_set_markup(GTK_LABEL(note), _("<small>The more messages a group or a "
                                                "conversation had in the last hour, the "
                                                "stronger its background in the list. "
                                                "The color fades as it calms down.</small>"));
        gtk_label_set_line_wrap(GTK_LABEL(note), TRUE);
        gtk_misc_set_alignment(GTK_MISC(note), 0, 0.5);
        gtk_box_pack_start(GTK_BOX(fv), h, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(fv), note, FALSE, FALSE, 0);
        gtk_container_add(GTK_CONTAINER(fr), fv);
        gtk_box_pack_start(GTK_BOX(vb), fr, FALSE, FALSE, 0);
    }
    /* dos pestañas, para que la ventana entre en pantallas chicas */
    {
        GtkWidget *nb = gtk_notebook_new();
        gtk_notebook_append_page(GTK_NOTEBOOK(nb), vb, gtk_label_new(_("Appearance")));
        gtk_notebook_append_page(GTK_NOTEBOOK(nb), notify_page(),
                                 gtk_label_new(_("Notifications")));
        vb = gtk_vbox_new(FALSE, 10);
        gtk_container_set_border_width(GTK_CONTAINER(vb), 10);
        gtk_notebook_append_page(GTK_NOTEBOOK(nb), vb,
                                 gtk_label_new(_("Files and Memory")));
        g_object_set_data(G_OBJECT(d), "nb", nb);
    }
    {
        /* carpeta de los adjuntos (una subcarpeta por chat) */
        GtkWidget *fr = gtk_frame_new(_("Downloaded files")), *fv = gtk_vbox_new(FALSE, 6);
        GtkWidget *fl = gtk_label_new(NULL), *fc;
        char *root = files_root();
        gtk_container_set_border_width(GTK_CONTAINER(fv), 8);
        gtk_label_set_markup(GTK_LABEL(fl), _("<small>Images, audios and files are saved "
                                              "here, in one folder per chat or group."
                                              "</small>"));
        gtk_label_set_line_wrap(GTK_LABEL(fl), TRUE);
        gtk_misc_set_alignment(GTK_MISC(fl), 0, 0.5);
        g_mkdir_with_parents(root, 0700);
        fc = gtk_file_chooser_button_new(_("Folder for downloaded files"),
                                         GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER);
        gtk_file_chooser_set_filename(GTK_FILE_CHOOSER(fc), root);
        g_free(root);
        g_signal_connect(fc, "file-set", G_CALLBACK(on_files_dir), NULL);
        gtk_box_pack_start(GTK_BOX(fv), fc, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(fv), fl, FALSE, FALSE, 0);
        gtk_container_add(GTK_CONTAINER(fr), fv);
        gtk_box_pack_start(GTK_BOX(vb), fr, FALSE, FALSE, 0);
    }
    {
        /* memoria: para que ande bien en máquinas viejas */
        GtkWidget *fr = gtk_frame_new(_("Memory")), *fv = gtk_vbox_new(FALSE, 6);
        GtkWidget *h1 = gtk_hbox_new(FALSE, 6), *h2 = gtk_hbox_new(FALSE, 6);
        GtkWidget *rows, *chk, *mins, *note;
        gboolean on = store_get_int("sleep_tabs", 1);
        gtk_container_set_border_width(GTK_CONTAINER(fv), 8);
        gtk_box_pack_start(GTK_BOX(h1), gtk_label_new(_("Messages kept on screen in each "
                                                        "conversation:")), FALSE, FALSE, 0);
        rows = gtk_spin_button_new_with_range(50, 2000, 50);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(rows),
                                  CLAMP(store_get_int("msg_rows", 300), 50, 2000));
        g_signal_connect(rows, "value-changed", G_CALLBACK(on_rows_changed), NULL);
        gtk_box_pack_start(GTK_BOX(h1), rows, FALSE, FALSE, 0);
        chk = gtk_check_button_new_with_mnemonic(_("_Free conversations you are not "
                                                   "looking at after"));
        mins = gtk_spin_button_new_with_range(1, 1440, 1);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(mins),
                                  CLAMP(store_get_int("sleep_minutes", 10), 1, 1440));
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(chk), on);
        gtk_widget_set_sensitive(mins, on);
        g_signal_connect(chk, "toggled", G_CALLBACK(on_sleep_toggled), mins);
        g_signal_connect(mins, "value-changed", G_CALLBACK(on_sleep_minutes), NULL);
        gtk_box_pack_start(GTK_BOX(h2), chk, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(h2), mins, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(h2), gtk_label_new(_("minutes")), FALSE, FALSE, 0);
        note = gtk_label_new(NULL);
        gtk_label_set_markup(GTK_LABEL(note), _("<small>Fewer messages on screen and freed "
                                                "conversations use less memory. Older "
                                                "messages stay in the history and in the "
                                                "search; a freed conversation reloads when "
                                                "you go back to it.</small>"));
        gtk_label_set_line_wrap(GTK_LABEL(note), TRUE);
        gtk_misc_set_alignment(GTK_MISC(note), 0, 0.5);
        gtk_box_pack_start(GTK_BOX(fv), h1, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(fv), h2, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(fv), note, FALSE, FALSE, 0);
        gtk_container_add(GTK_CONTAINER(fr), fv);
        gtk_box_pack_start(GTK_BOX(vb), fr, FALSE, FALSE, 0);
    }

    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(
        mode == 2 ? p.r_img : mode == 1 ? p.r_color : p.r_def), TRUE);
    g_signal_connect(p.r_def, "toggled", G_CALLBACK(prefs_apply), &p);
    g_signal_connect(p.r_color, "toggled", G_CALLBACK(prefs_apply), &p);
    g_signal_connect(p.r_img, "toggled", G_CALLBACK(prefs_apply), &p);
    g_signal_connect(p.color, "color-set", G_CALLBACK(prefs_apply), &p);
    g_signal_connect(p.bubble, "color-set", G_CALLBACK(prefs_apply), &p);
    g_signal_connect(p.file, "file-set", G_CALLBACK(prefs_apply), &p);
    g_signal_connect(p.tile, "toggled", G_CALLBACK(prefs_apply), &p);
    g_signal_connect(p.avatars, "toggled", G_CALLBACK(prefs_apply), &p);
    g_signal_connect(p.pastel, "toggled", G_CALLBACK(prefs_apply), &p);
    g_signal_connect(p.theme, "changed", G_CALLBACK(on_theme_changed), &p);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(d)->vbox),
                       g_object_get_data(G_OBJECT(d), "nb"), TRUE, TRUE, 0);
    gtk_widget_show_all(d);
    gtk_widget_set_sensitive(p.color, mode == 1);
    gtk_widget_set_sensitive(p.file, mode == 2);
    gtk_widget_set_sensitive(p.tile, mode == 2);
    gtk_dialog_run(GTK_DIALOG(d));  /* "p" vive en esta pila hasta cerrar */
    gtk_widget_destroy(d);
}

/* ------------------------------------------------------------------ */
/* pedidos de autorización (no bloqueante)                             */

static GHashTable *pending_subs;

static void on_sub_response(GtkDialog *d, int resp, gpointer ud)
{
    const char *bare = g_object_get_data(G_OBJECT(d), "jid");
    (void)ud;
    if (resp == GTK_RESPONSE_ACCEPT || resp == GTK_RESPONSE_REJECT)
        core_subscription_answer(bare, resp == GTK_RESPONSE_ACCEPT);
    g_hash_table_remove(pending_subs, bare);
    gtk_widget_destroy(GTK_WIDGET(d));
}

void dialog_subscribe_request(const char *bare)
{
    GtkWidget *d;
    if (!pending_subs)
        pending_subs = g_hash_table_new_full(g_str_hash, g_str_equal,
                                             g_free, NULL);
    if (g_hash_table_contains(pending_subs, bare))
        return;
    /* contestar con la cuenta que recibió el pedido */
    core_account_bind(bare, core_account_current());
    g_hash_table_add(pending_subs, g_strdup(bare));
    d = gtk_message_dialog_new(GTK_WINDOW(buddy_window()), 0,
                               GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE,
                               _("%s wants to add you to their contact list"),
                               bare);
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d),
        _("If you authorize it, they will see when you are online. You "
          "will also ask for authorization to see their status."));
    gtk_dialog_add_buttons(GTK_DIALOG(d), _("_Deny"), GTK_RESPONSE_REJECT,
                           _("_Authorize"), GTK_RESPONSE_ACCEPT, NULL);
    gtk_window_set_title(GTK_WINDOW(d), _("Authorization Request"));
    g_object_set_data_full(G_OBJECT(d), "jid", g_strdup(bare), g_free);
    g_signal_connect(d, "response", G_CALLBACK(on_sub_response), NULL);
    gtk_widget_show(d);
}

/* ------------------------------------------------------------------ */
/* certificado no confiable (no bloqueante)                            */

static void on_cert_response(GtkDialog *d, int resp, gpointer ud)
{
    (void)ud;
    if (resp == GTK_RESPONSE_ACCEPT) {
        int i = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(d), "acct"));
        store_set_pinned_cert_slot(app_account_slot(i),
                                   g_object_get_data(G_OBJECT(d), "sha256"));
        gtk_widget_destroy(GTK_WIDGET(d));
        app_connect_account(i);
        return;
    }
    gtk_widget_destroy(GTK_WIDGET(d));
}

/* "75d2..." -> "75:D2:..." en dos líneas, para compararla a ojo */
static char *pretty_fingerprint(const char *hex)
{
    GString *s = g_string_new(NULL);
    gsize i, n = hex ? strlen(hex) : 0;
    for (i = 0; i < n; i++) {
        if (i && i % 2 == 0)
            g_string_append_c(s, (i == n / 2) ? '\n' : ':');
        g_string_append_c(s, g_ascii_toupper(hex[i]));
    }
    return g_string_free(s, FALSE);
}

void dialog_cert_failed(const char *sha256, const char *subject,
                        const char *issuer, const char *reason)
{
    GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(buddy_window()), 0,
        GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE,
        _("The server certificate could not be verified"));
    char *fp = pretty_fingerprint(sha256);
    if (app_account_n() > 1 && core_account_jid(core_account_current())) {
        char *t = g_markup_printf_escaped(_("<b>The server certificate of %s could not be verified</b>"),
                                          core_account_jid(core_account_current()));
        gtk_message_dialog_set_markup(GTK_MESSAGE_DIALOG(d), t);
        g_free(t);
    }
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d),
        _("Reason: %s\n\nSubject: %s\nIssuer: %s\n\nSHA-256 "
          "fingerprint:\n%s\n\nIf this is your own server with a "
          "self-signed certificate, compare the fingerprint with the "
          "server's before accepting it. If the fingerprint changes in the "
          "future, RhinoChat will ask again."),
        reason ? reason : _("unknown"), subject ? subject : "?",
        issuer ? issuer : "?", fp);
    gtk_dialog_add_buttons(GTK_DIALOG(d), GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                           _("_Trust this certificate"), GTK_RESPONSE_ACCEPT,
                           NULL);
    gtk_window_set_title(GTK_WINDOW(d), _("Untrusted Certificate"));
    g_object_set_data_full(G_OBJECT(d), "sha256", g_strdup(sha256), g_free);
    g_object_set_data(G_OBJECT(d), "acct", GINT_TO_POINTER(core_account_current()));
    g_signal_connect(d, "response", G_CALLBACK(on_cert_response), NULL);
    gtk_widget_show(d);
    g_free(fp);
}

/* ------------------------------------------------------------------ */

void dialog_about(void)
{
    /* toda la información en el recuadro principal, igual en los cinco
     * programas: sin botones de créditos ni de licencia */
    char *info = g_strdup_printf("%s\n%s", "Copyright © 2026 Santiago Roland Alvarez (@asterismo)",
                                 _("License: GNU GPL version 3 or later"));
    GdkPixbuf *logo = app_brand_logo(128);
    gtk_show_about_dialog(GTK_WINDOW(buddy_window()),
        "program-name", RHINO_NAME,
        "version", RHINO_VERSION,
        "logo", logo,
        "comments", _("Lightweight GTK2 XMPP client"),
        "copyright", info,
        "website", "https://github.com/asterismo",
        "website-label", "github.com/asterismo",
        NULL);
    g_free(info);
    if (logo)
        g_object_unref(logo);
}

/* ------------------------------------------------------------------ */
/* direcciones bloqueadas (XEP-0191)                                   */

static struct {
    GtkWidget *dlg, *view, *entry, *unblock;
    GtkListStore *store;
} BL;

void dialog_blocked_refresh(void)
{
    GList *l, *all;
    if (!BL.store)
        return;
    gtk_list_store_clear(BL.store);
    all = core_blocked_list();
    for (l = all; l; l = l->next) {
        GtkTreeIter it;
        gtk_list_store_append(BL.store, &it);
        gtk_list_store_set(BL.store, &it, 0, l->data, -1);
    }
    g_list_free(all);
}

static void bl_sel_changed(GtkTreeSelection *sel, gpointer ud)
{
    (void)ud;
    gtk_widget_set_sensitive(BL.unblock,
        gtk_tree_selection_count_selected_rows(sel) > 0 &&
        core_get_state() == CORE_CONNECTED);
}

static void bl_response(GtkDialog *d, int resp, gpointer ud)
{
    (void)ud;
    if (resp == 1) {   /* bloquear lo escrito */
        char *j = g_strstrip(g_strdup(gtk_entry_get_text(GTK_ENTRY(BL.entry))));
        if (*j && core_get_state() == CORE_CONNECTED) {
            core_block_all(j, TRUE);
            gtk_entry_set_text(GTK_ENTRY(BL.entry), "");
        }
        g_free(j);
        return;
    }
    if (resp == 2) {   /* desbloquear lo seleccionado */
        GtkTreeModel *m;
        GtkTreeIter it;
        if (gtk_tree_selection_get_selected(
                gtk_tree_view_get_selection(GTK_TREE_VIEW(BL.view)), &m, &it)) {
            char *j;
            gtk_tree_model_get(m, &it, 0, &j, -1);
            core_block_all(j, FALSE);
            g_free(j);
        }
        return;
    }
    gtk_widget_destroy(GTK_WIDGET(d));
    BL.dlg = NULL;
    BL.store = NULL;
}

static void bl_block_clicked(GtkWidget *w, gpointer ud)
{
    (void)w; (void)ud;
    bl_response(GTK_DIALOG(BL.dlg), 1, NULL);
}

void dialog_blocked(void)
{
    GtkWidget *box, *sw, *lbl, *row;
    gboolean online = core_get_state() == CORE_CONNECTED;
    if (BL.dlg) {
        gtk_window_present(GTK_WINDOW(BL.dlg));
        return;
    }
    BL.dlg = gtk_dialog_new_with_buttons(_("Blocked Addresses"),
                                         GTK_WINDOW(buddy_window()),
                                         GTK_DIALOG_DESTROY_WITH_PARENT,
                                         GTK_STOCK_CLOSE, GTK_RESPONSE_CLOSE, NULL);
    BL.unblock = gtk_dialog_add_button(GTK_DIALOG(BL.dlg), _("_Unblock"), 2);
    gtk_box_reorder_child(GTK_BOX(GTK_DIALOG(BL.dlg)->action_area), BL.unblock, 0);
    gtk_window_set_default_size(GTK_WINDOW(BL.dlg), 360, 320);
    box = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(box), 8);
    lbl = gtk_label_new(_("Blocked addresses can't write to you or see when you "
                          "are online. The list is kept on the server, so it "
                          "applies to all your devices. With several accounts, "
                          "addresses are blocked in all of them."));
    gtk_label_set_line_wrap(GTK_LABEL(lbl), TRUE);
    gtk_misc_set_alignment(GTK_MISC(lbl), 0.0, 0.5);
    gtk_box_pack_start(GTK_BOX(box), lbl, FALSE, FALSE, 0);

    BL.store = gtk_list_store_new(1, G_TYPE_STRING);
    BL.view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(BL.store));
    g_object_unref(BL.store);
    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(BL.view), FALSE);
    gtk_tree_view_append_column(GTK_TREE_VIEW(BL.view),
        gtk_tree_view_column_new_with_attributes("", gtk_cell_renderer_text_new(),
                                                 "text", 0, NULL));
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(BL.view)), "changed",
                     G_CALLBACK(bl_sel_changed), NULL);
    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER,
                                   GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sw), BL.view);
    gtk_box_pack_start(GTK_BOX(box), sw, TRUE, TRUE, 0);

    row = gtk_hbox_new(FALSE, 4);
    BL.entry = gtk_entry_new();
    gtk_widget_set_tooltip_text(BL.entry, _("Address to block (user@server or a whole server)"));
    gtk_box_pack_start(GTK_BOX(row), BL.entry, TRUE, TRUE, 0);
    {
        GtkWidget *b = gtk_button_new_with_mnemonic(_("_Block"));
        gtk_button_set_image(GTK_BUTTON(b),
            gtk_image_new_from_stock(GTK_STOCK_STOP, GTK_ICON_SIZE_BUTTON));
        gtk_box_pack_start(GTK_BOX(row), b, FALSE, FALSE, 0);
        gtk_widget_set_sensitive(row, online);
        g_signal_connect(BL.entry, "activate", G_CALLBACK(bl_block_clicked), NULL);
        g_signal_connect(b, "clicked", G_CALLBACK(bl_block_clicked), NULL);
    }
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);
    if (!online) {
        GtkWidget *w = gtk_label_new(NULL);
        gtk_label_set_markup(GTK_LABEL(w), _("<i>Connect to change the list.</i>"));
        gtk_misc_set_alignment(GTK_MISC(w), 0.0, 0.5);
        gtk_box_pack_start(GTK_BOX(box), w, FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(BL.dlg)->vbox), box, TRUE, TRUE, 0);
    g_signal_connect(BL.dlg, "response", G_CALLBACK(bl_response), NULL);
    dialog_blocked_refresh();
    gtk_widget_set_sensitive(BL.unblock, FALSE);
    gtk_widget_show_all(BL.dlg);
    gtk_widget_grab_focus(BL.entry);
}

/* ------------------------------------------------------------------ */
/* varias cuentas                                                      */

/* selector de cuenta: NULL si hay una sola (no hace falta elegir) */
GtkWidget *account_combo_new(int active)
{
    GtkListStore *ls;
    GtkWidget *cb;
    GtkCellRenderer *r;
    int i, pos = 0, n = 0;
    if (app_account_n() < 2)
        return NULL;
    ls = gtk_list_store_new(2, G_TYPE_STRING, G_TYPE_INT);
    for (i = 0; i < core_account_count(); i++) {
        GtkTreeIter it;
        char *m;
        if (!core_account_jid(i))
            continue;
        m = g_markup_printf_escaped("<span foreground=\"%s\">\342\227\217</span> %s",
                                    app_account_color(i), core_account_jid(i));
        gtk_list_store_append(ls, &it);
        gtk_list_store_set(ls, &it, 0, m, 1, i, -1);
        g_free(m);
        if (i == active)
            pos = n;
        n++;
    }
    cb = gtk_combo_box_new_with_model(GTK_TREE_MODEL(ls));
    g_object_unref(ls);
    r = gtk_cell_renderer_text_new();
    gtk_cell_layout_pack_start(GTK_CELL_LAYOUT(cb), r, TRUE);
    gtk_cell_layout_set_attributes(GTK_CELL_LAYOUT(cb), r, "markup", 0, NULL);
    gtk_combo_box_set_active(GTK_COMBO_BOX(cb), pos);
    return cb;
}

int account_combo_get(GtkWidget *combo)
{
    GtkTreeIter it;
    int i = core_account_selected();
    if (combo && gtk_combo_box_get_active_iter(GTK_COMBO_BOX(combo), &it))
        gtk_tree_model_get(gtk_combo_box_get_model(GTK_COMBO_BOX(combo)),
                           &it, 1, &i, -1);
    return i;
}

/* panel de cuentas */
enum { AC_ON, AC_MARK, AC_JID, AC_STATE, AC_IDX, AC_N };

static struct {
    GtkWidget *dlg, *view, *edit, *remove, *conn, *reconn;
    GtkListStore *store;
} AC;

static const char *acct_state_text(int i)
{
    if (!app_account_enabled(i))
        return _("Disabled");
    switch (core_account_state(i)) {
    case CORE_CONNECTED:  return _("Connected");
    case CORE_CONNECTING: return _("Connecting…");
    default:              return _("Disconnected");
    }
}

static int ac_selected(void);
static void ac_buttons(void);

void dialog_accounts_refresh(void)
{
    int i, sel;
    if (!AC.store)
        return;
    sel = ac_selected();
    gtk_list_store_clear(AC.store);
    for (i = 0; i < core_account_count(); i++) {
        GtkTreeIter it;
        char *mark;
        if (!core_account_jid(i))
            continue;
        mark = g_strdup_printf("<span foreground=\"%s\">\342\227\217</span>",
                               app_account_color(i));
        gtk_list_store_append(AC.store, &it);
        gtk_list_store_set(AC.store, &it, AC_ON, app_account_enabled(i),
                           AC_MARK, mark, AC_JID, core_account_jid(i),
                           AC_STATE, acct_state_text(i), AC_IDX, i, -1);
        g_free(mark);
        if (i == sel)
            gtk_tree_selection_select_iter(
                gtk_tree_view_get_selection(GTK_TREE_VIEW(AC.view)), &it);
    }
    ac_buttons();
}

/* Conectar/Desconectar y Reconectar según el estado de la elegida */
static void ac_buttons(void)
{
    int i = AC.view ? ac_selected() : -1;
    gboolean on = i >= 0 && app_account_enabled(i);
    gboolean down = i < 0 || core_account_state(i) == CORE_DISCONNECTED;
    if (!AC.conn)
        return;
    gtk_button_set_label(GTK_BUTTON(AC.conn), down ? _("C_onnect") : _("_Disconnect"));
    gtk_button_set_image(GTK_BUTTON(AC.conn),
        gtk_image_new_from_stock(down ? GTK_STOCK_CONNECT : GTK_STOCK_DISCONNECT,
                                 GTK_ICON_SIZE_BUTTON));
    gtk_widget_set_sensitive(AC.conn, on);
    gtk_widget_set_sensitive(AC.reconn, on);
}

static int ac_selected(void)
{
    GtkTreeModel *m;
    GtkTreeIter it;
    int i = -1;
    if (gtk_tree_selection_get_selected(
            gtk_tree_view_get_selection(GTK_TREE_VIEW(AC.view)), &m, &it))
        gtk_tree_model_get(m, &it, AC_IDX, &i, -1);
    return i;
}

static void ac_sel_changed(GtkTreeSelection *sel, gpointer ud)
{
    gboolean any = gtk_tree_selection_count_selected_rows(sel) > 0;
    (void)ud;
    gtk_widget_set_sensitive(AC.edit, any);
    gtk_widget_set_sensitive(AC.remove, any);
    ac_buttons();
}

static void ac_toggled(GtkCellRendererToggle *r, char *path, gpointer ud)
{
    GtkTreeIter it;
    int i;
    gboolean on;
    (void)ud;
    if (!gtk_tree_model_get_iter_from_string(GTK_TREE_MODEL(AC.store), &it, path))
        return;
    gtk_tree_model_get(GTK_TREE_MODEL(AC.store), &it, AC_ON, &on, AC_IDX, &i, -1);
    (void)r;
    app_account_set_enabled(i, !on);
    dialog_accounts_refresh();
}

static void ac_response(GtkDialog *d, int resp, gpointer ud)
{
    int i = ac_selected();
    (void)ud;
    switch (resp) {
    case 1:
        dialog_account(-1, TRUE);
        break;
    case 2:
        if (i >= 0)
            dialog_account(i, FALSE);
        break;
    case 4:   /* conectar o desconectar */
        if (i >= 0) {
            if (core_account_state(i) == CORE_DISCONNECTED)
                app_account_reconnect(i);
            else
                app_account_disconnect(i);
        }
        break;
    case 5:
        if (i >= 0)
            app_account_reconnect(i);
        break;
    case 3:
        if (i >= 0) {
            GtkWidget *m = gtk_message_dialog_new(GTK_WINDOW(d), GTK_DIALOG_MODAL,
                GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE,
                _("Remove the account %s from RhinoChat?"), core_account_jid(i));
            gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(m),
                _("It is only removed from this computer: the account, its "
                  "contacts and its history stay on the server. The local "
                  "history and the OMEMO keys are kept, so adding it again "
                  "brings everything back."));
            gtk_dialog_add_buttons(GTK_DIALOG(m), GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                                   GTK_STOCK_REMOVE, GTK_RESPONSE_OK, NULL);
            if (gtk_dialog_run(GTK_DIALOG(m)) == GTK_RESPONSE_OK)
                app_account_remove(i);
            gtk_widget_destroy(m);
        }
        break;
    default:
        gtk_widget_destroy(GTK_WIDGET(d));
        AC.dlg = NULL;
        AC.store = NULL;
        AC.view = AC.conn = AC.reconn = NULL;
        return;
    }
    dialog_accounts_refresh();
}

static void ac_activated(GtkTreeView *tv, GtkTreePath *p, GtkTreeViewColumn *c,
                         gpointer ud)
{
    (void)tv; (void)p; (void)c; (void)ud;
    ac_response(GTK_DIALOG(AC.dlg), 2, NULL);
}

void dialog_accounts(void)
{
    GtkWidget *sw, *box, *add, *lbl;
    GtkCellRenderer *r;
    GtkTreeViewColumn *col;
    if (AC.dlg) {
        gtk_window_present(GTK_WINDOW(AC.dlg));
        return;
    }
    AC.dlg = gtk_dialog_new_with_buttons(_("Accounts"), GTK_WINDOW(buddy_window()),
                                         GTK_DIALOG_DESTROY_WITH_PARENT,
                                         GTK_STOCK_CLOSE, GTK_RESPONSE_CLOSE, NULL);
    add = gtk_dialog_add_button(GTK_DIALOG(AC.dlg), GTK_STOCK_ADD, 1);
    AC.edit = gtk_dialog_add_button(GTK_DIALOG(AC.dlg), GTK_STOCK_EDIT, 2);
    AC.remove = gtk_dialog_add_button(GTK_DIALOG(AC.dlg), GTK_STOCK_REMOVE, 3);
    gtk_box_reorder_child(GTK_BOX(GTK_DIALOG(AC.dlg)->action_area), add, 0);
    gtk_box_reorder_child(GTK_BOX(GTK_DIALOG(AC.dlg)->action_area), AC.edit, 1);
    gtk_box_reorder_child(GTK_BOX(GTK_DIALOG(AC.dlg)->action_area), AC.remove, 2);
    AC.conn = gtk_dialog_add_button(GTK_DIALOG(AC.dlg), _("_Disconnect"), 4);
    AC.reconn = gtk_dialog_add_button(GTK_DIALOG(AC.dlg), _("_Reconnect"), 5);
    gtk_button_set_image(GTK_BUTTON(AC.reconn),
        gtk_image_new_from_stock(GTK_STOCK_REFRESH, GTK_ICON_SIZE_BUTTON));
    gtk_widget_set_tooltip_text(AC.reconn,
        _("Drop the connection, even if it is stuck connecting, and connect again"));
    gtk_box_reorder_child(GTK_BOX(GTK_DIALOG(AC.dlg)->action_area), AC.conn, 3);
    gtk_box_reorder_child(GTK_BOX(GTK_DIALOG(AC.dlg)->action_area), AC.reconn, 4);
    gtk_window_set_default_size(GTK_WINDOW(AC.dlg), 620, 260);

    AC.store = gtk_list_store_new(AC_N, G_TYPE_BOOLEAN, G_TYPE_STRING, G_TYPE_STRING,
                                  G_TYPE_STRING, G_TYPE_INT);
    AC.view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(AC.store));
    g_object_unref(AC.store);
    r = gtk_cell_renderer_toggle_new();
    g_signal_connect(r, "toggled", G_CALLBACK(ac_toggled), NULL);
    col = gtk_tree_view_column_new_with_attributes(_("On"), r, "active", AC_ON, NULL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(AC.view), col);
    r = gtk_cell_renderer_text_new();
    col = gtk_tree_view_column_new_with_attributes("", r, "markup", AC_MARK, NULL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(AC.view), col);
    r = gtk_cell_renderer_text_new();
    g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_END, NULL);
    col = gtk_tree_view_column_new_with_attributes(_("Account"), r, "text", AC_JID, NULL);
    gtk_tree_view_column_set_expand(col, TRUE);
    gtk_tree_view_append_column(GTK_TREE_VIEW(AC.view), col);
    r = gtk_cell_renderer_text_new();
    col = gtk_tree_view_column_new_with_attributes(_("Status"), r, "text", AC_STATE, NULL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(AC.view), col);
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(AC.view)), "changed",
                     G_CALLBACK(ac_sel_changed), NULL);
    g_signal_connect(AC.view, "row-activated", G_CALLBACK(ac_activated), NULL);

    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER,
                                   GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sw), AC.view);
    box = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(box), 8);
    lbl = gtk_label_new(_("All accounts are connected at the same time and their "
                          "contacts and groups are shown together; the colored "
                          "dot tells which account each one belongs to."));
    gtk_label_set_line_wrap(GTK_LABEL(lbl), TRUE);
    gtk_widget_set_size_request(lbl, 440, -1);
    gtk_misc_set_alignment(GTK_MISC(lbl), 0.0, 0.5);
    gtk_box_pack_start(GTK_BOX(box), lbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), sw, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(AC.dlg)->vbox), box, TRUE, TRUE, 0);
    g_signal_connect(AC.dlg, "response", G_CALLBACK(ac_response), NULL);
    dialog_accounts_refresh();
    gtk_widget_set_sensitive(AC.edit, FALSE);
    gtk_widget_set_sensitive(AC.remove, FALSE);
    gtk_widget_show_all(AC.dlg);
    ac_buttons();
}
