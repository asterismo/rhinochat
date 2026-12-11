/*
 * RhinoChat - core_upload.c: subir archivos con HTTP File Upload
 * (XEP-0363). Al conectar se busca el servicio de subida del servidor
 * (disco#items + disco#info); para mandar un archivo se le pide un
 * "slot" (una dirección PUT y otra GET) y después se manda el enlace con
 * jabber:x:oob (XEP-0066), como hacen Conversations, Dino y Gajim.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include "core_priv.h"
#include "i18n.h"

static struct {
    char *service;       /* p.ej. upload.servidor */
    gint64 max;          /* bytes; 0 = el servidor no dice */
    int asked;           /* consultas disco#info pendientes */
} U;

void upload_register_state(void) { core_state_slot(&U, sizeof U); }

/* ¿la respuesta disco#info anuncia el servicio de subida? */
static gboolean is_upload(xmpp_stanza_t *q, gint64 *max)
{
    xmpp_stanza_t *c, *f;
    gboolean yes = FALSE;
    *max = 0;
    for (c = xmpp_stanza_get_children(q); c; c = xmpp_stanza_get_next(c)) {
        const char *n = xmpp_stanza_get_name(c);
        if (n && !strcmp(n, "feature") &&
            !g_strcmp0(xmpp_stanza_get_attribute(c, "var"), NS_UPLOAD))
            yes = TRUE;
        /* límite de tamaño: campo max-file-size del formulario del servicio */
        if (n && !strcmp(n, "x") && !g_strcmp0(xmpp_stanza_get_ns(c), NS_XDATA))
            for (f = xmpp_stanza_get_children(c); f; f = xmpp_stanza_get_next(f))
                if (!g_strcmp0(xmpp_stanza_get_attribute(f, "var"),
                               "max-file-size")) {
                    char *v = child_text(f, "value");
                    if (v)
                        *max = g_ascii_strtoll(v, NULL, 10);
                    g_free(v);
                }
    }
    return yes;
}

static int info_result(xmpp_stanza_t *st, gpointer data)
{
    xmpp_stanza_t *q = xmpp_stanza_get_child_by_ns(st, NS_DISCO);
    gint64 max;
    (void)data;
    U.asked--;
    if (!U.service && q && !g_strcmp0(xmpp_stanza_get_type(st), "result") &&
        is_upload(q, &max)) {
        U.service = g_strdup(xmpp_stanza_get_from(st));
        U.max = max;
        if (C.debug)
            g_message("subida de archivos: %s (máx. %" G_GINT64_FORMAT ")",
                      U.service, U.max);
    }
    return 0;
}

static void ask_info(const char *jid)
{
    xmpp_stanza_t *iq = xmpp_iq_new(C.ctx, "get", NULL);
    xmpp_stanza_set_to(iq, jid);
    add_child_release(iq, el("query", NS_DISCO));
    U.asked++;
    send_iq(iq, info_result, NULL, NULL);
}

static int items_result(xmpp_stanza_t *st, gpointer data)
{
    xmpp_stanza_t *q = xmpp_stanza_get_child_by_ns(st, NS_DISCO_ITEMS), *c;
    (void)data;
    if (!q)
        return 0;
    for (c = xmpp_stanza_get_children(q); c; c = xmpp_stanza_get_next(c)) {
        const char *j = xmpp_stanza_get_attribute(c, "jid");
        if (j && !g_strcmp0(xmpp_stanza_get_name(c), "item") && !strchr(j, '@'))
            ask_info(j);
    }
    return 0;
}

void upload_on_connected(void)
{
    const char *domain = C.own_bare ? strchr(C.own_bare, '@') : NULL;
    xmpp_stanza_t *iq;
    g_clear_pointer(&U.service, g_free);
    U.max = 0;
    U.asked = 0;
    if (!domain)
        return;
    domain++;
    ask_info(domain);   /* algunos servidores lo ofrecen en el dominio */
    iq = xmpp_iq_new(C.ctx, "get", NULL);
    xmpp_stanza_set_to(iq, domain);
    add_child_release(iq, el("query", NS_DISCO_ITEMS));
    send_iq(iq, items_result, NULL, NULL);
}

void upload_on_disconnected(void)
{
    g_clear_pointer(&U.service, g_free);
    U.max = 0;
}

gint64 ci_upload_max(void)
{
    if (!U.service)
        return U.asked > 0 ? -2 : -1;
    return U.max;
}

/* ------------------------------------------------------------------ */

typedef struct {
    UploadSlotFn fn;
    gpointer ud;
} SlotReq;

static int slot_result(xmpp_stanza_t *st, gpointer data)
{
    SlotReq *r = data;
    xmpp_stanza_t *slot = xmpp_stanza_get_child_by_name_and_ns(st, "slot",
                                                               NS_UPLOAD);
    xmpp_stanza_t *put = slot ? xmpp_stanza_get_child_by_name(slot, "put") : NULL;
    xmpp_stanza_t *get = slot ? xmpp_stanza_get_child_by_name(slot, "get") : NULL;
    const char *pu = put ? xmpp_stanza_get_attribute(put, "url") : NULL;
    const char *gu = get ? xmpp_stanza_get_attribute(get, "url") : NULL;
    GPtrArray *h = g_ptr_array_new_with_free_func(g_free);
    xmpp_stanza_t *c;

    if (g_strcmp0(xmpp_stanza_get_type(st), "result") || !pu || !gu) {
        char *e = stanza_error_text(st);
        char *msg = strstr(e, "not-acceptable") || strstr(e, "file-too-large")
            ? g_strdup(_("the server does not accept such a big file"))
            : strstr(e, "resource-constraint")
            ? g_strdup(_("your storage quota on the server is used up"))
            : g_strdup_printf(_("the server gave no slot to upload it (%s)"), e);
        r->fn(NULL, NULL, NULL, msg, r->ud);
        g_free(msg);
        g_free(e);
        g_ptr_array_free(h, TRUE);
        return 0;
    }
    /* XEP-0363 §5: sólo se permiten estos encabezados */
    for (c = xmpp_stanza_get_children(put); c; c = xmpp_stanza_get_next(c)) {
        const char *name = xmpp_stanza_get_attribute(c, "name");
        char *val;
        if (g_strcmp0(xmpp_stanza_get_name(c), "header") || !name)
            continue;
        if (g_ascii_strcasecmp(name, "Authorization") &&
            g_ascii_strcasecmp(name, "Cookie") &&
            g_ascii_strcasecmp(name, "Expires"))
            continue;
        val = xmpp_stanza_get_text(c);
        if (val && !strpbrk(val, "\r\n"))
            g_ptr_array_add(h, g_strdup_printf("%s: %s", name, val));
        if (val)
            xmpp_free(C.ctx, val);
    }
    g_ptr_array_add(h, NULL);
    r->fn(pu, gu, (char **)h->pdata, NULL, r->ud);
    g_ptr_array_free(h, TRUE);
    return 0;
}

void ci_upload_slot(const char *filename, gint64 size, const char *ctype,
                      UploadSlotFn fn, gpointer ud)
{
    xmpp_stanza_t *iq, *rq;
    SlotReq *r;
    char sz[32];
    if (!U.service || C.state != CORE_CONNECTED) {
        fn(NULL, NULL, NULL, _("your server does not offer file upload"), ud);
        return;
    }
    r = g_new0(SlotReq, 1);
    r->fn = fn;
    r->ud = ud;
    iq = xmpp_iq_new(C.ctx, "get", NULL);
    xmpp_stanza_set_to(iq, U.service);
    rq = el("request", NS_UPLOAD);
    xmpp_stanza_set_attribute(rq, "filename", filename);
    g_snprintf(sz, sizeof sz, "%" G_GINT64_FORMAT, size);
    xmpp_stanza_set_attribute(rq, "size", sz);
    if (ctype)
        xmpp_stanza_set_attribute(rq, "content-type", ctype);
    add_child_release(iq, rq);
    send_iq(iq, slot_result, r, g_free);
}

const char *ci_send_file(const char *to, const char *url, gboolean groupchat)
{
    xmpp_stanza_t *m, *x;
    char *id;
    if (C.state != CORE_CONNECTED || !to || !url)
        return NULL;
    id = new_id();
    m = xmpp_message_new(C.ctx, groupchat ? "groupchat" : "chat", to, id);
    xmpp_message_set_body(m, url);
    x = el("x", NS_OOB);
    add_text_child(x, "url", url);
    add_child_release(m, x);
    if (!groupchat) {
        add_child_release(m, el("request", NS_RECEIPTS));
        add_child_release(m, el("markable", NS_MARKERS));
    }
    send_release(m);
    g_strlcpy(C.last_id, id, sizeof C.last_id);
    g_free(id);
    return C.last_id;
}
