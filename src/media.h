/*
 * RhinoChat - media.h: adjuntos dentro de los globos. Imágenes y GIF
 * animados (que se mueven solos), audios que se escuchan ahí mismo
 * (GStreamer) y una tarjeta para el resto de los archivos.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef RHINO_MEDIA_H
#define RHINO_MEDIA_H

#include <gtk/gtk.h>

typedef enum {
    MEDIA_NONE,     /* texto común */
    MEDIA_IMAGE,
    MEDIA_AUDIO,
    MEDIA_VIDEO,
    MEDIA_FILE
} MediaKind;

void media_init(int *argc, char ***argv);
void media_shutdown(void);

/* ¿el mensaje es sólo el enlace a un archivo? (así mandan los adjuntos
   Conversations, Dino, Gajim y RhinoChat) */
MediaKind media_kind(const char *body);
char *media_name(const char *url);          /* nombre del archivo, g_free */
/* texto corto para listas ("Audio", "Imagen", "Archivo: x.pdf") o NULL */
char *media_preview(const char *body);

/* widget para poner dentro del globo. autoload: bajarlo solo (si no, se
   muestra un botón "Descargar"). */
GtkWidget *media_widget(const char *url, MediaKind kind, gboolean autoload);

/* baja los adjuntos que esperaban un clic dentro de root (p.ej. cuando
   alguien pasa a ser contacto) */
void media_load_pending(GtkWidget *root);

/* ¿está sonando un audio dentro de root? */
gboolean media_playing_in(GtkWidget *root);

/* abrir un archivo local con la aplicación del sistema */
void media_open_path(const char *path);
/* "Guardar como" común: devuelve la ruta elegida (g_free) o NULL */
char *media_ask_save_path(GtkWindow *parent, const char *title, const char *name);
gboolean media_copy_to(GtkWindow *parent, const char *src, const char *dst);

#endif
