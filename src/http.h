/*
 * RhinoChat - http.h: descargas (con caché en disco) y subidas HTTP con
 * libcurl, en hilos aparte. Los resultados se entregan en el hilo de GTK.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef RHINO_HTTP_H
#define RHINO_HTTP_H

#include <glib-object.h>

/* path: archivo descargado (o subido) si salió bien; error: texto si no */
typedef void (*HttpDoneFn)(const char *url, const char *path,
                           const char *error, gpointer ud);
/* frac: 0..1 */
typedef void (*HttpProgressFn)(double frac, gpointer ud);

void http_init(void);
void http_shutdown(void);

/* dónde queda bajada una url: su lugar en la carpeta del chat (files.c)
   o, si no se asignó, ~/.cache/rhinochat/files/<sha1>.<ext> (g_free) */
char *http_cache_path(const char *url);
char *http_legacy_path(const char *url);   /* siempre la de la caché */
gboolean http_is_cached(const char *url);
/* deja un archivo propio en la caché de una url (al subir, para no tener
   que volver a bajar lo que acabamos de mandar) */
void http_cache_put(const char *url, const char *src_path);

/* GET con caché. max_bytes: 0 = sin límite. Si owner se destruye antes
   de terminar, no se llama a fn. Varios pedidos de la misma url
   comparten la descarga. */
void http_fetch(const char *url, gint64 max_bytes, GObject *owner,
                HttpDoneFn fn, gpointer ud);

/* PUT de un archivo (XEP-0363). headers: "Nombre: valor", terminados en
   NULL. Para cancelar basta con destruir owner (p.ej. la fila que muestra
   el progreso): la transferencia se corta y no se llama a fn. */
void http_put(const char *url, const char *file, const char *ctype,
              char **headers, GObject *owner, HttpProgressFn prog,
              HttpDoneFn fn, gpointer ud);

/* cifra src en dst para mandarlo por OMEMO (AES-256-GCM, la marca al
   final); fragment: "#..." sin el '#' para armar el enlace aesgcm://.
   Las descargas de enlaces aesgcm:// se descifran solas. */
gboolean http_encrypt_file(const char *src, const char *dst, char **fragment);

#endif
