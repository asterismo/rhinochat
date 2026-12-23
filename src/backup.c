/*
 * RhinoChat - exportar e importar todo (para pasar a otra PC)
 *
 * El respaldo es un .tar.gz con:
 *   MANIFEST.txt        versión, fecha y dónde estaban los adjuntos
 *   config/             ~/.config/rhinochat (cuentas y preferencias)
 *   data/               ~/.local/share/rhinochat (historial, claves OMEMO)
 *   files/              los adjuntos (~/.rhinochat o la carpeta elegida)
 *   cache/avatars/      los avatares (para no bajarlos de nuevo)
 *
 * Las bases SQLite se copian con VACUUM INTO, así la copia es coherente
 * aunque RhinoChat esté abierto. Los adjuntos y avatares no se copian a un
 * temporal: van como enlaces y tar los sigue (-h).
 *
 * Importar descomprime en ~/.local/share/rhinochat-import y reinicia; al
 * arrancar, antes de abrir nada, backup_apply_pending() guarda lo que había
 * como *.old-FECHA y pone lo importado en su lugar.
 */
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/wait.h>
#include <glib/gstdio.h>
#include <gtk/gtk.h>
#include <sqlite3.h>
#include "backup.h"
#include "files.h"
#include "store.h"
#include "media.h"
#include "ui.h"
#include "i18n.h"

#define MANIFEST "MANIFEST.txt"

static char *cfg_dir(void)  { return g_build_filename(g_get_user_config_dir(), "rhinochat", NULL); }
static char *data_dir(void) { return g_build_filename(g_get_user_data_dir(), "rhinochat", NULL); }
static char *avatar_dir(void)
{
    return g_build_filename(g_get_user_cache_dir(), "rhinochat", "avatars", NULL);
}
static char *pending_dir(void)
{
    return g_build_filename(g_get_user_data_dir(), "rhinochat-import", NULL);
}

/* ------------------------------------------------------------------ */
/* utilidades                                                          */

static void rm_rf(const char *path)
{
    GDir *d;
    const char *n;
    if (g_file_test(path, G_FILE_TEST_IS_SYMLINK) || !g_file_test(path, G_FILE_TEST_IS_DIR)) {
        g_unlink(path);
        return;
    }
    if ((d = g_dir_open(path, 0, NULL))) {
        while ((n = g_dir_read_name(d))) {
            char *p = g_build_filename(path, n, NULL);
            rm_rf(p);
            g_free(p);
        }
        g_dir_close(d);
    }
    g_rmdir(path);
}

static guint64 dir_size(const char *path, guint *count)
{
    GDir *d = g_dir_open(path, 0, NULL);
    const char *n;
    guint64 t = 0;
    GStatBuf st;
    if (!d)
        return 0;
    while ((n = g_dir_read_name(d))) {
        char *p = g_build_filename(path, n, NULL);
        if (g_lstat(p, &st) == 0) {
            if (S_ISDIR(st.st_mode))
                t += dir_size(p, count);
            else if (S_ISREG(st.st_mode)) {
                t += st.st_size;
                if (count)
                    (*count)++;
            }
        }
        g_free(p);
    }
    g_dir_close(d);
    return t;
}

static gboolean dir_has_files(const char *path)
{
    GDir *d = g_dir_open(path, 0, NULL);
    gboolean r = d && g_dir_read_name(d) != NULL;
    if (d)
        g_dir_close(d);
    return r;
}

/* copia coherente de una base SQLite abierta */
static gboolean db_snapshot(const char *src, const char *dst, char **err)
{
    sqlite3 *db = NULL;
    char *sql, *e = NULL;
    gboolean ok;
    if (!g_file_test(src, G_FILE_TEST_IS_REGULAR))
        return TRUE;     /* no hay (p.ej. sin OMEMO todavía) */
    if (sqlite3_open_v2(src, &db, SQLITE_OPEN_READONLY, NULL) != SQLITE_OK) {
        *err = g_strdup(sqlite3_errmsg(db));
        sqlite3_close(db);
        return FALSE;
    }
    sqlite3_busy_timeout(db, 5000);
    sql = sqlite3_mprintf("VACUUM INTO %Q", dst);
    ok = sqlite3_exec(db, sql, NULL, NULL, &e) == SQLITE_OK;
    if (!ok) {
        *err = g_strdup(e ? e : "VACUUM INTO");
        sqlite3_free(e);
    }
    sqlite3_free(sql);
    sqlite3_close(db);
    if (ok)
        g_chmod(dst, 0600);
    return ok;
}

static void error_dialog(GtkWindow *parent, const char *msg)
{
    GtkWidget *m = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR,
                                          GTK_BUTTONS_CLOSE, "%s", msg);
    gtk_dialog_run(GTK_DIALOG(m));
    gtk_widget_destroy(m);
}

/* corre tar mostrando una ventanita que late; FALSE si falló */
typedef struct {
    GMainLoop *loop;
    int status;
    guint pulse;
    GtkWidget *bar;
} Run;

static void on_child(GPid pid, int status, gpointer ud)
{
    Run *r = ud;
    r->status = status;
    g_spawn_close_pid(pid);
    g_main_loop_quit(r->loop);
}

static gboolean on_pulse(gpointer ud)
{
    gtk_progress_bar_pulse(GTK_PROGRESS_BAR(((Run *)ud)->bar));
    return TRUE;
}

static gboolean run_with_progress(GtkWindow *parent, const char *title, char **argv,
                                  char **err)
{
    GtkWidget *w, *vb, *l;
    GPid pid;
    GError *e = NULL;
    Run r = { 0 };
    int fd_err = -1;
    if (!g_spawn_async_with_pipes(NULL, argv, NULL,
                                  G_SPAWN_SEARCH_PATH | G_SPAWN_DO_NOT_REAP_CHILD,
                                  NULL, NULL, &pid, NULL, NULL, &fd_err, &e)) {
        *err = g_strdup(e->message);
        g_error_free(e);
        return FALSE;
    }
    w = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(w), title);
    gtk_window_set_transient_for(GTK_WINDOW(w), parent);
    gtk_window_set_modal(GTK_WINDOW(w), TRUE);
    gtk_window_set_deletable(GTK_WINDOW(w), FALSE);
    gtk_window_set_resizable(GTK_WINDOW(w), FALSE);
    gtk_window_set_position(GTK_WINDOW(w), GTK_WIN_POS_CENTER_ON_PARENT);
    vb = gtk_vbox_new(FALSE, 8);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 14);
    l = gtk_label_new(title);
    gtk_box_pack_start(GTK_BOX(vb), l, FALSE, FALSE, 0);
    r.bar = gtk_progress_bar_new();
    gtk_widget_set_size_request(r.bar, 320, -1);
    gtk_box_pack_start(GTK_BOX(vb), r.bar, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(w), vb);
    gtk_widget_show_all(w);
    r.loop = g_main_loop_new(NULL, FALSE);
    r.pulse = g_timeout_add(120, on_pulse, &r);
    g_child_watch_add(pid, on_child, &r);
    g_main_loop_run(r.loop);
    g_source_remove(r.pulse);
    g_main_loop_unref(r.loop);
    gtk_widget_destroy(w);
    if (!WIFEXITED(r.status) || WEXITSTATUS(r.status) != 0) {
        char buf[512];
        gssize n = fd_err >= 0 ? read(fd_err, buf, sizeof buf - 1) : -1;
        buf[n > 0 ? n : 0] = 0;
        *err = g_strdup(*buf ? g_strstrip(buf) : _("tar failed"));
        if (fd_err >= 0)
            close(fd_err);
        return FALSE;
    }
    if (fd_err >= 0)
        close(fd_err);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* exportar                                                            */

/* rhinochat.conf sin contraseñas (si no se quieren llevar) */
static gboolean copy_conf(const char *src, const char *dst, gboolean passwords)
{
    GKeyFile *kf = g_key_file_new();
    gchar **groups, **g, *data;
    gsize len;
    gboolean ok;
    if (!g_key_file_load_from_file(kf, src, G_KEY_FILE_KEEP_COMMENTS, NULL)) {
        g_key_file_free(kf);
        return !g_file_test(src, G_FILE_TEST_EXISTS);
    }
    if (!passwords) {
        groups = g_key_file_get_groups(kf, NULL);
        for (g = groups; *g; g++)
            g_key_file_remove_key(kf, *g, "password", NULL);
        g_strfreev(groups);
    }
    data = g_key_file_to_data(kf, &len, NULL);
    ok = g_file_set_contents(dst, data, len, NULL);
    g_chmod(dst, 0600);
    g_free(data);
    g_key_file_free(kf);
    return ok;
}

/* el resto de ~/.config/rhinochat y ~/.local/share/rhinochat (sin bases) */
static void copy_rest(const char *src, const char *dst, const char *const *skip)
{
    GDir *d = g_dir_open(src, 0, NULL);
    const char *n;
    if (!d)
        return;
    while ((n = g_dir_read_name(d))) {
        const char *const *s;
        char *a, *b, *buf;
        gsize len;
        gboolean skipit = FALSE;
        for (s = skip; *s; s++)
            if (g_str_has_prefix(n, *s))
                skipit = TRUE;
        if (skipit)
            continue;
        a = g_build_filename(src, n, NULL);
        b = g_build_filename(dst, n, NULL);
        if (g_file_test(a, G_FILE_TEST_IS_REGULAR) &&
            g_file_get_contents(a, &buf, &len, NULL)) {
            g_file_set_contents(b, buf, len, NULL);
            g_free(buf);
        }
        g_free(a);
        g_free(b);
    }
    g_dir_close(d);
}

static gboolean do_export(GtkWindow *parent, const char *dest, gboolean att,
                          gboolean omemo, gboolean pw, gboolean avatars, char **err)
{
    char *tmp = g_dir_make_tmp("rhinochat-export-XXXXXX", NULL);
    char *cfg = cfg_dir(), *dat = data_dir(), *root = files_root(), *av = avatar_dir();
    char *p, *q, *man, *date;
    gboolean ok = FALSE;
    GDateTime *now = g_date_time_new_now_local();
    static const char *const cfg_skip[] = { "rhinochat.conf", NULL };
    static const char *const dat_skip[] = { "history.db", "omemo.db", NULL };
    if (!tmp) {
        *err = g_strdup(_("could not create a temporary folder"));
        goto out;
    }
    p = g_build_filename(tmp, "config", NULL);
    g_mkdir_with_parents(p, 0700);
    q = g_build_filename(cfg, "rhinochat.conf", NULL);
    {
        char *d = g_build_filename(p, "rhinochat.conf", NULL);
        if (!copy_conf(q, d, pw)) {
            *err = g_strdup(_("could not copy the settings"));
            g_free(d); g_free(q); g_free(p);
            goto out;
        }
        g_free(d);
    }
    copy_rest(cfg, p, cfg_skip);
    g_free(q);
    g_free(p);

    p = g_build_filename(tmp, "data", NULL);
    g_mkdir_with_parents(p, 0700);
    {
        char *s = g_build_filename(dat, "history.db", NULL);
        char *d = g_build_filename(p, "history.db", NULL);
        ok = db_snapshot(s, d, err);
        g_free(s); g_free(d);
        if (ok && omemo) {
            s = g_build_filename(dat, "omemo.db", NULL);
            d = g_build_filename(p, "omemo.db", NULL);
            ok = db_snapshot(s, d, err);
            g_free(s); g_free(d);
        }
    }
    copy_rest(dat, p, dat_skip);
    g_free(p);
    if (!ok)
        goto out;
    ok = FALSE;

    /* adjuntos y avatares: enlaces, tar los sigue */
    if (att && g_file_test(root, G_FILE_TEST_IS_DIR)) {
        p = g_build_filename(tmp, "files", NULL);
        if (symlink(root, p) != 0) {
            *err = g_strdup(g_strerror(errno));
            g_free(p);
            goto out;
        }
        g_free(p);
    }
    if (avatars && g_file_test(av, G_FILE_TEST_IS_DIR)) {
        p = g_build_filename(tmp, "cache", NULL);
        g_mkdir(p, 0700);
        q = g_build_filename(p, "avatars", NULL);
        if (symlink(av, q) != 0)
            g_warning("respaldo: avatares: %s", g_strerror(errno));
        g_free(q);
        g_free(p);
    }

    date = g_date_time_format(now, "%Y-%m-%d %H:%M");
    man = g_strdup_printf("RhinoChat backup\nversion=%s\ndate=%s\nfiles_root=%s\n"
                          "attachments=%d\nomemo=%d\npasswords=%d\navatars=%d\n",
                          RHINO_VERSION, date, root, att, omemo, pw, avatars);
    p = g_build_filename(tmp, MANIFEST, NULL);
    g_file_set_contents(p, man, -1, NULL);
    g_free(p);
    g_free(man);
    g_free(date);
    {
        char *argv[] = { "tar", "-czhf", (char *)dest, "-C", tmp, ".", NULL };
        ok = run_with_progress(parent, _("Exporting…"), argv, err);
    }
    if (ok)
        g_chmod(dest, 0600);    /* lleva claves y quizás contraseñas */
    else
        g_unlink(dest);
out:
    if (tmp) {
        rm_rf(tmp);
        g_free(tmp);
    }
    g_date_time_unref(now);
    g_free(cfg);
    g_free(dat);
    g_free(root);
    g_free(av);
    return ok;
}

void backup_export_dialog(GtkWindow *parent)
{
    GtkWidget *d, *vb, *l, *c_att, *c_om, *c_pw, *c_av, *warn;
    char *root = files_root(), *av = avatar_dir(), *t, *sz;
    guint n = 0;
    guint64 bytes = dir_size(root, &n);
    int r;
    d = gtk_dialog_new_with_buttons(_("Export Everything"), parent,
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, _("_Export…"), GTK_RESPONSE_ACCEPT, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT);
    vb = gtk_vbox_new(FALSE, 8);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 12);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(d)->vbox), vb, TRUE, TRUE, 0);
    l = gtk_label_new(_("Saves everything in a single .tar.gz file to move RhinoChat "
                        "to another computer: accounts, preferences, groups, the "
                        "whole history and, if you want, attachments, OMEMO keys "
                        "and passwords. On the other computer use RhinoChat → "
                        "Import Backup…"));
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_widget_set_size_request(l, 440, -1);
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0);
    gtk_box_pack_start(GTK_BOX(vb), l, FALSE, FALSE, 0);

    sz = g_format_size(bytes);
    t = g_strdup_printf(_("_Attachments (%u files, %s)"), n, sz);
    c_att = gtk_check_button_new_with_mnemonic(t);
    g_free(t);
    g_free(sz);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(c_att), TRUE);
    gtk_widget_set_tooltip_text(c_att, root);
    gtk_box_pack_start(GTK_BOX(vb), c_att, FALSE, FALSE, 0);

    c_om = gtk_check_button_new_with_mnemonic(_("_OMEMO keys (move this device)"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(c_om), TRUE);
    gtk_box_pack_start(GTK_BOX(vb), c_om, FALSE, FALSE, 0);
    warn = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(warn), _("<small>Use the copy on one computer only: "
        "if both keep using the same keys, encrypted sessions break. Without the keys, "
        "the new computer is a new OMEMO device (contacts may need to trust it).</small>"));
    gtk_label_set_line_wrap(GTK_LABEL(warn), TRUE);
    gtk_widget_set_size_request(warn, 420, -1);
    gtk_misc_set_alignment(GTK_MISC(warn), 0, 0);
    {
        GtkWidget *al = gtk_alignment_new(0, 0, 1, 1);
        gtk_alignment_set_padding(GTK_ALIGNMENT(al), 0, 0, 24, 0);
        gtk_container_add(GTK_CONTAINER(al), warn);
        gtk_box_pack_start(GTK_BOX(vb), al, FALSE, FALSE, 0);
    }

    c_pw = gtk_check_button_new_with_mnemonic(_("Saved _passwords"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(c_pw), FALSE);
    gtk_widget_set_tooltip_text(c_pw, _("Off: the new computer will ask for them"));
    gtk_box_pack_start(GTK_BOX(vb), c_pw, FALSE, FALSE, 0);

    c_av = gtk_check_button_new_with_mnemonic(_("A_vatars (so they are not downloaded again)"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(c_av), TRUE);
    gtk_box_pack_start(GTK_BOX(vb), c_av, FALSE, FALSE, 0);

    l = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(l), _("<small>The file contains your history (and maybe "
        "keys and passwords) unencrypted: keep it somewhere safe.</small>"));
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_widget_set_size_request(l, 440, -1);
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0);
    gtk_box_pack_start(GTK_BOX(vb), l, FALSE, FALSE, 0);
    gtk_widget_show_all(d);
    r = gtk_dialog_run(GTK_DIALOG(d));
    if (r == GTK_RESPONSE_ACCEPT) {
        gboolean att = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(c_att));
        gboolean om = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(c_om));
        gboolean pw = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(c_pw));
        gboolean avs = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(c_av));
        GDateTime *now = g_date_time_new_now_local();
        char *name = g_date_time_format(now, "rhinochat-backup-%Y-%m-%d.tar.gz");
        char *dest;
        gtk_widget_hide(d);
        dest = media_ask_save_path(parent, _("Export Everything"), name);
        if (dest && !g_str_has_suffix(dest, ".tar.gz") && !g_str_has_suffix(dest, ".tgz")) {
            char *t2 = g_strconcat(dest, ".tar.gz", NULL);
            g_free(dest);
            dest = t2;
        }
        if (dest) {
            char *err = NULL;
            if (do_export(parent, dest, att, om, pw, avs, &err)) {
                GStatBuf st;
                char *s = g_stat(dest, &st) == 0 ? g_format_size(st.st_size) : g_strdup("");
                GtkWidget *m = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL,
                    GTK_MESSAGE_INFO, GTK_BUTTONS_CLOSE, _("Exported to %s (%s)."), dest, s);
                gtk_dialog_run(GTK_DIALOG(m));
                gtk_widget_destroy(m);
                g_free(s);
            } else {
                char *msg = g_strdup_printf(_("Could not export: %s"), err ? err : "?");
                error_dialog(parent, msg);
                g_free(msg);
            }
            g_free(err);
        }
        g_free(dest);
        g_free(name);
        g_date_time_unref(now);
    }
    gtk_widget_destroy(d);
    g_free(root);
    g_free(av);
}

/* ------------------------------------------------------------------ */
/* importar                                                            */

void backup_import_dialog(GtkWindow *parent)
{
    GtkWidget *fc, *m;
    GtkFileFilter *f;
    char *file = NULL, *pend, *man, *err = NULL;
    int r;
    fc = gtk_file_chooser_dialog_new(_("Import Backup"), parent,
        GTK_FILE_CHOOSER_ACTION_OPEN, GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
        GTK_STOCK_OPEN, GTK_RESPONSE_ACCEPT, NULL);
    f = gtk_file_filter_new();
    gtk_file_filter_set_name(f, _("RhinoChat backups"));
    gtk_file_filter_add_pattern(f, "*.tar.gz");
    gtk_file_filter_add_pattern(f, "*.tgz");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), f);
    {
        char *dir = store_get_str("save_dir");
        if (dir && *dir)
            gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), dir);
        g_free(dir);
    }
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT)
        file = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
    gtk_widget_destroy(fc);
    if (!file)
        return;
    m = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING,
                               GTK_BUTTONS_NONE, "%s",
                               _("Replace the accounts, history and keys on this computer?"));
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(m), "%s",
        _("What is here now is kept beside it with the date (folders ending in "
          ".old-…). RhinoChat restarts to finish."));
    gtk_dialog_add_buttons(GTK_DIALOG(m), GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                           _("_Import and Restart"), GTK_RESPONSE_ACCEPT, NULL);
    r = gtk_dialog_run(GTK_DIALOG(m));
    gtk_widget_destroy(m);
    if (r != GTK_RESPONSE_ACCEPT) {
        g_free(file);
        return;
    }
    pend = pending_dir();
    rm_rf(pend);
    g_mkdir_with_parents(pend, 0700);
    {
        char *argv[] = { "tar", "-xzf", file, "-C", pend, NULL };
        if (!run_with_progress(parent, _("Importing…"), argv, &err)) {
            char *msg = g_strdup_printf(_("Could not import: %s"), err ? err : "?");
            error_dialog(parent, msg);
            g_free(msg);
            g_free(err);
            rm_rf(pend);
            g_free(pend);
            g_free(file);
            return;
        }
    }
    man = g_build_filename(pend, MANIFEST, NULL);
    if (!g_file_test(man, G_FILE_TEST_IS_REGULAR)) {
        error_dialog(parent, _("That file is not a RhinoChat backup."));
        rm_rf(pend);
    } else
        app_restart();
    g_free(man);
    g_free(pend);
    g_free(file);
}

/* mueve src a dst; si había algo en dst lo deja como dst.old-FECHA */
static gboolean put_in_place(const char *src, const char *dst, const char *stamp)
{
    char *parent;
    if (!g_file_test(src, G_FILE_TEST_EXISTS))
        return TRUE;
    if (g_file_test(dst, G_FILE_TEST_EXISTS)) {
        char *old = g_strdup_printf("%s.old-%s", dst, stamp);
        if (g_rename(dst, old) != 0)
            g_warning("respaldo: no se pudo mover %s: %s", dst, g_strerror(errno));
        g_free(old);
    }
    parent = g_path_get_dirname(dst);
    g_mkdir_with_parents(parent, 0700);
    g_free(parent);
    if (g_rename(src, dst) == 0)
        return TRUE;
    {
        /* otro disco: mv sabe copiar y borrar */
        char *argv[] = { "mv", (char *)src, (char *)dst, NULL };
        int st = 0;
        return g_spawn_sync(NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL,
                            NULL, NULL, &st, NULL) && st == 0;
    }
}

/* ¿se puede usar esta carpeta para los adjuntos en esta PC? */
static gboolean usable_dir(const char *d)
{
    char *parent;
    gboolean ok;
    if (!d || !*d || !g_path_is_absolute(d))
        return FALSE;
    parent = g_path_get_dirname(d);
    ok = g_file_test(parent, G_FILE_TEST_IS_DIR) && g_access(parent, W_OK) == 0;
    g_free(parent);
    return ok;
}

gboolean backup_apply_pending(void)
{
    char *pend = pending_dir(), *man = g_build_filename(pend, MANIFEST, NULL);
    char *stamp, *p, *cfg, *dat, *conf;
    GDateTime *now;
    GKeyFile *kf;
    if (!g_file_test(man, G_FILE_TEST_IS_REGULAR)) {
        g_free(man);
        g_free(pend);
        return FALSE;
    }
    now = g_date_time_new_now_local();
    stamp = g_date_time_format(now, "%Y%m%d-%H%M%S");
    g_date_time_unref(now);
    cfg = cfg_dir();
    dat = data_dir();

    p = g_build_filename(pend, "config", NULL);
    put_in_place(p, cfg, stamp);
    g_free(p);
    p = g_build_filename(pend, "data", NULL);
    put_in_place(p, dat, stamp);
    g_free(p);

    /* la configuración importada: recurso nuevo (para no echarse con la PC
       vieja) y carpeta de adjuntos que exista acá */
    conf = g_build_filename(cfg, "rhinochat.conf", NULL);
    kf = g_key_file_new();
    if (g_key_file_load_from_file(kf, conf, G_KEY_FILE_KEEP_COMMENTS, NULL)) {
        gchar **groups = g_key_file_get_groups(kf, NULL), **g, *data, *fd, *dest;
        for (g = groups; *g; g++)
            if (g_str_has_prefix(*g, "account"))
                g_key_file_remove_key(kf, *g, "resource", NULL);
        g_strfreev(groups);
        fd = g_key_file_get_string(kf, "prefs", "files_dir", NULL);
        if (usable_dir(fd))
            dest = g_strdup(fd);
        else {
            dest = g_build_filename(g_get_home_dir(), ".rhinochat", NULL);
            g_key_file_remove_key(kf, "prefs", "files_dir", NULL);
        }
        p = g_build_filename(pend, "files", NULL);
        if (g_file_test(p, G_FILE_TEST_IS_DIR)) {
            if (g_file_test(dest, G_FILE_TEST_IS_DIR) && !dir_has_files(dest))
                g_rmdir(dest);
            put_in_place(p, dest, stamp);
        }
        g_free(p);
        data = g_key_file_to_data(kf, NULL, NULL);
        g_file_set_contents(conf, data, -1, NULL);
        g_chmod(conf, 0600);
        g_free(data);
        g_free(fd);
        g_free(dest);
    }
    g_key_file_free(kf);
    g_free(conf);

    p = g_build_filename(pend, "cache", "avatars", NULL);
    {
        char *av = avatar_dir();
        if (g_file_test(p, G_FILE_TEST_IS_DIR)) {
            rm_rf(av);
            put_in_place(p, av, stamp);
        }
        g_free(av);
    }
    g_free(p);
    rm_rf(pend);
    g_message("RhinoChat: respaldo importado (lo anterior quedó como *.old-%s)", stamp);
    g_free(stamp);
    g_free(cfg);
    g_free(dat);
    g_free(man);
    g_free(pend);
    return TRUE;
}
