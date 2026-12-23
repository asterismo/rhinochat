/* RhinoChat - exportar / importar todo (backup.c) */
#ifndef RHINO_BACKUP_H
#define RHINO_BACKUP_H
#include <gtk/gtk.h>

void backup_export_dialog(GtkWindow *parent);
void backup_import_dialog(GtkWindow *parent);
/* al arrancar, antes de abrir la configuración: pone en su lugar un
   respaldo importado; TRUE si había uno */
gboolean backup_apply_pending(void);

#endif
