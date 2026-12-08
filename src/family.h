/* family.h - la familia Sculptor Astro Soft (ver family.c)
 *
 * Copyright (C) 2026 Sculptor Astro Soft
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef SCULPTOR_FAMILY_H
#define SCULPTOR_FAMILY_H

#include <gtk/gtk.h>
#include <gdk/gdkkeysyms.h>

/* Atajo común en los cinco programas: Ayuda → La familia… */
#define FAMILY_ACCEL_KEY  GDK_KEY_F1
#define FAMILY_ACCEL_MODS GDK_CONTROL_MASK

/* Texto del menú, ya traducido ("La _familia Sculptor Astro Soft…"). */
const char *family_menu_label(void);

/* Muestra el diálogo. self: el ejecutable del programa que lo llama
 * ("crowfiler"), para marcarlo como "este programa". */
void family_show(GtkWindow *parent, const char *self);

#endif
