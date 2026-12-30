/*
 * RhinoChat - avatar.c: caché de avatares (XEP-0084 / XEP-0153) y avatares
 * generados. Los datos que llegan por la red se verifican contra su SHA-1
 * antes de guardarlos, y el nombre de archivo es siempre ese hash.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include <math.h>
#include <pango/pangocairo.h>
#include "avatar.h"

#define MAX_AVATAR_BYTES (1024 * 1024)

static struct {
    char *dir, *index_path;
    GKeyFile *index;          /* [avatars] jid=sha1 */
    GHashTable *scaled;       /* "key|size|show" -> GdkPixbuf */
    GHashTable *pep_seen;     /* jids que publican por PEP (prioridad) */
    GHashTable *inflight;     /* "jid|hash" pedidos en curso */
    GHashTable *asked;        /* jids ya consultados en esta sesión */
    AvatarChangedFn changed;
} A;

static gboolean valid_hash(const char *h)
{
    int i;
    if (!h || strlen(h) != 40)
        return FALSE;
    for (i = 0; i < 40; i++)
        if (!g_ascii_isxdigit(h[i]))
            return FALSE;
    return TRUE;
}

void avatar_init(AvatarChangedFn changed)
{
    A.changed = changed;
    A.dir = g_build_filename(g_get_user_cache_dir(), "rhinochat", "avatars", NULL);
    g_mkdir_with_parents(A.dir, 0700);
    A.index_path = g_build_filename(A.dir, "index.ini", NULL);
    A.index = g_key_file_new();
    g_key_file_load_from_file(A.index, A.index_path, 0, NULL);
    A.scaled = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
                                     g_object_unref);
    A.pep_seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    A.inflight = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    A.asked = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
}

void avatar_shutdown(void)
{
    g_hash_table_destroy(A.scaled);
    g_hash_table_destroy(A.pep_seen);
    g_hash_table_destroy(A.inflight);
    g_hash_table_destroy(A.asked);
    g_key_file_free(A.index);
    g_free(A.dir);
    g_free(A.index_path);
    memset(&A, 0, sizeof A);
}

static void index_save(void)
{
    gsize len;
    char *data = g_key_file_to_data(A.index, &len, NULL);
    g_file_set_contents(A.index_path, data, len, NULL);
    g_free(data);
}

static char *hash_for(const char *key)
{
    char *h = g_key_file_get_string(A.index, "avatars", key, NULL);
    if (h && !valid_hash(h)) {
        g_free(h);
        return NULL;
    }
    return h;
}

/* invalida las versiones escaladas de un jid y avisa a la UI */
static void notify(const char *bare)
{
    GHashTableIter it;
    gpointer k, v;
    char *prefix = g_strdup_printf("%s|", bare);
    g_hash_table_iter_init(&it, A.scaled);
    while (g_hash_table_iter_next(&it, &k, &v))
        if (g_str_has_prefix(k, prefix))
            g_hash_table_iter_remove(&it);
    g_free(prefix);
    if (A.changed)
        A.changed(bare);
}

static void set_mapping(const char *bare, const char *hash)
{
    char *cur = hash_for(bare);
    if (!g_strcmp0(cur, hash)) {
        g_free(cur);
        return;
    }
    g_free(cur);
    if (hash)
        g_key_file_set_string(A.index, "avatars", bare, hash);
    else
        g_key_file_remove_key(A.index, "avatars", bare, NULL);
    index_save();
    notify(bare);
}

static char *file_for(const char *hash)
{
    return g_build_filename(A.dir, hash, NULL);
}

/* lee el avatar ya achicado a lo que hace falta (el lado corto = size):
   no se guarda el original en memoria (eran hasta 256 KB por avatar, y en
   un grupo grande se juntan cientos) */
static GdkPixbuf *load_at(const char *hash, int size)
{
    char *f = file_for(hash);
    int w = 0, h = 0;
    GdkPixbuf *pb = NULL;
    if (gdk_pixbuf_get_file_info(f, &w, &h) && w > 0 && h > 0) {
        int side = MIN(w, h);
        if (side > size) {
            w = (int)((double)w * size / side + 0.5);
            h = (int)((double)h * size / side + 0.5);
        }
        pb = gdk_pixbuf_new_from_file_at_scale(f, MAX(w, 1), MAX(h, 1), FALSE, NULL);
    }
    g_free(f);
    return pb;
}

/* tope a la caché de escalados (se regeneran rápido si hacen falta) */
static void scaled_insert(char *ck, GdkPixbuf *pb)
{
    if (g_hash_table_size(A.scaled) > 600)
        g_hash_table_remove_all(A.scaled);
    g_hash_table_insert(A.scaled, ck, pb);
}

gboolean avatar_has_image(const char *key)
{
    char *h = hash_for(key), *f = h ? file_for(h) : NULL;
    gboolean r = f && gdk_pixbuf_get_file_info(f, NULL, NULL) != NULL;
    g_free(f);
    g_free(h);
    return r;
}

/* ------------------------------------------------------------------ */
/* dibujo                                                              */

static void hsl_to_rgb(double h, double s, double l, double *r, double *g,
                       double *b)
{
    double c = (1 - fabs(2 * l - 1)) * s;
    double hp = h / 60.0, x = c * (1 - fabs(fmod(hp, 2) - 1)), m = l - c / 2;
    double r1 = 0, g1 = 0, b1 = 0;
    if (hp < 1)      { r1 = c; g1 = x; }
    else if (hp < 2) { r1 = x; g1 = c; }
    else if (hp < 3) { g1 = c; b1 = x; }
    else if (hp < 4) { g1 = x; b1 = c; }
    else if (hp < 5) { r1 = x; b1 = c; }
    else             { r1 = c; b1 = x; }
    *r = r1 + m; *g = g1 + m; *b = b1 + m;
}

static double key_hue(const char *key)
{
    /* hash propio (no g_str_hash) para que el color no cambie entre versiones */
    guint32 h = 2166136261u;
    const char *p;
    for (p = key ? key : ""; *p; p++)
        h = (h ^ (guchar)g_ascii_tolower(*p)) * 16777619u;
    return h % 360;
}

void avatar_pastel(const char *key, double *r, double *g, double *b)
{
    hsl_to_rgb(key_hue(key), 0.55, 0.92, r, g, b);
}

/* la versión para tema oscuro: mismo tono, oscuro y apagado */
void avatar_pastel_dark(const char *key, double *r, double *g, double *b)
{
    hsl_to_rgb(key_hue(key), 0.30, 0.27, r, g, b);
}

char *avatar_color(const char *key, double lightness)
{
    double r, g, b;
    hsl_to_rgb(key_hue(key), 0.55, lightness, &r, &g, &b);
    return g_strdup_printf("#%02x%02x%02x", (int)(r * 255), (int)(g * 255),
                           (int)(b * 255));
}

static GdkPixbuf *surface_to_pixbuf(cairo_surface_t *s, int size)
{
    GdkPixbuf *pb = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, size, size);
    guchar *dst = gdk_pixbuf_get_pixels(pb);
    int ds = gdk_pixbuf_get_rowstride(pb);
    guchar *src;
    int ss, x, y;
    cairo_surface_flush(s);
    src = cairo_image_surface_get_data(s);
    ss = cairo_image_surface_get_stride(s);
    for (y = 0; y < size; y++)
        for (x = 0; x < size; x++) {
            guint32 p = *(guint32 *)(src + y * ss + x * 4);
            guchar a = p >> 24, *d = dst + y * ds + x * 4;
            if (a) { /* cairo usa alfa premultiplicado */
                d[0] = ((p >> 16) & 0xff) * 255 / a;
                d[1] = ((p >> 8) & 0xff) * 255 / a;
                d[2] = (p & 0xff) * 255 / a;
            } else {
                d[0] = d[1] = d[2] = 0;
            }
            d[3] = a;
        }
    return pb;
}

/* radio de las esquinas de los avatares de salas (cuadrados redondeados) */
#define SQ_RADIUS(size) ((size) * 0.24)

static void rounded_rect(cairo_t *cr, double size)
{
    double r = SQ_RADIUS(size);
    cairo_new_sub_path(cr);
    cairo_arc(cr, size - r, r, r, -G_PI / 2, 0);
    cairo_arc(cr, size - r, size - r, r, 0, G_PI / 2);
    cairo_arc(cr, r, size - r, r, G_PI / 2, G_PI);
    cairo_arc(cr, r, r, r, G_PI, 3 * G_PI / 2);
    cairo_close_path(cr);
}

static GdkPixbuf *generated_shape(const char *key, const char *label, int size,
                                  gboolean square)
{
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32,
                                                    size, size);
    cairo_t *cr = cairo_create(s);
    double r, g, b;
    PangoLayout *lay;
    PangoFontDescription *fd;
    char initial[8] = "?";
    const char *t = (label && *label) ? label : key;
    int tw, th;
    GdkPixbuf *pb;

    /* primera letra (UTF-8), saltando signos como '#' o '@' */
    while (t && *t && !g_unichar_isalnum(g_utf8_get_char(t)))
        t = g_utf8_next_char(t);
    if (t && *t) {
        gunichar c = g_unichar_toupper(g_utf8_get_char(t));
        initial[g_unichar_to_utf8(c, initial)] = 0;
    }
    hsl_to_rgb(key_hue(key), 0.50, 0.52, &r, &g, &b);
    if (square)
        rounded_rect(cr, size);
    else
        cairo_arc(cr, size / 2.0, size / 2.0, size / 2.0, 0, 2 * G_PI);
    cairo_set_source_rgb(cr, r, g, b);
    cairo_fill(cr);

    lay = pango_cairo_create_layout(cr);
    fd = pango_font_description_from_string("Sans Bold");
    pango_font_description_set_absolute_size(fd, size * 0.48 * PANGO_SCALE);
    pango_layout_set_font_description(lay, fd);
    pango_layout_set_text(lay, initial, -1);
    pango_layout_get_pixel_size(lay, &tw, &th);
    cairo_move_to(cr, (size - tw) / 2.0, (size - th) / 2.0);
    cairo_set_source_rgb(cr, 1, 1, 1);
    pango_cairo_show_layout(cr, lay);
    pango_font_description_free(fd);
    g_object_unref(lay);
    cairo_destroy(cr);
    pb = surface_to_pixbuf(s, size);
    cairo_surface_destroy(s);
    return pb;
}


/* recorta al centro, escala y aplica una máscara suavizada: círculo
   (personas) o cuadrado con esquinas redondeadas (salas) */
static GdkPixbuf *crop_shape(GdkPixbuf *src, int size, gboolean square)
{
    int w = gdk_pixbuf_get_width(src), h = gdk_pixbuf_get_height(src);
    int side = MIN(w, h), x, y;
    GdkPixbuf *sq = gdk_pixbuf_new_subpixbuf(src, (w - side) / 2,
                                             (h - side) / 2, side, side);
    GdkPixbuf *sc = gdk_pixbuf_scale_simple(sq, size, size, GDK_INTERP_BILINEAR);
    GdkPixbuf *out = gdk_pixbuf_add_alpha(sc, FALSE, 0, 0, 0);
    guchar *px = gdk_pixbuf_get_pixels(out);
    int rs = gdk_pixbuf_get_rowstride(out);
    double c = size / 2.0;
    for (y = 0; y < size; y++)
        for (x = 0; x < size; x++) {
            double a;
            guchar *p = px + y * rs + x * 4;
            if (square) {
                double rr = SQ_RADIUS(size);
                double dx = MAX(fabs(x + 0.5 - c) - (c - rr), 0.0);
                double dy = MAX(fabs(y + 0.5 - c) - (c - rr), 0.0);
                a = CLAMP(rr - hypot(dx, dy) + 0.5, 0.0, 1.0);
            } else
                a = CLAMP(c - hypot(x + 0.5 - c, y + 0.5 - c) + 0.5, 0.0, 1.0);
            p[3] = (guchar)(p[3] * a);
        }
    g_object_unref(sq);
    g_object_unref(sc);
    return out;
}


static GdkPixbuf *avatar_get_shape(const char *key, const char *label, int size,
                                   gboolean square)
{
    char *ck = g_strdup_printf("%s|%d|%s", key ? key : "", size, square ? "sq" : "-");
    GdkPixbuf *pb = g_hash_table_lookup(A.scaled, ck);
    if (!pb) {
        char *h = key ? hash_for(key) : NULL;
        GdkPixbuf *o = h ? load_at(h, size) : NULL;
        pb = o ? crop_shape(o, size, square) : generated_shape(key, label, size, square);
        if (o)
            g_object_unref(o);
        scaled_insert(ck, pb);
        g_free(h);
    } else {
        g_free(ck);
    }
    return g_object_ref(pb);
}

GdkPixbuf *avatar_get(const char *key, const char *label, int size)
{
    return avatar_get_shape(key, label, size, FALSE);
}

GdkPixbuf *avatar_get_room(const char *key, const char *label, int size)
{
    return avatar_get_shape(key, label, size, TRUE);
}

static guint32 status_rgb(PresenceShow s)
{
    switch (s) {
    case SHOW_DND:  return 0xcc2a2a;
    case SHOW_XA:   return 0xe07b00;
    case SHOW_AWAY: return 0xe8b100;
    case SHOW_AVAILABLE:
    case SHOW_CHAT: return 0x3fa33f;
    default:        return 0x9a9a9a;
    }
}

GdkPixbuf *avatar_get_status(const char *key, const char *label, int size,
                             PresenceShow show)
{
    char *ck = g_strdup_printf("%s|%d|%d", key ? key : "", size, (int)show);
    GdkPixbuf *pb = g_hash_table_lookup(A.scaled, ck);
    if (!pb) {
        GdkPixbuf *base = avatar_get(key, label, size);
        guchar *px;
        int rs, x, y;
        double r = size * 0.17, cx = size - r - 0.5, cy = size - r - 0.5;
        guint32 rgb = status_rgb(show);
        pb = gdk_pixbuf_copy(base);
        g_object_unref(base);
        px = gdk_pixbuf_get_pixels(pb);
        rs = gdk_pixbuf_get_rowstride(pb);
        if (show == SHOW_OFFLINE) {
            /* desconectado: avatar atenuado, sin punto */
            for (y = 0; y < size; y++)
                for (x = 0; x < size; x++)
                    px[y * rs + x * 4 + 3] /= 2;
        } else {
            for (y = 0; y < size; y++)
                for (x = 0; x < size; x++) {
                    double d = hypot(x + 0.5 - cx, y + 0.5 - cy);
                    guchar *p = px + y * rs + x * 4;
                    double ring = CLAMP(r + 1.5 - d, 0.0, 1.0);
                    double dot = CLAMP(r - d, 0.0, 1.0);
                    int k;
                    /* anillo blanco y punto de color encima */
                    for (k = 0; k < 3; k++) {
                        double v = p[k] * (1 - ring) + 255 * ring;
                        int cc = (rgb >> (16 - 8 * k)) & 0xff;
                        p[k] = (guchar)(v * (1 - dot) + cc * dot);
                    }
                    p[3] = (guchar)MAX(p[3], ring * 255);
                }
        }
        scaled_insert(ck, pb);
    } else {
        g_free(ck);
    }
    return g_object_ref(pb);
}

/* ------------------------------------------------------------------ */
/* datos que llegan de la red                                          */

static char *sha1_hex(const guchar *data, gsize len)
{
    return g_compute_checksum_for_data(G_CHECKSUM_SHA1, data, len);
}

static gboolean store_image(const char *bare, const char *hash,
                            const guchar *data, gsize len)
{
    GdkPixbufLoader *ld;
    GdkPixbuf *pb;
    char *f;
    if (len == 0 || len > MAX_AVATAR_BYTES || !valid_hash(hash))
        return FALSE;
    /* que sea una imagen de verdad antes de escribirla en disco */
    ld = gdk_pixbuf_loader_new();
    if (!gdk_pixbuf_loader_write(ld, data, len, NULL) ||
        !gdk_pixbuf_loader_close(ld, NULL) ||
        !(pb = gdk_pixbuf_loader_get_pixbuf(ld))) {
        g_object_unref(ld);
        return FALSE;
    }
    g_object_unref(ld);
    f = file_for(hash);
    g_file_set_contents(f, (const char *)data, len, NULL);
    g_free(f);
    set_mapping(bare, hash);
    return TRUE;
}

void avatar_on_hint(const char *bare, const char *hash, AvatarSource src)
{
    char *cur, *f, *key;
    if (!bare)
        return;
    if (src == AVATAR_SRC_PEP)
        g_hash_table_add(A.pep_seen, g_strdup(bare));
    else if (g_hash_table_contains(A.pep_seen, bare))
        return; /* si publica por PEP, ignoramos el vCard */

    if (!hash || !*hash) {
        set_mapping(bare, NULL);
        return;
    }
    hash = g_ascii_strdown(hash, -1);
    if (!valid_hash(hash)) {
        g_free((char *)hash);
        return;
    }
    cur = hash_for(bare);
    f = file_for(hash);
    if (g_file_test(f, G_FILE_TEST_EXISTS)) {
        if (g_strcmp0(cur, hash))
            set_mapping(bare, hash);
    } else {
        key = g_strdup_printf("%s|%s", bare, hash);
        if (!g_hash_table_contains(A.inflight, key)) {
            g_hash_table_add(A.inflight, key);
            if (src == AVATAR_SRC_PEP)
                core_fetch_avatar_pep(bare, hash);
            else
                core_fetch_vcard(bare);
        } else {
            g_free(key);
        }
    }
    g_free(f);
    g_free(cur);
    g_free((char *)hash);
}

void avatar_on_data(const char *bare, const char *hash, const guchar *data,
                    gsize len)
{
    char *real = sha1_hex(data, len);
    char *key = g_strdup_printf("%s|%s", bare, hash);
    g_hash_table_remove(A.inflight, key);
    /* el hash anunciado tiene que coincidir con los datos */
    if (hash && !g_ascii_strcasecmp(real, hash))
        store_image(bare, real, data, len);
    g_free(real);
    g_free(key);
}

void avatar_on_vcard(const char *bare, const CoreVCard *v)
{
    char *real, *key;
    gboolean expected;
    if (!bare || !v || !v->photo || !v->photo_len)
        return;
    real = sha1_hex(v->photo, v->photo_len);
    key = g_strdup_printf("%s|%s", bare, real);
    /* lo guardamos si era el hash que esperábamos (por cualquier vía) o si
       el contacto no publica avatar por PEP */
    expected = g_hash_table_remove(A.inflight, key);
    if (expected || !g_hash_table_contains(A.pep_seen, bare))
        store_image(bare, real, v->photo, v->photo_len);
    g_free(key);
    g_free(real);
}

void avatar_maybe_fetch(const char *bare)
{
    if (!bare || g_hash_table_contains(A.asked, bare) ||
        core_get_state() != CORE_CONNECTED)
        return;
    g_hash_table_add(A.asked, g_strdup(bare));
    core_fetch_avatar_meta(bare);
}

/* ------------------------------------------------------------------ */
/* íconos de las pestañas laterales, dibujados (no dependen del tema)  */

static void person(cairo_t *cr, double cx, double top, double s)
{
    /* cabeza y hombros */
    cairo_new_sub_path(cr);
    cairo_arc(cr, cx, top + s * 0.22, s * 0.20, 0, 2 * G_PI);
    cairo_fill(cr);
    cairo_new_sub_path(cr);
    cairo_arc(cr, cx, top + s * 0.98, s * 0.42, G_PI, 2 * G_PI);
    cairo_close_path(cr);
    cairo_fill(cr);
}

GdkPixbuf *avatar_side_icon(SideIcon kind, int size)
{
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
    cairo_t *cr = cairo_create(s);
    GdkPixbuf *pb;
    double z = size;
    cairo_set_source_rgb(cr, 0.33, 0.38, 0.47);
    switch (kind) {
    case SIDE_PERSON:
        person(cr, z * 0.5, z * 0.08, z * 0.9);
        break;
    case SIDE_PEOPLE:
        cairo_set_source_rgb(cr, 0.55, 0.60, 0.68);
        person(cr, z * 0.68, z * 0.04, z * 0.72);
        cairo_set_source_rgb(cr, 0.33, 0.38, 0.47);
        person(cr, z * 0.36, z * 0.20, z * 0.78);
        break;
    case SIDE_OFFLINE:
        person(cr, z * 0.42, z * 0.08, z * 0.86);
        /* punto gris de "desconectado" con borde blanco */
        cairo_arc(cr, z * 0.76, z * 0.74, z * 0.22, 0, 2 * G_PI);
        cairo_set_source_rgb(cr, 1, 1, 1);
        cairo_fill_preserve(cr);
        cairo_new_path(cr);
        cairo_arc(cr, z * 0.76, z * 0.74, z * 0.15, 0, 2 * G_PI);
        cairo_set_source_rgb(cr, 0.62, 0.62, 0.62);
        cairo_fill(cr);
        break;
    }
    cairo_destroy(cr);
    pb = surface_to_pixbuf(s, size);
    cairo_surface_destroy(s);
    return pb;
}

/* cruz fina y gris para cerrar filas de las listas */
GdkPixbuf *avatar_close_icon(int size)
{
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
    cairo_t *cr = cairo_create(s);
    GdkPixbuf *pb;
    double a = size * 0.28, b = size * 0.72;
    cairo_set_line_width(cr, size / 7.0);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_source_rgb(cr, 0.55, 0.57, 0.62);
    cairo_move_to(cr, a, a);
    cairo_line_to(cr, b, b);
    cairo_move_to(cr, b, a);
    cairo_line_to(cr, a, b);
    cairo_stroke(cr);
    cairo_destroy(cr);
    pb = surface_to_pixbuf(s, size);
    cairo_surface_destroy(s);
    return pb;
}

/* sala en las listas: avatar cuadrado con una insignia de personitas
   abajo a la derecha, para distinguirla de un contacto de un vistazo */
GdkPixbuf *avatar_get_room_badge(const char *key, const char *label, int size)
{
    char *ck = g_strdup_printf("%s|%d|badge", key ? key : "", size);
    GdkPixbuf *pb = g_hash_table_lookup(A.scaled, ck);
    if (!pb) {
        GdkPixbuf *base = avatar_get_room(key, label, size);
        cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
        cairo_t *cr = cairo_create(s);
        double r = size * 0.31, cx = size - r, cy = size - r, z = 2 * r * 0.86;
        gdk_cairo_set_source_pixbuf(cr, base, 0, 0);
        cairo_paint(cr);
        g_object_unref(base);
        cairo_arc(cr, cx, cy, r, 0, 2 * G_PI);
        cairo_set_source_rgb(cr, 1, 1, 1);
        cairo_fill_preserve(cr);
        cairo_set_line_width(cr, 0.8);
        cairo_set_source_rgba(cr, 0, 0, 0, 0.25);
        cairo_stroke(cr);
        cairo_save(cr);
        cairo_translate(cr, cx - z / 2, cy - z / 2 + z * 0.04);
        cairo_set_source_rgb(cr, 0.55, 0.60, 0.68);
        person(cr, z * 0.68, z * 0.04, z * 0.72);
        cairo_set_source_rgb(cr, 0.33, 0.38, 0.47);
        person(cr, z * 0.36, z * 0.20, z * 0.78);
        cairo_restore(cr);
        cairo_destroy(cr);
        pb = surface_to_pixbuf(s, size);
        cairo_surface_destroy(s);
        scaled_insert(ck, pb);
    } else {
        g_free(ck);
    }
    return g_object_ref(pb);
}

/* el ícono de la bandeja con un globito rojo y el número de no leídos */
GdkPixbuf *avatar_count_badge(GdkPixbuf *base, int n)
{
    int w = gdk_pixbuf_get_width(base), h = gdk_pixbuf_get_height(base);
    int size = MAX(w, h);
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
    cairo_t *cr = cairo_create(s);
    char txt[8];
    cairo_text_extents_t ext;
    double r = size * 0.30, cx, cy, fs;
    GdkPixbuf *pb;
    gdk_cairo_set_source_pixbuf(cr, base, 0, 0);
    cairo_paint(cr);
    g_snprintf(txt, sizeof txt, n > 99 ? "99+" : "%d", n);
    fs = size * (strlen(txt) > 2 ? 0.30 : 0.40);
    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, fs);
    cairo_text_extents(cr, txt, &ext);
    r = MAX(r, ext.width / 2 + size * 0.06);
    cx = size - r;
    cy = r;
    /* píldora roja con borde blanco arriba a la derecha */
    cairo_new_sub_path(cr);
    cairo_arc(cr, cx, cy, r, 0, 2 * G_PI);
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_fill_preserve(cr);
    cairo_new_path(cr);
    cairo_arc(cr, cx, cy, r - MAX(1.0, size * 0.04), 0, 2 * G_PI);
    cairo_set_source_rgb(cr, 0.85, 0.20, 0.17);
    cairo_fill(cr);
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_move_to(cr, cx - ext.width / 2 - ext.x_bearing, cy - ext.height / 2 - ext.y_bearing);
    cairo_show_text(cr, txt);
    cairo_destroy(cr);
    pb = surface_to_pixbuf(s, size);
    cairo_surface_destroy(s);
    return pb;
}
