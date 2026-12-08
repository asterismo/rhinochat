/* emoji.c - emojis a color y selector de emojis
 *
 * RhinoChat trae Noto Color Emoji (OFL) en data/fonts y la registra en
 * fontconfig sólo para este proceso, así los emojis se ven a color aunque
 * el sistema no tenga una fuente de emojis (Slackware 15 no trae
 * ninguna). Los mensajes envuelven los emojis en un <span> con esa
 * familia para que Pango no los tome de DejaVu, que los tiene en blanco
 * y negro.
 */
#include "emoji.h"
#include "emoji_data.h"
#include "store.h"

#include <fontconfig/fontconfig.h>
#include <gdk/gdkkeysyms.h>
#include <glib/gi18n.h>
#include <string.h>

#define FONT_FILE "NotoColorEmoji.ttf"
#define FONT_FAMILY "Noto Color Emoji"
#define RECENT_MAX 36

static char *family;  /* familia a usar para los emojis, o NULL */

static gboolean add_font(const char *path)
{
    if (!g_file_test(path, G_FILE_TEST_IS_REGULAR))
        return FALSE;
    return FcConfigAppFontAddFile(FcConfigGetCurrent(),
                                  (const FcChar8 *)path) == FcTrue;
}

/* alguna fuente de emojis a color ya instalada en el sistema */
static char *system_color_family(void)
{
    FcPattern *pat = FcPatternCreate();
    FcObjectSet *os = FcObjectSetBuild(FC_FAMILY, NULL);
    FcFontSet *fs;
    char *res = NULL;
    int i;
    FcPatternAddBool(pat, FC_COLOR, FcTrue);
    fs = FcFontList(NULL, pat, os);
    for (i = 0; fs && i < fs->nfont && !res; i++) {
        FcChar8 *f;
        if (FcPatternGetString(fs->fonts[i], FC_FAMILY, 0, &f) == FcResultMatch &&
            strstr((const char *)f, "moji"))
            res = g_strdup((const char *)f);
    }
    if (fs)
        FcFontSetDestroy(fs);
    FcObjectSetDestroy(os);
    FcPatternDestroy(pat);
    return res;
}

void emoji_init(void)
{
    char *self = g_file_read_link("/proc/self/exe", NULL);
    char *dir = self ? g_path_get_dirname(self) : NULL;
    char *cand[3];
    int i;
    cand[0] = g_build_filename(RHINO_DATADIR, "rhinochat", "fonts", FONT_FILE, NULL);
    cand[1] = dir ? g_build_filename(dir, "data", "fonts", FONT_FILE, NULL)
                  : g_strdup("data/fonts/" FONT_FILE);
    cand[2] = g_strdup("data/fonts/" FONT_FILE);
    if (!FcInit())
        return;
    for (i = 0; i < 3 && !family; i++)
        if (add_font(cand[i]))
            family = g_strdup(FONT_FAMILY);
    if (!family)
        family = system_color_family();
    for (i = 0; i < 3; i++)
        g_free(cand[i]);
    g_free(dir);
    g_free(self);
}

/* ------------------------------------------------------------------ */
/* reconocer emojis                                                    */

static gboolean is_strong(gunichar c)
{
    return (c >= 0x1F000 && c <= 0x1FAFF) || (c >= 0x2600 && c <= 0x27BF) ||
           (c >= 0x2300 && c <= 0x23FF) || (c >= 0x2B00 && c <= 0x2BFF) ||
           c == 0x3030 || c == 0x303D || c == 0x3297 || c == 0x3299;
}

/* piezas que sólo van pegadas a un emoji: ZWJ, selector de variante,
 * tecla, etiquetas de banderas y tonos de piel */
static gboolean is_join(gunichar c)
{
    return c == 0x200D || c == 0xFE0F || c == 0x20E3 ||
           (c >= 0xE0020 && c <= 0xE007F) || (c >= 0x1F3FB && c <= 0x1F3FF);
}

static gboolean is_ri(gunichar c)
{
    return c >= 0x1F1E6 && c <= 0x1F1FF;
}

/* ¿empieza un emoji en p? (fuerte, o cualquier cosa seguida de U+FE0F o
 * U+20E3, como ❤️ o 1️⃣) */
static gboolean starts_emoji(const char *p)
{
    gunichar c = g_utf8_get_char(p), n;
    if (!c || is_join(c))
        return FALSE;
    if (is_strong(c))
        return TRUE;
    n = g_utf8_get_char(g_utf8_next_char(p));
    return n == 0xFE0F || n == 0x20E3;
}

/* fin de la tira de emojis que empieza en p; *units = cuántos emojis */
static const char *run_end(const char *p, int *units)
{
    gunichar prev = 0;
    int ri = 0, u = 0;
    while (*p) {
        gunichar c = g_utf8_get_char(p);
        if (is_join(c)) {
            /* va pegado */
        } else if (prev == 0x200D) {
            /* lo que sigue a un ZWJ es parte del mismo emoji */
        } else if (starts_emoji(p)) {
            if (is_ri(c)) {
                if (ri++ % 2 == 0)
                    u++;
            } else {
                ri = 0;
                u++;
            }
        } else
            break;
        prev = c;
        p = g_utf8_next_char(p);
    }
    if (units)
        *units = u;
    return p;
}

char *emoji_markup(const char *markup)
{
    GString *s;
    const char *p = markup;
    if (!family || !markup)
        return g_strdup(markup);
    s = g_string_new(NULL);
    while (*p) {
        if (*p == '<') {
            const char *e = strchr(p, '>');
            e = e ? e + 1 : p + strlen(p);
            g_string_append_len(s, p, e - p);
            p = e;
        } else if (*p == '&') {
            const char *e = strchr(p, ';');
            e = e ? e + 1 : p + 1;
            g_string_append_len(s, p, e - p);
            p = e;
        } else if (starts_emoji(p)) {
            const char *e = run_end(p, NULL);
            g_string_append_printf(s, "<span font_family=\"%s\">", family);
            g_string_append_len(s, p, e - p);
            g_string_append(s, "</span>");
            p = e;
        } else {
            const char *e = g_utf8_next_char(p);
            g_string_append_len(s, p, e - p);
            p = e;
        }
    }
    return g_string_free(s, FALSE);
}

int emoji_only_count(const char *text)
{
    const char *p = text;
    int total = 0;
    if (!text || !g_utf8_validate(text, -1, NULL))
        return 0;
    while (*p) {
        int u;
        if (g_unichar_isspace(g_utf8_get_char(p))) {
            p = g_utf8_next_char(p);
            continue;
        }
        if (!starts_emoji(p))
            return 0;
        p = run_end(p, &u);
        total += u;
    }
    return total;
}

void emoji_tag_buffer(GtkTextBuffer *b)
{
    GtkTextTagTable *tt = gtk_text_buffer_get_tag_table(b);
    GtkTextTag *tag = gtk_text_tag_table_lookup(tt, "emoji");
    GtkTextIter s, e;
    char *text;
    const char *p;
    if (!family)
        return;
    if (!tag)
        tag = gtk_text_buffer_create_tag(b, "emoji", "family", family, NULL);
    gtk_text_buffer_get_bounds(b, &s, &e);
    gtk_text_buffer_remove_tag(b, tag, &s, &e);
    text = gtk_text_buffer_get_text(b, &s, &e, TRUE);
    for (p = text; *p;) {
        if (starts_emoji(p)) {
            const char *end = run_end(p, NULL);
            GtkTextIter a, z;
            gtk_text_buffer_get_iter_at_offset(b, &a, g_utf8_pointer_to_offset(text, p));
            gtk_text_buffer_get_iter_at_offset(b, &z, g_utf8_pointer_to_offset(text, end));
            gtk_text_buffer_apply_tag(b, tag, &a, &z);
            p = end;
        } else
            p = g_utf8_next_char(p);
    }
    g_free(text);
}

/* ------------------------------------------------------------------ */
/* selector                                                            */

#define CELL 36
#define COLS 9
#define ROWS_VISIBLE 7
#define CATS (EMOJI_GROUPS + 1)   /* 0 = recientes */

static const char *cat_icon[CATS] = {
    "\360\237\225\230",              /* 🕘 */
    "\360\237\230\200",              /* 😀 */
    "\360\237\221\213",              /* 👋 */
    "\360\237\220\273",              /* 🐻 */
    "\360\237\215\224",              /* 🍔 */
    "\342\234\210\357\270\217",      /* ✈️ */
    "\342\232\275",                  /* ⚽ */
    "\360\237\222\241",              /* 💡 */
    "\360\237\224\243",              /* 🔣 */
    "\360\237\217\201",              /* 🏁 */
};

static const char *cat_name(int i)
{
    switch (i) {
    case 0: return _("Recently used");
    case 1: return _("Smileys & emotion");
    case 2: return _("People & body");
    case 3: return _("Animals & nature");
    case 4: return _("Food & drink");
    case 5: return _("Travel & places");
    case 6: return _("Activities");
    case 7: return _("Objects");
    case 8: return _("Symbols");
    default: return _("Flags");
    }
}

typedef struct {
    GtkWidget *win, *anchor, *grid, *sw, *search, *foot;
    GtkWidget *tabs[CATS];
    EmojiPickFn fn;
    gpointer ud;
    GPtrArray *items;        /* const EmojiEntry * */
    int cat, hover;
    guint anchor_handler;
} Picker;

static Picker *picker;
static GHashTable *by_emoji;     /* emoji -> const EmojiEntry * */

static int lang_index(void)
{
    static int idx = -1;
    static const char *langs[EMOJI_LANGS] = { "en", "es", "de", "fr", "it", "pt" };
    if (idx < 0) {
        const char *const *ln = g_get_language_names();
        int i;
        idx = 0;
        for (i = 1; i < EMOJI_LANGS && ln && ln[0]; i++)
            if (!strncmp(ln[0], langs[i], 2))
                idx = i;
    }
    return idx;
}

static const char *entry_name(const EmojiEntry *e)
{
    const char *n = e->name[lang_index()];
    return n && *n ? n : e->name[0];
}

static void build_index(void)
{
    int i;
    if (by_emoji)
        return;
    by_emoji = g_hash_table_new(g_str_hash, g_str_equal);
    for (i = 0; i < emoji_table_len; i++)
        g_hash_table_insert(by_emoji, (gpointer)emoji_table[i].emoji,
                            (gpointer)&emoji_table[i]);
}

/* minúsculas y sin tildes, para buscar "pais" y encontrar "país" */
static char *fold(const char *s)
{
    char *cf = g_utf8_casefold(s, -1);
    char *nfd = g_utf8_normalize(cf, -1, G_NORMALIZE_NFD);
    GString *o = g_string_new(NULL);
    const char *p;
    for (p = nfd; p && *p; p = g_utf8_next_char(p)) {
        gunichar c = g_utf8_get_char(p);
        if (g_unichar_type(c) != G_UNICODE_NON_SPACING_MARK)
            g_string_append_unichar(o, c);
    }
    g_free(cf);
    g_free(nfd);
    return g_string_free(o, FALSE);
}

static gboolean matches(const EmojiEntry *e, char **terms)
{
    char *a = fold(entry_name(e));
    char *b = lang_index() ? fold(e->name[0]) : NULL;
    gboolean ok = TRUE;
    int i;
    for (i = 0; terms[i] && ok; i++) {
        if (!*terms[i])
            continue;
        ok = strstr(a, terms[i]) || (b && strstr(b, terms[i]));
    }
    g_free(a);
    g_free(b);
    return ok;
}

static void recent_load(GPtrArray *out)
{
    char *r = store_get_str("emoji_recent");
    char **v;
    int i;
    if (!r)
        return;
    v = g_strsplit(r, " ", -1);
    for (i = 0; v[i]; i++) {
        const EmojiEntry *e = g_hash_table_lookup(by_emoji, v[i]);
        if (e)
            g_ptr_array_add(out, (gpointer)e);
    }
    g_strfreev(v);
    g_free(r);
}

static void recent_add(const char *emoji)
{
    char *r = store_get_str("emoji_recent");
    char **v = g_strsplit(r ? r : "", " ", -1);
    GString *s = g_string_new(emoji);
    int i, n = 1;
    for (i = 0; v[i] && n < RECENT_MAX; i++) {
        if (!*v[i] || !strcmp(v[i], emoji))
            continue;
        g_string_append_c(s, ' ');
        g_string_append(s, v[i]);
        n++;
    }
    store_set_str("emoji_recent", s->str);
    g_string_free(s, TRUE);
    g_strfreev(v);
    g_free(r);
}

static void set_foot(Picker *p, const EmojiEntry *e)
{
    char *m;
    if (e) {
        char *esc = g_markup_escape_text(entry_name(e), -1);
        m = g_strdup_printf("<span font_family=\"%s\" size=\"large\">%s</span>  %s",
                            family ? family : "Sans", e->emoji, esc);
        g_free(esc);
    } else if (p->items->len == 0) {
        m = g_markup_printf_escaped("<i>%s</i>", p->cat < 0 ? _("No emoji found")
                                                           : _("Nothing used yet"));
    } else
        m = g_markup_printf_escaped("<b>%s</b>", p->cat < 0 ? _("Search results")
                                                           : cat_name(p->cat));
    gtk_label_set_markup(GTK_LABEL(p->foot), m);
    g_free(m);
}

static void fill(Picker *p)
{
    const char *q = gtk_entry_get_text(GTK_ENTRY(p->search));
    int i, rows;
    g_ptr_array_set_size(p->items, 0);
    if (q && *q) {
        char *f = fold(q);
        char **terms = g_strsplit(g_strstrip(f), " ", -1);
        for (i = 0; i < emoji_table_len && p->items->len < 400; i++)
            if (matches(&emoji_table[i], terms))
                g_ptr_array_add(p->items, (gpointer)&emoji_table[i]);
        g_strfreev(terms);
        g_free(f);
        p->cat = -1;
    } else if (p->cat == 0) {
        recent_load(p->items);
    } else {
        for (i = 0; i < emoji_table_len; i++)
            if (emoji_table[i].group == p->cat - 1)
                g_ptr_array_add(p->items, (gpointer)&emoji_table[i]);
    }
    for (i = 0; i < CATS; i++)
        gtk_button_set_relief(GTK_BUTTON(p->tabs[i]),
                              i == p->cat ? GTK_RELIEF_NORMAL : GTK_RELIEF_NONE);
    rows = MAX(1, ((int)p->items->len + COLS - 1) / COLS);
    p->hover = -1;
    gtk_widget_set_size_request(p->grid, COLS * CELL, rows * CELL);
    gtk_adjustment_set_value(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(p->sw)), 0);
    gtk_widget_queue_draw(p->grid);
    set_foot(p, NULL);
}

static gboolean grid_expose(GtkWidget *w, GdkEventExpose *ev, gpointer ud)
{
    Picker *p = ud;
    cairo_t *cr = gdk_cairo_create(w->window);
    PangoLayout *lay = pango_cairo_create_layout(cr);
    PangoFontDescription *fd = pango_font_description_new();
    int r0 = ev->area.y / CELL, r1 = (ev->area.y + ev->area.height) / CELL;
    int r, c;
    gdk_cairo_rectangle(cr, &ev->area);
    cairo_clip(cr);
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_paint(cr);
    if (family)
        pango_font_description_set_family(fd, family);
    pango_font_description_set_absolute_size(fd, 22 * PANGO_SCALE);
    pango_layout_set_font_description(lay, fd);
    for (r = r0; r <= r1; r++)
        for (c = 0; c < COLS; c++) {
            int i = r * COLS + c, lw, lh;
            const EmojiEntry *e;
            if (i >= (int)p->items->len)
                break;
            e = g_ptr_array_index(p->items, i);
            if (i == p->hover) {
                double x = c * CELL + 2, y = r * CELL + 2, s = CELL - 4, rad = 6;
                cairo_new_sub_path(cr);
                cairo_arc(cr, x + s - rad, y + rad, rad, -G_PI / 2, 0);
                cairo_arc(cr, x + s - rad, y + s - rad, rad, 0, G_PI / 2);
                cairo_arc(cr, x + rad, y + s - rad, rad, G_PI / 2, G_PI);
                cairo_arc(cr, x + rad, y + rad, rad, G_PI, 3 * G_PI / 2);
                cairo_close_path(cr);
                cairo_set_source_rgb(cr, 0.86, 0.91, 0.97);
                cairo_fill(cr);
            }
            pango_layout_set_text(lay, e->emoji, -1);
            pango_layout_get_pixel_size(lay, &lw, &lh);
            cairo_set_source_rgb(cr, 0.15, 0.15, 0.15);
            cairo_move_to(cr, c * CELL + (CELL - lw) / 2.0, r * CELL + (CELL - lh) / 2.0);
            pango_cairo_show_layout(cr, lay);
        }
    pango_font_description_free(fd);
    g_object_unref(lay);
    cairo_destroy(cr);
    return TRUE;
}

static int cell_at(Picker *p, double x, double y)
{
    int c = (int)x / CELL, r = (int)y / CELL, i;
    if (x < 0 || y < 0 || c >= COLS)
        return -1;
    i = r * COLS + c;
    return i < (int)p->items->len ? i : -1;
}

static void set_hover(Picker *p, int i)
{
    if (i == p->hover)
        return;
    p->hover = i;
    gtk_widget_queue_draw(p->grid);
    set_foot(p, i >= 0 ? g_ptr_array_index(p->items, i) : NULL);
}

static gboolean grid_motion(GtkWidget *w, GdkEventMotion *ev, gpointer ud)
{
    (void)w;
    set_hover(ud, cell_at(ud, ev->x, ev->y));
    return TRUE;
}

static gboolean grid_leave(GtkWidget *w, GdkEventCrossing *ev, gpointer ud)
{
    (void)w;
    (void)ev;
    set_hover(ud, -1);
    return FALSE;
}

static void pick(Picker *p, const EmojiEntry *e)
{
    recent_add(e->emoji);
    if (p->fn)
        p->fn(e->emoji, p->ud);
}

static gboolean grid_press(GtkWidget *w, GdkEventButton *ev, gpointer ud)
{
    (void)w;
    Picker *p = ud;
    int i = cell_at(p, ev->x, ev->y);
    if (ev->button == 1 && ev->type == GDK_BUTTON_PRESS && i >= 0)
        pick(p, g_ptr_array_index(p->items, i));
    return TRUE;
}

static void picker_close(void)
{
    Picker *p = picker;
    if (!p)
        return;
    picker = NULL;
    gdk_pointer_ungrab(GDK_CURRENT_TIME);
    gdk_keyboard_ungrab(GDK_CURRENT_TIME);
    gtk_grab_remove(p->win);
    if (p->anchor_handler)
        g_signal_handler_disconnect(p->anchor, p->anchor_handler);
    g_object_unref(p->anchor);
    gtk_widget_destroy(p->win);
    g_ptr_array_free(p->items, TRUE);
    g_free(p);
}

static void on_tab(GtkButton *b, gpointer ud)
{
    (void)b;
    Picker *p = picker;
    if (!p)
        return;
    p->cat = GPOINTER_TO_INT(ud);
    g_signal_handlers_block_matched(p->search, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, p);
    gtk_entry_set_text(GTK_ENTRY(p->search), "");
    g_signal_handlers_unblock_matched(p->search, G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, p);
    fill(p);
}

static void on_search(GtkEditable *ed, gpointer ud)
{
    (void)ed;
    Picker *p = ud;
    if (!*gtk_entry_get_text(GTK_ENTRY(p->search)) && p->cat < 0)
        p->cat = 1;
    fill(p);
}

static void on_search_activate(GtkEntry *en, gpointer ud)
{
    (void)en;
    Picker *p = ud;
    if (p->items->len)
        pick(p, g_ptr_array_index(p->items, 0));
}

static gboolean win_key(GtkWidget *w, GdkEventKey *ev, gpointer ud)
{
    (void)w;
    (void)ud;
    if (ev->keyval == GDK_Escape) {
        picker_close();
        return TRUE;
    }
    return FALSE;
}

/* clic fuera de la ventana: cerrar */
static gboolean win_press(GtkWidget *w, GdkEventButton *ev, gpointer ud)
{
    (void)ud;
    int x, y, ww, wh;
    gdk_window_get_origin(w->window, &x, &y);
    gdk_drawable_get_size(w->window, &ww, &wh);
    if (ev->x_root < x || ev->y_root < y || ev->x_root >= x + ww || ev->y_root >= y + wh) {
        picker_close();
        return TRUE;
    }
    return FALSE;
}

static gboolean win_grab_broken(GtkWidget *w, GdkEvent *ev, gpointer ud)
{
    (void)w;
    (void)ev;
    (void)ud;
    picker_close();
    return TRUE;
}

static void on_anchor_gone(GtkWidget *w, gpointer ud)
{
    (void)ud;
    if (picker && picker->anchor == w) {
        picker->anchor_handler = 0;
        picker_close();
    }
}

void emoji_picker_show(GtkWidget *anchor, EmojiPickFn fn, gpointer ud)
{
    Picker *p;
    GtkWidget *frame, *vb, *tabs, *sh;
    GtkRequisition req;
    int ox, oy, x, y, i, sw_h;
    GdkScreen *scr;
    char *recent;

    if (picker) {
        picker_close();
        return;
    }
    build_index();
    p = picker = g_new0(Picker, 1);
    p->fn = fn;
    p->ud = ud;
    p->anchor = g_object_ref(anchor);
    p->items = g_ptr_array_new();
    p->hover = -1;
    recent = store_get_str("emoji_recent");
    p->cat = recent && *recent ? 0 : 1;
    g_free(recent);

    p->win = gtk_window_new(GTK_WINDOW_POPUP);
    gtk_window_set_screen(GTK_WINDOW(p->win), gtk_widget_get_screen(anchor));
    frame = gtk_frame_new(NULL);
    gtk_frame_set_shadow_type(GTK_FRAME(frame), GTK_SHADOW_OUT);
    gtk_container_add(GTK_CONTAINER(p->win), frame);
    vb = gtk_vbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 6);
    gtk_container_add(GTK_CONTAINER(frame), vb);

    tabs = gtk_hbox_new(TRUE, 0);
    for (i = 0; i < CATS; i++) {
        GtkWidget *b = gtk_button_new(), *l = gtk_label_new(NULL);
        char *m = g_strdup_printf("<span font_family=\"%s\" size=\"large\">%s</span>",
                                  family ? family : "Sans", cat_icon[i]);
        gtk_label_set_markup(GTK_LABEL(l), m);
        g_free(m);
        gtk_container_add(GTK_CONTAINER(b), l);
        gtk_button_set_focus_on_click(GTK_BUTTON(b), FALSE);
        gtk_widget_set_tooltip_text(b, cat_name(i));
        g_signal_connect(b, "clicked", G_CALLBACK(on_tab), GINT_TO_POINTER(i));
        gtk_box_pack_start(GTK_BOX(tabs), b, TRUE, TRUE, 0);
        p->tabs[i] = b;
    }
    gtk_box_pack_start(GTK_BOX(vb), tabs, FALSE, FALSE, 0);

    sh = gtk_hbox_new(FALSE, 4);
    gtk_box_pack_start(GTK_BOX(sh), gtk_image_new_from_stock(GTK_STOCK_FIND, GTK_ICON_SIZE_MENU),
                       FALSE, FALSE, 2);
    p->search = gtk_entry_new();
    gtk_widget_set_tooltip_text(p->search, _("Search emoji by name"));
    g_signal_connect(p->search, "changed", G_CALLBACK(on_search), p);
    g_signal_connect(p->search, "activate", G_CALLBACK(on_search_activate), p);
    gtk_box_pack_start(GTK_BOX(sh), p->search, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(vb), sh, FALSE, FALSE, 0);

    p->grid = gtk_drawing_area_new();
    gtk_widget_add_events(p->grid, GDK_POINTER_MOTION_MASK | GDK_BUTTON_PRESS_MASK |
                                   GDK_LEAVE_NOTIFY_MASK);
    g_signal_connect(p->grid, "expose-event", G_CALLBACK(grid_expose), p);
    g_signal_connect(p->grid, "motion-notify-event", G_CALLBACK(grid_motion), p);
    g_signal_connect(p->grid, "leave-notify-event", G_CALLBACK(grid_leave), p);
    g_signal_connect(p->grid, "button-press-event", G_CALLBACK(grid_press), p);
    p->sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(p->sw), GTK_POLICY_NEVER,
                                   GTK_POLICY_ALWAYS);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(p->sw), GTK_SHADOW_IN);
    gtk_scrolled_window_add_with_viewport(GTK_SCROLLED_WINDOW(p->sw), p->grid);
    gtk_viewport_set_shadow_type(GTK_VIEWPORT(gtk_bin_get_child(GTK_BIN(p->sw))),
                                 GTK_SHADOW_NONE);
    sw_h = ROWS_VISIBLE * CELL + 4;
    gtk_widget_set_size_request(p->sw, -1, sw_h);
    gtk_box_pack_start(GTK_BOX(vb), p->sw, TRUE, TRUE, 0);

    p->foot = gtk_label_new(NULL);
    gtk_misc_set_alignment(GTK_MISC(p->foot), 0, 0.5);
    gtk_label_set_ellipsize(GTK_LABEL(p->foot), PANGO_ELLIPSIZE_END);
    gtk_widget_set_size_request(p->foot, COLS * CELL, -1);
    gtk_box_pack_start(GTK_BOX(vb), p->foot, FALSE, FALSE, 0);

    fill(p);
    if (p->cat == 0 && p->items->len == 0) {
        p->cat = 1;
        fill(p);
    }

    g_signal_connect(p->win, "key-press-event", G_CALLBACK(win_key), p);
    g_signal_connect(p->win, "button-press-event", G_CALLBACK(win_press), p);
    g_signal_connect(p->win, "grab-broken-event", G_CALLBACK(win_grab_broken), p);
    gtk_widget_add_events(p->win, GDK_BUTTON_PRESS_MASK);
    p->anchor_handler = g_signal_connect(anchor, "unmap", G_CALLBACK(on_anchor_gone), NULL);

    /* arriba del botón (la entrada está abajo de la ventana) */
    gtk_widget_show_all(frame);
    gtk_widget_size_request(p->win, &req);
    gdk_window_get_origin(anchor->window, &ox, &oy);
    scr = gtk_widget_get_screen(anchor);
    x = ox + anchor->allocation.x + anchor->allocation.width - req.width;
    y = oy + anchor->allocation.y - req.height - 2;
    if (y < 0)
        y = oy + anchor->allocation.y + anchor->allocation.height + 2;
    x = CLAMP(x, 0, MAX(0, gdk_screen_get_width(scr) - req.width));
    gtk_window_move(GTK_WINDOW(p->win), x, y);
    gtk_widget_show(p->win);

    gtk_grab_add(p->win);
    if (gdk_pointer_grab(p->win->window, TRUE,
                         GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK |
                         GDK_POINTER_MOTION_MASK, NULL, NULL,
                         GDK_CURRENT_TIME) != GDK_GRAB_SUCCESS ||
        gdk_keyboard_grab(p->win->window, TRUE, GDK_CURRENT_TIME) != GDK_GRAB_SUCCESS) {
        picker_close();
        return;
    }
    {
        /* que la búsqueda se vea con foco y reciba lo que se escribe */
        GdkEvent *fe = gdk_event_new(GDK_FOCUS_CHANGE);
        fe->focus_change.window = g_object_ref(p->win->window);
        fe->focus_change.in = TRUE;
        gtk_widget_send_focus_change(p->win, fe);
        gdk_event_free(fe);
        gtk_widget_grab_focus(p->search);
    }
}
