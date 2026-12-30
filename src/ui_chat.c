/*
 * RhinoChat - ui_chat.c: panel de conversaciones (derecha de la ventana única).
 *
 * Cada pestaña tiene una cabecera (avatar clicable, nombre, estado),
 * los mensajes en globos (msgview.c) y la entrada de texto. En los grupos
 * se agrega a la derecha la lista de participantes.
 *
 * Enter envía, Shift+Enter agrega una línea, Ctrl+W cierra la pestaña.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <glib/gstdio.h>
#include "gallery.h"
#include "search.h"
#include "files.h"
#include "ui.h"
#include "store.h"
#include "avatar.h"
#include "msgview.h"
#include "media.h"
#include "http.h"
#include "i18n.h"
#include "emoji.h"

enum { O_ICON, O_MARKUP, O_NICK, O_SORT, O_N };

typedef struct {
    char *bare;
    gboolean room;
    GtkWidget *page, *entry;
    GtkWidget *tab_icon, *tab_label;
    GtkWidget *head_img, *head_name, *head_status, *head_more;
    GtkListStore *occ;
    GtkWidget *occ_view;
    MsgView *mv;
    int unread;
    gboolean joined_shown;
    char *last_markable;      /* último mensaje recibido que pide "leído" */
    char *last_out_id, *last_out_body; /* para corregirlo con ↑ */
    char *edit_body;          /* texto original del que se corrige */
    char *edit_id;            /* corrigiendo este mensaje (NULL: no) */
    GtkWidget *edit_bar;
    GtkWidget *uploads;       /* filas de archivos subiéndose */
    gint64 last_seen;         /* última vez que fue la pestaña visible */
    GtkWidget *entry_sw;
    int entry_w;              /* ancho con el que se midió la entrada */
    gboolean omemo;           /* cifrar lo que se manda */
    GtkWidget *lock_img, *lock_btn;
    GtkWidget *who_bar, *who_label, *who_add, *who_block, *who_ignore,
              *who_unblock;       /* "no está en tus contactos" / bloqueado */
    /* mensajes anteriores (al subir hasta arriba) */
    int rows;                 /* cuántos del historial se muestran */
    int loaded;               /* cuántos devolvió la última carga */
    gboolean db_done;         /* ya se mostró todo lo guardado */
    gboolean srv_done;        /* el servidor no tiene nada más viejo */
    gboolean srv_loading;
    /* completar apodos con Tab en grupos */
    GPtrArray *tab_cands;     /* candidatos del Tab en curso */
    int tab_i;
    char *tab_done;           /* lo que dejó el último Tab (para seguir) */
    int tab_start;            /* offset donde empieza la palabra */
} Conv;

static struct {
    GtkWidget *win, *nb, *placeholder, *box;
    GHashTable *convs; /* bare -> Conv* */
    GHashTable *closed_unread; /* grupos sin pestaña: bare -> no leídos */
    CoreState last_state;
} W;

static void update_placeholder(void);
static void update_who_bar(Conv *c);
static GtkWidget *build_who_bar(Conv *c);
static Conv *get_conv(const char *bare, gboolean create);

/* ------------------------------------------------------------------ */

static void conv_free(gpointer p)
{
    Conv *c = p;
    g_free(c->bare);
    g_free(c->last_markable);
    g_free(c->last_out_id);
    g_free(c->last_out_body);
    g_free(c->edit_body);
    g_free(c->edit_id);
    if (c->tab_cands)
        g_ptr_array_free(c->tab_cands, TRUE);
    g_free(c->tab_done);
    if (c->occ)
        g_object_unref(c->occ);
    g_free(c);
}

static Conv *current_conv(void)
{
    int n;
    if (!W.nb)
        return NULL;
    n = gtk_notebook_get_current_page(GTK_NOTEBOOK(W.nb));
    if (n < 0)
        return NULL;
    return g_object_get_data(G_OBJECT(gtk_notebook_get_nth_page(
                                 GTK_NOTEBOOK(W.nb), n)), "conv");
}

const char *chat_current_peer(void)
{
    Conv *c = current_conv();
    return c ? c->bare : NULL;
}

char *app_default_nick(void)
{
    const char *j = app_account_jid(), *at;
    if (!j)
        return g_strdup("yo");
    at = strchr(j, '@');
    return at ? g_strndup(j, at - j) : g_strdup(j);
}

static const char *conv_name(Conv *c)
{
    return c->room ? groups_name(c->bare) : buddy_display_name(c->bare);
}

static void update_title(void)
{
    Conv *c = current_conv();
    int total = 0;
    GHashTableIter hi;
    gpointer k, v;
    char *t;
    if (!W.win)
        return;
    g_hash_table_iter_init(&hi, W.convs);
    while (g_hash_table_iter_next(&hi, &k, &v))
        total += ((Conv *)v)->unread;
    if (!c)
        t = total ? g_strdup_printf("(%d) " RHINO_NAME, total)
                  : g_strdup(RHINO_NAME);
    else
        t = total ? g_strdup_printf("(%d) %s — " RHINO_NAME, total, conv_name(c))
                  : g_strdup_printf("%s — " RHINO_NAME, conv_name(c));
    gtk_window_set_title(GTK_WINDOW(W.win), t);
    g_free(t);
}

static void update_tab_label(Conv *c)
{
    char *esc = g_markup_escape_text(conv_name(c), -1);
    char *m = c->unread
        ? g_strdup_printf("<b>%s (%d)</b>", esc, c->unread)
        : g_strdup(esc);
    gtk_label_set_markup(GTK_LABEL(c->tab_label), m);
    g_free(esc);
    g_free(m);
}

/* primera línea con texto del tema de una sala; *more = hay más */
static char *subject_first_line(const char *subj, gboolean *more)
{
    const char *p = subj, *nl;
    char *r;
    while (*p == '\n' || *p == '\r' || *p == ' ')
        p++;
    nl = strpbrk(p, "\r\n");
    r = nl ? g_strndup(p, nl - p) : g_strdup(p);
    *more = nl != NULL || g_utf8_strlen(r, -1) > 80;
    return r;
}

/* el tema completo de la sala, con los enlaces que se pueden abrir */
static void show_subject(Conv *c)
{
    const char *subj = core_muc_subject(c->bare);
    GtkWidget *d, *sw, *l, *vp;
    char *title, *m;
    if (!subj || !*subj)
        return;
    title = g_strdup_printf(_("Topic of %s"), conv_name(c));
    d = gtk_dialog_new_with_buttons(title, GTK_WINDOW(W.win),
                                    GTK_DIALOG_DESTROY_WITH_PARENT,
                                    GTK_STOCK_CLOSE, GTK_RESPONSE_CLOSE, NULL);
    g_free(title);
    gtk_window_set_default_size(GTK_WINDOW(d), 560, 420);
    m = msgview_linkify(subj);
    l = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(l), m);
    g_free(m);
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_label_set_line_wrap_mode(GTK_LABEL(l), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_selectable(GTK_LABEL(l), TRUE);
    gtk_misc_set_alignment(GTK_MISC(l), 0.0, 0.0);
    gtk_misc_set_padding(GTK_MISC(l), 10, 10);
    gtk_widget_set_size_request(l, 500, -1);
    g_signal_connect(l, "activate-link", G_CALLBACK(msgview_on_link), NULL);
    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER,
                                   GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    vp = gtk_viewport_new(NULL, NULL);
    gtk_viewport_set_shadow_type(GTK_VIEWPORT(vp), GTK_SHADOW_NONE);
    gtk_container_add(GTK_CONTAINER(vp), l);
    gtk_container_add(GTK_CONTAINER(sw), vp);
    gtk_container_set_border_width(GTK_CONTAINER(sw), 6);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(d)->vbox), sw, TRUE, TRUE, 0);
    g_signal_connect(d, "response", G_CALLBACK(gtk_widget_destroy), NULL);
    gtk_widget_show_all(d);
    /* que no arranque con todo el texto seleccionado */
    gtk_label_select_region(GTK_LABEL(l), 0, 0);
}

static void on_more_clicked(GtkButton *b, gpointer ud)
{
    (void)b;
    show_subject(ud);
}

static void update_header(Conv *c)
{
    char *esc = g_markup_escape_text(conv_name(c), -1);
    char *jid = g_markup_escape_text(c->bare, -1);
    char *m, *st, *via = NULL;
    /* con varias cuentas: desde cuál se habla */
    if (app_account_n() > 1) {
        int a = core_account_for(c->bare);
        char *aj = g_markup_escape_text(core_account_jid(a) ? core_account_jid(a) : "", -1);
        via = g_strdup_printf("  <span foreground=\"%s\">\342\227\217</span> "
                              "<span foreground=\"#808080\" size=\"small\">%s</span>",
                              app_account_color(a), aj);
        g_free(aj);
    }
    m = g_strdup_printf("<span size=\"large\" weight=\"bold\">%s</span>  "
                        "<span foreground=\"#808080\">%s</span>%s", esc, jid,
                        via ? via : "");
    g_free(via);
    GdkPixbuf *head, *tab;
    gtk_label_set_markup(GTK_LABEL(c->head_name), m);

    if (c->room) {
        const char *subj = core_muc_subject(c->bare);
        gboolean more = FALSE;
        if (!core_muc_joined(c->bare))
            st = g_strdup(_("You are not in the group"));
        else if (subj && *subj) {
            /* sólo la primera línea con texto: un tema largo (reglas,
               enlaces…) se ve entero con "más…" */
            char *first = subject_first_line(subj, &more);
            st = g_strdup_printf(ngettext("%s  ·  %d participant", "%s  ·  %d participants",
                                          core_muc_count(c->bare)),
                                 first, core_muc_count(c->bare));
            g_free(first);
        } else
            st = g_strdup_printf(ngettext("%d participant", "%d participants",
                                          core_muc_count(c->bare)), core_muc_count(c->bare));
        head = avatar_get_room(c->bare, conv_name(c), HEAD_AVATAR);
        tab = avatar_get_room(c->bare, conv_name(c), 16);
    } else {
        const char *status = NULL;
        PresenceShow s = core_best_presence(c->bare, &status);
        st = status && *status
            ? g_strdup_printf("%s — %s", core_show_label(s), status)
            : g_strdup(core_show_label(s));
        head = avatar_get_status(c->bare, conv_name(c), HEAD_AVATAR, s);
        tab = avatar_get_status(c->bare, conv_name(c), 16, s);
    }
    gtk_label_set_text(GTK_LABEL(c->head_status), st);
    if (c->head_more) {
        const char *subj = c->room && core_muc_joined(c->bare)
                           ? core_muc_subject(c->bare) : NULL;
        gtk_widget_set_visible(c->head_more, subj && *subj);
    }
    gtk_image_set_from_pixbuf(GTK_IMAGE(c->head_img), head);
    gtk_image_set_from_pixbuf(GTK_IMAGE(c->tab_icon), tab);
    g_object_unref(head);
    g_object_unref(tab);
    update_tab_label(c);
    g_free(esc); g_free(jid); g_free(m); g_free(st);
}

static void set_unread(Conv *c, int n)
{
    c->unread = n;
    update_tab_label(c);
    update_title();
    buddy_set_unread(c->bare, n);
}

/* XEP-0333: avisarle al contacto que ya vimos sus mensajes */
static void send_displayed(Conv *c)
{
    if (!c || c->room || !c->last_markable)
        return;
    if (core_state_for(c->bare) != CORE_CONNECTED)
        return; /* queda pendiente para cuando volvamos a mirar */
    core_send_displayed(c->bare, c->last_markable);
    g_free(c->last_markable);
    c->last_markable = NULL;
}

static void mark_read(Conv *c)
{
    if (!c)
        return;
    /* también lo que quedó contado en la barra sin pestaña abierta (p.ej.
       lo que trajo el archivo al conectar): si no, el número no se iba */
    if (c->unread || buddy_get_unread(c->bare))
        set_unread(c, 0);
    send_displayed(c);
}

/* referencia de un mensaje en la vista: quién lo mandó + su id.
   Así una corrección sólo puede cambiar mensajes del mismo remitente. */
static char *msg_ref(Conv *c, gboolean outgoing, const char *nick,
                     const char *id)
{
    if (!id || !*id)
        return NULL;
    if (c->room)
        return g_strdup_printf("%s\n%s", nick ? nick : "", id);
    return g_strdup_printf("%c\n%s", outgoing ? 'o' : 'i', id);
}

static void remember_out(Conv *c, const char *id, const char *body)
{
    if (!id || !*id)
        return;
    g_free(c->last_out_id);
    g_free(c->last_out_body);
    c->last_out_id = g_strdup(id);
    c->last_out_body = g_strdup(body);
}

/* ------------------------------------------------------------------ */
/* mensajes                                                            */

static void show_msg_full(Conv *c, gboolean outgoing, gint64 ts, const char *nick,
                          const char *body, gboolean history, gboolean priv,
                          const char *id, int status, gboolean edited, int enc,
                          gboolean retracted)
{
    MsgItem m;
    char *key = NULL, *ref = msg_ref(c, outgoing, nick, id);
    memset(&m, 0, sizeof m);
    m.encryption = enc;
    m.ref = ref;
    m.status = status;
    m.edited = edited;
    m.outgoing = outgoing;
    m.ts = ts;
    m.body = body;
    m.history = history;
    m.priv = priv;
    if (outgoing) {
        /* los propios llevan nuestro avatar (el de la cuenta con que se habla) */
        key = g_strdup(app_account_for(c->bare));
        m.name = c->room && nick && *nick ? nick : (key ? key : "");
        m.show_name = c->room;
    } else if (c->room) {
        const char *real = nick ? core_muc_real_jid(c->bare, nick) : NULL;
        key = real ? g_strdup(real) : g_strdup_printf("%s/%s", c->bare,
                                                      nick ? nick : "");
        m.name = nick;
        m.show_name = TRUE;
    } else {
        key = g_strdup(c->bare);
        m.name = buddy_display_name(c->bare);
    }
    /* adjuntos: se bajan solos en grupos y de contactos; de desconocidos
       se pide un clic (bajarlos les revelaría nuestra dirección IP) */
    m.autoload = c->room || outgoing || buddy_is_contact(c->bare);
    m.key = key;
    m.retracted = retracted;
    if (!retracted && media_kind(body) != MEDIA_NONE)
        files_assign(body, c->bare, ts);   /* su lugar en la carpeta del chat */
    msgview_add(c->mv, &m);
    g_free(key);
    g_free(ref);
}

static void show_msg(Conv *c, gboolean outgoing, gint64 ts, const char *nick,
                     const char *body, gboolean history, gboolean priv,
                     const char *id, int status, gboolean edited, int enc)
{
    show_msg_full(c, outgoing, ts, nick, body, history, priv, id, status, edited,
                  enc, FALSE);
}

/* ---- reacciones (XEP-0444) ---- */

/* quién somos en las reacciones de esa conversación */
static const char *react_me(Conv *c)
{
    return c->room ? core_muc_nick(c->bare) : app_account_for(c->bare);
}

static void show_reactions(Conv *c, const char *msg_id, gboolean outgoing,
                           const char *nick)
{
    char *who = NULL, *ref, *sum;
    if (!c || !msg_id)
        return;
    sum = reaction_summary(app_account_for(c->bare), c->bare, msg_id, NULL, NULL, &who);
    ref = msg_ref(c, outgoing, nick, msg_id);
    msgview_set_reactions(c->mv, ref, sum, who);
    g_free(ref);
    g_free(sum);
    g_free(who);
}

/* llegó el conjunto de reacciones de alguien a un mensaje */
void chat_reaction(const char *peer, const char *sender, const char *target,
                   const char *emojis, gboolean own, gint64 ts)
{
    Conv *c = W.convs ? g_hash_table_lookup(W.convs, peer) : NULL;
    const char *acc = app_account_jid();
    gboolean out = FALSE;
    char *nick = NULL;
    char *mid = history_find_target(acc, peer, target, &out, &nick);
    (void)own;
    /* se guarda con el id del mensaje (en grupos llega el de la sala) */
    reaction_set(acc, peer, mid ? mid : target, sender, emojis, ts);
    if (c && mid)
        show_reactions(c, mid, out, nick);
    g_free(mid);
    g_free(nick);
}

typedef struct {
    char *bare, *msg_id, *nick, *emoji;
    gboolean outgoing;
} ReactAct;

static void react_act_free(gpointer p, GClosure *cl)
{
    ReactAct *a = p;
    (void)cl;
    g_free(a->bare);
    g_free(a->msg_id);
    g_free(a->nick);
    g_free(a->emoji);
    g_free(a);
}

/* elegir un emoji del menú: lo agrega o lo saca de nuestras reacciones */
static void on_react(GtkMenuItem *mi, gpointer ud)
{
    ReactAct *a = ud;
    Conv *c = W.convs ? g_hash_table_lookup(W.convs, a->bare) : NULL;
    const char *acc, *me;
    char *mine = NULL, *sum, *target, **v, **p;
    GString *n = g_string_new(NULL);
    gboolean had = FALSE;
    (void)mi;
    if (!c || !(me = react_me(c))) {
        g_string_free(n, TRUE);
        return;
    }
    acc = app_account_for(c->bare);
    sum = reaction_summary(acc, c->bare, a->msg_id, me, &mine, NULL);
    g_free(sum);
    v = g_strsplit(mine ? mine : "", "\n", 0);
    for (p = v; *p; p++) {
        if (!**p)
            continue;
        if (!strcmp(*p, a->emoji)) {
            had = TRUE;
            continue;
        }
        g_string_append_printf(n, "%s%s", n->len ? "\n" : "", *p);
    }
    g_strfreev(v);
    g_free(mine);
    if (!had)
        g_string_append_printf(n, "%s%s", n->len ? "\n" : "", a->emoji);
    /* en grupos se apunta al id que puso la sala */
    target = c->room ? history_room_sid(acc, c->bare, a->msg_id) : NULL;
    if (core_send_reactions(c->bare, c->room, target ? target : a->msg_id, n->str)) {
        reaction_set(acc, c->bare, a->msg_id, me, n->str,
                     g_get_real_time() / G_USEC_PER_SEC);
        show_reactions(c, a->msg_id, a->outgoing, a->nick);
    }
    g_free(target);
    g_string_free(n, TRUE);
}

/* Reaccionar ▸ 👍 ❤️ 😂 😮 😢 🙏 👌 (✓ las que ya pusimos) */
static void add_react_menu(GtkMenuShell *menu, Conv *c, const char *ref,
                           gboolean outgoing)
{
    static const char *const em[] = {
        "\xf0\x9f\x91\x8d", "\xe2\x9d\xa4\xef\xb8\x8f", "\xf0\x9f\x98\x82",
        "\xf0\x9f\x98\xae", "\xf0\x9f\x98\xa2", "\xf0\x9f\x99\x8f",
        "\xf0\x9f\x91\x8c", NULL
    };
    const char *nl = strchr(ref, '\n'), *me = react_me(c);
    char *nick = c->room ? g_strndup(ref, nl - ref) : NULL, *mine = NULL, *s;
    GtkWidget *item, *sub = gtk_menu_new();
    int i;
    s = reaction_summary(app_account_for(c->bare), c->bare, nl + 1, me, &mine, NULL);
    g_free(s);
    for (i = 0; em[i]; i++) {
        GtkWidget *mi = gtk_check_menu_item_new(), *l = gtk_label_new(NULL);
        char *e1 = emoji_markup(em[i]);
        char *mk = g_strdup_printf("<span size=\"large\">%s</span>", e1);
        ReactAct *a = g_new0(ReactAct, 1);
        g_free(e1);
        gboolean on = FALSE;
        if (mine) {
            char **v = g_strsplit(mine, "\n", 0), **p;
            for (p = v; *p; p++)
                if (!strcmp(*p, em[i]))
                    on = TRUE;
            g_strfreev(v);
        }
        gtk_label_set_markup(GTK_LABEL(l), mk);
        g_free(mk);
        gtk_misc_set_alignment(GTK_MISC(l), 0.0, 0.5);
        gtk_container_add(GTK_CONTAINER(mi), l);
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(mi), on);
        a->bare = g_strdup(c->bare);
        a->msg_id = g_strdup(nl + 1);
        a->nick = g_strdup(nick);
        a->emoji = g_strdup(em[i]);
        a->outgoing = outgoing;
        g_signal_connect_data(mi, "activate", G_CALLBACK(on_react), a,
                              react_act_free, 0);
        gtk_menu_shell_append(GTK_MENU_SHELL(sub), mi);
    }
    g_free(mine);
    g_free(nick);
    item = gtk_menu_item_new_with_mnemonic(_("Rea_ct"));
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(item), sub);
    gtk_widget_show_all(item);
    gtk_menu_shell_append(menu, item);
}

static void history_cb(const HistoryRow *r, gpointer ud)
{
    Conv *c = ud;
    c->loaded++;
    show_msg_full(c, r->outgoing, r->ts, r->sender, r->body, TRUE, FALSE,
                  r->msg_id, r->status, r->edited, r->encryption, r->retracted);
    if (!r->retracted)
        show_reactions(c, r->msg_id, r->outgoing, r->sender);
    if (r->outgoing && !r->retracted)
        remember_out(c, r->msg_id, r->body);
}

/* (re)carga la vista con los últimos c->rows mensajes guardados; keep:
   quedarse mirando lo mismo (se agregaron mensajes arriba) */
static void conv_reload(Conv *c, gboolean keep)
{
    if (keep)
        msgview_keep_position(c->mv);
    msgview_sleep(c->mv);
    msgview_wake(c->mv);
    if (!keep)
        msgview_scroll_end(c->mv);
    msgview_set_max_rows(c->mv, c->rows + 50);
    c->loaded = 0;
    history_load_last(app_account_for(c->bare), c->bare, c->rows, history_cb, c);
    if (c->loaded < c->rows)
        c->db_done = TRUE;
}

/* llegó arriba de todo: 100 más del historial y, cuando no hay más
   guardados, se le piden al archivo del servidor */
static void on_view_top(MsgView *mv, gpointer ud)
{
    Conv *c = ud;
    gint64 oldest;
    (void)mv;
    if (!c->db_done) {
        c->rows += 100;
        conv_reload(c, TRUE);
        return;
    }
    if (c->srv_done || c->srv_loading || core_state_for(c->bare) != CORE_CONNECTED)
        return;
    oldest = history_oldest_peer(app_account_for(c->bare), c->bare);
    if (core_mam_older(c->bare, c->room, oldest)) {
        c->srv_loading = TRUE;
        gtk_widget_set_tooltip_text(msgview_widget(c->mv),
                                    _("Loading older messages from the server…"));
    }
}

/* ------------------------------------------------------------------ */
/* corregir el último mensaje propio (↑ con la entrada vacía)          */

static void edit_stop(Conv *c)
{
    g_free(c->edit_id);
    c->edit_id = NULL;
    if (c->edit_bar)
        gtk_widget_hide(c->edit_bar);
}

static void edit_start_with(Conv *c, const char *id, const char *text)
{
    GtkTextBuffer *eb = gtk_text_view_get_buffer(GTK_TEXT_VIEW(c->entry));
    GtkTextIter end;
    char *t = g_strdup(text);
    g_free(c->edit_id);
    g_free(c->edit_body);
    c->edit_id = g_strdup(id);
    c->edit_body = t;
    gtk_text_buffer_set_text(eb, t, -1);
    gtk_text_buffer_get_end_iter(eb, &end);
    gtk_text_buffer_place_cursor(eb, &end);
    gtk_widget_show(c->edit_bar);
    gtk_widget_grab_focus(c->entry);
}

static void edit_start(Conv *c)
{
    edit_start_with(c, c->last_out_id, c->last_out_body);
}

static void on_edit_cancel(GtkButton *b, gpointer ud)
{
    Conv *c = ud;
    (void)b;
    edit_stop(c);
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(c->entry)),
                             "", -1);
    gtk_widget_grab_focus(c->entry);
}

/* ------------------------------------------------------------------ */
/* menú del globo: editar, borrar para todos, borrar sólo acá           */

typedef struct {
    char *bare, *ref, *text;
    gboolean outgoing;
} BubbleAct;

static void bubble_act_free(gpointer p, GClosure *cl)
{
    BubbleAct *a = p;
    (void)cl;
    g_free(a->bare);
    g_free(a->ref);
    g_free(a->text);
    g_free(a);
}

static Conv *act_conv(BubbleAct *a)
{
    return W.convs ? g_hash_table_lookup(W.convs, a->bare) : NULL;
}

/* ref = "o\nID" / "i\nID" (1 a 1) o "apodo\nID" (grupos) */
static char *ref_nick(Conv *c, const char *ref)
{
    const char *nl = strchr(ref, '\n');
    return c->room && nl ? g_strndup(ref, nl - ref) : NULL;
}

static const char *ref_id(const char *ref)
{
    const char *nl = strchr(ref, '\n');
    return nl ? nl + 1 : ref;
}

static gboolean ask(Conv *c, const char *title, const char *text, const char *ok)
{
    GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(W.win), GTK_DIALOG_MODAL,
                                          GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE,
                                          "%s", title);
    int r;
    (void)c;
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", text);
    gtk_dialog_add_buttons(GTK_DIALOG(d), GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                           ok, GTK_RESPONSE_ACCEPT, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_CANCEL);
    r = gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
    return r == GTK_RESPONSE_ACCEPT;
}

static void on_act_edit(GtkMenuItem *mi, gpointer ud)
{
    BubbleAct *a = ud;
    Conv *c = act_conv(a);
    (void)mi;
    if (c)
        edit_start_with(c, ref_id(a->ref), a->text);
}

static void on_act_retract(GtkMenuItem *mi, gpointer ud)
{
    BubbleAct *a = ud;
    Conv *c = act_conv(a);
    const char *id = ref_id(a->ref);
    char *nick, *target = NULL, *done;
    (void)mi;
    if (!c)
        return;
    if (!ask(c, _("Delete this message for everyone?"),
             _("It will be deleted in the apps of everyone in this conversation that "
               "support it (Conversations, Gajim, Dino and others). Apps that don't "
               "will keep showing it."), _("_Delete for Everyone")))
        return;
    if (core_state_for(c->bare) != CORE_CONNECTED) {
        msgview_info(c->mv, _("No connection: the message was not deleted."), MSG_ERROR);
        return;
    }
    nick = ref_nick(c, a->ref);
    if (c->room) {
        /* en grupos se nombra con el id que le dio la sala */
        target = history_stanza_id(app_account_for(c->bare), c->bare, id);
        if (!target || !*target || !g_strcmp0(target, id)) {
            g_free(target);
            target = g_strdup(id);
        }
    } else
        target = g_strdup(id);
    if (!core_send_retract(c->bare, c->room, target)) {
        msgview_info(c->mv, _("The message could not be deleted."), MSG_ERROR);
    } else {
        done = history_retract(app_account_for(c->bare), c->bare, nick, TRUE, id, FALSE);
        g_free(done);
        msgview_retract(c->mv, a->ref);
        if (!g_strcmp0(id, c->last_out_id)) {
            g_free(c->last_out_id);
            c->last_out_id = NULL;
        }
        buddy_recent_changed();
    }
    g_free(target);
    g_free(nick);
}

static void on_act_delete_local(GtkMenuItem *mi, gpointer ud)
{
    BubbleAct *a = ud;
    Conv *c = act_conv(a);
    char *nick;
    (void)mi;
    if (!c || !ask(c, _("Delete this message from this computer?"),
                   _("It is removed only from RhinoChat's history here; the other "
                     "people keep it."), GTK_STOCK_DELETE))
        return;
    nick = ref_nick(c, a->ref);
    history_delete(app_account_for(c->bare), c->bare, a->outgoing ? (c->room ? nick : NULL) : nick,
                   a->outgoing, ref_id(a->ref));
    msgview_remove(c->mv, a->ref);
    buddy_recent_changed();
    g_free(nick);
}

static void add_act(GtkMenuShell *menu, const char *label, const char *stock,
                    GCallback cb, Conv *c, const char *ref, gboolean out, const char *text)
{
    BubbleAct *a = g_new0(BubbleAct, 1);
    GtkWidget *mi = gtk_image_menu_item_new_with_mnemonic(label);
    gtk_image_menu_item_set_image(GTK_IMAGE_MENU_ITEM(mi),
                                  gtk_image_new_from_stock(stock, GTK_ICON_SIZE_MENU));
    a->bare = g_strdup(c->bare);
    a->ref = g_strdup(ref);
    a->text = g_strdup(text);
    a->outgoing = out;
    g_signal_connect_data(mi, "activate", cb, a, bubble_act_free, 0);
    gtk_menu_shell_append(menu, mi);
    gtk_widget_show(mi);
}

static void on_act_copy(GtkMenuItem *mi, gpointer ud)
{
    BubbleAct *a = ud;
    (void)mi;
    gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), a->text, -1);
}

static void on_bubble_menu(GtkMenuShell *menu, const char *ref, gboolean outgoing,
                           const char *text, gpointer ud)
{
    Conv *c = ud;
    if (!ref || !*ref || !strchr(ref, '\n'))
        return;
    if (core_state_for(c->bare) == CORE_CONNECTED &&
        (!c->room || core_muc_nick(c->bare)))
        add_react_menu(menu, c, ref, outgoing);
    if (text && *text && media_kind(text) == MEDIA_NONE)
        add_act(menu, _("Copy the _Whole Message"), GTK_STOCK_COPY,
                G_CALLBACK(on_act_copy), c, ref, outgoing, text);
    if (outgoing && text && media_kind(text) == MEDIA_NONE)
        add_act(menu, _("_Edit"), GTK_STOCK_EDIT, G_CALLBACK(on_act_edit), c, ref,
                outgoing, text);
    if (outgoing)
        add_act(menu, _("Delete for _Everyone…"), GTK_STOCK_DELETE,
                G_CALLBACK(on_act_retract), c, ref, outgoing, text);
    add_act(menu, _("Delete for _Me…"), GTK_STOCK_REMOVE,
            G_CALLBACK(on_act_delete_local), c, ref, outgoing, text);
}

/* otro borró un mensaje para todos (o nosotros desde otro dispositivo) */
void chat_retracted(const char *peer, const char *nick, const char *target,
                    gboolean own, gboolean groupchat)
{
    Conv *c = W.convs ? g_hash_table_lookup(W.convs, peer) : NULL;
    const char *who = groupchat ? (nick && *nick ? nick : NULL) : NULL;
    char *msg = history_retract(app_account_jid(), peer, who, own, target, groupchat);
    if (!msg && groupchat)   /* salas sin stanza-id: el id del mensaje */
        msg = history_retract(app_account_jid(), peer, who, own, target, FALSE);
    if (msg && c) {
        char *ref = msg_ref(c, own, who, msg);
        msgview_retract(c->mv, ref);
        g_free(ref);
    }
    if (msg)
        buddy_recent_changed();
    g_free(msg);
}

/* mensaje 1 a 1 enviado: historial y globo (o corrección del original) */
static void sent_ok(Conv *c, const char *id, const char *orig,
                    const char *text, int enc)
{
    char *mid = g_strdup(id);
    if (orig) {
        char *r1 = msg_ref(c, TRUE, NULL, orig), *r2 = msg_ref(c, TRUE, NULL, mid);
        history_correct(app_account_for(c->bare), c->bare, NULL, TRUE, orig, text);
        msgview_correct(c->mv, r1, r2, text);
        if (!g_strcmp0(orig, c->last_out_id))
            remember_out(c, orig, text);
        g_free(r1);
        g_free(r2);
    } else {
        gint64 now = g_get_real_time() / G_USEC_PER_SEC;
        history_add_enc(app_account_for(c->bare), c->bare, NULL, TRUE, now, text,
                        mid, mid, enc);
        show_msg(c, TRUE, now, NULL, text, FALSE, FALSE, mid, 0, FALSE, enc);
        remember_out(c, mid, text);
    }
    buddy_recent_changed();
    msgview_scroll_end(c->mv);
    g_free(mid);
}

/* ------------------------------------------------------------------ */
/* OMEMO                                                               */

typedef struct {
    char *bare, *text, *orig;
} EncSend;

static void enc_sent(const char *to, const char *id, const char *error,
                     gpointer ud)
{
    EncSend *e = ud;
    Conv *c = get_conv(e->bare, FALSE);
    (void)to;
    if (c && error) {
        GtkTextBuffer *eb = gtk_text_view_get_buffer(GTK_TEXT_VIEW(c->entry));
        char *t = g_strdup_printf(_("Not sent with OMEMO: %s."), error);
        msgview_info(c->mv, t, MSG_ERROR);
        g_free(t);
        /* que no se pierda lo escrito */
        if (gtk_text_buffer_get_char_count(eb) == 0)
            gtk_text_buffer_set_text(eb, e->text, -1);
    } else if (c && id && !c->room) {
        sent_ok(c, id, e->orig, e->text, CORE_ENC_OMEMO);
    }
    /* en grupos el mensaje se muestra cuando la sala lo devuelve */
    g_free(e->bare); g_free(e->text); g_free(e->orig);
    g_free(e);
}

static void send_encrypted(Conv *c, const char *text, const char *orig)
{
    EncSend *e;
    char **jids = NULL;
    if (c->room) {
        jids = core_muc_real_jids(c->bare);
        if (!jids) {
            msgview_info(c->mv, _("OMEMO only works in groups where everyone "
                                  "can see the real addresses (non-anonymous). "
                                  "The message was not sent."), MSG_ERROR);
            return;
        }
    }
    e = g_new0(EncSend, 1);
    e->bare = g_strdup(c->bare);
    e->text = g_strdup(text);
    e->orig = g_strdup(orig);
    core_omemo_send(c->bare, (const char **)jids, text, c->room, orig,
                    enc_sent, e);
    g_strfreev(jids);
}

static char *omemo_key(Conv *c)
{
    return g_strdup_printf("omemo:%s", c->bare);
}

static void lock_update(Conv *c)
{
    GdkPixbuf *pb;
    if (!c->lock_img)
        return;
    pb = c->omemo ? msgview_lock_pixbuf(16, TRUE, 0.20, 0.55, 0.25)
                  : msgview_lock_pixbuf(16, FALSE, 0.55, 0.55, 0.55);
    gtk_image_set_from_pixbuf(GTK_IMAGE(c->lock_img), pb);
    g_object_unref(pb);
    gtk_widget_set_tooltip_text(c->lock_btn, c->omemo
        ? _("Encrypted with OMEMO (click for options and fingerprints)")
        : _("Not encrypted (click to turn on OMEMO)"));
}

static void omemo_set(Conv *c, gboolean on, gboolean save)
{
    c->omemo = on;
    if (save) {
        char *k = omemo_key(c);
        store_set_str(k, on ? "on" : "off");
        g_free(k);
    }
    lock_update(c);
}

/* estado inicial: lo que eligió el usuario; si nunca eligió, cifrar con
   los contactos que tienen OMEMO (como Conversations) */
static void omemo_initial(Conv *c)
{
    char *k = omemo_key(c), *v = store_get_str(k);
    if (v && *v)
        c->omemo = !strcmp(v, "on");
    else
        c->omemo = !c->room && core_omemo_supported(c->bare);
    g_free(v);
    g_free(k);
    lock_update(c);
}

static void omemo_auto_on(Conv *c)
{
    char *k = omemo_key(c), *v = store_get_str(k);
    if (!(v && *v) && !c->omemo)
        omemo_set(c, TRUE, FALSE);
    g_free(v);
    g_free(k);
}

void chat_omemo_devices(const char *jid)
{
    Conv *c = get_conv(jid, FALSE);
    if (c && !c->room) {
        char *k = omemo_key(c), *v = store_get_str(k);
        if (!(v && *v) && !c->omemo && core_omemo_supported(jid))
            omemo_set(c, TRUE, FALSE);
        g_free(v);
        g_free(k);
    }
    omemo_dialog_refresh(jid);
}

/* opciones del candado: OMEMO o sin cifrar (radio) */
static void on_enc_choice(GtkCheckMenuItem *mi, gpointer ud)
{
    Conv *c = ud;
    gboolean omemo = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(mi), "omemo"));
    if (!gtk_check_menu_item_get_active(mi) || omemo == c->omemo)
        return;
    omemo_set(c, omemo, TRUE);
    if (c->omemo && !c->room)
        core_omemo_build_sessions(c->bare);
    msgview_info(c->mv, omemo ? _("Messages to this chat will be encrypted with OMEMO.")
                              : _("Encryption turned off: new messages to this chat "
                                  "will NOT be encrypted."),
                 omemo ? MSG_INFO : MSG_ERROR);
}

static void on_omemo_fps(GtkMenuItem *mi, gpointer ud)
{
    Conv *c = ud;
    (void)mi;
    omemo_dialog_show(c->bare, c->room);
}

static void on_lock_clicked(GtkButton *b, gpointer ud)
{
    Conv *c = ud;
    GtkWidget *m = gtk_menu_new(), *mi;
    (void)b;
    {
        GSList *grp = NULL;
        GtkWidget *on, *off;
        on = gtk_radio_menu_item_new_with_mnemonic(grp, _("Encrypt with _OMEMO"));
        grp = gtk_radio_menu_item_get_group(GTK_RADIO_MENU_ITEM(on));
        off = gtk_radio_menu_item_new_with_mnemonic(grp, _("_No encryption"));
        gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(c->omemo ? on : off), TRUE);
        g_object_set_data(G_OBJECT(on), "omemo", GINT_TO_POINTER(TRUE));
        g_object_set_data(G_OBJECT(off), "omemo", GINT_TO_POINTER(FALSE));
        g_signal_connect(on, "toggled", G_CALLBACK(on_enc_choice), c);
        g_signal_connect(off, "toggled", G_CALLBACK(on_enc_choice), c);
        gtk_menu_shell_append(GTK_MENU_SHELL(m), on);
        gtk_menu_shell_append(GTK_MENU_SHELL(m), off);
        gtk_menu_shell_append(GTK_MENU_SHELL(m), gtk_separator_menu_item_new());
    }
    mi = gtk_menu_item_new_with_mnemonic(_("OMEMO _fingerprints…"));
    g_signal_connect(mi, "activate", G_CALLBACK(on_omemo_fps), c);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), mi);
    gtk_widget_show_all(m);
    g_signal_connect(m, "deactivate", G_CALLBACK(menu_destroy_later), NULL);
    gtk_menu_popup(GTK_MENU(m), NULL, NULL, NULL, NULL, 0,
                   gtk_get_current_event_time());
}

static void send_current(Conv *c)
{
    GtkTextBuffer *eb = gtk_text_view_get_buffer(GTK_TEXT_VIEW(c->entry));
    GtkTextIter a, b;
    char *text;
    const char *id;

    gtk_text_buffer_get_bounds(eb, &a, &b);
    text = gtk_text_buffer_get_text(eb, &a, &b, FALSE);
    g_strchomp(text);
    if (!*text) {
        g_free(text);
        return;
    }
    if (core_state_for(c->bare) != CORE_CONNECTED) {
        msgview_info(c->mv, _("No connection: the message was not sent."), MSG_ERROR);
        g_free(text);
        return;
    }
    if (c->edit_id && !g_strcmp0(text, c->edit_body)) {
        /* sin cambios: no hay nada que corregir */
        edit_stop(c);
        gtk_text_buffer_set_text(eb, "", -1);
        g_free(text);
        return;
    }
    if (c->room && !core_muc_joined(c->bare)) {
        msgview_info(c->mv, _("You are not in the group: the message was not sent."),
                     MSG_ERROR);
        g_free(text);
        return;
    }
    if (c->omemo) {
        /* primero se limpia: si falla, enc_sent devuelve el texto */
        char *orig = g_strdup(c->edit_id);
        gtk_text_buffer_set_text(eb, "", -1);
        edit_stop(c);
        send_encrypted(c, text, orig);
        g_free(orig);
    } else if (c->room) {
        /* el grupo nos devuelve el mensaje (o la corrección): se muestra
           cuando vuelve */
        if (core_muc_send(c->bare, text, c->edit_id)) {
            gtk_text_buffer_set_text(eb, "", -1);
            edit_stop(c);
        }
    } else {
        char *orig = g_strdup(c->edit_id);
        id = core_send_message(c->bare, text, orig);
        if (id) {
            sent_ok(c, id, orig, text, CORE_ENC_NONE);
            gtk_text_buffer_set_text(eb, "", -1);
            edit_stop(c);
        }
        g_free(orig);
    }
    msgview_scroll_end(c->mv);
    g_free(text);
}

/* cambiaron las cuentas: la cabecera dice desde cuál se habla */
void chat_accounts_changed(void)
{
    GHashTableIter hi;
    gpointer k, v;
    if (!W.convs)
        return;
    g_hash_table_iter_init(&hi, W.convs);
    while (g_hash_table_iter_next(&hi, &k, &v))
        update_header(v);
}

/* se quitó una cuenta: cerrar sus conversaciones */
void chat_close_account(int i)
{
    GHashTableIter hi;
    gpointer k, v;
    GPtrArray *gone = g_ptr_array_new_with_free_func(g_free);
    guint n;
    if (!W.convs)
        return;
    g_hash_table_iter_init(&hi, W.convs);
    while (g_hash_table_iter_next(&hi, &k, &v))
        if (core_account_lookup(k) == i)
            g_ptr_array_add(gone, g_strdup(k));
    for (n = 0; n < gone->len; n++)
        chat_close(gone->pdata[n]);
    g_ptr_array_free(gone, TRUE);
}

/* ¿la conversación se cifra con OMEMO? (abierta o no) */
gboolean chat_uses_omemo(const char *bare)
{
    Conv *c = W.convs ? g_hash_table_lookup(W.convs, bare) : NULL;
    char *k, *v;
    gboolean on;
    if (c)
        return c->omemo;
    k = g_strdup_printf("omemo:%s", bare);
    v = store_get_str(k);
    on = v && *v ? !strcmp(v, "on") : core_omemo_supported(bare);
    g_free(v);
    g_free(k);
    return on;
}

void chat_close(const char *bare)
{
    Conv *c = W.convs ? g_hash_table_lookup(W.convs, bare) : NULL;
    int n;
    if (!c)
        return;
    n = gtk_notebook_page_num(GTK_NOTEBOOK(W.nb), c->page);
    if (n >= 0)
        gtk_notebook_remove_page(GTK_NOTEBOOK(W.nb), n);
    update_placeholder();
    update_title();
    app_trim_memory();
}

/* ---- Tab: completar el apodo de alguien de la sala ---- */

static void tab_reset(Conv *c)
{
    if (c->tab_cands)
        g_ptr_array_free(c->tab_cands, TRUE);
    c->tab_cands = NULL;
    g_clear_pointer(&c->tab_done, g_free);
}

typedef struct { GPtrArray *out; char *prefix; const char *own; } TabCtx;

static char *nick_fold(const char *s)
{
    char *n = g_utf8_normalize(s, -1, G_NORMALIZE_ALL), *f;
    GString *g = g_string_new(NULL);
    const char *p;
    f = g_utf8_casefold(n ? n : s, -1);
    /* sin tildes: "jose" completa "José" */
    for (p = f; *p; p = g_utf8_next_char(p)) {
        gunichar ch = g_utf8_get_char(p), d[4];
        if (g_unichar_fully_decompose(ch, FALSE, d, 4) > 0)
            ch = d[0];
        g_string_append_unichar(g, ch);
    }
    g_free(n);
    g_free(f);
    return g_string_free(g, FALSE);
}

static void tab_occ(const char *nick, PresenceShow show, const char *role,
                    const char *affil, const char *real_jid, gpointer ud)
{
    TabCtx *t = ud;
    char *f;
    (void)show; (void)role; (void)affil; (void)real_jid;
    if (!nick || !*nick || !g_strcmp0(nick, t->own))
        return;
    f = nick_fold(nick);
    if (g_str_has_prefix(f, t->prefix))
        g_ptr_array_add(t->out, g_strdup(nick));
    g_free(f);
}

static gint tab_cmp(gconstpointer a, gconstpointer b)
{
    return g_utf8_collate(*(char *const *)a, *(char *const *)b);
}

/* Tab: completa la palabra antes del cursor con un apodo de la sala; Tab
   otra vez pasa al siguiente (Mayús+Tab, al anterior). Al principio del
   mensaje agrega ": ", si no un espacio */
static gboolean tab_complete(Conv *c, gboolean back)
{
    GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(c->entry));
    GtkTextIter cur, st;
    char *before, *word, *ins;
    const char *nick;
    int n;
    gtk_text_buffer_get_iter_at_mark(b, &cur, gtk_text_buffer_get_insert(b));
    gtk_text_buffer_get_start_iter(b, &st);
    before = gtk_text_buffer_get_text(b, &st, &cur, FALSE);
    if (!(c->tab_cands && c->tab_done && g_str_has_suffix(before, c->tab_done) &&
          (int)(strlen(before) - strlen(c->tab_done)) == c->tab_start)) {
        /* Tab nuevo: buscar candidatos para la palabra actual */
        const char *w = before + strlen(before);
        TabCtx t;
        char *pre;
        while (w > before) {
            const char *p = g_utf8_prev_char(w);
            if (g_unichar_isspace(g_utf8_get_char(p)))
                break;
            w = p;
        }
        tab_reset(c);
        c->tab_start = w - before;
        pre = g_strdup(*w == '@' ? w + 1 : w);
        if (!*pre && *w != '@') {      /* sin letras no se completa nada */
            g_free(pre);
            g_free(before);
            return FALSE;
        }
        t.out = g_ptr_array_new_with_free_func(g_free);
        t.prefix = nick_fold(pre);
        t.own = core_muc_nick(c->bare);
        g_free(pre);
        core_muc_foreach(c->bare, tab_occ, &t);
        g_free(t.prefix);
        if (!t.out->len) {
            g_ptr_array_free(t.out, TRUE);
            g_free(before);
            gdk_beep();
            return TRUE;
        }
        g_ptr_array_sort(t.out, tab_cmp);
        c->tab_cands = t.out;
        c->tab_i = back ? (int)t.out->len - 1 : 0;
    } else {
        n = c->tab_cands->len;
        c->tab_i = (c->tab_i + (back ? n - 1 : 1)) % n;
    }
    nick = g_ptr_array_index(c->tab_cands, c->tab_i);
    word = g_strdup(before + c->tab_start);
    ins = g_strdup_printf("%s%s%s", *word == '@' ? "@" : "", nick,
                          c->tab_start == 0 ? ": " : " ");
    g_free(word);
    {
        /* reemplazar desde el comienzo de la palabra hasta el cursor */
        GtkTextIter a = st;
        gtk_text_iter_set_offset(&a, g_utf8_strlen(before, c->tab_start));
        gtk_text_buffer_delete(b, &a, &cur);
        gtk_text_buffer_insert(b, &a, ins, -1);
    }
    g_free(c->tab_done);
    c->tab_done = ins;
    g_free(before);
    return TRUE;
}

static gboolean on_entry_key(GtkWidget *w, GdkEventKey *ev, gpointer ud)
{
    Conv *c = ud;
    (void)w;
    if (c->room && (ev->keyval == GDK_Tab || ev->keyval == GDK_ISO_Left_Tab) &&
        !(ev->state & (GDK_CONTROL_MASK | GDK_MOD1_MASK)))
        return tab_complete(c, (ev->state & GDK_SHIFT_MASK) ||
                               ev->keyval == GDK_ISO_Left_Tab);
    if (ev->keyval != GDK_Shift_L && ev->keyval != GDK_Shift_R && c->tab_cands)
        tab_reset(c);
    if ((ev->keyval == GDK_Return || ev->keyval == GDK_KP_Enter) &&
        !(ev->state & (GDK_SHIFT_MASK | GDK_CONTROL_MASK))) {
        send_current(c);
        return TRUE;
    }
    /* ↑ con la entrada vacía: corregir el último mensaje enviado */
    if ((ev->keyval == GDK_Up || ev->keyval == GDK_KP_Up) &&
        !(ev->state & (GDK_SHIFT_MASK | GDK_CONTROL_MASK | GDK_MOD1_MASK)) &&
        c->last_out_id && !c->edit_id &&
        gtk_text_buffer_get_char_count(
            gtk_text_view_get_buffer(GTK_TEXT_VIEW(c->entry))) == 0) {
        edit_start(c);
        return TRUE;
    }
    if (ev->keyval == GDK_Escape && c->edit_id) {
        on_edit_cancel(NULL, c);
        return TRUE;
    }
    if ((ev->keyval == GDK_w || ev->keyval == GDK_W) &&
        (ev->state & GDK_CONTROL_MASK)) {
        chat_close(c->bare);
        return TRUE;
    }
    return FALSE;
}

static void on_send_clicked(GtkButton *b, gpointer ud)
{
    Conv *c = ud;
    (void)b;
    send_current(c);
    gtk_widget_grab_focus(c->entry);
}

static void on_close_clicked(GtkButton *b, gpointer ud)
{
    (void)b;
    chat_close(((Conv *)ud)->bare);
}

static void on_page_destroy(GtkWidget *w, gpointer ud)
{
    Conv *c = ud;
    (void)w;
    g_hash_table_remove(W.convs, c->bare);
}

static gboolean on_head_click(GtkWidget *w, GdkEventButton *ev, gpointer ud)
{
    Conv *c = ud;
    (void)w; (void)ev;
    if (c->room)
        profile_show_room(c->bare);
    else
        profile_show(c->bare, NULL);
    return TRUE;
}

/* clic en el avatar de un globo: la clave es un jid o "sala/apodo" */
static void on_bubble_avatar(const char *key, gpointer ud)
{
    Conv *c = ud;
    if (!key)
        return;
    if (c->room && g_str_has_prefix(key, c->bare) && key[strlen(c->bare)] == '/')
        profile_show(NULL, key);        /* sin jid real: sólo el apodo */
    else
        profile_show(key, NULL);
}

/* ------------------------------------------------------------------ */
/* participantes de un grupo                                           */

static int occ_rank(const char *role, const char *affil)
{
    if (!g_strcmp0(affil, "owner")) return 0;
    if (!g_strcmp0(affil, "admin")) return 1;
    if (!g_strcmp0(role, "moderator")) return 2;
    if (!g_strcmp0(role, "visitor")) return 4;
    return 3;
}

static gboolean find_occ(Conv *c, const char *nick, GtkTreeIter *it)
{
    GtkTreeModel *m = GTK_TREE_MODEL(c->occ);
    if (gtk_tree_model_get_iter_first(m, it))
        do {
            char *n;
            gboolean eq;
            gtk_tree_model_get(m, it, O_NICK, &n, -1);
            eq = !g_strcmp0(n, nick);
            g_free(n);
            if (eq)
                return TRUE;
        } while (gtk_tree_model_iter_next(m, it));
    return FALSE;
}

static void on_occ_activated(GtkTreeView *tv, GtkTreePath *p,
                             GtkTreeViewColumn *col, gpointer ud)
{
    Conv *c = ud;
    GtkTreeIter it;
    char *nick;
    (void)tv; (void)col;
    if (!gtk_tree_model_get_iter(GTK_TREE_MODEL(c->occ), &it, p))
        return;
    gtk_tree_model_get(GTK_TREE_MODEL(c->occ), &it, O_NICK, &nick, -1);
    /* doble clic: mencionar al participante */
    {
        GtkTextBuffer *eb = gtk_text_view_get_buffer(GTK_TEXT_VIEW(c->entry));
        char *t = g_strdup_printf("%s: ", nick);
        gtk_text_buffer_insert_at_cursor(eb, t, -1);
        g_free(t);
        gtk_widget_grab_focus(c->entry);
    }
    g_free(nick);
}

static gboolean on_occ_press(GtkWidget *w, GdkEventButton *ev, gpointer ud)
{
    Conv *c = ud;
    GtkTreePath *p;
    GtkTreeIter it;
    char *nick;
    if (ev->button != 3 || ev->type != GDK_BUTTON_PRESS ||
        !gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(w), (int)ev->x, (int)ev->y,
                                       &p, NULL, NULL, NULL))
        return FALSE;
    gtk_tree_model_get_iter(GTK_TREE_MODEL(c->occ), &it, p);
    gtk_tree_path_free(p);
    gtk_tree_model_get(GTK_TREE_MODEL(c->occ), &it, O_NICK, &nick, -1);
    groupadmin_occupant_menu(c->bare, nick, ev->button, ev->time);
    g_free(nick);
    return TRUE;
}

static GtkWidget *build_occupants(Conv *c)
{
    GtkWidget *sw, *tv;
    GtkTreeViewColumn *col;
    GtkCellRenderer *r;
    c->occ = gtk_list_store_new(O_N, GDK_TYPE_PIXBUF, G_TYPE_STRING,
                                G_TYPE_STRING, G_TYPE_STRING);
    gtk_tree_sortable_set_sort_column_id(GTK_TREE_SORTABLE(c->occ), O_SORT,
                                         GTK_SORT_ASCENDING);
    tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(c->occ));
    c->occ_view = tv;
    col = gtk_tree_view_column_new();
    gtk_tree_view_column_set_title(col, _("Participants"));
    r = gtk_cell_renderer_pixbuf_new();
    g_object_set(r, "xpad", 2, "ypad", 1, NULL);
    gtk_tree_view_column_pack_start(col, r, FALSE);
    gtk_tree_view_column_add_attribute(col, r, "pixbuf", O_ICON);
    r = gtk_cell_renderer_text_new();
    g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_END, NULL);
    gtk_tree_view_column_pack_start(col, r, TRUE);
    gtk_tree_view_column_add_attribute(col, r, "markup", O_MARKUP);
    gtk_tree_view_append_column(GTK_TREE_VIEW(tv), col);
    gtk_widget_set_tooltip_text(tv, _("Double click: mention · Right "
                                      "click: information and "
                                      "administration"));
    g_signal_connect(tv, "row-activated", G_CALLBACK(on_occ_activated), c);
    g_signal_connect(tv, "button-press-event", G_CALLBACK(on_occ_press), c);
    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER,
                                   GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sw), tv);
    gtk_widget_set_size_request(sw, 150, -1);
    return sw;
}

/* ------------------------------------------------------------------ */
/* panel                                                               */

/* ------------------------------------------------------------------ */
/* liberar las pestañas que no se miran (preferencia sleep_tabs)        */

static void conv_wake(Conv *c)
{
    c->last_seen = g_get_monotonic_time() / G_USEC_PER_SEC;
    if (!msgview_asleep(c->mv))
        return;
    msgview_wake(c->mv);
    history_load_last(app_account_for(c->bare), c->bare, c->rows, history_cb, c);
    msgview_scroll_end(c->mv);
}

static gboolean sleep_check(gpointer ud)
{
    gint64 now = g_get_monotonic_time() / G_USEC_PER_SEC;
    int mins = CLAMP(store_get_int("sleep_minutes", 10), 1, 1440);
    Conv *cur = current_conv();
    GHashTableIter it;
    gpointer k, v;
    gboolean freed = FALSE;
    (void)ud;
    if (cur)
        cur->last_seen = now;
    if (!W.convs || !store_get_int("sleep_tabs", 1))
        return TRUE;
    g_hash_table_iter_init(&it, W.convs);
    while (g_hash_table_iter_next(&it, &k, &v)) {
        Conv *c = v;
        if (c == cur || msgview_asleep(c->mv) || now - c->last_seen < mins * 60 ||
            media_playing_in(c->page))
            continue;
        msgview_sleep(c->mv);
        freed = TRUE;
    }
    if (freed)
        app_trim_memory();
    return TRUE;
}

static void on_switch_page(GtkNotebook *nb, gpointer page, guint n, gpointer ud)
{
    Conv *c = g_object_get_data(G_OBJECT(gtk_notebook_get_nth_page(nb, n)), "conv");
    (void)page; (void)ud;
    if (c) {
        conv_wake(c);
        mark_read(c);
        gtk_widget_grab_focus(c->entry);
    }
    buddy_select(c ? c->bare : NULL);
    update_title();
}

static gboolean on_focus_in(GtkWidget *w, GdkEventFocus *ev, gpointer ud)
{
    (void)ev; (void)ud;
    gtk_window_set_urgency_hint(GTK_WINDOW(w), FALSE);
    mark_read(current_conv());
    return FALSE;
}

static void update_placeholder(void)
{
    if (gtk_notebook_get_n_pages(GTK_NOTEBOOK(W.nb)) > 0) {
        gtk_widget_hide(W.placeholder);
        gtk_widget_show(W.nb);
    } else {
        gtk_widget_hide(W.nb);
        gtk_widget_show(W.placeholder);
    }
}

GtkWidget *chat_panel_create(GtkWidget *toplevel)
{
    W.convs = g_hash_table_new_full(g_str_hash, g_str_equal, NULL, conv_free);
    g_timeout_add_seconds(60, sleep_check, NULL);
    W.closed_unread = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    W.win = toplevel;
    W.box = gtk_vbox_new(FALSE, 0);
    W.nb = gtk_notebook_new();
    gtk_notebook_set_scrollable(GTK_NOTEBOOK(W.nb), TRUE);
    /* sin pestañas: se cambia de conversación desde la barra lateral */
    gtk_notebook_set_show_tabs(GTK_NOTEBOOK(W.nb), FALSE);
    gtk_notebook_set_show_border(GTK_NOTEBOOK(W.nb), FALSE);
    /* "_after": la señal se emite ANTES de cambiar de pestaña; conectada
       así, la pestaña actual ya es la nueva (antes el título mostraba
       la conversación anterior) */
    g_signal_connect_after(W.nb, "switch-page", G_CALLBACK(on_switch_page), NULL);
    {
        /* sin conversaciones: el rinoceronte y una ayuda */
        GtkWidget *img, *lbl;
        GdkPixbuf *logo = app_brand_logo(160);
        W.placeholder = gtk_vbox_new(FALSE, 10);
        img = logo ? gtk_image_new_from_pixbuf(logo) : gtk_image_new();
        if (logo)
            g_object_unref(logo);
        lbl = gtk_label_new(NULL);
        {
            char *m = g_strdup_printf("<span size=\"x-large\" weight=\"bold\" "
                                      "foreground=\"#5f6b82\">%s</span>\n"
                                      "<span foreground=\"#808080\">%s</span>", RHINO_NAME,
                                      _("Click a contact or a group to chat"));
            gtk_label_set_markup(GTK_LABEL(lbl), m);
            g_free(m);
        }
        gtk_label_set_justify(GTK_LABEL(lbl), GTK_JUSTIFY_CENTER);
        gtk_box_pack_start(GTK_BOX(W.placeholder), gtk_label_new(NULL), TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(W.placeholder), img, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(W.placeholder), lbl, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(W.placeholder), gtk_label_new(NULL), TRUE, TRUE, 0);
    }
    gtk_box_pack_start(GTK_BOX(W.box), W.nb, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(W.box), W.placeholder, TRUE, TRUE, 0);
    g_signal_connect(toplevel, "focus-in-event", G_CALLBACK(on_focus_in), NULL);
    gtk_widget_show_all(W.box);
    update_placeholder();
    return W.box;
}

static void fill_occ(const char *nick, PresenceShow show, const char *role,
                     const char *affil, const char *real_jid, gpointer ud)
{
    chat_muc_occupant(ud, nick, show, role, affil, real_jid, FALSE);
}

/* ------------------------------------------------------------------ */
/* enviar archivos                                                     */

typedef struct {
    char *bare, *path, *name, *ctype, *get_url;
    gboolean room;
    gint64 size;
    GtkWidget *row, *bar, *lbl;
    /* OMEMO: se sube una copia cifrada y la clave va en el mensaje */
    char *enc_path, *frag;
} Upload;

static void upload_free(gpointer p)
{
    Upload *u = p;
    g_free(u->bare); g_free(u->path); g_free(u->name); g_free(u->ctype);
    g_free(u->get_url);
    if (u->enc_path) {
        g_unlink(u->enc_path);
        g_free(u->enc_path);
    }
    if (u->frag) {
        memset(u->frag, 0, strlen(u->frag));
        g_free(u->frag);
    }
    g_free(u);
}

static void upload_fail(Upload *u, const char *why)
{
    Conv *c = get_conv(u->bare, FALSE);
    if (c) {
        char *t = g_strdup_printf(_("Could not send %s: %s"), u->name, why);
        msgview_info(c->mv, t, MSG_ERROR);
        g_free(t);
    }
    gtk_widget_destroy(u->row);
}

static void upload_progress(double frac, gpointer ud)
{
    Upload *u = g_object_get_data(G_OBJECT(ud), "upload");
    if (u)
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(u->bar), frac);
}

static void upload_done(const char *url, const char *path, const char *error,
                        gpointer ud)
{
    Upload *u = g_object_get_data(G_OBJECT(ud), "upload");
    Conv *c;
    const char *id;
    (void)url;
    if (!u)
        return;
    if (!path) {
        upload_fail(u, error);
        return;
    }
    c = get_conv(u->bare, FALSE);
    if (u->frag) {
        /* archivo cifrado: aesgcm://servidor/ruta#ivclave, dentro de un
           mensaje OMEMO (la clave nunca viaja sin cifrar) */
        char *aes = g_strdup_printf("aesgcm%s#%s", u->get_url + 5, u->frag);
        files_assign(aes, u->bare, g_get_real_time() / G_USEC_PER_SEC);
        http_cache_put(aes, u->path);
        if (c)
            send_encrypted(c, aes, NULL);
        memset(aes, 0, strlen(aes));
        g_free(aes);
        gtk_widget_destroy(u->row);    /* libera u */
        return;
    }
    /* lo que acabamos de subir ya lo tenemos: no hace falta bajarlo */
    files_assign(u->get_url, u->bare, g_get_real_time() / G_USEC_PER_SEC);
    http_cache_put(u->get_url, u->path);
    id = core_send_file(u->bare, u->get_url, u->room);
    if (!id) {
        upload_fail(u, _("the connection was lost"));
        return;
    }
    if (c && !u->room) {
        gint64 now = g_get_real_time() / G_USEC_PER_SEC;
        char *mid = g_strdup(id);
        history_add(app_account_for(u->bare), u->bare, NULL, TRUE, now, u->get_url,
                    mid, mid);
        show_msg(c, TRUE, now, NULL, u->get_url, FALSE, FALSE, mid, 0, FALSE,
                 CORE_ENC_NONE);
        msgview_scroll_end(c->mv);
        buddy_recent_changed();
        g_free(mid);
    }
    gtk_widget_destroy(u->row);
}

static void slot_got(const char *put_url, const char *get_url, char **headers,
                     const char *error, gpointer ud)
{
    GWeakRef *wr = ud;
    GtkWidget *row = g_weak_ref_get(wr);
    Upload *u = row ? g_object_get_data(G_OBJECT(row), "upload") : NULL;
    g_weak_ref_clear(wr);
    g_free(wr);
    if (!u) {
        if (row)
            g_object_unref(row);
        return; /* se canceló mientras esperábamos */
    }
    if (error) {
        upload_fail(u, error);
    } else if (u->frag && g_ascii_strncasecmp(get_url, "https://", 8)) {
        upload_fail(u, _("the server does not use HTTPS for files, so an "
                         "encrypted file cannot be sent"));
    } else {
        u->get_url = g_strdup(get_url);
        gtk_progress_bar_set_text(GTK_PROGRESS_BAR(u->bar), NULL);
        http_put(put_url, u->enc_path ? u->enc_path : u->path, u->ctype,
                 headers, G_OBJECT(row), upload_progress, upload_done, row);
    }
    g_object_unref(row);
}

static void on_upload_cancel(GtkButton *b, gpointer row)
{
    (void)b;
    gtk_widget_destroy(row);   /* corta la subida (http_put lo nota) */
}

static void send_file(Conv *c, const char *path)
{
    GStatBuf st;
    gint64 max;
    char *name = g_path_get_basename(path), *t, *sz, *ct;
    Upload *u;
    GtkWidget *cancel;
    GWeakRef *wr;

    /* el servicio de subida es el del servidor de la cuenta del chat */
    core_account_select(core_account_for(c->bare));
    max = core_upload_max();

    if (g_stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
        t = g_strdup_printf(_("%s is not a file that can be sent"), name);
        msgview_info(c->mv, t, MSG_ERROR);
        g_free(t); g_free(name);
        return;
    }
    if (core_state_for(c->bare) != CORE_CONNECTED || max == -1 || max == -2) {
        msgview_info(c->mv, core_state_for(c->bare) != CORE_CONNECTED
            ? _("No connection: the file was not sent.")
            : max == -2 ? _("The server is still being queried; try again in a few seconds.")
                        : _("Your server does not allow file uploads (it "
                            "lacks HTTP File Upload, XEP-0363)."), MSG_ERROR);
        g_free(name);
        return;
    }
    if (max > 0 && (gint64)st.st_size > max) {
        char *a = g_format_size(st.st_size), *b = g_format_size(max);
        t = g_strdup_printf(_("%s weighs %s and your server accepts up to %s."),
                            name, a, b);
        msgview_info(c->mv, t, MSG_ERROR);
        g_free(t); g_free(a); g_free(b); g_free(name);
        return;
    }
    u = g_new0(Upload, 1);
    u->bare = g_strdup(c->bare);
    u->room = c->room;
    u->path = g_strdup(path);
    u->name = name;
    u->size = st.st_size;
    ct = g_content_type_guess(name, NULL, 0, NULL);
    u->ctype = g_content_type_get_mime_type(ct);
    g_free(ct);
    if (!u->ctype)
        u->ctype = g_strdup("application/octet-stream");
    if (c->omemo) {
        /* se cifra una copia; al servidor sólo llega eso */
        char *tmpl = g_build_filename(g_get_tmp_dir(), "rhinochat-XXXXXX", NULL);
        int fd = g_mkstemp_full(tmpl, O_RDWR, 0600);
        if (fd >= 0)
            close(fd);
        if (fd < 0 || !http_encrypt_file(path, tmpl, &u->frag)) {
            if (fd >= 0)
                g_unlink(tmpl);
            g_free(tmpl);
            t = g_strdup_printf(_("%s could not be encrypted"), name);
            msgview_info(c->mv, t, MSG_ERROR);
            g_free(t);
            upload_free(u);
            return;
        }
        u->enc_path = tmpl;
        u->size += 16;          /* la marca de autenticación */
        g_free(u->ctype);
        u->ctype = g_strdup("application/octet-stream");
    }

    u->row = gtk_hbox_new(FALSE, 6);
    sz = g_format_size(u->size);
    t = g_strdup_printf(_("Sending %s (%s)"), name, sz);
    u->lbl = gtk_label_new(t);
    gtk_label_set_ellipsize(GTK_LABEL(u->lbl), PANGO_ELLIPSIZE_MIDDLE);
    gtk_misc_set_alignment(GTK_MISC(u->lbl), 0, 0.5);
    g_free(t); g_free(sz);
    u->bar = gtk_progress_bar_new();
    gtk_progress_bar_set_text(GTK_PROGRESS_BAR(u->bar), _("asking for a slot…"));
    gtk_widget_set_size_request(u->bar, 140, -1);
    cancel = gtk_button_new();
    gtk_button_set_relief(GTK_BUTTON(cancel), GTK_RELIEF_NONE);
    gtk_container_add(GTK_CONTAINER(cancel),
                      gtk_image_new_from_stock(GTK_STOCK_CANCEL, GTK_ICON_SIZE_MENU));
    gtk_widget_set_tooltip_text(cancel, _("Cancel the upload"));
    g_signal_connect(cancel, "clicked", G_CALLBACK(on_upload_cancel), u->row);
    gtk_box_pack_start(GTK_BOX(u->row), u->lbl, TRUE, TRUE, 4);
    gtk_box_pack_start(GTK_BOX(u->row), u->bar, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(u->row), cancel, FALSE, FALSE, 0);
    g_object_set_data_full(G_OBJECT(u->row), "upload", u, upload_free);
    gtk_box_pack_start(GTK_BOX(c->uploads), u->row, FALSE, FALSE, 0);
    gtk_widget_show_all(u->row);

    wr = g_new0(GWeakRef, 1);
    g_weak_ref_init(wr, u->row);
    core_account_select(core_account_for(u->bare));
    core_upload_slot(u->name, u->size, u->ctype, slot_got, wr);
}

/* ------------------------------------------------------------------ */
/* confirmar antes de mandar: miniaturas y "¿mandar a fulano?"          */

#define PREVIEW_W 200
#define PREVIEW_H 150

static GdkPixbuf *preview_pixbuf(const char *path)
{
    GdkPixbuf *pb = NULL;
    int w = 0, h = 0;
    if (gdk_pixbuf_get_file_info(path, &w, &h) && w > 0 && h > 0) {
        GdkPixbuf *raw = gdk_pixbuf_new_from_file_at_scale(path, MIN(w, PREVIEW_W),
                                                           MIN(h, PREVIEW_H), TRUE, NULL);
        if (raw) {
            pb = gdk_pixbuf_apply_embedded_orientation(raw);
            g_object_unref(raw);
        }
    }
    if (!pb) {
        /* no es imagen: el ícono de su tipo */
        char *ct = g_content_type_guess(path, NULL, 0, NULL);
        GIcon *gi = ct ? g_content_type_get_icon(ct) : NULL;
        if (gi && G_IS_THEMED_ICON(gi)) {
            const char *const *n = g_themed_icon_get_names(G_THEMED_ICON(gi));
            for (; n && *n && !pb; n++)
                pb = gtk_icon_theme_load_icon(gtk_icon_theme_get_default(), *n, 48,
                                              GTK_ICON_LOOKUP_FORCE_SIZE, NULL);
        }
        if (!pb)
            pb = gtk_widget_render_icon(W.win, GTK_STOCK_FILE, GTK_ICON_SIZE_DIALOG, NULL);
        if (gi)
            g_object_unref(gi);
        g_free(ct);
    }
    return pb;
}

static void on_pick_toggled(GtkToggleButton *tb, gpointer ud)
{
    GtkWidget *dlg = ud;
    GList *checks = g_object_get_data(G_OBJECT(dlg), "checks"), *l;
    int n = 0;
    (void)tb;
    for (l = checks; l; l = l->next)
        n += gtk_toggle_button_get_active(l->data) ? 1 : 0;
    gtk_dialog_set_response_sensitive(GTK_DIALOG(dlg), GTK_RESPONSE_ACCEPT, n > 0);
}

/* muestra lo que se va a mandar y lo manda sólo si se confirma */
static void confirm_and_send(Conv *c, GPtrArray *paths)
{
    GtkWidget *d, *vb, *head, *sw, *list, *lock;
    GList *checks = NULL, *l;
    char *t;
    guint i;
    int list_h = 0;
    if (!paths->len)
        return;
    d = gtk_dialog_new_with_buttons(_("Send Files"), GTK_WINDOW(W.win),
                                    GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
                                    GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, NULL);
    {
        GtkWidget *sb = gtk_dialog_add_button(GTK_DIALOG(d), _("_Send"), GTK_RESPONSE_ACCEPT);
        gtk_button_set_image(GTK_BUTTON(sb), gtk_image_new_from_stock(GTK_STOCK_GO_FORWARD,
                                                                      GTK_ICON_SIZE_BUTTON));
    }
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT);
    gtk_dialog_set_has_separator(GTK_DIALOG(d), FALSE);
    vb = gtk_vbox_new(FALSE, 8);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 10);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(d)->vbox), vb, TRUE, TRUE, 0);

    /* a quién, para que se vea bien antes de mandar */
    head = gtk_label_new(NULL);
    if (paths->len == 1)
        t = g_markup_printf_escaped(_("Send this file to <b>%s</b>?"), conv_name(c));
    else
        t = g_markup_printf_escaped(ngettext("Send %d file to <b>%s</b>?",
                                             "Send these %d files to <b>%s</b>?", paths->len),
                                    (int)paths->len, conv_name(c));
    gtk_label_set_markup(GTK_LABEL(head), t);
    g_free(t);
    gtk_misc_set_alignment(GTK_MISC(head), 0, 0.5);
    gtk_label_set_ellipsize(GTK_LABEL(head), PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(vb), head, FALSE, FALSE, 0);
    lock = gtk_label_new(NULL);
    t = g_markup_printf_escaped("<small>%s</small>",
                                c->omemo ? _("🔒 Encrypted with OMEMO")
                                         : _("Not encrypted: the server can see the file."));
    gtk_label_set_markup(GTK_LABEL(lock), t);
    g_free(t);
    gtk_misc_set_alignment(GTK_MISC(lock), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(vb), lock, FALSE, FALSE, 0);

    list = gtk_vbox_new(FALSE, 6);
    for (i = 0; i < paths->len; i++) {
        const char *path = g_ptr_array_index(paths, i);
        GtkWidget *row = gtk_hbox_new(FALSE, 10), *img, *info, *chk;
        GdkPixbuf *pb = preview_pixbuf(path);
        GStatBuf st;
        char *base = g_path_get_basename(path);
        char *size = g_stat(path, &st) == 0 ? g_format_size((guint64)st.st_size) : g_strdup("?");
        char *m = g_markup_printf_escaped("<b>%s</b>\n<span foreground=\"#777777\">%s</span>",
                                          base, size);
        img = pb ? gtk_image_new_from_pixbuf(pb) : gtk_image_new();
        gtk_widget_set_size_request(img, PREVIEW_W, pb ? MAX(gdk_pixbuf_get_height(pb), 48) : 48);
        info = gtk_label_new(NULL);
        gtk_label_set_markup(GTK_LABEL(info), m);
        gtk_misc_set_alignment(GTK_MISC(info), 0, 0.5);
        gtk_label_set_ellipsize(GTK_LABEL(info), PANGO_ELLIPSIZE_MIDDLE);
        gtk_widget_set_size_request(info, 200, -1);
        chk = gtk_check_button_new();
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(chk), TRUE);
        gtk_widget_set_tooltip_text(chk, _("Uncheck to leave this one out"));
        g_object_set_data_full(G_OBJECT(chk), "path", g_strdup(path), g_free);
        g_signal_connect(chk, "toggled", G_CALLBACK(on_pick_toggled), d);
        checks = g_list_append(checks, chk);
        if (paths->len > 1)
            gtk_box_pack_start(GTK_BOX(row), chk, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(row), img, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(row), info, TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(list), row, FALSE, FALSE, 0);
        list_h += (pb ? MAX(gdk_pixbuf_get_height(pb), 48) : 48) + 6;
        if (pb)
            g_object_unref(pb);
        g_free(m);
        g_free(size);
        g_free(base);
    }
    g_object_set_data_full(G_OBJECT(d), "checks", checks, (GDestroyNotify)g_list_free);
    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER,
                                   GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_add_with_viewport(GTK_SCROLLED_WINDOW(sw), list);
    gtk_viewport_set_shadow_type(GTK_VIEWPORT(gtk_bin_get_child(GTK_BIN(sw))),
                                 GTK_SHADOW_NONE);
    gtk_widget_set_size_request(sw, 460, MIN(list_h + 8, 420));
    gtk_box_pack_start(GTK_BOX(vb), sw, TRUE, TRUE, 0);

    gtk_widget_show_all(d);
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT)
        for (l = checks; l; l = l->next)
            if (gtk_toggle_button_get_active(l->data))
                send_file(c, g_object_get_data(G_OBJECT(l->data), "path"));
    gtk_widget_destroy(d);
    gtk_widget_grab_focus(c->entry);
}

typedef struct {
    char *bare;
    GPtrArray *paths;
} PendingSend;

/* después de soltar: un diálogo dentro del arrastre traba el DnD */
static gboolean pending_send_idle(gpointer ud)
{
    PendingSend *ps = ud;
    Conv *c = W.convs ? g_hash_table_lookup(W.convs, ps->bare) : NULL;
    if (c)
        confirm_and_send(c, ps->paths);
    g_ptr_array_free(ps->paths, TRUE);
    g_free(ps->bare);
    g_free(ps);
    return FALSE;
}

static void on_attach_clicked(GtkButton *b, gpointer ud)
{
    Conv *c = ud;
    GtkWidget *d = gtk_file_chooser_dialog_new(_("Attach Files"),
        GTK_WINDOW(W.win), GTK_FILE_CHOOSER_ACTION_OPEN,
        GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, GTK_STOCK_OPEN, GTK_RESPONSE_ACCEPT,
        NULL);
    GtkFileFilter *f;
    char *last = store_get_str("attach_dir");
    (void)b;
    gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(d), TRUE);
    if (last && *last)
        gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(d), last);
    g_free(last);
    f = gtk_file_filter_new();
    gtk_file_filter_set_name(f, _("All files"));
    gtk_file_filter_add_pattern(f, "*");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(d), f);
    f = gtk_file_filter_new();
    gtk_file_filter_set_name(f, _("Images"));
    gtk_file_filter_add_pixbuf_formats(f);
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(d), f);
    f = gtk_file_filter_new();
    gtk_file_filter_set_name(f, _("Audio"));
    gtk_file_filter_add_mime_type(f, "audio/*");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(d), f);
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT) {
        GSList *l, *files = gtk_file_chooser_get_filenames(GTK_FILE_CHOOSER(d));
        char *dir = gtk_file_chooser_get_current_folder(GTK_FILE_CHOOSER(d));
        if (dir)
            store_set_str("attach_dir", dir);
        GPtrArray *paths = g_ptr_array_new_with_free_func(g_free);
        g_free(dir);
        for (l = files; l; l = l->next)
            g_ptr_array_add(paths, l->data);
        g_slist_free(files);
        gtk_widget_destroy(d);
        confirm_and_send(c, paths);
        g_ptr_array_free(paths, TRUE);
        return;
    }
    gtk_widget_destroy(d);
    gtk_widget_grab_focus(c->entry);
}

static void on_drop(GtkWidget *w, GdkDragContext *ctx, int x, int y,
                    GtkSelectionData *sd, guint info, guint time, gpointer ud)
{
    Conv *c = ud;
    char **uris = gtk_selection_data_get_uris(sd);
    gboolean any = FALSE;
    PendingSend *ps = g_new0(PendingSend, 1);
    int i;
    (void)x; (void)y; (void)info;
    ps->bare = g_strdup(c->bare);
    ps->paths = g_ptr_array_new_with_free_func(g_free);
    for (i = 0; uris && uris[i]; i++) {
        char *p = g_filename_from_uri(uris[i], NULL, NULL);
        if (p && g_file_test(p, G_FILE_TEST_IS_REGULAR)) {
            g_ptr_array_add(ps->paths, p);
            any = TRUE;
        } else
            g_free(p);
    }
    g_strfreev(uris);
    g_idle_add(pending_send_idle, ps);
    if (any && w == c->entry) {
        /* que la entrada no pegue además la ruta como texto */
        g_signal_stop_emission_by_name(w, "drag-data-received");
        gtk_drag_finish(ctx, TRUE, FALSE, time);
    }
}

/* ------------------------------------------------------------------ */
/* entrada que crece: 1 línea, hasta ENTRY_LINES, y después scroll      */

#define ENTRY_LINES 4

static void entry_fit(Conv *c)
{
    GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(c->entry));
    GtkTextIter s0, e0;
    GtkAllocation a;
    PangoLayout *lay;
    char *text;
    int lines, lh, w, h;

    gtk_text_buffer_get_bounds(b, &s0, &e0);
    text = gtk_text_buffer_get_text(b, &s0, &e0, FALSE);
    /* alto de una línea con la letra de la entrada */
    lay = gtk_widget_create_pango_layout(c->entry, "Ág");
    pango_layout_get_pixel_size(lay, NULL, &lh);
    gtk_widget_get_allocation(c->entry, &a);
    w = a.width - gtk_text_view_get_left_margin(GTK_TEXT_VIEW(c->entry))
                - gtk_text_view_get_right_margin(GTK_TEXT_VIEW(c->entry)) - 2;
    pango_layout_set_text(lay, *text ? text : " ", -1);
    if (w > 20) {
        pango_layout_set_width(lay, w * PANGO_SCALE);
        pango_layout_set_wrap(lay, PANGO_WRAP_WORD_CHAR);
    }
    lines = CLAMP(pango_layout_get_line_count(lay), 1, ENTRY_LINES);
    g_object_unref(lay);
    g_free(text);
    /* líneas + bordes de la ventana del texto (3+3) + marco (2+2) */
    h = lines * lh + 6 + 2 * gtk_widget_get_style(c->entry_sw)->ythickness;
    /* ancho fijo chico: si no, la caja de texto pide tanto ancho como su
       línea más larga y la ventana se agranda mientras escribís */
    gtk_widget_set_size_request(c->entry_sw, 120, h);
}

static void on_entry_changed(GtkTextBuffer *b, gpointer ud)
{
    emoji_tag_buffer(b);   /* emojis a color también mientras se escribe */
    entry_fit(ud);
}

static void on_emoji_picked(const char *emoji, gpointer ud)
{
    Conv *c = ud;
    GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(c->entry));
    gtk_text_buffer_insert_interactive_at_cursor(b, emoji, -1, TRUE);
    gtk_widget_grab_focus(c->entry);
}

static void on_search_clicked(GtkButton *b, gpointer ud)
{
    (void)b;
    search_window_show(((Conv *)ud)->bare);
}

static void on_info_clicked(GtkButton *b, gpointer ud)
{
    Conv *c = ud;
    (void)b;
    if (c->room)
        profile_show_room(c->bare);
    else
        profile_show(c->bare, NULL);
}

static void on_gallery_clicked(GtkButton *b, gpointer ud)
{
    (void)b;
    gallery_show(((Conv *)ud)->bare);
}

static void on_emoji_clicked(GtkButton *b, gpointer ud)
{
    Conv *c = ud;
    emoji_picker_show(GTK_WIDGET(b), on_emoji_picked, c);
}

static void on_entry_alloc(GtkWidget *w, GtkAllocation *a, gpointer ud)
{
    Conv *c = ud;
    (void)w;
    if (a->width != c->entry_w) {   /* al cambiar el ancho cambia el corte */
        c->entry_w = a->width;
        entry_fit(c);
    }
}

static gboolean on_room_options(GtkWidget *w, GdkEventButton *ev, gpointer ud)
{
    Conv *c = ud;
    (void)w;
    if (ev->button == 1)
        groupadmin_room_menu(c->bare, ev->button, ev->time);
    return TRUE;
}

static Conv *conv_new(const char *bare)
{
    Conv *c = g_new0(Conv, 1);
    GtkWidget *vbox, *head, *eb, *htext, *paned, *sw, *tab, *btn, *img;
    GtkWidget *entry_row, *main_vb, *send;

    c->bare = g_strdup(bare);
    c->room = groups_has(bare);

    vbox = gtk_vbox_new(FALSE, 4);
    gtk_container_set_border_width(GTK_CONTAINER(vbox), 4);
    c->page = vbox;
    g_object_set_data(G_OBJECT(vbox), "conv", c);

    /* cabecera: avatar clicable, nombre, jid y estado */
    head = gtk_hbox_new(FALSE, 8);
    eb = gtk_event_box_new();
    gtk_event_box_set_visible_window(GTK_EVENT_BOX(eb), FALSE);
    c->head_img = gtk_image_new();
    gtk_container_add(GTK_CONTAINER(eb), c->head_img);
    gtk_widget_set_tooltip_text(eb, c->room ? _("Group Information")
                                            : _("Contact Information"));
    g_signal_connect(eb, "button-press-event", G_CALLBACK(on_head_click), c);
    gtk_box_pack_start(GTK_BOX(head), eb, FALSE, FALSE, 0);
    htext = gtk_vbox_new(FALSE, 0);
    c->head_name = gtk_label_new(NULL);
    gtk_misc_set_alignment(GTK_MISC(c->head_name), 0.0, 0.5);
    gtk_label_set_ellipsize(GTK_LABEL(c->head_name), PANGO_ELLIPSIZE_END);
    c->head_status = gtk_label_new(NULL);
    gtk_misc_set_alignment(GTK_MISC(c->head_status), 0.0, 0.5);
    gtk_label_set_ellipsize(GTK_LABEL(c->head_status), PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(htext), c->head_name, TRUE, TRUE, 0);
    if (c->room) {
        /* tema de una línea + "más…" que lo muestra entero */
        GtkWidget *row = gtk_hbox_new(FALSE, 4), *lbl;
        static gboolean rc_done;
        if (!rc_done) {
            /* botón-enlace sin bordes, para que la cabecera no crezca */
            gtk_rc_parse_string("style \"rhino-link\" { xthickness = 0 ythickness = 0\n"
                                "  GtkButton::inner-border = { 0, 0, 0, 0 }\n"
                                "  GtkButton::default-border = { 0, 0, 0, 0 }\n"
                                "  GtkWidget::focus-line-width = 0\n"
                                "  GtkWidget::focus-padding = 0 }\n"
                                "widget \"*.rhino-more\" style \"rhino-link\"\n");
            rc_done = TRUE;
        }
        c->head_more = gtk_button_new();
        gtk_widget_set_name(c->head_more, "rhino-more");
        lbl = gtk_label_new(NULL);
        gtk_label_set_markup(GTK_LABEL(lbl), _("<span foreground=\"#2a6fb8\" "
                                               "underline=\"single\">more…</span>"));
        gtk_container_add(GTK_CONTAINER(c->head_more), lbl);
        gtk_widget_show(lbl);   /* no_show_all del botón no lo muestra solo */
        gtk_button_set_relief(GTK_BUTTON(c->head_more), GTK_RELIEF_NONE);
        gtk_button_set_focus_on_click(GTK_BUTTON(c->head_more), FALSE);
        gtk_widget_set_tooltip_text(c->head_more, _("Show the whole topic"));
        g_signal_connect(c->head_more, "clicked", G_CALLBACK(on_more_clicked), c);
        gtk_box_pack_start(GTK_BOX(row), c->head_status, TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(row), c->head_more, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(htext), row, TRUE, TRUE, 0);
        gtk_widget_set_no_show_all(c->head_more, TRUE);
    } else
        gtk_box_pack_start(GTK_BOX(htext), c->head_status, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(head), htext, TRUE, TRUE, 0);
    {
        /* buscar en este chat y galería de adjuntos */
        static const char *gal_icons[] = { "folder-pictures", "image-x-generic", NULL };
        GtkWidget *sb = gtk_button_new(), *gb = gtk_button_new(), *gi = NULL;
        GtkIconTheme *t = gtk_icon_theme_get_default();
        int k;
        gtk_container_add(GTK_CONTAINER(sb),
                          gtk_image_new_from_stock(GTK_STOCK_FIND, GTK_ICON_SIZE_LARGE_TOOLBAR));
        gtk_button_set_relief(GTK_BUTTON(sb), GTK_RELIEF_NONE);
        gtk_button_set_focus_on_click(GTK_BUTTON(sb), FALSE);
        gtk_widget_set_tooltip_text(sb, _("Search in this chat (Ctrl+F)"));
        g_signal_connect(sb, "clicked", G_CALLBACK(on_search_clicked), c);
        for (k = 0; gal_icons[k] && !gi; k++)
            if (gtk_icon_theme_has_icon(t, gal_icons[k]))
                gi = gtk_image_new_from_icon_name(gal_icons[k], GTK_ICON_SIZE_LARGE_TOOLBAR);
        if (!gi)
            gi = gtk_image_new_from_stock(GTK_STOCK_DIRECTORY, GTK_ICON_SIZE_LARGE_TOOLBAR);
        gtk_container_add(GTK_CONTAINER(gb), gi);
        gtk_button_set_relief(GTK_BUTTON(gb), GTK_RELIEF_NONE);
        gtk_button_set_focus_on_click(GTK_BUTTON(gb), FALSE);
        gtk_widget_set_tooltip_text(gb, _("Images and files from this chat"));
        g_signal_connect(gb, "clicked", G_CALLBACK(on_gallery_clicked), c);
        {
            /* información del contacto o de la sala */
            GtkWidget *ib = gtk_button_new();
            gtk_container_add(GTK_CONTAINER(ib), gtk_image_new_from_stock(
                GTK_STOCK_INFO, GTK_ICON_SIZE_LARGE_TOOLBAR));
            gtk_button_set_relief(GTK_BUTTON(ib), GTK_RELIEF_NONE);
            gtk_button_set_focus_on_click(GTK_BUTTON(ib), FALSE);
            gtk_widget_set_tooltip_text(ib, c->room ? _("Group Information")
                                                    : _("Contact Information"));
            g_signal_connect(ib, "clicked", G_CALLBACK(on_info_clicked), c);
            gtk_box_pack_start(GTK_BOX(head), ib, FALSE, FALSE, 0);
        }
        gtk_box_pack_start(GTK_BOX(head), sb, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(head), gb, FALSE, FALSE, 0);
    }
    if (c->room) {
        GtkWidget *ob = gtk_button_new_with_label(_("Options \342\226\276"));
        gtk_button_set_relief(GTK_BUTTON(ob), GTK_RELIEF_NONE);
        gtk_button_set_focus_on_click(GTK_BUTTON(ob), FALSE);
        gtk_widget_set_tooltip_text(ob, _("Group options and administration"));
        g_signal_connect(ob, "button-press-event", G_CALLBACK(on_room_options), c);
        gtk_box_pack_start(GTK_BOX(head), ob, FALSE, FALSE, 0);
    }
    {
        /* cerrar: las pestañas ya no se ven (se cambia desde la barra lateral) */
        GtkWidget *xb = gtk_button_new();
        gtk_container_add(GTK_CONTAINER(xb), gtk_image_new_from_stock(
            GTK_STOCK_CLOSE, GTK_ICON_SIZE_MENU));
        gtk_button_set_relief(GTK_BUTTON(xb), GTK_RELIEF_NONE);
        gtk_button_set_focus_on_click(GTK_BUTTON(xb), FALSE);
        gtk_widget_set_tooltip_text(xb, _("Close conversation (Ctrl+W)"));
        g_signal_connect(xb, "clicked", G_CALLBACK(on_close_clicked), c);
        gtk_box_pack_start(GTK_BOX(head), xb, FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(vbox), head, FALSE, FALSE, 0);
    if (!c->room)
        gtk_box_pack_start(GTK_BOX(vbox), build_who_bar(c), FALSE, FALSE, 0);

    /* mensajes arriba, entrada abajo (la entrada crece sola) */
    main_vb = gtk_vbox_new(FALSE, 4);
    c->mv = msgview_new();
    msgview_set_group(c->mv, c->room);
    msgview_set_avatar_cb(c->mv, on_bubble_avatar, c);
    msgview_set_menu_cb(c->mv, on_bubble_menu, c);
    gtk_box_pack_start(GTK_BOX(main_vb), msgview_widget(c->mv), TRUE, TRUE, 0);

    entry_row = gtk_hbox_new(FALSE, 4);
    c->entry = gtk_text_view_new();
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(c->entry), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(c->entry), 6);
    gtk_text_view_set_right_margin(GTK_TEXT_VIEW(c->entry), 6);
    g_signal_connect(c->entry, "key-press-event", G_CALLBACK(on_entry_key), c);
    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    /* un poco de aire arriba y abajo del texto */
    gtk_text_view_set_border_window_size(GTK_TEXT_VIEW(c->entry),
                                         GTK_TEXT_WINDOW_TOP, 3);
    gtk_text_view_set_border_window_size(GTK_TEXT_VIEW(c->entry),
                                         GTK_TEXT_WINDOW_BOTTOM, 3);
    gtk_container_add(GTK_CONTAINER(sw), c->entry);
    c->entry_sw = sw;
    g_signal_connect(gtk_text_view_get_buffer(GTK_TEXT_VIEW(c->entry)),
                     "changed", G_CALLBACK(on_entry_changed), c);
    g_signal_connect(c->entry, "size-allocate", G_CALLBACK(on_entry_alloc), c);
    entry_fit(c);
    gtk_box_pack_start(GTK_BOX(entry_row), sw, TRUE, TRUE, 0);
    {
        /* candado: cifrado OMEMO de esta conversación */
        c->lock_btn = gtk_button_new();
        c->lock_img = gtk_image_new();
        gtk_container_add(GTK_CONTAINER(c->lock_btn), c->lock_img);
        g_signal_connect(c->lock_btn, "clicked", G_CALLBACK(on_lock_clicked), c);
        gtk_box_pack_start(GTK_BOX(entry_row), c->lock_btn, FALSE, FALSE, 0);
    }
    {
        /* emojis */
        GtkWidget *eb = gtk_button_new(), *el = gtk_label_new(NULL);
        char *m = emoji_markup("<span size=\"large\">\360\237\230\200</span>");
        gtk_label_set_markup(GTK_LABEL(el), m);
        g_free(m);
        gtk_container_add(GTK_CONTAINER(eb), el);
        gtk_button_set_focus_on_click(GTK_BUTTON(eb), FALSE);
        gtk_widget_set_tooltip_text(eb, _("Insert emoji"));
        g_signal_connect(eb, "clicked", G_CALLBACK(on_emoji_clicked), c);
        gtk_box_pack_start(GTK_BOX(entry_row), eb, FALSE, FALSE, 0);
    }
    {
        /* adjuntar: imágenes, audios o cualquier archivo (XEP-0363) */
        GtkWidget *att = gtk_button_new();
        GtkWidget *ai = gtk_icon_theme_has_icon(gtk_icon_theme_get_default(),
                                                "mail-attachment")
            ? gtk_image_new_from_icon_name("mail-attachment", GTK_ICON_SIZE_BUTTON)
            : gtk_image_new_from_stock(GTK_STOCK_ADD, GTK_ICON_SIZE_BUTTON);
        gtk_container_add(GTK_CONTAINER(att), ai);
        gtk_widget_set_tooltip_text(att, _("Attach files (you can also "
                                           "drag them into the "
                                           "conversation)"));
        g_signal_connect(att, "clicked", G_CALLBACK(on_attach_clicked), c);
        gtk_box_pack_start(GTK_BOX(entry_row), att, FALSE, FALSE, 0);
    }
    send = gtk_button_new_with_mnemonic(_("_Send"));
    gtk_button_set_image(GTK_BUTTON(send),
        gtk_image_new_from_stock(GTK_STOCK_GO_FORWARD, GTK_ICON_SIZE_BUTTON));
    g_signal_connect(send, "clicked", G_CALLBACK(on_send_clicked), c);
    gtk_box_pack_start(GTK_BOX(entry_row), send, FALSE, FALSE, 0);
    {
        /* barra "Corrigiendo…" sobre la entrada */
        GtkWidget *col = gtk_vbox_new(FALSE, 2), *lbl, *cancel;
        c->edit_bar = gtk_hbox_new(FALSE, 6);
        lbl = gtk_label_new(NULL);
        gtk_label_set_markup(GTK_LABEL(lbl),
            _("<small><b>\342\234\216 Correcting a message</b>  "
              "(Enter to send, Esc to cancel)</small>"));
        gtk_misc_set_alignment(GTK_MISC(lbl), 0, 0.5);
        cancel = gtk_button_new();
        gtk_button_set_relief(GTK_BUTTON(cancel), GTK_RELIEF_NONE);
        gtk_button_set_focus_on_click(GTK_BUTTON(cancel), FALSE);
        gtk_container_add(GTK_CONTAINER(cancel),
            gtk_image_new_from_stock(GTK_STOCK_CLOSE, GTK_ICON_SIZE_MENU));
        gtk_widget_set_tooltip_text(cancel, _("Cancel the correction"));
        g_signal_connect(cancel, "clicked", G_CALLBACK(on_edit_cancel), c);
        gtk_box_pack_start(GTK_BOX(c->edit_bar), lbl, TRUE, TRUE, 4);
        gtk_box_pack_start(GTK_BOX(c->edit_bar), cancel, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(col), c->edit_bar, FALSE, FALSE, 0);
        c->uploads = gtk_vbox_new(FALSE, 2);
        gtk_box_pack_start(GTK_BOX(col), c->uploads, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(col), entry_row, TRUE, TRUE, 0);
        /* oculta hasta que se corrija algo (show_all no la muestra) */
        gtk_widget_show_all(c->edit_bar);
        gtk_widget_hide(c->edit_bar);
        gtk_widget_set_no_show_all(c->edit_bar, TRUE);
        gtk_box_pack_start(GTK_BOX(main_vb), col, FALSE, FALSE, 0);
    }

    if (c->room) {
        paned = gtk_hpaned_new();
        gtk_paned_pack1(GTK_PANED(paned), main_vb, TRUE, FALSE);
        gtk_paned_pack2(GTK_PANED(paned), build_occupants(c), FALSE, FALSE);
        gtk_box_pack_start(GTK_BOX(vbox), paned, TRUE, TRUE, 0);
    } else {
        gtk_box_pack_start(GTK_BOX(vbox), main_vb, TRUE, TRUE, 0);
    }

    /* pestaña */
    tab = gtk_hbox_new(FALSE, 4);
    c->tab_icon = gtk_image_new();
    c->tab_label = gtk_label_new(NULL);
    btn = gtk_button_new();
    gtk_button_set_relief(GTK_BUTTON(btn), GTK_RELIEF_NONE);
    gtk_button_set_focus_on_click(GTK_BUTTON(btn), FALSE);
    img = gtk_image_new_from_stock(GTK_STOCK_CLOSE, GTK_ICON_SIZE_MENU);
    gtk_container_add(GTK_CONTAINER(btn), img);
    gtk_widget_set_tooltip_text(btn, _("Close conversation (Ctrl+W)"));
    g_signal_connect(btn, "clicked", G_CALLBACK(on_close_clicked), c);
    gtk_box_pack_start(GTK_BOX(tab), c->tab_icon, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tab), c->tab_label, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(tab), btn, FALSE, FALSE, 0);
    gtk_widget_show_all(tab);

    g_hash_table_insert(W.convs, c->bare, c);
    g_signal_connect(vbox, "destroy", G_CALLBACK(on_page_destroy), c);
    /* arrastrar archivos a la conversación (o a la entrada) los envía */
    {
        static const GtkTargetEntry tg[] = { { (char *)"text/uri-list", 0, 0 } };
        gtk_drag_dest_set(vbox, GTK_DEST_DEFAULT_ALL, tg, 1, GDK_ACTION_COPY);
        g_signal_connect(vbox, "drag-data-received", G_CALLBACK(on_drop), c);
        g_signal_connect(c->entry, "drag-data-received", G_CALLBACK(on_drop), c);
    }
    update_header(c);
    gtk_widget_show_all(vbox);
    gtk_notebook_append_page(GTK_NOTEBOOK(W.nb), vbox, tab);
    gtk_notebook_set_tab_reorderable(GTK_NOTEBOOK(W.nb), vbox, TRUE);
    update_placeholder();

    if (c->room) {
        core_muc_foreach(bare, fill_occ, c->bare);
        c->joined_shown = core_muc_joined(bare);
    }
    c->last_seen = g_get_monotonic_time() / G_USEC_PER_SEC;
    c->rows = 50;
    c->loaded = 0;
    history_load_last(app_account_for(bare), bare, c->rows, history_cb, c);
    c->db_done = c->loaded < c->rows;
    msgview_set_top_cb(c->mv, on_view_top, c);
    omemo_initial(c);
    c->unread = MAX(GPOINTER_TO_INT(g_hash_table_lookup(W.closed_unread, bare)),
                    buddy_get_unread(bare));
    g_hash_table_remove(W.closed_unread, bare);
    update_tab_label(c);
    if (!c->room)
        avatar_maybe_fetch(bare);
    update_who_bar(c);
    return c;
}

/* ------------------------------------------------------------------ */
/* alguien que no está en los contactos: agregar, bloquear o ignorar    */

static char *ignore_key(const char *bare)
{
    return g_strconcat("ignore_unknown:", bare, NULL);
}

static void update_who_bar(Conv *c)
{
    gboolean blocked, unknown;
    char *m, *esc;
    if (!c->who_bar)
        return;
    blocked = core_is_blocked(c->bare);
    if (!blocked) {
        char *k = ignore_key(c->bare);
        /* un servidor o servicio (sin "@", p.ej. los avisos de registro del
           propio servidor) no es una persona desconocida: sin barra */
        unknown = strchr(c->bare, '@') && !buddy_is_contact(c->bare) &&
                  !store_get_int(k, 0);
        g_free(k);
    } else
        unknown = FALSE;
    if (!blocked && !unknown) {
        gtk_widget_hide(c->who_bar);
        return;
    }
    esc = g_markup_escape_text(c->bare, -1);
    m = blocked
        ? g_strdup_printf(_("<b>You blocked %s.</b> You won't get their messages "
                            "and they don't see when you are online."), esc)
        : g_strdup_printf(_("<b>%s is not in your contacts.</b>"), esc);
    gtk_label_set_markup(GTK_LABEL(c->who_label), m);
    g_free(m);
    g_free(esc);
    gtk_info_bar_set_message_type(GTK_INFO_BAR(c->who_bar),
                                  blocked ? GTK_MESSAGE_WARNING : GTK_MESSAGE_QUESTION);
    gtk_widget_set_visible(c->who_add, !blocked);
    gtk_widget_set_visible(c->who_block, !blocked);
    gtk_widget_set_visible(c->who_ignore, !blocked);
    gtk_widget_set_visible(c->who_unblock, blocked);
    gtk_widget_set_sensitive(c->who_bar, core_state_for(c->bare) == CORE_CONNECTED || !blocked);
    gtk_widget_show(c->who_bar);
}

enum { WHO_ADD = 1, WHO_BLOCK, WHO_IGNORE, WHO_UNBLOCK };

static void on_who_response(GtkInfoBar *bar, int resp, gpointer ud)
{
    Conv *c = ud;
    (void)bar;
    switch (resp) {
    case WHO_ADD:
        dialog_add_contact(c->bare);
        break;
    case WHO_BLOCK:
        if (core_state_for(c->bare) == CORE_CONNECTED)
            core_block(c->bare);
        break;
    case WHO_UNBLOCK:
        if (core_state_for(c->bare) == CORE_CONNECTED)
            core_unblock(c->bare);
        break;
    case WHO_IGNORE: {
        char *k = ignore_key(c->bare);
        store_set_int(k, 1);
        g_free(k);
        break;
    }
    }
    update_who_bar(c);
}

static void who_clicked(GtkButton *b, gpointer ud)
{
    Conv *c = ud;
    gtk_info_bar_response(GTK_INFO_BAR(c->who_bar),
                          GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "resp")));
}

/* botones en fila, debajo del texto (el área de acciones de GtkInfoBar en
   GTK2 los apila en vertical y ocupa media pantalla) */
static GtkWidget *who_button(Conv *c, GtkWidget *row, const char *label,
                             const char *stock, int resp)
{
    GtkWidget *b = gtk_button_new_with_mnemonic(label);
    gtk_button_set_image(GTK_BUTTON(b), gtk_image_new_from_stock(stock, GTK_ICON_SIZE_BUTTON));
    g_object_set_data(G_OBJECT(b), "resp", GINT_TO_POINTER(resp));
    g_signal_connect(b, "clicked", G_CALLBACK(who_clicked), c);
    gtk_box_pack_start(GTK_BOX(row), b, FALSE, FALSE, 0);
    return b;
}

static GtkWidget *build_who_bar(Conv *c)
{
    GtkWidget *area, *vb, *row;
    c->who_bar = gtk_info_bar_new();
    vb = gtk_vbox_new(FALSE, 4);
    row = gtk_hbox_new(FALSE, 4);
    c->who_label = gtk_label_new(NULL);
    gtk_label_set_line_wrap(GTK_LABEL(c->who_label), TRUE);
    gtk_misc_set_alignment(GTK_MISC(c->who_label), 0.0, 0.5);
    gtk_box_pack_start(GTK_BOX(vb), c->who_label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), row, FALSE, FALSE, 0);
    c->who_add = who_button(c, row, _("_Add to Contacts"), GTK_STOCK_ADD, WHO_ADD);
    c->who_block = who_button(c, row, _("_Block"), GTK_STOCK_STOP, WHO_BLOCK);
    c->who_ignore = who_button(c, row, _("_Ignore"), GTK_STOCK_CLOSE, WHO_IGNORE);
    c->who_unblock = who_button(c, row, _("_Unblock"), GTK_STOCK_YES, WHO_UNBLOCK);
    gtk_widget_set_tooltip_text(c->who_ignore,
        _("Hide this bar and keep talking without adding them"));
    area = gtk_info_bar_get_content_area(GTK_INFO_BAR(c->who_bar));
    gtk_container_add(GTK_CONTAINER(area), vb);
    g_signal_connect(c->who_bar, "response", G_CALLBACK(on_who_response), c);
    gtk_widget_show_all(c->who_bar);
    gtk_widget_set_no_show_all(c->who_bar, TRUE);
    return c->who_bar;
}

/* cambió el roster o la lista de bloqueados */
void chat_contacts_changed(void)
{
    GHashTableIter hi;
    gpointer k, v;
    if (!W.convs)
        return;
    g_hash_table_iter_init(&hi, W.convs);
    while (g_hash_table_iter_next(&hi, &k, &v))
        update_who_bar(v);
}

static Conv *get_conv(const char *bare, gboolean create)
{
    Conv *c = W.convs ? g_hash_table_lookup(W.convs, bare) : NULL;
    if (!c && create)
        c = conv_new(bare);
    return c;
}

void chat_open(const char *bare, gboolean focus)
{
    Conv *c = get_conv(bare, TRUE);
    if (focus)
        buddy_unclose(bare);
    int n = gtk_notebook_page_num(GTK_NOTEBOOK(W.nb), c->page);
    if (focus || gtk_notebook_get_n_pages(GTK_NOTEBOOK(W.nb)) == 1)
        gtk_notebook_set_current_page(GTK_NOTEBOOK(W.nb), n);
    if (focus) {
        gtk_window_present(GTK_WINDOW(W.win));
        gtk_widget_grab_focus(c->entry);
        mark_read(c);
    }
    update_title();
}

/* ¿el usuario está mirando esta conversación ahora? */
static gboolean is_watching(Conv *c)
{
    return c == current_conv() && gtk_window_is_active(GTK_WINDOW(W.win));
}

static void count_unread(Conv *c)
{
    if (is_watching(c))
        return;
    set_unread(c, c->unread + 1);
    if (!gtk_window_is_active(GTK_WINDOW(W.win)))
        gtk_window_set_urgency_hint(GTK_WINDOW(W.win), TRUE);
}

/* ------------------------------------------------------------------ */
/* puesta al día desde el archivo del servidor (MAM)                    */

static GHashTable *mam_unread;   /* peer -> no leídos traídos del archivo */
static GHashTable *mam_reload;   /* peers con pestaña abierta a recargar */

gint64 chat_mam_since(void)
{
    return history_newest_chat(app_account_jid());
}

gboolean chat_room_mam_get(const char *room)
{
    char *k = g_strdup_printf("room_mam:%s", room);
    gboolean r = store_get_int(k, 0) != 0;
    g_free(k);
    return r;
}

void chat_room_mam_set(const char *room, gboolean has)
{
    char *k = g_strdup_printf("room_mam:%s", room);
    if ((store_get_int(k, 0) != 0) != has)
        store_set_int(k, has);
    g_free(k);
}

gint64 chat_room_since(const char *room)
{
    return history_newest_peer(app_account_jid(), room);
}

gboolean chat_seen(const char *peer, const char *id, gboolean outgoing)
{
    (void)outgoing;
    return history_seen(app_account_jid(), peer, id);
}

static void mam_note(const char *peer, gboolean incoming)
{
    int n;
    if (!mam_unread)
        mam_unread = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    n = GPOINTER_TO_INT(g_hash_table_lookup(mam_unread, peer));
    /* lo que escribimos nosotros (desde otro dispositivo) cuenta como leído */
    g_hash_table_replace(mam_unread, g_strdup(peer), GINT_TO_POINTER(incoming ? n + 1 : 0));
}

void chat_mam_done(gboolean ok, int count)
{
    GHashTableIter it;
    gpointer k, v;
    (void)ok; (void)count;
    if (mam_unread) {
        g_hash_table_iter_init(&it, mam_unread);
        while (g_hash_table_iter_next(&it, &k, &v)) {
            Conv *c = get_conv(k, FALSE);
            int n = GPOINTER_TO_INT(v);
            if (n <= 0)
                continue;
            if (c) {
                if (!is_watching(c))
                    set_unread(c, c->unread + n);
            } else
                buddy_set_unread(k, buddy_get_unread(k) + n);
        }
        g_hash_table_remove_all(mam_unread);
    }
    if (mam_reload) {
        /* recargar en orden las pestañas abiertas que recibieron algo */
        g_hash_table_iter_init(&it, mam_reload);
        while (g_hash_table_iter_next(&it, &k, &v)) {
            Conv *c = get_conv(k, FALSE);
            if (c && !c->room)
                conv_reload(c, FALSE);
        }
        g_hash_table_remove_all(mam_reload);
    }
    buddy_recent_changed();
}

/* terminó una consulta aparte al archivo (anteriores o puesta al día de
   una sala): se recarga la conversación en orden */
void chat_archive_done(const char *peer, int kind, int count)
{
    Conv *c = get_conv(peer, FALSE);
    if (kind == CORE_ARCH_OLDER) {
        if (!c)
            return;
        c->srv_loading = FALSE;
        gtk_widget_set_tooltip_text(msgview_widget(c->mv), NULL);
        if (count == 0) {
            c->srv_done = TRUE;
            return;
        }
        c->rows += count;
        c->db_done = FALSE;
        conv_reload(c, TRUE);
        return;
    }
    if (count > 0) {
        if (c)
            conv_reload(c, FALSE);
        buddy_recent_changed();
    }
}

void chat_incoming(const CoreMsg *m)
{
    Conv *c;
    gboolean existed;
    const char *acc = app_account_jid();
    /* se contesta con la cuenta por la que llegó */
    if (!m->archived || core_account_lookup(m->peer) < 0)
        core_account_bind(m->peer, core_account_current());

    if (m->archived && core_mam_delivery() == CORE_ARCH_OLDER) {
        /* anteriores pedidos al subir: sólo al historial (lo cifrado que
           no se puede leer, de antes de este dispositivo, no se guarda) */
        if (!m->replace_id && m->encryption != CORE_ENC_FAILED)
            history_add_enc(acc, m->peer, NULL, m->outgoing, m->ts, m->body, m->id,
                            m->id, m->encryption);
        return;
    }
    if (m->archived && !m->replace_id) {
        /* del archivo: al historial, sin abrir pestañas ni avisar */
        if (!history_add_enc(acc, m->peer, NULL, m->outgoing, m->ts, m->body, m->id,
                             m->id, m->encryption))
            return;
        mam_note(m->peer, !m->outgoing);
        if (get_conv(m->peer, FALSE)) {
            if (!mam_reload)
                mam_reload = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
            g_hash_table_add(mam_reload, g_strdup(m->peer));
        }
        return;
    }

    c = get_conv(m->peer, FALSE);
    /* XEP-0308: corrección de un mensaje anterior del mismo remitente */
    if (m->replace_id) {
        gboolean in_db = history_correct(acc, m->peer, NULL, m->outgoing,
                                         m->replace_id, m->body);
        gboolean in_view = FALSE;
        if (c) {
            char *r1 = msg_ref(c, m->outgoing, NULL, m->replace_id);
            char *r2 = msg_ref(c, m->outgoing, NULL, m->id);
            in_view = msgview_correct(c->mv, r1, r2, m->body);
            g_free(r1);
            g_free(r2);
            if (m->outgoing && !g_strcmp0(c->last_out_id, m->replace_id))
                remember_out(c, m->replace_id, m->body);
        }
        if (in_db)
            buddy_recent_changed();
        if (in_db || in_view)
            return;
        /* no tenemos el original: se muestra como mensaje nuevo */
    }

    existed = c != NULL;
    if (!existed && !m->outgoing)
        chat_open(m->peer, FALSE); /* carga el historial previo */
    if (!history_add_enc(acc, m->peer, NULL, m->outgoing, m->ts, m->body, m->id,
                         m->id, m->encryption))
        return;
    buddy_recent_changed();
    c = get_conv(m->peer, FALSE);
    if (!c)
        return; /* enviado desde otro dispositivo: queda en el historial */
    /* si nos escriben cifrado, respondemos cifrado (salvo que el usuario
       lo haya apagado a mano) */
    if (m->encryption == CORE_ENC_OMEMO || m->encryption == CORE_ENC_OMEMO_UNTRUSTED)
        omemo_auto_on(c);
    show_msg(c, m->outgoing, m->ts, NULL, m->body, FALSE, FALSE, m->id, 0,
             m->replace_id != NULL, m->encryption);
    if (m->outgoing) {
        remember_out(c, m->id, m->body);
    } else {
        if (m->markable && m->id) {
            g_free(c->last_markable);
            c->last_markable = g_strdup(m->id);
            if (is_watching(c))
                send_displayed(c);
        }
        if (!is_watching(c))
            notify_message(c->bare, buddy_display_name(c->bare), NULL, m->body, FALSE);
        count_unread(c);
    }
}

void chat_receipt(const char *bare, const char *id, int level,
                  gboolean outgoing)
{
    Conv *c = get_conv(bare, FALSE);
    int status = level >= 2 ? MSG_READ : MSG_RECEIVED;
    if (outgoing) {
        /* lo leímos en otro dispositivo */
        if (level >= 2 && mam_unread && g_hash_table_contains(mam_unread, bare))
            g_hash_table_replace(mam_unread, g_strdup(bare), GINT_TO_POINTER(0));
        if (level >= 2 && c) {
            if (c->unread)
                set_unread(c, 0);
            if (!g_strcmp0(c->last_markable, id)) {
                g_free(c->last_markable);
                c->last_markable = NULL;
            }
        }
        return;
    }
    history_set_status(app_account_jid(), bare, id, status, level >= 2);
    if (c) {
        char *ref = msg_ref(c, TRUE, NULL, id);
        msgview_set_status(c->mv, ref, status, level >= 2);
        g_free(ref);
    }
}

void chat_error(const char *bare, const char *text)
{
    Conv *c;
    char *line;
    if (!bare || !*bare) {
        dialog_error(buddy_window(), _("Error: %s"), text);
        return;
    }
    c = get_conv(bare, TRUE);
    line = g_strdup_printf(_("Error: %s"), text);
    msgview_info(c->mv, line, MSG_ERROR);
    g_free(line);
}

void chat_presence_changed(const char *bare)
{
    Conv *c = get_conv(bare, FALSE);
    if (c) {
        update_header(c);
        if (c == current_conv())
            update_title();
    }
}

void chat_avatar_changed(const char *bare)
{
    GHashTableIter hi;
    gpointer k, v;
    if (!W.convs)
        return;
    g_hash_table_iter_init(&hi, W.convs);
    while (g_hash_table_iter_next(&hi, &k, &v)) {
        Conv *c = v;
        msgview_avatar_changed(c->mv, bare);
        if (!g_strcmp0(c->bare, bare))
            update_header(c);
    }
}

void chat_apply_style(void)
{
    GHashTableIter hi;
    gpointer k, v;
    if (!W.convs)
        return;
    g_hash_table_iter_init(&hi, W.convs);
    while (g_hash_table_iter_next(&hi, &k, &v)) {
        Conv *c = v;
        msgview_apply_style(c->mv);
        /* claro <-> oscuro: nombres y avisos se arman de nuevo */
        if (msgview_take_restyle(c->mv))
            conv_reload(c, FALSE);
    }
}

void chat_state_changed(CoreState st)
{
    GHashTableIter hi;
    gpointer k, v;
    const char *msg = NULL;
    if (st == W.last_state)
        return;
    chat_contacts_changed();
    if (st == CORE_CONNECTED && W.last_state != CORE_DISCONNECTED)
        msg = _("Connected");
    else if (st == CORE_DISCONNECTED && W.last_state == CORE_CONNECTED)
        msg = _("Offline");
    W.last_state = st;
    if (!msg || !W.convs)
        return;
    g_hash_table_iter_init(&hi, W.convs);
    while (g_hash_table_iter_next(&hi, &k, &v))
        if (!((Conv *)v)->room)
            msgview_info(((Conv *)v)->mv, msg, MSG_INFO);
}

/* ------------------------------------------------------------------ */
/* grupos                                                              */

void chat_muc_state(const char *room, gboolean joined, const char *error)
{
    Conv *c = get_conv(room, FALSE);
    groups_update(room);
    if (!c && error)
        c = get_conv(room, TRUE);
    if (!c)
        return;
    if (error)
        msgview_info(c->mv, error, MSG_ERROR);
    else if (joined && !c->joined_shown)
        msgview_info(c->mv, _("You joined the group"), MSG_INFO);
    else if (!joined && c->joined_shown)
        msgview_info(c->mv, _("You left the group"), MSG_INFO);
    c->joined_shown = joined;
    if (!joined && c->occ)
        gtk_list_store_clear(c->occ);
    update_header(c);
}

void chat_muc_occupant(const char *room, const char *nick, PresenceShow show,
                       const char *role, const char *affil,
                       const char *real_jid, gboolean gone)
{
    Conv *c = get_conv(room, FALSE);
    GtkTreeIter it;
    groups_update(room);
    if (!c || !c->occ)
        return;
    if (gone) {
        if (find_occ(c, nick, &it))
            gtk_list_store_remove(c->occ, &it);
    } else {
        int rank = occ_rank(role, affil);
        char *esc = g_markup_escape_text(nick, -1);
        char *m = rank <= 2 ? g_strdup_printf("<b>%s</b>", esc) : g_strdup(esc);
        char *sort = g_strdup_printf("%d%s", rank, nick);
        char *key = real_jid ? g_strdup(real_jid)
                             : g_strdup_printf("%s/%s", room, nick);
        GdkPixbuf *pb = avatar_get_status(key, nick, 22, show);
        if (!find_occ(c, nick, &it))
            gtk_list_store_append(c->occ, &it);
        gtk_list_store_set(c->occ, &it, O_ICON, pb, O_MARKUP, m, O_NICK, nick,
                           O_SORT, sort, -1);
        g_object_unref(pb);
        g_free(esc); g_free(m); g_free(sort); g_free(key);
    }
    update_header(c);
}

void chat_muc_message(const char *room, const char *nick, const char *body,
                      gint64 ts, const char *id, const char *msg_id,
                      const char *replace_id, gboolean own, gboolean priv,
                      int enc)
{
    Conv *c = get_conv(room, FALSE);
    const char *acc = app_account_jid();

    if (replace_id && *nick) {
        gboolean in_db = history_correct(acc, room, nick, own, replace_id, body);
        gboolean in_view = FALSE;
        if (c) {
            char *r1 = msg_ref(c, own, nick, replace_id);
            char *r2 = msg_ref(c, own, nick, msg_id);
            in_view = msgview_correct(c->mv, r1, r2, body);
            g_free(r1);
            g_free(r2);
            if (own && !g_strcmp0(c->last_out_id, replace_id))
                remember_out(c, replace_id, body);
        }
        if (in_db)
            buddy_recent_changed();
        if (in_db || in_view)
            return;
    }
    {
        /* traído del archivo de la sala: al historial; la vista se
           recarga en orden al terminar (chat_archive_done) */
        int d = core_mam_delivery();
        if (d != CORE_ARCH_LIVE) {
            if (!*nick || (d == CORE_ARCH_OLDER && enc == CORE_ENC_FAILED))
                return;
            if (!history_add_enc(acc, room, nick, own, ts, body, id, msg_id, enc))
                return;
            if (d == CORE_ARCH_ROOM && !own && !priv) {
                if (c)
                    count_unread(c);
                else {
                    int n = GPOINTER_TO_INT(g_hash_table_lookup(W.closed_unread, room)) + 1;
                    g_hash_table_replace(W.closed_unread, g_strdup(room),
                                         GINT_TO_POINTER(n));
                    buddy_set_unread(room, n);
                }
            }
            return;
        }
    }
    if (!history_add_enc(acc, room, *nick ? nick : NULL, own, ts, body, id,
                         msg_id, enc))
        return;
    buddy_recent_changed();
    /* aviso: en los grupos sólo si te nombran (o si se pidió avisar de
       todo) y no por el historial que la sala reenvía al entrar */
    if (!own && *nick && !(c && is_watching(c)) &&
        ts > g_get_real_time() / G_USEC_PER_SEC - 120 &&
        (priv || store_get_int("notify_groups_all", 0) ||
         notify_mentions(body, core_muc_nick(room)))) {
        buddy_room_alert(room);
        notify_message(room, groups_name(room), nick, body, TRUE);
    }
    if (!c) {
        /* sin pestaña abierta: queda en el historial y el grupo se marca
           en negrita en la lista, sin abrir pestañas solas */
        if (!own) {
            int n = GPOINTER_TO_INT(g_hash_table_lookup(W.closed_unread, room)) + 1;
            g_hash_table_replace(W.closed_unread, g_strdup(room),
                                 GINT_TO_POINTER(n));
            buddy_set_unread(room, n);
        }
        return;
    }
    if (enc == CORE_ENC_OMEMO || enc == CORE_ENC_OMEMO_UNTRUSTED)
        omemo_auto_on(c);
    if (!*nick)
        msgview_info(c->mv, body, MSG_INFO);   /* aviso de la sala */
    else
        show_msg(c, own, ts, nick, body, FALSE, priv, msg_id, 0,
                 replace_id != NULL, enc);
    if (own && !priv)
        remember_out(c, msg_id, body);
    if (!own)
        count_unread(c);
}

void chat_contact_known(const char *bare)
{
    Conv *c = get_conv(bare, FALSE);
    if (c && !c->room)
        msgview_load_media(c->mv);
}

void chat_muc_notice(const char *room, const char *text)
{
    chat_room_info(room, text, FALSE);
}

void chat_room_info(const char *room, const char *text, gboolean error)
{
    Conv *c = get_conv(room, FALSE);
    if (c)
        msgview_info(c->mv, text, error ? MSG_ERROR : MSG_INFO);
}

void chat_muc_subject(const char *room, const char *nick, const char *subject)
{
    Conv *c = get_conv(room, FALSE);
    groups_update(room);
    if (!c)
        return;
    if (subject && *subject) {
        char *t = nick && *nick
            ? g_strdup_printf(_("%s changed the topic: %s"), nick, subject)
            : g_strdup_printf(_("Topic: %s"), subject);
        msgview_info(c->mv, t, MSG_INFO);
        g_free(t);
    }
    update_header(c);
}
