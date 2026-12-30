/*
 * RhinoChat - msgview.h: vista de mensajes con globos (estilo Delta Chat)
 * sobre un fondo configurable (color o imagen fija).
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef RHINO_MSGVIEW_H
#define RHINO_MSGVIEW_H

#include <gtk/gtk.h>

typedef struct _MsgView MsgView;

typedef struct {
    gboolean outgoing;
    gint64 ts;
    const char *key;      /* jid o "sala/apodo": avatar y color */
    const char *name;     /* nombre a mostrar */
    const char *body;
    gboolean show_name;   /* en grupos: nombre arriba del globo */
    gboolean history;     /* cargado del historial */
    gboolean priv;        /* mensaje privado dentro de un grupo */
    const char *ref;      /* identifica el mensaje (correcciones, recibos) */
    int status;           /* enviados: 0 enviado, 1 recibido, 2 leído */
    gboolean edited;      /* corregido (XEP-0308) */
    gboolean autoload;    /* adjuntos: bajarlos solos (remitente conocido) */
    int encryption;       /* CORE_ENC_*: candado al lado de la hora */
    gboolean mark;        /* resultado de una búsqueda: ver scroll_to_mark */
    gboolean retracted;   /* borrado para todos: sólo el aviso */
} MsgItem;

/* candado dibujado (no depende del tema de íconos ni de fuentes con
   emoji). closed: cerrado/abierto; rgb: color. */
GdkPixbuf *msgview_lock_pixbuf(int size, gboolean closed, double r, double g,
                               double b);

typedef enum { MSG_INFO, MSG_ERROR } MsgInfoKind;

typedef void (*MsgAvatarFn)(const char *key, gpointer ud);

MsgView *msgview_new(void);
/* el usuario llegó arriba de todo: para pedir mensajes anteriores */
typedef void (*MsgTopFn)(MsgView *mv, gpointer ud);
void msgview_set_top_cb(MsgView *mv, MsgTopFn fn, gpointer ud);
void msgview_keep_position(MsgView *mv);   /* antes de recargar */
void msgview_set_max_rows(MsgView *mv, int n);
gboolean msgview_theme_is_dark(void);
gboolean msgview_take_restyle(MsgView *mv);
GtkWidget *msgview_widget(MsgView *mv);  /* se destruye con el widget */
void msgview_set_group(MsgView *mv, gboolean group); /* fondo más claro */
void msgview_set_avatar_cb(MsgView *mv, MsgAvatarFn fn, gpointer ud);
/* menú de un globo (clic derecho): para agregar Editar, Borrar, etc. */
typedef void (*MsgMenuFn)(GtkMenuShell *menu, const char *ref, gboolean outgoing,
                          const char *text, gpointer ud);
void msgview_set_menu_cb(MsgView *mv, MsgMenuFn fn, gpointer ud);
/* lo llama media.c desde el menú de un adjunto */
void msgview_fill_menu(MsgView *mv, GtkWidget *content, GtkMenuShell *menu);
/* el globo pasa a "se borró este mensaje" */
gboolean msgview_retract(MsgView *mv, const char *ref);
/* quitar el globo */
gboolean msgview_remove(MsgView *mv, const char *ref);
void msgview_add(MsgView *mv, const MsgItem *m);
/* corrige el texto del mensaje ref; new_ref (opcional) pasa a apuntar al
   mismo globo. FALSE si el mensaje no está en la vista. */
gboolean msgview_correct(MsgView *mv, const char *ref, const char *new_ref,
                         const char *body);
/* marca recibido/leído; upto: también los enviados anteriores */
void msgview_set_status(MsgView *mv, const char *ref, int status,
                        gboolean upto);
void msgview_info(MsgView *mv, const char *text, MsgInfoKind kind);
gboolean msgview_set_reactions(MsgView *mv, const char *ref, const char *text,
                               const char *tooltip);
void msgview_avatar_changed(MsgView *mv, const char *key);
void msgview_apply_style(MsgView *mv);   /* relee el fondo de las preferencias */
void msgview_scroll_end(MsgView *mv);
/* resaltar estas palabras en los mensajes que se agreguen después */
void msgview_set_highlight(MsgView *mv, const char *query);
/* mostrar centrado el mensaje agregado con mark = TRUE */
void msgview_scroll_to_mark(MsgView *mv);
/* liberar los globos de una pestaña que no se mira (se ignora lo que se
   agregue hasta msgview_wake; después hay que recargar el historial) */
void msgview_sleep(MsgView *mv);
gboolean msgview_asleep(MsgView *mv);
void msgview_wake(MsgView *mv);
/* bajar los adjuntos que esperaban un clic (el remitente ahora es contacto) */
void msgview_load_media(MsgView *mv);

/* fondo por defecto (también lo usa el diálogo de preferencias) */
#define MSGVIEW_DEFAULT_BG  "#e2e2e2"   /* sólo para el selector de color */
#define MSGVIEW_DEFAULT_OUT "#d6e8f7"   /* celeste pastel */
#define MSGVIEW_DEFAULT_OUT_DARK "#2b4c6b"  /* azul apagado, con tema oscuro */

/* texto con los enlaces http(s) marcados para un GtkLabel, y el
   manejador de "activate-link" que los abre en el navegador */
char *msgview_linkify(const char *text);
gboolean msgview_on_link(GtkLabel *l, const char *uri, gpointer ud);

#endif
