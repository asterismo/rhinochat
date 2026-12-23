/*
 * RhinoChat - ui_buddy.c: ventana única de la aplicación.
 *
 *   +------------------------------------------------------+
 *   | RhinoChat  Contactos  Grupos  Ayuda                     |
 *   +-------------------+----------------------------------+
 *   | [Contactos|Grupos]| [bob] [astro@conference]         |
 *   | (o) bob           |   globos de la conversación      |
 *   | (o) ana  (2)      |                                  |
 *   | [Disponible  v]   |   entrada de texto        Enviar |
 *   +-------------------+----------------------------------+
 *
 * La disposición es fija a propósito: no hay ventanas separadas.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include <math.h>
#include "search.h"
#include "ui.h"
#include "backup.h"
#include "store.h"
#include "avatar.h"
#include "media.h"
#include "i18n.h"

enum {
    COL_ICON,
    COL_MARKUP,
    COL_JID,      /* NULL en filas de grupo del roster */
    COL_RANK,
    COL_SORTNAME,
    COL_ISGROUP,
    COL_BG,       /* fondo según la actividad reciente (o NULL) */
    N_COLS
};

enum { G_ICON, G_MARKUP, G_JID, G_SORT, G_BG, G_NCOLS };
enum { R_ICON, R_MARKUP, R_JID, R_TIME, R_BG, R_CLOSE, R_NCOLS };

/* sombreado según la actividad: mensajes de la última hora. Grupos en
   verde y conversaciones privadas en celeste (los colores se eligen en
   Preferencias) */
#define ACTIVITY_WINDOW 3600
#define ACTIVITY_FULL   30     /* grupos: con esta cantidad, el color al máximo */
#define ACTIVITY_FULL_CHAT 15  /* privados: se escribe menos que en un grupo */
#define ACTIVITY_DEFAULT_COLOR "#8fd18f"
#define ACTIVITY_DEFAULT_CHAT_COLOR "#8fbfe8"

static char *activity_bg(const char *jid);

#define RECENT_MAX 60

#define DEFAULT_GROUP N_("Contacts")

typedef struct {
    char *bare, *name, *group, *sub;
    int unread;
    int acct;            /* cuenta que lo tiene en el roster */
    GtkTreeIter iter;
} Contact;

typedef struct {
    char *room, *name, *nick;
    gboolean autojoin;
    int unread;
    GtkTreeIter iter;
} Room;

static struct {
    GtkWidget *win, *tree, *paned, *side_nb;
    GtkWidget *tab_contacts, *tab_groups, *tab_recent;
    GtkTreeStore *store;
    GtkTreeModel *filter;
    GHashTable *contacts;   /* bare -> Contact* */
    GHashTable *groups;     /* grupo del roster -> GtkTreeIter* */
    GHashTable *collapsed;
    /* lista de grupos (salas) */
    GtkWidget *rtree;
    GtkListStore *rstore;
    GHashTable *rooms;      /* room -> Room* */
    /* recientes */
    GtkWidget *ctree;
    GtkListStore *cstore;
    GHashTable *unread;     /* bare -> no leídos (también desconocidos) */
    GHashTable *mentions;   /* sala -> veces que te nombraron sin leer */
    GHashTable *acked;      /* bare -> no leídos ya "vistos" en la bandeja */
    guint recent_idle;
    GtkTreeViewColumn *close_col;
    GtkWidget *undo_bar, *undo_label;
    char *undo_jid;         /* última conversación cerrada (para deshacer) */
    char *undo_prev;        /* lo que había guardado antes de cerrarla */
    gboolean undo_was_open;
    guint undo_timer;
    GtkWidget *status_combo, *search_entry, *state_label, *offline_btn;
    GtkWidget *volume_btn;
    gboolean volume_sync;
    GtkWidget *mi_add, *mi_newmsg, *mi_join, *mi_offline;
    GtkTreeModel *rfilter;  /* grupos filtrados por la búsqueda */
    char *search;           /* texto de búsqueda (casefold) o NULL */
    int combo_last;         /* para volver tras "Mensaje de estado…" */
    int tab_before_search;  /* pestaña que estaba antes de buscar */
    gboolean show_offline;
    gboolean updating;
} B;

static const PresenceShow combo_shows[] = {
    SHOW_AVAILABLE, SHOW_AWAY, SHOW_XA, SHOW_DND, SHOW_OFFLINE
};
#define N_COMBO G_N_ELEMENTS(combo_shows)

static void update_tab_labels(void);

/* ------------------------------------------------------------------ */
/* puntos de estado (selector de abajo)                                */

static GdkPixbuf *make_dot(guint32 rgb, gboolean ring)
{
    const int sz = 14;
    const double r = 5.5, cx = sz / 2.0, cy = sz / 2.0;
    GdkPixbuf *pb = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, sz, sz);
    guchar *px = gdk_pixbuf_get_pixels(pb);
    int stride = gdk_pixbuf_get_rowstride(pb), x, y;
    for (y = 0; y < sz; y++)
        for (x = 0; x < sz; x++) {
            double dx = x + 0.5 - cx, dy = y + 0.5 - cy;
            double d = sqrt(dx * dx + dy * dy);
            double a = CLAMP(r + 0.5 - d, 0.0, 1.0);
            guchar *p = px + y * stride + x * 4;
            guint32 c = rgb;
            if (ring && d < r - 2.0)
                c = 0xffffff;
            p[0] = (c >> 16) & 0xff;
            p[1] = (c >> 8) & 0xff;
            p[2] = c & 0xff;
            p[3] = (guchar)(a * 255);
        }
    return pb;
}

GdkPixbuf *status_icon(PresenceShow s)
{
    static GdkPixbuf *icons[SHOW_CHAT + 1];
    if (!icons[0]) {
        icons[SHOW_OFFLINE]   = make_dot(0x9a9a9a, FALSE);
        icons[SHOW_DND]       = make_dot(0xcc2a2a, FALSE);
        icons[SHOW_XA]        = make_dot(0xe07b00, TRUE);
        icons[SHOW_AWAY]      = make_dot(0xe8b100, FALSE);
        icons[SHOW_AVAILABLE] = make_dot(0x3fa33f, FALSE);
        icons[SHOW_CHAT]      = make_dot(0x2f8f2f, FALSE);
    }
    return icons[CLAMP(s, SHOW_OFFLINE, SHOW_CHAT)];
}

/* ------------------------------------------------------------------ */
/* contactos                                                           */

static void contact_free(gpointer p)
{
    Contact *c = p;
    g_free(c->bare); g_free(c->name); g_free(c->group); g_free(c->sub);
    g_free(c);
}

gboolean buddy_is_contact(const char *bare)
{
    return bare && g_hash_table_contains(B.contacts, bare);
}

const char *buddy_display_name(const char *bare)
{
    static char buf[256];
    Contact *c = bare ? g_hash_table_lookup(B.contacts, bare) : NULL;
    const char *at;
    if (c && c->name && *c->name)
        return c->name;
    if (bare && groups_has(bare))
        return groups_name(bare);
    if (!bare)
        return "";
    at = strchr(bare, '@');
    if (at && at != bare) {
        g_strlcpy(buf, bare, MIN((gsize)(at - bare) + 1, sizeof buf));
        return buf;
    }
    return bare;
}

/* nombre + contador; en negrita si hay mensajes sin leer */
/* con varias cuentas, un puntito del color de la cuenta antes del nombre */
char *buddy_account_mark(const char *jid)
{
    if (app_account_n() < 2)
        return g_strdup("");
    return g_strdup_printf("<span foreground=\"%s\">\342\227\217</span> ",
                           app_account_color(core_account_for(jid)));
}

static char *name_markup_j(const char *jid, const char *name, int unread)
{
    char *esc = g_markup_escape_text(name, -1), *r;
    char *mark = buddy_account_mark(jid);
    if (unread > 0)
        r = g_strdup_printf("%s<b>%s</b>  <span background=\"#d9342b\" "
                            "foreground=\"white\" weight=\"bold\"> %d </span>",
                            mark, esc, unread);
    else
        r = g_strdup_printf("%s%s", mark, esc);
    g_free(esc);
    g_free(mark);
    return r;
}

/* ¿el nombre o la dirección coinciden con la búsqueda de abajo? */
static gboolean search_match(const char *name, const char *jid)
{
    gboolean ok = FALSE;
    char *cf;
    if (!B.search)
        return TRUE;
    if (name) {
        cf = g_utf8_casefold(name, -1);
        ok = strstr(cf, B.search) != NULL;
        g_free(cf);
    }
    if (!ok && jid) {
        /* la dirección completa solo si se escribe una "@"; si no, solo la
           parte del usuario (todas comparten el servidor y "ca" coincidiría
           con "localhost") */
        const char *at = strchr(jid, '@');
        char *part = strchr(B.search, '@') || !at ? g_strdup(jid)
                                                  : g_strndup(jid, at - jid);
        cf = g_utf8_casefold(part, -1);
        ok = strstr(cf, B.search) != NULL;
        g_free(cf);
        g_free(part);
    }
    return ok;
}

/* segunda línea de un contacto: estado, autorización pendiente… */
static char *contact_second(Contact *c, PresenceShow show, const char *status)
{
    if (status && *status) {
        char *one = g_strdup(status), *nl = strchr(one, '\n'), *r;
        if (nl)
            *nl = 0;
        r = g_markup_escape_text(one, -1);
        g_free(one);
        return r;
    }
    if (c && c->sub && (!strcmp(c->sub, "none") || !strcmp(c->sub, "from")))
        return g_strdup(_("waiting for authorization"));
    if (show != SHOW_AVAILABLE)
        return g_strdup(core_show_label(show));
    return NULL;
}

static void update_row(Contact *c)
{
    const char *status = NULL;
    PresenceShow show = core_best_presence(c->bare, &status);
    const char *dname = buddy_display_name(c->bare);
    char *name = name_markup_j(c->bare, dname, c->unread);
    char *second = NULL, *markup, *sortname;
    GdkPixbuf *pb;

    second = contact_second(c, show, status);
    markup = second
        ? g_strdup_printf("%s\n<small><span foreground=\"#808080\">%s</span></small>",
                          name, second)
        : g_strdup(name);
    sortname = g_utf8_casefold(dname, -1);
    pb = avatar_get_status(c->bare, dname, LIST_AVATAR, show);
    {
        char *bg = activity_bg(c->bare);
        gtk_tree_store_set(B.store, &c->iter, COL_ICON, pb, COL_MARKUP, markup,
                           COL_RANK, (int)show, COL_SORTNAME, sortname,
                           COL_BG, bg, -1);
        g_free(bg);
    }
    g_object_unref(pb);
    g_free(name); g_free(second); g_free(markup); g_free(sortname);
}

/* título de un grupo del roster con su flechita (sin la columna de
   expansores de GTK, que dejaba mucho espacio a la izquierda) */
static char *group_markup(const char *group, gboolean collapsed)
{
    char *esc = g_markup_escape_text(group, -1);
    char *m = g_strdup_printf("<span foreground=\"#555555\"><b>%s  %s</b></span>",
                              collapsed ? "\u25b8" : "\u25be", esc);
    g_free(esc);
    return m;
}

static GtkTreeIter *group_iter(const char *group)
{
    GtkTreeIter *it = g_hash_table_lookup(B.groups, group);
    if (!it) {
        char *markup = group_markup(group, g_hash_table_contains(B.collapsed, group));
        char *sortname = g_utf8_casefold(group, -1);
        it = g_new(GtkTreeIter, 1);
        gtk_tree_store_append(B.store, it, NULL);
        gtk_tree_store_set(B.store, it, COL_ICON, NULL, COL_MARKUP, markup,
                           COL_JID, NULL, COL_RANK, 0,
                           COL_SORTNAME, sortname, COL_ISGROUP, TRUE, -1);
        g_hash_table_insert(B.groups, g_strdup(group), it);
        g_free(markup); g_free(sortname);
    }
    return it;
}

static void drop_group_if_empty(const char *group)
{
    GtkTreeIter *it = g_hash_table_lookup(B.groups, group);
    if (it && !gtk_tree_model_iter_has_child(GTK_TREE_MODEL(B.store), it)) {
        gtk_tree_store_remove(B.store, it);
        g_hash_table_remove(B.groups, group);
    }
}

static void refilter(void)
{
    GHashTableIter hi;
    gpointer k, v;
    gtk_tree_model_filter_refilter(GTK_TREE_MODEL_FILTER(B.filter));
    if (B.rfilter)
        gtk_tree_model_filter_refilter(GTK_TREE_MODEL_FILTER(B.rfilter));
    g_hash_table_iter_init(&hi, B.groups);
    while (g_hash_table_iter_next(&hi, &k, &v)) {
        GtkTreeIter fit;
        if (g_hash_table_contains(B.collapsed, k) && !B.search)
            continue;
        if (gtk_tree_model_filter_convert_child_iter_to_iter(
                GTK_TREE_MODEL_FILTER(B.filter), &fit, v)) {
            GtkTreePath *p = gtk_tree_model_get_path(B.filter, &fit);
            gtk_tree_view_expand_row(GTK_TREE_VIEW(B.tree), p, FALSE);
            gtk_tree_path_free(p);
        }
    }
}

void buddy_roster_item(const char *bare, const char *name,
                       const char *group, const char *sub)
{
    Contact *c = g_hash_table_lookup(B.contacts, bare);
    const char *grp = (group && *group) ? group : _(DEFAULT_GROUP);
    int unread = 0;

    if (c && g_strcmp0(c->group, grp)) {
        char *old = g_strdup(c->group);
        unread = c->unread;
        gtk_tree_store_remove(B.store, &c->iter);
        drop_group_if_empty(old);
        g_free(old);
        g_hash_table_remove(B.contacts, bare);
        c = NULL;
    }
    if (!c) {
        c = g_new0(Contact, 1);
        c->bare = g_strdup(bare);
        c->group = g_strdup(grp);
        c->unread = unread;
        gtk_tree_store_append(B.store, &c->iter, group_iter(grp));
        gtk_tree_store_set(B.store, &c->iter, COL_JID, bare,
                           COL_ISGROUP, FALSE, -1);
        g_hash_table_insert(B.contacts, c->bare, c);
    }
    g_free(c->name);
    c->name = g_strdup(name);
    g_free(c->sub);
    c->sub = g_strdup(sub);
    c->acct = core_account_current();
    core_account_bind(bare, c->acct);
    update_row(c);
    refilter();
    chat_presence_changed(bare);
    chat_contact_known(bare);
    chat_contacts_changed();
    buddy_recent_changed();
}

void buddy_roster_removed(const char *bare)
{
    Contact *c = g_hash_table_lookup(B.contacts, bare);
    char *grp;
    if (!c)
        return;
    grp = g_strdup(c->group);
    gtk_tree_store_remove(B.store, &c->iter);
    g_hash_table_remove(B.contacts, bare);
    drop_group_if_empty(grp);
    g_free(grp);
    refilter();
    chat_contacts_changed();
    buddy_recent_changed();
}

void buddy_blocklist_changed(void)
{
    dialog_blocked_refresh();
    chat_contacts_changed();
    buddy_recent_changed();
}

void buddy_presence_changed(const char *bare)
{
    Contact *c = g_hash_table_lookup(B.contacts, bare);
    if (c) {
        update_row(c);
        refilter();
    }
    chat_presence_changed(bare);
    profile_presence_changed(bare);
    buddy_recent_changed();
}

void buddy_clear(void)
{
    g_hash_table_remove_all(B.contacts);
    g_hash_table_remove_all(B.groups);
    gtk_tree_store_clear(B.store);
}

/* al (re)conectar una cuenta se borran sólo sus contactos: el roster
   completo llega enseguida */
void buddy_clear_account(int i)
{
    GHashTableIter it;
    gpointer k, v;
    GPtrArray *gone = g_ptr_array_new_with_free_func(g_free);
    guint n;
    g_hash_table_iter_init(&it, B.contacts);
    while (g_hash_table_iter_next(&it, &k, &v))
        if (((Contact *)v)->acct == i)
            g_ptr_array_add(gone, g_strdup(k));
    for (n = 0; n < gone->len; n++) {
        Contact *c = g_hash_table_lookup(B.contacts, gone->pdata[n]);
        char *grp = g_strdup(c->group);
        gtk_tree_store_remove(B.store, &c->iter);
        g_hash_table_remove(B.contacts, gone->pdata[n]);
        drop_group_if_empty(grp);
        g_free(grp);
    }
    g_ptr_array_free(gone, TRUE);
    if (n)
        buddy_recent_changed();
}

/* el sombreado de actividad se apaga solo con el tiempo: repintar cada
   tanto aunque no lleguen mensajes */
static gboolean activity_tick(gpointer ud)
{
    GHashTableIter it;
    gpointer k, v;
    (void)ud;
    if (!store_get_int("activity_shade", 1) && !store_get_int("activity_shade_chat", 1))
        return TRUE;
    g_hash_table_iter_init(&it, B.rooms);
    while (g_hash_table_iter_next(&it, &k, &v))
        groups_update(k);
    g_hash_table_iter_init(&it, B.contacts);
    while (g_hash_table_iter_next(&it, &k, &v))
        update_row(v);
    buddy_recent_changed();
    return TRUE;
}

/* cambiaron las preferencias de la barra lateral */
void buddy_style_changed(void)
{
    GHashTableIter it;
    gpointer k, v;
    if (!B.rooms)
        return;
    g_hash_table_iter_init(&it, B.rooms);
    while (g_hash_table_iter_next(&it, &k, &v))
        groups_update(k);
    g_hash_table_iter_init(&it, B.contacts);
    while (g_hash_table_iter_next(&it, &k, &v))
        update_row(v);
    buddy_recent_changed();
}

/* se agregó, quitó o cambió una cuenta: las marcas de color cambian */
void buddy_accounts_changed(void)
{
    GHashTableIter it;
    gpointer k, v;
    if (!B.contacts)
        return;
    g_hash_table_iter_init(&it, B.contacts);
    while (g_hash_table_iter_next(&it, &k, &v))
        update_row(v);
    g_hash_table_iter_init(&it, B.rooms);
    while (g_hash_table_iter_next(&it, &k, &v))
        groups_update(k);
    buddy_recent_changed();
    dialog_accounts_refresh();
    chat_accounts_changed();
}

/* ------------------------------------------------------------------ */
/* grupos (salas)                                                      */

static void room_free(gpointer p)
{
    Room *r = p;
    g_free(r->room); g_free(r->name); g_free(r->nick);
    g_free(r);
}

gboolean groups_has(const char *room)
{
    return room && B.rooms && g_hash_table_contains(B.rooms, room);
}

const char *groups_name(const char *room)
{
    static char buf[256];
    Room *r = room ? g_hash_table_lookup(B.rooms, room) : NULL;
    const char *at;
    if (r && r->name && *r->name)
        return r->name;
    at = room ? strchr(room, '@') : NULL;
    if (at) {
        g_strlcpy(buf, room, MIN((gsize)(at - room) + 1, sizeof buf));
        return buf;
    }
    return room ? room : "";
}

/* segunda línea de una sala: tema o cantidad de participantes */
static char *room_second(const char *room)
{
    const char *subj = core_muc_subject(room);
    if (!core_muc_joined(room))
        return g_strdup(_("you are not in"));
    if (subj && *subj) {
        char *one = g_strdup(subj), *nl = strchr(one, '\n'), *r;
        if (nl)
            *nl = 0;
        r = g_markup_escape_text(one, -1);
        g_free(one);
        return r;
    }
    return g_strdup_printf(ngettext("%d participant", "%d participants",
                                    core_muc_count(room)), core_muc_count(room));
}

/* fondo de la fila de una sala: el color elegido mezclado con el fondo
   de la lista, más fuerte cuanto más mensajes hubo en la última hora.
   NULL si no hubo actividad o el sombreado está apagado. */
static char *activity_bg(const char *jid)
{
    int n;
    double level, a;
    GdkColor c, base;
    char *s;
    GtkWidget *w = B.ctree ? B.ctree : B.win;
    gboolean room = groups_has(jid);
    if (!store_get_int(room ? "activity_shade" : "activity_shade_chat", 1) ||
        !app_account_for(jid))
        return NULL;
    n = history_count_since(app_account_for(jid), jid,
                            g_get_real_time() / G_USEC_PER_SEC - ACTIVITY_WINDOW);
    if (n <= 0)
        return NULL;
    s = store_get_str(room ? "activity_color" : "activity_color_chat");
    if (!s || !gdk_color_parse(s, &c))
        gdk_color_parse(room ? ACTIVITY_DEFAULT_COLOR : ACTIVITY_DEFAULT_CHAT_COLOR, &c);
    g_free(s);
    base = w && gtk_widget_get_style(w) ? gtk_widget_get_style(w)->base[GTK_STATE_NORMAL]
                                        : (GdkColor){ 0, 0xffff, 0xffff, 0xffff };
    /* escala logarítmica: 1 mensaje apenas se nota, 5 ya bastante, 30 o
       más al máximo; así se ven las diferencias entre grupos */
    level = MIN(1.0, log1p(n) / log1p(room ? ACTIVITY_FULL : ACTIVITY_FULL_CHAT));
    a = 0.08 + 0.67 * level;
    return g_strdup_printf("#%02x%02x%02x",
        (int)(((base.red >> 8) * (1 - a)) + (c.red >> 8) * a),
        (int)(((base.green >> 8) * (1 - a)) + (c.green >> 8) * a),
        (int)(((base.blue >> 8) * (1 - a)) + (c.blue >> 8) * a));
}

static GdkPixbuf *room_icon(const char *room)
{
    GdkPixbuf *pb = avatar_get_room_badge(room, groups_name(room), LIST_AVATAR);
    if (!core_muc_joined(room)) {
        GdkPixbuf *dim = gdk_pixbuf_copy(pb);
        gdk_pixbuf_saturate_and_pixelate(pb, dim, 0.2, FALSE);
        g_object_unref(pb);
        pb = dim;
    }
    return pb;
}

void groups_update(const char *room)
{
    Room *r = g_hash_table_lookup(B.rooms, room);
    char *name, *second, *markup, *sortname;
    GdkPixbuf *pb;
    if (!r)
        return;
    name = name_markup_j(room, groups_name(room), r->unread);
    second = room_second(room);
    markup = g_strdup_printf("%s\n<small><span foreground=\"#808080\">%s</span></small>",
                             name, second);
    sortname = g_utf8_casefold(groups_name(room), -1);
    pb = room_icon(room);
    {
        char *bg = activity_bg(room);
        gtk_list_store_set(B.rstore, &r->iter, G_ICON, pb, G_MARKUP, markup,
                           G_JID, room, G_SORT, sortname, G_BG, bg, -1);
        g_free(bg);
    }
    buddy_recent_changed();
    g_object_unref(pb);
    g_free(name); g_free(second); g_free(markup); g_free(sortname);
}

void groups_add(const char *room, const char *name, const char *nick,
                gboolean autojoin, gboolean save)
{
    Room *r = g_hash_table_lookup(B.rooms, room);
    if (!r) {
        r = g_new0(Room, 1);
        r->room = g_strdup(room);
        gtk_list_store_append(B.rstore, &r->iter);
        g_hash_table_insert(B.rooms, r->room, r);
    }
    if (name && *name) {
        g_free(r->name);
        r->name = g_strdup(name);
    }
    if (nick && *nick) {
        g_free(r->nick);
        r->nick = g_strdup(nick);
    }
    r->autojoin = autojoin;
    if (save)
        store_room_set(room, r->nick, r->name, autojoin, app_account_for(room));
    groups_update(room);
}

/* se quitó una cuenta: sus grupos salen de la lista (quedan guardados
   con la cuenta, por si se vuelve a agregar) */
void groups_forget_account(int i)
{
    GHashTableIter it;
    gpointer k, v;
    GPtrArray *gone = g_ptr_array_new_with_free_func(g_free);
    guint n;
    g_hash_table_iter_init(&it, B.rooms);
    while (g_hash_table_iter_next(&it, &k, &v))
        if (core_account_lookup(k) == i)
            g_ptr_array_add(gone, g_strdup(k));
    for (n = 0; n < gone->len; n++) {
        Room *r = g_hash_table_lookup(B.rooms, gone->pdata[n]);
        gtk_list_store_remove(B.rstore, &r->iter);
        g_hash_table_remove(B.rooms, gone->pdata[n]);
    }
    g_ptr_array_free(gone, TRUE);
    update_tab_labels();
}

void groups_forget(const char *room)
{
    Room *r = g_hash_table_lookup(B.rooms, room);
    if (!r)
        return;
    core_muc_forget(room);
    core_bookmark_remove(room);
    store_room_remove(room);
    chat_close(room);
    gtk_list_store_remove(B.rstore, &r->iter);
    g_hash_table_remove(B.rooms, room);
    update_tab_labels();
    buddy_recent_changed();
}

void groups_bookmark(const char *room, const char *name, const char *nick,
                     gboolean autojoin, gboolean removed)
{
    if (removed) {
        /* lo sacaron desde otro dispositivo */
        if (groups_has(room) && !core_muc_joined(room)) {
            Room *r = g_hash_table_lookup(B.rooms, room);
            store_room_remove(room);
            gtk_list_store_remove(B.rstore, &r->iter);
            g_hash_table_remove(B.rooms, room);
        }
        return;
    }
    /* el marcador es de la cuenta que lo trajo */
    core_account_bind(room, core_account_current());
    groups_add(room, name, nick, autojoin, TRUE);
    if (autojoin && !core_muc_joined(room)) {
        Room *r = g_hash_table_lookup(B.rooms, room);
        char *def = app_default_nick();
        core_muc_join(room, r->nick ? r->nick : def, NULL);
        g_free(def);
    }
}

/* al iniciar: los grupos guardados localmente; los "autojoin" quedan
   registrados en el núcleo y entran al conectar */
void groups_load_local(void)
{
    GList *l, *rooms = store_rooms();
    char *def = app_default_nick();
    for (l = rooms; l; l = l->next) {
        StoreRoom *sr = l->data;
        /* de antes de las varias cuentas: de la primera */
        int i = sr->account ? app_account_index(sr->account) : 0;
        if (i < 0 || !core_account_jid(i))
            continue;   /* de una cuenta que se quitó */
        core_account_bind(sr->room, i);
        groups_add(sr->room, sr->name, sr->nick, sr->autojoin, FALSE);
        if (sr->autojoin)
            core_muc_join(sr->room, sr->nick ? sr->nick : def, NULL);
    }
    store_rooms_free(rooms);
    g_free(def);
}

/* ------------------------------------------------------------------ */
/* no leídos                                                           */

static void update_tab_labels(void)
{
    GHashTableIter it;
    gpointer k, v;
    int nc = 0, ng = 0;
    char *m;
    g_hash_table_iter_init(&it, B.contacts);
    while (g_hash_table_iter_next(&it, &k, &v))
        nc += ((Contact *)v)->unread ? 1 : 0;
    g_hash_table_iter_init(&it, B.rooms);
    while (g_hash_table_iter_next(&it, &k, &v))
        ng += ((Room *)v)->unread ? 1 : 0;
    /* Contactos y Grupos son íconos: al lado, solo el número */
    m = nc ? g_strdup_printf("<b>%d</b>", nc) : g_strdup("");
    gtk_label_set_markup(GTK_LABEL(B.tab_contacts), m);
    g_free(m);
    m = ng ? g_strdup_printf("<b>%d</b>", ng) : g_strdup("");
    gtk_label_set_markup(GTK_LABEL(B.tab_groups), m);
    g_free(m);
    tray_set_unread(buddy_alert_count());
    {
        int nr = g_hash_table_size(B.unread);
        m = nr ? g_strdup_printf(_("<b>Recent (%d)</b>"), nr)
               : g_strdup(_("Recent"));
        gtk_label_set_markup(GTK_LABEL(B.tab_recent), m);
        g_free(m);
    }
}

/* el globito de la bandeja: los mensajes privados sin leer y, en los
   grupos, sólo las veces que te nombraron (o todo, si se pidió avisar de
   todo en los grupos). No cuenta lo silenciado ni lo ya despejado con
   "Limpiar avisos" */
int buddy_alert_count(void)
{
    GHashTableIter it;
    gpointer k, v;
    int total = 0;
    g_hash_table_iter_init(&it, B.unread);
    while (g_hash_table_iter_next(&it, &k, &v)) {
        int n;
        if (groups_has(k) || notify_muted(k))
            continue;
        n = GPOINTER_TO_INT(v) -
            GPOINTER_TO_INT(g_hash_table_lookup(B.acked, k));
        total += MAX(n, 0);
    }
    g_hash_table_iter_init(&it, B.mentions);
    while (g_hash_table_iter_next(&it, &k, &v))
        if (!notify_muted(k))
            total += GPOINTER_TO_INT(v);
    return total;
}

/* un mensaje de grupo que merece aviso (te nombran) */
void buddy_room_alert(const char *room)
{
    int n = GPOINTER_TO_INT(g_hash_table_lookup(B.mentions, room)) + 1;
    g_hash_table_replace(B.mentions, g_strdup(room), GINT_TO_POINTER(n));
    update_tab_labels();
}

/* "Limpiar avisos": pone la bandeja en cero y cierra los avisos de
   escritorio, pero no marca nada como leído (no se manda ningún "visto"
   y las conversaciones siguen en negrita) */
void buddy_clear_alerts(void)
{
    GHashTableIter it;
    gpointer k, v;
    g_hash_table_remove_all(B.mentions);
    g_hash_table_iter_init(&it, B.unread);
    while (g_hash_table_iter_next(&it, &k, &v))
        g_hash_table_replace(B.acked, g_strdup(k), v);
    notify_clear_all();
    update_tab_labels();
}

static void volume_tooltip(void)
{
    int v = notify_volume();
    char *t = v ? g_strdup_printf(_("Notification sound volume: %d%%"), v)
                : g_strdup(_("Notification sound muted"));
    gtk_widget_set_tooltip_text(B.volume_btn, t);
    g_free(t);
}

static void on_volume(GtkScaleButton *b, gdouble v, gpointer ud)
{
    (void)b; (void)ud;
    if (B.volume_sync)
        return;
    notify_set_volume((int)(v * 100 + 0.5), TRUE);
    volume_tooltip();
}

/* el volumen cambió desde otro lado (bandeja, preferencias) */
void buddy_volume_changed(void)
{
    if (!B.volume_btn)
        return;
    B.volume_sync = TRUE;
    gtk_scale_button_set_value(GTK_SCALE_BUTTON(B.volume_btn), notify_volume() / 100.0);
    B.volume_sync = FALSE;
    volume_tooltip();
}

int buddy_get_unread(const char *bare)
{
    return GPOINTER_TO_INT(g_hash_table_lookup(B.unread, bare));
}

void buddy_set_unread(const char *bare, int n)
{
    Contact *c = g_hash_table_lookup(B.contacts, bare);
    Room *r = g_hash_table_lookup(B.rooms, bare);
    if (n > 0)
        g_hash_table_replace(B.unread, g_strdup(bare), GINT_TO_POINTER(n));
    else {
        g_hash_table_remove(B.unread, bare);
        g_hash_table_remove(B.mentions, bare);
        g_hash_table_remove(B.acked, bare);
        notify_clear(bare);   /* leído: el aviso ya no hace falta */
    }
    buddy_recent_changed();
    if (c && c->unread != n) {
        c->unread = n;
        update_row(c);
        refilter(); /* con no leídos se muestra aunque esté desconectado */
    }
    if (r && r->unread != n) {
        r->unread = n;
        groups_update(bare);
    }
    update_tab_labels();
}

void buddy_avatar_changed(const char *bare)
{
    Contact *c = g_hash_table_lookup(B.contacts, bare);
    if (c)
        update_row(c);
    buddy_recent_changed();
}

/* ------------------------------------------------------------------ */
/* recientes: contactos y grupos mezclados, por último mensaje         */

static char *recent_time(gint64 ts)
{
    GDateTime *dt = g_date_time_new_from_unix_local(ts);
    GDateTime *now = g_date_time_new_now_local();
    int d = g_date_time_get_year(dt) * 400 + g_date_time_get_day_of_year(dt);
    int t = g_date_time_get_year(now) * 400 + g_date_time_get_day_of_year(now);
    char *r;
    if (d == t)
        r = g_date_time_format(dt, "%H:%M");
    else if (d == t - 1)
        r = g_strdup(_("yesterday"));
    else if (t - d < 7 && t > d)
        r = g_date_time_format(dt, "%a");      /* día abreviado, en el idioma del sistema */
    else
        r = g_date_time_format(dt, "%d/%m/%y");
    g_date_time_unref(dt);
    g_date_time_unref(now);
    return r;
}

typedef struct {
    char *peer, *sender, *body;
    gint64 ts;
    gboolean outgoing;
} RecentItem;

static void recent_item_free(gpointer p)
{
    RecentItem *r = p;
    g_free(r->peer); g_free(r->sender); g_free(r->body);
    g_free(r);
}

static int recent_newest(gconstpointer a, gconstpointer b)
{
    const RecentItem *x = *(RecentItem * const *)a, *y = *(RecentItem * const *)b;
    return x->ts < y->ts ? 1 : x->ts > y->ts ? -1 : 0;
}

static void recent_collect(const char *peer, gint64 ts, const char *sender,
                           gboolean outgoing, const char *body, gpointer ud)
{
    RecentItem *r = g_new0(RecentItem, 1);
    r->peer = g_strdup(peer);
    r->sender = g_strdup(sender);
    r->body = g_strdup(body);
    r->ts = ts;
    r->outgoing = outgoing;
    g_ptr_array_add(ud, r);
}

static void recent_header(const char *title)
{
    GtkTreeIter it;
    char *esc = g_markup_escape_text(title, -1);
    char *m = g_strdup_printf("<small><b><span foreground=\"#6b7a90\">%s</span></b></small>",
                              esc);
    gtk_list_store_append(B.cstore, &it);
    gtk_list_store_set(B.cstore, &it, R_ICON, NULL, R_MARKUP, m, R_JID, NULL,
                       R_TIME, NULL, -1);
    g_free(esc);
    g_free(m);
}

static void recent_add(const char *peer, GdkPixbuf *pb, const char *name,
                       const char *second, gboolean strong, const char *tmk,
                       gboolean can_close)
{
    GtkTreeIter it;
    char *markup = second && *second
        ? g_strdup_printf("%s\n<small><span foreground=\"%s\">%s</span></small>",
                          name, strong ? "#404040" : "#808080", second)
        : g_strdup(name);
    gtk_list_store_append(B.cstore, &it);
    {
        char *bg = peer ? activity_bg(peer) : NULL;
        gtk_list_store_set(B.cstore, &it, R_ICON, pb, R_MARKUP, markup,
                           R_JID, peer, R_TIME, tmk, R_BG, bg,
                           R_CLOSE, can_close, -1);
        g_free(bg);
    }
    g_free(markup);
}

/* fila con el último mensaje de una conversación o sala */
static void recent_row(RecentItem *ri)
{
    const char *peer = ri->peer, *sender = ri->sender, *body = ri->body;
    gboolean outgoing = ri->outgoing, room = groups_has(peer);
    int unread = GPOINTER_TO_INT(g_hash_table_lookup(B.unread, peer));
    const char *dname = buddy_display_name(peer);
    char *name = name_markup_j(peer, dname, unread), *one, *nl, *who, *esc;
    char *tm = recent_time(ri->ts), *tmk;
    GdkPixbuf *pb;

    /* primera línea del último mensaje, con quién lo dijo (los adjuntos
       como "Audio", "Imagen"…) */
    one = media_preview(body);
    if (!one)
        one = g_strdup(body ? body : "");
    nl = strchr(one, '\n');
    if (nl)
        *nl = 0;
    if (!strncmp(one, "/me ", 4))
        who = g_strdup_printf("* %s %s", outgoing ? "vos" :
                              (sender && *sender ? sender : dname), one + 4);
    else if (outgoing)
        who = g_strdup_printf(_("You: %s"), one);
    else if (room && sender && *sender)
        who = g_strdup_printf("%s: %s", sender, one);
    else
        who = g_strdup(one);
    esc = g_markup_escape_text(who, -1);
    tmk = g_strdup_printf("<small><span foreground=\"%s\">%s</span></small>",
                          unread ? "#d9342b" : "#909090", tm);
    pb = room ? room_icon(peer)
              : avatar_get_status(peer, dname, LIST_AVATAR,
                                  core_best_presence(peer, NULL));
    recent_add(peer, pb, name, esc, unread > 0, tmk, TRUE);
    g_object_unref(pb);
    g_free(name); g_free(one); g_free(who); g_free(esc);
    g_free(tm); g_free(tmk);
}

static int by_name(gconstpointer a, gconstpointer b)
{
    const char *x = *(const char * const *)a, *y = *(const char * const *)b;
    char *fx = g_utf8_collate_key(buddy_display_name(x), -1);
    char *fy = g_utf8_collate_key(buddy_display_name(y), -1);
    int r = strcmp(fx, fy);
    g_free(fx);
    g_free(fy);
    return r;
}

static int contacts_order(gconstpointer a, gconstpointer b)
{
    const char *x = *(const char * const *)a, *y = *(const char * const *)b;
    gboolean ox = core_best_presence(x, NULL) != SHOW_OFFLINE;
    gboolean oy = core_best_presence(y, NULL) != SHOW_OFFLINE;
    if (ox != oy)
        return ox ? -1 : 1;
    return by_name(a, b);
}

static void select_jid(GtkWidget *tree, GtkTreeModel *m, int col, const char *jid)
{
    GtkTreeIter it;
    GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(tree));
    if (!jid || !gtk_tree_model_get_iter_first(m, &it)) {
        gtk_tree_selection_unselect_all(sel);
        return;
    }
    do {
        char *j;
        gtk_tree_model_get(m, &it, col, &j, -1);
        if (!g_strcmp0(j, jid)) {
            gtk_tree_selection_select_iter(sel, &it);
            g_free(j);
            return;
        }
        g_free(j);
    } while (gtk_tree_model_iter_next(m, &it));
    gtk_tree_selection_unselect_all(sel);
}

/* conversaciones cerradas con la cruz: "closed:<jid>" guarda cuándo. Una
   conversación privada vuelve a aparecer con el próximo mensaje; una sala
   (que puede tener mucho movimiento) recién cuando se la abre de nuevo */
static char *closed_key(const char *jid)
{
    return g_strdup_printf("closed:%s", jid);
}

static gint64 closed_since(const char *jid)
{
    char *k = closed_key(jid), *v = store_get_str(k);
    gint64 t = v && *v ? g_ascii_strtoll(v, NULL, 10) : 0;
    g_free(v);
    g_free(k);
    return t;
}

static gboolean recent_hidden(const RecentItem *ri)
{
    gint64 t;
    if (B.search || !g_strcmp0(ri->peer, chat_current_peer()))
        return FALSE;
    t = closed_since(ri->peer);
    if (!t)
        return FALSE;
    return groups_has(ri->peer) || ri->ts <= t;
}

void buddy_unclose(const char *jid)
{
    char *k;
    if (!jid || !closed_since(jid))
        return;
    k = closed_key(jid);
    store_set_str(k, "");
    g_free(k);
    buddy_recent_changed();
}

static gboolean undo_expire(gpointer ud)
{
    (void)ud;
    B.undo_timer = 0;
    gtk_widget_hide(B.undo_bar);
    g_free(B.undo_jid);
    g_free(B.undo_prev);
    B.undo_jid = B.undo_prev = NULL;
    return FALSE;
}

static void on_undo(GtkButton *b, gpointer ud)
{
    char *k;
    (void)b; (void)ud;
    if (!B.undo_jid)
        return;
    k = closed_key(B.undo_jid);
    store_set_str(k, B.undo_prev ? B.undo_prev : "");
    g_free(k);
    if (B.undo_was_open)
        buddy_open(B.undo_jid);
    if (B.undo_timer)
        g_source_remove(B.undo_timer);
    undo_expire(NULL);
    buddy_recent_changed();
}

static void on_undo_dismiss(GtkButton *b, gpointer ud)
{
    (void)b; (void)ud;
    if (B.undo_timer)
        g_source_remove(B.undo_timer);
    undo_expire(NULL);
}

/* la cruz de una fila de Recientes */
static void recent_close(const char *jid)
{
    char *k = closed_key(jid), *now, *m, *esc;
    gboolean room = groups_has(jid);
    g_free(B.undo_jid);
    g_free(B.undo_prev);
    B.undo_jid = g_strdup(jid);
    B.undo_prev = store_get_str(k);
    B.undo_was_open = !g_strcmp0(jid, chat_current_peer());
    now = g_strdup_printf("%" G_GINT64_FORMAT, g_get_real_time() / G_USEC_PER_SEC);
    store_set_str(k, now);
    g_free(now);
    g_free(k);
    if (B.undo_was_open)
        chat_close(jid);
    /* las claves OMEMO: se vuelven a pedir la lista de dispositivos y los
       bundles nuevos, así la próxima vez se cifra para los que haya */
    if (!room && chat_uses_omemo(jid))
        core_omemo_flush(jid);
    esc = g_markup_escape_text(buddy_display_name(jid), -1);
    m = g_strdup_printf(_("Closed <b>%s</b>"), esc);
    gtk_label_set_markup(GTK_LABEL(B.undo_label), m);
    g_free(m);
    g_free(esc);
    gtk_widget_show(B.undo_bar);
    if (B.undo_timer)
        g_source_remove(B.undo_timer);
    B.undo_timer = g_timeout_add_seconds(10, undo_expire, NULL);
    buddy_recent_changed();
}

/* "Recientes" es el centro de la barra: salas y conversaciones privadas
   mezcladas por actividad, después las salas sin mensajes y al final la
   gente conectada que no apareció antes */
static gboolean recent_refresh(gpointer ud)
{
    GtkAdjustment *va;
    double vpos;
    GPtrArray *items = g_ptr_array_new_with_free_func(recent_item_free);
    GPtrArray *more = g_ptr_array_new();
    GHashTable *seen = g_hash_table_new(g_str_hash, g_str_equal);
    GHashTableIter hi;
    gpointer k, v;
    guint i;
    gboolean any;
    (void)ud;
    B.recent_idle = 0;
    if (!B.cstore)
        goto out;
    va = gtk_tree_view_get_vadjustment(GTK_TREE_VIEW(B.ctree));
    vpos = gtk_adjustment_get_value(va);
    gtk_list_store_clear(B.cstore);
    {
        /* de todas las cuentas, mezclado por fecha; cada conversación con la
           cuenta con que se habló */
        int a;
        for (a = 0; a < core_account_count(); a++) {
            guint from = items->len, j;
            if (!core_account_jid(a))
                continue;
            history_recent(core_account_jid(a), RECENT_MAX, recent_collect, items);
            for (j = from; j < items->len; j++) {
                RecentItem *ri = items->pdata[j];
                if (core_account_bound(ri->peer) < 0)
                    core_account_bind(ri->peer, a);
            }
        }
        g_ptr_array_sort(items, recent_newest);
        /* la misma dirección en dos cuentas: queda la más reciente */
        {
            GHashTable *dup = g_hash_table_new(g_str_hash, g_str_equal);
            for (i = 0; i < items->len; ) {
                RecentItem *ri = items->pdata[i];
                if (!g_hash_table_add(dup, ri->peer))
                    g_ptr_array_remove_index(items, i);
                else
                    i++;
            }
            g_hash_table_destroy(dup);
            while (items->len > RECENT_MAX)
                g_ptr_array_remove_index(items, items->len - 1);
        }
    }

    /* todo lo que tuvo actividad, salas y personas mezcladas, del más
       reciente al más viejo (las salas se distinguen por el avatar
       cuadrado con la insignia de personitas) */
    for (i = 0; i < items->len; i++) {
        RecentItem *ri = items->pdata[i];
        if (!search_match(buddy_display_name(ri->peer), ri->peer))
            continue;
        g_hash_table_add(seen, ri->peer);
        if (recent_hidden(ri))
            continue;
        recent_row(ri);
    }

    /* después, las salas guardadas sin mensajes todavía */
    any = FALSE;
    g_hash_table_iter_init(&hi, B.rooms);
    while (g_hash_table_iter_next(&hi, &k, &v))
        if (!g_hash_table_contains(seen, k) && search_match(groups_name(k), k))
            g_ptr_array_add(more, k);
    g_ptr_array_sort(more, by_name);
    for (i = 0; i < more->len; i++) {
        const char *room = more->pdata[i];
        Room *r = g_hash_table_lookup(B.rooms, room);
        char *name = name_markup_j(room, groups_name(room), r->unread);
        char *second = room_second(room);
        GdkPixbuf *pb = room_icon(room);
        if (!any)
            recent_header(_("Groups"));
        any = TRUE;
        recent_add(room, pb, name, second, FALSE, NULL, FALSE);
        g_object_unref(pb);
        g_free(name);
        g_free(second);
    }

    /* gente conectada (o todos, si se muestran los desconectados o se
       está buscando) */
    g_ptr_array_set_size(more, 0);
    g_hash_table_iter_init(&hi, B.contacts);
    while (g_hash_table_iter_next(&hi, &k, &v)) {
        Contact *c = v;
        if (g_hash_table_contains(seen, k) ||
            !search_match(buddy_display_name(k), k))
            continue;
        if (!B.show_offline && !B.search &&
            core_best_presence(c->bare, NULL) == SHOW_OFFLINE)
            continue;
        g_ptr_array_add(more, k);
    }
    g_ptr_array_sort(more, contacts_order);
    for (i = 0; i < more->len; i++) {
        Contact *c = g_hash_table_lookup(B.contacts, more->pdata[i]);
        const char *status = NULL;
        PresenceShow show = core_best_presence(c->bare, &status);
        const char *dname = buddy_display_name(c->bare);
        char *name = name_markup_j(c->bare, dname, c->unread);
        char *second = contact_second(c, show, status);
        GdkPixbuf *pb = avatar_get_status(c->bare, dname, LIST_AVATAR, show);
        if (i == 0)
            recent_header(B.show_offline || B.search ? _("Contacts") : _("Online"));
        recent_add(c->bare, pb, name, second, FALSE, NULL, FALSE);
        g_object_unref(pb);
        g_free(name);
        g_free(second);
    }

    /* la conversación abierta queda marcada; la posición se conserva */
    select_jid(B.ctree, GTK_TREE_MODEL(B.cstore), R_JID, chat_current_peer());
    gtk_adjustment_set_value(va, vpos);
out:
    g_hash_table_destroy(seen);
    g_ptr_array_free(more, TRUE);
    g_ptr_array_free(items, TRUE);
    return FALSE;
}

/* la conversación que se está viendo, marcada en la barra lateral */
void buddy_select(const char *jid)
{
    if (!B.ctree)
        return;
    select_jid(B.ctree, GTK_TREE_MODEL(B.cstore), R_JID, jid);
    if (B.rfilter)
        select_jid(B.rtree, B.rfilter, G_JID, jid);
}

void buddy_recent_changed(void)
{
    if (!B.recent_idle)
        B.recent_idle = g_idle_add(recent_refresh, NULL);
}

/* ------------------------------------------------------------------ */
/* filtro y orden de contactos                                         */

static gboolean contact_visible(GtkTreeModel *m, GtkTreeIter *it)
{
    int rank;
    char *jid;
    gboolean unread = FALSE;
    if (B.search) {
        char *sn;
        gboolean ok;
        gtk_tree_model_get(m, it, COL_SORTNAME, &sn, COL_JID, &jid, -1);
        ok = search_match(sn, jid);
        g_free(sn);
        g_free(jid);
        return ok;
    }
    if (B.show_offline)
        return TRUE;
    gtk_tree_model_get(m, it, COL_RANK, &rank, COL_JID, &jid, -1);
    if (jid) {
        Contact *c = g_hash_table_lookup(B.contacts, jid);
        unread = c && c->unread;   /* con mensajes sin leer, siempre visible */
        g_free(jid);
    }
    return rank != SHOW_OFFLINE || unread;
}

static gboolean visible_func(GtkTreeModel *m, GtkTreeIter *it, gpointer ud)
{
    gboolean isgroup;
    GtkTreeIter child;
    (void)ud;
    gtk_tree_model_get(m, it, COL_ISGROUP, &isgroup, -1);
    if (!isgroup)
        return contact_visible(m, it);
    if (gtk_tree_model_iter_children(m, &child, it))
        do {
            if (contact_visible(m, &child))
                return TRUE;
        } while (gtk_tree_model_iter_next(m, &child));
    return FALSE;
}

static int sort_func(GtkTreeModel *m, GtkTreeIter *a, GtkTreeIter *b,
                     gpointer ud)
{
    gboolean ga, gb;
    int ra, rb, r;
    char *na, *nb;
    (void)ud;
    gtk_tree_model_get(m, a, COL_ISGROUP, &ga, COL_RANK, &ra,
                       COL_SORTNAME, &na, -1);
    gtk_tree_model_get(m, b, COL_ISGROUP, &gb, COL_RANK, &rb,
                       COL_SORTNAME, &nb, -1);
    if (!ga && !gb && (ra != SHOW_OFFLINE) != (rb != SHOW_OFFLINE))
        r = (ra != SHOW_OFFLINE) ? -1 : 1;
    else
        r = g_strcmp0(na, nb);
    g_free(na);
    g_free(nb);
    return r;
}

/* ------------------------------------------------------------------ */
/* eventos de la lista de contactos                                    */

static char *jid_at_path(GtkTreeModel *m, GtkTreePath *path, int col)
{
    GtkTreeIter it;
    char *jid = NULL;
    if (gtk_tree_model_get_iter(m, &it, path))
        gtk_tree_model_get(m, &it, col, &jid, -1);
    return jid;
}

static void on_row_activated(GtkTreeView *tv, GtkTreePath *path,
                             GtkTreeViewColumn *col, gpointer ud)
{
    char *jid = jid_at_path(B.filter, path, COL_JID);
    (void)col; (void)ud;
    if (jid)
        chat_open(jid, TRUE);
    else if (gtk_tree_view_row_expanded(tv, path))
        gtk_tree_view_collapse_row(tv, path);
    else
        gtk_tree_view_expand_row(tv, path, FALSE);
    g_free(jid);
}

static void on_row_collapsed(GtkTreeView *tv, GtkTreeIter *it,
                             GtkTreePath *p, gpointer expanded)
{
    char *name;
    GHashTableIter hi;
    gpointer k, v;
    (void)tv; (void)p;
    gtk_tree_model_get(B.filter, it, COL_SORTNAME, &name, -1);
    g_hash_table_iter_init(&hi, B.groups);
    while (g_hash_table_iter_next(&hi, &k, &v)) {
        char *cf = g_utf8_casefold(k, -1);
        if (!g_strcmp0(cf, name)) {
            char *m;
            if (GPOINTER_TO_INT(expanded))
                g_hash_table_remove(B.collapsed, k);
            else
                g_hash_table_add(B.collapsed, g_strdup(k));
            m = group_markup(k, !GPOINTER_TO_INT(expanded));
            gtk_tree_store_set(B.store, v, COL_MARKUP, m, -1);
            g_free(m);
        }
        g_free(cf);
    }
    g_free(name);
}

static const char *menu_jid(GtkMenuItem *mi)
{
    GtkWidget *menu = gtk_widget_get_parent(GTK_WIDGET(mi));
    return g_object_get_data(G_OBJECT(menu), "jid");
}

static void ctx_message(GtkMenuItem *mi, gpointer ud) { (void)ud; chat_open(menu_jid(mi), TRUE); }
static void ctx_info(GtkMenuItem *mi, gpointer ud)    { (void)ud; profile_show(menu_jid(mi), NULL); }

static void ctx_add(GtkMenuItem *mi, gpointer ud)   { (void)ud; dialog_add_contact(menu_jid(mi)); }
static void ctx_mute(GtkMenuItem *mi, gpointer ud)
{
    (void)ud;
    notify_set_muted(menu_jid(mi), gtk_check_menu_item_get_active(GTK_CHECK_MENU_ITEM(mi)));
}

static void ctx_block(GtkMenuItem *mi, gpointer ud) { (void)ud; core_block(menu_jid(mi)); }
static void ctx_unblock(GtkMenuItem *mi, gpointer ud) { (void)ud; core_unblock(menu_jid(mi)); }

static void ctx_remove(GtkMenuItem *mi, gpointer ud)
{
    const char *jid = menu_jid(mi);
    GtkWidget *d;
    (void)ud;
    d = gtk_message_dialog_new(GTK_WINDOW(B.win), GTK_DIALOG_MODAL,
                               GTK_MESSAGE_QUESTION, GTK_BUTTONS_YES_NO,
                               _("Remove %s from the contact list?"), jid);
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d),
        _("The presence subscription will also be cancelled both ways."));
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_YES)
        core_roster_remove(jid);
    gtk_widget_destroy(d);
}

void groups_join(const char *room)
{
    Room *r = g_hash_table_lookup(B.rooms, room);
    char *def = app_default_nick();
    core_muc_join(room, r && r->nick ? r->nick : def, NULL);
    g_free(def);
    chat_open(room, TRUE);
}

void groups_leave(const char *room)
{
    Room *r = g_hash_table_lookup(B.rooms, room);
    core_muc_leave(room);
    if (r && r->autojoin) {
        /* que no vuelva a entrar solo al reconectar */
        r->autojoin = FALSE;
        store_room_set(room, r->nick, r->name, FALSE, app_account_for(room));
        core_bookmark_set(room, r->name, r->nick, FALSE);
    }
    groups_update(room);
}

gboolean groups_autojoin(const char *room)
{
    Room *r = g_hash_table_lookup(B.rooms, room);
    return r && r->autojoin;
}

void groups_set_autojoin(const char *room, gboolean on)
{
    Room *r = g_hash_table_lookup(B.rooms, room);
    if (!r)
        return;
    r->autojoin = on;
    store_room_set(room, r->nick, r->name, on, app_account_for(room));
    core_bookmark_set(room, r->name, r->nick, on);
}

static GtkWidget *menu_item(GtkWidget *menu, const char *stock,
                            const char *label, GCallback cb, gboolean sens)
{
    GtkWidget *mi = stock ? gtk_image_menu_item_new_from_stock(stock, NULL)
                          : gtk_menu_item_new_with_mnemonic(label);
    if (stock && label)
        gtk_menu_item_set_label(GTK_MENU_ITEM(mi), label);
    gtk_widget_set_sensitive(mi, sens);
    g_signal_connect(mi, "activate", cb, NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), mi);
    return mi;
}

static gboolean popup_for(GtkWidget *w, GdkEventButton *ev, GtkTreeModel *m,
                          int col, gboolean rooms)
{
    GtkTreePath *path;
    char *jid;
    GtkWidget *menu;
    gboolean online = core_get_state() == CORE_CONNECTED;
    if (ev->type != GDK_BUTTON_PRESS || ev->button != 3)
        return FALSE;
    if (!gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(w), (int)ev->x,
                                       (int)ev->y, &path, NULL, NULL, NULL))
        return FALSE;
    gtk_tree_selection_select_path(
        gtk_tree_view_get_selection(GTK_TREE_VIEW(w)), path);
    jid = jid_at_path(m, path, col);
    gtk_tree_path_free(path);
    if (!jid)
        return TRUE;
    if (rooms) {
        groupadmin_room_menu(jid, ev->button, ev->time);
        g_free(jid);
        return TRUE;
    }
    menu = gtk_menu_new();
    g_object_set_data_full(G_OBJECT(menu), "jid", jid, g_free);
    {
        menu_item(menu, GTK_STOCK_EDIT, _("_Send Message"), G_CALLBACK(ctx_message), TRUE);
        menu_item(menu, GTK_STOCK_INFO, _("Show _Information"), G_CALLBACK(ctx_info), online);
        {
            GtkWidget *mm = gtk_check_menu_item_new_with_mnemonic(_("_Mute Notifications"));
            gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(mm), notify_muted(jid));
            g_signal_connect(mm, "toggled", G_CALLBACK(ctx_mute), NULL);
            gtk_menu_shell_append(GTK_MENU_SHELL(menu), mm);
        }
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
        if (core_is_blocked(jid))
            menu_item(menu, GTK_STOCK_YES, _("_Unblock"), G_CALLBACK(ctx_unblock), online);
        else
            menu_item(menu, GTK_STOCK_STOP, _("_Block"), G_CALLBACK(ctx_block), online);
        if (buddy_is_contact(jid))
            menu_item(menu, GTK_STOCK_REMOVE, _("_Remove Contact"), G_CALLBACK(ctx_remove), online);
        else
            menu_item(menu, GTK_STOCK_ADD, _("_Add to Contacts"), G_CALLBACK(ctx_add), online);
    }
    gtk_widget_show_all(menu);
    g_signal_connect(menu, "deactivate", G_CALLBACK(menu_destroy_later), NULL);
    gtk_menu_popup(GTK_MENU(menu), NULL, NULL, NULL, NULL, ev->button, ev->time);
    return TRUE;
}

static gboolean on_button_press(GtkWidget *w, GdkEventButton *ev, gpointer ud)
{
    (void)ud;
    return popup_for(w, ev, B.filter, COL_JID, FALSE);
}

static gboolean on_room_press(GtkWidget *w, GdkEventButton *ev, gpointer ud)
{
    (void)ud;
    return popup_for(w, ev, B.rfilter, G_JID, TRUE);
}

static void open_room(const char *room)
{
    if (!core_muc_joined(room) && core_state_for(room) == CORE_CONNECTED) {
        Room *r = g_hash_table_lookup(B.rooms, room);
        char *def = app_default_nick();
        core_muc_join(room, r && r->nick ? r->nick : def, NULL);
        g_free(def);
    }
    chat_open(room, TRUE);
}

/* un solo clic abre la conversación o la sala (el doble clic y Enter
   también siguen andando) */
static gboolean on_single_click(GtkWidget *w, GdkEventButton *ev, gpointer ud)
{
    GtkTreeModel *model = g_object_get_data(G_OBJECT(w), "jid-model");
    int col = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "jid-col"));
    GtkTreePath *path;
    GtkTreeViewColumn *tc;
    char *jid;
    (void)ud;
    if (ev->button != 1 || (ev->state & (GDK_CONTROL_MASK | GDK_SHIFT_MASK)) ||
        !gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(w), (int)ev->x, (int)ev->y,
                                       &path, &tc, NULL, NULL))
        return FALSE;
    if (!model)
        model = gtk_tree_view_get_model(GTK_TREE_VIEW(w));
    jid = tc && tc == B.close_col ? NULL : jid_at_path(model, path, col);
    if (jid)   /* los encabezados de grupo se siguen abriendo con la flechita */
        gtk_tree_view_row_activated(GTK_TREE_VIEW(w), path, tc);
    g_free(jid);
    gtk_tree_path_free(path);
    return FALSE;
}

static void single_click(GtkWidget *tree, GtkTreeModel *model, int col)
{
    g_object_set_data(G_OBJECT(tree), "jid-model", model);
    g_object_set_data(G_OBJECT(tree), "jid-col", GINT_TO_POINTER(col));
    g_signal_connect(tree, "button-release-event", G_CALLBACK(on_single_click), NULL);
}

static gboolean room_visible(GtkTreeModel *m, GtkTreeIter *it, gpointer ud)
{
    char *sn, *jid;
    gboolean ok;
    (void)ud;
    if (!B.search)
        return TRUE;
    gtk_tree_model_get(m, it, G_SORT, &sn, G_JID, &jid, -1);
    ok = search_match(sn, jid);
    g_free(sn);
    g_free(jid);
    return ok;
}

static void on_room_activated(GtkTreeView *tv, GtkTreePath *path,
                              GtkTreeViewColumn *col, gpointer ud)
{
    char *room = jid_at_path(B.rfilter, path, G_JID);
    (void)tv; (void)col; (void)ud;
    if (room)
        open_room(room);
    g_free(room);
}

static void on_recent_activated(GtkTreeView *tv, GtkTreePath *path,
                                GtkTreeViewColumn *col, gpointer ud)
{
    char *jid = jid_at_path(GTK_TREE_MODEL(B.cstore), path, R_JID);
    (void)tv; (void)col; (void)ud;
    if (jid && groups_has(jid))
        open_room(jid);
    else if (jid)
        chat_open(jid, TRUE);
    g_free(jid);
}

static gboolean on_recent_press(GtkWidget *w, GdkEventButton *ev, gpointer ud)
{
    GtkTreePath *path;
    char *jid;
    gboolean room;
    GtkTreeViewColumn *tc;
    (void)ud;
    if (ev->type == GDK_BUTTON_PRESS && ev->button == 1 &&
        gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(w), (int)ev->x, (int)ev->y,
                                      &path, &tc, NULL, NULL)) {
        gboolean x = FALSE;
        if (tc == B.close_col) {
            GtkTreeIter it;
            if (gtk_tree_model_get_iter(GTK_TREE_MODEL(B.cstore), &it, path)) {
                gtk_tree_model_get(GTK_TREE_MODEL(B.cstore), &it, R_CLOSE, &x,
                                   R_JID, &jid, -1);
                if (x && jid)
                    recent_close(jid);
                g_free(jid);
            }
        }
        gtk_tree_path_free(path);
        if (x)
            return TRUE;
    }
    if (ev->type != GDK_BUTTON_PRESS || ev->button != 3 ||
        !gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(w), (int)ev->x,
                                       (int)ev->y, &path, NULL, NULL, NULL))
        return FALSE;
    jid = jid_at_path(GTK_TREE_MODEL(B.cstore), path, R_JID);
    gtk_tree_path_free(path);
    if (!jid)
        return TRUE;   /* encabezado de sección */
    room = groups_has(jid);
    g_free(jid);
    return popup_for(w, ev, GTK_TREE_MODEL(B.cstore), R_JID, room);
}

/* ------------------------------------------------------------------ */
/* selector de estado                                                  */

static PresenceShow combo_show(void)
{
    int i = gtk_combo_box_get_active(GTK_COMBO_BOX(B.status_combo));
    return (i >= 0 && i < (int)N_COMBO) ? combo_shows[i] : SHOW_AVAILABLE;
}

static void status_tooltip(void)
{
    char *msg = store_get_str("status_message");
    gtk_widget_set_tooltip_text(B.status_combo, msg && *msg ? msg : NULL);
    g_free(msg);
}

static void set_combo(PresenceShow s)
{
    guint i;
    B.updating = TRUE;
    for (i = 0; i < N_COMBO; i++)
        if (combo_shows[i] == s) {
            gtk_combo_box_set_active(GTK_COMBO_BOX(B.status_combo), i);
            B.combo_last = i;
        }
    B.updating = FALSE;
}

static void apply_status(void)
{
    PresenceShow s = combo_show();
    char *msg = store_get_str("status_message");
    store_set_int("show", s);
    status_tooltip();
    if (s == SHOW_OFFLINE)
        core_disconnect();
    else {
        app_connect();               /* las que no estaban conectadas */
        core_set_presence(s, msg);   /* y las que sí */
    }
    g_free(msg);
}

/* desde la bandeja */
void buddy_set_show(PresenceShow s)
{
    set_combo(s);
    apply_status();
}

PresenceShow buddy_get_show(void)
{
    if (core_get_state() == CORE_DISCONNECTED)
        return SHOW_OFFLINE;
    return store_get_int("show", SHOW_AVAILABLE);
}

/* el mensaje de estado se edita desde el último ítem del selector */
static void edit_status_message(void)
{
    GtkWidget *d, *e, *box, *lbl;
    char *msg = store_get_str("status_message");
    d = gtk_dialog_new_with_buttons(_("Status Message"), GTK_WINDOW(B.win),
                                    GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
                                    GTK_STOCK_CLEAR, 1,
                                    GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                                    GTK_STOCK_OK, GTK_RESPONSE_OK, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
    box = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(box), 8);
    lbl = gtk_label_new(_("What your contacts see next to your name:"));
    gtk_misc_set_alignment(GTK_MISC(lbl), 0.0, 0.5);
    e = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(e), 36);
    gtk_entry_set_activates_default(GTK_ENTRY(e), TRUE);
    if (msg)
        gtk_entry_set_text(GTK_ENTRY(e), msg);
    g_free(msg);
    gtk_box_pack_start(GTK_BOX(box), lbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), e, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(d)->vbox), box, TRUE, TRUE, 0);
    gtk_widget_show_all(d);
    switch (gtk_dialog_run(GTK_DIALOG(d))) {
    case 1:
        gtk_entry_set_text(GTK_ENTRY(e), "");
        /* fall through */
    case GTK_RESPONSE_OK:
        store_set_str("status_message", gtk_entry_get_text(GTK_ENTRY(e)));
        if (combo_show() != SHOW_OFFLINE && core_get_state() == CORE_CONNECTED)
            apply_status();
        status_tooltip();
        break;
    default:
        break;
    }
    gtk_widget_destroy(d);
}

static gboolean edit_status_idle(gpointer ud)
{
    (void)ud;
    edit_status_message();
    return FALSE;
}

static void on_combo_changed(GtkComboBox *cb, gpointer ud)
{
    int i = gtk_combo_box_get_active(cb);
    (void)ud;
    if (B.updating)
        return;
    if (i == (int)N_COMBO) {
        /* "Mensaje de estado…": volver al estado que estaba y abrir el
           diálogo cuando el desplegable ya se cerró */
        B.updating = TRUE;
        gtk_combo_box_set_active(cb, B.combo_last);
        B.updating = FALSE;
        g_idle_add(edit_status_idle, NULL);
        return;
    }
    B.combo_last = i;
    apply_status();
}

/* ------------------------------------------------------------------ */
/* búsqueda de contactos y salas (abajo de la barra lateral)           */

static void apply_search(void)
{
    const char *t = gtk_entry_get_text(GTK_ENTRY(B.search_entry));
    char *st = g_strstrip(g_strdup(t));
    gboolean was = B.search != NULL;
    g_free(B.search);
    B.search = *st ? g_utf8_casefold(st, -1) : NULL;
    g_free(st);
    /* se busca en contactos y grupos a la vez: en Recientes salen los dos
       (con los desconectados); al borrar, se vuelve a la pestaña de antes */
    if (B.search && !was) {
        B.tab_before_search = gtk_notebook_get_current_page(GTK_NOTEBOOK(B.side_nb));
        gtk_notebook_set_current_page(GTK_NOTEBOOK(B.side_nb), 0);
    } else if (!B.search && was && B.tab_before_search > 0) {
        gtk_notebook_set_current_page(GTK_NOTEBOOK(B.side_nb), B.tab_before_search);
        B.tab_before_search = 0;
    }
    gtk_entry_set_icon_from_stock(GTK_ENTRY(B.search_entry),
                                  GTK_ENTRY_ICON_SECONDARY,
                                  B.search ? GTK_STOCK_CLEAR : NULL);
    refilter();
    buddy_recent_changed();
}

static void on_search_changed(GtkEditable *e, gpointer ud)
{
    (void)e; (void)ud;
    apply_search();
}

static void on_search_icon(GtkEntry *e, GtkEntryIconPosition pos,
                           GdkEvent *ev, gpointer ud)
{
    (void)ev; (void)ud;
    if (pos == GTK_ENTRY_ICON_SECONDARY)
        gtk_entry_set_text(e, "");
}

static gboolean on_search_key(GtkWidget *w, GdkEventKey *ev, gpointer ud)
{
    (void)ud;
    if (ev->keyval == GDK_Escape && gtk_entry_get_text(GTK_ENTRY(w))[0]) {
        gtk_entry_set_text(GTK_ENTRY(w), "");
        return TRUE;
    }
    return FALSE;
}

/* Enter: abre lo primero que quedó en la pestaña visible */
static void on_search_activate(GtkEntry *e, gpointer ud)
{
    int page = gtk_notebook_get_current_page(GTK_NOTEBOOK(B.side_nb));
    GtkWidget *tree = page == 0 ? B.ctree : page == 1 ? B.tree : B.rtree;
    int col = page == 0 ? R_JID : page == 1 ? COL_JID : G_JID;
    GtkTreeModel *m = gtk_tree_view_get_model(GTK_TREE_VIEW(tree));
    GtkTreeIter it, child;
    (void)ud;
    if (!gtk_tree_model_get_iter_first(m, &it))
        return;
    do {
        char *jid;
        gtk_tree_model_get(m, &it, col, &jid, -1);
        if (!jid && gtk_tree_model_iter_children(m, &child, &it))
            gtk_tree_model_get(m, &child, col, &jid, -1);
        if (jid) {
            if (groups_has(jid))
                open_room(jid);
            else
                chat_open(jid, TRUE);
            g_free(jid);
            gtk_entry_set_text(e, "");
            return;
        }
    } while (gtk_tree_model_iter_next(m, &it));
}

/* GTK2 no tiene texto de ayuda en las entradas: se dibuja a mano */
static gboolean on_search_expose(GtkWidget *w, GdkEventExpose *ev, gpointer ud)
{
    PangoLayout *pl;
    int lh;
    (void)ud;
    if (ev->window != gtk_entry_get_text_window(GTK_ENTRY(w)) ||
        gtk_entry_get_text(GTK_ENTRY(w))[0] || gtk_widget_has_focus(w))
        return FALSE;
    pl = gtk_widget_create_pango_layout(w, _("Search contacts and groups"));
    pango_layout_get_pixel_size(pl, NULL, &lh);
    gdk_draw_layout(ev->window, w->style->text_gc[GTK_STATE_INSENSITIVE], 2,
                    (gdk_window_get_height(ev->window) - lh) / 2, pl);
    g_object_unref(pl);
    return FALSE;
}

void buddy_state_changed(CoreState st, const char *error)
{
    char *markup = NULL;
    gboolean online = st == CORE_CONNECTED;
    GHashTableIter it;
    gpointer k, v;
    switch (st) {
    case CORE_CONNECTING:
        if (error) {
            char *e = g_markup_escape_text(error, -1);
            markup = g_strdup_printf("<i>%s</i>", e);
            g_free(e);
        } else
            markup = g_strdup(_("<i>Connecting…</i>"));
        break;
    case CORE_CONNECTED:
        set_combo(store_get_int("show", SHOW_AVAILABLE));
        /* con varias cuentas: alguna puede no estar conectada */
        if (error) {
            char *e = g_markup_escape_text(error, -1);
            markup = g_strdup_printf("<span foreground=\"#cc0000\">%s</span>", e);
            g_free(e);
        }
        break;
    case CORE_DISCONNECTED:
        set_combo(SHOW_OFFLINE);
        if (error) {
            char *e = g_markup_escape_text(error, -1);
            markup = g_strdup_printf("<span foreground=\"#cc0000\">%s</span>", e);
            g_free(e);
        }
        break;
    }
    if (markup) {
        gtk_label_set_markup(GTK_LABEL(B.state_label), markup);
        gtk_widget_set_tooltip_text(B.state_label, error);
        gtk_widget_show(B.state_label);
    } else {
        gtk_widget_hide(B.state_label);
    }
    g_free(markup);
    gtk_widget_set_sensitive(B.mi_add, online);
    gtk_widget_set_sensitive(B.mi_newmsg, online);
    gtk_widget_set_sensitive(B.mi_join, online);
    g_hash_table_iter_init(&it, B.rooms);
    while (g_hash_table_iter_next(&it, &k, &v))
        groups_update(k);
    chat_state_changed(st);
    dialog_accounts_refresh();
}

/* ------------------------------------------------------------------ */
/* menú                                                                */

static void m_account(GtkMenuItem *mi, gpointer ud) { (void)mi; (void)ud; dialog_accounts(); }
static void m_prefs(GtkMenuItem *mi, gpointer ud)   { (void)mi; (void)ud; dialog_prefs(); }
static void m_quit(GtkMenuItem *mi, gpointer ud)    { (void)mi; (void)ud; app_quit(); }
static void m_add(GtkMenuItem *mi, gpointer ud)     { (void)mi; (void)ud; dialog_add_contact(NULL); }
static void m_newmsg(GtkMenuItem *mi, gpointer ud)  { (void)mi; (void)ud; dialog_new_message(); }
static void m_join(GtkMenuItem *mi, gpointer ud)    { (void)mi; (void)ud; dialog_join_group(NULL); }
static void m_about(GtkMenuItem *mi, gpointer ud)   { (void)mi; (void)ud; dialog_about(); }
static void b_join(GtkButton *b, gpointer ud)       { (void)b; (void)ud; dialog_join_group(NULL); }

static void set_show_offline(gboolean on)
{
    if (B.show_offline == on)
        return;
    B.show_offline = on;
    store_set_int("show_offline", on);
    if (B.mi_offline)
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(B.mi_offline), on);
    if (B.offline_btn)
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(B.offline_btn), on);
    refilter();
    buddy_recent_changed();
}

static void m_offline(GtkCheckMenuItem *mi, gpointer ud)
{
    (void)ud;
    set_show_offline(gtk_check_menu_item_get_active(mi));
}

static void on_offline_toggled(GtkToggleButton *b, gpointer ud)
{
    (void)ud;
    set_show_offline(gtk_toggle_button_get_active(b));
}

static GtkWidget *add_item(GtkWidget *menu, const char *stock,
                           const char *label, GCallback cb,
                           GtkAccelGroup *ag, guint key, GdkModifierType mods)
{
    GtkWidget *mi;
    if (stock) {
        mi = gtk_image_menu_item_new_from_stock(stock, NULL);
        if (label)
            gtk_menu_item_set_label(GTK_MENU_ITEM(mi), label);
    } else {
        mi = gtk_menu_item_new_with_mnemonic(label);
    }
    if (ag && key)
        gtk_widget_add_accelerator(mi, "activate", ag, key, mods,
                                   GTK_ACCEL_VISIBLE);
    g_signal_connect(mi, "activate", cb, NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), mi);
    return mi;
}

static GtkWidget *submenu(GtkWidget *bar, const char *label)
{
    GtkWidget *menu = gtk_menu_new(), *top = gtk_menu_item_new_with_mnemonic(label);
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(top), menu);
    gtk_menu_shell_append(GTK_MENU_SHELL(bar), top);
    return menu;
}

static void m_search(GtkMenuItem *mi, gpointer ud)
{
    (void)mi; (void)ud;
    search_window_show(chat_current_peer());
}

static void m_search_all(GtkMenuItem *mi, gpointer ud)
{
    (void)mi; (void)ud;
    search_window_show(NULL);
}

static void m_blocked(GtkMenuItem *mi, gpointer ud) { (void)mi; (void)ud; dialog_blocked(); }
static void m_clear_alerts(GtkMenuItem *mi, gpointer ud) { (void)mi; (void)ud; buddy_clear_alerts(); }
static void m_export(GtkMenuItem *mi, gpointer ud) { (void)mi; (void)ud; backup_export_dialog(GTK_WINDOW(B.win)); }
static void m_import(GtkMenuItem *mi, gpointer ud) { (void)mi; (void)ud; backup_import_dialog(GTK_WINDOW(B.win)); }

static GtkWidget *build_menu(GtkAccelGroup *ag)
{
    GtkWidget *bar = gtk_menu_bar_new(), *menu, *mi;

    menu = submenu(bar, "_RhinoChat");
    add_item(menu, GTK_STOCK_DIALOG_AUTHENTICATION, _("_Accounts…"),
             G_CALLBACK(m_account), NULL, 0, 0);
    add_item(menu, GTK_STOCK_FIND, _("_Search in This Chat…"),
             G_CALLBACK(m_search), ag, GDK_f, GDK_CONTROL_MASK);
    add_item(menu, GTK_STOCK_FIND, _("Search in _All Chats…"),
             G_CALLBACK(m_search_all), ag, GDK_f, GDK_CONTROL_MASK | GDK_SHIFT_MASK);
    add_item(menu, GTK_STOCK_CLEAR, _("C_lear Notifications"),
             G_CALLBACK(m_clear_alerts), NULL, 0, 0);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
    add_item(menu, GTK_STOCK_PREFERENCES, _("_Preferences…"),
             G_CALLBACK(m_prefs), ag, GDK_p, GDK_CONTROL_MASK);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
    add_item(menu, GTK_STOCK_SAVE_AS, _("_Export Everything…"),
             G_CALLBACK(m_export), NULL, 0, 0);
    add_item(menu, GTK_STOCK_OPEN, _("_Import Backup…"),
             G_CALLBACK(m_import), NULL, 0, 0);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
    add_item(menu, GTK_STOCK_QUIT, _("_Quit"), G_CALLBACK(m_quit),
             ag, GDK_q, GDK_CONTROL_MASK);

    menu = submenu(bar, _("C_ontacts"));
    B.mi_newmsg = add_item(menu, GTK_STOCK_EDIT, _("_New Message…"),
                           G_CALLBACK(m_newmsg), ag, GDK_m, GDK_CONTROL_MASK);
    B.mi_add = add_item(menu, GTK_STOCK_ADD, _("_Add Contact…"),
                        G_CALLBACK(m_add), ag, GDK_b, GDK_CONTROL_MASK);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
    mi = gtk_check_menu_item_new_with_mnemonic(_("Show _Offline Contacts"));
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(mi), B.show_offline);
    g_signal_connect(mi, "toggled", G_CALLBACK(m_offline), NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), mi);
    B.mi_offline = mi;
    add_item(menu, GTK_STOCK_STOP, _("_Blocked Addresses…"),
             G_CALLBACK(m_blocked), NULL, 0, 0);

    menu = submenu(bar, _("_Groups"));
    B.mi_join = add_item(menu, GTK_STOCK_ADD, _("_Join or Create a Group…"),
                         G_CALLBACK(m_join), ag, GDK_g, GDK_CONTROL_MASK);

    menu = submenu(bar, _("_Help"));
    add_item(menu, GTK_STOCK_ABOUT, _("_About"), G_CALLBACK(m_about),
             NULL, 0, 0);
    return bar;
}

/* ------------------------------------------------------------------ */

/* cerrar la ventana: a la bandeja (RhinoChat sigue conectado); sólo se
   sale con Salir. Sin bandeja, cerrar sale, para no quedar inalcanzable. */
static gboolean on_delete(GtkWidget *w, GdkEvent *ev, gpointer ud)
{
    (void)w; (void)ev; (void)ud;
    if (tray_available())
        tray_hide_window();
    else
        app_quit();
    return TRUE;
}

void buddy_open(const char *jid)
{
    if (!jid)
        return;
    if (groups_has(jid))
        open_room(jid);
    else
        chat_open(jid, TRUE);
}

GtkWidget *buddy_window(void) { return B.win; }

static GtkWidget *scrolled(GtkWidget *child)
{
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sw), child);
    return sw;
}

/* bg_col: columna con el color de fondo de la fila, o -1 */
static GtkTreeViewColumn *avatar_name_column_bg(int icon_col, int markup_col, int bg_col)
{
    GtkTreeViewColumn *col = gtk_tree_view_column_new();
    GtkCellRenderer *r = gtk_cell_renderer_pixbuf_new();
    g_object_set(r, "xpad", 3, "ypad", 1, NULL);
    gtk_tree_view_column_pack_start(col, r, FALSE);
    gtk_tree_view_column_add_attribute(col, r, "pixbuf", icon_col);
    if (bg_col >= 0)
        gtk_tree_view_column_add_attribute(col, r, "cell-background", bg_col);
    r = gtk_cell_renderer_text_new();
    g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_END, NULL);
    gtk_tree_view_column_pack_start(col, r, TRUE);
    gtk_tree_view_column_add_attribute(col, r, "markup", markup_col);
    if (bg_col >= 0)
        gtk_tree_view_column_add_attribute(col, r, "cell-background", bg_col);
    return col;
}


static GtkWidget *build_contacts(void)
{
    B.store = gtk_tree_store_new(N_COLS, GDK_TYPE_PIXBUF, G_TYPE_STRING,
                                 G_TYPE_STRING, G_TYPE_INT, G_TYPE_STRING,
                                 G_TYPE_BOOLEAN, G_TYPE_STRING);
    gtk_tree_sortable_set_default_sort_func(GTK_TREE_SORTABLE(B.store),
                                            sort_func, NULL, NULL);
    gtk_tree_sortable_set_sort_column_id(GTK_TREE_SORTABLE(B.store),
        GTK_TREE_SORTABLE_DEFAULT_SORT_COLUMN_ID, GTK_SORT_ASCENDING);
    B.filter = gtk_tree_model_filter_new(GTK_TREE_MODEL(B.store), NULL);
    gtk_tree_model_filter_set_visible_func(GTK_TREE_MODEL_FILTER(B.filter),
                                           visible_func, NULL, NULL);
    B.tree = gtk_tree_view_new_with_model(B.filter);
    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(B.tree), FALSE);
    gtk_tree_view_set_tooltip_column(GTK_TREE_VIEW(B.tree), COL_JID);
    gtk_tree_view_set_search_column(GTK_TREE_VIEW(B.tree), COL_SORTNAME);
    /* sin columna de expansores ni sangría: los contactos pegados al borde */
    gtk_tree_view_set_show_expanders(GTK_TREE_VIEW(B.tree), FALSE);
    gtk_tree_view_set_level_indentation(GTK_TREE_VIEW(B.tree), 0);
    gtk_tree_view_append_column(GTK_TREE_VIEW(B.tree),
                                avatar_name_column_bg(COL_ICON, COL_MARKUP, COL_BG));
    g_signal_connect(B.tree, "row-activated", G_CALLBACK(on_row_activated), NULL);
    single_click(B.tree, B.filter, COL_JID);
    g_signal_connect(B.tree, "button-press-event", G_CALLBACK(on_button_press), NULL);
    g_signal_connect(B.tree, "row-collapsed", G_CALLBACK(on_row_collapsed),
                     GINT_TO_POINTER(0));
    g_signal_connect(B.tree, "row-expanded", G_CALLBACK(on_row_collapsed),
                     GINT_TO_POINTER(1));
    return scrolled(B.tree);
}

static GtkWidget *build_groups(void)
{
    GtkWidget *vb = gtk_vbox_new(FALSE, 3), *btn;
    B.rstore = gtk_list_store_new(G_NCOLS, GDK_TYPE_PIXBUF, G_TYPE_STRING,
                                  G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    gtk_tree_sortable_set_sort_column_id(GTK_TREE_SORTABLE(B.rstore), G_SORT,
                                         GTK_SORT_ASCENDING);
    B.rfilter = gtk_tree_model_filter_new(GTK_TREE_MODEL(B.rstore), NULL);
    gtk_tree_model_filter_set_visible_func(GTK_TREE_MODEL_FILTER(B.rfilter),
                                           room_visible, NULL, NULL);
    B.rtree = gtk_tree_view_new_with_model(B.rfilter);
    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(B.rtree), FALSE);
    gtk_tree_view_set_tooltip_column(GTK_TREE_VIEW(B.rtree), G_JID);
    gtk_tree_view_append_column(GTK_TREE_VIEW(B.rtree),
                                avatar_name_column_bg(G_ICON, G_MARKUP, G_BG));
    g_signal_connect(B.rtree, "row-activated", G_CALLBACK(on_room_activated), NULL);
    single_click(B.rtree, B.rfilter, G_JID);
    g_signal_connect(B.rtree, "button-press-event", G_CALLBACK(on_room_press), NULL);
    gtk_box_pack_start(GTK_BOX(vb), scrolled(B.rtree), TRUE, TRUE, 0);
    btn = gtk_button_new_with_mnemonic(_("_Join or Create a Group…"));
    gtk_button_set_image(GTK_BUTTON(btn),
        gtk_image_new_from_stock(GTK_STOCK_ADD, GTK_ICON_SIZE_BUTTON));
    g_signal_connect(btn, "clicked", G_CALLBACK(b_join), NULL);
    gtk_box_pack_start(GTK_BOX(vb), btn, FALSE, FALSE, 0);
    return vb;
}

static gboolean recent_selectable(GtkTreeSelection *sel, GtkTreeModel *m,
                                  GtkTreePath *path, gboolean cur, gpointer ud)
{
    char *jid = jid_at_path(m, path, R_JID);
    gboolean ok = jid != NULL;
    (void)sel; (void)cur; (void)ud;
    g_free(jid);
    return ok;
}

static GtkWidget *build_recent(void)
{
    GtkTreeViewColumn *col;
    GtkCellRenderer *r;
    GtkWidget *vb, *hb, *b;
    B.cstore = gtk_list_store_new(R_NCOLS, GDK_TYPE_PIXBUF, G_TYPE_STRING,
                                  G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                  G_TYPE_BOOLEAN);
    B.ctree = gtk_tree_view_new_with_model(GTK_TREE_MODEL(B.cstore));
    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(B.ctree), FALSE);
    gtk_tree_view_set_tooltip_column(GTK_TREE_VIEW(B.ctree), R_JID);
    gtk_tree_view_set_enable_search(GTK_TREE_VIEW(B.ctree), FALSE);
    gtk_tree_selection_set_select_function(
        gtk_tree_view_get_selection(GTK_TREE_VIEW(B.ctree)),
        recent_selectable, NULL, NULL);
    col = avatar_name_column_bg(R_ICON, R_MARKUP, R_BG);
    gtk_tree_view_column_set_expand(col, TRUE);
    /* hora o día del último mensaje, arriba a la derecha */
    r = gtk_cell_renderer_text_new();
    g_object_set(r, "xalign", 1.0, "yalign", 0.2, "xpad", 4, NULL);
    gtk_tree_view_column_pack_end(col, r, FALSE);
    gtk_tree_view_column_add_attribute(col, r, "markup", R_TIME);
    gtk_tree_view_column_add_attribute(col, r, "cell-background", R_BG);
    gtk_tree_view_append_column(GTK_TREE_VIEW(B.ctree), col);
    /* la cruz para cerrar la conversación */
    r = gtk_cell_renderer_pixbuf_new();
    {
        GdkPixbuf *x = avatar_close_icon(14);
        g_object_set(r, "pixbuf", x, "xpad", 4, "yalign", 0.5, NULL);
        g_object_unref(x);
    }
    B.close_col = gtk_tree_view_column_new_with_attributes("", r,
        "visible", R_CLOSE, "cell-background", R_BG, NULL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(B.ctree), B.close_col);
    g_signal_connect(B.ctree, "row-activated", G_CALLBACK(on_recent_activated), NULL);
    single_click(B.ctree, GTK_TREE_MODEL(B.cstore), R_JID);
    g_signal_connect(B.ctree, "button-press-event", G_CALLBACK(on_recent_press), NULL);

    /* "Se cerró X · Deshacer", unos segundos */
    vb = gtk_vbox_new(FALSE, 2);
    gtk_box_pack_start(GTK_BOX(vb), scrolled(B.ctree), TRUE, TRUE, 0);
    B.undo_bar = hb = gtk_hbox_new(FALSE, 4);
    B.undo_label = gtk_label_new(NULL);
    gtk_label_set_ellipsize(GTK_LABEL(B.undo_label), PANGO_ELLIPSIZE_END);
    gtk_misc_set_alignment(GTK_MISC(B.undo_label), 0.0, 0.5);
    gtk_box_pack_start(GTK_BOX(hb), B.undo_label, TRUE, TRUE, 4);
    b = gtk_button_new_with_mnemonic(_("_Undo"));
    gtk_button_set_image(GTK_BUTTON(b),
        gtk_image_new_from_stock(GTK_STOCK_UNDO, GTK_ICON_SIZE_MENU));
    g_signal_connect(b, "clicked", G_CALLBACK(on_undo), NULL);
    gtk_box_pack_start(GTK_BOX(hb), b, FALSE, FALSE, 0);
    b = gtk_button_new();
    gtk_button_set_relief(GTK_BUTTON(b), GTK_RELIEF_NONE);
    gtk_container_add(GTK_CONTAINER(b),
        gtk_image_new_from_stock(GTK_STOCK_CLOSE, GTK_ICON_SIZE_MENU));
    gtk_widget_set_tooltip_text(b, _("Dismiss"));
    g_signal_connect(b, "clicked", G_CALLBACK(on_undo_dismiss), NULL);
    gtk_box_pack_start(GTK_BOX(hb), b, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), hb, FALSE, FALSE, 0);
    gtk_widget_show_all(hb);
    gtk_widget_set_no_show_all(hb, TRUE);
    gtk_widget_hide(hb);
    return vb;
}

GtkWidget *buddy_window_create(void)
{
    GtkWidget *vbox, *hbox, *bottom, *left;
    GtkCellRenderer *r;
    GtkAccelGroup *ag = gtk_accel_group_new();
    GtkListStore *ls;
    guint i;

    B.contacts = g_hash_table_new_full(g_str_hash, g_str_equal, NULL,
                                       contact_free);
    B.groups = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    B.collapsed = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    B.rooms = g_hash_table_new_full(g_str_hash, g_str_equal, NULL, room_free);
    B.unread = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    B.mentions = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    B.acked = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    B.show_offline = store_get_int("show_offline", 0);
    g_timeout_add_seconds(300, activity_tick, NULL);

    B.win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(B.win), RHINO_NAME);
    gtk_window_set_role(GTK_WINDOW(B.win), "main");
    gtk_window_set_default_size(GTK_WINDOW(B.win),
                                store_get_int("win_w", 860),
                                store_get_int("win_h", 560));
    gtk_window_add_accel_group(GTK_WINDOW(B.win), ag);
    g_signal_connect(B.win, "delete-event", G_CALLBACK(on_delete), NULL);

    vbox = gtk_vbox_new(FALSE, 0);
    gtk_container_add(GTK_CONTAINER(B.win), vbox);
    gtk_box_pack_start(GTK_BOX(vbox), build_menu(ag), FALSE, FALSE, 0);

    B.paned = gtk_hpaned_new();
    gtk_box_pack_start(GTK_BOX(vbox), B.paned, TRUE, TRUE, 0);
    left = gtk_vbox_new(FALSE, 0);
    gtk_widget_set_size_request(left, 200, -1);
    gtk_paned_pack1(GTK_PANED(B.paned), left, FALSE, FALSE);
    gtk_paned_pack2(GTK_PANED(B.paned), chat_panel_create(B.win), TRUE, FALSE);
    gtk_paned_set_position(GTK_PANED(B.paned), store_get_int("pane_pos", 250));

    /* pestañas: Recientes (texto), Contactos y Grupos (íconos, con el
       número de no leídos al lado) y, a la derecha, el botón para ver
       también a los desconectados */
    B.side_nb = gtk_notebook_new();
    B.tab_contacts = gtk_label_new(NULL);
    B.tab_groups = gtk_label_new(NULL);
    B.tab_recent = gtk_label_new(_("Recent"));
    {
        GtkWidget *tabs[2];
        SideIcon icons[2] = { SIDE_PERSON, SIDE_PEOPLE };
        GtkWidget *labels[2] = { B.tab_contacts, B.tab_groups };
        const char *tips[2] = { _("Contacts"), _("Groups") };
        int i;
        for (i = 0; i < 2; i++) {
            GdkPixbuf *pb = avatar_side_icon(icons[i], 16);
            tabs[i] = gtk_hbox_new(FALSE, 3);
            gtk_box_pack_start(GTK_BOX(tabs[i]), gtk_image_new_from_pixbuf(pb),
                               FALSE, FALSE, 0);
            gtk_box_pack_start(GTK_BOX(tabs[i]), labels[i], FALSE, FALSE, 0);
            gtk_widget_set_tooltip_text(tabs[i], tips[i]);
            gtk_widget_show_all(tabs[i]);
            g_object_unref(pb);
        }
        gtk_notebook_append_page(GTK_NOTEBOOK(B.side_nb), build_recent(),
                                 B.tab_recent);
        gtk_notebook_append_page(GTK_NOTEBOOK(B.side_nb), build_contacts(), tabs[0]);
        gtk_notebook_append_page(GTK_NOTEBOOK(B.side_nb), build_groups(), tabs[1]);
        gtk_label_set_ellipsize(GTK_LABEL(B.tab_recent), PANGO_ELLIPSIZE_END);
        gtk_label_set_width_chars(GTK_LABEL(B.tab_recent), 4);
        gtk_container_child_set(GTK_CONTAINER(B.side_nb),
            gtk_notebook_get_nth_page(GTK_NOTEBOOK(B.side_nb), 0),
            "tab-expand", TRUE, "tab-fill", TRUE, NULL);
    }
    {
        GdkPixbuf *pb = avatar_side_icon(SIDE_OFFLINE, 16);
        B.offline_btn = gtk_toggle_button_new();
        gtk_container_add(GTK_CONTAINER(B.offline_btn), gtk_image_new_from_pixbuf(pb));
        g_object_unref(pb);
        gtk_button_set_relief(GTK_BUTTON(B.offline_btn), GTK_RELIEF_NONE);
        gtk_button_set_focus_on_click(GTK_BUTTON(B.offline_btn), FALSE);
        gtk_widget_set_tooltip_text(B.offline_btn, _("Show offline contacts"));
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(B.offline_btn), B.show_offline);
        g_signal_connect(B.offline_btn, "toggled", G_CALLBACK(on_offline_toggled), NULL);
        gtk_widget_show_all(B.offline_btn);
        gtk_notebook_set_action_widget(GTK_NOTEBOOK(B.side_nb), B.offline_btn,
                                       GTK_PACK_END);
    }
    gtk_box_pack_start(GTK_BOX(left), B.side_nb, TRUE, TRUE, 0);

    /* estado de conexión, selector de estado y búsqueda */
    bottom = gtk_vbox_new(FALSE, 3);
    gtk_container_set_border_width(GTK_CONTAINER(bottom), 3);
    gtk_box_pack_start(GTK_BOX(left), bottom, FALSE, FALSE, 0);
    B.state_label = gtk_label_new(NULL);
    gtk_label_set_ellipsize(GTK_LABEL(B.state_label), PANGO_ELLIPSIZE_END);
    gtk_misc_set_alignment(GTK_MISC(B.state_label), 0.0, 0.5);
    gtk_box_pack_start(GTK_BOX(bottom), B.state_label, FALSE, FALSE, 0);

    hbox = gtk_hbox_new(FALSE, 3);
    gtk_box_pack_start(GTK_BOX(bottom), hbox, FALSE, FALSE, 0);
    ls = gtk_list_store_new(2, GDK_TYPE_PIXBUF, G_TYPE_STRING);
    for (i = 0; i < N_COMBO; i++) {
        GtkTreeIter it;
        gtk_list_store_append(ls, &it);
        gtk_list_store_set(ls, &it, 0, status_icon(combo_shows[i]),
                           1, core_show_label(combo_shows[i]), -1);
    }
    {
        GtkTreeIter it;
        gtk_list_store_append(ls, &it);
        gtk_list_store_set(ls, &it, 0, NULL, 1, _("Status Message…"), -1);
    }
    B.status_combo = gtk_combo_box_new_with_model(GTK_TREE_MODEL(ls));
    g_object_unref(ls);
    r = gtk_cell_renderer_pixbuf_new();
    gtk_cell_layout_pack_start(GTK_CELL_LAYOUT(B.status_combo), r, FALSE);
    gtk_cell_layout_add_attribute(GTK_CELL_LAYOUT(B.status_combo), r, "pixbuf", 0);
    r = gtk_cell_renderer_text_new();
    gtk_cell_layout_pack_start(GTK_CELL_LAYOUT(B.status_combo), r, TRUE);
    gtk_cell_layout_add_attribute(GTK_CELL_LAYOUT(B.status_combo), r, "text", 1);
    gtk_box_pack_start(GTK_BOX(hbox), B.status_combo, TRUE, TRUE, 0);
    /* parlante: volumen del sonido de los avisos (relativo al sistema) */
    B.volume_btn = gtk_volume_button_new();
    gtk_button_set_relief(GTK_BUTTON(B.volume_btn), GTK_RELIEF_NONE);
    gtk_scale_button_set_value(GTK_SCALE_BUTTON(B.volume_btn), notify_volume() / 100.0);
    g_signal_connect(B.volume_btn, "value-changed", G_CALLBACK(on_volume), NULL);
    gtk_box_pack_start(GTK_BOX(hbox), B.volume_btn, FALSE, FALSE, 0);
    set_combo(SHOW_OFFLINE);
    g_signal_connect(B.status_combo, "changed", G_CALLBACK(on_combo_changed), NULL);

    status_tooltip();

    B.search_entry = gtk_entry_new();
    gtk_entry_set_icon_from_stock(GTK_ENTRY(B.search_entry),
                                  GTK_ENTRY_ICON_PRIMARY, GTK_STOCK_FIND);
    gtk_widget_set_tooltip_text(B.search_entry,
        _("Search contacts and groups (Enter opens the first one, Esc clears)"));
    g_signal_connect(B.search_entry, "changed", G_CALLBACK(on_search_changed), NULL);
    g_signal_connect(B.search_entry, "icon-press", G_CALLBACK(on_search_icon), NULL);
    g_signal_connect(B.search_entry, "key-press-event", G_CALLBACK(on_search_key), NULL);
    g_signal_connect(B.search_entry, "activate", G_CALLBACK(on_search_activate), NULL);
    g_signal_connect_after(B.search_entry, "expose-event",
                           G_CALLBACK(on_search_expose), NULL);
    gtk_box_pack_start(GTK_BOX(bottom), B.search_entry, FALSE, FALSE, 0);

    gtk_widget_show_all(B.win);
    gtk_widget_hide(B.state_label);
    /* siempre arranca en Recientes, el centro de la barra */
    buddy_state_changed(CORE_DISCONNECTED, NULL);
    buddy_recent_changed();
    return B.win;
}

void buddy_save_geometry(void)
{
    int w, h;
    if (!B.win)
        return;
    gtk_window_get_size(GTK_WINDOW(B.win), &w, &h);
    store_set_int("win_w", w);
    store_set_int("win_h", h);
    store_set_int("pane_pos", gtk_paned_get_position(GTK_PANED(B.paned)));
}
