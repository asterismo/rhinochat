<p align="center"><img src="data/icons/rhinochat-logo-128.png" alt="RhinoChat" width="128"></p>

# RhinoChat

*Mensajería XMPP liviana y simple.* — *A lightweight, friendly XMPP client
in C/GTK2: Pidgin-style single window, chat bubbles, avatars and group
chats.*

Cliente XMPP (Jabber) liviano en C, con GTK2 y libstrophe. Se inspira en
Pidgin, pero usa **una sola ventana fija**: la barra de contactos y grupos
a la izquierda y la conversación a la derecha.

Está pensado para Slackware 15.0 de **32 y 64 bits** y para máquinas con
poca memoria.

## La familia

Ocho programas chicos y rápidos en C con GTK+ 2, con el mismo aspecto, el
mismo instalador y las mismas traducciones. Andan bien en máquinas viejas y
en Slackware 15.0 de 32 bits. Los logos son del mismo juego, en estilo
GNUstep / WindowMaker: cada animal, de perfil, con su objeto. En la barra
de tareas y en el dock, el ícono muestra lo que hace cada programa, con su
forma y su color para reconocerlo de un vistazo, y el animalito chico.

| Logo | Ícono | Programa | Para qué |
|---|---|---|---|
| <img src="https://raw.githubusercontent.com/asterismo/lynxview/main/data/icons/hicolor/48x48/apps/lynxview-logo.png" width="32" alt=""> | <img src="https://raw.githubusercontent.com/asterismo/lynxview/main/data/icons/hicolor/32x32/apps/lynxview.png" width="32" alt=""> | [**LynxView**](https://github.com/asterismo/lynxview) | visor de imágenes al estilo IrfanView |
| <img src="https://raw.githubusercontent.com/asterismo/rhinochat/main/data/icons/rhinochat-logo-48.png" width="32" alt=""> | <img src="https://raw.githubusercontent.com/asterismo/rhinochat/main/data/icons/rhinochat-32.png" width="32" alt=""> | [**RhinoChat**](https://github.com/asterismo/rhinochat) | mensajería XMPP (Jabber) al estilo Pidgin |
| <img src="https://raw.githubusercontent.com/asterismo/pelicanmail/main/data/icons/hicolor/48x48/apps/pelicanmail-logo.png" width="32" alt=""> | <img src="https://raw.githubusercontent.com/asterismo/pelicanmail/main/data/icons/hicolor/32x32/apps/pelicanmail.png" width="32" alt=""> | [**PelicanMail**](https://github.com/asterismo/pelicanmail) | correo al estilo Sylpheed, con OpenPGP |
| <img src="https://raw.githubusercontent.com/asterismo/otternews/main/data/icons/hicolor/48x48/apps/otternews-logo.png" width="32" alt=""> | <img src="https://raw.githubusercontent.com/asterismo/otternews/main/data/icons/hicolor/32x32/apps/otternews.png" width="32" alt=""> | [**OtterNews**](https://github.com/asterismo/otternews) | grupos de noticias (Usenet/NNTP) leídos como un foro |
| <img src="https://raw.githubusercontent.com/asterismo/crowfiler/main/data/icons/hicolor/48x48/apps/crowfiler-logo.png" width="32" alt=""> | <img src="https://raw.githubusercontent.com/asterismo/crowfiler/main/data/icons/hicolor/32x32/apps/crowfiler.png" width="32" alt=""> | [**CrowFiler**](https://github.com/asterismo/crowfiler) | archivos, a medio camino entre ROX-Filer y PCManFM |
| <img src="https://raw.githubusercontent.com/asterismo/owledit/main/data/icons/hicolor/48x48/apps/owledit-logo.png" width="32" alt=""> | <img src="https://raw.githubusercontent.com/asterismo/owledit/main/data/icons/hicolor/32x32/apps/owledit.png" width="32" alt=""> | [**OwlEdit**](https://github.com/asterismo/owledit) | editor de texto al estilo Geany, con edición en varias columnas |
| <img src="https://raw.githubusercontent.com/asterismo/dogreader/main/data/icons/hicolor/48x48/apps/dogreader-logo.png" width="32" alt=""> | <img src="https://raw.githubusercontent.com/asterismo/dogreader/main/data/icons/hicolor/32x32/apps/dogreader.png" width="32" alt=""> | [**DogReader**](https://github.com/asterismo/dogreader) | lector de PDF liviano, para leer y corregir con comentarios |
| <img src="https://raw.githubusercontent.com/asterismo/batradio/main/data/icons/hicolor/48x48/apps/batradio-logo.png" width="32" alt=""> | <img src="https://raw.githubusercontent.com/asterismo/batradio/main/data/icons/hicolor/32x32/apps/batradio.png" width="32" alt=""> | [**BatRadio**](https://github.com/asterismo/batradio) | radio por internet, al estilo Goodvibes |

Todos se compilan con `make`, se instalan con `make install` y traen
SlackBuild; los que ya tienen `./install.sh` y `./uninstall.sh` los usan
igual.

## Qué hace (versión 0.3.0)

**Ventana y listas**
- La barra de la izquierda es el centro de todo. Tiene tres pestañas:
  **Recientes** (la primera, con la que arranca), **Contactos** (ícono de
  una persona) y **Grupos** (ícono de dos personas). Al lado, un botón para
  ver también a los contactos desconectados (apagado de entrada).
- A la derecha se ve una sola conversación, sin pestañas: se cambia desde
  la barra, donde queda marcada la que está abierta. La ✕ de la cabecera
  (o Ctrl+W) la cierra.
- Los contactos tienen avatar redondo con un punto de estado y los grupos
  avatar cuadrado con una insignia de personitas, más chicos que antes para que entren más filas.
- Si un contacto o un grupo tiene mensajes sin leer, aparece **en negrita**
  con un contador rojo, y la pestaña muestra cuántos hay. Un contacto con
  mensajes sin leer se ve aunque esté desconectado.
- Abajo, una **búsqueda** encuentra contactos y grupos a la vez mientras
  escribís: pasa a Recientes, que muestra los grupos y los contactos que
  coinciden (también los desconectados), y al borrar vuelve a la pestaña
  que estaba. Busca por nombre o por la parte de la dirección antes de la
  @ (con una @, la dirección entera). Enter abre el primero y Esc borra. El mensaje de
  estado se cambia desde el último ítem del selector de estado.

**Mensajes**
- **Globos** al estilo Delta Chat: los tuyos a la derecha y los del otro a
  la izquierda con su avatar. Los mensajes seguidos de la misma persona se
  agrupan. Hay separadores "Hoy" y "Ayer", enlaces clicables y `/me`.
- **Fondo configurable** en RhinoChat → Preferencias: color o imagen, que
  puede ajustarse a la ventana (y queda fija al desplazarse) o repetirse
  en mosaico. También se elige el color de tus globos.
- **Temas oscuros:** con un tema GTK oscuro (por ejemplo Mint-L-Dark) el
  fondo de la conversación toma el color oscuro del tema y los globos se
  vuelven oscuros, cada persona con su tono apagado y el texto claro. En
  Preferencias → Apariencia → Globos → Estilo se puede elegir Automático
  (según el tema), Claro u Oscuro. En cualquier caso el color del texto se
  elige según lo claro u oscuro de cada globo, así que siempre se lee,
  también con un color propio elegido a mano.

**Buscar en el historial**
- **Ctrl+F** busca en la conversación abierta y **Ctrl+Shift+F** en todas
  (también desde el menú RhinoChat). Encuentra los mensajes que tienen
  todas las palabras, sin importar mayúsculas ni tildes ("cancion"
  encuentra "Canción"), incluidos los que llegaron cifrados con OMEMO.
- A la izquierda, los resultados del más nuevo al más viejo, con el chat,
  la fecha y un pedazo del mensaje. A la derecha, la conversación
  alrededor del mensaje elegido, con los mismos globos y las palabras
  resaltadas. "Abrir conversación" (o doble clic) lleva a ese chat.

**Emojis**
- Los emojis se ven **a color**, igual que en Conversations: RhinoChat trae
  la fuente Noto Color Emoji y la usa sólo para sí, sin instalarla en el
  sistema (Slackware no trae ninguna fuente de emojis a color). Se ven bien
  también los tonos de piel, las banderas y los emojis compuestos (👨‍👩‍👧).
- Un mensaje que es sólo uno o pocos emojis se muestra **grande**.
- El botón 😀 junto a la entrada abre el **selector de emojis**: categorías,
  usados recientemente y búsqueda por nombre en el idioma de la interfaz
  (con o sin tildes: "corazon" encuentra ❤️). Queda abierto para elegir
  varios; Esc o un clic afuera lo cierra, y Enter en la búsqueda inserta el
  primero.

**Cifrado de extremo a extremo (OMEMO)**
- OMEMO en la versión que usan Conversations, Dino, Gajim, Monal y
  Profanity (`eu.siacs.conversations.axolotl`, XEP-0384). Funciona en
  chats y en grupos no anónimos (donde todos ven las direcciones reales).
- El **candado** junto a la entrada muestra si la conversación va cifrada
  (verde) o no (gris abierto). Con un clic se elige **Cifrar con OMEMO** o
  **Sin cifrado** (queda un aviso en la conversación) y se abre la ventana
  de **huellas**. Con los contactos que tienen OMEMO arranca
  activado, y si alguien te escribe cifrado, la respuesta también va
  cifrada.
- Confianza como en Conversations: los dispositivos nuevos se aceptan "a
  ciegas" hasta que verificás alguno. Desde la ventana de huellas cada
  dispositivo se marca como verificado o no confiable (a esos no se les
  cifra nada). Si un contacto ya tiene un dispositivo verificado, uno
  nuevo queda sin decidir hasta que lo revises.
- Los mensajes cifrados llevan un candadito al lado de la hora (rojo si
  vienen de un dispositivo sin confianza o no se pudieron leer).
- RhinoChat se mantiene en tu propia lista de dispositivos: la revisa al
  conectarse, cada 30 minutos y cada vez que llega un mensaje "no cifrado
  para este dispositivo" (en ese caso republica también su bundle). Si
  otro cliente la pisó sin incluirlo, se vuelve a agregar. Un error
  pasajero del servidor al leerla ya no se toma como "lista vacía" (antes
  podía dejar afuera a tus otros dispositivos).
- **Archivos cifrados**: en una conversación cifrada, las imágenes, audios
  y archivos se cifran antes de subirlos (AES-256-GCM) y la clave va dentro
  del mensaje OMEMO (enlaces `aesgcm://`, compatibles con Conversations).
  Al servidor sólo llega el archivo cifrado. Necesita que el servidor
  sirva los archivos por HTTPS.
- Las claves se guardan en `~/.local/share/rhinochat/omemo.db` (0600).

**Adjuntos**
- Los audios se escuchan dentro del globo: ▶/⏸, barra para moverse y
  duración. Suena uno a la vez.
- Las imágenes se ven en miniatura y los **GIF se animan solos**, como
  stickers. Clic para verla en grande en el visor propio (solo "Guardar…"
  y "Cerrar"; Esc o un clic sobre la imagen también cierran). Clic derecho
  para guardar o copiar el enlace.
- Al guardar, el diálogo arranca en la última carpeta que usaste, y lo
  que escribís va siempre al nombre (aunque hayas entrado a una carpeta
  con doble clic); si escribís el nombre sin extensión, se conserva la del
  archivo original.
- Videos y otros archivos (PDF, ZIP…) aparecen como una tarjeta: clic
  para bajarlos y abrirlos.
- Para enviar: el botón de adjuntar junto a Enviar, o arrastrar archivos a
  la conversación. Usa el HTTP File Upload de tu servidor (XEP-0363) y
  avisa si el archivo supera el máximo que acepta.
- Los adjuntos se bajan solos en grupos y de tus contactos. Los de
  desconocidos esperan un clic, porque bajarlos les revela tu dirección IP.
- **Una carpeta por chat**: los adjuntos (los que llegan y los que mandás)
  se guardan en la carpeta oculta `~/.rhinochat/<dirección del contacto o
  del grupo>/` (oculta para que no se borre por error), con
  la fecha adelante y el nombre original: `2026-10-03_foto-luna.jpg`. Así
  se encuentran fácil también desde CrowFiler. La carpeta se cambia en
  Preferencias. Al actualizar, los adjuntos bajados antes se ordenan solos
  en sus carpetas. Si ya tenías adjuntos en la carpeta vieja
  `~/RhinoChat`, RhinoChat la sigue usando y no mueve nada por su cuenta
  (puede ser, por ejemplo, el clon del repositorio, que se llama igual):
  para pasarlos a `~/.rhinochat`, elegí esa carpeta en Preferencias →
  Archivos y memoria y se mueven ahí.
- **Confirmación antes de mandar**: al adjuntar con el botón o al
  arrastrar archivos (desde CrowFiler, PCManFM, etc.) se muestra cada uno
  con su miniatura, a quién va y si va cifrado; se puede destildar alguno
  y nada sale hasta tocar "Enviar".
- **Galería**: el ícono de carpeta en la cabecera de cada chat abre sus
  archivos en pestañas **Imágenes**, **Audios**, **PDF** y **Otros**,
  agrupados por mes, del más nuevo al más viejo. Doble clic abre la
  imagen en el visor (o el archivo con su aplicación); "Abrir carpeta" la
  abre en CrowFiler si está instalado, o en el administrador de archivos
  del sistema. Se actualiza sola cuando llega algo nuevo.

**Administración de grupos**
- Clic derecho sobre un participante: echar, banear (con motivo), dar o
  quitar la voz, y hacer o quitar moderador, miembro, administrador o
  dueño. Solo aparece habilitado lo que tus permisos permiten.
- Botón **Opciones** en la cabecera del grupo (o clic derecho en las
  listas): entrar al conectarse, cambiar el tema, listas de baneados,
  miembros, administradores y dueños (agregar y quitar), salir, quitar de
  la lista y de los marcadores y, si sos dueño, eliminar el grupo.

**Pestaña Recientes**
- Grupos y conversaciones privadas mezclados por último mensaje, del más
  reciente al más viejo; los grupos se reconocen por el avatar cuadrado con
  una insignia de personitas. Debajo, los **Grupos** guardados que todavía
  no tienen mensajes y al final los contactos **Conectados** que no
  aparecieron antes. Cada fila tiene una vista previa ("Vos: …",
  "carla: …") y la hora o el día; con mensajes sin leer, en negrita con su
  contador.
- Los grupos y las conversaciones privadas con mensajes en la última hora
  tienen el fondo de la fila sombreado: verde pastel los grupos y celeste
  pastel los privados (también en la pestaña Contactos). Cuantos más
  mensajes, más fuerte, así se distingue de un vistazo lo movido de lo
  tranquilo, y el color se va apagando solo. Los colores se eligen, o se
  apagan, en **Preferencias → Apariencia → Barra lateral**.
- Cada conversación tiene una **cruz** a la derecha para sacarla de
  Recientes (no borra el historial). Abajo aparece "Se cerró … ·
  Deshacer" durante unos segundos, por si fue sin querer. Una conversación
  privada vuelve sola con el próximo mensaje; un grupo, que puede tener
  mucho movimiento, recién cuando lo abrís de nuevo (desde Grupos o la
  búsqueda). Si la conversación iba cifrada, al cerrarla se vuelven a
  pedir las listas de dispositivos OMEMO (la del contacto y la tuya) y los
  bundles nuevos, así lo próximo que mandes se cifra para los
  dispositivos que haya en ese momento.

**Una sola ventana**
- Si RhinoChat ya está abierto (aunque esté escondido en la bandeja),
  volver a ejecutarlo no abre otro: trae al frente la ventana del que
  está corriendo. Usa el bus de sesión (GApplication, de GLib); sin bus,
  un archivo de bloqueo evita al menos la segunda conexión.

**Bandeja del sistema y avisos**
- El rinoceronte queda en la bandeja del sistema (el área de notificación
  del panel de XFCE), con un globito rojo que cuenta los mensajes
  privados sin leer y, en los grupos, sólo las veces que te nombran (o
  todo, si activaste avisar de todo en los grupos); lo silenciado no
  cuenta. Un clic muestra u oculta la ventana; el clic derecho permite
  cambiar el estado, **Limpiar avisos** o salir.
- **Limpiar avisos** (también en el menú RhinoChat) pone el globito en
  cero y cierra los avisos de escritorio, pero no marca nada como leído:
  no se le manda a nadie el "visto" y las conversaciones siguen en
  negrita con sus no leídos. Lo que llegue después vuelve a contar.
- **Volumen del sonido**, relativo al volumen del sistema: con el parlante
  al lado del selector de estado (abajo a la izquierda), desde la bandeja
  (Volumen de los avisos ▸ Silencio, 25, 50, 75 o 100 %) o en
  Preferencias → Avisos. Al cambiarlo suena una vez para probar; en 0 no
  suena nada. Con WAV escala el sonido él mismo (anda con `paplay` y con
  `aplay`); con OGG le pasa el volumen a `paplay`.
- Cerrar la ventana deja a RhinoChat en la bandeja, todavía conectado.
  Para salir: **Salir** en el menú de la bandeja o en el menú RhinoChat
  (Ctrl+Q). Si el panel no tiene área de notificación, cerrar la ventana
  sale, como antes, para que nunca quede inalcanzable.
- Cuando alguien te escribe aparece un aviso de escritorio con su avatar,
  su nombre y el principio del mensaje; el botón **Abrir** trae la
  ventana con esa conversación. Hay un aviso por conversación, que se
  actualiza con el último mensaje y se cierra solo al leerla. No se avisa
  de la conversación que estás mirando.
- En los grupos se avisa sólo cuando alguien nombra tu apodo (o en los
  mensajes privados del grupo). Clic derecho en un contacto o grupo:
  **Silenciar avisos**.
- En **Preferencias → Avisos**: activarlos o no, ocultar el texto del
  mensaje (sólo se ve quién escribió), avisar de todos los mensajes de
  los grupos y el sonido.
- Cada aviso suena con un sonido corto propio de RhinoChat (dos notas tipo
  marimba, `data/sounds/rhinochat-message.wav`, sintetizado con
  `tools/gen-sound.py`, CC BY-SA 4.0 como el logo). Se toca con paplay o
  aplay, sin cargar GStreamer; en Preferencias se puede apagar o elegir
  otro archivo.
- Los avisos usan el servicio de notificaciones del escritorio
  (xfce4-notifyd en XFCE) por D-Bus, sin librerías extra.

**Varias cuentas**
- En **RhinoChat → Cuentas…** se agregan, editan, desactivan y quitan
  cuentas. Todas se conectan a la vez y sus contactos, grupos y
  conversaciones se ven mezclados en la barra lateral; con más de una
  cuenta, un puntito de color al lado del nombre dice de cuál es (y la
  cabecera de la conversación, desde cuál se escribe).
- En el mismo panel, con una cuenta elegida: **Desconectar** / **Conectar**
  (a mano, sin desactivarla) y **Reconectar**, que corta la conexión
  aunque haya quedado trabada en "Conectando…" o esperando el próximo
  reintento, y vuelve a entrar en el momento.
- Cada instalación usa su propio **recurso** (`rhinochat-` + 4 letras al
  azar, se elige solo la primera vez y se puede cambiar en la cuenta). Antes
  todas usaban `rhinochat`, y dos RhinoChat con la misma cuenta (por
  ejemplo en dos PCs) se echaban uno al otro: el servidor corta la sesión
  vieja cuando entra otra con el mismo recurso. Si igual pasa, abajo a la
  izquierda se avisa y la cuenta no reintenta sola (para no pelearse con
  el otro cliente); se vuelve con Reconectar.
- Se contesta siempre con la cuenta por la que llegó el mensaje. Al
  escribir un mensaje nuevo, agregar un contacto o entrar a un grupo se
  elige la cuenta.
- Cada cuenta tiene su historial, sus claves OMEMO, sus grupos y su
  archivo del servidor. El estado (disponible, ausente…) y el mensaje de
  estado valen para todas; si alguna no se pudo conectar, abajo dice cuál
  y por qué.
- Quitar una cuenta sólo la saca de esta computadora: el historial local y
  las claves quedan, y vuelven si se la agrega otra vez.

**Desconocidos y bloqueo** (XEP-0191)
- Si te escribe alguien que no está en tus contactos, arriba de la
  conversación aparece una barra: **Agregar a contactos**, **Bloquear** o
  **Ignorar** (oculta la barra y seguís hablando).
- Una dirección bloqueada no te puede escribir ni ve cuándo estás
  conectado. La lista se guarda en el servidor, así que vale para todos
  tus dispositivos. También se bloquea y desbloquea con clic derecho en la
  barra lateral, y en **Contactos → Direcciones bloqueadas…** se ve la
  lista completa, se agregan direcciones (o servidores enteros) y se
  quitan.

**Lo que llegó mientras no estabas** (XEP-0313 y XEP-0198)
- Al conectar, RhinoChat le pide al archivo del servidor (MAM) los
  mensajes desde el último que tiene guardado (la primera vez, los de los
  últimos 30 días), incluidos los que mandaste desde el celular. Los
  descifra si vienen con OMEMO, los guarda en orden y marca los no leídos.
- En los grupos pide lo que falta desde el último mensaje guardado al
  **archivo de la sala** (MAM de la sala), en orden y de a páginas: el
  historial que manda la sala al entrar suele ser corto (20 mensajes en
  Prosody) y antes se perdía el resto. Si la sala no tiene archivo, usa
  ese historial como antes.
- **Mensajes anteriores:** al subir hasta arriba de una conversación se
  cargan 100 más de lo guardado y, cuando no hay más guardados, se le
  piden al archivo del servidor (tu archivo en los chats, el de la sala en
  los grupos), sin perder de vista lo que estabas leyendo. Lo cifrado con
  OMEMO de antes de que existiera este dispositivo no se puede leer y no
  se agrega.
- Las copias (XEP-0280) traen a RhinoChat lo que mandás y recibís en otro
  dispositivo mientras está conectado.
- Usa Stream Management: si la conexión se corta un momento, intenta
  retomar la sesión sin perder mensajes; si el servidor no lo permite,
  arma una nueva y el archivo completa lo que faltó.

**Completar apodos en los grupos**
- Escribí una o más letras y apretá **Tab**: se completa con el apodo de
  alguien de la sala (sin importar mayúsculas ni tildes). Tab otra vez
  pasa al siguiente que coincida, Mayús+Tab al anterior. Al principio del
  mensaje agrega ": " (como en IRC); en el medio, un espacio. También
  anda después de "@".

**Reacciones** (XEP-0444)
- Las reacciones con emojis que pone la gente (por ejemplo desde
  Conversations) aparecen debajo del globo; pasando el mouse se ve quién
  puso cada una. Clic derecho sobre un mensaje → **Reaccionar** para
  poner o sacar 👍 ❤️ 😂 😮 😢 🙏 👌, en chats y en grupos. Como en
  Conversations, las reacciones viajan sin cifrar aunque la conversación
  use OMEMO.
- Los mensajes OMEMO "sólo de claves" (sin texto), que Conversations manda
  para armar o renovar la sesión con algún dispositivo, ya no aparecen
  como "[mensaje cifrado que no se pudo leer]".

**Correcciones y avisos de lectura**
- **Mensajes corregidos** (XEP-0308): la corrección reemplaza al globo
  original y queda marcado "editado", también en el historial. Con la
  entrada vacía, **↑** carga tu último mensaje para corregirlo (Enter
  envía, Esc cancela). Funciona en chats y en grupos. Para corregir uno
  anterior: clic derecho sobre el globo → **Editar**.
- **Borrar para todos** (XEP-0424): clic derecho sobre un mensaje tuyo
  (texto, imagen o archivo) → **Borrar para todos…**. Queda "Borraste este
  mensaje" en su lugar, acá y en las apps de los demás que lo soportan
  (Conversations, Gajim, Dino…); las que no, lo siguen mostrando. Si otro
  borra un mensaje suyo, también se ve así en RhinoChat. En grupos se usa
  el id que le dio la sala.
- **Borrar sólo para mí**: lo quita del historial de esta computadora; los
  demás lo conservan. También en el clic derecho, junto con **Copiar el
  mensaje entero**.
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
- Participantes con su rol, tema del grupo y reconexión automática. En la
  cabecera se ve sólo la primera línea del tema; **más…** lo muestra
  entero, con los enlaces que se pueden abrir.
- La lista de grupos se guarda en el servidor (marcadores XEP-0402), así
  que se sincroniza con tus otros dispositivos.
- Un grupo con mensajes nuevos no abre pestañas solo: se marca en negrita.

**De la 0.1**
- TLS obligatorio y fijado de certificados autofirmados por su huella.
- Carbons, historial en SQLite (se migra solo desde la 0.1), estados con
  mensaje y cierre ordenado con SIGTERM.

## Dependencias

**Slackware 15.0** (32 o 64 bits)

| Paquete | Serie | Para qué |
|---|---|---|
| `gtk+2` | l | interfaz |
| `sqlite` | ap | historial |
| `openssl`, `curl` | n | TLS, OMEMO, bajar y subir adjuntos |
| `gstreamer`, `gst-plugins-base` | l | escuchar audios |
| `gst-plugins-good`, `gst-plugins-libav` | l | decodificadores (los `.m4a` de Conversations son AAC) |
| **`libstrophe`** | SlackBuilds.org | XMPP — **no viene con Slackware** |
| `gcc`, `make`, `pkg-config` | d | compilar |
| `gettext-tools` | d | traducciones (opcional) |

Lo único que Slackware no trae es **libstrophe**. Para OMEMO no hace falta
instalar nada: libomemo-c y protobuf-c vienen dentro del código
(`third_party/`, ver su README) y se compilan junto con el programa. Su SlackBuild (0.14.0,
con expat y OpenSSL, que sí vienen) está incluido en
`slackbuild/deps/libstrophe/`, y `./install.sh --deps` lo baja, verifica
el md5, lo compila y lo instala solo. También se puede usar el de
SlackBuilds.org (`libraries/libstrophe`) o `sbopkg`.

**Debian / Ubuntu**

```sh
sudo apt install build-essential pkg-config gettext libgtk2.0-dev libstrophe-dev \
    libsqlite3-dev libcurl4-openssl-dev libgstreamer1.0-dev \
    libgstreamer-plugins-base1.0-dev gstreamer1.0-plugins-good gstreamer1.0-libav libssl-dev
```

Probado con libstrophe 0.13 (Ubuntu 24.04) y 0.14. La 0.13.0 tiene un bug
con los certificados rechazados que RhinoChat esquiva (ver *Nota técnica*).

## Instalar

La forma fácil, desde la carpeta del código:

```sh
./install.sh                  # compila e instala en /usr/local
./install.sh --deps           # además instala lo que falte (ver abajo)
./install.sh --prefix /usr    # en otro lugar
```

`install.sh` detecta el sistema y revisa las dependencias. Si falta algo,
dice qué instalar; con `--deps` lo instala solo: con `apt` en
Debian/Ubuntu y, en Slackware, compilando libstrophe con su SlackBuild. Pide la contraseña de root (con `sudo` o
`su`) solo para el paso de instalar.

Queda en el menú, en *Internet*, con su ícono en todos
los tamaños.

**A mano, con make**

```sh
make
sudo make install             # PREFIX=/usr/local por defecto
```

**Paquete de Slackware (SlackBuild)**

```sh
./install.sh --package           # con libstrophe ya instalado
./install.sh --deps --package    # compila e instala también libstrophe
```

Eso usa `slackbuild/build-all.sh`: si hace falta, primero compila e instala
libstrophe desde `slackbuild/deps/` (bajando la fuente y verificando su
md5); después arma el `.tgz` de
RhinoChat con `slackbuild/rhinochat.SlackBuild` y lo instala con `upgradepkg`.
Los paquetes quedan en `/tmp`. El SlackBuild detecta solo si la máquina es
i586/i686 (32 bits) o x86_64, y también sirve suelto, al estilo
SlackBuilds.org, con `rhinochat-0.3.0.tar.gz` en `slackbuild/`.

## Desinstalar

```sh
./uninstall.sh                # quita lo que instaló install.sh o el paquete
./uninstall.sh --purge        # además borra tu configuración (pregunta antes)
```

Si se instaló como paquete de Slackware, `uninstall.sh` usa `removepkg`
(también se puede correr `removepkg rhinochat` directamente). Si se instaló a
mano: `sudo make uninstall`, con el mismo `PREFIX`.

`--purge` borra `~/.config/rhinochat`, `~/.local/share/rhinochat` y
`~/.cache/rhinochat`: **la cuenta, la contraseña guardada y todo el
historial de chats**. Antes de borrar muestra la lista y pregunta.
libstrophe no se desinstala sola (`removepkg libstrophe` si ya no la usás).

## Idiomas

| Idioma | Código |
|---|---|
| Español | `es` |
| English (idioma base del código) | `en` |
| Português (Brasil) | `pt` |
| Français | `fr` |
| Italiano | `it` |
| Deutsch | `de` |

RhinoChat usa el idioma del sistema (`LANG`). Para probar otro sin cambiar
nada:

```sh
LANGUAGE=fr rhinochat
```

Si el idioma del sistema no está en la lista, aparece en inglés. Las
traducciones están en `po/` y se compilan con `msgfmt` (paquete
`gettext-tools` en Slackware, `gettext` en Debian/Ubuntu); sin él, el
programa se compila igual, pero solo en inglés. Las correcciones son
bienvenidas: se editan en `po/LANG.po` y se prueban con `make` y
`./rhinochat`, que encuentra solo las traducciones de la carpeta `locale/`.

Para agregar un idioma:

```sh
msginit -i po/rhinochat.pot -o po/nl.po -l nl_NL.UTF-8   # crear y traducir
echo nl >> po/LINGUAS
make
```

Después de cambiar textos en el código, `make pot` actualiza la plantilla
y los `.po`.

## Memoria

RhinoChat está pensado para andar bien en máquinas viejas (Slackware 15
de 32 bits con 4 GB). Conectado y con un chat abierto ocupa unos 40-50 MB
en total, de los que unos 10 MB son propios: el resto son bibliotecas que
comparte con las demás apps GTK2. Para que no crezca con el uso:

- Los avatares se leen ya achicados al tamaño en que se muestran y no se
  guarda el original (importa en grupos grandes).
- Los adjuntos se bajan de a 3 a la vez, empezando por los más nuevos.
- GStreamer se inicia recién con el primer audio.
- La galería sólo tiene en memoria las miniaturas que se ven; las que
  quedan lejos vuelven a ser un ícono.
- La memoria que se libera (al cerrar pestañas, la galería, la búsqueda, y
  cada 10 minutos) se le devuelve al sistema.
- En Preferencias → Memoria: cuántos mensajes se guardan en pantalla por
  conversación (300 por defecto) y liberar las conversaciones que no estás
  mirando después de unos minutos (10 por defecto); se vuelven a cargar
  del historial al volver.

## Uso

```sh
rhinochat            # normal
rhinochat --debug    # muestra todo el tráfico XMPP en la terminal
```

- Un clic en un contacto, grupo o reciente abre la conversación. El botón
  ⓘ de la cabecera muestra la información del contacto o del grupo.
- Si se corta la conexión (o la PC vuelve de una suspensión), RhinoChat
  reconecta solo: reintenta a los 5, 10, 20 y 40 s y después cada minuto,
  hasta que vuelva la red. Cada minuto le hace un ping al servidor para
  darse cuenta enseguida si la conexión quedó muerta.
- Enter envía y Shift+Enter agrega una línea.
- ↑ con la entrada vacía corrige el último mensaje; Esc cancela.
- Ctrl+W cierra la conversación.
- Ctrl+F busca en la conversación y Ctrl+Shift+F en todas (también la
  lupa de la cabecera).
- Ctrl+M abre una conversación nueva, Ctrl+B agrega un contacto,
  Ctrl+G une o crea un grupo y Ctrl+P abre las preferencias.
- En un grupo, doble clic sobre un participante lo menciona y clic derecho
  muestra su ficha.

## Archivos

| Archivo                               | Contenido                       |
|---------------------------------------|---------------------------------|
| `~/.config/rhinochat/rhinochat.conf`        | cuentas y preferencias (0600)   |
| `~/.local/share/rhinochat/history.db`    | historial SQLite (0600)         |
| `~/.local/share/rhinochat/omemo.db`      | claves OMEMO (0600)             |
| `~/.cache/rhinochat/avatars/`            | avatares (nombre = SHA-1)       |
| `~/.rhinochat/<chat>/`                   | adjuntos, una carpeta por chat o grupo (antes `~/RhinoChat`) |
| `~/.cache/rhinochat/files/`              | descargas en curso              |
| `~/.cache/rhinochat/thumbs/`             | miniaturas de la galería        |
| `$PREFIX/share/rhinochat/fonts/`         | fuente de emojis (instalada con el programa) |

### Pasar todo a otra PC

**RhinoChat → Exportar todo…** guarda en un solo `.tar.gz` las cuentas,
preferencias, grupos, todo el historial y, según lo que marques, los
adjuntos, las claves OMEMO, las contraseñas guardadas (de entrada no) y los
avatares. Las bases SQLite se copian de forma coherente aunque RhinoChat
esté abierto. En la PC nueva: **RhinoChat → Importar respaldo…**, elegís el
archivo y RhinoChat se reinicia con todo; lo que hubiera antes queda al lado
como `*.old-FECHA`. La PC nueva genera su propio recurso, y si la carpeta de
adjuntos que usabas no existe ahí, van a `~/.rhinochat`.

Si llevás las claves OMEMO, usalas en una sola PC: si las dos siguen
conectadas con las mismas claves, las sesiones cifradas se rompen. Si no
las llevás, la PC nueva es un dispositivo OMEMO nuevo. El archivo tiene el
historial sin cifrar: guardalo en un lugar seguro.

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

1. **Cuentas:** crear cuentas desde RhinoChat
   (XEP-0077) y elegir con qué cuenta agregar un contacto o un grupo.
   También estados personalizados al estilo ICQ, tu avatar con recorte,
   la edición del perfil y notificaciones del sistema (D-Bus)
   configurables por contacto o por grupo: todo, solo menciones o
   silencio.
2. **Más sobre mensajes:**
   - grabar notas de voz;
   - pegar capturas de pantalla y quitar la ubicación (EXIF) de las fotos
     antes de enviarlas;
   - reacciones con emojis (XEP-0444).
3. **Buscar salas públicas** en tu servidor y en los servidores de tus
   contactos (disco#items).
4. **OMEMO, siguientes pasos**: reparar sesiones rotas automáticamente,
   OMEMO 2 (`urn:xmpp:omemo:2`) cuando lo adopten los demás clientes, y
   escanear la huella con un código QR.

## Cambio de nombre

RhinoChat se llamó "Corvus" en sus primeras versiones. Al iniciarse por
primera vez, mueve solo `~/.config/corvus`, `~/.local/share/corvus` y
`~/.cache/corvus` a sus equivalentes `rhinochat`, sin perder la cuenta, el
historial, los grupos ni los avatares.

## Ícono

Hay dos dibujos, los dos en `data/icons/make_icons.py`, el mismo archivo en
los ocho programas de la familia, así todos siguen siendo del mismo juego
(estilo GNUstep / WindowMaker: luz arriba a la izquierda, sombra suave y
contorno fino):

- **El ícono** (`rhinochat.svg` y PNG de 16 a 256 px): dos globos de charla,
  uno grande azul con los tres puntitos y uno naranja que le contesta, en
  grande y llenando el cuadrado, con el rinoceronte chico abajo a la
  izquierda. De 16 a 24 px va sin el animalito y con el contorno más grueso.
  Es el de la ventana, la barra de tareas, el menú y el dock de WindowMaker:
  cada programa de la familia tiene su forma y su color, para reconocerlo de
  un vistazo.
- **El logo** (`rhinochat-logo.svg` y PNG de 48 a 256 px): el animal grande, de
  perfil, con su objeto. Va en *Ayuda → Acerca de* y en este README.

<p align="center"><img src="data/icons/rhinochat-48.png" alt="ícono a 48 px" width="48" height="48"> &nbsp; <img src="data/icons/rhinochat-24.png" alt="ícono a 24 px" width="24" height="24"> &nbsp; <img src="data/icons/rhinochat-16.png" alt="ícono a 16 px" width="16" height="16"> &nbsp; &nbsp; &nbsp; <img src="data/icons/rhinochat-logo-64.png" alt="logo" width="64" height="64"></p>
<p align="center"><sub>El ícono a 48, 24 y 16 px (como en la barra de tareas) y el logo.</sub></p>

Para retocarlos se edita ese archivo y se corre `make icons`.
Necesita `rsvg-convert` (librsvg, serie l de Slackware; `librsvg2-bin` en
Debian/Ubuntu). `python3 data/icons/make_icons.py --hoja logos.png` dibuja
los ocho juntos, íconos y logos.

## Apoyá el proyecto

Este programa y los demás de la familia son software libre, hechos en
Uruguay en mis ratos libres. Si te sirven y querés ayudar a que la manada
siga creciendo, podés hacer una donación por PayPal:

<p align="center"><a href="https://www.paypal.com/donate/?hosted_button_id=79X56QG5C8SQ6"><img src="https://img.shields.io/badge/Donar_con-PayPal-00457C?style=for-the-badge" alt="Donar con PayPal"></a></p>

También ayuda mucho avisar de errores, proponer mejoras o sumar una
traducción. ¡Gracias!

## Licencia

Código: GNU GPL v3 o posterior (ver `COPYING`). Copyright © 2026 Santiago Roland Alvarez (@asterismo).
Logo, un rinoceronte en estilo GNUstep (`data/rhinochat.svg` y `data/icons/`,
dibujados en `data/icons/make_icons.py`): CC BY-SA 4.0.
Incluye libomemo-c (GPL-3.0) y protobuf-c (BSD-2-Clause) en `third_party/`.
La fuente Noto Color Emoji 2.047 (`data/fonts/`, © Google) es SIL Open Font
License 1.1 (`data/fonts/OFL.txt`). La lista de emojis del selector
(`src/emoji_data.c`) se genera con `tools/gen-emoji.py` a partir de
`emoji-test.txt` de Unicode y de los nombres CLDR del paquete `emoji` de
PyPI (BSD).
