/*
 * RhinoChat - avatar.h: avatares de contactos y grupos.
 *
 * Caché en ~/.cache/rhinochat/avatars/<sha1> + index.ini (jid -> sha1).
 * Si alguien no tiene avatar se genera un círculo de color con su inicial.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef RHINO_AVATAR_H
#define RHINO_AVATAR_H

#include <gtk/gtk.h>
#include "core.h"

typedef void (*AvatarChangedFn)(const char *bare);

void avatar_init(AvatarChangedFn changed);
void avatar_shutdown(void);

/* nueva referencia (g_object_unref); key = jid (o "sala/apodo"),
   label = texto del que sale la inicial */
GdkPixbuf *avatar_get(const char *key, const char *label, int size);
/* salas: cuadrado con esquinas redondeadas, para distinguirlas */
GdkPixbuf *avatar_get_room(const char *key, const char *label, int size);
/* lo mismo con la insignia de personitas (para las listas) */
GdkPixbuf *avatar_get_room_badge(const char *key, const char *label, int size);
/* copia de base con un globito rojo y el número n (ícono de la bandeja) */
GdkPixbuf *avatar_count_badge(GdkPixbuf *base, int n);
/* con el punto de estado abajo a la derecha (lista de contactos) */
GdkPixbuf *avatar_get_status(const char *key, const char *label, int size,
                             PresenceShow show);
gboolean avatar_has_image(const char *key);

/* íconos de las pestañas de la barra lateral */
typedef enum { SIDE_PERSON, SIDE_PEOPLE, SIDE_OFFLINE } SideIcon;
GdkPixbuf *avatar_close_icon(int size);
GdkPixbuf *avatar_side_icon(SideIcon kind, int size);

/* tono pastel suave y estable para los globos de una persona */
void avatar_pastel_dark(const char *key, double *r, double *g, double *b);
void avatar_pastel(const char *key, double *r, double *g, double *b);
/* color estable para un nombre ("#rrggbb", g_free) */
char *avatar_color(const char *key, double lightness);

/* eventos del núcleo */
void avatar_on_hint(const char *bare, const char *hash, AvatarSource src);
void avatar_on_data(const char *bare, const char *hash, const guchar *data,
                    gsize len);
void avatar_on_vcard(const char *bare, const CoreVCard *v);
/* pide el avatar por PEP una vez por sesión si no lo conocemos */
void avatar_maybe_fetch(const char *bare);

#endif
