/* i18n.h - traducciones con gettext
 *
 * Los textos del código están en inglés; el español y los demás idiomas
 * están en po/. */
#ifndef RHINO_I18N_H
#define RHINO_I18N_H

#include <libintl.h>

#define GETTEXT_PACKAGE "rhinochat"
#define _(s)  gettext(s)
#define N_(s) (s)

#ifndef RHINO_LOCALEDIR
#define RHINO_LOCALEDIR "/usr/share/locale"
#endif

#endif
