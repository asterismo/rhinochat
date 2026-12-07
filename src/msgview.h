/*
 * RhinoChat - msgview.h: vista de mensajes con globos (estilo Delta Chat)
 * sobre un fondo configurable (color o imagen fija).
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
} MsgItem;

typedef enum { MSG_INFO, MSG_ERROR } MsgInfoKind;

typedef void (*MsgAvatarFn)(const char *key, gpointer ud);

MsgView *msgview_new(void);
GtkWidget *msgview_widget(MsgView *mv);  /* se destruye con el widget */
void msgview_set_group(MsgView *mv, gboolean group); /* fondo más claro */
void msgview_set_avatar_cb(MsgView *mv, MsgAvatarFn fn, gpointer ud);
void msgview_add(MsgView *mv, const MsgItem *m);
void msgview_info(MsgView *mv, const char *text, MsgInfoKind kind);
void msgview_avatar_changed(MsgView *mv, const char *key);
void msgview_apply_style(MsgView *mv);   /* relee el fondo de las preferencias */
void msgview_scroll_end(MsgView *mv);

/* fondo por defecto (también lo usa el diálogo de preferencias) */
#define MSGVIEW_DEFAULT_BG  "#e2e2e2"   /* sólo para el selector de color */
#define MSGVIEW_DEFAULT_OUT "#d6e8f7"   /* celeste pastel */

#endif
