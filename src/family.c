/* family.c - la familia Sculptor Astro Soft: un diálogo con los cinco
 * programas, para abrir los que estén instalados o ir a su página.
 *
 * Es el mismo archivo (con family.h) en LynxView, RhinoChat, PelicanMail,
 * OtterNews y CrowFiler. Trae sus propias traducciones, así no depende del
 * catálogo de gettext de cada programa.
 *
 * Copyright (C) 2026 Sculptor Astro Soft
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include "family.h"

typedef struct {
    const char *bin;     /* nombre del ejecutable y del ícono */
    const char *name;
    const char *url;
} Member;

static const Member members[] = {
    { "lynxview",    "LynxView",    "https://github.com/asterismo/lynxview" },
    { "rhinochat",   "RhinoChat",   "https://github.com/asterismo/rhinochat" },
    { "pelicanmail", "PelicanMail", "https://github.com/asterismo/pelicanmail" },
    { "otternews",   "OtterNews",   "https://github.com/asterismo/otternews" },
    { "crowfiler",   "CrowFiler",   "https://github.com/asterismo/crowfiler" },
};
#define N_MEMBERS ((int)G_N_ELEMENTS(members))

enum { T_TITLE, T_MENU, T_INTRO, T_OPEN, T_WEB, T_SELF, T_MISSING, T_FAIL, T_DESC };
#define N_TEXTS (T_DESC + N_MEMBERS)

typedef struct {
    const char *lang;
    const char *t[N_TEXTS];
} Texts;

static const Texts texts[] = {
    { "es", {
        "La familia Sculptor Astro Soft",
        "La _familia Sculptor Astro Soft…",
        "Programas chicos y rápidos en C con GTK+ 2, todos con el mismo aspecto.\n"
        "Andan bien en máquinas viejas y en Slackware 15.0 de 32 bits.",
        "_Abrir", "Página web", "(este programa)", "No está instalado",
        "No se pudo abrir %s",
        "visor de imágenes al estilo IrfanView",
        "mensajería XMPP (Jabber) al estilo Pidgin",
        "correo al estilo Sylpheed, con OpenPGP",
        "grupos de noticias (Usenet/NNTP) leídos como un foro",
        "archivos, a medio camino entre ROX-Filer y PCManFM" } },
    { "pt", {
        "A família Sculptor Astro Soft",
        "A _família Sculptor Astro Soft…",
        "Programas pequenos e rápidos em C com GTK+ 2, todos com a mesma aparência.\n"
        "Funcionam bem em máquinas antigas e no Slackware 15.0 de 32 bits.",
        "_Abrir", "Página web", "(este programa)", "Não está instalado",
        "Não foi possível abrir %s",
        "visualizador de imagens no estilo do IrfanView",
        "mensagens XMPP (Jabber) no estilo do Pidgin",
        "e-mail no estilo do Sylpheed, com OpenPGP",
        "grupos de notícias (Usenet/NNTP) lidos como um fórum",
        "gerenciador de arquivos entre o ROX-Filer e o PCManFM" } },
    { "fr", {
        "La famille Sculptor Astro Soft",
        "La _famille Sculptor Astro Soft…",
        "Des petits programmes rapides en C avec GTK+ 2, tous avec le même aspect.\n"
        "Ils tournent bien sur les vieilles machines et sur Slackware 15.0 en 32 bits.",
        "_Ouvrir", "Site web", "(ce programme)", "Non installé",
        "Impossible d'ouvrir %s",
        "visionneuse d'images à la IrfanView",
        "messagerie XMPP (Jabber) à la Pidgin",
        "courrier à la Sylpheed, avec OpenPGP",
        "groupes de discussion (Usenet/NNTP) lus comme un forum",
        "gestionnaire de fichiers entre ROX-Filer et PCManFM" } },
    { "it", {
        "La famiglia Sculptor Astro Soft",
        "La _famiglia Sculptor Astro Soft…",
        "Programmi piccoli e veloci in C con GTK+ 2, tutti con lo stesso aspetto.\n"
        "Funzionano bene su macchine vecchie e su Slackware 15.0 a 32 bit.",
        "_Apri", "Sito web", "(questo programma)", "Non installato",
        "Impossibile aprire %s",
        "visualizzatore di immagini in stile IrfanView",
        "messaggistica XMPP (Jabber) in stile Pidgin",
        "posta in stile Sylpheed, con OpenPGP",
        "newsgroup (Usenet/NNTP) letti come un forum",
        "gestore di file tra ROX-Filer e PCManFM" } },
    { "de", {
        "Die Sculptor-Astro-Soft-Familie",
        "Die Sculptor-Astro-Soft-_Familie…",
        "Kleine, schnelle Programme in C mit GTK+ 2, alle im gleichen Stil.\n"
        "Sie laufen gut auf alten Rechnern und auf Slackware 15.0 mit 32 Bit.",
        "Ö_ffnen", "Webseite", "(dieses Programm)", "Nicht installiert",
        "%s konnte nicht geöffnet werden",
        "Bildbetrachter im Stil von IrfanView",
        "XMPP-Messenger (Jabber) im Stil von Pidgin",
        "E-Mail im Stil von Sylpheed, mit OpenPGP",
        "Newsgroups (Usenet/NNTP), gelesen wie ein Forum",
        "Dateimanager zwischen ROX-Filer und PCManFM" } },
    { "en", {   /* el último: también es el de respaldo */
        "The Sculptor Astro Soft family",
        "The Sculptor Astro Soft _Family…",
        "Small, fast programs in C with GTK+ 2, all with the same look.\n"
        "They run well on old machines and on 32-bit Slackware 15.0.",
        "_Open", "Web page", "(this program)", "Not installed",
        "Could not open %s",
        "image viewer in the style of IrfanView",
        "XMPP (Jabber) messaging in the style of Pidgin",
        "e-mail in the style of Sylpheed, with OpenPGP",
        "newsgroups (Usenet/NNTP) read like a forum",
        "file manager between ROX-Filer and PCManFM" } },
};

static const char *
tr(int key)
{
    static const Texts *cur;

    if (!cur) {
        const char *const *langs = g_get_language_names();
        int i, j;
        cur = &texts[G_N_ELEMENTS(texts) - 1];
        for (i = 0; langs[i] && cur == &texts[G_N_ELEMENTS(texts) - 1]; i++) {
            if (g_str_equal(langs[i], "C") || g_str_equal(langs[i], "POSIX"))
                break;
            for (j = 0; j < (int)G_N_ELEMENTS(texts); j++)
                if (strncmp(langs[i], texts[j].lang, 2) == 0) {
                    cur = &texts[j];
                    break;
                }
        }
    }
    return cur->t[key];
}

const char *
family_menu_label(void)
{
    return tr(T_MENU);
}

static void
on_open(GtkButton *b, gpointer data)
{
    const Member *m = data;
    char         *argv[] = { (char *)m->bin, NULL };
    GError       *err = NULL;

    if (!g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, &err)) {
        GtkWidget *top = gtk_widget_get_toplevel(GTK_WIDGET(b));
        GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(top), GTK_DIALOG_MODAL,
                                              GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE,
                                              tr(T_FAIL), m->name);
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", err->message);
        gtk_dialog_run(GTK_DIALOG(d));
        gtk_widget_destroy(d);
        g_error_free(err);
    }
}

static GtkWidget *
member_icon(const Member *m)
{
    GdkPixbuf *pix = gtk_icon_theme_load_icon(gtk_icon_theme_get_default(), m->bin, 48,
                                              GTK_ICON_LOOKUP_FORCE_SIZE, NULL);
    GtkWidget *img;

    if (!pix)   /* no instalado: un ícono genérico del tema */
        return gtk_image_new_from_icon_name("application-x-executable", GTK_ICON_SIZE_DIALOG);
    img = gtk_image_new_from_pixbuf(pix);
    g_object_unref(pix);
    return img;
}

void
family_show(GtkWindow *parent, const char *self)
{
    GtkWidget *d, *vbox, *intro, *table;
    int        i;

    d = gtk_dialog_new_with_buttons(tr(T_TITLE), parent,
                                    GTK_DIALOG_DESTROY_WITH_PARENT | GTK_DIALOG_NO_SEPARATOR,
                                    GTK_STOCK_CLOSE, GTK_RESPONSE_CLOSE, NULL);
    gtk_window_set_resizable(GTK_WINDOW(d), FALSE);
    vbox = gtk_dialog_get_content_area(GTK_DIALOG(d));
    gtk_container_set_border_width(GTK_CONTAINER(d), 6);
    gtk_box_set_spacing(GTK_BOX(vbox), 10);

    intro = gtk_label_new(tr(T_INTRO));
    gtk_misc_set_alignment(GTK_MISC(intro), 0, 0.5);
    gtk_misc_set_padding(GTK_MISC(intro), 6, 6);
    gtk_box_pack_start(GTK_BOX(vbox), intro, FALSE, FALSE, 0);

    table = gtk_table_new(N_MEMBERS, 4, FALSE);
    gtk_table_set_row_spacings(GTK_TABLE(table), 6);
    gtk_table_set_col_spacings(GTK_TABLE(table), 12);
    gtk_container_set_border_width(GTK_CONTAINER(table), 6);
    gtk_box_pack_start(GTK_BOX(vbox), table, TRUE, TRUE, 0);

    for (i = 0; i < N_MEMBERS; i++) {
        const Member *m = &members[i];
        gboolean      is_self = self && g_str_equal(self, m->bin);
        char         *path = g_find_program_in_path(m->bin);
        char         *markup;
        GtkWidget    *label, *open, *web;

        gtk_table_attach(GTK_TABLE(table), member_icon(m), 0, 1, i, i + 1,
                         GTK_FILL, GTK_FILL, 0, 0);

        markup = g_markup_printf_escaped("<b>%s</b> %s\n<small>%s</small>", m->name,
                                         is_self ? tr(T_SELF) : "", tr(T_DESC + i));
        label = gtk_label_new(NULL);
        gtk_label_set_markup(GTK_LABEL(label), markup);
        gtk_misc_set_alignment(GTK_MISC(label), 0, 0.5);
        g_free(markup);
        gtk_table_attach(GTK_TABLE(table), label, 1, 2, i, i + 1,
                         GTK_EXPAND | GTK_FILL, GTK_FILL, 0, 0);

        open = gtk_button_new_with_mnemonic(tr(T_OPEN));
        if (is_self || !path) {
            gtk_widget_set_sensitive(open, FALSE);
            if (!path)
                gtk_widget_set_tooltip_text(open, tr(T_MISSING));
        } else {
            g_signal_connect(open, "clicked", G_CALLBACK(on_open), (gpointer)m);
        }
        gtk_table_attach(GTK_TABLE(table), open, 2, 3, i, i + 1, GTK_FILL, GTK_SHRINK, 0, 0);

        web = gtk_link_button_new_with_label(m->url, tr(T_WEB));
        gtk_widget_set_tooltip_text(web, m->url);
        gtk_table_attach(GTK_TABLE(table), web, 3, 4, i, i + 1, GTK_FILL, GTK_SHRINK, 0, 0);
        g_free(path);
    }

    g_signal_connect(d, "response", G_CALLBACK(gtk_widget_destroy), NULL);
    gtk_widget_show_all(d);
}
