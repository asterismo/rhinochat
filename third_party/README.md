# Bibliotecas incluidas

Para que RhinoChat compile en Slackware 15 sin instalar nada aparte de
libstrophe, estas dos bibliotecas vienen dentro del código y se compilan
junto con el programa (enlazadas estáticamente):

| Carpeta       | Proyecto | Versión | Licencia |
|---------------|----------|---------|----------|
| `libomemo-c/` | [dino/libomemo-c](https://github.com/dino/libomemo-c) (fork de libsignal-protocol-c con OMEMO) | 0.5.1 (commit 1f0b37f) | GPL-3.0 |
| `protobuf-c/` | [protobuf-c](https://github.com/protobuf-c/protobuf-c), sólo la biblioteca de ejecución | 1.5.1 | BSD-2-Clause |

No se modificaron. De libomemo-c se sacaron sólo los archivos de
compilación (CMake/meson) y las pruebas lentas de curve25519.
