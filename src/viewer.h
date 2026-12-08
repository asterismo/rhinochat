/*
 * RhinoChat - viewer.h: visor de imágenes propio (ventana emergente con
 * "Guardar…" y "Cerrar").
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef RHINO_VIEWER_H
#define RHINO_VIEWER_H

#include <gtk/gtk.h>

/* muestra path; url (opcional) da el nombre para guardar. FALSE si no es
   una imagen que GdkPixbuf pueda abrir. */
gboolean viewer_show(GtkWindow *parent, const char *path, const char *url);

#endif
