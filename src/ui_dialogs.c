/*
 * RhinoChat - ui_dialogs.c: cuenta, contraseña, agregar contacto, nuevo mensaje,
 * pedidos de autorización y certificados no confiables.
 *
 * Regla: los diálogos que se abren desde callbacks del núcleo XMPP
 * (autorización, certificado, errores) NO usan gtk_dialog_run(), para
 * no anidar el main loop dentro de libstrophe.
 */
#include <string.h>
#include <stdarg.h>
#include "ui.h"
#include "store.h"
#include "msgview.h"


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
    return at && at != j && at[1] && !strchr(j, ' ') && !strchr(at + 1, '@');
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

void dialog_account(gboolean connect_after)
{
    CoreAccount acc;
    gboolean remember = TRUE, have;
    GtkWidget *d, *t, *e_jid, *e_pw, *c_rem, *e_res, *exp, *t2, *e_host, *s_port;
    char *old_jid;

    have = store_load_account(&acc, &remember);
    if (!have)
        remember = TRUE;
    old_jid = g_strdup(acc.jid);

    d = new_dialog("Cuenta XMPP", connect_after ? "_Conectar" : GTK_STOCK_SAVE);
    t = new_table(5);
    e_jid = table_row(t, 0, "_Dirección (JID):", activating_entry());
    e_pw = table_row(t, 1, "_Contraseña:", activating_entry());
    gtk_entry_set_visibility(GTK_ENTRY(e_pw), FALSE);
    c_rem = gtk_check_button_new_with_mnemonic("_Recordar contraseña");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(c_rem), remember);
    gtk_widget_set_tooltip_text(c_rem,
        "Se guarda en ~/.config/rhinochat/rhinochat.conf con permisos 0600 "
        "(sin cifrar).");
    gtk_table_attach(GTK_TABLE(t), c_rem, 1, 2, 2, 3, GTK_FILL, GTK_FILL, 0, 0);
    e_res = table_row(t, 3, "Re_curso:", activating_entry());

    exp = gtk_expander_new_with_mnemonic("_Avanzado");
    t2 = new_table(2);
    e_host = table_row(t2, 0, "_Servidor:", activating_entry());
    gtk_widget_set_tooltip_text(e_host,
        "Dejar vacío para usar los registros DNS SRV del dominio");
    s_port = table_row(t2, 1, "_Puerto:",
                       gtk_spin_button_new_with_range(0, 65535, 1));
    gtk_widget_set_tooltip_text(s_port, "0 = puerto por defecto (5222)");
    gtk_container_add(GTK_CONTAINER(exp), t2);
    gtk_table_attach(GTK_TABLE(t), exp, 0, 2, 4, 5, GTK_FILL, GTK_FILL, 0, 0);

    if (acc.jid)      gtk_entry_set_text(GTK_ENTRY(e_jid), acc.jid);
    if (acc.password) gtk_entry_set_text(GTK_ENTRY(e_pw), acc.password);
    gtk_entry_set_text(GTK_ENTRY(e_res), acc.resource ? acc.resource : "rhinochat");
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
                "La dirección debe tener la forma usuario@servidor");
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
        store_save_account(&acc, remember);
        app_set_session_password(*acc.password ? acc.password : NULL);
        store_account_clear(&acc);
        gtk_widget_destroy(d);
        app_account_saved(old_jid);
        if (connect_after)
            app_connect();
        g_free(old_jid);
        return;
    }
    gtk_widget_destroy(d);
    g_free(old_jid);
}

/* contraseña cuando no está guardada; devuelve TRUE si se ingresó */
void dialog_password(void)
{
    CoreAccount acc;
    GtkWidget *d, *t, *l, *e;
    char *txt;
    store_load_account(&acc, NULL);
    d = new_dialog("Contraseña", "_Conectar");
    t = new_table(2);
    txt = g_strdup_printf("Ingresá la contraseña de <b>%s</b>",
                          acc.jid ? acc.jid : "");
    l = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(l), txt);
    g_free(txt);
    gtk_table_attach(GTK_TABLE(t), l, 0, 2, 0, 1, GTK_FILL, GTK_FILL, 0, 0);
    e = table_row(t, 1, "_Contraseña:", activating_entry());
    gtk_entry_set_visibility(GTK_ENTRY(e), FALSE);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(d)->vbox), t, TRUE, TRUE, 0);
    gtk_widget_show_all(d);
    store_account_clear(&acc);
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK &&
        *gtk_entry_get_text(GTK_ENTRY(e))) {
        app_set_session_password(gtk_entry_get_text(GTK_ENTRY(e)));
        gtk_widget_destroy(d);
        app_connect();
        return;
    }
    gtk_widget_destroy(d);
    buddy_state_changed(core_get_state(), NULL);
}

/* ------------------------------------------------------------------ */
/* contactos                                                           */

void dialog_add_contact(const char *prefill_jid)
{
    GtkWidget *d = new_dialog("Agregar contacto", GTK_STOCK_ADD);
    GtkWidget *t = new_table(3);
    GtkWidget *e_jid = table_row(t, 0, "_Dirección (JID):", activating_entry());
    GtkWidget *e_name = table_row(t, 1, "_Alias (opcional):", activating_entry());
    GtkWidget *e_grp = table_row(t, 2, "_Grupo (opcional):", activating_entry());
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
        core_roster_add(j, gtk_entry_get_text(GTK_ENTRY(e_name)),
                        gtk_entry_get_text(GTK_ENTRY(e_grp)));
        g_free(j);
        break;
    }
    gtk_widget_destroy(d);
}

void dialog_new_message(void)
{
    GtkWidget *d = new_dialog("Nuevo mensaje", "_Abrir conversación");
    GtkWidget *t = new_table(1);
    GtkWidget *e = table_row(t, 0, "_Para (JID):", activating_entry());
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(d)->vbox), t, TRUE, TRUE, 0);
    gtk_widget_show_all(d);
    while (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK) {
        char *j = g_strstrip(g_strdup(gtk_entry_get_text(GTK_ENTRY(e))));
        if (valid_jid(j)) {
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
    GtkWidget *d = new_dialog("Unirse o crear un grupo", "_Entrar");
    GtkWidget *t = new_table(6), *hint, *c_auto;
    GtkWidget *e_room = table_row(t, 0, "_Grupo:", activating_entry());
    GtkWidget *e_nick = table_row(t, 1, "_Tu apodo:", activating_entry());
    GtkWidget *e_name = table_row(t, 2, "_Nombre en la lista:", activating_entry());
    GtkWidget *e_pw = table_row(t, 3, "_Contraseña:", activating_entry());
    char *def = app_default_nick(), *domain = NULL, *tip;
    const char *acc = app_account_jid();

    if (acc && strchr(acc, '@'))
        domain = g_strdup_printf("conference.%s", strchr(acc, '@') + 1);
    gtk_entry_set_visibility(GTK_ENTRY(e_pw), FALSE);
    gtk_entry_set_text(GTK_ENTRY(e_nick), def);
    if (prefill_room)
        gtk_entry_set_text(GTK_ENTRY(e_room), prefill_room);
    tip = g_strdup_printf("Dirección completa (sala@%s) o sólo el nombre de "
                          "la sala para usar %s", domain ? domain : "servidor",
                          domain ? domain : "el servidor de grupos de tu cuenta");
    gtk_widget_set_tooltip_text(e_room, tip);
    g_free(tip);
    gtk_widget_set_tooltip_text(e_pw, "Sólo si el grupo tiene contraseña");
    c_auto = gtk_check_button_new_with_mnemonic("Entrar _automáticamente al conectar");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(c_auto), TRUE);
    gtk_table_attach(GTK_TABLE(t), c_auto, 1, 2, 4, 5, GTK_FILL, GTK_FILL, 0, 0);
    hint = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(hint),
        "<small>Si el grupo no existe, se crea y quedás como dueño.</small>");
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
              *pastel;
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
    gtk_widget_set_sensitive(p->color,
        gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(p->r_color)));
    gtk_widget_set_sensitive(p->file,
        gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(p->r_img)));
    gtk_widget_set_sensitive(p->tile,
        gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(p->r_img)));
    chat_apply_style();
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

void dialog_prefs(void)
{
    Prefs p;
    GtkWidget *d, *vb, *frame, *t, *hb, *l;
    GtkFileFilter *ff;
    int mode = store_get_int("bg_mode", 0);
    char *img;

    d = gtk_dialog_new_with_buttons("Preferencias", GTK_WINDOW(buddy_window()),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT | GTK_DIALOG_NO_SEPARATOR,
        GTK_STOCK_CLOSE, GTK_RESPONSE_CLOSE, NULL);
    vb = gtk_vbox_new(FALSE, 10);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 10);

    frame = gtk_frame_new("Fondo de las conversaciones");
    t = gtk_table_new(4, 2, FALSE);
    gtk_container_set_border_width(GTK_CONTAINER(t), 8);
    gtk_table_set_row_spacings(GTK_TABLE(t), 6);
    gtk_table_set_col_spacings(GTK_TABLE(t), 8);
    p.r_def = gtk_radio_button_new_with_mnemonic(NULL, "_Predeterminado (el gris del tema)");
    p.r_color = gtk_radio_button_new_with_mnemonic_from_widget(
        GTK_RADIO_BUTTON(p.r_def), "_Color:");
    p.r_img = gtk_radio_button_new_with_mnemonic_from_widget(
        GTK_RADIO_BUTTON(p.r_def), "_Imagen:");
    p.color = gtk_color_button_new();
    set_color_button(p.color, "bg_color", MSGVIEW_DEFAULT_BG);
    p.file = gtk_file_chooser_button_new("Elegir imagen de fondo",
                                         GTK_FILE_CHOOSER_ACTION_OPEN);
    ff = gtk_file_filter_new();
    gtk_file_filter_set_name(ff, "Imágenes");
    gtk_file_filter_add_pixbuf_formats(ff);
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(p.file), ff);
    img = store_get_str("bg_image");
    if (img)
        gtk_file_chooser_set_filename(GTK_FILE_CHOOSER(p.file), img);
    g_free(img);
    p.tile = gtk_check_button_new_with_mnemonic("Repetir en _mosaico (en lugar de ajustar)");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(p.tile), store_get_int("bg_tile", 0));
    gtk_table_attach(GTK_TABLE(t), p.r_def, 0, 2, 0, 1, GTK_FILL, GTK_FILL, 0, 0);
    gtk_table_attach(GTK_TABLE(t), p.r_color, 0, 1, 1, 2, GTK_FILL, GTK_FILL, 0, 0);
    gtk_table_attach(GTK_TABLE(t), p.color, 1, 2, 1, 2, GTK_FILL, GTK_FILL, 0, 0);
    gtk_table_attach(GTK_TABLE(t), p.r_img, 0, 1, 2, 3, GTK_FILL, GTK_FILL, 0, 0);
    gtk_table_attach(GTK_TABLE(t), p.file, 1, 2, 2, 3, GTK_EXPAND | GTK_FILL, GTK_FILL, 0, 0);
    gtk_table_attach(GTK_TABLE(t), p.tile, 1, 2, 3, 4, GTK_FILL, GTK_FILL, 0, 0);
    gtk_container_add(GTK_CONTAINER(frame), t);
    gtk_box_pack_start(GTK_BOX(vb), frame, FALSE, FALSE, 0);

    frame = gtk_frame_new("Globos");
    t = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(t), 8);
    hb = gtk_hbox_new(FALSE, 8);
    l = gtk_label_new("Color de tus mensajes:");
    p.bubble = gtk_color_button_new();
    set_color_button(p.bubble, "bubble_out", MSGVIEW_DEFAULT_OUT);
    gtk_box_pack_start(GTK_BOX(hb), l, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), p.bubble, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(t), hb, FALSE, FALSE, 0);
    p.pastel = gtk_check_button_new_with_mnemonic(
        "Globos de los demás en colores _pastel (uno por persona)");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(p.pastel),
                                 store_get_int("pastel", 1));
    gtk_box_pack_start(GTK_BOX(t), p.pastel, FALSE, FALSE, 0);
    p.avatars = gtk_check_button_new_with_mnemonic("Mostrar _avatares junto a los mensajes");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(p.avatars),
                                 store_get_int("show_avatars", 1));
    gtk_box_pack_start(GTK_BOX(t), p.avatars, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(frame), t);
    gtk_box_pack_start(GTK_BOX(vb), frame, FALSE, FALSE, 0);
    l = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(l), "<small>Los cambios se ven al instante. "
        "Mostrar u ocultar avatares se aplica a los mensajes nuevos.</small>");
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(vb), l, FALSE, FALSE, 0);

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
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(d)->vbox), vb, TRUE, TRUE, 0);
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
    g_hash_table_add(pending_subs, g_strdup(bare));
    d = gtk_message_dialog_new(GTK_WINDOW(buddy_window()), 0,
                               GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE,
                               "%s quiere agregarte a su lista de contactos",
                               bare);
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d),
        "Si autorizás, podrá ver cuándo estás conectado. "
        "También se le pedirá autorización para ver su estado.");
    gtk_dialog_add_buttons(GTK_DIALOG(d), "_Denegar", GTK_RESPONSE_REJECT,
                           "_Autorizar", GTK_RESPONSE_ACCEPT, NULL);
    gtk_window_set_title(GTK_WINDOW(d), "Pedido de autorización");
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
        store_set_pinned_cert(g_object_get_data(G_OBJECT(d), "sha256"));
        gtk_widget_destroy(GTK_WIDGET(d));
        app_connect();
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
        "No se pudo verificar el certificado del servidor");
    char *fp = pretty_fingerprint(sha256);
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d),
        "Motivo: %s\n\nSujeto: %s\nEmisor: %s\n\nHuella SHA-256:\n%s\n\n"
        "Si este es tu propio servidor con un certificado autofirmado, "
        "compará la huella con la del servidor antes de aceptarla. "
        "Si la huella cambia en el futuro, RhinoChat volverá a preguntar.",
        reason ? reason : "desconocido", subject ? subject : "?",
        issuer ? issuer : "?", fp);
    gtk_dialog_add_buttons(GTK_DIALOG(d), GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                           "_Confiar en este certificado", GTK_RESPONSE_ACCEPT,
                           NULL);
    gtk_window_set_title(GTK_WINDOW(d), "Certificado no confiable");
    g_object_set_data_full(G_OBJECT(d), "sha256", g_strdup(sha256), g_free);
    g_signal_connect(d, "response", G_CALLBACK(on_cert_response), NULL);
    gtk_widget_show(d);
    g_free(fp);
}

/* ------------------------------------------------------------------ */

void dialog_about(void)
{
    static const char *authors[] = { "Sculptor Astro Soft", NULL };
    GdkPixbuf *logo = app_logo(128);
    gtk_show_about_dialog(GTK_WINDOW(buddy_window()),
        "program-name", RHINO_NAME,
        "version", RHINO_VERSION,
        "comments", "Cliente XMPP liviano y tierno, en GTK2 y libstrophe",
        "website", "https://codeberg.org/sculptor-astro-soft/rhinochat",
        "authors", authors,
        "logo", logo,
        "license", "GNU General Public License, versión 3 o posterior",
        NULL);
    if (logo)
        g_object_unref(logo);
}
