#ifndef RHINO_EMOJI_H
#define RHINO_EMOJI_H

#include <gtk/gtk.h>

/* Carga la fuente de emojis a color que trae RhinoChat (Noto Color
 * Emoji) en fontconfig, sólo para este proceso. Antes de gtk_init(). */
void emoji_init(void);

/* Envuelve los emojis de un texto ya en markup Pango con
 * <span font_family="…"> para que salgan a color. Libre con g_free. */
char *emoji_markup(const char *markup);

/* Cuántos emojis tiene el texto si sólo tiene emojis (y espacios);
 * 0 si tiene cualquier otra cosa. */
int emoji_only_count(const char *text);

/* Marca con la etiqueta "emoji" los emojis de un GtkTextBuffer. */
void emoji_tag_buffer(GtkTextBuffer *b);

/* Selector de emojis desplegado bajo @anchor. Cada emoji elegido llama
 * a @fn; queda abierto hasta Esc o un clic afuera. */
typedef void (*EmojiPickFn)(const char *emoji, gpointer ud);
void emoji_picker_show(GtkWidget *anchor, EmojiPickFn fn, gpointer ud);

#endif
