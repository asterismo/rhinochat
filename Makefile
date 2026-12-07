# RhinoChat - cliente XMPP liviano (GTK2 + libstrophe)
# Compila igual en Slackware 15 de 32 (i586/i686) y 64 bits.

PREFIX  ?= /usr
BINDIR  ?= $(PREFIX)/bin
DATADIR ?= $(PREFIX)/share
DESTDIR ?=

CC      ?= gcc
PKGS     = gtk+-2.0 libstrophe sqlite3 libcurl gstreamer-1.0 gstreamer-pbutils-1.0
CFLAGS  ?= -O2 -g
# flags propias aparte, para que CFLAGS="..." desde un SlackBuild no las pise
ALL_CFLAGS = $(CFLAGS) -std=gnu99 -Wall -Wextra -Wno-deprecated-declarations \
           -DGLIB_VERSION_MIN_REQUIRED=GLIB_VERSION_2_66 \
           -DGLIB_VERSION_MAX_ALLOWED=GLIB_VERSION_2_66 \
           -DRHINO_DATADIR=\"$(DATADIR)\" \
           $(shell pkg-config --cflags $(PKGS))
ALL_LIBS = $(shell pkg-config --libs $(PKGS)) -lm $(LDLIBS)

# Si falta alguna dependencia, avisar claro antes de compilar
# (si no, pkg-config falla entero y el error aparece en un header de GLib)
ifeq ($(filter clean dist,$(MAKECMDGOALS)),)
MISSING := $(shell for p in $(PKGS); do pkg-config --exists $$p || printf '%s ' $$p; done)
ifneq ($(strip $(MISSING)),)
$(error Falta: $(MISSING)-- en Slackware 15 todo viene incluido salvo libstrophe, que se instala desde SlackBuilds.org (libraries/libstrophe); ver README)
endif
endif

SRC = src/main.c src/core.c src/core_pep.c src/core_muc.c src/core_upload.c src/store.c \
      src/avatar.c src/msgview.c src/ui_buddy.c src/ui_chat.c \
      src/ui_dialogs.c src/ui_profile.c src/ui_groupadmin.c \
      src/http.c src/media.c src/viewer.c
OBJ = $(SRC:.c=.o)
HDR = src/core.h src/core_priv.h src/store.h src/ui.h src/avatar.h src/msgview.h

all: rhinochat

rhinochat: $(OBJ)
	$(CC) $(LDFLAGS) -o $@ $(OBJ) $(ALL_LIBS)

%.o: %.c $(HDR)
	$(CC) $(ALL_CFLAGS) -c -o $@ $<

install: rhinochat
	install -Dm755 rhinochat $(DESTDIR)$(BINDIR)/rhinochat
	install -Dm644 data/rhinochat.desktop $(DESTDIR)$(DATADIR)/applications/rhinochat.desktop
	install -Dm644 data/rhinochat.svg $(DESTDIR)$(DATADIR)/icons/hicolor/scalable/apps/rhinochat.svg
	for s in 16 22 24 32 48 64 128 256; do \
	  install -Dm644 data/icons/rhinochat-$$s.png \
	    $(DESTDIR)$(DATADIR)/icons/hicolor/$${s}x$${s}/apps/rhinochat.png; \
	done

clean:
	rm -f rhinochat $(OBJ)

.PHONY: all install clean

VERSION = 0.2.0
dist: clean
	mkdir -p /tmp/rhinochat-$(VERSION)
	cp -r Makefile README.md COPYING src data slackbuild /tmp/rhinochat-$(VERSION)/
	tar -C /tmp -czf rhinochat-$(VERSION).tar.gz rhinochat-$(VERSION)
	rm -rf /tmp/rhinochat-$(VERSION)

.PHONY: dist
