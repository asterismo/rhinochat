/*
 * RhinoChat - cliente XMPP liviano (GTK2 + libstrophe)
 * main.c: arranque y puente entre el núcleo XMPP y la interfaz.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 *
 * Este programa es software libre: podés redistribuirlo y/o modificarlo
 * bajo los términos de la Licencia Pública General GNU publicada por la
 * Free Software Foundation, versión 3 o (a tu elección) cualquier
 * versión posterior. Se distribuye SIN NINGUNA GARANTÍA. Ver COPYING.
 */
#include <string.h>
#ifdef __GLIBC__
#include <malloc.h>   /* malloc_trim, mallopt */
#endif
#include <locale.h>
#include <signal.h>
#include <glib-unix.h>
#include "files.h"
#include "emoji.h"
#include "ui.h"
#include "store.h"
#include "avatar.h"
#include "media.h"
#include "i18n.h"

static char *session_password; /* contraseña no guardada en disco */
static char *account_jid;
static gboolean reconnect_pending;

const char *app_account_jid(void) { return account_jid; }

void app_set_session_password(const char *pw)
{
    if (session_password) {
        memset(session_password, 0, strlen(session_password));
        g_free(session_password);
    }
    session_password = g_strdup(pw);
}

static void refresh_account_jid(void)
{
    CoreAccount acc;
    g_free(account_jid);
    account_jid = store_load_account(&acc, NULL) ? g_strdup(acc.jid) : NULL;
    store_account_clear(&acc);
}

/* se llama después de guardar la cuenta en el diálogo */
void app_account_saved(const char *old_jid)
{
    refresh_account_jid();
    if (g_strcmp0(old_jid, account_jid))
        buddy_clear();
    if (core_get_state() != CORE_DISCONNECTED) {
        /* reconectamos con los datos nuevos al terminar la desconexión */
        reconnect_pending = TRUE;
        core_disconnect();
    }
}

void app_connect(void)
{
    CoreAccount acc;
    gboolean remember;
    char *status;

    if (core_get_state() != CORE_DISCONNECTED)
        return;
    if (!store_load_account(&acc, &remember)) {
        dialog_account(TRUE);
        return;
    }
    if (!acc.password) {
        if (!session_password) {
            store_account_clear(&acc);
            dialog_password();
            return;
        }
        acc.password = g_strdup(session_password);
    }
    status = store_get_str("status_message");
    if (!core_connect(&acc, store_get_int("show", SHOW_AVAILABLE), status))
        dialog_error(buddy_window(), _("The configured account is not valid."));
    g_free(status);
    store_account_clear(&acc);
}

/* El ícono: se carga el PNG del tamaño más cercano por debajo (16 a 256,
   todos dibujados desde el SVG) y, si se pide más grande, se amplía por un
   múltiplo entero. Se busca en la carpeta
   instalada o en "data/icons" junto al ejecutable (para probar sin instalar). */
static char *exe_dir;

static GdkPixbuf *load_icon_png(int grid)
{
    char *f = g_strdup_printf("%s/icons/hicolor/%dx%d/apps/rhinochat.png",
                              RHINO_DATADIR, grid, grid);
    GdkPixbuf *pb;
    if (!g_file_test(f, G_FILE_TEST_EXISTS) && exe_dir) {
        g_free(f);
        f = g_strdup_printf("%s/data/icons/rhinochat-%d.png", exe_dir, grid);
    }
    pb = gdk_pixbuf_new_from_file(f, NULL);
    g_free(f);
    return pb;
}

GdkPixbuf *app_logo(int size)
{
    static const int grids[] = { 256, 128, 64, 48, 32, 24, 22, 16 };
    GdkPixbuf *base, *out;
    int grid = 16, k;
    guint i;
    for (i = 0; i < G_N_ELEMENTS(grids); i++)
        if (size >= grids[i]) {
            grid = grids[i];
            break;
        }
    base = load_icon_png(grid);
    if (!base)
        return NULL;
    k = MAX(1, size / grid);
    if (k == 1)
        return base;
    out = gdk_pixbuf_scale_simple(base, grid * k, grid * k, GDK_INTERP_NEAREST);
    g_object_unref(base);
    return out;
}

/* El logo de la marca (el rinoceronte grande con el globo), para el
   Acerca de y la ventana sin conversaciones. El ícono de las ventanas es
   otro: el globo grande con el rinoceronte chico (app_logo). */
GdkPixbuf *app_brand_logo(int size)
{
    char *f = g_strdup_printf("%s/icons/hicolor/256x256/apps/rhinochat-logo.png", RHINO_DATADIR);
    GdkPixbuf *pb;
    if (!g_file_test(f, G_FILE_TEST_EXISTS) && exe_dir) {
        g_free(f);
        f = g_strdup_printf("%s/data/icons/rhinochat-logo-256.png", exe_dir);
    }
    pb = gdk_pixbuf_new_from_file_at_size(f, size, size, NULL);
    g_free(f);
    return pb ? pb : app_logo(size);
}

static void set_window_icons(void)
{
    int sizes[] = { 16, 24, 32, 48, 96 };
    GList *list = NULL;
    guint i;
    for (i = 0; i < G_N_ELEMENTS(sizes); i++) {
        GdkPixbuf *pb = app_logo(sizes[i]);
        if (pb)
            list = g_list_append(list, pb);
    }
    if (list)
        gtk_window_set_default_icon_list(list);
    else
        gtk_window_set_default_icon_name("rhinochat");
    g_list_free_full(list, g_object_unref);
}

void app_quit(void)
{
    buddy_save_geometry();
    gtk_main_quit();
}

/* SIGTERM/SIGINT (p.ej. al cerrar la sesión de X): salida prolija */
static gboolean on_signal(gpointer ud)
{
    (void)ud;
    app_quit();
    return G_SOURCE_REMOVE;
}

/* ------------------------------------------------------------------ */
/* callbacks del núcleo                                                */

static void on_state(CoreState st, const char *error)
{
    if (st == CORE_CONNECTED)
        buddy_clear(); /* el roster completo llega enseguida */
    if (st == CORE_DISCONNECTED && core_auth_failed())
        app_set_session_password(NULL); /* que la pida de nuevo */
    buddy_state_changed(st, error);
    if (st == CORE_DISCONNECTED && reconnect_pending) {
        reconnect_pending = FALSE;
        app_connect();
    }
}

static void on_vcard(const char *bare, const CoreVCard *v)
{
    avatar_on_vcard(bare, v);
    profile_on_vcard(bare, v);
}

static void on_avatar_changed(const char *bare)
{
    buddy_avatar_changed(bare);
    chat_avatar_changed(bare);
    profile_avatar_changed(bare);
}

/* ------------------------------------------------------------------ */
/* memoria                                                             */

static guint trim_id;

static gboolean trim_now(gpointer ud)
{
    (void)ud;
    trim_id = 0;
#ifdef __GLIBC__
    malloc_trim(0);   /* devolverle al sistema lo que se liberó */
#endif
    return FALSE;
}

void app_trim_memory(void)
{
    /* un poco después: GTK termina de destruir los widgets en idles */
    if (!trim_id)
        trim_id = g_timeout_add_seconds(2, trim_now, NULL);
}

static gboolean trim_periodic(gpointer ud)
{
    (void)ud;
    app_trim_memory();
    return TRUE;
}

int main(int argc, char **argv)
{
    static gboolean debug, version;
    static GOptionEntry entries[] = {
        { "debug", 'd', 0, G_OPTION_ARG_NONE, &debug,
          N_("Show the XMPP traffic in the terminal"), NULL },
        { "version", 'v', 0, G_OPTION_ARG_NONE, &version,
          N_("Show the version"), NULL },
        { NULL, 0, 0, 0, NULL, NULL, NULL }
    };
    CoreCallbacks cb;
    GError *err = NULL;
    char *serr = NULL;

    setlocale(LC_ALL, "");
    /* sin instalar (./rhinochat desde el código) usa las traducciones de ./locale */
    if (g_file_test("locale/es/LC_MESSAGES/rhinochat.mo", G_FILE_TEST_EXISTS) &&
        !g_file_test(RHINO_LOCALEDIR "/es/LC_MESSAGES/rhinochat.mo", G_FILE_TEST_EXISTS))
        bindtextdomain(GETTEXT_PACKAGE, "locale");
    else
        bindtextdomain(GETTEXT_PACKAGE, RHINO_LOCALEDIR);
    bind_textdomain_codeset(GETTEXT_PACKAGE, "UTF-8");
    textdomain(GETTEXT_PACKAGE);
    /* --version sin necesidad de pantalla gráfica */
    {
        int i;
        for (i = 1; i < argc; i++)
            if (!strcmp(argv[i], "--version") || !strcmp(argv[i], "-v")) {
                g_print("%s %s\n", RHINO_NAME, RHINO_VERSION);
                return 0;
            }
    }
#ifdef __GLIBC__
    /* con varios hilos (descargas) glibc arma una reserva por hilo y no
       devuelve la memoria; dos alcanzan */
    mallopt(M_ARENA_MAX, 2);
#endif
    emoji_init();   /* antes de GTK: registra la fuente de emojis a color */
    if (!gtk_init_with_args(&argc, &argv, _("- XMPP client"), entries, GETTEXT_PACKAGE, &err)) {
        g_printerr("%s\n", err ? err->message : _("could not start GTK"));
        return 1;
    }
    if (version) {
        g_print("%s %s\n", RHINO_NAME, RHINO_VERSION);
        return 0;
    }
    g_set_application_name(RHINO_NAME);
    {
        char *self = g_file_read_link("/proc/self/exe", NULL);
        exe_dir = self ? g_path_get_dirname(self) : NULL;
        g_free(self);
    }
    set_window_icons();

    if (!store_init(&serr)) {
        GtkWidget *d = gtk_message_dialog_new(NULL, 0, GTK_MESSAGE_ERROR,
                                              GTK_BUTTONS_CLOSE, "%s", serr);
        gtk_dialog_run(GTK_DIALOG(d));
        return 1;
    }
    refresh_account_jid();
    avatar_init(on_avatar_changed);
    media_init(&argc, &argv);
    files_init();
    files_migrate();   /* una sola vez: adjuntos viejos a sus carpetas */
    g_timeout_add_seconds(600, trim_periodic, NULL);

    memset(&cb, 0, sizeof cb);
    cb.state_changed = on_state;
    cb.roster_item = buddy_roster_item;
    cb.roster_removed = buddy_roster_removed;
    cb.presence_changed = buddy_presence_changed;
    cb.message = chat_incoming;
    cb.retract = chat_retracted;
    cb.mam_since = chat_mam_since;
    cb.seen = chat_seen;
    cb.mam_done = chat_mam_done;
    cb.blocklist_changed = buddy_blocklist_changed;
    cb.room_since = chat_room_since;
    cb.receipt = chat_receipt;
    cb.message_error = chat_error;
    cb.subscribe_request = dialog_subscribe_request;
    cb.cert_failed = dialog_cert_failed;
    cb.avatar_hint = avatar_on_hint;
    cb.avatar_data = avatar_on_data;
    cb.vcard = on_vcard;
    cb.version = profile_on_version;
    cb.muc_state = chat_muc_state;
    cb.muc_occupant = chat_muc_occupant;
    cb.muc_message = chat_muc_message;
    cb.muc_notice = chat_muc_notice;
    cb.omemo_devices = chat_omemo_devices;
    cb.muc_subject = chat_muc_subject;
    cb.bookmark = groups_bookmark;
    core_init(&cb, debug);

    g_unix_signal_add(SIGTERM, on_signal, NULL);
    g_unix_signal_add(SIGINT, on_signal, NULL);
    buddy_window_create();
    groups_load_local();
    if (account_jid) {
        if (store_get_int("show", SHOW_AVAILABLE) != SHOW_OFFLINE)
            app_connect();
    } else {
        dialog_account(TRUE);
    }

    gtk_main();

    core_shutdown();
    avatar_shutdown();
    media_shutdown();
    store_close();
    app_set_session_password(NULL);
    g_free(account_jid);
    return 0;
}
