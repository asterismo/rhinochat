#!/usr/bin/env python3
# make_icons.py - dibuja los íconos y los logos de la familia Santiago Roland
# Alvarez (@asterismo) (LynxView, RhinoChat, PelicanMail, OtterNews,
# CrowFiler, OwlEdit, DogReader y BatRadio) en estilo GNUstep / WindowMaker y
# genera los SVG y los PNG de este programa.
#
# Es el mismo archivo en los ocho repos, así siguen siendo del mismo juego.
# De cada programa salen dos dibujos:
#   - el ÍCONO (PROGRAMA.svg/.png): lo que hace el programa en grande (la
#     carpeta, el sobre, el globo...) y el animalito chico abajo a la
#     izquierda, asomando por el borde. Es el de la ventana, la barra de
#     tareas, el menú y el dock de WindowMaker: ahí se tiene que entender
#     qué programa es. De 16 a 24 px va sin el animalito (sería una mancha).
#   - el LOGO (PROGRAMA-logo.svg/.png): el animal grande con su objeto. Va
#     en Ayuda → Acerca de y en los README.
# Reglas comunes: lienzo de 64x64, luz arriba a la izquierda y sombra suave
# abajo a la derecha; contorno fino oscuro, degradés cortos y brillos
# blancos. En el logo, el animal de perfil mirando a la derecha y su objeto
# adelante, abajo a la derecha. En el ícono, unos 6 px de aire alrededor,
# como los íconos GNUstep dentro de la baldosa de WindowMaker.
#
# Uso (desde la raíz del proyecto):  make icons
#                               o:  python3 data/icons/make_icons.py [PROGRAMA]
#     python3 data/icons/make_icons.py --hoja hoja.png   los ocho juntos
#                                                       (íconos y logos)
# Necesita rsvg-convert (Slackware: librsvg, en la serie l; Debian/Ubuntu:
# librsvg2-bin) para pasar el SVG a PNG.
#
# Copyright (C) 2026 Santiago Roland Alvarez (@asterismo). Logos: CC BY-SA 4.0
import os
import re

LINE = 'stroke="#1c1c22" stroke-width="1" stroke-linejoin="round"'


def lg(id_, c1, c2, x1=0, y1=0, x2=0, y2=1):
    return (f'<linearGradient id="{id_}" x1="{x1}" y1="{y1}" x2="{x2}" y2="{y2}">'
            f'<stop offset="0" stop-color="{c1}"/><stop offset="1" stop-color="{c2}"/>'
            '</linearGradient>')


def rg(id_, c1, c2, cx=.35, cy=.3, r=.8):
    return (f'<radialGradient id="{id_}" cx="{cx}" cy="{cy}" r="{r}">'
            f'<stop offset="0" stop-color="{c1}"/><stop offset="1" stop-color="{c2}"/>'
            '</radialGradient>')


COMMON = (
    '<filter id="sh" x="-20%" y="-20%" width="140%" height="140%">'
    '<feGaussianBlur stdDeviation="1.6"/></filter>'
    + lg("gloss", "#ffffff", "#ffffff00")
)


def eye(x, y, r=2.6, iris="#1a1a1a", ring="#ffffff"):
    return (f'<circle cx="{x}" cy="{y}" r="{r}" fill="{ring}" {LINE}/>'
            f'<circle cx="{x + .4}" cy="{y + .2}" r="{r * .62}" fill="{iris}"/>'
            f'<circle cx="{x - r * .25}" cy="{y - r * .3}" r="{r * .28}" fill="#fff"/>')


# ---- objetos -----------------------------------------------------------

def folder(x, y, w=24, h=18, rot=-8):
    t = f'transform="rotate({rot} {x + w / 2} {y + h / 2})"'
    return (f'<g {t}>'
            f'<path d="M{x} {y + 3} h{w * .38} l2.5 -3 h{w * .3} l2 3 h{w * .32 - 4.5} v{h - 3} h{-w} z" '
            f'fill="url(#fback)" {LINE}/>'
            f'<path d="M{x - 1.5} {y + 6} h{w + 1} l-1.5 {h - 6} h{-w + 1} z" fill="url(#ffront)" {LINE}/>'
            f'<path d="M{x} {y + 7.2} h{w - 2}" stroke="#fff6c8" stroke-width=".9" opacity=".9"/>'
            '</g>')


FOLDER_DEFS = lg("fback", "#e9b93a", "#b9821a") + lg("ffront", "#ffe58a", "#e7a92c")


def photo(x, y, w=24, h=19, rot=7):
    t = f'transform="rotate({rot} {x + w / 2} {y + h / 2})"'
    return (f'<g {t}>'
            f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="1" fill="url(#pframe)" {LINE}/>'
            f'<rect x="{x + 2.5}" y="{y + 2.5}" width="{w - 5}" height="{h - 6}" fill="url(#psky)" '
            f'stroke="#55606a" stroke-width=".6"/>'
            f'<circle cx="{x + w - 7}" cy="{y + 6.5}" r="2.2" fill="#ffe27a"/>'
            f'<path d="M{x + 2.5} {y + h - 3.5} l6 -6 l4 3.5 l3.5 -3 l{w - 18.5} 5.5 z" fill="url(#phill)"/>'
            '</g>')


PHOTO_DEFS = (lg("pframe", "#ffffff", "#cfd3d8") + lg("psky", "#7fb4e6", "#d7ecff")
              + lg("phill", "#6fb04a", "#2f6e2a"))


def bubble(x, y, w=26, h=17):
    return (f'<path d="M{x + 3} {y} h{w - 6} q3 0 3 3 v{h - 6} q0 3 -3 3 h{-w + 14} '
            f'l-6 5 l1 -5 h-2 q-3 0 -3 -3 v{-h + 6} q0 -3 3 -3 z" fill="url(#bub)" {LINE}/>'
            + "".join(f'<circle cx="{x + 7 + i * 6}" cy="{y + h / 2 - 1}" r="1.7" fill="#3d6f95"/>'
                      for i in range(3))
            + f'<path d="M{x + 3} {y + 2} h{w - 8}" stroke="#fff" stroke-width="1" opacity=".9"/>')


BUBBLE_DEFS = lg("bub", "#ffffff", "#bcd3e6")


def envelope(x, y, w=24, h=16, rot=-6):
    t = f'transform="rotate({rot} {x + w / 2} {y + h / 2})"'
    return (f'<g {t}>'
            f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="1" fill="url(#env)" {LINE}/>'
            f'<path d="M{x} {y} l{w / 2} {h * .58} l{w / 2} {-h * .58}" fill="none" stroke="#8a8f99" stroke-width=".9"/>'
            + "".join(f'<path d="M{x + 1 + i * 4} {y + h - .6} l2 0" stroke="{c}" stroke-width="1.6"/>'
                      for i, c in enumerate(["#d0373f", "#2f5f9a"] * 3))
            + f'<circle cx="{x + w / 2}" cy="{y + h * .58}" r="2.3" fill="#c8283a" stroke="#6b0f1a" stroke-width=".6"/>'
            '</g>')


ENV_DEFS = lg("env", "#ffffff", "#e4e0d2")


def newspaper(x, y, w=24, h=19, rot=6):
    t = f'transform="rotate({rot} {x + w / 2} {y + h / 2})"'
    lines = "".join(f'<path d="M{x + 3} {y + 9.5 + i * 2.4} h{(w - 7) / 2 - 1}" stroke="#8c8c8c" stroke-width=".8"/>'
                    f'<path d="M{x + w / 2 + 1} {y + 9.5 + i * 2.4} h{(w - 7) / 2 - 1}" stroke="#8c8c8c" stroke-width=".8"/>'
                    for i in range(4))
    return (f'<g {t}>'
            f'<path d="M{x + 2} {y + 2} h{w} v{h} h{-w} z" fill="#b9b4a6" {LINE}/>'
            f'<rect x="{x}" y="{y}" width="{w}" height="{h}" fill="url(#news)" {LINE}/>'
            f'<rect x="{x + 3}" y="{y + 3}" width="{w - 6}" height="4" fill="#2b2d42"/>'
            f'{lines}</g>')


NEWS_DEFS = lg("news", "#fbf8ef", "#dcd6c4")


def page(x, y, w=21, h=25, rot=7):
    """Hoja con renglones de código de colores y la esquina doblada."""
    t = f'transform="rotate({rot} {x + w / 2} {y + h / 2})"'
    lines = ""
    rows = [(3, 9, "#2a62b8"), (3, 14, "#3c8a2e"), (6, 8, "#b8402a"), (6, 12, "#2a62b8"),
            (3, 6, "#8a8f96"), (6, 11, "#3c8a2e")]
    for i, (dx, ln, c) in enumerate(rows):
        yy = y + 5 + i * 3.2
        if yy > y + h - 3:
            break
        lines += f'<path d="M{x + dx} {yy} h{ln}" stroke="{c}" stroke-width="1.5" stroke-linecap="round"/>'
    return (f'<g {t}>'
            f'<path d="M{x} {y} h{w - 6} l6 6 v{h - 6} h{-w} z" fill="url(#paper)" {LINE}/>'
            f'<path d="M{x + w - 6} {y} v6 h6" fill="url(#fold)" {LINE}/>'
            f'{lines}</g>')


def pencil(x, y, rot=-55, L=24):
    """Lápiz, dibujado horizontal con la punta a la derecha y después girado."""
    t = f'transform="translate({x} {y}) rotate({rot})"'
    return (f'<g {t}>'
            f'<rect x="0" y="-2.4" width="3.5" height="4.8" rx="1.2" fill="#f29aa8" {LINE}/>'
            f'<rect x="3.5" y="-2.4" width="3" height="4.8" fill="url(#ferr)" {LINE}/>'
            f'<rect x="6.5" y="-2.4" width="{L - 13}" height="4.8" fill="url(#pbody)" {LINE}/>'
            f'<path d="M{L - 6.5} -2.4 L{L} 0 L{L - 6.5} 2.4 Z" fill="#f1d6a8" {LINE}/>'
            f'<path d="M{L - 2.2} -.8 L{L} 0 L{L - 2.2} .8 Z" fill="#2b2b2b"/>'
            f'<path d="M7 -1.2 h{L - 14}" stroke="#fff3b0" stroke-width=".8"/>'
            '</g>')


PAGE_DEFS = (lg("paper", "#ffffff", "#dfe3e8") + lg("fold", "#e8ecf0", "#b9c0c8", 0, 0, 1, 1)
             + lg("pbody", "#ffd54a", "#e09a12") + lg("ferr", "#e6e9ec", "#8e959c"))


def book(x, y, w=28, h=20):
    """Libro abierto: dos páginas curvas con texto, un renglón resaltado y una
    cinta roja de señalador."""
    m = x + w / 2
    rows = "".join(f'<path d="M{x + 2.5} {y + 4 + i * 2.6} q{w / 4 - 3} -1 {w / 2 - 4.5} 0" '
                   'stroke="#7d848c" stroke-width=".9" fill="none"/>'
                   f'<path d="M{m + 2} {y + 4 + i * 2.6} q{w / 4 - 3} 1 {w / 2 - 4.5} 0" '
                   'stroke="#7d848c" stroke-width=".9" fill="none"/>'
                   for i in range(5))
    return (f'<path d="M{x - 1} {y + 2} L{x - 1} {y + h + 1.5} Q{m - 6} {y + h - 1} {m} {y + h + 2} '
            f'Q{m + 6} {y + h - 1} {x + w + 1} {y + h + 1.5} L{x + w + 1} {y + 2} Z" fill="#8a2430" {LINE}/>'
            f'<path d="M{m} {y + 1.5} Q{m - 7} {y - 1.5} {x} {y + 1} L{x} {y + h} Q{m - 7} {y + h - 2.5} '
            f'{m} {y + h + .5} Z" fill="url(#rpaper)" {LINE}/>'
            f'<path d="M{m} {y + 1.5} Q{m + 7} {y - 1.5} {x + w} {y + 1} L{x + w} {y + h} Q{m + 7} {y + h - 2.5} '
            f'{m} {y + h + .5} Z" fill="url(#rpaper)" {LINE}/>'
            + rows
            + f'<rect x="{m + 2.6}" y="{y + 7.4}" width="{w / 2 - 6}" height="2.2" fill="#ffe14a" opacity=".85"/>'
            f'<path d="M{m + w / 4 + 3} {y - .5} v{h - 2} l-1.6 -1.8 l-1.6 1.8 v{-h + 2.2} z" '
            'fill="#d0202e" stroke="#6b0f1a" stroke-width=".5"/>')


BOOK_DEFS = lg("rpaper", "#ffffff", "#dfe3e8")
BOOK_SH = '<path d="M0 3 L0 22.5 Q9 20 15 23 Q21 20 30 22.5 L30 3 Z"/>'   # sombra del libro en (1, 1)
BOOK_AT = 'transform="translate(33 39) rotate(-4 13 10) scale(.9)"'       # en las patas del sabueso

# ---- CrowFiler: cuervo con la carpeta en el pico -----------------------
crow_defs = (FOLDER_DEFS + rg("crow", "#5b6478", "#14161d", .35, .25, .85)
             + lg("beak", "#b8c0c9", "#4b535e"))
# cabeza alargada con la frente que baja hacia el pico, cuello y pecho
crow_head = ('M11 27 C10 17 17 10 26 10 C32 10 36 13 39 18 L44 30 '
             'C41 36 37 39 34 41 C32 44 32 48 34 52 C36 56 37 59 37 62 L9 62 '
             'C8 55 11 50 15 46 C17 42 14 37 12 33 C11 31 11 29 11 27 Z')
crow = (f'<path d="{crow_head}" fill="url(#crow)" {LINE}/>'
        '<path d="M14 50 C20 47 26 48 31 52" stroke="#6f7b96" stroke-width="1.1" fill="none" opacity=".6" stroke-linecap="round"/>'
        '<path d="M15 16 C20 11 28 10 33 12" stroke="#9aa6c8" stroke-width="2" fill="none" opacity=".55" stroke-linecap="round"/>'
        '<path d="M16 22 C17 18 20 15 24 14" stroke="#c9d2ee" stroke-width="1.2" fill="none" opacity=".5" stroke-linecap="round"/>'
        # pico
        f'<path d="M38 22 C46 22 53 25 59 30 C52 31 45 32 39 33 Z" fill="url(#beak)" {LINE}/>'
        '<path d="M40 28 L57 30" stroke="#2a2f37" stroke-width=".8"/>'
        '<path d="M41 23.5 C47 24 52 26 56 28.5" stroke="#eef2f6" stroke-width=".8" fill="none" opacity=".8"/>'
        + eye(31, 20, 3.3, "#14161d", "#f4f7fb")
        + folder(37, 30, 24, 18, -10)
        # punta del pico por delante de la carpeta
        + f'<path d="M50 28.5 C54 29 57 29.5 59 30 C56 31.5 53 32 50 32.2 Z" fill="url(#beak)" {LINE}/>')
crow_sh = f'<path d="{crow_head}"/><rect x="36" y="31" width="25" height="19" transform="rotate(-10 48 40)"/>'

# ---- LynxView: lince de perfil, redondeado como los demás --------------
lynx_defs = (PHOTO_DEFS + rg("lynx", "#f3c88f", "#a8692f", .38, .3, .85)
             + lg("ruff", "#fff4e2", "#e0c49a"))
lynx_head = ('M7 33 C6 22 13 14 23 13.5 C31 13 37 17 41 21.5 C44 24 46.5 26.5 46.5 30 '
             'C46.5 34 43 36.5 39 37 C36 42 30 46 22 46 C13 46 7.5 41 7 33 Z')
lynx = (# orejas: la de atrás asoma detrás de la cabeza
        f'<path d="M23 15 C24.5 10 27 6.5 30 4.5 C31.5 8.5 32 12.5 31 17 Z" fill="url(#lynx)" {LINE}/>'
        '<path d="M30 4.5 L30.6 1.2" stroke="#1c1c22" stroke-width="1.6" stroke-linecap="round"/>'
        f'<path d="M11 19 C11.5 13 13.5 8.5 17 5 C20 8.5 22 12 22.5 16 Z" fill="url(#lynx)" {LINE}/>'
        '<path d="M13.5 17 C14 13 15 10.5 17 8.5 C18.8 10.8 20 13 20.3 15.5 Z" fill="#fbe3c6"/>'
        '<path d="M17 5 L16.6 1.2" stroke="#1c1c22" stroke-width="1.6" stroke-linecap="round"/>'
        f'<path d="{lynx_head}" fill="url(#lynx)" {LINE}/>'
        # patilla redondeada (la golilla del lince, sin tantas puntas)
        f'<path d="M9 34 C11 38 15 41 20 41.5 C24 42 27 40.5 28.5 38 C30 41 29.5 44 27.5 46.5 '
        f'C26 48.5 23 49.5 20 48.8 L21.5 46.5 C17 47 12.5 45.5 9.5 42 C8 39.5 8 36.5 9 34 Z" fill="url(#ruff)" {LINE}/>'
        # hocico claro y nariz
        f'<path d="M37 26 C41 25 45.5 27 46.5 30 C46.5 33.5 43 36.5 38.5 36.5 C35.5 36 34 33.5 34.5 30.5 C35 28.5 35.5 27 37 26 Z" fill="url(#ruff)"/>'
        '<path d="M43.5 26.6 C45.6 26.8 46.8 27.7 46.7 28.9 C45.4 29.8 43.9 29.4 43 28.3 Z" fill="#d06a7a" stroke="#5b1f2a" stroke-width=".6"/>'
        '<path d="M45 29.6 C44.8 31.5 43.6 32.6 41.6 32.7" stroke="#5b3a22" stroke-width=".8" fill="none"/>'
        + "".join(f'<circle cx="{x}" cy="{y}" r=".6" fill="#8a5a32"/>' for x, y in [(38.5, 30.3), (40, 31.6)])
        # un par de manchas suaves
        + "".join(f'<ellipse cx="{x}" cy="{y}" rx="1.1" ry=".8" fill="#8a5428" opacity=".55"/>'
                  for x, y in [(15, 28), (19, 31.5), (13.5, 33), (23.5, 22)])
        + '<path d="M14 19.5 C18 15.5 24 14.5 29 15.5" stroke="#fff1dc" stroke-width="1.4" fill="none" opacity=".75" stroke-linecap="round"/>'
        + eye(31, 24.5, 2.9, "#3b6e1f", "#d6f29a")
        + '<path d="M31.4 23.2 v2.8" stroke="#111" stroke-width="1"/>'
        + photo(35, 38, 25, 20, 8))
lynx_sh = f'<path d="{lynx_head}"/><rect x="35" y="38" width="25" height="20" transform="rotate(8 47 48)"/>'

# ---- RhinoChat: rinoceronte con un globo de diálogo -------------------
rhino_defs = (BUBBLE_DEFS + rg("rhino", "#c3ccd8", "#5e6a7c", .35, .3, .85)
              + lg("horn", "#fff3d6", "#c9a66b"))
rhino_head = ('M6 34 C5 22 12 13 22 12 C30 11 36 14 41 19 C46 23 51 27 52 33 '
              'C53 40 47 44 40 44 C34 46 30 50 24 52 C14 52 7 45 6 34 Z')
rhino = (# oreja lejana, asomando detrás de la cercana
         f'<path d="M21.5 14 C21 8.5 23.5 5 27 5.2 C27.6 9 27.2 12 25.6 14.8 Z" fill="url(#rhino)" {LINE}/>'
         '<path d="M23.4 12.5 C23.3 9.5 24.4 7.6 26 7.2" stroke="#f2a0b4" stroke-width="1.3" fill="none"/>'
         f'<path d="M14 15 C12 8 15 4 19 4 C20 8 20 11 19 14 Z" fill="url(#rhino)" {LINE}/>'
         '<path d="M16 12 C15 9 16 7 18 6" stroke="#f2a0b4" stroke-width="1.4" fill="none"/>'
         f'<path d="{rhino_head}" fill="url(#rhino)" {LINE}/>'
         # los cuernos van por delante, con toda la base apoyada dentro del hocico
         f'<path d="M34.5 19.5 C35.5 14.5 37.5 11 40 9 C41 12 41.5 16 40.5 21 Q37.5 19.8 34.5 19.5 Z" fill="url(#horn)" {LINE}/>'
         f'<path d="M42 25.5 C44 16 47 9 52 4 C53.5 11 53 20 49.5 30 Q46 27.2 42 25.5 Z" fill="url(#horn)" {LINE}/>'
         '<path d="M45 18 C46.5 13 48.5 9.5 51 7" stroke="#fffaf0" stroke-width=".9" fill="none" opacity=".9"/>'
         '<path d="M42.5 26.5 Q46 28.3 49 31" stroke="#3a4250" stroke-width=".7" fill="none" opacity=".6"/>'
         '<path d="M14 18 C18 14 24 13 29 14" stroke="#eef2f8" stroke-width="1.4" fill="none" opacity=".7" stroke-linecap="round"/>'
         '<path d="M45 36 q3 1 5 -1" stroke="#2c3440" stroke-width="1" fill="none"/>'
         '<ellipse cx="48" cy="31" rx="1.2" ry="1.6" fill="#2c3440"/>'
         '<path d="M18 38 q6 4 14 2" stroke="#4a5566" stroke-width=".8" fill="none"/>'
         + eye(28, 24, 2.4, "#1a1d24", "#f4f6fa")
         + bubble(30, 40, 28, 16))
rhino_sh = f'<path d="{rhino_head}"/><rect x="30" y="40" width="28" height="18" rx="3"/>'

# ---- PelicanMail: pelícano con un sobre en el buche -------------------
pel_defs = (ENV_DEFS + rg("pel", "#ffffff", "#b8c4d2", .3, .25, .9)
            + lg("pbeak", "#ffc04a", "#e2781c") + lg("pouch", "#ffb36b", "#d9662a"))
pel_body = ('M8 62 C6 50 9 40 14 33 C12 27 11 20 14 14 C17 8 24 6 29 9 C33 11 34 16 33 20 '
            'C31 26 26 30 24 36 C23 44 26 52 28 62 Z')
pel = (f'<path d="{pel_body}" fill="url(#pel)" {LINE}/>'
       '<path d="M15 17 C17 11 22 9 26 10" stroke="#fff" stroke-width="1.5" fill="none" opacity=".9" stroke-linecap="round"/>'
       '<path d="M12 45 C13 40 15 37 18 35" stroke="#9aa6b6" stroke-width="1" fill="none"/>'
       # buche y pico
       f'<path d="M30 17 C38 22 50 27 61 30 C58 33 54 38 46 41 C39 42 33 38 30 31 Z" fill="url(#pouch)" {LINE}/>'
       f'<path d="M29 13 C38 15 52 22 62 28 C60 30 58 30 55 29 C47 26 38 22 30 20 Z" fill="url(#pbeak)" {LINE}/>'
       '<path d="M31 15 C40 17 50 22 58 26" stroke="#fff3c0" stroke-width=".9" fill="none" opacity=".9"/>'
       + eye(24, 15, 2.5, "#16181e", "#fffbe6")
       + envelope(35, 30, 22, 14, -8))
pel_sh = f'<path d="{pel_body}"/><path d="M30 17 L61 30 L46 41 L30 31 Z"/>'

# ---- OtterNews: nutria de perfil, leyendo el diario -------------------
otter_defs = (NEWS_DEFS + rg("otter", "#bd8b5c", "#5a3a22", .4, .3, .85)
              + lg("omuz", "#f6e6cf", "#d2b48c"))
otter_head = ('M7 34 C6 25 11 18.5 19 17 C26 15.8 33 17 38 20.5 C41 22.5 44 23.5 46.5 25 '
              'C48.5 26.5 48.5 30 46.5 31.8 C44.5 33.8 41.5 34.8 38.5 35 '
              'C35 38 31 40.5 28 44 C26 48 25.5 52 26 56 L10 56 C8 49 7.3 41 7 34 Z')
otter_light = ('M36 25.5 C40 24.6 44 25.6 46.5 27.5 C47.6 29.6 46.6 31.6 44.5 33 '
               'C41.5 34.6 38.5 35 35.5 36.5 C32 38.8 29 42 27.5 46 C26.3 49.5 26 53 26.2 56 '
               'L18.5 56 C19.5 50 22 44.5 26 40 C29 36.5 32.5 33.5 33.8 30 C34.3 28 34.8 26.5 36 25.5 Z')
otter = (f'<path d="M10.5 22.5 C9.5 18.5 12 16 15 16.3 C17 16.6 18 18 17.8 19.5 Z" fill="url(#otter)" {LINE}/>'
         '<path d="M12 20.5 C11.8 18.8 13 17.8 14.6 18" stroke="#3a2414" stroke-width="1" fill="none"/>'
         f'<path d="{otter_head}" fill="url(#otter)" {LINE}/>'
         f'<path d="{otter_light}" fill="url(#omuz)"/>'
         '<path d="M12 23 C16 19.5 22 18.3 28 18.8" stroke="#e8c79c" stroke-width="1.4" fill="none" opacity=".7" stroke-linecap="round"/>'
         # nariz grande y boca
         f'<ellipse cx="46" cy="26.6" rx="2.7" ry="2" fill="#2a1a10" {LINE}/>'
         '<ellipse cx="45.2" cy="25.9" rx=".9" ry=".5" fill="#fff" opacity=".7"/>'
         '<path d="M46.3 28.6 C46 30.6 44.6 31.6 42.6 31.6" stroke="#4a2e1a" stroke-width=".8" fill="none"/>'
         + "".join(f'<circle cx="{x}" cy="{y}" r=".6" fill="#6b4a2e"/>'
                   for x, y in [(39.5, 28.2), (41.2, 29.4), (39.7, 30.6)])
         + '<path d="M40.5 28.8 l9 -1.5 M40.8 30 l8.5 1.2 M40.2 31.2 l7 3" stroke="#fbf3e6" stroke-width=".6"/>'
         + eye(31, 22.5, 2.6, "#140c06", "#f7efe4")
         + newspaper(35, 38, 24, 19, 7))
otter_sh = f'<path d="{otter_head}"/><rect x="35" y="38" width="24" height="19" transform="rotate(7 47 47)"/>'

# ---- OwlEdit: búho de perfil con la hoja de código y el lápiz ----------
owl_defs = (PAGE_DEFS + rg("owl", "#c99a62", "#5e3c1e", .4, .3, .9)
            + rg("odisc", "#fff4de", "#e2c79c", .5, .45, .7) + lg("obeak", "#ffd27a", "#c98a1a"))
owl_head = ('M8 40 C6 27 13 15 26 14 C37 13 45 20 46 30 C47 38 42 44 34 47 '
            'C31 50 29 54 29 58 L10 58 C8.5 52 8 46 8 40 Z')
owl = (# penachos (las «orejas»)
       f'<path d="M14 21 L10 7.5 L21 16 Z" fill="url(#owl)" {LINE}/>'
       f'<path d="M23 15.5 L25 5.5 L31 15.5 Z" fill="url(#owl)" {LINE}/>'
       f'<path d="{owl_head}" fill="url(#owl)" {LINE}/>'
       # disco facial claro
       f'<path d="M30 17 C38 15 46 20 46 29 C46 37 41 41 35 42 C29 40 26.5 34 26.5 28 C26.5 23 27.5 19 30 17 Z" fill="url(#odisc)" {LINE}/>'
       '<path d="M15 22 C19 18 24 16.5 28 16.5" stroke="#eccb9c" stroke-width="1.3" fill="none" opacity=".7" stroke-linecap="round"/>'
       # plumas del pecho
       + "".join(f'<path d="M{x} {y} q1.4 1.6 2.8 0" stroke="#3e2612" stroke-width=".8" fill="none"/>'
                 for x, y in [(13, 34), (18, 37), (13, 41), (18, 44), (23, 41), (14, 48), (20, 50)])
       + eye(37, 26, 4.4, "#120c06", "#ffb22e")
       # pico
       + f'<path d="M43.5 29 C47.5 28.6 50 31.5 48.8 36 C47.3 34.8 45.4 33.6 43.2 33.2 Z" fill="url(#obeak)" {LINE}/>'
       + page(36, 36, 21, 25, 7) + pencil(59.5, 38, 125, 23))
owl_sh = (f'<path d="{owl_head}"/>'
          '<rect x="36" y="36" width="21" height="25" transform="rotate(7 46.5 48.5)"/>')

# ---- DogReader: sabueso de orejas largas, con el libro abierto ---------
dog_defs = (BOOK_DEFS + rg("dog", "#c87a44", "#7a3a14", .38, .3, .85) + lg("dear", "#8a4418", "#401a06")
            + lg("dmuz", "#e8a870", "#b8703a"))
dog_head = ('M8 34 C7 24 13 17 22 16 C30 15 36 18 40 23 L50 26.5 C53 27.5 53.5 31 51 32.5 '
            'C47 35 42 36 38 36.5 C35 41 29 44 22 44 C14 44 8.5 40 8 34 Z')
dog_ear = ('M17 18 C10 19 6.5 28 7 40 C7.5 48 10.5 54 15 54.5 C19.5 55 21 49.5 20.5 43 '
           'C20 34 20.5 25 23.5 19 Z')
dog_body = 'M11 42 C9 50 9 57 10 62 L30 62 C29 56 28 49 26 43 Z'
dog = (f'<path d="{dog_body}" fill="url(#dog)" {LINE}/>'
       f'<path d="{dog_head}" fill="url(#dog)" {LINE}/>'
       # hocico claro
       '<path d="M37 25 C41 24 47 25.5 50 26.5 C53 27.5 53.5 31 51 32.5 C47 35 42 36 38.5 36.4 '
       'C35.5 34.5 35 28 37 25 Z" fill="url(#dmuz)"/>'
       # arrugas de la frente y los cachetes caídos
       '<path d="M24 19 q4 -1.5 8 0 M24.5 21.8 q4 -1.2 7.5 0" stroke="#5a2a0e" stroke-width=".8" fill="none" opacity=".75"/>'
       '<path d="M37 32 C38.5 38.5 43.5 41.5 48.5 39.5 C51 38.2 51.6 35.5 51 32.6 C47 35 42 36 37 32 Z" '
       'fill="url(#dmuz)" stroke="#6a4a2a" stroke-width=".6"/>'
       # nariz y lengua
       f'<ellipse cx="51" cy="28.6" rx="2.4" ry="1.9" fill="#1a120c" {LINE}/>'
       '<ellipse cx="50.2" cy="28" rx=".8" ry=".45" fill="#fff" opacity=".7"/>'
       '<path d="M50.6 30.5 C50 32.6 47.6 33.4 45.4 33.2" stroke="#3a2a1a" stroke-width=".9" fill="none"/>'
       '<path d="M44 33.6 C45 36 47.5 36.5 48.5 34.5" fill="#e0606e" stroke="#6b1f2a" stroke-width=".6"/>'
       # la oreja larga, colgando más abajo de la mandíbula
       f'<path d="{dog_ear}" fill="url(#dear)" {LINE}/>'
       '<path d="M22 19.5 C26 17.5 31 17 35 18.5" stroke="#fff0d8" stroke-width="1.3" fill="none" '
       'opacity=".75" stroke-linecap="round"/>'
       + eye(32, 23.5, 2.3, "#1a0e06", "#fbf1e0")
       # el párpado caído
       + '<path d="M29.4 25.6 C30.8 27 33.4 27.2 35 25.8" stroke="#b8404a" stroke-width="1.1" fill="none"/>'
       + f'<g {BOOK_AT}>{book(1, 1, 28, 20)}</g>')
dog_sh = f'<path d="{dog_head}"/><path d="{dog_body}"/><path d="{dog_ear}"/><g {BOOK_AT}>{BOOK_SH}</g>'

# ---- íconos: el objeto grande y el animalito chico ---------------------

def thick(svg, width):
    """El mismo dibujo con otro grosor de contorno (para dibujarlo achicado)."""
    return svg.replace('stroke-width="1" stroke-linejoin', f'stroke-width="{width}" stroke-linejoin')


# ---- BatRadio: el murciélago orejón volando, con la radio de mesa --------

def radio(x, y, w=26, h=18, rot=-6, line=None, antenna=True, antxy=(9, 17)):
    """La radio de mesa, de madera: parlante, dial, dos perillas y la antena."""
    line = line or LINE
    t = f'transform="rotate({rot} {x + w / 2} {y + h / 2})"'
    gx, gy, gw, gh = x + 2.5, y + 3, w * .42, h - 6          # el parlante (la tela)
    dx, dy, dw, dh = x + w * .52, y + 3, w * .4, h * .36      # el dial
    grill = "".join(f'<path d="M{gx + 1.2} {gy + 1.6 + i * 2.1} h{gw - 2.4}" stroke="#6b4a26" stroke-width=".9" '
                    f'stroke-linecap="round"/>' for i in range(int((gh - 2) / 2.1)))
    ticks = "".join(f'<path d="M{dx + 1.5 + i * (dw - 3) / 6:.2f} {dy + 1} v{1.6 if i % 2 else 2.4}" '
                    f'stroke="#5a4020" stroke-width=".5"/>' for i in range(7))
    ant = ''
    if antenna:   # la antena telescópica, inclinada
        ax, ay = x + w * .78, y
        adx, ady = antxy
        ant = (f'<path d="M{ax} {ay} L{ax - adx} {ay - ady}" stroke="#4b535e" stroke-width="1.6" stroke-linecap="round"/>'
               f'<path d="M{ax} {ay} L{ax - adx} {ay - ady}" stroke="#dfe4ea" stroke-width=".6" stroke-linecap="round"/>'
               f'<circle cx="{ax - adx}" cy="{ay - ady}" r="1.3" fill="#c9d0d8" {line}/>'
               f'<rect x="{ax - 1.8}" y="{ay - 1.2}" width="3.6" height="2" rx=".6" fill="#8a929c" {line}/>')
    return (f'<g {t}>{ant}'
            f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="3" fill="url(#rwood)" {line}/>'
            f'<path d="M{x + 2.5} {y + 1.3} h{w - 5}" stroke="#f0c48a" stroke-width=".9" opacity=".9"/>'
            f'<rect x="{gx}" y="{gy}" width="{gw}" height="{gh}" rx="1.6" fill="url(#rcloth)" stroke="#4a3018" stroke-width=".6"/>'
            + grill +
            f'<rect x="{dx}" y="{dy}" width="{dw}" height="{dh}" rx=".8" fill="url(#rdial)" stroke="#4a3018" stroke-width=".6"/>'
            + ticks +
            f'<path d="M{dx + dw * .62} {dy + .6} v{dh - 1.2}" stroke="#d0202e" stroke-width=".8"/>'
            + "".join(f'<circle cx="{dx + dw * f}" cy="{y + h - 4.2}" r="2.1" fill="url(#rknob)" {line}/>'
                      f'<path d="M{dx + dw * f} {y + h - 6} v1.4" stroke="#fff3d8" stroke-width=".6"/>'
                      for f in (.25, .78))
            + '</g>')


def radio_sh(x, y, w, h, rot):
    return f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="3" transform="rotate({rot} {x + w / 2} {y + h / 2})"/>'


bat_defs = (lg("rwood", "#c8823e", "#7a4416") + lg("rcloth", "#f3e2bf", "#cdb68a")
            + lg("rdial", "#fff7d6", "#f1d58a") + rg("rknob", "#f6efe2", "#9a8a72", .35, .3, .8)
            + rg("bat", "#a89a8c", "#4e443c", .38, .3, .85) + lg("bwing", "#6a5c50", "#2c241e")
            + lg("bear", "#f2b6b6", "#c97c84"))
# la cabeza del orejón: orejas enormes, hocico con nariz rosada y un colmillito
bat_ear = 'M16.5 22.5 C9 21 3.5 14 4.5 6 C5 3.5 7.5 2.8 10 4 C16 7 21 12 23 18.5 Z'
bat_ear2 = 'M22.5 19 C20 12.5 20.5 5.5 24.5 2.5 C27 2 28.5 4 29 6.5 C30 11 29.5 15.5 28 19.5 Z'   # la de atrás
bat_head = ('M12 29 C12 22 17 18.5 23 18.5 C28 18.5 32 21 34.5 25 L39.5 27.5 C41 28.3 40.8 30.3 39.2 31 '
            'C36.5 32.2 34.5 33.5 32 35.5 C29 38 25 39 21 38.5 C15.5 38 12 34.5 12 29 Z')
bat_face = (f'<path d="{bat_head}" fill="url(#bat)" {LINE}/>'
            f'<path d="{bat_ear}" fill="url(#bat)" {LINE}/>'
            '<path d="M16.5 20.5 C10.5 19 6.5 13.5 7 7.2 C11.5 8 17.5 12.5 20.5 18 Z" fill="url(#bear)"/>'
            '<path d="M9 9.5 q3.5 1.2 6 4.6 M8.6 13.6 q3.4 1.2 5.6 4.2" stroke="#a05c66" stroke-width=".6" fill="none"/>'
            '<path d="M34.5 25 C37 25.4 39.5 26.6 40.4 28.3" stroke="#e8dccf" stroke-width=".9" fill="none" opacity=".8"/>'
            '<ellipse cx="39.6" cy="28.4" rx="1.4" ry="1.1" fill="#c97c84" stroke="#5b2a30" stroke-width=".5"/>'
            '<path d="M38.8 31.2 C37 32.6 34.6 33.4 32.6 33.4" stroke="#2a1e18" stroke-width=".8" fill="none"/>'
            '<path d="M35.6 32.3 l.6 1.8 l.7 -2.1 Z" fill="#fff" stroke="#2a1e18" stroke-width=".35"/>'
            '<path d="M16 22.5 C19 20 23.5 19.4 27 20" stroke="#d8ccbe" stroke-width="1.3" fill="none" opacity=".7" stroke-linecap="round"/>'
            + eye(29.5, 25.5, 1.9, "#120c08", "#f0e8de"))
bat_ear_back = (f'<path d="{bat_ear2}" fill="url(#bat)" {LINE}/>'
                '<path d="M24 16.5 C22.6 12 23 7 25.2 5 C27 6.5 27.6 10.5 26.8 16.5 Z" fill="url(#bear)"/>')
# volando: las dos alas abiertas, el cuerpo y la cabeza arriba a la derecha
bat_wing_back = ('M22 30 C18 22 12 15 4 12 C6 15 6.5 18 5.5 21 C8 20 10.5 21 12 23.5 C13.5 22.5 16 23 17.5 25.5 '
                 'C19 25.5 20.5 27 21 29 Z')
bat_wing = ('M24 33 C20 28 13 25.5 3.5 27 C5.5 29.5 6 32.5 5 35.5 C8 34.5 10.5 35.5 12 38 C14 37 16.5 37.5 18 40 '
            'C20 39 22.5 39.5 23.5 41.5 C26 39 26.5 36 24 33 Z')
bat_body = 'M18 34 C18 29 22 26.5 26.5 27.5 C30 28.5 31 33 29.5 37.5 C28 41.5 24 43.5 21 42 C18.8 40.8 18 37.5 18 34 Z'
bat_fly = ('<g transform="translate(0 3)">'
           f'<path d="{bat_wing_back}" fill="url(#bwing)" {LINE}/>'
           '<path d="M22 30 L6 14 M21 29 L9 19.5 M20 27.8 L13 22.5" stroke="#1c1612" stroke-width=".7" opacity=".6"/>'
           f'<path d="{bat_body}" fill="url(#bat)" {LINE}/>'
           f'<g transform="translate(6 -6) scale(.9)">{bat_ear_back}{bat_face}</g>'
           f'<path d="{bat_wing}" fill="url(#bwing)" {LINE}/>'
           '<path d="M24 33 L5 28 M23.6 34.5 L7 34.5 M23.6 36 L13 37.5 M24 37.5 L19.5 40" stroke="#1c1612" stroke-width=".7" opacity=".6"/>'
           '<path d="M24 33 C24.6 31 26 30.5 27.2 31.4" stroke="#1c1612" stroke-width=".9" fill="none"/>'
           '</g>')
bat_fly_sh = (f'<g transform="translate(0 3)"><path d="{bat_wing_back}"/><path d="{bat_wing}"/><path d="{bat_body}"/>'
              f'<g transform="translate(6 -6) scale(.9)"><path d="{bat_head}"/><path d="{bat_ear}"/></g></g>')
# el logo (D6): el murciélago grande y centrado, y la radio abajo a la
# derecha, con la antena apoyada contra el hocico
BAT_AT = 'transform="translate(3 3.6) scale(1.2)"'
RADIO_AT = (41.5, 45.5, 20, 14.5, -5)
bat = (f'<g {BAT_AT}>{thick(bat_fly, .83)}</g>' + radio(*RADIO_AT, antxy=(4, 9)))
bat_sh = f'<g {BAT_AT}>{bat_fly_sh}</g>' + radio_sh(*RADIO_AT)


def bubble_r(x, y, w, h):
    """El globo con la puntita a la derecha (a la izquierda está el rinoceronte)."""
    return (f'<path d="M{x + 3} {y} h{w - 6} q3 0 3 3 v{h - 6} q0 3 -3 3 h-3 l1.5 5.5 l-7 -5.5 '
            f'h{-(w - 13)} q-3 0 -3 -3 v{-h + 6} q0 -3 3 -3 z" fill="url(#bub)" {LINE}/>'
            + "".join(f'<circle cx="{x + w / 2 - 6 + i * 6}" cy="{y + h / 2}" r="1.7" fill="#3d6f95"/>'
                      for i in range(3))
            + f'<path d="M{x + 3} {y + 2} h{w - 8}" stroke="#fff" stroke-width="1" opacity=".9"/>')


def big_object(key):
    """(dibujo, sombra, caja x0 y0 w h): el objeto casi derecho y más cuadrado."""
    global LINE
    keep, LINE = LINE, LINE.replace('stroke-width="1"', 'stroke-width=".5"')   # se agranda ~2,2 veces
    try:
        if key == "crowfiler":
            r = folder(0, 0, 24, 20, -2), '<rect x="-1.5" y="0" width="26" height="20"/>', (-1.5, 0, 26, 20)
        elif key == "lynxview":
            r = photo(0, 0, 24, 21, 2), '<rect width="24" height="21"/>', (0, 0, 24, 21)
        elif key == "rhinochat":
            r = bubble_r(0, 0, 25, 19), '<rect width="25" height="19" rx="3"/>', (0, 0, 25, 24)
        elif key == "pelicanmail":
            r = envelope(0, 0, 24, 18, -2), '<rect width="24" height="18"/>', (0, 0, 24, 18)
        elif key == "otternews":
            r = newspaper(0, 0, 23, 21, 2), '<rect width="25" height="23"/>', (0, 0, 25, 23)
        elif key == "owledit":
            r = (page(0, 0, 22, 25, 2) + pencil(24, 10, 118, 22),
                 '<rect width="22" height="25"/>', (0, 0, 25, 25))
        elif key == "dogreader":
            r = book(1, 1, 28, 20), BOOK_SH, (-1, -1, 32, 25)
        elif key == "batradio":   # la radio derecha, con un poco de antena
            r = (radio(0, 0, 26, 18, 0, antenna=False)
                 + '<path d="M20.3 0 L15.8 -8.5" stroke="#4b535e" stroke-width="1" stroke-linecap="round"/>'
                 f'<circle cx="15.8" cy="-8.5" r=".8" fill="#c9d0d8" {LINE}/>',
                 '<rect width="26" height="18" rx="3"/>', (0, -9, 26, 27))
        else:
            raise SystemExit("programa desconocido: %s" % key)
    finally:
        LINE = keep
    return r


# el animal solo, sin el objeto que sostiene en el logo
ANIMAL = {
    "crowfiler": crow.replace(folder(37, 30, 24, 18, -10), ""),
    "lynxview": lynx.replace(photo(35, 38, 25, 20, 8), ""),
    "rhinochat": rhino.replace(bubble(30, 40, 28, 16), ""),
    "pelicanmail": pel.replace(envelope(35, 30, 22, 14, -8), ""),
    "otternews": otter.replace(newspaper(35, 38, 24, 19, 7), ""),
    "owledit": owl.replace(page(36, 36, 21, 25, 7), "").replace(pencil(59.5, 38, 125, 23), ""),
    "dogreader": dog.replace(f'<g {BOOK_AT}>{book(1, 1, 28, 20)}</g>', ""),
    "batradio": bat_fly,
}
# la sombra del animalito del ícono, si no es el primer trazo de la del logo
ANIMAL_SH = {"batradio": bat_fly_sh}


ICONS = [
    ("lynxview", "LynxView", lynx_defs, lynx, lynx_sh),
    ("rhinochat", "RhinoChat", rhino_defs, rhino, rhino_sh),
    ("pelicanmail", "PelicanMail", pel_defs, pel, pel_sh),
    ("otternews", "OtterNews", otter_defs, otter, otter_sh),
    ("crowfiler", "CrowFiler", crow_defs, crow, crow_sh),
    ("owledit", "OwlEdit", owl_defs, owl, owl_sh),
    ("dogreader", "DogReader", dog_defs, dog, dog_sh),
    ("batradio", "BatRadio", bat_defs, bat, bat_sh),
]

APP = "rhinochat"          # el programa de este repo
SIZES = (16, 22, 24, 32, 48, 64, 128, 256)   # el ícono
SMALL = 24                                   # hasta acá, sin el animalito
LOGO_SIZES = (48, 64, 128, 256)              # el logo


def logo_svg(key):
    """El logo: el animal grande con su objeto (Acerca de, README)."""
    for k, _title, d, b, sh in ICONS:
        if k == key:
            return (f'<svg xmlns="http://www.w3.org/2000/svg" width="64" height="64" viewBox="0 0 64 64">'
                    f'<!-- {_title}: logo de Santiago Roland Alvarez (@asterismo), CC BY-SA 4.0 -->'
                    f'<defs>{COMMON}{d}</defs>'
                    f'<g opacity=".38" filter="url(#sh)" transform="translate(2.2 2.6)">{sh}</g>'
                    f'{b}</svg>\n')
    raise SystemExit("programa desconocido: %s" % key)


def icon_svg(key, animal=True):
    """El ícono: el objeto grande y, si animal, el animalito abajo a la izquierda."""
    title, defs, sh = [(t, d, s) for k, t, d, _b, s in ICONS if k == key][0]
    obj, osh, (x0, y0, w, h) = big_object(key)
    s = min(50 / w, 47 / h)
    big = (f'transform="translate({64 - 6 - (w + x0) * s:.2f} {5 + (47 - h * s) / 2 - y0 * s:.2f}) '
           f'scale({s:.3f})"')
    out = (f'<svg xmlns="http://www.w3.org/2000/svg" width="64" height="64" viewBox="0 0 64 64">'
           f'<!-- {title}: ícono de Santiago Roland Alvarez (@asterismo), CC BY-SA 4.0 -->'
           f'<defs>{COMMON}{defs}</defs>'
           f'<g opacity=".38" filter="url(#sh)" transform="translate(2.2 2.6)"><g {big}>{osh}</g></g>'
           f'<g {big}>{obj}</g>')
    if animal:
        head = ANIMAL_SH.get(key) or re.match(r'<path d="[^"]*"/>', sh).group(0)   # sin la del objeto
        t = 'transform="translate(2 29) scale(.5)"'
        out += (f'<g opacity=".45" filter="url(#sh)" transform="translate(1.4 1.6)"><g {t}>{head}</g></g>'
                f'<g {t}>{thick(ANIMAL[key], 1.8)}</g>')
    return out + '</svg>\n'


def layout(name, base):
    """Dónde va cada archivo (name: "crowfiler" o "crowfiler-logo"). RhinoChat
    usa data/rhinochat.svg y data/icons/rhinochat-N.png; los demás, el árbol
    hicolor."""
    if name.startswith("rhinochat"):
        return (os.path.join(base, "..", name + ".svg"),
                lambda n: os.path.join(base, "%s-%d.png" % (name, n)))
    return (os.path.join(base, "hicolor", "scalable", "apps", name + ".svg"),
            lambda n: os.path.join(base, "hicolor", "%dx%d" % (n, n), "apps", name + ".png"))


def render(svg_path, png_path, size):
    os.makedirs(os.path.dirname(png_path), exist_ok=True)
    try:
        subprocess.run(["rsvg-convert", "-w", str(size), "-h", str(size),
                        "-o", png_path, svg_path], check=True)
    except FileNotFoundError:
        raise SystemExit("Falta rsvg-convert: en Slackware viene con librsvg (serie l); "
                         "en Debian/Ubuntu: sudo apt install librsvg2-bin")


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


def make(key, base):
    # el ícono; los chicos salen de un SVG sin el animalito
    svg_path, png = layout(key, base)
    write(svg_path, icon_svg(key))
    tmp = tempfile.mkdtemp()
    small = os.path.join(tmp, key + "-chico.svg")
    write(small, icon_svg(key, animal=False))
    for n in SIZES:
        render(small if n <= SMALL else svg_path, png(n), n)
    # el logo
    svg_path, png = layout(key + "-logo", base)
    write(svg_path, logo_svg(key))
    for n in LOGO_SIZES:
        render(svg_path, png(n), n)
    print("Ícono y logo de %s generados en %s" % (key, os.path.normpath(base)))


def sheet(out):
    """Todos juntos, a 128 px: arriba los íconos, abajo los logos (necesita ImageMagick)."""
    tmp = tempfile.mkdtemp()
    pngs = []
    for fn, suf in ((icon_svg, ""), (logo_svg, "-logo")):
        for k, _t, _d, _b, _s in ICONS:
            p = os.path.join(tmp, k + suf + ".svg")
            write(p, fn(k))
            render(p, p[:-4] + ".png", 128)
            pngs.append(p[:-4] + ".png")
    subprocess.run(["montage"] + pngs + ["-geometry", "+12+12", "-tile", "%dx" % len(ICONS),
                                         "-background", "#e7e7e7", out], check=True)
    print("Hoja:", out)


if __name__ == "__main__":
    import subprocess
    import sys
    import tempfile
    args = sys.argv[1:]
    if args[:1] == ["--hoja"]:
        sheet(args[1] if len(args) > 1 else "logos.png")
    else:
        make(args[0] if args else APP, os.path.dirname(os.path.abspath(__file__)))
