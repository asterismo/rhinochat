# RhinoChat - cliente XMPP liviano (GTK2 + libstrophe)
# Licencia: GPLv3 o posterior
# Compila igual en Slackware 15.0 de 32 (i586/i686) y 64 bits, y en
# Debian/Ubuntu. Ver README.md, o usar ./install.sh, que hace todo.

APP      = rhinochat
VERSION  = 0.3.0

PREFIX  ?= /usr/local
BINDIR  ?= $(PREFIX)/bin
DATADIR ?= $(PREFIX)/share
LOCALEDIR ?= $(DATADIR)/locale
DESTDIR ?=

CC      ?= gcc
PKGS     = gtk+-2.0 libstrophe sqlite3 libcurl gstreamer-1.0 gstreamer-pbutils-1.0 libcrypto fontconfig
CFLAGS  ?= -O2 -g
# flags propias aparte, para que CFLAGS="..." desde un SlackBuild no las pise
ALL_CFLAGS = $(CFLAGS) -std=gnu99 -Wall -Wextra -Wno-deprecated-declarations \
           -DGLIB_VERSION_MIN_REQUIRED=GLIB_VERSION_2_66 \
           -DGLIB_VERSION_MAX_ALLOWED=GLIB_VERSION_2_66 \
           -DRHINO_DATADIR=\"$(DATADIR)\" -DRHINO_LOCALEDIR=\"$(LOCALEDIR)\" \
           -Ithird_party/libomemo-c -Ithird_party/protobuf-c \
           $(shell pkg-config --cflags $(PKGS))
ALL_LIBS = $(shell pkg-config --libs $(PKGS)) -lm $(LDLIBS)

SRC = src/main.c src/core.c src/core_pep.c src/core_muc.c src/core_upload.c src/store.c \
      src/avatar.c src/msgview.c src/ui_buddy.c src/ui_chat.c \
      src/ui_dialogs.c src/ui_profile.c src/ui_groupadmin.c \
      src/http.c src/media.c src/viewer.c src/omemo_store.c src/core_omemo.c src/core_mam.c src/core_block.c src/core_multi.c src/core_api.c src/backup.c src/ui_omemo.c \
      src/emoji.c src/emoji_data.c src/search.c \
      src/files.c src/gallery.c src/tray.c src/notify.c
OBJ = $(SRC:.c=.o)

# OMEMO: libomemo-c y protobuf-c vienen en third_party/ (ver su README) y
# se compilan como biblioteca estática, con sus propias opciones
OMEMO_DIR = third_party/libomemo-c
CURVE_DIR = $(OMEMO_DIR)/curve25519
OMEMO_SRC = $(wildcard $(OMEMO_DIR)/*.c) $(wildcard $(CURVE_DIR)/*.c) \
            $(wildcard $(CURVE_DIR)/ed25519/*.c) \
            $(wildcard $(CURVE_DIR)/ed25519/additions/*.c) \
            $(wildcard $(CURVE_DIR)/ed25519/additions/generalized/*.c) \
            $(wildcard $(CURVE_DIR)/ed25519/nacl_sha512/*.c) \
            $(wildcard $(CURVE_DIR)/ed25519/tests/*.c) \
            third_party/protobuf-c/protobuf-c/protobuf-c.c
OMEMO_OBJ = $(OMEMO_SRC:.c=.o)
OMEMO_CFLAGS = $(CFLAGS) -std=gnu99 -w -Ithird_party/protobuf-c -I$(OMEMO_DIR) \
           -I$(CURVE_DIR) -I$(CURVE_DIR)/ed25519 \
           -I$(CURVE_DIR)/ed25519/nacl_includes -I$(CURVE_DIR)/ed25519/additions \
           -I$(CURVE_DIR)/ed25519/additions/generalized \
           -I$(CURVE_DIR)/ed25519/sha512 -I$(CURVE_DIR)/ed25519/tests
OMEMO_LIB = third_party/libomemo.a
HDR = src/core.h src/core_priv.h src/store.h src/ui.h src/avatar.h src/msgview.h \
      src/i18n.h src/emoji.h src/emoji_data.h src/search.h src/files.h src/gallery.h

ICON_SIZES = 16 22 24 32 48 64 128 256
LOGO_SIZES = 48 64 128 256
LINGUAS   := $(shell cat po/LINGUAS 2>/dev/null)
MO         = $(foreach l,$(LINGUAS),locale/$(l)/LC_MESSAGES/$(APP).mo)
MSGFMT    := $(shell command -v msgfmt 2>/dev/null)

# Si falta alguna dependencia, avisar claro antes de compilar
# (si no, pkg-config falla entero y el error aparece en un header de GLib)
ifeq ($(filter clean dist icons uninstall pot,$(MAKECMDGOALS)),)
MISSING := $(shell for p in $(PKGS); do pkg-config --exists $$p || printf '%s ' $$p; done)
ifneq ($(strip $(MISSING)),)
$(error Falta: $(MISSING)-- Slackware 15.0: todo viene incluido salvo libstrophe (slackbuild/build-all.sh lo compila). Debian/Ubuntu: sudo apt install build-essential pkg-config gettext libgtk2.0-dev libstrophe-dev libsqlite3-dev libcurl4-openssl-dev libgstreamer1.0-dev libgstreamer-plugins-base1.0-dev libssl-dev)
endif
endif

all: $(APP) translations

$(APP): $(OBJ) $(OMEMO_LIB)
	$(CC) $(LDFLAGS) -o $@ $(OBJ) $(OMEMO_LIB) $(ALL_LIBS)

%.o: %.c $(HDR)
	$(CC) $(ALL_CFLAGS) -c -o $@ $<

third_party/%.o: third_party/%.c
	$(CC) $(OMEMO_CFLAGS) -c -o $@ $<

$(OMEMO_LIB): $(OMEMO_OBJ)
	rm -f $@
	$(AR) rcs $@ $(OMEMO_OBJ)

# Traducciones: po/*.po -> locale/LANG/LC_MESSAGES/rhinochat.mo
# (sin msgfmt se compila igual, solo que en inglés)
ifneq ($(MSGFMT),)
translations: $(MO)
else
translations:
	@echo "Aviso: no está msgfmt (paquete gettext-tools en Slackware, gettext en Debian):"
	@echo "       RhinoChat queda solo en inglés."
endif

locale/%/LC_MESSAGES/$(APP).mo: po/%.po
	@mkdir -p $(dir $@)
	$(MSGFMT) --check -o $@ $<

# Rehace la plantilla y actualiza los .po después de cambiar textos
pot:
	xgettext --from-code=UTF-8 --keyword=_ --keyword=N_ --add-comments=TRANSLATORS \
		--package-name=$(APP) --package-version=$(VERSION) \
		--msgid-bugs-address=https://github.com/asterismo/$(APP)/issues \
		-o po/$(APP).pot $(SRC)
	for l in $(LINGUAS); do msgmerge -q -U --backup=none po/$$l.po po/$(APP).pot; done

# Regenera el logo (estilo GNUstep, igual en toda la familia) desde
# data/icons/make_icons.py; necesita rsvg-convert
icons:
	python3 data/icons/make_icons.py

install: all
	install -Dm755 $(APP) $(DESTDIR)$(BINDIR)/$(APP)
	install -Dm644 data/$(APP).desktop $(DESTDIR)$(DATADIR)/applications/$(APP).desktop
	install -Dm644 data/$(APP).svg $(DESTDIR)$(DATADIR)/icons/hicolor/scalable/apps/$(APP).svg
	for s in $(ICON_SIZES); do \
		install -Dm644 data/icons/$(APP)-$$s.png \
			$(DESTDIR)$(DATADIR)/icons/hicolor/$${s}x$${s}/apps/$(APP).png; \
	done
	install -Dm644 data/fonts/NotoColorEmoji.ttf \
		$(DESTDIR)$(DATADIR)/$(APP)/fonts/NotoColorEmoji.ttf
	install -Dm644 data/fonts/OFL.txt $(DESTDIR)$(DATADIR)/$(APP)/fonts/OFL.txt
	install -Dm644 data/sounds/rhinochat-message.wav \
		$(DESTDIR)$(DATADIR)/$(APP)/sounds/rhinochat-message.wav
	for s in $(LOGO_SIZES); do \
		install -Dm644 data/icons/$(APP)-logo-$$s.png \
			$(DESTDIR)$(DATADIR)/icons/hicolor/$${s}x$${s}/apps/$(APP)-logo.png; \
	done
	install -Dm644 data/$(APP)-logo.svg \
		$(DESTDIR)$(DATADIR)/icons/hicolor/scalable/apps/$(APP)-logo.svg
	for m in $(wildcard locale/*/LC_MESSAGES/$(APP).mo); do \
		l=$${m#locale/}; l=$${l%%/*}; \
		install -Dm644 $$m $(DESTDIR)$(LOCALEDIR)/$$l/LC_MESSAGES/$(APP).mo; \
	done
	if [ -z "$(DESTDIR)" ]; then \
		gtk-update-icon-cache -q -t $(DATADIR)/icons/hicolor 2>/dev/null || true; \
		update-desktop-database -q $(DATADIR)/applications 2>/dev/null || true; \
	fi

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/$(APP) \
		$(DESTDIR)$(DATADIR)/applications/$(APP).desktop \
		$(DESTDIR)$(DATADIR)/icons/hicolor/scalable/apps/$(APP).svg \
		$(DESTDIR)$(DATADIR)/icons/hicolor/scalable/apps/$(APP)-logo.svg
	rm -rf $(DESTDIR)$(DATADIR)/$(APP)
	for s in $(ICON_SIZES); do \
		rm -f $(DESTDIR)$(DATADIR)/icons/hicolor/$${s}x$${s}/apps/$(APP).png \
			$(DESTDIR)$(DATADIR)/icons/hicolor/$${s}x$${s}/apps/$(APP)-logo.png; \
	done
	for l in $(LINGUAS); do rm -f $(DESTDIR)$(LOCALEDIR)/$$l/LC_MESSAGES/$(APP).mo; done
	if [ -z "$(DESTDIR)" ]; then \
		gtk-update-icon-cache -q -t $(DATADIR)/icons/hicolor 2>/dev/null || true; \
		update-desktop-database -q $(DATADIR)/applications 2>/dev/null || true; \
	fi

clean:
	rm -f $(APP) $(OBJ) $(OMEMO_OBJ) $(OMEMO_LIB)
	rm -rf locale

dist: clean
	rm -rf /tmp/$(APP)-$(VERSION)
	mkdir -p /tmp/$(APP)-$(VERSION)
	cp -r Makefile README.md COPYING install.sh uninstall.sh src data po slackbuild third_party tools \
		/tmp/$(APP)-$(VERSION)/
	tar -C /tmp -czf $(APP)-$(VERSION).tar.gz $(APP)-$(VERSION)
	rm -rf /tmp/$(APP)-$(VERSION)

.PHONY: all translations pot install uninstall clean dist icons
