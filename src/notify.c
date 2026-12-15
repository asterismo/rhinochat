/*
 * RhinoChat - notify.c: avisos de escritorio cuando alguien escribe.
 *
 * Se habla directo con el servicio de notificaciones de freedesktop
 * (org.freedesktop.Notifications, el de xfce4-notifyd) por D-Bus con
 * GDBus, que viene con GLib: no hace falta libnotify. Hay un aviso por
 * conversación, que se va reemplazando con el último mensaje y el
 * contador; un clic lo abre, y se cierra solo al leer la conversación.
 *
 * El sonido (opcional) se toca con paplay o aplay, para no cargar
 * GStreamer (4-6 MB) sólo por un "ding".
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include <gio/gio.h>
#include "i18n.h"
#include "ui.h"
#include "avatar.h"
#include "media.h"
#include "store.h"

#define NOTIFY_NAME  "org.freedesktop.Notifications"
#define NOTIFY_PATH  "/org/freedesktop/Notifications"
#define NOTIFY_IFACE "org.freedesktop.Notifications"
#define SOUND_FILE "rhinochat-message.wav"

typedef struct {
    char *jid;
    guint32 id;      /* id del aviso en el servidor (0 = ninguno) */
    int count;       /* mensajes desde que se vio la conversación */
} Note;

static struct {
    GDBusConnection *bus;
    GHashTable *notes;    /* jid -> Note */
    guint sub_action, sub_closed;
    gboolean failed;
} N;

static void note_free(gpointer p)
{
    Note *n = p;
    g_free(n->jid);
    g_free(n);
}

static Note *note_by_id(guint32 id)
{
    GHashTableIter it;
    gpointer k, v;
    if (!id)
        return NULL;
    g_hash_table_iter_init(&it, N.notes);
    while (g_hash_table_iter_next(&it, &k, &v))
        if (((Note *)v)->id == id)
            return v;
    return NULL;
}

static void on_signal(GDBusConnection *c, const char *sender, const char *path,
                      const char *iface, const char *signal, GVariant *params,
                      gpointer ud)
{
    guint32 id = 0;
    Note *n;
    (void)c; (void)sender; (void)path; (void)iface; (void)ud;
    if (!strcmp(signal, "ActionInvoked")) {
        const char *action = NULL;
        g_variant_get(params, "(u&s)", &id, &action);
        n = note_by_id(id);
        if (n) {
            char *jid = g_strdup(n->jid);
            tray_show_window();
            buddy_open(jid);
            g_free(jid);
        }
    } else if (!strcmp(signal, "NotificationClosed")) {
        guint32 reason = 0;
        g_variant_get(params, "(uu)", &id, &reason);
        n = note_by_id(id);
        if (n) {
            /* cerrado (por tiempo o a mano): el próximo empieza de nuevo */
            n->id = 0;
            n->count = 0;
        }
    }
}

static void on_bus(GObject *src, GAsyncResult *res, gpointer ud)
{
    GError *e = NULL;
    (void)src; (void)ud;
    N.bus = g_bus_get_finish(res, &e);
    if (!N.bus) {
        g_warning("no hay bus de sesión para los avisos: %s", e ? e->message : "?");
        g_clear_error(&e);
        N.failed = TRUE;
        return;
    }
    N.sub_action = g_dbus_connection_signal_subscribe(N.bus, NOTIFY_NAME, NOTIFY_IFACE,
        "ActionInvoked", NOTIFY_PATH, NULL, G_DBUS_SIGNAL_FLAGS_NONE, on_signal,
        NULL, NULL);
    N.sub_closed = g_dbus_connection_signal_subscribe(N.bus, NOTIFY_NAME, NOTIFY_IFACE,
        "NotificationClosed", NOTIFY_PATH, NULL, G_DBUS_SIGNAL_FLAGS_NONE, on_signal,
        NULL, NULL);
}

void notify_init(void)
{
    N.notes = g_hash_table_new_full(g_str_hash, g_str_equal, NULL, note_free);
    g_bus_get(G_BUS_TYPE_SESSION, NULL, on_bus, NULL);
}

/* ------------------------------------------------------------------ */

gboolean notify_muted(const char *jid)
{
    char *k = g_strconcat("mute:", jid, NULL);
    gboolean m = store_get_int(k, 0);
    g_free(k);
    return m;
}

void notify_set_muted(const char *jid, gboolean muted)
{
    char *k = g_strconcat("mute:", jid, NULL);
    store_set_int(k, muted);
    g_free(k);
    if (muted)
        notify_clear(jid);
}

/* avatar en un PNG para el aviso (el servidor de avisos lee un archivo) */
static char *avatar_file(const char *jid, const char *name, gboolean room)
{
    char *dir = g_build_filename(g_get_user_cache_dir(), "rhinochat", "notify", NULL);
    char *safe = g_strdup(jid), *p, *path;
    GdkPixbuf *pb;
    for (p = safe; *p; p++)
        if (!g_ascii_isalnum(*p) && *p != '.' && *p != '@' && *p != '-')
            *p = '_';
    g_mkdir_with_parents(dir, 0700);
    path = g_strdup_printf("%s/%s.png", dir, safe);
    pb = room ? avatar_get_room(jid, name, 64) : avatar_get(jid, name, 64);
    if (!pb || !gdk_pixbuf_save(pb, path, "png", NULL, NULL)) {
        g_free(path);
        path = NULL;
    }
    if (pb)
        g_object_unref(pb);
    g_free(dir);
    g_free(safe);
    return path;
}

/* el sonido que viene con RhinoChat (instalado o al lado del ejecutable,
   para cuando se corre desde el código) */
char *notify_default_sound(void)
{
    char *self = g_file_read_link("/proc/self/exe", NULL);
    char *dir = self ? g_path_get_dirname(self) : NULL;
    char *cand[3], *r = NULL;
    int i;
    cand[0] = g_build_filename(RHINO_DATADIR, "rhinochat", "sounds", SOUND_FILE, NULL);
    cand[1] = dir ? g_build_filename(dir, "data", "sounds", SOUND_FILE, NULL) : NULL;
    cand[2] = g_strdup("data/sounds/" SOUND_FILE);
    for (i = 0; i < 3; i++) {
        if (!r && cand[i] && g_file_test(cand[i], G_FILE_TEST_IS_REGULAR))
            r = g_strdup(cand[i]);
        g_free(cand[i]);
    }
    g_free(dir);
    g_free(self);
    return r;
}

static void play_sound(void)
{
    char *f = store_get_str("notify_sound_file");
    char *def = NULL;
    const char *file;
    if (!(f && *f && g_file_test(f, G_FILE_TEST_EXISTS)))
        def = notify_default_sound();
    file = def ? def : f;
    char *prog = NULL;
    if (file && g_file_test(file, G_FILE_TEST_EXISTS)) {
        if ((prog = g_find_program_in_path("paplay")) ||
            (prog = g_find_program_in_path("aplay"))) {
            char *argv[] = { prog, (char *)file, NULL };
            g_spawn_async(NULL, argv, NULL,
                          G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL,
                          NULL, NULL, NULL, NULL);
        }
    }
    if (!prog)
        gdk_beep();
    g_free(prog);
    g_free(def);
    g_free(f);
}

static void on_notify_reply(GObject *src, GAsyncResult *res, gpointer ud)
{
    char *jid = ud;
    GError *e = NULL;
    GVariant *r = g_dbus_connection_call_finish(G_DBUS_CONNECTION(src), res, &e);
    if (r) {
        Note *n = g_hash_table_lookup(N.notes, jid);
        if (n)
            g_variant_get(r, "(u)", &n->id);
        g_variant_unref(r);
    } else {
        /* sin servicio de avisos (no hay xfce4-notifyd corriendo…) */
        g_message("aviso no mostrado: %s", e ? e->message : "?");
        g_clear_error(&e);
    }
    g_free(jid);
}

/* alguien escribió: name es el contacto o el grupo; sender, quién dentro
   del grupo (NULL en privado) */
void notify_message(const char *jid, const char *name, const char *sender,
                    const char *body, gboolean room)
{
    Note *n;
    char *summary, *text, *one, *nl, *esc, *icon;
    GVariantBuilder actions, hints;
    if (!jid || !store_get_int("notify_on", 1) || notify_muted(jid))
        return;
    if (store_get_int("notify_sound", 1))
        play_sound();
    if (!N.bus || N.failed)
        return;
    n = g_hash_table_lookup(N.notes, jid);
    if (!n) {
        n = g_new0(Note, 1);
        n->jid = g_strdup(jid);
        g_hash_table_insert(N.notes, n->jid, n);
    }
    n->count++;

    summary = n->count > 1 ? g_strdup_printf("%s (%d)", name, n->count) : g_strdup(name);
    if (store_get_int("notify_text", 1)) {
        one = media_preview(body);
        if (!one)
            one = g_strdup(body ? body : "");
        nl = strchr(one, '\n');
        if (nl)
            *nl = 0;
        if (g_utf8_strlen(one, -1) > 160) {
            char *cut = g_utf8_offset_to_pointer(one, 160);
            *cut = 0;
            text = g_strdup_printf("%s…", one);
        } else
            text = g_strdup(one);
        g_free(one);
    } else
        text = g_strdup(room ? _("New message in the group") : _("New message"));
    if (sender && *sender) {
        char *t = g_strdup_printf("%s: %s", sender, text);
        g_free(text);
        text = t;
    }
    /* el cuerpo admite un poco de markup: hay que escapar */
    esc = g_markup_escape_text(text, -1);
    icon = avatar_file(jid, name, room);

    g_variant_builder_init(&actions, G_VARIANT_TYPE("as"));
    g_variant_builder_add(&actions, "s", "default");
    g_variant_builder_add(&actions, "s", _("Open"));
    g_variant_builder_init(&hints, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&hints, "{sv}", "desktop-entry", g_variant_new_string("rhinochat"));
    g_variant_builder_add(&hints, "{sv}", "category", g_variant_new_string("im.received"));
    g_variant_builder_add(&hints, "{sv}", "urgency", g_variant_new_byte(1));
    if (icon)
        g_variant_builder_add(&hints, "{sv}", "image-path", g_variant_new_string(icon));

    g_dbus_connection_call(N.bus, NOTIFY_NAME, NOTIFY_PATH, NOTIFY_IFACE, "Notify",
        g_variant_new("(susssasa{sv}i)", "RhinoChat", n->id,
                      icon ? icon : "rhinochat", summary, esc, &actions, &hints, -1),
        G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, 5000, NULL,
        on_notify_reply, g_strdup(jid));
    g_free(summary);
    g_free(text);
    g_free(esc);
    g_free(icon);
}

/* se leyó la conversación: el aviso ya no hace falta */
void notify_clear(const char *jid)
{
    Note *n;
    if (!N.notes || !jid || !(n = g_hash_table_lookup(N.notes, jid)))
        return;
    if (n->id && N.bus)
        g_dbus_connection_call(N.bus, NOTIFY_NAME, NOTIFY_PATH, NOTIFY_IFACE,
                               "CloseNotification", g_variant_new("(u)", n->id),
                               NULL, G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL, NULL);
    g_hash_table_remove(N.notes, jid);
}

void notify_clear_all(void)
{
    GList *keys, *l;
    if (!N.notes)
        return;
    keys = g_hash_table_get_keys(N.notes);
    for (l = keys; l; l = l->next) {
        char *j = g_strdup(l->data);
        notify_clear(j);
        g_free(j);
    }
    g_list_free(keys);
}

/* ¿el texto nombra a nick? (para avisar en los grupos sólo si te nombran) */
gboolean notify_mentions(const char *body, const char *nick)
{
    char *b, *n, *p;
    gboolean hit = FALSE;
    if (!body || !nick || !*nick)
        return FALSE;
    b = g_utf8_casefold(body, -1);
    n = g_utf8_casefold(nick, -1);
    for (p = strstr(b, n); p && !hit; p = strstr(p + 1, n)) {
        /* palabra entera: "ana" no coincide en "banana" */
        gunichar before = p > b ? g_utf8_get_char(g_utf8_prev_char(p)) : ' ';
        gunichar after = g_utf8_get_char(p + strlen(n));
        hit = !g_unichar_isalnum(before) && !g_unichar_isalnum(after);
    }
    g_free(b);
    g_free(n);
    return hit;
}
