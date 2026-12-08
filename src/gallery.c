/*
 * RhinoChat - gallery.c: galería de adjuntos de un chat.
 *
 * Lee la carpeta del chat (files.c), así muestra lo que realmente hay:
 * si se borra algo desde CrowFiler, desaparece de acá. Cuatro pestañas
 * (Imágenes, Audios, PDF, Otros), cada una agrupada por mes, del más
 * nuevo al más viejo. Las miniaturas se arman de a una en segundo plano
 * y quedan en ~/.cache/rhinochat/thumbs para la próxima vez. En memoria
 * sólo están las que se ven (y un poco más): al desplazarse, las que salen
 * de la vista vuelven a ser un ícono, así una carpeta con mil fotos no
 * ocupa más que una con treinta.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include <glib/gstdio.h>
#include <gio/gio.h>
#include "gallery.h"
#include "files.h"
#include "media.h"
#include "viewer.h"
#include "ui.h"
#include "i18n.h"
#include "store.h"

#define THUMB 128
#define ICON 48
#define IMG_ITEM_W (THUMB + 12)   /* miniatura + item-padding: si no, ocupa 2 columnas */
#define FILE_ITEM_W 150

enum { CAT_IMAGE, CAT_AUDIO, CAT_PDF, CAT_OTHER, N_CATS };
enum { COL_PIX, COL_TEXT, COL_PATH, COL_TIP, COL_THUMB_DONE, N_COLS };

typedef struct {
    char *path, *name;   /* name: sin la fecha del principio */
    gint64 ts;
    goffset size;
    int cat;
} Item;

typedef struct {
    char *peer, *dir;
    GtkWidget *win, *nb, *pages[N_CATS], *tabs[N_CATS], *info;
    GList *views;               /* GtkIconView de todas las secciones */
    GQueue *thumbs;             /* GtkTreeRowReference pendientes */
    guint thumb_idle, vis_timer;
    GdkPixbuf *ph;              /* ícono de imagen mientras no hay miniatura */
    GFileMonitor *mon;          /* se actualiza sola al llegar archivos */
    guint mon_timer;
} Gallery;

static GHashTable *open_galleries;   /* peer -> Gallery */

static const char *img_ext[] = { "jpg", "jpeg", "png", "gif", "webp", "bmp",
                                 "tif", "tiff", "svg", "ico", NULL };
static const char *aud_ext[] = { "mp3", "m4a", "aac", "ogg", "oga", "opus",
                                 "wav", "flac", "amr", "weba", "wma", NULL };

static gboolean in_list(const char *ext, const char **l)
{
    for (; *l; l++)
        if (!g_ascii_strcasecmp(ext, *l))
            return TRUE;
    return FALSE;
}

static int category(const char *name)
{
    const char *dot = strrchr(name, '.');
    if (!dot)
        return CAT_OTHER;
    dot++;
    if (in_list(dot, img_ext))
        return CAT_IMAGE;
    if (in_list(dot, aud_ext))
        return CAT_AUDIO;
    if (!g_ascii_strcasecmp(dot, "pdf"))
        return CAT_PDF;
    return CAT_OTHER;
}

static void item_free(gpointer p)
{
    Item *it = p;
    g_free(it->path);
    g_free(it->name);
    g_free(it);
}

static gint item_cmp(gconstpointer a, gconstpointer b)
{
    const Item *x = a, *y = b;
    if (x->ts != y->ts)
        return x->ts < y->ts ? 1 : -1;
    return g_utf8_collate(x->name, y->name);
}

/* "2026-10-03_foto.jpg": fecha del nombre; si no tiene, la del archivo */
static Item *item_new(const char *dir, const char *fname)
{
    Item *it;
    GStatBuf st;
    char *path = g_build_filename(dir, fname, NULL);
    int y, m, d;
    if (g_stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
        g_free(path);
        return NULL;
    }
    it = g_new0(Item, 1);
    it->path = path;
    it->size = st.st_size;
    it->ts = st.st_mtime;
    it->name = g_strdup(fname);
    if (strlen(fname) > 11 && fname[10] == '_' &&
        sscanf(fname, "%4d-%2d-%2d", &y, &m, &d) == 3) {
        GDateTime *dt = g_date_time_new_local(y, m, d, 12, 0, 0);
        if (dt) {
            /* misma fecha: ordenar por la hora real del archivo */
            GDateTime *mt = g_date_time_new_from_unix_local(st.st_mtime);
            if (mt && g_date_time_get_year(mt) == y &&
                g_date_time_get_month(mt) == m && g_date_time_get_day_of_month(mt) == d)
                it->ts = st.st_mtime;
            else
                it->ts = g_date_time_to_unix(dt);
            if (mt)
                g_date_time_unref(mt);
            g_date_time_unref(dt);
        }
        g_free(it->name);
        it->name = g_strdup(fname + 11);
    }
    it->cat = category(fname);
    return it;
}

/* ------------------------------------------------------------------ */
/* miniaturas                                                          */

static char *thumb_cache(const char *path, gint64 mtime)
{
    char *key = g_strdup_printf("%s:%" G_GINT64_FORMAT, path, mtime);
    char *sum = g_compute_checksum_for_string(G_CHECKSUM_SHA1, key, -1);
    char *dir = g_build_filename(g_get_user_cache_dir(), "rhinochat", "thumbs", NULL);
    char *r = g_strdup_printf("%s/%s.png", dir, sum);
    g_mkdir_with_parents(dir, 0700);
    g_free(dir);
    g_free(sum);
    g_free(key);
    return r;
}

static GdkPixbuf *make_thumb(const char *path)
{
    GStatBuf st;
    char *cache;
    GdkPixbuf *pb;
    if (g_stat(path, &st) != 0)
        return NULL;
    cache = thumb_cache(path, st.st_mtime);
    pb = gdk_pixbuf_new_from_file(cache, NULL);
    if (!pb) {
        GdkPixbuf *raw = gdk_pixbuf_new_from_file_at_scale(path, THUMB, THUMB, TRUE, NULL);
        if (raw) {
            pb = gdk_pixbuf_apply_embedded_orientation(raw);
            g_object_unref(raw);
            gdk_pixbuf_save(pb, cache, "png", NULL, NULL);
        }
    }
    g_free(cache);
    return pb;
}

static gboolean thumb_step(gpointer ud)
{
    Gallery *g = ud;
    GtkTreeRowReference *ref = g_queue_pop_head(g->thumbs);
    if (!ref) {
        g->thumb_idle = 0;
        return FALSE;
    }
    if (gtk_tree_row_reference_valid(ref)) {
        GtkTreeModel *m = gtk_tree_row_reference_get_model(ref);
        GtkTreePath *p = gtk_tree_row_reference_get_path(ref);
        GtkTreeIter it;
        char *path = NULL;
        gboolean done = FALSE;
        if (gtk_tree_model_get_iter(m, &it, p) &&
            (gtk_tree_model_get(m, &it, COL_THUMB_DONE, &done, -1), !done)) {
            GdkPixbuf *pb;
            gtk_tree_model_get(m, &it, COL_PATH, &path, -1);
            pb = make_thumb(path);
            if (pb) {
                gtk_list_store_set(GTK_LIST_STORE(m), &it, COL_PIX, pb, COL_THUMB_DONE, TRUE, -1);
                g_object_unref(pb);
            }
            g_free(path);
        }
        gtk_tree_path_free(p);
    }
    gtk_tree_row_reference_free(ref);
    return TRUE;
}

static GdkPixbuf *themed(const char *const *names, int size)
{
    GtkIconTheme *t = gtk_icon_theme_get_default();
    for (; *names; names++) {
        GdkPixbuf *pb = gtk_icon_theme_load_icon(t, *names, size,
                                                 GTK_ICON_LOOKUP_FORCE_SIZE, NULL);
        if (pb)
            return pb;
    }
    return NULL;
}

static GdkPixbuf *file_icon(const char *path, int cat)
{
    GdkPixbuf *pb = NULL;
    char *ctype = g_content_type_guess(path, NULL, 0, NULL);
    GIcon *gi = ctype ? g_content_type_get_icon(ctype) : NULL;
    if (gi && G_IS_THEMED_ICON(gi))
        pb = themed((const char *const *)g_themed_icon_get_names(G_THEMED_ICON(gi)), ICON);
    if (!pb) {
        static const char *img[] = { "image-x-generic", "gtk-file", NULL };
        static const char *aud[] = { "audio-x-generic", "gtk-file", NULL };
        static const char *pdf[] = { "application-pdf", "x-office-document", "gtk-file", NULL };
        static const char *oth[] = { "text-x-generic", "gtk-file", NULL };
        const char **l = cat == CAT_IMAGE ? img : cat == CAT_AUDIO ? aud
                       : cat == CAT_PDF ? pdf : oth;
        pb = themed(l, ICON);
    }
    if (gi)
        g_object_unref(gi);
    g_free(ctype);
    return pb;
}

/* ------------------------------------------------------------------ */

static void on_activated(GtkIconView *iv, GtkTreePath *p, gpointer ud)
{
    Gallery *g = ud;
    GtkTreeModel *m = gtk_icon_view_get_model(iv);
    GtkTreeIter it;
    char *path = NULL;
    if (!gtk_tree_model_get_iter(m, &it, p))
        return;
    gtk_tree_model_get(m, &it, COL_PATH, &path, -1);
    if (path) {
        if (category(path) == CAT_IMAGE)
            viewer_show(GTK_WINDOW(g->win), path, NULL);
        else
            media_open_path(path);
    }
    g_free(path);
}

/* clic derecho: abrir o mostrar la carpeta */
static void m_open(GtkMenuItem *mi, gpointer ud)
{
    (void)ud;
    media_open_path(g_object_get_data(G_OBJECT(mi), "path"));
}

static void m_folder(GtkMenuItem *mi, gpointer ud)
{
    Gallery *g = ud;
    (void)mi;
    files_open_folder(g->dir);
}

static gboolean on_press(GtkWidget *w, GdkEventButton *ev, gpointer ud)
{
    GtkIconView *iv = GTK_ICON_VIEW(w);
    GtkTreePath *p;
    GtkTreeIter it;
    GtkWidget *menu, *mi;
    char *path = NULL;
    if (ev->type != GDK_BUTTON_PRESS || ev->button != 3)
        return FALSE;
    p = gtk_icon_view_get_path_at_pos(iv, ev->x, ev->y);
    if (!p)
        return FALSE;
    gtk_icon_view_unselect_all(iv);
    gtk_icon_view_select_path(iv, p);
    if (gtk_tree_model_get_iter(gtk_icon_view_get_model(iv), &it, p))
        gtk_tree_model_get(gtk_icon_view_get_model(iv), &it, COL_PATH, &path, -1);
    gtk_tree_path_free(p);
    if (!path)
        return TRUE;
    menu = gtk_menu_new();
    mi = gtk_image_menu_item_new_from_stock(GTK_STOCK_OPEN, NULL);
    gtk_menu_item_set_label(GTK_MENU_ITEM(mi), _("Open with Another Application"));
    g_object_set_data_full(G_OBJECT(mi), "path", path, g_free);
    g_signal_connect(mi, "activate", G_CALLBACK(m_open), NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), mi);
    mi = gtk_image_menu_item_new_from_stock(GTK_STOCK_DIRECTORY, NULL);
    gtk_menu_item_set_label(GTK_MENU_ITEM(mi), _("Open Folder"));
    g_signal_connect(mi, "activate", G_CALLBACK(m_folder), ud);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), mi);
    g_signal_connect(menu, "deactivate", G_CALLBACK(menu_destroy_later), NULL);
    gtk_widget_show_all(menu);
    gtk_menu_popup(GTK_MENU(menu), NULL, NULL, NULL, NULL, ev->button, ev->time);
    return TRUE;
}

static char *month_title(gint64 ts)
{
    GDateTime *dt = g_date_time_new_from_unix_local(ts);
    char *s = g_date_time_format(dt, "%B %Y"), *r;
    g_date_time_unref(dt);
    if (!s)
        return g_strdup("");
    {
        /* mayúscula inicial ("octubre 2026" -> "Octubre 2026") */
        gunichar c = g_unichar_toupper(g_utf8_get_char(s));
        char buf[8];
        int n = g_unichar_to_utf8(c, buf);
        buf[n] = 0;
        r = g_strconcat(buf, g_utf8_next_char(s), NULL);
    }
    g_free(s);
    return r;
}

static GtkWidget *new_view(Gallery *g, GtkListStore *ls, int cat)
{
    GtkWidget *iv = gtk_icon_view_new_with_model(GTK_TREE_MODEL(ls));
    gboolean img = cat == CAT_IMAGE;
    if (img) {
        /* tamaño fijo: así nada salta cuando una miniatura entra o sale */
        GtkCellRenderer *r = gtk_cell_renderer_pixbuf_new();
        gtk_cell_renderer_set_fixed_size(r, THUMB + 4, THUMB + 4);
        gtk_cell_layout_pack_start(GTK_CELL_LAYOUT(iv), r, FALSE);
        gtk_cell_layout_add_attribute(GTK_CELL_LAYOUT(iv), r, "pixbuf", COL_PIX);
    } else
        gtk_icon_view_set_pixbuf_column(GTK_ICON_VIEW(iv), COL_PIX);
    if (!img)
        gtk_icon_view_set_markup_column(GTK_ICON_VIEW(iv), COL_TEXT);
    gtk_icon_view_set_tooltip_column(GTK_ICON_VIEW(iv), COL_TIP);
    gtk_icon_view_set_item_width(GTK_ICON_VIEW(iv), img ? IMG_ITEM_W : FILE_ITEM_W);
    gtk_icon_view_set_margin(GTK_ICON_VIEW(iv), 4);
    gtk_icon_view_set_item_padding(GTK_ICON_VIEW(iv), 4);
    gtk_icon_view_set_spacing(GTK_ICON_VIEW(iv), 2);
    gtk_icon_view_set_column_spacing(GTK_ICON_VIEW(iv), 6);
    gtk_icon_view_set_row_spacing(GTK_ICON_VIEW(iv), 6);
    g_object_set_data(G_OBJECT(iv), "img", GINT_TO_POINTER(img));
    g_signal_connect(iv, "item-activated", G_CALLBACK(on_activated), g);
    g_signal_connect(iv, "button-press-event", G_CALLBACK(on_press), g);
    g->views = g_list_prepend(g->views, iv);
    return iv;
}

static GtkWidget *empty_label(int cat)
{
    const char *t = cat == CAT_IMAGE ? _("No images yet.")
                  : cat == CAT_AUDIO ? _("No audios yet.")
                  : cat == CAT_PDF ? _("No PDF files yet.")
                  : _("No other files yet.");
    char *m = g_markup_printf_escaped("<big>%s</big>\n\n<span foreground=\"#777777\">%s</span>",
                                      t, _("Attachments from this chat show up here "
                                           "once they are downloaded."));
    GtkWidget *l = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(l), m);
    gtk_label_set_justify(GTK_LABEL(l), GTK_JUSTIFY_CENTER);
    g_free(m);
    return l;
}

/* miniaturas sólo para lo que se ve (con un margen); las que quedaron
   lejos vuelven a ser el ícono y su memoria se libera */
#define VIS_MARGIN 300

static void update_visible(Gallery *g)
{
    GtkAdjustment *adj = gtk_scrolled_window_get_vadjustment(
        GTK_SCROLLED_WINDOW(g->pages[CAT_IMAGE]));
    double top = gtk_adjustment_get_value(adj) - VIS_MARGIN;
    double bottom = gtk_adjustment_get_value(adj) + gtk_adjustment_get_page_size(adj) + VIS_MARGIN;
    gboolean shown = gtk_notebook_get_current_page(GTK_NOTEBOOK(g->nb)) == CAT_IMAGE;
    GList *l;

    while (!g_queue_is_empty(g->thumbs))
        gtk_tree_row_reference_free(g_queue_pop_head(g->thumbs));
    for (l = g->views; l; l = l->next) {
        GtkWidget *iv = l->data;
        GtkTreeModel *m = gtk_icon_view_get_model(GTK_ICON_VIEW(iv));
        GHashTable *want = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
        GtkTreeIter it;
        gboolean ok;
        int y0, y1, x, y;
        if (!GPOINTER_TO_INT(g_object_get_data(G_OBJECT(iv), "img")))
            continue;
        y0 = (int)MAX(0, top - iv->allocation.y);
        y1 = (int)MIN(iv->allocation.height, bottom - iv->allocation.y);
        if (shown && y1 > y0)
            for (y = y0; y < y1; y += 24)
                for (x = 8; x < iv->allocation.width; x += 24) {
                    GtkTreePath *p = gtk_icon_view_get_path_at_pos(GTK_ICON_VIEW(iv), x, y);
                    if (p) {
                        g_hash_table_add(want, gtk_tree_path_to_string(p));
                        gtk_tree_path_free(p);
                    }
                }
        for (ok = gtk_tree_model_get_iter_first(m, &it); ok;
             ok = gtk_tree_model_iter_next(m, &it)) {
            GtkTreePath *p = gtk_tree_model_get_path(m, &it);
            char *ps = gtk_tree_path_to_string(p);
            gboolean done = FALSE;
            gtk_tree_model_get(m, &it, COL_THUMB_DONE, &done, -1);
            if (g_hash_table_contains(want, ps)) {
                if (!done)
                    g_queue_push_tail(g->thumbs, gtk_tree_row_reference_new(m, p));
            } else if (done) {
                gtk_list_store_set(GTK_LIST_STORE(m), &it, COL_PIX, g->ph,
                                   COL_THUMB_DONE, FALSE, -1);
            }
            g_free(ps);
            gtk_tree_path_free(p);
        }
        g_hash_table_destroy(want);
    }
    if (!g_queue_is_empty(g->thumbs) && !g->thumb_idle)
        g->thumb_idle = g_idle_add(thumb_step, g);
}

static gboolean vis_timeout(gpointer ud)
{
    Gallery *g = ud;
    g->vis_timer = 0;
    update_visible(g);
    return FALSE;
}

static void schedule_visible(Gallery *g)
{
    if (g->vis_timer)
        g_source_remove(g->vis_timer);
    g->vis_timer = g_timeout_add(120, vis_timeout, g);
}

static void on_scrolled(GtkAdjustment *a, gpointer ud)
{
    (void)a;
    schedule_visible(ud);
}

static void on_switch_page(GtkNotebook *nb, gpointer page, guint n, gpointer ud)
{
    (void)nb; (void)page; (void)n;
    schedule_visible(ud);
}

static char *size_text(goffset s)
{
    return g_format_size((guint64)s);
}

static void fill(Gallery *g)
{
    GList *items = NULL, *l;
    GDir *d = g_dir_open(g->dir, 0, NULL);
    const char *f;
    int counts[N_CATS] = { 0 }, cat;
    GtkWidget *boxes[N_CATS];
    GtkListStore *cur[N_CATS] = { NULL };
    int cur_month[N_CATS];
    char *tl;

    /* vaciar */
    if (g->thumb_idle) {
        g_source_remove(g->thumb_idle);
        g->thumb_idle = 0;
    }
    while (!g_queue_is_empty(g->thumbs))
        gtk_tree_row_reference_free(g_queue_pop_head(g->thumbs));
    g_list_free(g->views);
    g->views = NULL;

    while (d && (f = g_dir_read_name(d))) {
        Item *it;
        if (f[0] == '.' || g_str_has_suffix(f, ".part"))
            continue;
        if ((it = item_new(g->dir, f)))
            items = g_list_prepend(items, it);
    }
    if (d)
        g_dir_close(d);
    items = g_list_sort(items, item_cmp);

    for (cat = 0; cat < N_CATS; cat++) {
        GtkWidget *sw = g->pages[cat], *vp;
        GtkWidget *child = gtk_bin_get_child(GTK_BIN(sw));
        if (child)
            gtk_widget_destroy(child);
        boxes[cat] = gtk_vbox_new(FALSE, 4);
        gtk_container_set_border_width(GTK_CONTAINER(boxes[cat]), 6);
        gtk_scrolled_window_add_with_viewport(GTK_SCROLLED_WINDOW(sw), boxes[cat]);
        vp = gtk_bin_get_child(GTK_BIN(sw));
        gtk_viewport_set_shadow_type(GTK_VIEWPORT(vp), GTK_SHADOW_NONE);
        cur_month[cat] = -1;
    }

    for (l = items; l; l = l->next) {
        Item *it = l->data;
        GDateTime *dt = g_date_time_new_from_unix_local(it->ts);
        int month = g_date_time_get_year(dt) * 12 + g_date_time_get_month(dt);
        GtkTreeIter ti;
        char *date = g_date_time_format(dt, "%x"), *sz = size_text(it->size);
        char *tip, *text;
        GdkPixbuf *pb;
        cat = it->cat;
        counts[cat]++;
        if (month != cur_month[cat]) {
            char *mt = month_title(it->ts), *mk = g_markup_printf_escaped("<b>%s</b>", mt);
            GtkWidget *hl = gtk_label_new(NULL);
            gtk_label_set_markup(GTK_LABEL(hl), mk);
            gtk_misc_set_alignment(GTK_MISC(hl), 0, 0.5);
            gtk_misc_set_padding(GTK_MISC(hl), 4, 4);
            gtk_box_pack_start(GTK_BOX(boxes[cat]), hl, FALSE, FALSE, 0);
            cur[cat] = gtk_list_store_new(N_COLS, GDK_TYPE_PIXBUF, G_TYPE_STRING,
                                          G_TYPE_STRING, G_TYPE_STRING, G_TYPE_BOOLEAN);
            gtk_box_pack_start(GTK_BOX(boxes[cat]), new_view(g, cur[cat], cat),
                               FALSE, FALSE, 0);
            g_object_unref(cur[cat]);
            cur_month[cat] = month;
            g_free(mt);
            g_free(mk);
        }
        tip = g_markup_printf_escaped("<b>%s</b>\n%s · %s", it->name, date, sz);
        text = g_markup_printf_escaped("%s\n<span size=\"small\" foreground=\"#777777\">%s · %s</span>",
                                       it->name, date, sz);
        pb = cat == CAT_IMAGE ? (g->ph ? g_object_ref(g->ph) : NULL) : file_icon(it->path, cat);
        gtk_list_store_append(cur[cat], &ti);
        gtk_list_store_set(cur[cat], &ti, COL_PIX, pb, COL_TEXT, text, COL_PATH, it->path,
                           COL_TIP, tip, COL_THUMB_DONE, FALSE, -1);
        if (pb)
            g_object_unref(pb);
        g_free(tip);
        g_free(text);
        g_free(date);
        g_free(sz);
        g_date_time_unref(dt);
    }
    g_list_free_full(items, item_free);

    for (cat = 0; cat < N_CATS; cat++) {
        static const char *names[N_CATS] = { N_("Images"), N_("Audios"), N_("PDF"),
                                             N_("Other") };
        char *t = counts[cat] ? g_strdup_printf("%s (%d)", _(names[cat]), counts[cat])
                              : g_strdup(_(names[cat]));
        gtk_label_set_text(GTK_LABEL(g->tabs[cat]), t);
        g_free(t);
        if (!counts[cat])
            gtk_box_pack_start(GTK_BOX(boxes[cat]), empty_label(cat), TRUE, TRUE, 30);
        gtk_widget_show_all(g->pages[cat]);
    }
    tl = g_markup_printf_escaped("<span size=\"small\" foreground=\"#777777\">%s</span>", g->dir);
    gtk_label_set_markup(GTK_LABEL(g->info), tl);
    g_free(tl);
    schedule_visible(g);
}

static gboolean mon_refill(gpointer ud)
{
    Gallery *g = ud;
    g->mon_timer = 0;
    fill(g);
    return FALSE;
}

static void on_dir_changed(GFileMonitor *m, GFile *f, GFile *o, GFileMonitorEvent ev,
                           gpointer ud)
{
    Gallery *g = ud;
    char *name = g_file_get_basename(f);
    (void)m; (void)o;
    if (name && name[0] != '.' && !g_str_has_suffix(name, ".part") &&
        (ev == G_FILE_MONITOR_EVENT_CREATED || ev == G_FILE_MONITOR_EVENT_DELETED ||
         ev == G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT || ev == G_FILE_MONITOR_EVENT_MOVED)) {
        if (g->mon_timer)
            g_source_remove(g->mon_timer);
        g->mon_timer = g_timeout_add(700, mon_refill, g);
    }
    g_free(name);
}

static void gallery_free(Gallery *g)
{
    if (g->vis_timer)
        g_source_remove(g->vis_timer);
    if (g->ph)
        g_object_unref(g->ph);
    if (g->mon_timer)
        g_source_remove(g->mon_timer);
    if (g->mon) {
        g_file_monitor_cancel(g->mon);
        g_object_unref(g->mon);
    }
    if (g->thumb_idle)
        g_source_remove(g->thumb_idle);
    while (!g_queue_is_empty(g->thumbs))
        gtk_tree_row_reference_free(g_queue_pop_head(g->thumbs));
    g_queue_free(g->thumbs);
    g_list_free(g->views);
    g_free(g->peer);
    g_free(g->dir);
    g_free(g);
}

static void on_destroy(GtkWidget *w, gpointer ud)
{
    Gallery *g = ud;
    /* que el desarmado de la ventana no vuelva a llamarnos */
    g_signal_handlers_disconnect_by_data(gtk_scrolled_window_get_vadjustment(
        GTK_SCROLLED_WINDOW(g->pages[CAT_IMAGE])), g);
    g_signal_handlers_disconnect_by_data(g->nb, g);
    if (g->mon)
        g_signal_handlers_disconnect_by_data(g->mon, g);
    int width, height;
    gtk_window_get_size(GTK_WINDOW(w), &width, &height);
    store_set_int("gallery_w", width);
    store_set_int("gallery_h", height);
    g_hash_table_remove(open_galleries, g->peer);
    gallery_free(g);
    app_trim_memory();
}

static void on_folder(GtkButton *b, gpointer ud)
{
    Gallery *g = ud;
    (void)b;
    files_open_folder(g->dir);
}

static void on_refresh(GtkButton *b, gpointer ud)
{
    (void)b;
    fill(ud);
}

static gboolean on_key(GtkWidget *w, GdkEventKey *ev, gpointer ud)
{
    if (ev->keyval == GDK_Escape) {
        gtk_widget_destroy(w);
        return TRUE;
    }
    if (ev->keyval == GDK_F5) {
        fill(ud);
        return TRUE;
    }
    return FALSE;
}

void gallery_show(const char *peer)
{
    Gallery *g;
    GtkWidget *vb, *bottom, *btn;
    char *title;
    int cat;

    if (!open_galleries)
        open_galleries = g_hash_table_new(g_str_hash, g_str_equal);
    g = g_hash_table_lookup(open_galleries, peer);
    if (g) {
        fill(g);
        gtk_window_present(GTK_WINDOW(g->win));
        return;
    }
    g = g_new0(Gallery, 1);
    g->peer = g_strdup(peer);
    g->dir = files_chat_dir(peer);
    g->thumbs = g_queue_new();
    {
        static const char *names[] = { "image-x-generic", "gtk-file", NULL };
        g->ph = themed(names, ICON);
    }
    g_hash_table_insert(open_galleries, g->peer, g);

    g->win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    title = g_strdup_printf(_("Files from %s"), groups_has(peer) && groups_name(peer)
                                                ? groups_name(peer)
                                                : buddy_display_name(peer));
    gtk_window_set_title(GTK_WINDOW(g->win), title);
    g_free(title);
    gtk_window_set_role(GTK_WINDOW(g->win), "gallery");
    gtk_window_set_transient_for(GTK_WINDOW(g->win), GTK_WINDOW(buddy_window()));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(g->win), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(g->win), store_get_int("gallery_w", 700),
                                store_get_int("gallery_h", 520));
    g_signal_connect(g->win, "destroy", G_CALLBACK(on_destroy), g);
    g_signal_connect(g->win, "key-press-event", G_CALLBACK(on_key), g);

    vb = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 8);
    gtk_container_add(GTK_CONTAINER(g->win), vb);
    g->nb = gtk_notebook_new();
    for (cat = 0; cat < N_CATS; cat++) {
        g->pages[cat] = gtk_scrolled_window_new(NULL, NULL);
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(g->pages[cat]),
                                       GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
            g->tabs[cat] = gtk_label_new(NULL);
        if (cat == CAT_IMAGE) {
            GtkAdjustment *adj = gtk_scrolled_window_get_vadjustment(
                GTK_SCROLLED_WINDOW(g->pages[cat]));
            g_signal_connect(adj, "value-changed", G_CALLBACK(on_scrolled), g);
            g_signal_connect(adj, "changed", G_CALLBACK(on_scrolled), g);
        }
        gtk_notebook_append_page(GTK_NOTEBOOK(g->nb), g->pages[cat], g->tabs[cat]);
    }
    g_signal_connect(g->nb, "switch-page", G_CALLBACK(on_switch_page), g);
    gtk_box_pack_start(GTK_BOX(vb), g->nb, TRUE, TRUE, 0);

    bottom = gtk_hbox_new(FALSE, 6);
    g->info = gtk_label_new(NULL);
    gtk_misc_set_alignment(GTK_MISC(g->info), 0, 0.5);
    gtk_label_set_ellipsize(GTK_LABEL(g->info), PANGO_ELLIPSIZE_START);
    gtk_label_set_selectable(GTK_LABEL(g->info), TRUE);
    gtk_box_pack_start(GTK_BOX(bottom), g->info, TRUE, TRUE, 0);
    btn = gtk_button_new_from_stock(GTK_STOCK_REFRESH);
    g_signal_connect(btn, "clicked", G_CALLBACK(on_refresh), g);
    gtk_box_pack_start(GTK_BOX(bottom), btn, FALSE, FALSE, 0);
    btn = gtk_button_new_with_mnemonic(_("Open _Folder"));
    gtk_button_set_image(GTK_BUTTON(btn),
                         gtk_image_new_from_stock(GTK_STOCK_DIRECTORY, GTK_ICON_SIZE_BUTTON));
    g_signal_connect(btn, "clicked", G_CALLBACK(on_folder), g);
    gtk_box_pack_start(GTK_BOX(bottom), btn, FALSE, FALSE, 0);
    btn = gtk_button_new_from_stock(GTK_STOCK_CLOSE);
    g_signal_connect_swapped(btn, "clicked", G_CALLBACK(gtk_widget_destroy), g->win);
    gtk_box_pack_start(GTK_BOX(bottom), btn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), bottom, FALSE, FALSE, 0);

    fill(g);
    gtk_widget_show_all(g->win);
    {
        GFile *d = g_file_new_for_path(g->dir);
        g_mkdir_with_parents(g->dir, 0700);
        g->mon = g_file_monitor_directory(d, G_FILE_MONITOR_NONE, NULL, NULL);
        if (g->mon)
            g_signal_connect(g->mon, "changed", G_CALLBACK(on_dir_changed), g);
        g_object_unref(d);
    }
}
