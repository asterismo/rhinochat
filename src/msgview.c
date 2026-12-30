/*
 * RhinoChat - msgview.c: mensajes en globos sobre un fondo configurable.
 *
 * Cada mensaje es una fila (GtkHBox) con el avatar y un "globo": un
 * GtkAlignment sin ventana propia cuyo fondo redondeado pintamos con cairo
 * en su expose-event, antes de que GTK dibuje las etiquetas de adentro.
 * El fondo de la conversación se pinta en la ventana del GtkViewport y
 * queda fijo al desplazarse (como en Delta Chat o Conversations).
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include <math.h>
#include "msgview.h"
#include "media.h"
#include "avatar.h"
#include "store.h"
#include "i18n.h"
#include "emoji.h"
#include "search.h"

#define AVATAR_SIZE 32
#define DEFAULT_ROWS 300
#define GROUP_SECS 300

struct _MsgView {
    GtkWidget *sw, *vp, *box;
    MsgAvatarFn avatar_fn;
    gpointer avatar_ud;
    MsgMenuFn menu_fn;       /* agrega acciones al menú de un globo */
    gpointer menu_ud;
    char *last_key;
    gint64 last_ts;
    int last_day;
    gboolean last_out;
    gboolean stick;          /* seguir el final al llegar mensajes */
    int width;
    /* fondo */
    int bg_mode;             /* 0 por defecto, 1 color, 2 imagen */
    gboolean bg_tile;
    double bg_r, bg_g, bg_b;
    GdkPixbuf *bg_src, *bg_scaled;
    int bg_w, bg_h;
    double out_r, out_g, out_b;
    gboolean show_avatars;
    gboolean pastel;         /* globos ajenos en pastel por persona */
    gboolean dark;           /* globos oscuros (tema oscuro o elegido) */
    gboolean restyle;        /* cambió claro/oscuro: hay que recargar */
    gboolean group;          /* chat de grupo: fondo más clarito */
    int box_w, box_h;
    GHashTable *refs;        /* ref -> fila (no propia) */
    char *hl;                /* palabras buscadas a resaltar, o NULL */
    int max_rows;            /* globos que se guardan (preferencia msg_rows) */
    gboolean asleep;         /* vista liberada: no se agrega nada */
    GtkWidget *mark;         /* fila del resultado de la búsqueda */
    guint mark_idle;
    /* mensajes anteriores: al llegar arriba se avisa; al recargar se
       conserva lo que se veía (distancia al final) */
    MsgTopFn top_fn;
    gpointer top_ud;
    guint top_idle;
    double keep_bottom;      /* < 0: no */
    guint keep_id;
};

/* ------------------------------------------------------------------ */

static void parse_color(const char *s, const char *def, double *r, double *g,
                        double *b)
{
    GdkColor c;
    if (!s || !gdk_color_parse(s, &c))
        gdk_color_parse(def, &c);
    *r = c.red / 65535.0;
    *g = c.green / 65535.0;
    *b = c.blue / 65535.0;
}

/* ---- claro / oscuro ---- */

static double luminance(double r, double g, double b)
{
    return 0.2126 * r + 0.7152 * g + 0.0722 * b;
}

/* ¿el tema GTK es oscuro? (texto claro sobre fondo oscuro) */
gboolean msgview_theme_is_dark(void)
{
    GtkStyle *st = gtk_rc_get_style_by_paths(gtk_settings_get_default(),
                                             NULL, NULL, GTK_TYPE_LABEL);
    GdkColor fg;
    if (!st)
        st = gtk_widget_get_default_style();
    fg = st->fg[GTK_STATE_NORMAL];
    return luminance(fg.red / 65535.0, fg.green / 65535.0, fg.blue / 65535.0) > 0.5;
}

/* color del texto dentro de los globos: se elige según lo claro u oscuro
   del globo, no del tema (con un tema oscuro el texto blanco no se leía
   sobre los globos pastel) */
static void ink_init(void)
{
    static gboolean done;
    if (done)
        return;
    done = TRUE;
    gtk_rc_parse_string(
        "style \"rhino-ink-dark\" {\n"
        "  fg[NORMAL] = \"#1e1e1e\"\n  fg[ACTIVE] = \"#1e1e1e\"\n"
        "  fg[PRELIGHT] = \"#1e1e1e\"\n  text[NORMAL] = \"#1e1e1e\"\n"
        "  GtkWidget::link-color = \"#1f5fb4\"\n"
        "  GtkWidget::visited-link-color = \"#6a3fa8\"\n}\n"
        "style \"rhino-ink-light\" {\n"
        "  fg[NORMAL] = \"#f0f0f0\"\n  fg[ACTIVE] = \"#f0f0f0\"\n"
        "  fg[PRELIGHT] = \"#f0f0f0\"\n  text[NORMAL] = \"#f0f0f0\"\n"
        "  GtkWidget::link-color = \"#8cc4ff\"\n"
        "  GtkWidget::visited-link-color = \"#c9a8ff\"\n}\n"
        "widget \"*.rhino-ink-dark*\" style \"rhino-ink-dark\"\n"
        "widget \"*.rhino-ink-light*\" style \"rhino-ink-light\"\n");
}

static void set_ink(GtkWidget *b, double r, double g, double bl, double alpha,
                    MsgView *mv)
{
    /* con transparencia se ve el fondo del chat: se mezcla con él */
    double L = luminance(r, g, bl) * alpha +
               luminance(mv->bg_r, mv->bg_g, mv->bg_b) * (1 - alpha);
    const char *want = L > 0.5 ? "rhino-ink-dark" : "rhino-ink-light";
    if (g_strcmp0(gtk_widget_get_name(b), want)) {
        gtk_widget_set_name(b, want);
        /* el nombre sólo cambia el estilo del globo: las etiquetas de
           adentro lo toman recién al recalcular */
        gtk_widget_reset_rc_styles(b);
    }
}

static void rounded(cairo_t *cr, double x, double y, double w, double h,
                    double r)
{
    r = MIN(r, MIN(w, h) / 2);
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r, r, -G_PI / 2, 0);
    cairo_arc(cr, x + w - r, y + h - r, r, 0, G_PI / 2);
    cairo_arc(cr, x + r, y + h - r, r, G_PI / 2, G_PI);
    cairo_arc(cr, x + r, y + r, r, G_PI, 3 * G_PI / 2);
    cairo_close_path(cr);
}

/* globo: data "kind" = 0 entrante, 1 saliente, 2 aviso centrado, 3 error */
static gboolean bubble_expose(GtkWidget *w, GdkEventExpose *ev, MsgView *mv)
{
    int kind = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "kind"));
    GtkAllocation a;
    cairo_t *cr = gdk_cairo_create(gtk_widget_get_window(w));
    gtk_widget_get_allocation(w, &a);
    gdk_cairo_region(cr, ev->region);
    cairo_clip(cr);

    /* sombra suave */
    rounded(cr, a.x + 0.5, a.y + 1.5, a.width - 1, a.height - 1, 10);
    cairo_set_source_rgba(cr, 0, 0, 0, 0.10);
    cairo_fill(cr);

    rounded(cr, a.x + 0.5, a.y + 0.5, a.width - 1, a.height - 1,
            kind >= 2 ? 9 : 10);
    {
        double r = 1, g = 1, bl = 1, al = 1;
        switch (kind) {
        case 0: {
            double *c = g_object_get_data(G_OBJECT(w), "rgb");
            if (mv->pastel && c) {
                r = c[0]; g = c[1]; bl = c[2];
            } else if (mv->dark)
                r = g = bl = 0.24;
            break;
        }
        case 1:
            r = mv->out_r; g = mv->out_g; bl = mv->out_b;
            break;
        case 2:
            if (mv->dark) { r = g = bl = 0.13; al = 0.80; }
            else al = 0.80;
            break;
        case 3:
            if (mv->dark) { r = 0.36; g = 0.12; bl = 0.12; al = 0.92; }
            else { r = 1; g = 0.92; bl = 0.92; al = 0.95; }
            break;
        }
        cairo_set_source_rgba(cr, r, g, bl, al);
        set_ink(w, r, g, bl, al, mv);
    }
    cairo_fill(cr);
    cairo_destroy(cr);
    return FALSE; /* después GTK dibuja las etiquetas */
}

/* fondo fijo pintado en la ventana interna del viewport */
static gboolean vp_expose(GtkWidget *vp, GdkEventExpose *ev, MsgView *mv)
{
    GdkWindow *bin = gtk_viewport_get_bin_window(GTK_VIEWPORT(vp));
    GtkAdjustment *va;
    double off;
    cairo_t *cr;
    if (ev->window != bin)
        return FALSE;
    va = gtk_viewport_get_vadjustment(GTK_VIEWPORT(vp));
    off = gtk_adjustment_get_value(va);
    cr = gdk_cairo_create(bin);
    gdk_cairo_region(cr, ev->region);
    cairo_clip(cr);
    if (mv->bg_mode == 0) {
        /* el mismo fondo del tema que el resto de la ventana, apenas más
           gris para que los globos se despeguen */
        GdkColor c = gtk_widget_get_style(vp)->bg[GTK_STATE_NORMAL];
        double gr = (c.red + c.green + c.blue) / 3.0 / 65535.0;
        double k = mv->group ? 1.0 : 0.95;
        mv->bg_r = (c.red / 65535.0 * 0.7 + gr * 0.3) * k;
        mv->bg_g = (c.green / 65535.0 * 0.7 + gr * 0.3) * k;
        mv->bg_b = (c.blue / 65535.0 * 0.7 + gr * 0.3) * k;
        if (mv->group) {
            /* en los grupos, a mitad de camino hacia el blanco */
            /* con tema oscuro, apenas más claro */
            double mix = mv->dark ? 0.07 : 0.55;
            mv->bg_r += (1.0 - mv->bg_r) * mix;
            mv->bg_g += (1.0 - mv->bg_g) * mix;
            mv->bg_b += (1.0 - mv->bg_b) * mix;
        }
    }
    cairo_set_source_rgb(cr, mv->bg_r, mv->bg_g, mv->bg_b);
    cairo_paint(cr);
    if (mv->bg_mode == 2 && mv->bg_scaled) {
        if (mv->bg_tile) {
            cairo_pattern_t *p;
            gdk_cairo_set_source_pixbuf(cr, mv->bg_scaled, 0, 0);
            p = cairo_get_source(cr);
            cairo_pattern_set_extend(p, CAIRO_EXTEND_REPEAT);
            {
                cairo_matrix_t m;
                cairo_matrix_init_translate(&m, 0, -off);
                cairo_pattern_set_matrix(p, &m);
            }
        } else {
            gdk_cairo_set_source_pixbuf(cr, mv->bg_scaled, 0, off);
        }
        cairo_paint(cr);
    }
    cairo_destroy(cr);
    gtk_container_propagate_expose(GTK_CONTAINER(vp),
                                   gtk_bin_get_child(GTK_BIN(vp)), ev);
    return TRUE;
}

/* Sin fondo propio en la ventana interna del viewport: si no, el servidor X
   la "limpia" con el gris del tema al redimensionar o desplazar, antes de
   que pintemos, y quedaban rayitas claras en los bordes de los globos.
   GTK vuelve a ponerle fondo cuando cambia el estilo, así que se repite. */
static void vp_no_background(GtkWidget *vp, gpointer ud)
{
    GdkWindow *bin = gtk_viewport_get_bin_window(GTK_VIEWPORT(vp));
    GdkWindow *view = gtk_widget_get_window(vp);
    (void)ud;
    if (bin)
        gdk_window_set_back_pixmap(bin, NULL, FALSE);
    if (view)
        gdk_window_set_back_pixmap(view, NULL, FALSE);
    gtk_widget_queue_draw(vp);
}

static void vp_style_set(GtkWidget *vp, GtkStyle *prev, gpointer ud)
{
    (void)prev;
    if (gtk_widget_get_realized(vp))
        vp_no_background(vp, ud);
}

/* escala la imagen para cubrir el área visible ("cover") */
static void rescale_bg(MsgView *mv)
{
    GtkAllocation a;
    int w, h, sw, sh;
    double s;
    if (mv->bg_scaled) {
        g_object_unref(mv->bg_scaled);
        mv->bg_scaled = NULL;
    }
    if (mv->bg_mode != 2 || !mv->bg_src)
        return;
    if (mv->bg_tile) {
        mv->bg_scaled = g_object_ref(mv->bg_src);
        return;
    }
    gtk_widget_get_allocation(mv->vp, &a);
    w = MAX(a.width, 1);
    h = MAX(a.height, 1);
    sw = gdk_pixbuf_get_width(mv->bg_src);
    sh = gdk_pixbuf_get_height(mv->bg_src);
    s = MAX((double)w / sw, (double)h / sh);
    {
        GdkPixbuf *big = gdk_pixbuf_scale_simple(mv->bg_src,
            MAX(1, (int)ceil(sw * s)), MAX(1, (int)ceil(sh * s)),
            GDK_INTERP_BILINEAR);
        int bw = gdk_pixbuf_get_width(big), bh = gdk_pixbuf_get_height(big);
        mv->bg_scaled = gdk_pixbuf_new_subpixbuf(big, (bw - w) / 2,
                                                 (bh - h) / 2, w, h);
        g_object_unref(big);
    }
    mv->bg_w = w;
    mv->bg_h = h;
}

/* ------------------------------------------------------------------ */
/* ancho de los globos                                                 */

static int max_bubble_width(MsgView *mv)
{
    int avail = mv->width - AVATAR_SIZE - 60;
    return MAX(140, (int)(avail * 0.80));
}

static void fit_label(MsgView *mv, GtkWidget *label)
{
    int natw = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(label), "natw"));
    gtk_widget_set_size_request(label, MIN(natw + 2, max_bubble_width(mv)), -1);
}

/* Cuando se agrega un mensaje, GTK2 primero dibuja el globo con un tamaño
   provisorio y, al acomodarse, sólo repinta las etiquetas: el fondo
   redondeado quedaba sin dibujar hasta que la ventana se repintaba entera.
   Al cambiar el tamaño del contenido repintamos toda el área visible. */
static void on_box_size(GtkWidget *w, GtkAllocation *a, MsgView *mv)
{
    (void)w;
    if (a->height != mv->box_h || a->width != mv->box_w) {
        mv->box_h = a->height;
        mv->box_w = a->width;
        gtk_widget_queue_draw(mv->vp);
    }
}

static void on_vp_size(GtkWidget *w, GtkAllocation *a, MsgView *mv)
{
    GList *rows, *l;
    (void)w;
    if (a->width != mv->width) {
        mv->width = a->width;
        rows = gtk_container_get_children(GTK_CONTAINER(mv->box));
        for (l = rows; l; l = l->next) {
            GtkWidget *lbl = g_object_get_data(G_OBJECT(l->data), "body");
            if (lbl)
                fit_label(mv, lbl);
        }
        g_list_free(rows);
    }
    if (mv->bg_mode == 2 && !mv->bg_tile &&
        (a->width != mv->bg_w || a->height != mv->bg_h)) {
        rescale_bg(mv);
        gtk_widget_queue_draw(mv->vp);
    }
}

/* ------------------------------------------------------------------ */
/* desplazamiento: quedarse abajo si el usuario estaba abajo           */

static void on_adj_changed(GtkAdjustment *a, MsgView *mv)
{
    if (mv->keep_bottom >= 0) {
        double v = gtk_adjustment_get_upper(a) - mv->keep_bottom;
        gtk_adjustment_set_value(a, MAX(v, gtk_adjustment_get_lower(a)));
        return;
    }
    if (mv->stick)
        gtk_adjustment_set_value(a, gtk_adjustment_get_upper(a) -
                                    gtk_adjustment_get_page_size(a));
}

static gboolean top_idle(gpointer ud)
{
    MsgView *mv = ud;
    mv->top_idle = 0;
    if (mv->top_fn)
        mv->top_fn(mv, mv->top_ud);
    return FALSE;
}

static void on_adj_value(GtkAdjustment *a, MsgView *mv)
{
    /* llegó arriba de todo (y hay algo para desplazar) */
    if (mv->top_fn && !mv->top_idle && mv->keep_bottom < 0 && !mv->asleep &&
        gtk_adjustment_get_value(a) <= gtk_adjustment_get_lower(a) + 1 &&
        gtk_adjustment_get_upper(a) > gtk_adjustment_get_page_size(a) + 8)
        mv->top_idle = g_idle_add(top_idle, mv);
    mv->stick = gtk_adjustment_get_value(a) + gtk_adjustment_get_page_size(a)
                >= gtk_adjustment_get_upper(a) - 24;
    /* Repintamos todo al desplazarse: con la copia de píxeles que hace
       GTK al hacer scroll quedaban restos en las esquinas de los globos
       (y el fondo de imagen es fijo, así que también lo necesita) */
    gtk_widget_queue_draw(mv->vp);
}

void msgview_set_highlight(MsgView *mv, const char *query)
{
    g_free(mv->hl);
    mv->hl = query && *query ? g_strdup(query) : NULL;
}

/* centrar la fila marcada, cuando GTK ya la ubicó */
static gboolean mark_idle(gpointer ud)
{
    MsgView *mv = ud;
    GtkAdjustment *a = gtk_viewport_get_vadjustment(GTK_VIEWPORT(mv->vp));
    double page = gtk_adjustment_get_page_size(a), v;
    mv->mark_idle = 0;
    if (!mv->mark || mv->mark->allocation.y < 0)
        return FALSE;
    v = mv->mark->allocation.y - (page - mv->mark->allocation.height) / 2;
    v = CLAMP(v, 0, MAX(0, gtk_adjustment_get_upper(a) - page));
    mv->stick = FALSE;
    gtk_adjustment_set_value(a, v);
    return FALSE;
}

void msgview_scroll_to_mark(MsgView *mv)
{
    mv->stick = FALSE;
    if (mv->mark_idle)
        g_source_remove(mv->mark_idle);
    /* después de que GTK reparta los tamaños */
    mv->mark_idle = g_idle_add_full(G_PRIORITY_LOW, mark_idle, mv, NULL);
}

void msgview_scroll_end(MsgView *mv)
{
    GtkAdjustment *a = gtk_viewport_get_vadjustment(GTK_VIEWPORT(mv->vp));
    mv->stick = TRUE;
    on_adj_changed(a, mv);
}

/* ------------------------------------------------------------------ */
/* enlaces                                                             */

gboolean msgview_on_link(GtkLabel *l, const char *uri, gpointer ud)
{
    const char *browser = g_getenv("BROWSER");
    char *argv[] = { (char *)(browser && *browser ? browser : "xdg-open"),
                     (char *)uri, NULL };
    (void)l; (void)ud;
    g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL,
                  NULL);
    return TRUE;
}

char *msgview_linkify(const char *text)
{
    GString *s = g_string_new(NULL);
    const char *p = text;
    while (*p) {
        const char *u = strstr(p, "http://"), *u2 = strstr(p, "https://"), *e;
        char *chunk, *esc;
        if (!u || (u2 && u2 < u))
            u = u2;
        if (!u) {
            esc = g_markup_escape_text(p, -1);
            g_string_append(s, esc);
            g_free(esc);
            break;
        }
        esc = g_markup_escape_text(p, u - p);
        g_string_append(s, esc);
        g_free(esc);
        for (e = u; *e && !g_ascii_isspace(*e) && *e != '<' && *e != '>' &&
                    *e != '"'; e++)
            ;
        while (e > u && strchr(".,;:!?)]'", e[-1]))
            e--;
        chunk = g_strndup(u, e - u);
        esc = g_markup_escape_text(chunk, -1);
        g_string_append_printf(s, "<a href=\"%s\">%s</a>", esc, esc);
        g_free(esc);
        g_free(chunk);
        p = e;
    }
    return g_string_free(s, FALSE);
}

/* ------------------------------------------------------------------ */
/* filas                                                               */

static void trim_rows(MsgView *mv)
{
    GList *rows = gtk_container_get_children(GTK_CONTAINER(mv->box));
    int n = g_list_length(rows);
    GList *l = rows;
    while (n-- > mv->max_rows && l) {
        gtk_widget_destroy(l->data);
        l = l->next;
    }
    g_list_free(rows);
}

static GtkWidget *append_row(MsgView *mv, GtkWidget *row, int top)
{
    GtkWidget *al = gtk_alignment_new(0, 0, 1, 1);
    gtk_alignment_set_padding(GTK_ALIGNMENT(al), top, 0, 10, 10);
    gtk_container_add(GTK_CONTAINER(al), row);
    /* los datos de la fila viven en el contenedor exterior */
    g_object_set_data(G_OBJECT(al), "body", g_object_get_data(G_OBJECT(row), "body"));
    g_object_set_data(G_OBJECT(al), "aimg", g_object_get_data(G_OBJECT(row), "aimg"));
    gtk_widget_show_all(al);
    gtk_box_pack_start(GTK_BOX(mv->box), al, FALSE, FALSE, 0);
    trim_rows(mv);
    return al;
}

/* si un globo cambia de tamaño (corrección, tick de leído) GTK sólo
   repinta las etiquetas y queda el borde viejo: repintamos la vista */
static void on_bubble_size(GtkWidget *w, GtkAllocation *a, MsgView *mv)
{
    int old = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "w"));
    if (old && old != a->width)
        gtk_widget_queue_draw(mv->vp);
    g_object_set_data(G_OBJECT(w), "w", GINT_TO_POINTER(a->width));
}

static GtkWidget *bubble_new(MsgView *mv, int kind)
{
    GtkWidget *b = gtk_alignment_new(0, 0, 1, 1);
    if (kind >= 2)
        gtk_alignment_set_padding(GTK_ALIGNMENT(b), 3, 3, 10, 10);
    else
        gtk_alignment_set_padding(GTK_ALIGNMENT(b), 6, 5, 10, 10);
    g_object_set_data(G_OBJECT(b), "kind", GINT_TO_POINTER(kind));
    g_signal_connect(b, "expose-event", G_CALLBACK(bubble_expose), mv);
    g_signal_connect(b, "size-allocate", G_CALLBACK(on_bubble_size), mv);
    return b;
}

static void info_row(MsgView *mv, const char *text, MsgInfoKind kind)
{
    GtkWidget *row = gtk_hbox_new(FALSE, 0);
    GtkWidget *b = bubble_new(mv, kind == MSG_ERROR ? 3 : 2);
    GtkWidget *l = gtk_label_new(NULL);
    char *esc = g_markup_escape_text(text, -1);
    char *m = g_strdup_printf("<small><span foreground=\"%s\">%s</span></small>",
                              kind == MSG_ERROR ? (mv->dark ? "#ffb4b4" : "#b00000")
                                                : (mv->dark ? "#c8c8c8" : "#555555"), esc);
    gtk_label_set_markup(GTK_LABEL(l), m);
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_label_set_justify(GTK_LABEL(l), GTK_JUSTIFY_CENTER);
    gtk_container_add(GTK_CONTAINER(b), l);
    gtk_box_pack_start(GTK_BOX(row), gtk_label_new(NULL), TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(row), b, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(row), gtk_label_new(NULL), TRUE, TRUE, 0);
    append_row(mv, row, 8);
    g_free(esc);
    g_free(m);
    g_free(mv->last_key);
    mv->last_key = NULL; /* corta el agrupamiento */
}

void msgview_info(MsgView *mv, const char *text, MsgInfoKind kind)
{
    if (!mv->asleep)
        info_row(mv, text, kind);
}

static gboolean on_avatar_click(GtkWidget *w, GdkEventButton *ev, MsgView *mv)
{
    (void)ev;
    if (mv->avatar_fn)
        mv->avatar_fn(g_object_get_data(G_OBJECT(w), "akey"), mv->avatar_ud);
    return TRUE;
}

/* lugar del avatar al lado del globo (vacío si es un mensaje seguido del
   mismo remitente) */
static GtkWidget *avatar_slot(MsgView *mv, const MsgItem *m, gboolean grouped,
                              GtkWidget *row)
{
    GtkWidget *slot = gtk_vbox_new(FALSE, 0);
    gtk_widget_set_size_request(slot, AVATAR_SIZE, -1);
    if (!grouped) {
        GtkWidget *eb = gtk_event_box_new();
        GdkPixbuf *pb = avatar_get(m->key, m->name, AVATAR_SIZE);
        GtkWidget *img = gtk_image_new_from_pixbuf(pb);
        g_object_unref(pb);
        gtk_event_box_set_visible_window(GTK_EVENT_BOX(eb), FALSE);
        gtk_container_add(GTK_CONTAINER(eb), img);
        g_object_set_data_full(G_OBJECT(eb), "akey", g_strdup(m->key), g_free);
        g_object_set_data_full(G_OBJECT(img), "akey", g_strdup(m->key), g_free);
        g_object_set_data_full(G_OBJECT(img), "aname", g_strdup(m->name), g_free);
        gtk_widget_set_tooltip_text(eb, _("Show information"));
        g_signal_connect(eb, "button-press-event", G_CALLBACK(on_avatar_click), mv);
        gtk_box_pack_start(GTK_BOX(slot), eb, FALSE, FALSE, 0);
        g_object_set_data(G_OBJECT(row), "aimg", img);
    }
    return slot;
}


/* tamaño para mensajes que son sólo emojis (pocos): grandes, como en
   Conversations; 0 = normal */
static int big_emoji_size(GtkWidget *body, const char *text)
{
    const PangoFontDescription *fd = gtk_widget_get_style(body)->font_desc;
    int n = emoji_only_count(text), sz;
    if (n <= 0 || n > 6)
        return 0;
    sz = fd ? pango_font_description_get_size(fd) : 0;
    if (sz <= 0)
        sz = 10 * PANGO_SCALE;
    else if (pango_font_description_get_size_is_absolute(fd))
        sz = sz * 3 / 4;   /* px -> pt, aproximado */
    return n <= 3 ? sz * 3 : sz * 2;
}

/* emojis a color y, si corresponde, tamaño grande */
static char *dress(const char *markup, int big)
{
    char *m = emoji_markup(markup), *r;
    if (!big)
        return m;
    r = g_strdup_printf("<span size=\"%d\">%s</span>", big, m);
    g_free(m);
    return r;
}

/* texto del globo; el ancho natural se mide sobre el texto visible:
   Pango no entiende los <a href> (los interpreta GtkLabel) y daría 0 */
static void set_body(MsgView *mv, GtkWidget *body, const char *text,
                     const char *name)
{
    char *markup, *vis, *full, *vfull, *vesc;
    PangoLayout *lay;
    int natw, h, big = big_emoji_size(body, text);
    if (!strncmp(text, "/me ", 4)) {
        char *esc = g_markup_escape_text(text + 4, -1);
        char *nesc = g_markup_escape_text(name ? name : "", -1);
        markup = g_strdup_printf("<i>* %s %s</i>", nesc, esc);
        vis = g_strdup_printf("* %s %s", name ? name : "", text + 4);
        g_free(esc);
        g_free(nesc);
    } else {
        /* en la búsqueda: palabras resaltadas (y enlaces sin clic) */
        markup = mv->hl ? search_highlight(text, mv->hl) : msgview_linkify(text);
        vis = g_strdup(text);
    }
    full = dress(markup, big);
    gtk_label_set_markup(GTK_LABEL(body), full);
    vesc = g_markup_escape_text(vis, -1);
    vfull = dress(vesc, big);
    lay = gtk_widget_create_pango_layout(body, NULL);
    pango_layout_set_markup(lay, vfull, -1);
    pango_layout_get_pixel_size(lay, &natw, &h);
    g_object_unref(lay);
    g_object_set_data(G_OBJECT(body), "natw", GINT_TO_POINTER(natw));
    fit_label(mv, body);
    g_free(markup);
    g_free(vis);
    g_free(full);
    g_free(vesc);
    g_free(vfull);
}

/* línea chica de abajo: "editado · 16:23 ✓✓" */
static void update_meta(GtkWidget *al)
{
    GtkWidget *tl = g_object_get_data(G_OBJECT(al), "tl");
    const char *tm = g_object_get_data(G_OBJECT(al), "tm");
    gboolean edited = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(al), "edited"));
    int status = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(al), "status"));
    gboolean out = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(al), "out"));
    const char *tick = "";
    char *t;
    if (!tl)
        return;
    if (out && status == 1)
        tick = "  <span foreground=\"#7a8a99\">\342\234\223</span>";
    else if (out && status >= 2)
        tick = "  <span foreground=\"#2f80d0\" weight=\"bold\">\342\234\223\342\234\223</span>";
    t = g_strdup_printf("<span size=\"x-small\" foreground=\"#8a8a8a\">%s%s%s</span>",
                        edited ? _("<i>edited</i> \302\267 ") : "", tm ? tm : "",
                        tick);
    gtk_label_set_markup(GTK_LABEL(tl), t);
    gtk_widget_set_tooltip_text(tl, !out ? NULL : status >= 2 ? _("Read")
                                : status == 1 ? _("Delivered") : _("Sent"));
    g_free(t);
}

static gboolean drop_row_ref(gpointer k, gpointer v, gpointer row)
{
    (void)k;
    return v == row;
}

static void on_row_destroy(GtkWidget *al, MsgView *mv)
{
    if (mv->refs)
        g_hash_table_foreach_remove(mv->refs, drop_row_ref, al);
}

GdkPixbuf *msgview_lock_pixbuf(int size, gboolean closed, double r, double g,
                               double b)
{
    int w = size, h = size + size / 5;
    cairo_surface_t *cs = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    cairo_t *cr = cairo_create(cs);
    double bw = w * 0.84, bh = h * 0.50, bx = (w - bw) / 2, by = h - bh - 0.5;
    double sr = bw * 0.30;      /* radio del arco */
    cairo_set_source_rgb(cr, r, g, b);
    /* arco (abierto: corrido hacia la derecha y más arriba) */
    cairo_set_line_width(cr, MAX(1.2, size / 7.0));
    cairo_new_path(cr);
    if (closed)
        cairo_arc(cr, w / 2.0, by, sr, G_PI, 0);
    else
        cairo_arc(cr, w / 2.0 + sr * 0.9, by - sr * 0.5, sr, G_PI, 0);
    cairo_stroke(cr);
    if (closed) {
        cairo_move_to(cr, w / 2.0 - sr, by);
        cairo_line_to(cr, w / 2.0 - sr, by + 1);
        cairo_move_to(cr, w / 2.0 + sr, by);
        cairo_line_to(cr, w / 2.0 + sr, by + 1);
        cairo_stroke(cr);
    }
    /* cuerpo */
    cairo_rectangle(cr, bx, by, bw, bh);
    cairo_fill(cr);
    cairo_destroy(cr);
    {
        /* ARGB32 premultiplicado -> RGBA de GdkPixbuf */
        int x, y, stride = cairo_image_surface_get_stride(cs);
        unsigned char *src = cairo_image_surface_get_data(cs), *dst;
        GdkPixbuf *out = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, w, h);
        int ds = gdk_pixbuf_get_rowstride(out);
        cairo_surface_flush(cs);
        dst = gdk_pixbuf_get_pixels(out);
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++) {
                guint32 px = *(guint32 *)(src + y * stride + x * 4);
                unsigned a = px >> 24;
                unsigned char *d = dst + y * ds + x * 4;
                d[0] = a ? ((px >> 16) & 0xff) * 255 / a : 0;
                d[1] = a ? ((px >> 8) & 0xff) * 255 / a : 0;
                d[2] = a ? (px & 0xff) * 255 / a : 0;
                d[3] = a;
            }
        cairo_surface_destroy(cs);
        return out;
    }
}

gboolean msgview_correct(MsgView *mv, const char *ref, const char *new_ref,
                         const char *body)
{
    GtkWidget *al = ref ? g_hash_table_lookup(mv->refs, ref) : NULL;
    GtkWidget *lbl;
    if (!al)
        return FALSE;
    lbl = g_object_get_data(G_OBJECT(al), "body");
    if (lbl)
        set_body(mv, lbl, body, g_object_get_data(G_OBJECT(al), "name"));
    g_object_set_data_full(G_OBJECT(al), "text", g_strdup(body), g_free);
    g_object_set_data(G_OBJECT(al), "edited", GINT_TO_POINTER(TRUE));
    update_meta(al);
    /* algunos clientes encadenan: la siguiente corrección apunta a esta */
    if (new_ref && *new_ref)
        g_hash_table_replace(mv->refs, g_strdup(new_ref), al);
    gtk_widget_queue_draw(mv->vp);
    return TRUE;
}

/* reacciones (XEP-0444) bajo el texto del globo; text NULL las quita */
gboolean msgview_set_reactions(MsgView *mv, const char *ref, const char *text,
                               const char *tooltip)
{
    GtkWidget *al = ref ? g_hash_table_lookup(mv->refs, ref) : NULL;
    GtkWidget *vb, *rl;
    if (!al || !(vb = g_object_get_data(G_OBJECT(al), "vb")))
        return FALSE;
    rl = g_object_get_data(G_OBJECT(al), "react");
    if (!text || !*text) {
        if (rl)
            gtk_widget_hide(rl);
        return TRUE;
    }
    if (!rl) {
        rl = gtk_label_new(NULL);
        gtk_misc_set_alignment(GTK_MISC(rl),
            GPOINTER_TO_INT(g_object_get_data(G_OBJECT(al), "out")) ? 1.0 : 0.0, 0.5);
        gtk_box_pack_start(GTK_BOX(vb), rl, FALSE, FALSE, 0);
        g_object_set_data(G_OBJECT(al), "react", rl);
    }
    {
        char *esc = g_markup_escape_text(text, -1);
        char *em = emoji_markup(esc);
        char *mk = g_strdup(em);
        gtk_label_set_markup(GTK_LABEL(rl), mk);
        g_free(mk);
        g_free(em);
        g_free(esc);
    }
    gtk_widget_set_tooltip_text(rl, tooltip);
    gtk_widget_show(rl);
    gtk_widget_queue_resize(mv->vp);
    return TRUE;
}

static void set_row_status(GtkWidget *al, int status)
{
    if (GPOINTER_TO_INT(g_object_get_data(G_OBJECT(al), "out")) &&
        GPOINTER_TO_INT(g_object_get_data(G_OBJECT(al), "status")) < status) {
        g_object_set_data(G_OBJECT(al), "status", GINT_TO_POINTER(status));
        update_meta(al);
    }
}

void msgview_set_status(MsgView *mv, const char *ref, int status,
                        gboolean upto)
{
    GtkWidget *al = ref ? g_hash_table_lookup(mv->refs, ref) : NULL;
    GList *rows, *l;
    if (!al)
        return;
    if (!upto) {
        set_row_status(al, status);
        return;
    }
    rows = gtk_container_get_children(GTK_CONTAINER(mv->box));
    for (l = rows; l; l = l->next) {
        set_row_status(l->data, status);
        if (l->data == al)
            break;
    }
    g_list_free(rows);
}

/* ------------------------------------------------------------------ */
/* menú del globo, borrar y quitar                                     */

static GtkWidget *retracted_label(gboolean own)
{
    GtkWidget *l = gtk_label_new(NULL);
    /* gris que se lee sobre globos claros y oscuros */
    char *m = g_markup_printf_escaped("<i><span foreground=\"#8c8c8c\">%s</span></i>",
                                      own ? _("You deleted this message")
                                          : _("This message was deleted"));
    gtk_label_set_markup(GTK_LABEL(l), m);
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0);
    g_free(m);
    return l;
}

void msgview_fill_menu(MsgView *mv, GtkWidget *content, GtkMenuShell *menu)
{
    GtkWidget *al = content ? g_object_get_data(G_OBJECT(content), "row-al") : NULL;
    if (!mv || !mv->menu_fn || !al ||
        GPOINTER_TO_INT(g_object_get_data(G_OBJECT(al), "retracted")))
        return;
    mv->menu_fn(menu, g_object_get_data(G_OBJECT(al), "ref"),
                GPOINTER_TO_INT(g_object_get_data(G_OBJECT(al), "out")),
                g_object_get_data(G_OBJECT(al), "text"), mv->menu_ud);
}

static void on_body_popup(GtkLabel *l, GtkMenu *menu, gpointer ud)
{
    GList *before = gtk_container_get_children(GTK_CONTAINER(menu));
    guint n = g_list_length(before);
    g_list_free(before);
    msgview_fill_menu(ud, GTK_WIDGET(l), GTK_MENU_SHELL(menu));
    {
        GList *after = gtk_container_get_children(GTK_CONTAINER(menu));
        if (g_list_length(after) > n) {
            /* separador entre "Copiar" y lo nuestro */
            GtkWidget *sep = gtk_separator_menu_item_new();
            gtk_menu_shell_insert(GTK_MENU_SHELL(menu), sep, n);
            gtk_widget_show(sep);
        }
        g_list_free(after);
    }
}

void msgview_set_menu_cb(MsgView *mv, MsgMenuFn fn, gpointer ud)
{
    mv->menu_fn = fn;
    mv->menu_ud = ud;
}

gboolean msgview_retract(MsgView *mv, const char *ref)
{
    GtkWidget *al = ref ? g_hash_table_lookup(mv->refs, ref) : NULL;
    GtkWidget *vb, *content, *l;
    int pos = 0;
    if (!al)
        return FALSE;
    vb = g_object_get_data(G_OBJECT(al), "vb");
    content = g_object_get_data(G_OBJECT(al), "content");
    if (vb && content) {
        GValue v = G_VALUE_INIT;
        g_value_init(&v, G_TYPE_INT);
        gtk_container_child_get_property(GTK_CONTAINER(vb), content, "position", &v);
        pos = g_value_get_int(&v);
        gtk_widget_destroy(content);
    }
    l = retracted_label(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(al), "out")));
    if (vb) {
        gtk_box_pack_start(GTK_BOX(vb), l, FALSE, FALSE, 0);
        gtk_box_reorder_child(GTK_BOX(vb), l, pos);
        gtk_widget_show(l);
    }
    g_object_set_data(G_OBJECT(al), "content", l);
    g_object_set_data(G_OBJECT(al), "body", NULL);
    g_object_set_data(G_OBJECT(al), "retracted", GINT_TO_POINTER(TRUE));
    g_object_set_data_full(G_OBJECT(al), "text", g_strdup(""), g_free);
    gtk_widget_queue_draw(mv->vp);
    return TRUE;
}

gboolean msgview_remove(MsgView *mv, const char *ref)
{
    GtkWidget *al = ref ? g_hash_table_lookup(mv->refs, ref) : NULL;
    if (!al)
        return FALSE;
    gtk_widget_destroy(al);   /* on_row_destroy saca la ref */
    return TRUE;
}

void msgview_sleep(MsgView *mv)
{
    GList *rows = gtk_container_get_children(GTK_CONTAINER(mv->box)), *l;
    for (l = rows; l; l = l->next)
        gtk_widget_destroy(l->data);   /* sus refs se van con on_row_destroy */
    g_list_free(rows);
    g_free(mv->last_key);
    mv->last_key = NULL;
    mv->last_day = -1;
    mv->last_ts = 0;
    mv->asleep = TRUE;
}

gboolean msgview_asleep(MsgView *mv)
{
    return mv->asleep;
}

void msgview_wake(MsgView *mv)
{
    mv->asleep = FALSE;
    mv->stick = TRUE;
}

void msgview_add(MsgView *mv, const MsgItem *m)
{
    GDateTime *dt = g_date_time_new_from_unix_local(m->ts);
    int day = g_date_time_get_year(dt) * 400 + g_date_time_get_day_of_year(dt);
    gboolean grouped;
    GtkWidget *row, *b, *vb, *body, *tl, *al, *content;
    MediaKind kind;
    char *tm;

    if (mv->asleep) {
        g_date_time_unref(dt);
        return;   /* está en el historial: se verá al volver a la pestaña */
    }

    if (day != mv->last_day) {
        GDateTime *now = g_date_time_new_now_local();
        int today = g_date_time_get_year(now) * 400 +
                    g_date_time_get_day_of_year(now);
        char *d = day == today ? g_strdup(_("Today"))
                : day == today - 1 ? g_strdup(_("Yesterday"))
                : g_date_time_format(dt, "%A %d/%m/%Y");
        msgview_info(mv, d, MSG_INFO);
        g_free(d);
        g_date_time_unref(now);
        mv->last_day = day;
    }
    grouped = mv->last_key && !g_strcmp0(mv->last_key, m->key) &&
              mv->last_out == m->outgoing && m->ts - mv->last_ts < GROUP_SECS;

    row = gtk_hbox_new(FALSE, 6);
    b = bubble_new(mv, m->outgoing ? 1 : 0);
    if (!m->outgoing) {
        double *c = g_new(double, 3);
        if (mv->dark)
            avatar_pastel_dark(m->key, &c[0], &c[1], &c[2]);
        else
            avatar_pastel(m->key, &c[0], &c[1], &c[2]);
        g_object_set_data_full(G_OBJECT(b), "rgb", c, g_free);
    }
    vb = gtk_vbox_new(FALSE, 1);
    gtk_container_add(GTK_CONTAINER(b), vb);

    if (!m->outgoing && m->show_name && !grouped) {
        GtkWidget *nl = gtk_label_new(NULL);
        char *col = avatar_color(m->key, mv->dark ? 0.75 : 0.35);
        char *esc = g_markup_escape_text(m->name ? m->name : "", -1);
        char *nm = g_strdup_printf("<small><b><span foreground=\"%s\">%s%s</span></b></small>",
                                   col, esc, m->priv ? _(" (private)") : "");
        gtk_label_set_markup(GTK_LABEL(nl), nm);
        gtk_misc_set_alignment(GTK_MISC(nl), 0, 0.5);
        gtk_box_pack_start(GTK_BOX(vb), nl, FALSE, FALSE, 0);
        g_free(col); g_free(esc); g_free(nm);
    }

    kind = m->retracted ? MEDIA_NONE : media_kind(m->body);
    content = NULL;
    if (m->retracted) {
        content = retracted_label(m->outgoing);
        gtk_box_pack_start(GTK_BOX(vb), content, FALSE, FALSE, 0);
        body = NULL;
    } else if (kind != MEDIA_NONE) {
        /* adjunto: imagen, audio o archivo en lugar del enlace */
        GtkWidget *mw = media_widget(m->body, kind, m->autoload || m->outgoing);
        g_object_set_data(G_OBJECT(mw), "menu-extra", mv);
        gtk_box_pack_start(GTK_BOX(vb), mw, FALSE, FALSE, 2);
        content = mw;
        body = NULL;
    } else {
        body = gtk_label_new(NULL);
        gtk_label_set_line_wrap(GTK_LABEL(body), TRUE);
        gtk_label_set_line_wrap_mode(GTK_LABEL(body), PANGO_WRAP_WORD_CHAR);
        gtk_label_set_selectable(GTK_LABEL(body), TRUE);
        gtk_widget_set_can_focus(body, FALSE);
        gtk_misc_set_alignment(GTK_MISC(body), 0, 0);
        g_signal_connect(body, "activate-link", G_CALLBACK(msgview_on_link), NULL);
        set_body(mv, body, m->body, m->name);
        g_signal_connect(body, "populate-popup", G_CALLBACK(on_body_popup), mv);
        gtk_box_pack_start(GTK_BOX(vb), body, FALSE, FALSE, 0);
        content = body;
    }

    tm = g_date_time_format(dt, "%H:%M");
    tl = gtk_label_new(NULL);
    gtk_misc_set_alignment(GTK_MISC(tl), 1, 0.5);
    if (m->encryption) {
        /* candado: gris = OMEMO; rojo = dispositivo sin confianza o no se
           pudo descifrar */
        GtkWidget *hb = gtk_hbox_new(FALSE, 3), *lk;
        gboolean warn = m->encryption != 1;
        GdkPixbuf *pb = msgview_lock_pixbuf(10, TRUE, warn ? 0.80 : 0.50,
                                            warn ? 0.20 : 0.55, warn ? 0.15 : 0.58);
        lk = gtk_image_new_from_pixbuf(pb);
        g_object_unref(pb);
        gtk_widget_set_tooltip_text(lk, m->encryption == 1
            ? _("Encrypted with OMEMO")
            : m->encryption == 2
            ? _("Encrypted with OMEMO from a device you have not trusted")
            : _("Encrypted with OMEMO, but it could not be read"));
        gtk_box_pack_end(GTK_BOX(hb), tl, FALSE, FALSE, 0);
        gtk_box_pack_end(GTK_BOX(hb), lk, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(vb), hb, FALSE, FALSE, 0);
    } else {
        gtk_box_pack_start(GTK_BOX(vb), tl, FALSE, FALSE, 0);
    }

    if (m->outgoing) {
        /* los propios a la derecha, con nuestro avatar del lado de afuera */
        gtk_box_pack_start(GTK_BOX(row), gtk_label_new(NULL), TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(row), b, FALSE, FALSE, 0);
        if (mv->show_avatars)
            gtk_box_pack_start(GTK_BOX(row), avatar_slot(mv, m, grouped, row),
                               FALSE, FALSE, 0);
    } else {
        if (mv->show_avatars)
            gtk_box_pack_start(GTK_BOX(row), avatar_slot(mv, m, grouped, row),
                               FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(row), b, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(row), gtk_label_new(NULL), TRUE, TRUE, 0);
    }
    g_object_set_data(G_OBJECT(row), "body", body);
    al = append_row(mv, row, grouped ? 2 : 6);
    g_object_set_data(G_OBJECT(al), "tl", tl);
    g_object_set_data_full(G_OBJECT(al), "tm", tm, g_free);
    g_object_set_data_full(G_OBJECT(al), "name", g_strdup(m->name), g_free);
    g_object_set_data(G_OBJECT(al), "out", GINT_TO_POINTER(m->outgoing));
    g_object_set_data(G_OBJECT(al), "status", GINT_TO_POINTER(m->status));
    g_object_set_data(G_OBJECT(al), "edited", GINT_TO_POINTER(m->edited));
    g_object_set_data_full(G_OBJECT(al), "text", g_strdup(m->body), g_free);
    g_object_set_data_full(G_OBJECT(al), "ref", g_strdup(m->ref), g_free);
    g_object_set_data(G_OBJECT(al), "retracted", GINT_TO_POINTER(m->retracted));
    g_object_set_data(G_OBJECT(al), "vb", vb);
    g_object_set_data(G_OBJECT(al), "content", content);
    if (content)
        g_object_set_data(G_OBJECT(content), "row-al", al);
    update_meta(al);
    if (m->mark) {
        if (mv->mark)
            g_object_remove_weak_pointer(G_OBJECT(mv->mark), (gpointer *)&mv->mark);
        mv->mark = al;
        g_object_add_weak_pointer(G_OBJECT(al), (gpointer *)&mv->mark);
    }
    if (m->ref && *m->ref) {
        g_hash_table_replace(mv->refs, g_strdup(m->ref), al);
        g_signal_connect(al, "destroy", G_CALLBACK(on_row_destroy), mv);
    }

    g_free(mv->last_key);
    mv->last_key = g_strdup(m->key);
    mv->last_out = m->outgoing;
    mv->last_ts = m->ts;
    g_date_time_unref(dt);
    if (m->outgoing)
        mv->stick = TRUE;
}

void msgview_load_media(MsgView *mv)
{
    media_load_pending(mv->box);
}

void msgview_avatar_changed(MsgView *mv, const char *key)
{
    GList *rows = gtk_container_get_children(GTK_CONTAINER(mv->box)), *l;
    for (l = rows; l; l = l->next) {
        GtkWidget *img = g_object_get_data(G_OBJECT(l->data), "aimg");
        const char *k = img ? g_object_get_data(G_OBJECT(img), "akey") : NULL;
        if (k && !g_strcmp0(k, key)) {
            GdkPixbuf *pb = avatar_get(k, g_object_get_data(G_OBJECT(img),
                                                            "aname"),
                                       AVATAR_SIZE);
            gtk_image_set_from_pixbuf(GTK_IMAGE(img), pb);
            g_object_unref(pb);
        }
    }
    g_list_free(rows);
}

/* ------------------------------------------------------------------ */

static GdkPixbuf *shared_bg;      /* la imagen de fondo se carga una vez */
static char *shared_bg_path;

void msgview_apply_style(MsgView *mv)
{
    char *col = store_get_str("bg_color");
    char *img = store_get_str("bg_image");
    char *out = store_get_str("bubble_out");
    mv->bg_mode = store_get_int("bg_mode", 0);
    mv->bg_tile = store_get_int("bg_tile", 0);
    mv->show_avatars = store_get_int("show_avatars", 1);
    mv->pastel = store_get_int("pastel", 1);
    ink_init();
    {
        int t = store_get_int("bubble_theme", 0);   /* 0 auto, 1 claro, 2 oscuro */
        gboolean dark = t == 2 || (t == 0 && msgview_theme_is_dark());
        if (dark != mv->dark)
            mv->restyle = TRUE;
        mv->dark = dark;
    }
    mv->max_rows = CLAMP(store_get_int("msg_rows", DEFAULT_ROWS), 50, 2000);
    mv->keep_bottom = -1;
    parse_color(mv->bg_mode == 0 ? NULL : col, MSGVIEW_DEFAULT_BG,
                &mv->bg_r, &mv->bg_g, &mv->bg_b);
    parse_color(out, mv->dark ? MSGVIEW_DEFAULT_OUT_DARK : MSGVIEW_DEFAULT_OUT,
                &mv->out_r, &mv->out_g, &mv->out_b);
    if (mv->bg_src) {
        g_object_unref(mv->bg_src);
        mv->bg_src = NULL;
    }
    if (mv->bg_mode == 2 && img) {
        if (g_strcmp0(img, shared_bg_path)) {
            if (shared_bg)
                g_object_unref(shared_bg);
            /* limitamos el tamaño: la PC puede tener poca memoria */
            shared_bg = gdk_pixbuf_new_from_file_at_scale(img, 1920, 1920,
                                                          TRUE, NULL);
            g_free(shared_bg_path);
            shared_bg_path = g_strdup(img);
        }
        if (shared_bg)
            mv->bg_src = g_object_ref(shared_bg);
    }
    mv->bg_w = mv->bg_h = 0;
    rescale_bg(mv);
    gtk_widget_queue_draw(mv->vp);
    g_free(col);
    g_free(img);
    g_free(out);
}

static void mv_free(gpointer p)
{
    MsgView *mv = p;
    if (mv->mark_idle)
        g_source_remove(mv->mark_idle);
    if (mv->top_idle)
        g_source_remove(mv->top_idle);
    if (mv->keep_id)
        g_source_remove(mv->keep_id);
    if (mv->mark)
        g_object_remove_weak_pointer(G_OBJECT(mv->mark), (gpointer *)&mv->mark);
    g_free(mv->hl);
    g_free(mv->last_key);
    if (mv->refs)
        g_hash_table_destroy(mv->refs);
    mv->refs = NULL;
    if (mv->bg_src)
        g_object_unref(mv->bg_src);
    if (mv->bg_scaled)
        g_object_unref(mv->bg_scaled);
    g_free(mv);
}

MsgView *msgview_new(void)
{
    MsgView *mv = g_new0(MsgView, 1);
    GtkAdjustment *va;
    mv->last_day = -1;
    mv->stick = TRUE;
    mv->refs = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    mv->sw = gtk_scrolled_window_new(NULL, NULL);
    /* Que el ancho pedido por los globos no se vuelva el ancho mínimo de la
       ventana: si no, después de maximizar ya no se podía achicar (los
       globos se ajustan al espacio disponible en on_vp_size) */
    gtk_widget_set_size_request(mv->sw, 160, -1);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(mv->sw),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(mv->sw),
                                        GTK_SHADOW_IN);
    mv->vp = gtk_viewport_new(NULL, NULL);
    gtk_viewport_set_shadow_type(GTK_VIEWPORT(mv->vp), GTK_SHADOW_NONE);
    gtk_container_add(GTK_CONTAINER(mv->sw), mv->vp);
    mv->box = gtk_vbox_new(FALSE, 0);
    gtk_container_set_border_width(GTK_CONTAINER(mv->box), 0);
    /* margen inferior para que el último globo no quede pegado */
    {
        GtkWidget *al = gtk_alignment_new(0, 0, 1, 0);
        gtk_alignment_set_padding(GTK_ALIGNMENT(al), 0, 10, 0, 0);
        gtk_container_add(GTK_CONTAINER(al), mv->box);
        gtk_container_add(GTK_CONTAINER(mv->vp), al);
    }
    g_signal_connect(mv->vp, "expose-event", G_CALLBACK(vp_expose), mv);
    g_signal_connect(mv->vp, "size-allocate", G_CALLBACK(on_vp_size), mv);
    g_signal_connect(mv->box, "size-allocate", G_CALLBACK(on_box_size), mv);
    g_signal_connect_after(mv->vp, "realize", G_CALLBACK(vp_no_background), mv);
    g_signal_connect_after(mv->vp, "style-set", G_CALLBACK(vp_style_set), mv);
    va = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(mv->sw));
    g_signal_connect(va, "changed", G_CALLBACK(on_adj_changed), mv);
    g_signal_connect(va, "value-changed", G_CALLBACK(on_adj_value), mv);
    g_object_set_data_full(G_OBJECT(mv->sw), "msgview", mv, mv_free);
    msgview_apply_style(mv);
    mv->restyle = FALSE;
    gtk_widget_show_all(mv->sw);
    return mv;
}

GtkWidget *msgview_widget(MsgView *mv) { return mv->sw; }

/* después de msgview_apply_style: TRUE si cambió claro/oscuro y los
   mensajes ya mostrados (nombres, avisos) hay que volver a armarlos */
gboolean msgview_take_restyle(MsgView *mv)
{
    gboolean r = mv->restyle;
    mv->restyle = FALSE;
    return r;
}

void msgview_set_top_cb(MsgView *mv, MsgTopFn fn, gpointer ud)
{
    mv->top_fn = fn;
    mv->top_ud = ud;
}

static gboolean keep_done(gpointer ud)
{
    MsgView *mv = ud;
    GtkAdjustment *a = gtk_viewport_get_vadjustment(GTK_VIEWPORT(mv->vp));
    mv->keep_id = 0;
    mv->keep_bottom = -1;
    mv->stick = gtk_adjustment_get_value(a) + gtk_adjustment_get_page_size(a)
                >= gtk_adjustment_get_upper(a) - 24;
    return FALSE;
}

/* antes de recargar con más mensajes arriba: se queda mirando lo mismo */
void msgview_keep_position(MsgView *mv)
{
    GtkAdjustment *a = gtk_viewport_get_vadjustment(GTK_VIEWPORT(mv->vp));
    mv->keep_bottom = gtk_adjustment_get_upper(a) - gtk_adjustment_get_value(a);
    mv->stick = FALSE;
    if (mv->keep_id)
        g_source_remove(mv->keep_id);
    /* las imágenes cambian de alto al cargarse: se sostiene un rato */
    mv->keep_id = g_timeout_add(1500, keep_done, mv);
}

void msgview_set_max_rows(MsgView *mv, int n)
{
    int pref = CLAMP(store_get_int("msg_rows", DEFAULT_ROWS), 50, 2000);
    mv->max_rows = MAX(pref, n);
}

void msgview_set_group(MsgView *mv, gboolean group)
{
    mv->group = group;
    gtk_widget_queue_draw(mv->vp);
}

void msgview_set_avatar_cb(MsgView *mv, MsgAvatarFn fn, gpointer ud)
{
    mv->avatar_fn = fn;
    mv->avatar_ud = ud;
}
