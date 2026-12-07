# RhinoChat

<img src="data/icons/rhinochat-128.png" alt="RhinoChat" align="right">

*A lightweight, friendly XMPP client in C/GTK2: Pidgin-style single window,
chat bubbles, avatars and group chats.*

Cliente XMPP (Jabber) liviano en C, con GTK2 y libstrophe. Se inspira en
Pidgin, pero usa **una sola ventana fija**: la lista de contactos a la
izquierda y las conversaciones en pestañas a la derecha.

Está pensado para Slackware 15.0 de **32 y 64 bits** y para máquinas con
poca memoria.

## Estado (versión 0.2.0)

**Ventana y listas**
- Pestañas **Contactos** y **Grupos** a la izquierda y conversaciones a la
  derecha, en una sola ventana.
- Cada contacto muestra su avatar con un punto de estado.
- Si un contacto o un grupo tiene mensajes sin leer, aparece **en negrita**
  con un contador rojo. Lo mismo pasa con la pestaña de la lista y con la
  pestaña de la conversación. Un contacto con mensajes sin leer se ve
  aunque esté desconectado.

**Mensajes**
- **Globos** al estilo Delta Chat: los tuyos a la derecha y los del otro a
  la izquierda con su avatar. Los mensajes seguidos de la misma persona se
  agrupan. Hay separadores "Hoy" y "Ayer", enlaces clicables y `/me`.
- **Fondo configurable** en RhinoChat → Preferencias: color o imagen, que
  puede ajustarse a la ventana (y queda fija al desplazarse) o repetirse
  en mosaico. También se elige el color de tus globos.

**Adjuntos**
- Los audios se escuchan dentro del globo: ▶/⏸, barra para moverse y
  duración. Suena uno a la vez.
- Las imágenes se ven en miniatura y los **GIF se animan solos**, como
  stickers. Clic para verla en grande en el visor propio (solo "Guardar…"
  y "Cerrar"; Esc o un clic sobre la imagen también cierran). Clic derecho
  para guardar o copiar el enlace.
- Videos y otros archivos (PDF, ZIP…) aparecen como una tarjeta: clic
  para bajarlos y abrirlos.
- Para enviar: el botón de adjuntar junto a Enviar, o arrastrar archivos a
  la conversación. Usa el HTTP File Upload de tu servidor (XEP-0363) y
  avisa si el archivo supera el máximo que acepta.
- Los adjuntos se bajan solos en grupos y de tus contactos. Los de
  desconocidos esperan un clic, porque bajarlos les revela tu dirección IP.
  Se guardan en `~/.cache/rhinochat/files`.

**Administración de grupos**
- Clic derecho sobre un participante: echar, banear (con motivo), dar o
  quitar la voz, y hacer o quitar moderador, miembro, administrador o
  dueño. Solo aparece habilitado lo que tus permisos permiten.
- Botón **Opciones** en la cabecera del grupo (o clic derecho en las
  listas): entrar al conectarse, cambiar el tema, listas de baneados,
  miembros, administradores y dueños (agregar y quitar), salir, quitar de
  la lista y de los marcadores y, si sos dueño, eliminar el grupo.

**Pestaña Recientes**
- Junto a Contactos y Grupos, las últimas conversaciones mezcladas y
  ordenadas por el último mensaje, con una vista previa ("Vos: …",
  "carla: …") y la hora o el día. Las que tienen mensajes sin leer van en
  negrita con su contador. RhinoChat recuerda qué pestaña dejaste abierta.

**Correcciones y avisos de lectura**
- **Mensajes corregidos** (XEP-0308): la corrección reemplaza al globo
  original y queda marcado "editado", también en el historial. Con la
  entrada vacía, **↑** carga tu último mensaje para corregirlo (Enter
  envía, Esc cancela). Funciona en chats y en grupos.
- **Ticks**: ✓ cuando el mensaje llegó al dispositivo del contacto
  (XEP-0184) y ✓✓ azul cuando lo leyó (XEP-0333). RhinoChat también avisa
  cuando vos leíste, pero sólo a tus contactos, nunca a desconocidos.

**Avatares y ficha pública**
- **Avatares** por PEP (XEP-0084) y por vCard (XEP-0153). Antes de
  guardarlos se verifica su SHA-1. Si alguien no tiene avatar, se genera un
  círculo de color con su inicial.
- **Clic en un avatar**: abre la ficha pública con nombre, apodo,
  descripción, ubicación, web y otros datos de la vCard. También dice si
  está en tus contactos y en qué sentido, desde qué dispositivos está
  conectado y con qué cliente.

**Grupos (MUC)**
- Unirse o crear grupos (Ctrl+G). Si escribís solo el nombre, se usa
  `conference.<tu servidor>`.
- Participantes con su rol, tema del grupo y reconexión automática.
- La lista de grupos se guarda en el servidor (marcadores XEP-0402), así
  que se sincroniza con tus otros dispositivos.
- Un grupo con mensajes nuevos no abre pestañas solo: se marca en negrita.

**De la 0.1**
- TLS obligatorio y fijado de certificados autofirmados por su huella.
- Carbons, historial en SQLite (se migra solo desde la 0.1), estados con
  mensaje y cierre ordenado con SIGTERM.

## Dependencias

| Paquete    | Slackware 15.0              |
|------------|-----------------------------|
| gtk+2      | incluido                    |
| sqlite     | incluido                    |
| openssl    | incluido                    |
| pango/cairo| incluido (viene con GTK2)   |
| curl       | incluido (descargas y subidas de adjuntos) |
| gstreamer 1.x + gst-plugins-base | incluidos (audios) |
| gst-plugins-good / gst-plugins-libav | incluidos (decodificadores; los `.m4a` de Conversations necesitan AAC) |
| libstrophe | SlackBuilds.org (`libraries/libstrophe`) |

## Compilar e instalar

Primero libstrophe, desde SlackBuilds.org:

```sh
cd /tmp
wget https://slackbuilds.org/slackbuilds/15.0/libraries/libstrophe.tar.gz
tar xzf libstrophe.tar.gz && cd libstrophe
. ./libstrophe.info && wget "$DOWNLOAD"
su -c "./libstrophe.SlackBuild && installpkg /tmp/libstrophe-*_SBo.tgz"
```

Después RhinoChat:

```sh
make
sudo make install            # /usr/bin/rhinochat + entrada en el menú
```

Para armar un paquete de Slackware:

```sh
make dist                    # genera rhinochat-0.1.0.tar.gz
cp rhinochat-0.1.0.tar.gz slackbuild/
cd slackbuild && sudo ./rhinochat.SlackBuild
sudo installpkg /tmp/rhinochat-0.1.0-*-1_SBo.tgz
```

El SlackBuild detecta solo si la máquina es i586/i686 o x86_64.

## Uso

```sh
rhinochat            # normal
rhinochat --debug    # muestra todo el tráfico XMPP en la terminal
```

- Enter envía y Shift+Enter agrega una línea.
- ↑ con la entrada vacía corrige el último mensaje; Esc cancela.
- Ctrl+W cierra la pestaña.
- Ctrl+M abre una conversación nueva, Ctrl+B agrega un contacto,
  Ctrl+G une o crea un grupo y Ctrl+P abre las preferencias.
- En un grupo, doble clic sobre un participante lo menciona y clic derecho
  muestra su ficha.

## Archivos

| Archivo                               | Contenido                       |
|---------------------------------------|---------------------------------|
| `~/.config/rhinochat/rhinochat.conf`        | cuenta y preferencias (0600)    |
| `~/.local/share/rhinochat/history.db`    | historial SQLite (0600)         |
| `~/.cache/rhinochat/avatars/`            | avatares (nombre = SHA-1)       |

Si marcás "Recordar contraseña", se guarda **sin cifrar** en `rhinochat.conf`,
protegida solo por los permisos 0600. Si no la marcás, RhinoChat la pide en
cada inicio.

## Nota técnica: bug de libstrophe 0.13.0

libstrophe 0.13.0 da segfault cuando un manejador de certificados rechaza
un certificado. Se reproduce con un programa mínimo. Para no depender de la
versión instalada, RhinoChat acepta el handshake, borra la contraseña de la
conexión **antes** de autenticar (así nunca viaja por un canal no
verificado) y corta la conexión. Ver `certfail_handler()` en `src/core.c`.

## Hoja de ruta

1. **Varias cuentas** y panel de cuentas: crear cuentas desde RhinoChat
   (XEP-0077) y elegir con qué cuenta agregar un contacto o un grupo.
   También estados personalizados al estilo ICQ, tu avatar con recorte,
   la edición del perfil y notificaciones del sistema (D-Bus)
   configurables por contacto o por grupo: todo, solo menciones o
   silencio.
2. **Más sobre mensajes:**
   - grabar notas de voz;
   - pegar capturas de pantalla y quitar la ubicación (EXIF) de las fotos
     antes de enviarlas;
   - retractar mensajes (XEP-0424);
   - bloqueo de usuarios (XEP-0191) e ignorar a desconocidos.
3. **Buscar salas públicas** en tu servidor y en los servidores de tus
   contactos (disco#items).
4. **OMEMO** (libomemo-c + libgcrypt).

## Cambio de nombre

RhinoChat se llamó "Corvus" en sus primeras versiones. Al iniciarse por
primera vez, mueve solo `~/.config/corvus`, `~/.local/share/corvus` y
`~/.cache/corvus` a sus equivalentes `rhinochat`, sin perder la cuenta, el
historial, los grupos ni los avatares.

## Licencia

Código: GPL-3.0 o posterior (ver `COPYING`). Logo, un rinoceronte en pixel art
(`data/rhinochat.svg` y `data/icons/`): CC BY-SA 4.0. Es compatible con libomemo-c, que es
GPL-3.0.
