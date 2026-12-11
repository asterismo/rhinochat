/*
 * RhinoChat - ui_omemo.c: ventana de huellas OMEMO de una conversación.
 *
 * Muestra la huella de este dispositivo, la de nuestros otros
 * dispositivos y la de cada dispositivo del contacto (o de los miembros
 * del grupo), con la confianza de cada uno: a ciegas (lo de siempre hasta
 * verificar), verificado (comparaste la huella) o no confiable (no se le
 * cifra nada).
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include "ui.h"
#include "msgview.h"
#include "omemo_store.h"
#include "i18n.h"

typedef struct {
    char *bare;
    gboolean room;
    GtkWidget *win, *box;
} Dlg;

static GHashTable *dialogs;   /* bare -> Dlg* */

static void dlg_free(gpointer p)
{
    Dlg *d = p;
    g_free(d->bare);
    g_free(d);
}

/* huella en dos renglones de cuatro grupos, para que entre el selector */
static char *two_lines(const char *fp)
{
    char *s = g_strdup(fp), *p = s;
    int spaces = 0;
    for (; *p; p++)
        if (*p == ' ' && ++spaces == 4) {
            *p = '\n';
            break;
        }
    return s;
}

static GtkWidget *mono_label(const char *text, gboolean selectable)
{
    GtkWidget *l = gtk_label_new(NULL);
    char *two = two_lines(text);
    char *m = g_markup_printf_escaped("<tt>%s</tt>", two);
    g_free(two);
    gtk_label_set_markup(GTK_LABEL(l), m);
    gtk_label_set_selectable(GTK_LABEL(l), selectable);
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
    g_free(m);
    return l;
}

static GtkWidget *small_label(const char *text)
{
    GtkWidget *l = gtk_label_new(NULL);
    char *m = g_markup_printf_escaped("<small><span foreground=\"#707070\">%s"
                                      "</span></small>", text);
    gtk_label_set_markup(GTK_LABEL(l), m);
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    g_free(m);
    return l;
}

static void section(GtkWidget *box, const char *title)
{
    GtkWidget *l = gtk_label_new(NULL);
    char *m = g_markup_printf_escaped("<b>%s</b>", title);
    gtk_label_set_markup(GTK_LABEL(l), m);
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 6);
    g_free(m);
}

static GtkWidget *lock_for(int trust, gboolean has_key)
{
    GdkPixbuf *pb = !has_key || trust == OMEMO_UNDECIDED
        ? msgview_lock_pixbuf(14, FALSE, 0.80, 0.55, 0.10)  /* naranja: decidir */
        : trust == OMEMO_UNTRUSTED
        ? msgview_lock_pixbuf(14, FALSE, 0.80, 0.20, 0.15)  /* rojo */
        : trust == OMEMO_VERIFIED
        ? msgview_lock_pixbuf(14, TRUE, 0.15, 0.55, 0.20)   /* verde */
        : msgview_lock_pixbuf(14, TRUE, 0.50, 0.55, 0.58);  /* gris: a ciegas */
    GtkWidget *img = gtk_image_new_from_pixbuf(pb);
    g_object_unref(pb);
    return img;
}

static gboolean refresh_idle(gpointer ud)
{
    (void)ud;
    omemo_dialog_refresh(NULL);
    return FALSE;
}

static void on_trust_changed(GtkComboBox *cb, gpointer ud)
{
    const char *jid = g_object_get_data(G_OBJECT(cb), "jid");
    uint32_t dev = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(cb), "dev"));
    static const int map[] = { OMEMO_BLIND, OMEMO_VERIFIED, OMEMO_UNTRUSTED,
                               OMEMO_UNDECIDED };
    int i = gtk_combo_box_get_active(cb);
    (void)ud;
    int prev;
    if (i < 0 || i > 3)
        return;
    /* las claves son de la cuenta del diálogo */
    prev = core_account_enter(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(cb), "acct")));
    omemo_trust_set(jid, dev, map[i]);
    core_account_leave(prev);
    /* reconstruir después: este combo se destruye al rehacer la lista */
    g_idle_add(refresh_idle, NULL);
}

typedef struct {
    GtkWidget *box;
    const char *jid;
    int count;
} Fill;

static void add_device(uint32_t dev, gboolean active, int trust, GBytes *key,
                       gpointer ud)
{
    Fill *f = ud;
    GtkWidget *row = gtk_hbox_new(FALSE, 8), *col = gtk_vbox_new(FALSE, 1);
    GtkWidget *cb;
    char *fp, *info;
    f->count++;
    gtk_box_pack_start(GTK_BOX(row), lock_for(trust, key != NULL), FALSE, FALSE, 0);
    if (key) {
        gsize n;
        const guint8 *d = g_bytes_get_data(key, &n);
        fp = omemo_fingerprint(d, n);
    } else {
        fp = g_strdup(_("(key not known yet: it is fetched when you write)"));
    }
    gtk_box_pack_start(GTK_BOX(col), mono_label(fp, key != NULL), FALSE, FALSE, 0);
    info = g_strdup_printf(active ? _("device %u") : _("device %u · not in use"),
                           dev);
    gtk_box_pack_start(GTK_BOX(col), small_label(info), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), col, TRUE, TRUE, 0);
    if (key) {
        cb = gtk_combo_box_new_text();
        gtk_combo_box_append_text(GTK_COMBO_BOX(cb), _("Blind trust"));
        gtk_combo_box_append_text(GTK_COMBO_BOX(cb), _("Verified"));
        gtk_combo_box_append_text(GTK_COMBO_BOX(cb), _("Not trusted"));
        if (trust == OMEMO_UNDECIDED)
            gtk_combo_box_append_text(GTK_COMBO_BOX(cb), _("Undecided"));
        gtk_combo_box_set_active(GTK_COMBO_BOX(cb),
            trust == OMEMO_VERIFIED ? 1 : trust == OMEMO_UNTRUSTED ? 2
            : trust == OMEMO_UNDECIDED ? 3 : 0);
        g_object_set_data_full(G_OBJECT(cb), "jid", g_strdup(f->jid), g_free);
        g_object_set_data(G_OBJECT(cb), "dev", GUINT_TO_POINTER(dev));
        g_object_set_data(G_OBJECT(cb), "acct", GINT_TO_POINTER(core_account_current()));
        g_signal_connect(cb, "changed", G_CALLBACK(on_trust_changed), NULL);
        gtk_widget_set_tooltip_text(cb,
            _("Verified: you compared this fingerprint with the contact.\n"
              "Not trusted: nothing will be encrypted for this device."));
        {
            GtkWidget *al = gtk_alignment_new(0.5, 0.5, 0, 0);
            gtk_container_add(GTK_CONTAINER(al), cb);
            gtk_box_pack_start(GTK_BOX(row), al, FALSE, FALSE, 0);
        }
    }
    if (!active)
        gtk_widget_set_sensitive(col, FALSE);
    gtk_box_pack_start(GTK_BOX(f->box), row, FALSE, FALSE, 3);
    g_free(fp);
    g_free(info);
}

static void fill_jid(GtkWidget *box, const char *title, const char *jid)
{
    Fill f = { box, jid, 0 };
    section(box, title);
    omemo_foreach_device(jid, add_device, &f);
    if (!f.count)
        gtk_box_pack_start(GTK_BOX(box),
            small_label(_("No devices with OMEMO were found.")), FALSE, FALSE, 0);
}

static void rebuild_in(Dlg *d);

/* la ventana muestra las claves de la cuenta con que se habla con d->bare */
static void rebuild(Dlg *d)
{
    int prev = core_account_enter(core_account_for(d->bare));
    rebuild_in(d);
    core_account_leave(prev);
}

static void rebuild_in(Dlg *d)
{
    GList *ch = gtk_container_get_children(GTK_CONTAINER(d->box)), *l;
    char *fp = omemo_own_fingerprint(), *t;
    const char *own = app_account_for(d->bare);
    for (l = ch; l; l = l->next)
        gtk_widget_destroy(l->data);
    g_list_free(ch);

    section(d->box, _("This device (RhinoChat)"));
    if (fp) {
        GtkWidget *row = gtk_hbox_new(FALSE, 8), *col = gtk_vbox_new(FALSE, 1);
        gtk_box_pack_start(GTK_BOX(row), lock_for(OMEMO_VERIFIED, TRUE), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(col), mono_label(fp, TRUE), FALSE, FALSE, 0);
        t = g_strdup_printf(_("device %u"), omemo_own_device());
        gtk_box_pack_start(GTK_BOX(col), small_label(t), FALSE, FALSE, 0);
        g_free(t);
        gtk_box_pack_start(GTK_BOX(row), col, TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(d->box), row, FALSE, FALSE, 3);
    } else {
        gtk_box_pack_start(GTK_BOX(d->box),
            small_label(_("OMEMO starts when you connect.")), FALSE, FALSE, 0);
    }
    g_free(fp);
    if (own)
        fill_jid(d->box, _("Your other devices"), own);
    if (d->room) {
        char **jids = core_muc_real_jids(d->bare);
        int i;
        if (!jids)
            gtk_box_pack_start(GTK_BOX(d->box), small_label(
                _("This group does not show the real addresses of its "
                  "participants, so OMEMO cannot be used in it.")),
                FALSE, FALSE, 6);
        for (i = 0; jids && jids[i]; i++)
            fill_jid(d->box, jids[i], jids[i]);
        g_strfreev(jids);
    } else {
        t = g_strdup_printf("%s (%s)", buddy_display_name(d->bare), d->bare);
        fill_jid(d->box, t, d->bare);
        g_free(t);
    }
    gtk_widget_show_all(d->box);
}

void omemo_dialog_refresh(const char *jid)
{
    GHashTableIter it;
    gpointer v;
    if (!dialogs)
        return;
    /* la del contacto, la propia y la de grupos donde esté */
    g_hash_table_iter_init(&it, dialogs);
    while (g_hash_table_iter_next(&it, NULL, &v))
        rebuild(v);
    (void)jid;
}

static void on_destroy(GtkWidget *w, gpointer ud)
{
    Dlg *d = ud;
    (void)w;
    g_hash_table_remove(dialogs, d->bare);
}

static void on_refresh(GtkButton *b, gpointer ud)
{
    Dlg *d = ud;
    (void)b;
    if (d->room) {
        char **jids = core_muc_real_jids(d->bare);
        int i;
        for (i = 0; jids && jids[i]; i++) {
            core_omemo_refresh(jids[i]);
            core_omemo_build_sessions(jids[i]);
        }
        g_strfreev(jids);
    } else {
        core_omemo_refresh(d->bare);
        core_omemo_build_sessions(d->bare);
    }
    core_omemo_build_sessions(app_account_for(d->bare));
    rebuild(d);
}

void omemo_dialog_show(const char *bare, gboolean room)
{
    Dlg *d;
    GtkWidget *vb, *sw, *hint, *bb, *b, *vp;
    char *title;
    if (!dialogs)
        dialogs = g_hash_table_new_full(g_str_hash, g_str_equal, NULL, dlg_free);
    d = g_hash_table_lookup(dialogs, bare);
    if (d) {
        gtk_window_present(GTK_WINDOW(d->win));
        return;
    }
    d = g_new0(Dlg, 1);
    d->bare = g_strdup(bare);
    d->room = room;
    g_hash_table_insert(dialogs, d->bare, d);

    d->win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    title = g_strdup_printf(_("OMEMO fingerprints — %s"),
                            room ? groups_name(bare) : buddy_display_name(bare));
    gtk_window_set_title(GTK_WINDOW(d->win), title);
    g_free(title);
    gtk_window_set_transient_for(GTK_WINDOW(d->win), GTK_WINDOW(buddy_window()));
    gtk_window_set_default_size(GTK_WINDOW(d->win), 560, 460);
    gtk_window_set_type_hint(GTK_WINDOW(d->win), GDK_WINDOW_TYPE_HINT_DIALOG);
    g_signal_connect(d->win, "destroy", G_CALLBACK(on_destroy), d);

    vb = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 10);
    gtk_container_add(GTK_CONTAINER(d->win), vb);
    hint = small_label(_("Compare these fingerprints with your contact in "
                         "person or through another channel. Mark a device as "
                         "Verified only if they match exactly."));
    gtk_box_pack_start(GTK_BOX(vb), hint, FALSE, FALSE, 0);

    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC,
                                   GTK_POLICY_AUTOMATIC);
    d->box = gtk_vbox_new(FALSE, 2);
    gtk_container_set_border_width(GTK_CONTAINER(d->box), 6);
    vp = gtk_viewport_new(NULL, NULL);
    gtk_viewport_set_shadow_type(GTK_VIEWPORT(vp), GTK_SHADOW_NONE);
    gtk_container_add(GTK_CONTAINER(vp), d->box);
    gtk_container_add(GTK_CONTAINER(sw), vp);
    gtk_box_pack_start(GTK_BOX(vb), sw, TRUE, TRUE, 0);

    bb = gtk_hbutton_box_new();
    gtk_button_box_set_layout(GTK_BUTTON_BOX(bb), GTK_BUTTONBOX_END);
    gtk_box_set_spacing(GTK_BOX(bb), 6);
    b = gtk_button_new_from_stock(GTK_STOCK_REFRESH);
    g_signal_connect(b, "clicked", G_CALLBACK(on_refresh), d);
    gtk_container_add(GTK_CONTAINER(bb), b);
    b = gtk_button_new_from_stock(GTK_STOCK_CLOSE);
    g_signal_connect_swapped(b, "clicked", G_CALLBACK(gtk_widget_destroy), d->win);
    gtk_container_add(GTK_CONTAINER(bb), b);
    gtk_box_pack_start(GTK_BOX(vb), bb, FALSE, FALSE, 0);

    rebuild(d);
    gtk_widget_show_all(d->win);
    on_refresh(NULL, d);   /* pide listas y arma sesiones para ver las claves */
}
