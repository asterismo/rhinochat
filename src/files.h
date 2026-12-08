/*
 * RhinoChat - files.h: dónde quedan los adjuntos. Cada chat y cada grupo
 * tiene su carpeta (~/RhinoChat/<dirección>/ por defecto) y cada archivo
 * se llama "AAAA-MM-DD_nombre-original.ext", para encontrarlo después
 * desde la galería o desde CrowFiler.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef RHINO_FILES_H
#define RHINO_FILES_H

#include <glib.h>

void files_init(void);                  /* después de store_init() */
char *files_root(void);                 /* carpeta de archivos (g_free) */
/* cambia la carpeta; mueve la vieja si se puede. FALSE + error si no. */
gboolean files_set_root(const char *dir, char **error);
char *files_chat_dir(const char *peer); /* carpeta de un chat (g_free) */

/* el adjunto url llegó (o se mandó) en peer en el momento ts: le reserva
   su lugar en la carpeta del chat (si ya estaba bajado en la caché vieja,
   lo mueve ahí) */
void files_assign(const char *url, const char *peer, gint64 ts);
char *files_path(const char *url);      /* ruta asignada o NULL (g_free) */

/* una sola vez: ordena en carpetas los adjuntos bajados antes */
void files_migrate(void);

/* abre una carpeta en CrowFiler (o en el administrador del sistema) */
void files_open_folder(const char *dir);

#endif
