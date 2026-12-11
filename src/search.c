/*
 * RhinoChat - search.c: buscar en el historial, al estilo del visor de
 * historial de Pidgin. A la izquierda los resultados (chat, fecha y un
 * pedazo del mensaje); a la derecha la conversación alrededor del
 * mensaje elegido, con los mismos globos y las palabras resaltadas.
 *
 * La búsqueda no distingue mayúsculas ni tildes: la base guarda cada
 * mensaje también "plegado" (columna fold, ver store.c).
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include "search.h"
#include "ui.h"
#include "store.h"
#include "msgview.h"
#include "emoji.h"
#include "i18n.h"
#include "files.h"
#include "media.h"

#define LIMIT 300
#define CONTEXT 25
#define HL_SPAN "<span background=\"#ffd84d\" foreground=\"#000000\">"

enum { COL_MARKUP, COL_PEER, COL_ID, N_COLS };

static struct {
    GtkWidget *win, *entry, *scope, *list, *status, *ctx_box, *ctx_title,
              *open_btn, *ctx_view;
    GtkListStore *store;
    MsgView *mv;
    char *peer;      /* chat de la opción "este chat" (o NULL) */
    char *query;     /* lo último que se buscó */
    char *ctx_peer;  /* chat que se está mostrando a la derecha */
    guint timer;
} S;

/* ------------------------------------------------------------------ */
/* resaltar                                                            */

/* marca en mask[] los bytes de text que coinciden con alguna palabra */
static guint8 *match_mask(const char *text, const char *query)
{
    size_t len = strlen(text);
    guint8 *mask = g_malloc0(len + 1);
    GString *f = g_string_new(NULL);
    GArray *ostart = g_array_new(FALSE, FALSE, sizeof(int));
    GArray *oend = g_array_new(FALSE, FALSE, sizeof(int));
    char *fq = text_fold(query), **terms;
    const char *p;
    int i;

    if (!g_utf8_validate(text, -1, NULL)) {
        g_free(fq);
        g_string_free(f, TRUE);
        g_array_free(ostart, TRUE);
        g_array_free(oend, TRUE);
        return mask;
    }
    /* texto plegado y, por cada byte plegado, de qué caracter vino */
    for (p = text; *p; p = g_utf8_next_char(p)) {
        int a = p - text, b = g_utf8_next_char(p) - text;
        size_t before = f->len, k;
        text_fold_char(g_utf8_get_char(p), f);
        for (k = before; k < f->len; k++) {
            g_array_append_val(ostart, a);
            g_array_append_val(oend, b);
        }
    }
    terms = g_strsplit_set(fq, " \t\n", -1);
    for (i = 0; terms[i]; i++) {
        size_t tl = strlen(terms[i]);
        const char *h = f->str;
        if (!tl)
            continue;
        while ((h = strstr(h, terms[i]))) {
            size_t s0 = h - f->str, s1 = s0 + tl - 1;
            int a = g_array_index(ostart, int, s0), b = g_array_index(oend, int, s1), k;
            for (k = a; k < b; k++)
                mask[k] = 1;
            h += tl;
        }
    }
    g_strfreev(terms);
    g_free(fq);
    g_string_free(f, TRUE);
    g_array_free(ostart, TRUE);
    g_array_free(oend, TRUE);
    return mask;
}

static char *highlight_with(const char *text, const guint8 *mask)
{
    GString *o = g_string_new(NULL);
    const char *p = text;
    gboolean on = FALSE;
    while (*p) {
        const char *n = g_utf8_next_char(p);
        gboolean m = mask[p - text] != 0;
        char *esc;
        if (m != on) {
            g_string_append(o, m ? HL_SPAN : "</span>");
            on = m;
        }
        esc = g_markup_escape_text(p, n - p);
        g_string_append(o, esc);
        g_free(esc);
        p = n;
    }
    if (on)
        g_string_append(o, "</span>");
    return g_string_free(o, FALSE);
}

char *search_highlight(const char *text, const char *query)
{
    guint8 *mask;
    char *r;
    if (!g_utf8_validate(text, -1, NULL))
        return g_markup_escape_text(text, -1);
    mask = match_mask(text, query ? query : "");
    r = highlight_with(text, mask);
    g_free(mask);
    return r;
}

/* un pedazo del mensaje alrededor de la primera coincidencia */
static char *snippet(const char *body, const char *query)
{
    char *flat = g_strdup(body), *p, *r, *piece, *hl;
    guint8 *mask;
    size_t len, first = 0, start, end;
    for (p = flat; *p; p++)
        if (*p == '\n' || *p == '\r' || *p == '\t')
            *p = ' ';
    if (!g_utf8_validate(flat, -1, NULL)) {
        r = g_markup_escape_text("…", -1);
        g_free(flat);
        return r;
    }
    len = strlen(flat);
    mask = match_mask(flat, query);
    while (first < len && !mask[first])
        first++;
    if (first == len)
        first = 0;
    /* unos 40 caracteres antes y lo que entre después */
    p = flat + first;
    {
        int k;
        for (k = 0; k < 40 && p > flat; k++)
            p = g_utf8_prev_char(p);
    }
    start = p - flat;
    end = MIN(len, start + 220);
    while (end < len && (flat[end] & 0xC0) == 0x80)
        end++;
    piece = g_strndup(flat + start, end - start);
    {
        guint8 *pm = g_memdup(mask + start, end - start + 1);
        pm[end - start] = 0;
        hl = highlight_with(piece, pm);
        g_free(pm);
    }
    r = g_strdup_printf("%s%s%s", start > 0 ? "…" : "", hl, end < len ? "…" : "");
    g_free(hl);
    g_free(piece);
    g_free(mask);
    g_free(flat);
    piece = emoji_markup(r);
    g_free(r);
    return piece;
}

/* ------------------------------------------------------------------ */

static const char *peer_name(const char *peer)
{
    const char *n = groups_has(peer) ? groups_name(peer) : NULL;
    return n && *n ? n : buddy_display_name(peer);
}

static char *when(gint64 ts)
{
    GDateTime *d = g_date_time_new_from_unix_local(ts);
    GDateTime *now = g_date_time_new_now_local();
    char *r;
    if (g_date_time_get_year(d) == g_date_time_get_year(now) &&
        g_date_time_get_day_of_year(d) == g_date_time_get_day_of_year(now))
        r = g_date_time_format(d, "%H:%M");
    else
        r = g_date_time_format(d, "%x %H:%M");
    g_date_time_unref(d);
    g_date_time_unref(now);
    return r;
}

static void add_hit(const SearchHit *h, gpointer ud)
{
    GtkTreeIter it;
    char *name = g_markup_escape_text(peer_name(h->peer), -1);
    char *date = when(h->ts);
    char *snip = snippet(h->body, S.query);
    char *who = NULL, *markup;
    (void)ud;
    if (h->outgoing)
        who = g_markup_printf_escaped("<b>%s:</b> ", _("You"));
    else if (h->sender && *h->sender)
        who = g_markup_printf_escaped("<b>%s:</b> ", h->sender);
    markup = g_strdup_printf("<b>%s</b>   <span size=\"small\" foreground=\"#777777\">%s</span>\n"
                             "<span size=\"small\">%s%s</span>",
                             name, date, who ? who : "", snip);
    gtk_list_store_append(S.store, &it);
    gtk_list_store_set(S.store, &it, COL_MARKUP, markup, COL_PEER, h->peer,
                       COL_ID, h->id, -1);
    g_free(markup);
    g_free(who);
    g_free(snip);
    g_free(date);
    g_free(name);
}

static void clear_context(void)
{
    if (S.ctx_view) {
        gtk_widget_destroy(S.ctx_view);
        S.ctx_view = NULL;
        S.mv = NULL;
    }
    g_free(S.ctx_peer);
    S.ctx_peer = NULL;
    gtk_label_set_text(GTK_LABEL(S.ctx_title), "");
    gtk_widget_set_sensitive(S.open_btn, FALSE);
}

static const char *scope_peer(void)
{
    return gtk_combo_box_get_active(GTK_COMBO_BOX(S.scope)) == 1 ? S.peer : NULL;
}

static void do_search(void)
{
    const char *q = gtk_entry_get_text(GTK_ENTRY(S.entry));
    char *trim = g_strstrip(g_strdup(q));
    int n;
    if (S.timer) {
        g_source_remove(S.timer);
        S.timer = 0;
    }
    gtk_list_store_clear(S.store);
    clear_context();
    g_free(S.query);
    S.query = trim;
    if (g_utf8_strlen(trim, -1) < 2) {
        gtk_label_set_text(GTK_LABEL(S.status),
                           *trim ? _("Type at least two letters.") : "");
        return;
    }
    if (scope_peer())
        n = history_search(app_account_for(scope_peer()), scope_peer(), trim, LIMIT,
                           add_hit, NULL);
    else {
        /* en todas: las de cada cuenta */
        int a;
        n = 0;
        for (a = 0; a < core_account_count(); a++)
            if (core_account_jid(a))
                n = MAX(n, history_search(core_account_jid(a), NULL, trim, LIMIT,
                                          add_hit, NULL));
    }
    if (n == 0)
        gtk_label_set_text(GTK_LABEL(S.status), _("No messages found."));
    else if (n >= LIMIT) {
        char *t = g_strdup_printf(_("Showing the newest %d messages; add more words "
                                    "to narrow the search."), LIMIT);
        gtk_label_set_text(GTK_LABEL(S.status), t);
        g_free(t);
    } else {
        char *t = g_strdup_printf(ngettext("%d message found.", "%d messages found.", n), n);
        gtk_label_set_text(GTK_LABEL(S.status), t);
        g_free(t);
    }
    {
        GtkTreeIter it;
        if (gtk_tree_model_get_iter_first(GTK_TREE_MODEL(S.store), &it))
            gtk_tree_selection_select_iter(
                gtk_tree_view_get_selection(GTK_TREE_VIEW(S.list)), &it);
    }
}

static gboolean search_timeout(gpointer ud)
{
    (void)ud;
    S.timer = 0;
    do_search();
    return FALSE;
}

static void on_changed(GtkEditable *e, gpointer ud)
{
    (void)e; (void)ud;
    if (S.timer)
        g_source_remove(S.timer);
    S.timer = g_timeout_add(400, search_timeout, NULL);
}

static void on_activate(GtkEntry *e, gpointer ud)
{
    (void)e; (void)ud;
    do_search();
}

static void on_scope(GtkComboBox *cb, gpointer ud)
{
    (void)cb; (void)ud;
    if (S.win)
        do_search();
}

/* ------------------------------------------------------------------ */
/* contexto                                                            */

typedef struct {
    const char *peer;
    gboolean room;
    gint64 target;
} Ctx;

static void ctx_row(const HistoryRow *r, gpointer ud)
{
    Ctx *c = ud;
    MsgItem m;
    char *key;
    memset(&m, 0, sizeof m);
    m.outgoing = r->outgoing;
    m.ts = r->ts;
    m.body = r->body;
    m.history = TRUE;
    m.status = r->status;
    m.edited = r->edited;
    m.encryption = r->encryption;
    m.retracted = r->retracted;
    m.mark = r->id == c->target;
    if (c->room) {
        const char *real = r->sender ? core_muc_real_jid(c->peer, r->sender) : NULL;
        key = real ? g_strdup(real)
                   : g_strdup_printf("%s/%s", c->peer, r->sender ? r->sender : "");
        m.name = r->sender;
        m.show_name = TRUE;
    } else {
        key = g_strdup(r->outgoing ? app_account_for(c->peer) : c->peer);
        m.name = r->outgoing ? "" : buddy_display_name(c->peer);
    }
    m.key = key;
    m.autoload = c->room || r->outgoing || buddy_is_contact(c->peer);
    if (media_kind(r->body) != MEDIA_NONE)
        files_assign(r->body, c->peer, r->ts);
    msgview_add(S.mv, &m);
    g_free(key);
}

static void on_select(GtkTreeSelection *sel, gpointer ud)
{
    GtkTreeModel *model;
    GtkTreeIter it;
    char *peer = NULL;
    gint64 id = 0;
    Ctx c;
    (void)ud;
    if (!gtk_tree_selection_get_selected(sel, &model, &it))
        return;
    gtk_tree_model_get(model, &it, COL_PEER, &peer, COL_ID, &id, -1);
    clear_context();
    S.ctx_peer = peer;
    c.peer = peer;
    c.room = groups_has(peer);
    c.target = id;
    S.mv = msgview_new();
    S.ctx_view = msgview_widget(S.mv);
    msgview_set_group(S.mv, c.room);
    msgview_set_highlight(S.mv, S.query);
    gtk_box_pack_start(GTK_BOX(S.ctx_box), S.ctx_view, TRUE, TRUE, 0);
    gtk_widget_show_all(S.ctx_view);
    history_load_around(app_account_for(peer), peer, id, CONTEXT, ctx_row, &c);
    msgview_scroll_to_mark(S.mv);
    {
        char *t = g_markup_printf_escaped("<b>%s</b>  <span foreground=\"#777777\">%s</span>",
                                          peer_name(peer), peer);
        gtk_label_set_markup(GTK_LABEL(S.ctx_title), t);
        g_free(t);
    }
    gtk_widget_set_sensitive(S.open_btn, TRUE);
}

static void open_conversation(void)
{
    if (!S.ctx_peer)
        return;
    if (groups_has(S.ctx_peer))
        groups_join(S.ctx_peer);
    else
        chat_open(S.ctx_peer, TRUE);
    gtk_window_present(GTK_WINDOW(buddy_window()));
}

static void on_open(GtkButton *b, gpointer ud)
{
    (void)b; (void)ud;
    open_conversation();
}

static void on_row_activated(GtkTreeView *tv, GtkTreePath *p, GtkTreeViewColumn *col,
                             gpointer ud)
{
    (void)tv; (void)p; (void)col; (void)ud;
    open_conversation();
}

/* ------------------------------------------------------------------ */

static gboolean on_key(GtkWidget *w, GdkEventKey *ev, gpointer ud)
{
    (void)ud;
    if (ev->keyval == GDK_Escape) {
        gtk_widget_destroy(w);
        return TRUE;
    }
    /* ↓ desde la búsqueda pasa a los resultados */
    if (ev->keyval == GDK_Down && gtk_widget_has_focus(S.entry)) {
        gtk_widget_grab_focus(S.list);
        return TRUE;
    }
    return FALSE;
}

static void on_destroy(GtkWidget *w, gpointer ud)
{
    int width, height;
    (void)ud;
    gtk_window_get_size(GTK_WINDOW(w), &width, &height);
    store_set_int("search_w", width);
    store_set_int("search_h", height);
    if (S.timer)
        g_source_remove(S.timer);
    g_free(S.peer);
    g_free(S.query);
    g_free(S.ctx_peer);
    memset(&S, 0, sizeof S);
    app_trim_memory();
}

static void fill_scope(const char *peer)
{
    GtkListStore *ls = GTK_LIST_STORE(gtk_combo_box_get_model(GTK_COMBO_BOX(S.scope)));
    g_signal_handlers_block_by_func(S.scope, on_scope, NULL);
    gtk_list_store_clear(ls);
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(S.scope), _("All chats"));
    g_free(S.peer);
    S.peer = g_strdup(peer);
    if (peer) {
        char *t = g_strdup_printf(_("Only in %s"), peer_name(peer));
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(S.scope), t);
        g_free(t);
    }
    gtk_combo_box_set_active(GTK_COMBO_BOX(S.scope), peer ? 1 : 0);
    g_signal_handlers_unblock_by_func(S.scope, on_scope, NULL);
}

void search_window_show(const char *peer)
{
    GtkWidget *vb, *top, *paned, *sw, *right, *bottom, *lbl;
    GtkCellRenderer *r;
    GtkTreeViewColumn *col;

    if (S.win) {
        fill_scope(peer);
        gtk_window_present(GTK_WINDOW(S.win));
        gtk_widget_grab_focus(S.entry);
        if (S.query && *S.query)
            do_search();
        return;
    }

    S.win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(S.win), _("Search Chat History"));
    gtk_window_set_role(GTK_WINDOW(S.win), "search");
    gtk_window_set_transient_for(GTK_WINDOW(S.win), GTK_WINDOW(buddy_window()));
    gtk_window_set_destroy_with_parent(GTK_WINDOW(S.win), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(S.win), store_get_int("search_w", 880),
                                store_get_int("search_h", 560));
    g_signal_connect(S.win, "destroy", G_CALLBACK(on_destroy), NULL);
    g_signal_connect(S.win, "key-press-event", G_CALLBACK(on_key), NULL);

    vb = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 8);
    gtk_container_add(GTK_CONTAINER(S.win), vb);

    top = gtk_hbox_new(FALSE, 6);
    lbl = gtk_label_new_with_mnemonic(_("_Search:"));
    gtk_box_pack_start(GTK_BOX(top), lbl, FALSE, FALSE, 0);
    S.entry = gtk_entry_new();
    gtk_label_set_mnemonic_widget(GTK_LABEL(lbl), S.entry);
    gtk_widget_set_tooltip_text(S.entry, _("Words to look for. Case and accents "
                                           "don't matter."));
    g_signal_connect(S.entry, "changed", G_CALLBACK(on_changed), NULL);
    g_signal_connect(S.entry, "activate", G_CALLBACK(on_activate), NULL);
    gtk_box_pack_start(GTK_BOX(top), S.entry, TRUE, TRUE, 0);
    S.scope = gtk_combo_box_text_new();
    g_signal_connect(S.scope, "changed", G_CALLBACK(on_scope), NULL);
    gtk_box_pack_start(GTK_BOX(top), S.scope, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), top, FALSE, FALSE, 0);

    paned = gtk_hpaned_new();
    gtk_box_pack_start(GTK_BOX(vb), paned, TRUE, TRUE, 0);

    S.store = gtk_list_store_new(N_COLS, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_INT64);
    S.list = gtk_tree_view_new_with_model(GTK_TREE_MODEL(S.store));
    g_object_unref(S.store);
    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(S.list), FALSE);
    gtk_tree_view_set_rules_hint(GTK_TREE_VIEW(S.list), TRUE);
    r = gtk_cell_renderer_text_new();
    g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_END, "ypad", 3, NULL);
    col = gtk_tree_view_column_new_with_attributes(NULL, r, "markup", COL_MARKUP, NULL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(S.list), col);
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(S.list)), "changed",
                     G_CALLBACK(on_select), NULL);
    g_signal_connect(S.list, "row-activated", G_CALLBACK(on_row_activated), NULL);
    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER,
                                   GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sw), S.list);
    gtk_widget_set_size_request(sw, 240, -1);
    gtk_paned_pack1(GTK_PANED(paned), sw, FALSE, FALSE);
    gtk_paned_set_position(GTK_PANED(paned), 330);

    right = gtk_vbox_new(FALSE, 4);
    S.ctx_title = gtk_label_new(NULL);
    gtk_misc_set_alignment(GTK_MISC(S.ctx_title), 0, 0.5);
    gtk_label_set_ellipsize(GTK_LABEL(S.ctx_title), PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(right), S.ctx_title, FALSE, FALSE, 0);
    S.ctx_box = gtk_vbox_new(FALSE, 0);
    gtk_box_pack_start(GTK_BOX(right), S.ctx_box, TRUE, TRUE, 0);
    gtk_paned_pack2(GTK_PANED(paned), right, TRUE, FALSE);

    bottom = gtk_hbox_new(FALSE, 6);
    S.status = gtk_label_new(NULL);
    gtk_misc_set_alignment(GTK_MISC(S.status), 0, 0.5);
    gtk_label_set_ellipsize(GTK_LABEL(S.status), PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(bottom), S.status, TRUE, TRUE, 0);
    S.open_btn = gtk_button_new_with_mnemonic(_("_Open Conversation"));
    gtk_button_set_image(GTK_BUTTON(S.open_btn),
                         gtk_image_new_from_stock(GTK_STOCK_JUMP_TO, GTK_ICON_SIZE_BUTTON));
    gtk_widget_set_sensitive(S.open_btn, FALSE);
    g_signal_connect(S.open_btn, "clicked", G_CALLBACK(on_open), NULL);
    gtk_box_pack_start(GTK_BOX(bottom), S.open_btn, FALSE, FALSE, 0);
    {
        GtkWidget *close = gtk_button_new_from_stock(GTK_STOCK_CLOSE);
        g_signal_connect_swapped(close, "clicked", G_CALLBACK(gtk_widget_destroy), S.win);
        gtk_box_pack_start(GTK_BOX(bottom), close, FALSE, FALSE, 0);
    }
    gtk_box_pack_start(GTK_BOX(vb), bottom, FALSE, FALSE, 0);

    fill_scope(peer);
    gtk_widget_show_all(S.win);
    gtk_widget_grab_focus(S.entry);
}
