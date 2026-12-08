#!/bin/sh
# build-all.sh - arma e instala RhinoChat como paquete de Slackware 15.0
# (32 o 64 bits), junto con las dependencias que Slackware no trae.
#
#   sh slackbuild/build-all.sh               dependencias + RhinoChat
#   sh slackbuild/build-all.sh --deps-only   solo las dependencias
#   sh slackbuild/build-all.sh --app-only    solo RhinoChat
#   sh slackbuild/build-all.sh --rebuild     rehace también las dependencias
#                                            que ya estén instaladas
#
# Hay que correrlo como root. Lo usa ./install.sh --deps / --package.
# Cada dependencia está en deps/NOMBRE/ con su SlackBuild y su .info, como
# en SlackBuilds.org: se baja la fuente, se verifica el md5, se compila y
# se instala con upgradepkg --install-new. Los paquetes quedan en $OUTPUT
# (por defecto /tmp).

set -e
cd "$(dirname "$0")"
SB=$(pwd)
TOP=$(dirname "$SB")
APP=rhinochat
NAME=RhinoChat

DO_DEPS=yes
DO_APP=yes
REBUILD=no
for a; do
    case "$a" in
        --deps-only) DO_APP=no ;;
        --app-only)  DO_DEPS=no ;;
        --rebuild)   REBUILD=yes ;;
        -h|--help)   sed -n '3,15p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        *) echo "opción desconocida: $a" >&2; exit 1 ;;
    esac
done

[ "$(id -u)" -eq 0 ] || { echo "build-all.sh: hay que correrlo como root" >&2; exit 1; }
[ -x /sbin/makepkg ] || { echo "build-all.sh: esto es para Slackware (falta /sbin/makepkg)" >&2; exit 1; }

OUTPUT=${OUTPUT:-/tmp}
TMP=${TMP:-/tmp/SBo}
export OUTPUT TMP
mkdir -p "$OUTPUT" "$TMP"

# ¿hay un paquete instalado con ese nombre exacto?
installed() {
    for d in /var/lib/pkgtools/packages /var/log/packages; do
        [ -d "$d" ] || continue
        for f in "$d"/"$1"-*; do
            [ -e "$f" ] || continue
            n=${f##*/}; n=${n%-*-*-*}
            [ "$n" = "$1" ] && return 0
        done
    done
    return 1
}

fetch() {   # fetch URL ARCHIVO
    if command -v wget >/dev/null 2>&1; then
        wget -O "$2" "$1"
    else
        curl -fL -o "$2" "$1"
    fi
}

build_pkg() {   # build_pkg CARPETA  (corre el SlackBuild e instala el paquete)
    ( cd "$1" && sh ./"$PRGNAM".SlackBuild )
    P=$(cd "$1" && PRINT_PACKAGE_NAME=1 sh ./"$PRGNAM".SlackBuild)
    /sbin/upgradepkg --install-new --reinstall "$OUTPUT/$P"
}

if [ $DO_DEPS = yes ] && [ -d "$SB/deps" ]; then
    for dir in "$SB"/deps/*/; do
        dep=$(basename "$dir")
        [ -f "$dir/$dep.info" ] || continue
        (
        PRGNAM='' VERSION='' DOWNLOAD='' MD5SUM='' DOWNLOAD_x86_64='' MD5SUM_x86_64=''
        # shellcheck disable=SC1090
        . "$dir/$dep.info"
        if [ $REBUILD = no ] && installed "$PRGNAM"; then
            echo "== $PRGNAM ya está instalado"
            exit 0
        fi
        if [ "$(uname -m)" = x86_64 ] && [ -n "$DOWNLOAD_x86_64" ]; then
            DOWNLOAD=$DOWNLOAD_x86_64; MD5SUM=$MD5SUM_x86_64
        fi
        echo "== $PRGNAM $VERSION: bajando la fuente"
        f="$dir/${DOWNLOAD##*/}"
        [ -f "$f" ] || fetch "$DOWNLOAD" "$f"
        sum=$(md5sum "$f" | cut -d' ' -f1)
        if [ "$sum" != "$MD5SUM" ]; then
            echo "md5 incorrecto en $f ($sum, se esperaba $MD5SUM)" >&2
            rm -f "$f"
            exit 1
        fi
        echo "== $PRGNAM $VERSION: compilando"
        build_pkg "$dir"
        )
    done
fi

if [ $DO_APP = yes ]; then
    VERSION=$(sed -n 's/^VERSION *= *//p' "$TOP/Makefile")
    PRGNAM=$APP
    echo "== $NAME $VERSION: armando la fuente"
    SRC=$TMP/src-$APP
    rm -rf "$SRC"
    mkdir -p "$SRC/$APP-$VERSION"
    ( cd "$TOP" && tar cf - --exclude=.git --exclude='*.o' --exclude=./locale \
        --exclude=./$APP --exclude='*.tar.gz' --exclude=./.installed-prefix . ) \
        | ( cd "$SRC/$APP-$VERSION" && tar xf - )
    tar -C "$SRC" -czf "$SRC/$APP-$VERSION.tar.gz" "$APP-$VERSION"
    echo "== $NAME $VERSION: compilando el paquete"
    export VERSION
    SRCTAR="$SRC/$APP-$VERSION.tar.gz"
    export SRCTAR
    build_pkg "$SB"
    rm -rf "$SRC"
    echo "== Listo: $NAME $VERSION instalado (removepkg $APP lo quita)"
fi
