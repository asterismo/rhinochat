/*
 * RhinoChat - search.h: buscar en el historial (un chat o todos).
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef RHINO_SEARCH_H
#define RHINO_SEARCH_H

/* Abre la ventana de búsqueda. peer: limitar a ese chat (o NULL = todos). */
void search_window_show(const char *peer);

/* Markup Pango de text con las palabras de query resaltadas (sin
 * importar mayúsculas ni tildes). Libre con g_free. */
char *search_highlight(const char *text, const char *query);

#endif
