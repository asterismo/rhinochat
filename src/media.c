/*
 * RhinoChat - media.c: adjuntos dentro de los globos.
 *
 * - Imágenes: se bajan solas (si el remitente es de confianza) y se ven
 *   en miniatura; los GIF se animan solos, como stickers. Clic: abrir.
 * - Audio: botón ▶/⏸, barra para moverse y duración. Un solo audio suena
 *   a la vez. Usa GStreamer (playbin), que viene en Slackware 15.
 * - Video y otros archivos: tarjeta con el nombre; clic para bajar y abrir.
 * Clic derecho en cualquiera: abrir, guardar como, copiar el enlace.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include <glib/gstdio.h>
#include <gst/gst.h>
#include <gst/pbutils/pbutils.h>
#include "msgview.h"
#include "media.h"
#include "http.h"
#include "viewer.h"
#include "i18n.h"
#include "store.h"

#define THUMB_MAX      260            /* lado máximo de una miniatura */
#define AUTO_IMAGE_MAX (15 << 20)     /* bajar solas imágenes de hasta 15 MB */
#define AUTO_AUDIO_MAX (25 << 20)
#define AUDIO_W        230

static gboolean gst_ok;
static gboolean webp_ok;

/* ------------------------------------------------------------------ */
/* reconocer adjuntos                                                  */

static const char *const img_ext[] = { "jpg", "jpeg", "png", "gif", "bmp",
                                       "webp", NULL };
static const char *const aud_ext[] = { "m4a", "mp3", "ogg", "oga", "opus",
                                       "wav", "aac", "flac", "amr", "weba",
                                       NULL };
static const char *const vid_ext[] = { "mp4", "webm", "mkv", "mov", "avi",
                                       "3gp", "m4v", "ogv", NULL };
static const char *const file_ext[] = { "pdf", "zip", "gz", "tgz", "bz2",
                                        "xz", "7z", "rar", "tar", "doc",
                                        "docx", "odt", "xls", "xlsx", "ods",
                                        "ppt", "pptx", "odp", "apk", "txt",
                                        "csv", "epub", "djvu", "svg", "heic",
                                        "fits", "fit", "ser", "avi", NULL };

static gboolean in_list(const char *ext, const char *const *list)
{
    int i;
    for (i = 0; list[i]; i++)
        if (!g_ascii_strcasecmp(ext, list[i]))
            return TRUE;
    return FALSE;
}

/* extensión del último segmento de la ruta (sin ?consulta ni #ancla) */
static char *path_ext(const char *url)
{
    const char *end = url + strcspn(url, "?#");
    const char *slash = g_strrstr_len(url, end - url, "/");
    const char *dot = slash ? g_strrstr_len(slash, end - slash, ".") : NULL;
    return dot && end - dot > 1 && end - dot <= 6
        ? g_ascii_strdown(dot + 1, end - dot - 1) : NULL;
}

MediaKind media_kind(const char *body)
{
    const char *p;
    char *ext;
    MediaKind k = MEDIA_NONE;
    if (!body || (g_ascii_strncasecmp(body, "https://", 8) &&
                  g_ascii_strncasecmp(body, "http://", 7) &&
                  g_ascii_strncasecmp(body, "aesgcm://", 9)))
        return MEDIA_NONE;
    for (p = body; *p; p++)
        if (g_ascii_isspace(*p))
            return MEDIA_NONE; /* hay texto además del enlace */
    ext = path_ext(body);
    if (!ext)
        return MEDIA_NONE;
    if (in_list(ext, img_ext))
        k = (!strcmp(ext, "webp") && !webp_ok) ? MEDIA_FILE : MEDIA_IMAGE;
    else if (in_list(ext, aud_ext))
        k = gst_ok ? MEDIA_AUDIO : MEDIA_FILE;
    else if (in_list(ext, vid_ext))
        k = MEDIA_VIDEO;
    else if (in_list(ext, file_ext))
        k = MEDIA_FILE;
    g_free(ext);
    return k;
}

char *media_name(const char *url)
{
    const char *end = url + strcspn(url, "?#");
    const char *slash = g_strrstr_len(url, end - url, "/");
    char *raw = g_strndup(slash ? slash + 1 : url, end - (slash ? slash + 1 : url));
    char *name = g_uri_unescape_string(raw, NULL);
    g_free(raw);
    if (!name || !*name || !g_utf8_validate(name, -1, NULL)) {
        g_free(name);
        name = g_strdup("archivo");
    }
    return name;
}

char *media_preview(const char *body)
{
    MediaKind k = media_kind(body);
    char *n, *r;
    switch (k) {
    case MEDIA_IMAGE: {
        char *ext = path_ext(body);
        r = g_strdup(ext && !strcmp(ext, "gif") ? "GIF" : _("Image"));
        g_free(ext);
        return r;
    }
    case MEDIA_AUDIO: return g_strdup(_("Audio"));
    case MEDIA_VIDEO: return g_strdup(_("Video"));
    case MEDIA_FILE:
        n = media_name(body);
        r = g_strdup_printf(_("File: %s"), n);
        g_free(n);
        return r;
    default:
        return NULL;
    }
}

/* ------------------------------------------------------------------ */
/* utilidades comunes                                                  */

void media_open_path(const char *path)
{
    char *argv[] = { (char *)"xdg-open", (char *)path, NULL };
    GError *e = NULL;
    if (!g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL,
                       NULL, &e)) {
        g_warning("no se pudo abrir %s: %s", path, e->message);
        g_error_free(e);
    }
}

static char *fmt_size(gint64 n)
{
    return g_format_size((guint64)n);
}

static gint64 file_size(const char *path)
{
    GStatBuf st;
    return path && g_stat(path, &st) == 0 ? (gint64)st.st_size : -1;
}

#define TEXT_MAX_W 240

/* textos de las tarjetas: si son largos (p.ej. un error) se parten en
   varias líneas; si no, ensanchaban toda la conversación y corrían los
   globos propios fuera de la vista */
static void fit_text(GtkWidget *l)
{
    PangoLayout *lay = gtk_widget_create_pango_layout(l, NULL);
    int w = 0;
    pango_layout_set_markup(lay, gtk_label_get_label(GTK_LABEL(l)), -1);
    pango_layout_get_pixel_size(lay, &w, NULL);
    g_object_unref(lay);
    gtk_label_set_line_wrap(GTK_LABEL(l), w > TEXT_MAX_W);
    gtk_label_set_line_wrap_mode(GTK_LABEL(l), PANGO_WRAP_WORD_CHAR);
    gtk_widget_set_size_request(l, w > TEXT_MAX_W ? TEXT_MAX_W : -1, -1);
}

static void set_markup(GtkWidget *l, const char *fmt, ...) G_GNUC_PRINTF(2, 3);
static void set_markup(GtkWidget *l, const char *fmt, ...)
{
    va_list ap;
    char *m;
    va_start(ap, fmt);
    m = g_markup_vprintf_escaped(fmt, ap);
    va_end(ap);
    gtk_label_set_markup(GTK_LABEL(l), m);
    fit_text(l);
    g_free(m);
}

/* ---- diálogo "Guardar como" común (globos y visor) ---- */

/* la entrada "Nombre" del diálogo: la primera GtkEntry */
static GtkWidget *find_entry(GtkWidget *w)
{
    GList *l, *kids;
    GtkWidget *r = NULL;
    if (GTK_IS_ENTRY(w))
        return w;
    if (!GTK_IS_CONTAINER(w))
        return NULL;
    kids = gtk_container_get_children(GTK_CONTAINER(w));
    for (l = kids; l && !r; l = l->next)
        r = find_entry(l->data);
    g_list_free(kids);
    return r;
}

/* foco en "Nombre" con el nombre (sin la extensión) seleccionado */
static void focus_name(GtkWidget *d)
{
    GtkWidget *e = find_entry(d);
    const char *t, *dot;
    if (!e || !gtk_widget_get_visible(e))
        return;
    gtk_widget_grab_focus(e);
    t = gtk_entry_get_text(GTK_ENTRY(e));
    dot = strrchr(t, '.');
    gtk_editable_select_region(GTK_EDITABLE(e), 0,
        dot && dot != t ? (int)g_utf8_pointer_to_offset(t, dot) : -1);
}

static gboolean focus_name_idle(gpointer d)
{
    focus_name(d);
    g_object_unref(d);
    return FALSE;
}

/* al entrar a una carpeta (doble clic en la lista) el foco quedaba en la
   lista y lo que se escribía iba a su búsqueda, no al nombre: se guardaba
   con el nombre viejo */
static void on_folder_changed(GtkFileChooser *fc, gpointer ud)
{
    (void)ud;
    g_idle_add(focus_name_idle, g_object_ref(fc));
}

/* una letra con el foco fuera de una entrada de texto va al nombre */
static gboolean on_save_key(GtkWidget *d, GdkEventKey *ev, gpointer ud)
{
    GtkWidget *f = gtk_window_get_focus(GTK_WINDOW(d)), *e;
    gunichar ch = gdk_keyval_to_unicode(ev->keyval);
    (void)ud;
    if (!ch || !g_unichar_isprint(ch) || (ev->state & (GDK_CONTROL_MASK | GDK_MOD1_MASK)))
        return FALSE;
    if (f && GTK_IS_ENTRY(f))
        return FALSE;
    if (!(e = find_entry(d)) || !gtk_widget_get_visible(e))
        return FALSE;
    focus_name(d);
    return gtk_widget_event(e, (GdkEvent *)ev);
}

/* pregunta dónde guardar; recuerda la última carpeta. Si el nombre se
   escribió sin extensión, conserva la del original. NULL si se canceló */
char *media_ask_save_path(GtkWindow *parent, const char *title, const char *name)
{
    GtkWidget *d = gtk_file_chooser_dialog_new(title, parent,
        GTK_FILE_CHOOSER_ACTION_SAVE, GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
        GTK_STOCK_SAVE, GTK_RESPONSE_ACCEPT, NULL);
    char *dir = store_get_str("save_dir"), *dst = NULL;
    const char *dl = g_get_user_special_dir(G_USER_DIRECTORY_DOWNLOAD);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(d), TRUE);
    if (dir && *dir && g_file_test(dir, G_FILE_TEST_IS_DIR))
        gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(d), dir);
    else if (dl)
        gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(d), dl);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(d), name);
    g_signal_connect(d, "current-folder-changed", G_CALLBACK(on_folder_changed), NULL);
    g_signal_connect(d, "key-press-event", G_CALLBACK(on_save_key), NULL);
    gtk_widget_show_all(d);
    focus_name(d);
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT)
        dst = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(d));
    gtk_widget_destroy(d);
    g_free(dir);
    if (dst) {
        char *base = g_path_get_basename(dst), *folder = g_path_get_dirname(dst);
        /* ".tar.gz" y compañía cuentan como una sola extensión */
        const char *ext = strstr(name, ".tar.") ? strstr(name, ".tar.") : strrchr(name, '.');
        store_set_str("save_dir", folder);
        if (ext && !strchr(base, '.') && !g_file_test(dst, G_FILE_TEST_IS_DIR)) {
            char *t = g_strconcat(dst, ext, NULL);
            g_free(dst);
            dst = t;
        }
        g_free(base);
        g_free(folder);
    }
    return dst;
}

/* copia el archivo y avisa si no se pudo */
gboolean media_copy_to(GtkWindow *parent, const char *src, const char *dst)
{
    GFile *a = g_file_new_for_path(src), *b = g_file_new_for_path(dst);
    GError *e = NULL;
    gboolean ok = g_file_copy(a, b, G_FILE_COPY_OVERWRITE, NULL, NULL, NULL, &e);
    if (!ok) {
        GtkWidget *m = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL,
            GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE,
            _("Could not save: %s"), e->message);
        gtk_dialog_run(GTK_DIALOG(m));
        gtk_widget_destroy(m);
        g_error_free(e);
    }
    g_object_unref(a);
    g_object_unref(b);
    return ok;
}

/* guardar como: copia desde la caché (bajándolo si hace falta) */
static void save_to(const char *src, const char *url, GtkWindow *parent)
{
    char *name = media_name(url);
    char *dst = media_ask_save_path(parent, _("Save File"), name);
    if (dst)
        media_copy_to(parent, src, dst);
    g_free(dst);
    g_free(name);
}

static void fetched_then_save(const char *url, const char *path,
                              const char *error, gpointer ud)
{
    GtkWidget *top = ud && GTK_IS_WIDGET(ud) ? gtk_widget_get_toplevel(ud) : NULL;
    if (path)
        save_to(path, url, top && GTK_IS_WINDOW(top) ? GTK_WINDOW(top) : NULL);
    else
        g_warning("no se pudo bajar %s: %s", url, error);
}

static void fetched_then_open(const char *url, const char *path,
                             const char *error, gpointer ud)
{
    if (path && ud && GTK_IS_WIDGET(ud)) {
        GtkWidget *top = gtk_widget_get_toplevel(ud);
        if (media_kind(url) == MEDIA_IMAGE &&
            viewer_show(GTK_IS_WINDOW(top) ? GTK_WINDOW(top) : NULL, path, url))
            return;
    }
    if (path)
        media_open_path(path);
    else
        g_warning("no se pudo bajar %s: %s", url, error);
}

static const char *w_url(GtkWidget *w)
{
    return g_object_get_data(G_OBJECT(w), "url");
}

static void mi_open(GtkMenuItem *mi, gpointer w)
{
    (void)mi;
    http_fetch(w_url(w), 0, G_OBJECT(w), fetched_then_open, w);
}

static void mi_save(GtkMenuItem *mi, gpointer w)
{
    (void)mi;
    http_fetch(w_url(w), 0, G_OBJECT(w), fetched_then_save, w);
}

static void mi_copy(GtkMenuItem *mi, gpointer w)
{
    (void)mi;
    gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD),
                           w_url(w), -1);
    gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_PRIMARY),
                           w_url(w), -1);
}

static gboolean destroy_idle(gpointer w)
{
    gtk_widget_destroy(w);
    g_object_unref(w);
    return FALSE;
}

static void menu_gone(GtkWidget *m, gpointer ud)
{
    (void)ud;
    g_idle_add(destroy_idle, g_object_ref(m));
}

static void context_menu(GtkWidget *w, GdkEventButton *ev)
{
    GtkWidget *m = gtk_menu_new(), *mi;
    mi = gtk_image_menu_item_new_from_stock(GTK_STOCK_OPEN, NULL);
    g_signal_connect(mi, "activate", G_CALLBACK(mi_open), w);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), mi);
    mi = gtk_image_menu_item_new_from_stock(GTK_STOCK_SAVE_AS, NULL);
    gtk_menu_item_set_label(GTK_MENU_ITEM(mi), _("_Save As…"));
    g_signal_connect(mi, "activate", G_CALLBACK(mi_save), w);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), mi);
    mi = gtk_image_menu_item_new_from_stock(GTK_STOCK_COPY, NULL);
    gtk_menu_item_set_label(GTK_MENU_ITEM(mi), _("Copy the _link"));
    g_signal_connect(mi, "activate", G_CALLBACK(mi_copy), w);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), mi);
    {
        /* acciones del mensaje (borrar, etc.) si está en una conversación */
        GtkWidget *p;
        for (p = w; p; p = gtk_widget_get_parent(p)) {
            MsgView *mv = g_object_get_data(G_OBJECT(p), "menu-extra");
            if (mv) {
                GList *k = gtk_container_get_children(GTK_CONTAINER(m));
                guint n = g_list_length(k);
                g_list_free(k);
                msgview_fill_menu(mv, p, GTK_MENU_SHELL(m));
                k = gtk_container_get_children(GTK_CONTAINER(m));
                if (g_list_length(k) > n)
                    gtk_menu_shell_insert(GTK_MENU_SHELL(m), gtk_separator_menu_item_new(), n);
                g_list_free(k);
                break;
            }
        }
    }
    gtk_widget_show_all(m);
    g_signal_connect(m, "deactivate", G_CALLBACK(menu_gone), NULL);
    gtk_menu_popup(GTK_MENU(m), NULL, NULL, NULL, NULL, ev->button, ev->time);
}

static void hand_cursor(GtkWidget *w, gpointer ud)
{
    GdkCursor *c = gdk_cursor_new(GDK_HAND2);
    (void)ud;
    gdk_window_set_cursor(gtk_widget_get_window(w), c);
    gdk_cursor_unref(c);
}

/* contenedor clicable con la url y el menú contextual */
static GtkWidget *clickable(const char *url, GCallback on_click, gpointer ud)
{
    GtkWidget *eb = gtk_event_box_new();
    gtk_event_box_set_visible_window(GTK_EVENT_BOX(eb), FALSE);
    g_object_set_data_full(G_OBJECT(eb), "url", g_strdup(url), g_free);
    if (on_click)
        g_signal_connect(eb, "button-press-event", on_click, ud);
    g_signal_connect(eb, "realize", G_CALLBACK(hand_cursor), NULL);
    return eb;
}

/* ------------------------------------------------------------------ */
/* imágenes y GIF                                                      */

typedef struct {
    GtkWidget *box, *img;
    GdkPixbufAnimation *anim;
    GdkPixbufAnimationIter *iter;
    int w, h;
    guint tid;
} Anim;

static void anim_free(gpointer p)
{
    Anim *a = p;
    if (a->tid)
        g_source_remove(a->tid);
    if (a->iter)
        g_object_unref(a->iter);
    if (a->anim)
        g_object_unref(a->anim);
    g_free(a);
}

static void anim_show(Anim *a)
{
    GdkPixbuf *f = gdk_pixbuf_animation_iter_get_pixbuf(a->iter);
    GdkPixbuf *s = gdk_pixbuf_scale_simple(f, a->w, a->h, GDK_INTERP_BILINEAR);
    gtk_image_set_from_pixbuf(GTK_IMAGE(a->img), s);
    g_object_unref(s);
}

static gboolean anim_tick(gpointer p)
{
    Anim *a = p;
    int delay;
    a->tid = 0;
    gdk_pixbuf_animation_iter_advance(a->iter, NULL);
    anim_show(a);
    delay = gdk_pixbuf_animation_iter_get_delay_time(a->iter);
    if (delay >= 0)
        a->tid = g_timeout_add(MAX(delay, 20), anim_tick, a);
    return FALSE;
}

static void fit(int w, int h, int *ow, int *oh)
{
    double k = MIN(1.0, MIN((double)THUMB_MAX / w, (double)THUMB_MAX / h));
    *ow = MAX(1, (int)(w * k));
    *oh = MAX(1, (int)(h * k));
}

static gboolean on_image_click(GtkWidget *w, GdkEventButton *ev, gpointer ud)
{
    const char *path = g_object_get_data(G_OBJECT(w), "path");
    (void)ud;
    if (ev->type != GDK_BUTTON_PRESS)
        return TRUE;
    if (ev->button == 3)
        context_menu(w, ev);
    else if (ev->button == 1 && path) {
        /* visor propio; si GdkPixbuf no la puede abrir, la del sistema */
        GtkWidget *top = gtk_widget_get_toplevel(w);
        if (!viewer_show(GTK_IS_WINDOW(top) ? GTK_WINDOW(top) : NULL, path,
                         w_url(w)))
            media_open_path(path);
    }
    return TRUE;
}

/* la tarjeta de espera (o de error) para imágenes y archivos */
static GtkWidget *card(const char *icon, const char *title, const char *sub,
                       GtkWidget **sub_label)
{
    GtkWidget *hb = gtk_hbox_new(FALSE, 8), *vb = gtk_vbox_new(FALSE, 1);
    GtkWidget *img = gtk_image_new_from_icon_name(icon, GTK_ICON_SIZE_DND);
    GtkWidget *t = gtk_label_new(NULL), *s = gtk_label_new(NULL);
    set_markup(t, "<b>%s</b>", title);
    gtk_label_set_ellipsize(GTK_LABEL(t), PANGO_ELLIPSIZE_MIDDLE);
    gtk_label_set_max_width_chars(GTK_LABEL(t), 28);
    gtk_misc_set_alignment(GTK_MISC(t), 0, 0.5);
    set_markup(s, "<small><span foreground=\"#707070\">%s</span></small>", sub);
    gtk_misc_set_alignment(GTK_MISC(s), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(vb), t, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), s, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), img, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), vb, TRUE, TRUE, 0);
    if (sub_label)
        *sub_label = s;
    return hb;
}

static void replace_child(GtkWidget *eb, GtkWidget *child)
{
    GtkWidget *old = gtk_bin_get_child(GTK_BIN(eb));
    if (old)
        gtk_widget_destroy(old);
    gtk_container_add(GTK_CONTAINER(eb), child);
    gtk_widget_show_all(child);
}

static void image_loaded(const char *url, const char *path,
                         const char *error, gpointer ud)
{
    GtkWidget *eb = ud;
    GdkPixbufFormat *fmt;
    GError *e = NULL;
    char *name = media_name(url);
    int w = 0, h = 0, tw, th;

    if (!path) {
        char *sub = g_strdup_printf(_("Could not load: %s"), error);
        replace_child(eb, card("image-missing", name, sub, NULL));
        g_free(sub);
        g_free(name);
        return;
    }
    g_object_set_data_full(G_OBJECT(eb), "path", g_strdup(path), g_free);
    fmt = gdk_pixbuf_get_file_info(path, &w, &h);
    if (!fmt || w <= 0 || h <= 0) {
        replace_child(eb, card("image-missing", name,
                               _("It is not an image that can be shown"), NULL));
        g_free(name);
        return;
    }
    fit(w, h, &tw, &th);
    if (!strcmp(gdk_pixbuf_format_get_name(fmt), "gif") ||
        !strcmp(gdk_pixbuf_format_get_name(fmt), "webp")) {
        GdkPixbufAnimation *an = gdk_pixbuf_animation_new_from_file(path, &e);
        if (an && !gdk_pixbuf_animation_is_static_image(an)) {
            /* animado: se mueve solo, como un sticker */
            Anim *a = g_new0(Anim, 1);
            int delay;
            a->anim = an;
            a->iter = gdk_pixbuf_animation_get_iter(an, NULL);
            a->w = tw;
            a->h = th;
            a->img = gtk_image_new();
            replace_child(eb, a->img);
            g_object_set_data_full(G_OBJECT(a->img), "anim", a, anim_free);
            anim_show(a);
            delay = gdk_pixbuf_animation_iter_get_delay_time(a->iter);
            if (delay >= 0)
                a->tid = g_timeout_add(MAX(delay, 20), anim_tick, a);
            gtk_widget_set_tooltip_text(eb, name);
            g_free(name);
            return;
        }
        if (an)
            g_object_unref(an);
        g_clear_error(&e);
    }
    {
        /* estática: se decodifica ya achicada (ahorra memoria con fotos
           grandes de celular) */
        GdkPixbuf *pb = gdk_pixbuf_new_from_file_at_scale(path, tw, th, TRUE, &e);
        if (pb) {
            GdkPixbuf *rot = gdk_pixbuf_apply_embedded_orientation(pb);
            replace_child(eb, gtk_image_new_from_pixbuf(rot));
            g_object_unref(rot);
            g_object_unref(pb);
        } else {
            replace_child(eb, card("image-missing", name, e->message, NULL));
            g_error_free(e);
        }
    }
    gtk_widget_set_tooltip_text(eb, name);
    g_free(name);
}

static gboolean on_image_download(GtkWidget *w, GdkEventButton *ev, gpointer ud)
{
    (void)ud;
    if (ev->button == 3) {
        context_menu(w, ev);
        return TRUE;
    }
    if (ev->button != 1 || g_object_get_data(G_OBJECT(w), "path"))
        return on_image_click(w, ev, NULL);
    if (!g_object_get_data(G_OBJECT(w), "loading")) {
        g_object_set_data(G_OBJECT(w), "loading", GINT_TO_POINTER(1));
        replace_child(w, card("image-x-generic", _("Image"), _("Downloading…"), NULL));
        http_fetch(w_url(w), 0, G_OBJECT(w), image_loaded, w);
    }
    return TRUE;
}

static GtkWidget *image_widget(const char *url, gboolean autoload)
{
    GtkWidget *eb = clickable(url, G_CALLBACK(on_image_download), NULL);
    char *name = media_name(url);
    if (autoload || http_is_cached(url)) {
        g_object_set_data(G_OBJECT(eb), "loading", GINT_TO_POINTER(1));
        gtk_container_add(GTK_CONTAINER(eb),
                          card("image-x-generic", name, _("Loading image…"), NULL));
        http_fetch(url, AUTO_IMAGE_MAX, G_OBJECT(eb), image_loaded, eb);
    } else {
        gtk_container_add(GTK_CONTAINER(eb),
                          card("image-x-generic", name,
                               _("Image from someone who is not in your "
                                 "contacts. Click to see it"), NULL));
        g_object_set_data(G_OBJECT(eb), "media-wait", GINT_TO_POINTER(MEDIA_IMAGE));
    }
    g_free(name);
    return eb;
}

/* ------------------------------------------------------------------ */
/* audio                                                               */

typedef struct {
    char *url, *uri;
    GtkWidget *box, *btn, *icon, *scale, *lbl;
    gint64 dur;               /* ns, -1 si no se sabe */
    gboolean loading;
    char *error;
} Audio;

static struct {
    GstElement *pb;
    Audio *cur;
    gboolean playing;
    guint tick;
    GstDiscoverer *disc;
    GHashTable *by_uri;       /* uri -> GList de Audio* esperando duración */
} A;

static char *fmt_time(gint64 ns)
{
    gint64 s = ns > 0 ? ns / GST_SECOND : 0;
    return g_strdup_printf("%d:%02d", (int)(s / 60), (int)(s % 60));
}

static void audio_label(Audio *a, gint64 pos)
{
    if (a->error) {
        set_markup(a->lbl, "<small><span foreground=\"#b00000\">%s</span></small>",
                   a->error);
    } else if (a->loading) {
        set_markup(a->lbl, "<small><span foreground=\"#707070\">%s</span></small>",
                   _("Downloading…"));
    } else {
        char *p = fmt_time(pos), *d = a->dur > 0 ? fmt_time(a->dur) : g_strdup("–:––");
        char *t = A.cur == a || pos > 0 ? g_strdup_printf("%s / %s", p, d) : g_strdup(d);
        set_markup(a->lbl, "<small><span foreground=\"#606060\">%s</span></small>", t);
        g_free(p); g_free(d); g_free(t);
    }
}

static void audio_set_icon(Audio *a, gboolean playing)
{
    gtk_image_set_from_stock(GTK_IMAGE(a->icon),
                             playing ? GTK_STOCK_MEDIA_PAUSE : GTK_STOCK_MEDIA_PLAY,
                             GTK_ICON_SIZE_LARGE_TOOLBAR);
}

static void audio_reset(Audio *a)
{
    audio_set_icon(a, FALSE);
    gtk_range_set_value(GTK_RANGE(a->scale), 0);
    audio_label(a, 0);
}

static void player_stop(void)
{
    Audio *a = A.cur;
    if (A.pb)
        gst_element_set_state(A.pb, GST_STATE_NULL);
    if (A.tick)
        g_source_remove(A.tick);
    A.tick = 0;
    A.cur = NULL;
    A.playing = FALSE;
    if (a)
        audio_reset(a);
}

static gboolean player_tick(gpointer ud)
{
    gint64 pos = 0, dur = 0;
    Audio *a = A.cur;
    (void)ud;
    if (!a)
        return FALSE;
    if (gst_element_query_position(A.pb, GST_FORMAT_TIME, &pos) &&
        gst_element_query_duration(A.pb, GST_FORMAT_TIME, &dur) && dur > 0) {
        a->dur = dur;
        gtk_range_set_value(GTK_RANGE(a->scale), (double)pos / dur);
    }
    audio_label(a, pos);
    return TRUE;
}

static gboolean on_bus(GstBus *bus, GstMessage *m, gpointer ud)
{
    (void)bus; (void)ud;
    if (GST_MESSAGE_TYPE(m) == GST_MESSAGE_EOS) {
        player_stop();
    } else if (GST_MESSAGE_TYPE(m) == GST_MESSAGE_ERROR) {
        GError *e = NULL;
        Audio *a = A.cur;
        gst_message_parse_error(m, &e, NULL);
        if (a) {
            g_free(a->error);
            if (g_error_matches(e, GST_STREAM_ERROR, GST_STREAM_ERROR_CODEC_NOT_FOUND) ||
                g_error_matches(e, GST_CORE_ERROR, GST_CORE_ERROR_MISSING_PLUGIN) ||
                g_error_matches(e, GST_STREAM_ERROR, GST_STREAM_ERROR_TYPE_NOT_FOUND))
                a->error = g_strdup(_("The decoder is missing (install gst-plugins-libav)"));
            else
                a->error = g_strdup_printf(_("Cannot play: %s"), e->message);
        }
        g_error_free(e);
        player_stop();
        if (a)
            audio_label(a, 0);
    }
    return TRUE;
}

/* GStreamer se inicia recién con el primer audio (son 4-6 MB que no hacen
   falta si nunca se escucha nada) */
static gboolean gst_ready(void)
{
    static gboolean tried;
    if (!tried) {
        GError *e = NULL;
        tried = TRUE;
        if (!gst_init_check(NULL, NULL, &e)) {
            g_warning("GStreamer no disponible: %s", e ? e->message : "?");
            g_clear_error(&e);
            gst_ok = FALSE;
        }
    }
    return gst_ok;
}

static void player_play(Audio *a)
{
    if (!A.pb && !gst_ready()) {
        a->error = g_strdup(_("GStreamer has no playbin (gst-plugins-base)"));
        audio_label(a, 0);
        return;
    }
    if (!A.pb) {
        GstBus *bus;
        A.pb = gst_element_factory_make("playbin", "rhinochat-audio");
        if (!A.pb) {
            a->error = g_strdup(_("GStreamer has no playbin (gst-plugins-base)"));
            audio_label(a, 0);
            return;
        }
        /* sólo audio: sin ventana de video ni subtítulos */
        g_object_set(A.pb, "flags", 0x2 /* audio */ | 0x10 /* soft-volume */, NULL);
        bus = gst_element_get_bus(A.pb);
        gst_bus_add_watch(bus, on_bus, NULL);
        gst_object_unref(bus);
    }
    if (A.cur != a) {
        player_stop();
        g_object_set(A.pb, "uri", a->uri, NULL);
        A.cur = a;
    }
    g_clear_pointer(&a->error, g_free);
    gst_element_set_state(A.pb, GST_STATE_PLAYING);
    A.playing = TRUE;
    audio_set_icon(a, TRUE);
    if (!A.tick)
        A.tick = g_timeout_add(200, player_tick, NULL);
}

static void player_pause(void)
{
    if (A.pb && A.cur) {
        gst_element_set_state(A.pb, GST_STATE_PAUSED);
        A.playing = FALSE;
        audio_set_icon(A.cur, FALSE);
    }
}

/* duración sin reproducir (GstDiscoverer, asíncrono) */
static void on_discovered(GstDiscoverer *d, GstDiscovererInfo *info,
                          GError *err, gpointer ud)
{
    const char *uri = gst_discoverer_info_get_uri(info);
    GList *l = g_hash_table_lookup(A.by_uri, uri), *i;
    GstClockTime dur = gst_discoverer_info_get_duration(info);
    (void)d; (void)err; (void)ud;
    for (i = l; i; i = i->next) {
        Audio *a = i->data;
        if (dur != GST_CLOCK_TIME_NONE && a->dur <= 0)
            a->dur = (gint64)dur;
        if (A.cur != a)
            audio_label(a, 0);
    }
    g_hash_table_remove(A.by_uri, uri);
}

static void discover(Audio *a)
{
    GList *l;
    if (!A.disc) {
        if (!gst_ready())
            return;
        A.disc = gst_discoverer_new(5 * GST_SECOND, NULL);
        if (!A.disc)
            return;
        g_signal_connect(A.disc, "discovered", G_CALLBACK(on_discovered), NULL);
        gst_discoverer_start(A.disc);
        A.by_uri = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
                                         (GDestroyNotify)g_list_free);
    }
    l = g_hash_table_lookup(A.by_uri, a->uri);
    if (l) {
        /* ya se está averiguando: se suma a la lista (la cabeza no cambia) */
        GList *same = g_list_append(l, a);
        (void)same;
        return;
    }
    g_hash_table_insert(A.by_uri, g_strdup(a->uri), g_list_append(NULL, a));
    gst_discoverer_discover_uri_async(A.disc, a->uri);
}

static void audio_free(gpointer p)
{
    Audio *a = p;
    if (A.cur == a)
        player_stop();
    if (A.by_uri && a->uri) {
        gpointer key, val;
        if (g_hash_table_steal_extended(A.by_uri, a->uri, &key, &val)) {
            GList *l = g_list_remove(val, a);
            if (l)
                g_hash_table_insert(A.by_uri, key, l);
            else
                g_free(key);
        }
    }
    g_free(a->url); g_free(a->uri); g_free(a->error);
    g_free(a);
}

static void audio_ready(const char *url, const char *path, const char *error,
                        gpointer ud)
{
    Audio *a = g_object_get_data(G_OBJECT(ud), "audio");
    gboolean play = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(ud), "play"));
    (void)url;
    if (!a)
        return;
    a->loading = FALSE;
    if (!path) {
        g_free(a->error);
        a->error = g_strdup_printf(_("Could not download: %s"), error);
        audio_label(a, 0);
        return;
    }
    g_free(a->uri);
    a->uri = gst_filename_to_uri(path, NULL);
    g_object_set_data_full(G_OBJECT(a->box), "path", g_strdup(path), g_free);
    gtk_widget_set_sensitive(a->scale, TRUE);
    audio_label(a, 0);
    if (play)
        player_play(a);
    else
        discover(a);
}

static void on_audio_btn(GtkButton *b, gpointer ud)
{
    Audio *a = ud;
    (void)b;
    if (a->loading)
        return;
    if (!a->uri) {
        a->loading = TRUE;
        audio_label(a, 0);
        g_object_set_data(G_OBJECT(a->box), "play", GINT_TO_POINTER(1));
        http_fetch(a->url, 0, G_OBJECT(a->box), audio_ready, a->box);
        return;
    }
    if (A.cur == a && A.playing)
        player_pause();
    else
        player_play(a);
}

static gboolean on_audio_seek(GtkRange *r, GtkScrollType st, double v,
                              gpointer ud)
{
    Audio *a = ud;
    (void)r; (void)st;
    if (A.cur != a || a->dur <= 0)
        return FALSE;
    v = CLAMP(v, 0, 1);
    gst_element_seek_simple(A.pb, GST_FORMAT_TIME,
                            GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_KEY_UNIT,
                            (gint64)(v * a->dur));
    return FALSE;
}

static gboolean on_audio_press(GtkWidget *w, GdkEventButton *ev, gpointer ud)
{
    (void)ud;
    if (ev->button == 3 && ev->type == GDK_BUTTON_PRESS) {
        context_menu(w, ev);
        return TRUE;
    }
    return FALSE;
}

static GtkWidget *audio_widget(const char *url, gboolean autoload)
{
    Audio *a = g_new0(Audio, 1);
    GtkWidget *eb = gtk_event_box_new(), *hb, *vb;
    char *name = media_name(url);
    a->url = g_strdup(url);
    a->dur = -1;
    gtk_event_box_set_visible_window(GTK_EVENT_BOX(eb), FALSE);
    g_object_set_data_full(G_OBJECT(eb), "url", g_strdup(url), g_free);
    g_object_set_data_full(G_OBJECT(eb), "audio", a, audio_free);
    g_signal_connect(eb, "button-press-event", G_CALLBACK(on_audio_press), NULL);
    a->box = eb;

    hb = gtk_hbox_new(FALSE, 6);
    a->btn = gtk_button_new();
    gtk_button_set_relief(GTK_BUTTON(a->btn), GTK_RELIEF_NONE);
    gtk_button_set_focus_on_click(GTK_BUTTON(a->btn), FALSE);
    a->icon = gtk_image_new();
    audio_set_icon(a, FALSE);
    gtk_container_add(GTK_CONTAINER(a->btn), a->icon);
    gtk_widget_set_tooltip_text(a->btn, _("Play"));
    g_signal_connect(a->btn, "clicked", G_CALLBACK(on_audio_btn), a);
    gtk_box_pack_start(GTK_BOX(hb), a->btn, FALSE, FALSE, 0);

    vb = gtk_vbox_new(FALSE, 0);
    a->scale = gtk_hscale_new_with_range(0, 1, 0.01);
    gtk_scale_set_draw_value(GTK_SCALE(a->scale), FALSE);
    gtk_widget_set_size_request(a->scale, AUDIO_W - 60, -1);
    g_signal_connect(a->scale, "change-value", G_CALLBACK(on_audio_seek), a);
    gtk_box_pack_start(GTK_BOX(vb), a->scale, FALSE, FALSE, 0);
    a->lbl = gtk_label_new(NULL);
    gtk_misc_set_alignment(GTK_MISC(a->lbl), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(vb), a->lbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), vb, TRUE, TRUE, 0);
    gtk_container_add(GTK_CONTAINER(eb), hb);
    gtk_widget_set_tooltip_text(eb, name);

    if (autoload || http_is_cached(url)) {
        a->loading = TRUE;
        http_fetch(url, AUTO_AUDIO_MAX, G_OBJECT(eb), audio_ready, eb);
    } else {
        gtk_widget_set_sensitive(a->scale, FALSE);
        g_object_set_data(G_OBJECT(eb), "media-wait", GINT_TO_POINTER(MEDIA_AUDIO));
    }
    audio_label(a, 0);
    g_free(name);
    return eb;
}

/* ------------------------------------------------------------------ */
/* video y archivos                                                    */

static void file_fetched(const char *url, const char *path, const char *error,
                         gpointer ud)
{
    GtkWidget *sub = g_object_get_data(G_OBJECT(ud), "sub");
    (void)url;
    g_object_set_data(G_OBJECT(ud), "loading", NULL);
    if (!path) {
        set_markup(sub, "<small><span foreground=\"#b00000\">%s</span></small>",
                   error);
        return;
    }
    {
        char *sz = fmt_size(file_size(path));
        set_markup(sub, _("<small><span foreground=\"#707070\">%s · click "
                          "to open</span></small>"),
                   sz);
        g_free(sz);
    }
    g_object_set_data_full(G_OBJECT(ud), "path", g_strdup(path), g_free);
    if (g_object_get_data(G_OBJECT(ud), "open"))
        media_open_path(path);
    g_object_set_data(G_OBJECT(ud), "open", NULL);
}

static gboolean on_file_click(GtkWidget *w, GdkEventButton *ev, gpointer ud)
{
    const char *path = g_object_get_data(G_OBJECT(w), "path");
    (void)ud;
    if (ev->type != GDK_BUTTON_PRESS)
        return TRUE;
    if (ev->button == 3) {
        context_menu(w, ev);
    } else if (ev->button == 1) {
        if (path) {
            media_open_path(path);
        } else if (!g_object_get_data(G_OBJECT(w), "loading")) {
            GtkWidget *sub = g_object_get_data(G_OBJECT(w), "sub");
            set_markup(sub, "<small><span foreground=\"#707070\">%s</span></small>",
                       _("Downloading…"));
            g_object_set_data(G_OBJECT(w), "loading", GINT_TO_POINTER(1));
            g_object_set_data(G_OBJECT(w), "open", GINT_TO_POINTER(1));
            http_fetch(w_url(w), 0, G_OBJECT(w), file_fetched, w);
        }
    }
    return TRUE;
}

static GtkWidget *file_widget(const char *url, MediaKind k)
{
    GtkWidget *eb = clickable(url, G_CALLBACK(on_file_click), NULL), *sub;
    char *name = media_name(url);
    char *path = http_cache_path(url);
    char *subtxt;
    if (g_file_test(path, G_FILE_TEST_IS_REGULAR)) {
        char *sz = fmt_size(file_size(path));
        subtxt = g_strdup_printf(_("%s · click to open"), sz);
        g_object_set_data_full(G_OBJECT(eb), "path", g_strdup(path), g_free);
        g_free(sz);
    } else {
        subtxt = g_strdup(k == MEDIA_VIDEO ? _("Video · click to download and watch it")
                                           : _("Click to download and open it"));
    }
    gtk_container_add(GTK_CONTAINER(eb),
                      card(k == MEDIA_VIDEO ? "video-x-generic"
                         : k == MEDIA_AUDIO ? "audio-x-generic"
                         : k == MEDIA_IMAGE ? "image-x-generic"
                                            : "text-x-generic",
                           name, subtxt, &sub));
    g_object_set_data(G_OBJECT(eb), "sub", sub);
    gtk_widget_set_tooltip_text(eb, url);
    g_free(name); g_free(path); g_free(subtxt);
    return eb;
}

/* ------------------------------------------------------------------ */

static void load_pending(GtkWidget *w, gpointer ud)
{
    int kind = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "media-wait"));
    (void)ud;
    if (kind == MEDIA_IMAGE) {
        g_object_set_data(G_OBJECT(w), "media-wait", NULL);
        if (!g_object_get_data(G_OBJECT(w), "loading")) {
            g_object_set_data(G_OBJECT(w), "loading", GINT_TO_POINTER(1));
            http_fetch(w_url(w), AUTO_IMAGE_MAX, G_OBJECT(w), image_loaded, w);
        }
        return;
    }
    if (kind == MEDIA_AUDIO) {
        Audio *a = g_object_get_data(G_OBJECT(w), "audio");
        g_object_set_data(G_OBJECT(w), "media-wait", NULL);
        if (a && !a->uri && !a->loading) {
            a->loading = TRUE;
            audio_label(a, 0);
            http_fetch(a->url, AUTO_AUDIO_MAX, G_OBJECT(w), audio_ready, w);
        }
        return;
    }
    if (GTK_IS_CONTAINER(w))
        gtk_container_foreach(GTK_CONTAINER(w), load_pending, NULL);
}

void media_load_pending(GtkWidget *root)
{
    load_pending(root, NULL);
}

GtkWidget *media_widget(const char *url, MediaKind kind, gboolean autoload)
{
    switch (kind) {
    case MEDIA_IMAGE: return image_widget(url, autoload);
    case MEDIA_AUDIO: return audio_widget(url, autoload);
    default:          return file_widget(url, kind);
    }
}

void media_init(int *argc, char ***argv)
{
    GSList *fl = gdk_pixbuf_get_formats(), *l;
    for (l = fl; l; l = l->next)
        if (!strcmp(gdk_pixbuf_format_get_name(l->data), "webp"))
            webp_ok = TRUE;
    g_slist_free(fl);
    (void)argc; (void)argv;
    gst_ok = TRUE;   /* se confirma al primer audio (gst_ready) */
    http_init();
}

gboolean media_playing_in(GtkWidget *root)
{
    return A.cur && A.playing && A.cur->box && root &&
           (A.cur->box == root || gtk_widget_is_ancestor(A.cur->box, root));
}

void media_shutdown(void)
{
    player_stop();
    if (A.pb) {
        gst_object_unref(A.pb);
        A.pb = NULL;
    }
    if (A.disc) {
        gst_discoverer_stop(A.disc);
        g_object_unref(A.disc);
        A.disc = NULL;
    }
    http_shutdown();
}
