/*
 * RhinoChat - viewer.c: visor de imágenes propio, en una ventana
 * emergente. La imagen se ajusta a la ventana (sin agrandarla de más),
 * los GIF se animan, y abajo sólo hay "Guardar…" y "Cerrar".
 * Teclas: Esc o Q cierran, Ctrl+S guarda.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include <glib/gstdio.h>
#include <gdk/gdkkeysyms.h>
#include "viewer.h"
#include "media.h"
#include "i18n.h"

typedef struct {
    GtkWidget *win, *area;
    GdkPixbuf *pix;                 /* imagen fija o cuadro actual */
    GdkPixbufAnimation *anim;
    GdkPixbufAnimationIter *iter;
    guint tid;
    char *path, *url;
} Viewer;

static void viewer_free(gpointer p)
{
    Viewer *v = p;
    if (v->tid)
        g_source_remove(v->tid);
    if (v->iter)
        g_object_unref(v->iter);
    if (v->anim)
        g_object_unref(v->anim);
    if (v->pix)
        g_object_unref(v->pix);
    g_free(v->path);
    g_free(v->url);
    g_free(v);
}

static gboolean on_expose(GtkWidget *w, GdkEventExpose *ev, gpointer ud)
{
    Viewer *v = ud;
    GtkAllocation a;
    cairo_t *cr = gdk_cairo_create(gtk_widget_get_window(w));
    GdkPixbuf *src = v->iter ? gdk_pixbuf_animation_iter_get_pixbuf(v->iter)
                             : v->pix;
    (void)ev;
    gtk_widget_get_allocation(w, &a);
    cairo_set_source_rgb(cr, 0.13, 0.13, 0.14);
    cairo_paint(cr);
    if (src) {
        int iw = gdk_pixbuf_get_width(src), ih = gdk_pixbuf_get_height(src);
        /* ajustar a la ventana, sin agrandar las imágenes chicas más de
           lo que las agranda un sticker (x2) */
        double k = MIN((double)a.width / iw, (double)a.height / ih);
        int dw, dh;
        if (k > 2.0)
            k = 2.0;
        dw = MAX(1, (int)(iw * k));
        dh = MAX(1, (int)(ih * k));
        cairo_translate(cr, (a.width - dw) / 2, (a.height - dh) / 2);
        cairo_scale(cr, k, k);
        gdk_cairo_set_source_pixbuf(cr, src, 0, 0);
        /* las chicas ampliadas se ven mejor nítidas (pixel art, capturas) */
        cairo_pattern_set_filter(cairo_get_source(cr),
                                 k > 1.0 ? CAIRO_FILTER_NEAREST : CAIRO_FILTER_GOOD);
        cairo_paint(cr);
    }
    cairo_destroy(cr);
    return TRUE;
}

static gboolean anim_tick(gpointer ud)
{
    Viewer *v = ud;
    int delay;
    v->tid = 0;
    gdk_pixbuf_animation_iter_advance(v->iter, NULL);
    gtk_widget_queue_draw(v->area);
    delay = gdk_pixbuf_animation_iter_get_delay_time(v->iter);
    if (delay >= 0)
        v->tid = g_timeout_add(MAX(delay, 20), anim_tick, v);
    return FALSE;
}

static void do_save(Viewer *v)
{
    GtkWidget *d = gtk_file_chooser_dialog_new(_("Save Image"),
        GTK_WINDOW(v->win), GTK_FILE_CHOOSER_ACTION_SAVE,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
        GTK_STOCK_SAVE, GTK_RESPONSE_ACCEPT, NULL);
    char *name = v->url ? media_name(v->url) : g_path_get_basename(v->path);
    const char *dl = g_get_user_special_dir(G_USER_DIRECTORY_DOWNLOAD);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(d), TRUE);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(d), name);
    if (dl)
        gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(d), dl);
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT) {
        char *dst = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(d));
        GFile *a = g_file_new_for_path(v->path), *b = g_file_new_for_path(dst);
        GError *e = NULL;
        if (!g_file_copy(a, b, G_FILE_COPY_OVERWRITE, NULL, NULL, NULL, &e)) {
            GtkWidget *m = gtk_message_dialog_new(GTK_WINDOW(v->win),
                GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE,
                _("Could not save: %s"), e->message);
            gtk_dialog_run(GTK_DIALOG(m));
            gtk_widget_destroy(m);
            g_error_free(e);
        }
        g_object_unref(a);
        g_object_unref(b);
        g_free(dst);
    }
    gtk_widget_destroy(d);
    g_free(name);
}

static void on_save(GtkButton *b, gpointer ud)  { (void)b; do_save(ud); }
static void on_close(GtkButton *b, gpointer ud) { (void)b; gtk_widget_destroy(((Viewer *)ud)->win); }

static gboolean on_key(GtkWidget *w, GdkEventKey *ev, gpointer ud)
{
    Viewer *v = ud;
    (void)w;
    if (ev->keyval == GDK_Escape || ev->keyval == GDK_q || ev->keyval == GDK_Q) {
        gtk_widget_destroy(v->win);
        return TRUE;
    }
    if ((ev->keyval == GDK_s || ev->keyval == GDK_S) &&
        (ev->state & GDK_CONTROL_MASK)) {
        do_save(v);
        return TRUE;
    }
    return FALSE;
}

/* clic en la imagen: también cierra (como en los visores de los celulares) */
static gboolean on_area_click(GtkWidget *w, GdkEventButton *ev, gpointer ud)
{
    (void)w;
    if (ev->type == GDK_BUTTON_PRESS && ev->button == 1)
        gtk_widget_destroy(((Viewer *)ud)->win);
    return TRUE;
}

gboolean viewer_show(GtkWindow *parent, const char *path, const char *url)
{
    Viewer *v;
    GError *e = NULL;
    GdkPixbufAnimation *an;
    GtkWidget *vb, *bar, *info, *b;
    GdkScreen *scr;
    int iw, ih, sw, sh, ww, wh;
    char *name, *sz, *txt;
    GStatBuf st;

    an = gdk_pixbuf_animation_new_from_file(path, &e);
    if (!an) {
        g_warning("visor: %s", e ? e->message : "?");
        g_clear_error(&e);
        return FALSE;
    }
    v = g_new0(Viewer, 1);
    v->path = g_strdup(path);
    v->url = g_strdup(url);
    if (gdk_pixbuf_animation_is_static_image(an)) {
        /* respeta la orientación EXIF de las fotos del celular */
        GdkPixbuf *p = gdk_pixbuf_new_from_file(path, NULL);
        v->pix = p ? gdk_pixbuf_apply_embedded_orientation(p) : NULL;
        if (p)
            g_object_unref(p);
        if (!v->pix)
            v->pix = g_object_ref(gdk_pixbuf_animation_get_static_image(an));
        g_object_unref(an);
        iw = gdk_pixbuf_get_width(v->pix);
        ih = gdk_pixbuf_get_height(v->pix);
    } else {
        v->anim = an;
        v->iter = gdk_pixbuf_animation_get_iter(an, NULL);
        iw = gdk_pixbuf_animation_get_width(an);
        ih = gdk_pixbuf_animation_get_height(an);
    }

    name = url ? media_name(url) : g_path_get_basename(path);
    v->win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(v->win), name);
    gtk_window_set_role(GTK_WINDOW(v->win), "viewer");
    if (parent) {
        gtk_window_set_transient_for(GTK_WINDOW(v->win), parent);
        gtk_window_set_position(GTK_WINDOW(v->win),
                                GTK_WIN_POS_CENTER_ON_PARENT);
    }
    gtk_window_set_type_hint(GTK_WINDOW(v->win), GDK_WINDOW_TYPE_HINT_DIALOG);
    g_object_set_data_full(G_OBJECT(v->win), "viewer", v, viewer_free);
    g_signal_connect(v->win, "key-press-event", G_CALLBACK(on_key), v);

    /* tamaño inicial: la imagen entera, hasta el 85% de la pantalla */
    scr = parent ? gtk_window_get_screen(parent) : gdk_screen_get_default();
    sw = gdk_screen_get_width(scr) * 85 / 100;
    sh = gdk_screen_get_height(scr) * 85 / 100 - 50;
    {
        double k = MIN(1.0, MIN((double)sw / iw, (double)sh / ih));
        ww = MAX(440, (int)(iw * k));
        wh = MAX(200, (int)(ih * k));
    }

    vb = gtk_vbox_new(FALSE, 0);
    gtk_container_add(GTK_CONTAINER(v->win), vb);
    v->area = gtk_drawing_area_new();
    gtk_widget_set_size_request(v->area, 160, 120);
    gtk_widget_add_events(v->area, GDK_BUTTON_PRESS_MASK);
    g_signal_connect(v->area, "expose-event", G_CALLBACK(on_expose), v);
    g_signal_connect(v->area, "button-press-event", G_CALLBACK(on_area_click), v);
    gtk_box_pack_start(GTK_BOX(vb), v->area, TRUE, TRUE, 0);

    bar = gtk_hbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(bar), 6);
    sz = g_stat(path, &st) == 0 ? g_format_size(st.st_size) : g_strdup("");
    txt = g_markup_printf_escaped("<b>%s</b>  <span foreground=\"#707070\">"
                                  "%d × %d · %s</span>", name, iw, ih, sz);
    info = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(info), txt);
    gtk_label_set_ellipsize(GTK_LABEL(info), PANGO_ELLIPSIZE_MIDDLE);
    gtk_misc_set_alignment(GTK_MISC(info), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(bar), info, TRUE, TRUE, 4);
    b = gtk_button_new_from_stock(GTK_STOCK_SAVE_AS);
    gtk_button_set_label(GTK_BUTTON(b), _("_Save…"));
    gtk_button_set_use_underline(GTK_BUTTON(b), TRUE);
    g_signal_connect(b, "clicked", G_CALLBACK(on_save), v);
    gtk_box_pack_start(GTK_BOX(bar), b, FALSE, FALSE, 0);
    b = gtk_button_new_from_stock(GTK_STOCK_CLOSE);
    gtk_button_set_label(GTK_BUTTON(b), _("_Close"));
    gtk_button_set_use_underline(GTK_BUTTON(b), TRUE);
    g_signal_connect(b, "clicked", G_CALLBACK(on_close), v);
    gtk_box_pack_start(GTK_BOX(bar), b, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), bar, FALSE, FALSE, 0);

    gtk_window_set_default_size(GTK_WINDOW(v->win), ww, wh + 46);
    gtk_widget_show_all(v->win);
    gtk_widget_grab_focus(b);
    if (v->iter) {
        int delay = gdk_pixbuf_animation_iter_get_delay_time(v->iter);
        if (delay >= 0)
            v->tid = g_timeout_add(MAX(delay, 20), anim_tick, v);
    }
    g_free(name); g_free(sz); g_free(txt);
    return TRUE;
}
