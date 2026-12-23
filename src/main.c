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
#include <fcntl.h>
#include <sys/file.h>
#include <gio/gio.h>
#ifdef __GLIBC__
#include <malloc.h>   /* malloc_trim, mallopt */
#endif
#include <locale.h>
#include <signal.h>
#include <glib-unix.h>
#include "files.h"
#include "emoji.h"
#include "ui.h"
#include "backup.h"
#include "store.h"
#include "avatar.h"
#include "media.h"
#include "i18n.h"

/* ------------------------------------------------------------------ */
/* cuentas                                                             */
/*                                                                     */
/* Cada cuenta tiene su índice en el núcleo (estable mientras corre el */
/* programa) y su "ranura" en rhinochat.conf.                          */

typedef struct {
    int slot;                 /* -1 = libre */
    char *session_password;   /* contraseña no guardada en disco */
    char *error;              /* último error de conexión, para la etiqueta */
    gboolean reconnect_pending;
} AppAcct;

static GPtrArray *apps;   /* AppAcct*, índice = el del núcleo */

static AppAcct *app_acct(int i)
{
    while (apps && i >= 0 && (int)apps->len <= i) {
        AppAcct *a = g_new0(AppAcct, 1);
        a->slot = -1;
        g_ptr_array_add(apps, a);
    }
    return apps && i >= 0 ? apps->pdata[i] : NULL;
}

/* la cuenta del callback en curso (o la elegida) */
const char *app_account_jid(void)
{
    return core_account_jid(core_account_current());
}

/* la cuenta con la que se habla con peer */
const char *app_account_for(const char *peer)
{
    const char *j = core_account_jid(core_account_for(peer));
    return j ? j : core_account_jid(core_account_selected());
}

int app_account_n(void)
{
    int i, n = 0;
    for (i = 0; i < core_account_count(); i++)
        n += core_account_jid(i) != NULL;
    return n;
}

int app_account_index(const char *jid)
{
    int i;
    for (i = 0; jid && i < core_account_count(); i++)
        if (!g_strcmp0(core_account_jid(i), jid))
            return i;
    return -1;
}

int app_account_slot(int i)
{
    AppAcct *a = app_acct(i);
    return a ? a->slot : -1;
}

/* color de la marca de cada cuenta en la barra lateral */
const char *app_account_color(int i)
{
    static const char *colors[] = { "#3b82c4", "#d9822b", "#3aa357", "#a34fb5",
                                    "#c43b5d", "#2aa7a0" };
    return colors[(i < 0 ? 0 : i) % G_N_ELEMENTS(colors)];
}

void app_set_session_password_for(int i, const char *pw)
{
    AppAcct *a = app_acct(i);
    if (!a)
        return;
    if (a->session_password) {
        memset(a->session_password, 0, strlen(a->session_password));
        g_free(a->session_password);
    }
    a->session_password = g_strdup(pw);
}

void app_connect_account(int i)
{
    CoreAccount acc;
    AppAcct *a = app_acct(i);
    char *status;
    if (!a || a->slot < 0 || core_account_state(i) != CORE_DISCONNECTED ||
        !store_account_enabled(a->slot))
        return;
    if (!store_load_account_slot(a->slot, &acc, NULL)) {
        dialog_account(i, TRUE);
        return;
    }
    if (!acc.password) {
        if (!a->session_password) {
            store_account_clear(&acc);
            dialog_password(i);
            return;
        }
        acc.password = g_strdup(a->session_password);
    }
    status = store_get_str("status_message");
    if (!core_account_connect(i, &acc, store_get_int("show", SHOW_AVAILABLE), status))
        dialog_error(buddy_window(), _("The configured account is not valid."));
    g_free(status);
    store_account_clear(&acc);
}

/* conectar todas las cuentas activadas */
void app_connect(void)
{
    int i;
    if (!app_account_n()) {
        dialog_account(-1, TRUE);
        return;
    }
    for (i = 0; i < core_account_count(); i++)
        if (core_account_jid(i))
            app_connect_account(i);
}

/* una cuenta nueva (todavía sin guardar): devuelve su índice */
int app_account_new(void)
{
    int i = core_account_add(NULL);
    AppAcct *a = app_acct(i);
    a->slot = store_account_new_slot();
    g_clear_pointer(&a->error, g_free);
    return i;
}

/* se llama después de guardar la cuenta i en el diálogo */
void app_account_saved(int i, const char *old_jid)
{
    CoreAccount acc;
    AppAcct *a = app_acct(i);
    if (!a || !store_load_account_slot(a->slot, &acc, NULL))
        return;
    core_account_set_jid(i, acc.jid);
    if (g_strcmp0(old_jid, acc.jid))
        buddy_clear_account(i);
    store_account_clear(&acc);
    if (core_account_state(i) != CORE_DISCONNECTED) {
        /* reconectamos con los datos nuevos al terminar la desconexión */
        a->reconnect_pending = TRUE;
        core_account_disconnect(i);
    }
    buddy_accounts_changed();
}

void app_account_remove(int i)
{
    AppAcct *a = app_acct(i);
    if (!a || a->slot < 0)
        return;
    core_account_disconnect(i);
    store_remove_account_slot(a->slot);
    a->slot = -1;
    app_set_session_password_for(i, NULL);
    g_clear_pointer(&a->error, g_free);
    buddy_clear_account(i);
    chat_close_account(i);
    groups_forget_account(i);
    core_account_remove(i);
    buddy_accounts_changed();
}

void app_account_set_enabled(int i, gboolean on)
{
    AppAcct *a = app_acct(i);
    if (!a || a->slot < 0)
        return;
    store_account_set_enabled(a->slot, on);
    if (on)
        app_connect_account(i);
    else
        core_account_disconnect(i);
}

/* botones del panel de cuentas: desconectar a mano (sin desactivarla) y
   reconectar (corta lo que haya, aunque esté trabada en "Conectando…", y
   vuelve a entrar con los datos guardados) */
void app_account_disconnect(int i)
{
    AppAcct *a = app_acct(i);
    if (!a)
        return;
    a->reconnect_pending = FALSE;
    core_account_disconnect(i);
}

void app_account_reconnect(int i)
{
    AppAcct *a = app_acct(i);
    if (!a || a->slot < 0 || !app_account_enabled(i))
        return;
    g_clear_pointer(&a->error, g_free);
    if (core_account_state(i) == CORE_DISCONNECTED) {
        core_account_disconnect(i);   /* cancela un reintento pendiente */
        app_connect_account(i);
    } else {
        a->reconnect_pending = TRUE;  /* se reconecta al terminar de cortar */
        core_account_disconnect(i);
    }
}

gboolean app_account_enabled(int i)
{
    AppAcct *a = app_acct(i);
    return a && a->slot >= 0 && store_account_enabled(a->slot);
}

/* las cuentas guardadas, al arrancar */
static void load_accounts(void)
{
    int n, k, *slots = store_account_slots(&n);
    for (k = 0; k < n; k++) {
        CoreAccount acc;
        int i;
        if (!store_load_account_slot(slots[k], &acc, NULL))
            continue;
        /* la primera usa la cuenta 0 que el núcleo ya tiene */
        i = core_account_jid(0) ? core_account_add(acc.jid) : 0;
        core_account_set_jid(i, acc.jid);
        app_acct(i)->slot = slots[k];
        store_account_clear(&acc);
    }
    g_free(slots);
}

/* texto para la etiqueta de estado: qué cuentas no están conectadas */
static char *state_text(void)
{
    GString *s = g_string_new(NULL);
    int i, n = app_account_n();
    for (i = 0; i < core_account_count(); i++) {
        AppAcct *a = app_acct(i);
        const char *msg = NULL;
        if (!core_account_jid(i) || !app_account_enabled(i))
            continue;
        if (core_account_state(i) == CORE_CONNECTING)
            msg = _("Connecting…");
        else if (core_account_state(i) == CORE_DISCONNECTED)
            msg = a->error;
        if (!msg)
            continue;
        if (s->len)
            g_string_append_c(s, '\n');
        if (n > 1)
            g_string_append_printf(s, "%s: ", core_account_jid(i));
        g_string_append(s, msg);
    }
    return g_string_free(s, s->len == 0);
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

static gboolean restart_after;

/* salir y volver a abrir (p.ej. después de importar un respaldo) */
void app_restart(void)
{
    restart_after = TRUE;
    app_quit();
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
    int i = core_account_current();
    AppAcct *a = app_acct(i);
    char *txt;
    if (st == CORE_CONNECTED)
        buddy_clear_account(i); /* el roster completo llega enseguida */
    if (st == CORE_DISCONNECTED && core_account_auth_failed(i))
        app_set_session_password_for(i, NULL); /* que la pida de nuevo */
    if (a) {
        g_free(a->error);
        a->error = st == CORE_DISCONNECTED ? g_strdup(error) : NULL;
    }
    txt = state_text();
    buddy_state_changed(core_get_state(), txt);
    g_free(txt);
    if (st == CORE_DISCONNECTED && a && a->reconnect_pending) {
        a->reconnect_pending = FALSE;
        app_connect_account(i);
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

/* ------------------------------------------------------------------ */
/* una sola instancia                                                  */
/*                                                                     */
/* RhinoChat se registra en el bus de sesión con GApplication (viene en */
/* GLib, sin dependencias nuevas). Si ya hay uno corriendo, el nuevo le */
/* pide que muestre su ventana y termina. Sin bus de sesión, un archivo */
/* bloqueado con flock evita al menos la segunda conexión.             */

static GApplication *gapp;

static void on_app_activate(GApplication *a, gpointer ud)
{
    (void)a; (void)ud;
    tray_show_window();   /* otro "rhinochat": traer la ventana al frente */
}

static gboolean another_instance(void)
{
    GError *e = NULL;
    char *path;
    int fd;
    gapp = g_application_new("io.github.asterismo.RhinoChat", G_APPLICATION_FLAGS_NONE);
    g_signal_connect(gapp, "activate", G_CALLBACK(on_app_activate), NULL);
    if (g_application_register(gapp, NULL, &e)) {
        if (!g_application_get_is_remote(gapp))
            return FALSE;
        g_application_activate(gapp);
        /* que el pedido salga antes de terminar */
        g_dbus_connection_flush_sync(g_application_get_dbus_connection(gapp), NULL, NULL);
        return TRUE;
    }
    g_message("sin bus de sesión (%s): uso un archivo de bloqueo", e ? e->message : "?");
    g_clear_error(&e);
    g_clear_object(&gapp);
    path = g_build_filename(g_get_user_runtime_dir(), "rhinochat.lock", NULL);
    fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    g_free(path);
    /* el descriptor queda abierto (y bloqueado) hasta que el programa termine */
    return fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) != 0;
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
    if (another_instance()) {
        g_print("%s\n", _("RhinoChat is already running."));
        return 0;
    }
    g_set_application_name(RHINO_NAME);
    {
        char *self = g_file_read_link("/proc/self/exe", NULL);
        exe_dir = self ? g_path_get_dirname(self) : NULL;
        g_free(self);
    }
    set_window_icons();

    backup_apply_pending();   /* un respaldo importado, antes de abrir nada */
    if (!store_init(&serr)) {
        GtkWidget *d = gtk_message_dialog_new(NULL, 0, GTK_MESSAGE_ERROR,
                                              GTK_BUTTONS_CLOSE, "%s", serr);
        gtk_dialog_run(GTK_DIALOG(d));
        return 1;
    }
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
    cb.reaction = chat_reaction;
    cb.mam_since = chat_mam_since;
    cb.seen = chat_seen;
    cb.mam_done = chat_mam_done;
    cb.archive_done = chat_archive_done;
    cb.room_mam_get = chat_room_mam_get;
    cb.room_mam_set = chat_room_mam_set;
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
    apps = g_ptr_array_new();
    load_accounts();

    g_unix_signal_add(SIGTERM, on_signal, NULL);
    g_unix_signal_add(SIGINT, on_signal, NULL);
    buddy_window_create();
    tray_init();
    notify_init();
    groups_load_local();
    if (app_account_n()) {
        if (store_get_int("show", SHOW_AVAILABLE) != SHOW_OFFLINE)
            app_connect();
    } else {
        dialog_account(-1, TRUE);
    }

    gtk_main();

    core_shutdown();
    avatar_shutdown();
    media_shutdown();
    store_close();
    if (restart_after) {
        /* el nuevo espera a que éste termine (instancia única) */
        char *self = g_file_read_link("/proc/self/exe", NULL);
        if (self) {
            char *sh[] = { "/bin/sh", "-c", "sleep 1; exec \"$0\"", self, NULL };
            g_spawn_async(NULL, sh, NULL, 0, NULL, NULL, NULL, NULL);
            g_free(self);
        }
    }
    return 0;
}
