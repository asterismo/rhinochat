#!/usr/bin/env python3
"""Genera src/emoji_data.c para el selector de emojis.

Uso:
  tools/gen-emoji.py emoji-test.txt DIR_JSON > src/emoji_data.c

emoji-test.txt es el archivo de Unicode (paquete unicode-data o
https://unicode.org/Public/emoji/latest/emoji-test.txt).
DIR_JSON es la carpeta emoji/unicode_codes del paquete "emoji" de PyPI
(BSD), de donde salen los nombres en en/es/de/fr/it/pt (CLDR).
El archivo generado se versiona: compilar RhinoChat no necesita Python.
"""
import json
import os
import sys

LANGS = ["en", "es", "de", "fr", "it", "pt"]
GROUPS = {
    "Smileys & Emotion": 0, "People & Body": 1, "Animals & Nature": 2,
    "Food & Drink": 3, "Travel & Places": 4, "Activities": 5,
    "Objects": 6, "Symbols": 7, "Flags": 8,
}
SKIN = set(range(0x1F3FB, 0x1F400))


def clean(name):
    name = name.strip(":").replace("_", " ")
    return " ".join(name.split()).lower()


def cstr(s):
    out = []
    for b in s.encode("utf-8"):
        if b < 0x20 or b >= 0x7F or b in (0x22, 0x5C, 0x3F):
            out.append("\\%03o" % b)
        else:
            out.append(chr(b))
    return '"' + "".join(out) + '"'


def main():
    test, jdir = sys.argv[1], sys.argv[2]
    names = {}
    with open(os.path.join(jdir, "emoji.json"), encoding="utf-8") as f:
        names["en"] = {k: v["en"] for k, v in json.load(f).items()}
    for l in LANGS[1:]:
        with open(os.path.join(jdir, "emoji_%s.json" % l), encoding="utf-8") as f:
            names[l] = json.load(f)

    rows = []
    group = None
    with open(test, encoding="utf-8") as f:
        for line in f:
            if line.startswith("# group:"):
                group = GROUPS.get(line.split(":", 1)[1].strip())
                continue
            if not line.strip() or line.startswith("#") or group is None:
                continue
            cps, rest = line.split(";", 1)
            if "fully-qualified" not in rest.split("#")[0]:
                continue
            cp = [int(x, 16) for x in cps.split()]
            if any(c in SKIN for c in cp):
                continue
            e = "".join(chr(c) for c in cp)
            uname = rest.split("#", 1)[1].strip().split(" ", 2)[2]
            per = []
            for l in LANGS:
                n = names[l].get(e) or names[l].get(e.replace("️", ""))
                per.append(clean(n) if n else (uname.lower() if l == "en" else ""))
            rows.append((e, group, per))

    print("/* Generado por tools/gen-emoji.py: no editar a mano.")
    print(" * Datos: Unicode emoji-test.txt (licencia Unicode) y nombres CLDR")
    print(" * del paquete \"emoji\" de PyPI (BSD). */")
    print('#include "emoji_data.h"\n')
    print("const EmojiEntry emoji_table[] = {")
    for e, g, per in rows:
        print("    {%s, %d, {%s}}," % (cstr(e), g, ", ".join(cstr(n) for n in per)))
    print("};")
    print("const int emoji_table_len = %d;" % len(rows))


if __name__ == "__main__":
    main()
