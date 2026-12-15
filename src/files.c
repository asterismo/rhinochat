/*
 * RhinoChat - files.c: carpetas de adjuntos por chat (ver files.h).
 *
 * La base (tabla files) recuerda la ruta de cada enlace, así un archivo
 * conserva su nombre aunque el mensaje se vuelva a mostrar otro día.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include <glib/gstdio.h>
#include <gio/gio.h>
#include "files.h"
#include "store.h"
#include "media.h"
#include "http.h"
#include "i18n.h"

static GHashTable *known;   /* url -> ruta relativa */

/* por defecto los adjuntos van a una carpeta oculta, ~/.rhinochat, para
   que no se borre por error (antes era ~/RhinoChat, que a la vista
   parecía una copia del código) */
static char *default_root(void)
{
    return g_build_filename(g_get_home_dir(), ".rhinochat", NULL);
}

/* ¿la vieja ~/RhinoChat es de verdad la carpeta de adjuntos? Puede ser
   otra cosa con el mismo nombre (p.ej. un clon del repositorio): sólo
   cuenta si no tiene .git, no tiene archivos sueltos y todas sus
   subcarpetas tienen nombre de dirección (con "@" o un punto) */
static gboolean looks_like_attachments(const char *dir)
{
    GDir *d = g_dir_open(dir, 0, NULL);
    const char *n;
    gboolean ok = d != NULL;
    while (ok && (n = g_dir_read_name(d))) {
        char *full = g_build_filename(dir, n, NULL);
        if (n[0] == '.' || !g_file_test(full, G_FILE_TEST_IS_DIR) ||
            (!strchr(n, '@') && !strchr(n, '.')))
            ok = FALSE;
        g_free(full);
    }
    if (d)
        g_dir_close(d);
    return ok;
}

/* quien nunca eligió carpeta y ya tenía adjuntos en la vieja ~/RhinoChat
   la sigue usando: no se mueve nada sola (se puede mover desde
   Preferencias). Las instalaciones nuevas usan ~/.rhinochat */
static void migrate_legacy(void)
{
    char *d = store_get_str("files_dir");
    char *old = g_build_filename(g_get_home_dir(), "RhinoChat", NULL);
    if (!(d && *d) && g_file_test(old, G_FILE_TEST_IS_DIR) &&
        looks_like_attachments(old))
        store_set_str("files_dir", old);
    g_free(d);
    g_free(old);
}

void files_init(void)
{
    if (!known) {
        known = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
        migrate_legacy();
    }
}

char *files_root(void)
{
    char *d = store_get_str("files_dir");
    if (d && *d)
        return d;
    g_free(d);
    return default_root();
}

gboolean files_set_root(const char *dir, char **error)
{
    char *old = files_root();
    gboolean ok = TRUE;
    if (!dir || !*dir || !g_strcmp0(old, dir)) {
        g_free(old);
        return TRUE;
    }
    /* mover lo que ya había, si la carpeta nueva no existe o está vacía */
    if (g_file_test(old, G_FILE_TEST_IS_DIR)) {
        GDir *d = g_dir_open(dir, 0, NULL);
        gboolean empty = !d || !g_dir_read_name(d);
        if (d)
            g_dir_close(d);
        if (empty) {
            char *parent = g_path_get_dirname(dir);
            g_mkdir_with_parents(parent, 0700);
            g_free(parent);
            if (g_file_test(dir, G_FILE_TEST_IS_DIR))
                g_rmdir(dir);
            if (g_rename(old, dir) != 0)
                ok = FALSE;
        } else
            ok = FALSE;
        if (!ok && error)
            *error = g_strdup_printf(_("The files already downloaded stay in %s; "
                                       "move them by hand if you want them in the "
                                       "new folder."), old);
    }
    store_set_str("files_dir", dir);
    g_free(old);
    return ok;
}

char *files_chat_dir(const char *peer)
{
    char *root = files_root(), *low = g_ascii_strdown(peer, -1), *r;
    g_strdelimit(low, "/\\", '_');
    r = g_build_filename(root, low, NULL);
    g_free(root);
    g_free(low);
    return r;
}

/* nombre de archivo seguro: sin barras ni caracteres de control, que no
   empiece con punto y no muy largo */
static char *safe_name(const char *url)
{
    char *n = media_name(url), *p;
    GString *s = g_string_new(NULL);
    for (p = n; *p; p = g_utf8_next_char(p)) {
        gunichar c = g_utf8_get_char(p);
        if (c < 0x20 || c == '/' || c == '\\' || c == 0x7F)
            g_string_append_c(s, '_');
        else if (s->len == 0 && c == '.')
            g_string_append_c(s, '_');
        else
            g_string_append_unichar(s, c);
        if (s->len > 100)
            break;
    }
    g_free(n);
    if (!s->len)
        g_string_append(s, "file");
    return g_string_free(s, FALSE);
}

static void move_file(const char *src, const char *dst)
{
    GFile *a = g_file_new_for_path(src), *b = g_file_new_for_path(dst);
    g_file_move(a, b, G_FILE_COPY_NONE, NULL, NULL, NULL, NULL);
    g_object_unref(a);
    g_object_unref(b);
}

void files_assign(const char *url, const char *peer, gint64 ts)
{
    char *rel, *root, *legacy;
    if (!url || !peer || !known || g_hash_table_lookup(known, url))
        return;
    rel = store_file_rel(url);
    if (!rel) {
        GDateTime *dt = g_date_time_new_from_unix_local(ts);
        char *date = g_date_time_format(dt, "%Y-%m-%d");
        char *name = safe_name(url), *dir = files_chat_dir(peer), *rdir;
        char *dot = strrchr(name, '.');
        char *stem = dot && dot != name ? g_strndup(name, dot - name) : g_strdup(name);
        const char *ext = dot && dot != name ? dot : "";
        int n = 1;
        root = files_root();
        rdir = g_path_get_basename(dir);
        for (;;) {
            char *full;
            rel = n == 1 ? g_strdup_printf("%s/%s_%s%s", rdir, date, stem, ext)
                         : g_strdup_printf("%s/%s_%s (%d)%s", rdir, date, stem, n, ext);
            full = g_build_filename(root, rel, NULL);
            if (!store_file_rel_used(rel) && !g_file_test(full, G_FILE_TEST_EXISTS)) {
                g_free(full);
                break;
            }
            g_free(full);
            g_free(rel);
            n++;
        }
        store_file_add(url, peer, ts, rel);
        /* ¿ya estaba bajado con el nombre viejo de la caché? */
        legacy = http_legacy_path(url);
        if (g_file_test(legacy, G_FILE_TEST_IS_REGULAR)) {
            char *full = g_build_filename(root, rel, NULL);
            g_mkdir_with_parents(dir, 0700);
            move_file(legacy, full);
            g_free(full);
        }
        g_free(legacy);
        g_free(root);
        g_free(rdir);
        g_free(stem);
        g_free(name);
        g_free(dir);
        g_free(date);
        g_date_time_unref(dt);
    }
    g_hash_table_insert(known, g_strdup(url), rel);
}

char *files_path(const char *url)
{
    const char *rel = known ? g_hash_table_lookup(known, url) : NULL;
    char *root, *r;
    if (!rel)
        return NULL;
    root = files_root();
    r = g_build_filename(root, rel, NULL);
    g_free(root);
    return r;
}

static void migrate_one(const char *peer, gint64 ts, const char *body, gpointer ud)
{
    (void)ud;
    if (media_kind(body) == MEDIA_NONE)
        return;
    /* sólo los que ya estaban bajados: el resto se asigna al mostrarse */
    {
        char *legacy = http_legacy_path(body);
        gboolean have = g_file_test(legacy, G_FILE_TEST_IS_REGULAR);
        g_free(legacy);
        if (have)
            files_assign(body, peer, ts);
    }
}

void files_migrate(void)
{
    if (store_get_int("files_sorted", 0))
        return;
    history_scan_links(migrate_one, NULL);
    store_set_int("files_sorted", 1);
}

void files_open_folder(const char *dir)
{
    char *prog = g_find_program_in_path("crowfiler");
    g_mkdir_with_parents(dir, 0700);
    if (prog) {
        char *argv[] = { prog, (char *)dir, NULL };
        g_spawn_async(NULL, argv, NULL, 0, NULL, NULL, NULL, NULL);
    } else {
        char *uri = g_filename_to_uri(dir, NULL, NULL);
        if (uri)
            g_app_info_launch_default_for_uri(uri, NULL, NULL);
        g_free(uri);
    }
    g_free(prog);
}
