#!/bin/sh
# install.sh - compila e instala RhinoChat (Santiago Roland Alvarez (@asterismo))
#
#   ./install.sh                  compila e instala en /usr/local
#   ./install.sh --prefix /usr    instala en otro lugar
#   ./install.sh --deps           antes instala las dependencias que falten
#                                 (Debian/Ubuntu con apt; Slackware con los
#                                 SlackBuilds de slackbuild/)
#   ./install.sh --package        Slackware: arma un paquete con el SlackBuild
#                                 y lo instala con upgradepkg (se quita con
#                                 removepkg o con ./uninstall.sh)
#   ./install.sh --help
#
# Pide la contraseña de root (sudo o su) solo para el paso de instalar.
# Funciona en Slackware 15.0 de 32 y 64 bits y en Debian/Ubuntu.

set -e
cd "$(dirname "$0")"

# ---- datos de esta app -------------------------------------------------
APP=rhinochat
NAME=RhinoChat
PC_DEPS="gtk+-2.0 libstrophe sqlite3 libcurl gstreamer-1.0 gstreamer-pbutils-1.0 libcrypto fontconfig"
DEB_PKGS="build-essential pkg-config gettext libgtk2.0-dev libstrophe-dev libsqlite3-dev libcurl4-openssl-dev libgstreamer1.0-dev libgstreamer-plugins-base1.0-dev gstreamer1.0-plugins-good gstreamer1.0-libav libssl-dev"
SLACK_SBO="libstrophe"        # lo que Slackware 15.0 no trae (SlackBuilds)
MENU="Internet"
# ------------------------------------------------------------------------

PREFIX=/usr/local
WANT_DEPS=no
WANT_PKG=no

say() { printf '%s\n' "$*"; }
die() { printf '\nError: %s\n' "$*" >&2; exit 1; }

usage() {
    sed -n '3,16p' "$0" | sed 's/^# \{0,1\}//'
    exit 0
}

while [ $# -gt 0 ]; do
    case "$1" in
        --prefix)   [ -n "$2" ] || die "--prefix necesita una carpeta"; PREFIX=$2; shift ;;
        --prefix=*) PREFIX=${1#--prefix=} ;;
        --deps)     WANT_DEPS=yes ;;
        --package)  WANT_PKG=yes ;;
        -h|--help)  usage ;;
        *)          die "opción desconocida: $1 (ver --help)" ;;
    esac
    shift
done

# Ejecuta un comando como root: directo, con sudo o con su.
quote() {
    for a; do printf "'%s' " "$(printf '%s' "$a" | sed "s/'/'\\\\''/g")"; done
}
as_root() {
    if [ "$(id -u)" -eq 0 ]; then
        "$@"
    elif command -v sudo >/dev/null 2>&1; then
        sudo "$@"
    else
        say "Hace falta la contraseña de root:"
        su -c "$(quote "$@")"
    fi
}

if [ -f /etc/slackware-version ]; then
    DISTRO=slackware
elif [ -f /etc/debian_version ] || command -v apt-get >/dev/null 2>&1; then
    DISTRO=debian
else
    DISTRO=otro
fi
ARCH=$(uname -m)
say "== $NAME: instalación en $DISTRO ($ARCH), destino $PREFIX"

# ---- herramientas ------------------------------------------------------
for t in make pkg-config; do
    command -v $t >/dev/null 2>&1 || MISSING_TOOLS="$MISSING_TOOLS $t"
done
command -v "${CC:-gcc}" >/dev/null 2>&1 || command -v cc >/dev/null 2>&1 || MISSING_TOOLS="$MISSING_TOOLS gcc"

# ---- dependencias ------------------------------------------------------
missing_pc() {
    MISSING=
    for p in $PC_DEPS; do
        pkg-config --exists "$p" 2>/dev/null || MISSING="$MISSING $p"
    done
}
missing_pc

if [ -n "$MISSING_TOOLS$MISSING" ]; then
    say "Faltan:$MISSING_TOOLS$MISSING"
    case "$DISTRO" in
    debian)
        if [ $WANT_DEPS = yes ]; then
            as_root apt-get update
            as_root apt-get install -y $DEB_PKGS
        else
            say ""
            say "En Debian/Ubuntu se instalan con:"
            say "    sudo apt install $DEB_PKGS"
            say "o volviendo a correr:  ./install.sh --deps"
            exit 1
        fi ;;
    slackware)
        if [ -n "$MISSING_TOOLS" ]; then
            die "faltan herramientas de compilación ($MISSING_TOOLS): están en la serie d de Slackware"
        fi
        if [ -n "$SLACK_SBO" ] && [ $WANT_DEPS = yes ]; then
            as_root sh slackbuild/build-all.sh --deps-only
        elif [ -n "$SLACK_SBO" ]; then
            say ""
            say "Slackware 15.0 trae todo salvo: $SLACK_SBO"
            say "Se compila e instala con su SlackBuild (incluido en slackbuild/deps/):"
            say "    ./install.sh --deps"
            exit 1
        else
            die "Slackware 15.0 trae todo lo necesario en la instalación completa; revisá que estén las series l y d"
        fi ;;
    *)
        die "instalá con tu gestor de paquetes los equivalentes a:$MISSING (con sus archivos de desarrollo)" ;;
    esac
    missing_pc
    [ -z "$MISSING" ] || die "siguen faltando:$MISSING"
fi

command -v msgfmt >/dev/null 2>&1 || say "Aviso: sin msgfmt (gettext-tools en Slackware, gettext en Debian) la app queda solo en inglés."

# ---- compilar e instalar -----------------------------------------------
if [ $WANT_PKG = yes ]; then
    [ $DISTRO = slackware ] || die "--package es para Slackware; en otros sistemas usá ./install.sh solo"
    as_root sh slackbuild/build-all.sh --app-only
    say ""
    say "Listo: $NAME quedó instalado como paquete de Slackware (removepkg $APP lo quita)."
    exit 0
fi

JOBS=$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 1)
make -j"$JOBS" PREFIX="$PREFIX"

if [ -w "$PREFIX" ] || { [ ! -e "$PREFIX" ] && [ -w "$(dirname "$PREFIX")" ]; }; then
    make install PREFIX="$PREFIX"
else
    as_root make install PREFIX="$PREFIX"
fi
printf '%s\n' "$PREFIX" > .installed-prefix

say ""
say "Listo: $NAME quedó en $PREFIX/bin/$APP"
say "Está en el menú, en $MENU. Para desinstalar: ./uninstall.sh"
