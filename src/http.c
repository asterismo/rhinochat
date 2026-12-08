/*
 * RhinoChat - http.c: descargas y subidas HTTP con libcurl.
 *
 * Cada transferencia corre en su propio hilo con un curl "easy" (así la
 * ventana nunca se congela) y el resultado vuelve al hilo de GTK con
 * g_idle_add. Las descargas quedan en ~/.cache/rhinochat/files.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include <stdio.h>
#include <glib/gstdio.h>
#include <curl/curl.h>
#include "http.h"
#include "i18n.h"

#define USER_AGENT "RhinoChat/0.3 (+https://github.com/asterismo/rhinochat)"

typedef struct {
    GWeakRef owner;
    gboolean has_owner;
    HttpDoneFn fn;
    gpointer ud;
} Waiter;

typedef struct _HttpJob HttpJob;
struct _HttpJob {
    gint ref;
    gboolean put;
    char *url, *file, *ctype, *tmp;
    char **headers;
    gint64 max_bytes, got;
    FILE *fp;
    GList *waiters;          /* Waiter* (sólo en el hilo de GTK) */
    HttpProgressFn prog;
    gpointer prog_ud;
    GWeakRef prog_owner;
    volatile gint cancelled;
    int last_permille;
    char *error;             /* lo escribe el hilo antes de terminar */
};

static struct {
    char *dir;
    GHashTable *fetching;    /* url -> HttpJob* (descargas en curso) */
} H;

static HttpJob *job_ref(HttpJob *j)
{
    g_atomic_int_inc(&j->ref);
    return j;
}

static void job_unref(HttpJob *j)
{
    GList *l;
    if (!g_atomic_int_dec_and_test(&j->ref))
        return;
    for (l = j->waiters; l; l = l->next) {
        Waiter *w = l->data;
        g_weak_ref_clear(&w->owner);
        g_free(w);
    }
    g_list_free(j->waiters);
    g_weak_ref_clear(&j->prog_owner);
    g_free(j->url); g_free(j->file); g_free(j->ctype); g_free(j->tmp);
    g_free(j->error);
    g_strfreev(j->headers);
    g_free(j);
}

void http_init(void)
{
    curl_global_init(CURL_GLOBAL_DEFAULT);
    H.dir = g_build_filename(g_get_user_cache_dir(), "rhinochat", "files", NULL);
    g_mkdir_with_parents(H.dir, 0700);
    H.fetching = g_hash_table_new(g_str_hash, g_str_equal);
}

void http_shutdown(void)
{
    /* los hilos que sigan vivos terminan solos; no se limpia curl para no
       pisarlos al salir */
}

/* extensión de la url (sin la consulta), sólo letras y números */
static char *url_ext(const char *url)
{
    const char *end = url + strcspn(url, "?#");
    const char *slash = g_strrstr_len(url, end - url, "/");
    const char *dot = slash ? g_strrstr_len(slash, end - slash, ".") : NULL;
    GString *s = g_string_new(NULL);
    const char *p;
    if (dot)
        for (p = dot + 1; p < end && s->len < 5; p++) {
            if (!g_ascii_isalnum(*p)) {
                g_string_truncate(s, 0);
                break;
            }
            g_string_append_c(s, g_ascii_tolower(*p));
        }
    return g_string_free(s, FALSE);
}

char *http_cache_path(const char *url)
{
    char *sum = g_compute_checksum_for_string(G_CHECKSUM_SHA1, url, -1);
    char *ext = url_ext(url);
    char *name = *ext ? g_strdup_printf("%s.%s", sum, ext) : g_strdup(sum);
    char *p = g_build_filename(H.dir, name, NULL);
    g_free(sum); g_free(ext); g_free(name);
    return p;
}

gboolean http_is_cached(const char *url)
{
    char *p = http_cache_path(url);
    gboolean r = g_file_test(p, G_FILE_TEST_IS_REGULAR);
    g_free(p);
    return r;
}

void http_cache_put(const char *url, const char *src_path)
{
    char *dst = http_cache_path(url), *data = NULL;
    gsize len;
    if (g_file_get_contents(src_path, &data, &len, NULL))
        g_file_set_contents(dst, data, len, NULL);
    g_free(data);
    g_free(dst);
}

/* ------------------------------------------------------------------ */
/* hilo de transferencia                                               */

static size_t on_write(char *ptr, size_t size, size_t n, void *ud)
{
    HttpJob *j = ud;
    size_t len = size * n;
    j->got += len;
    if (j->max_bytes > 0 && j->got > j->max_bytes)
        return 0; /* corta: el archivo es más grande que lo permitido */
    return fwrite(ptr, 1, len, j->fp);
}

typedef struct {
    HttpJob *job;
    double frac;
} Prog;

static gboolean prog_idle(gpointer p)
{
    Prog *pr = p;
    GObject *o = g_weak_ref_get(&pr->job->prog_owner);
    if (o && !g_atomic_int_get(&pr->job->cancelled) && pr->job->prog)
        pr->job->prog(pr->frac, pr->job->prog_ud);
    if (o)
        g_object_unref(o);
    job_unref(pr->job);
    g_free(pr);
    return FALSE;
}

static int on_progress(void *ud, curl_off_t dltotal, curl_off_t dlnow,
                       curl_off_t ultotal, curl_off_t ulnow)
{
    HttpJob *j = ud;
    curl_off_t total = j->put ? ultotal : dltotal, now = j->put ? ulnow : dlnow;
    if (g_atomic_int_get(&j->cancelled))
        return 1;
    if (j->put) {
        /* subida: si ya no hay quién la muestre, se cancela */
        GObject *o = g_weak_ref_get(&j->prog_owner);
        if (!o) {
            g_atomic_int_set(&j->cancelled, 1);
            return 1;
        }
        g_object_unref(o);
    }
    if (j->prog && total > 0) {
        int pm = (int)(now * 1000 / total);
        if (pm - j->last_permille >= 10 || (pm == 1000 && j->last_permille != 1000)) {
            Prog *pr = g_new0(Prog, 1);
            j->last_permille = pm;
            pr->job = job_ref(j);
            pr->frac = pm / 1000.0;
            g_idle_add(prog_idle, pr);
        }
    }
    return 0;
}

static const char *http_reason(long code, gboolean put)
{
    if (put)
        return code == 413 ? _("the file is too big for the server")
             : code == 401 || code == 403 ? _("the server rejected the upload")
             : NULL;
    switch (code) {
    case 403: return _("access denied");
    case 404: return _("the file is no longer on the server");
    case 410: return _("the file has expired");
    case 413: return _("the file is too big for the server");
    default:  return NULL;
    }
}

static gboolean job_done_idle(gpointer p);

static gpointer job_thread(gpointer p)
{
    HttpJob *j = p;
    CURL *c = curl_easy_init();
    struct curl_slist *hl = NULL;
    char errbuf[CURL_ERROR_SIZE] = "";
    CURLcode rc;
    long code = 0;
    int i;

    curl_easy_setopt(c, CURLOPT_URL, j->url);
    curl_easy_setopt(c, CURLOPT_USERAGENT, USER_AGENT);
    curl_easy_setopt(c, CURLOPT_ERRORBUFFER, errbuf);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 60L);
    /* sólo http(s), también al seguir redirecciones (Slackware 15 trae
       curl 7.79, anterior a las opciones *_STR) */
#if LIBCURL_VERSION_NUM >= 0x075500
    curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
#else
    curl_easy_setopt(c, CURLOPT_PROTOCOLS, CURLPROTO_HTTP | CURLPROTO_HTTPS);
    curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS, CURLPROTO_HTTP | CURLPROTO_HTTPS);
#endif
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, on_progress);
    curl_easy_setopt(c, CURLOPT_XFERINFODATA, j);

    if (j->put) {
        j->fp = g_fopen(j->file, "rb");
        if (!j->fp) {
            j->error = g_strdup(_("could not read the file"));
            goto out;
        }
        fseek(j->fp, 0, SEEK_END);
        curl_easy_setopt(c, CURLOPT_INFILESIZE_LARGE, (curl_off_t)ftell(j->fp));
        rewind(j->fp);
        curl_easy_setopt(c, CURLOPT_UPLOAD, 1L);
        curl_easy_setopt(c, CURLOPT_READDATA, j->fp);
        if (j->ctype) {
            char *h = g_strdup_printf("Content-Type: %s", j->ctype);
            hl = curl_slist_append(hl, h);
            g_free(h);
        }
        for (i = 0; j->headers && j->headers[i]; i++)
            hl = curl_slist_append(hl, j->headers[i]);
        curl_easy_setopt(c, CURLOPT_HTTPHEADER, hl);
    } else {
        j->fp = g_fopen(j->tmp, "wb");
        if (!j->fp) {
            j->error = g_strdup(_("could not write to the cache"));
            goto out;
        }
        curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(c, CURLOPT_MAXREDIRS, 5L);
        curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_write);
        curl_easy_setopt(c, CURLOPT_WRITEDATA, j);
        if (j->max_bytes > 0)
            curl_easy_setopt(c, CURLOPT_MAXFILESIZE_LARGE,
                             (curl_off_t)j->max_bytes);
    }

    rc = curl_easy_perform(c);
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    if (g_atomic_int_get(&j->cancelled))
        j->error = g_strdup("cancelado");
    else if (rc == CURLE_FILESIZE_EXCEEDED ||
             (rc == CURLE_WRITE_ERROR && j->max_bytes > 0 && j->got > j->max_bytes))
        j->error = g_strdup(_("the file is too big to download automatically"));
    else if (rc != CURLE_OK)
        j->error = g_strdup(*errbuf ? errbuf : curl_easy_strerror(rc));
    else if (code >= 400) {
        const char *why = http_reason(code, j->put);
        j->error = why ? g_strdup(why)
                       : g_strdup_printf(_("the server answered %ld"), code);
    }
out:
    if (j->fp)
        fclose(j->fp);
    j->fp = NULL;
    if (!j->put) {
        if (j->error) {
            g_unlink(j->tmp);
        } else {
            char *dst = http_cache_path(j->url);
            if (g_rename(j->tmp, dst) != 0)
                j->error = g_strdup(_("could not save to the cache"));
            g_free(dst);
        }
    }
    curl_slist_free_all(hl);
    curl_easy_cleanup(c);
    g_idle_add(job_done_idle, j); /* se lleva la referencia del hilo */
    return NULL;
}

static gboolean job_done_idle(gpointer p)
{
    HttpJob *j = p;
    char *path = j->put ? g_strdup(j->file) : http_cache_path(j->url);
    GList *l;
    if (!j->put)
        g_hash_table_remove(H.fetching, j->url);
    if (!g_atomic_int_get(&j->cancelled))
        for (l = j->waiters; l; l = l->next) {
            Waiter *w = l->data;
            GObject *o = w->has_owner ? g_weak_ref_get(&w->owner) : NULL;
            if (!w->has_owner || o)
                w->fn(j->url, j->error ? NULL : path, j->error, w->ud);
            if (o)
                g_object_unref(o);
        }
    g_free(path);
    job_unref(j);
    return FALSE;
}

static void add_waiter(HttpJob *j, GObject *owner, HttpDoneFn fn, gpointer ud)
{
    Waiter *w = g_new0(Waiter, 1);
    g_weak_ref_init(&w->owner, owner);
    w->has_owner = owner != NULL;
    w->fn = fn;
    w->ud = ud;
    j->waiters = g_list_append(j->waiters, w);
}

static void start(HttpJob *j)
{
    GThread *t = g_thread_try_new("rhinochat-http", job_thread, job_ref(j), NULL);
    if (t) {
        g_thread_unref(t);
    } else {
        j->error = g_strdup(_("could not start the transfer"));
        g_idle_add(job_done_idle, j);
    }
}

/* ------------------------------------------------------------------ */

typedef struct {
    char *url, *path;
    GWeakRef owner;
    gboolean has_owner;
    HttpDoneFn fn;
    gpointer ud;
} Cached;

static gboolean cached_idle(gpointer p)
{
    Cached *c = p;
    GObject *o = c->has_owner ? g_weak_ref_get(&c->owner) : NULL;
    if (!c->has_owner || o)
        c->fn(c->url, c->path, NULL, c->ud);
    if (o)
        g_object_unref(o);
    g_weak_ref_clear(&c->owner);
    g_free(c->url); g_free(c->path);
    g_free(c);
    return FALSE;
}

void http_fetch(const char *url, gint64 max_bytes, GObject *owner,
                HttpDoneFn fn, gpointer ud)
{
    HttpJob *j;
    char *path = http_cache_path(url);
    if (g_file_test(path, G_FILE_TEST_IS_REGULAR)) {
        /* ya está: se avisa igual de forma asíncrona, como una descarga */
        Cached *c = g_new0(Cached, 1);
        c->url = g_strdup(url);
        c->path = path;
        g_weak_ref_init(&c->owner, owner);
        c->has_owner = owner != NULL;
        c->fn = fn;
        c->ud = ud;
        g_idle_add(cached_idle, c);
        return;
    }
    j = g_hash_table_lookup(H.fetching, url);
    if (j) {
        add_waiter(j, owner, fn, ud);
        g_free(path);
        return;
    }
    j = g_new0(HttpJob, 1);
    j->ref = 1;
    j->url = g_strdup(url);
    j->tmp = g_strdup_printf("%s.part%u", path, g_random_int());
    j->max_bytes = max_bytes;
    g_weak_ref_init(&j->prog_owner, NULL);
    add_waiter(j, owner, fn, ud);
    g_hash_table_insert(H.fetching, j->url, j);
    start(j);
    job_unref(j); /* queda la referencia del hilo */
    g_free(path);
}

void http_put(const char *url, const char *file, const char *ctype,
                  char **headers, GObject *owner, HttpProgressFn prog,
                  HttpDoneFn fn, gpointer ud)
{
    HttpJob *j = g_new0(HttpJob, 1);
    j->ref = 1;
    j->put = TRUE;
    j->url = g_strdup(url);
    j->file = g_strdup(file);
    j->ctype = g_strdup(ctype);
    j->headers = g_strdupv(headers);
    j->prog = prog;
    j->prog_ud = ud;
    g_weak_ref_init(&j->prog_owner, owner);
    add_waiter(j, owner, fn, ud);
    start(j);
    job_unref(j);
}
