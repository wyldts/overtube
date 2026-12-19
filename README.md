# OverTube

OverTube es un fork de NxTube (más abajo está su README original) que añade a
YouTube para Nintendo Switch lo siguiente. Por dentro, sus piezas conservan el
nombre de WyldTube (el servicio WyldTube Mini, la carpeta `config/wyldtube` y el ZIP).

- **Ventana flotante** dentro de YouTube: el minirreproductor de TizenTube se
  arrastra con el dedo o se mueve con la cruceta, cambia de tamaño (5 tamaños),
  se pega a los bordes y recuerda su posición. Los subtítulos se ocultan
  mientras está abierta. Tocarla (o pulsar A en modo mover) vuelve al vídeo a
  pantalla completa.
- **WyldTube Mini**: al pulsar HOME mientras suena un vídeo (o con "Pasar al
  minirreproductor" en el panel), el vídeo sigue en un servicio aparte
  (sysmodule), también dentro de los juegos. En cuanto suena, el Mini cierra
  YouTube para que puedas abrir otro juego (se puede desactivar). Al volver a
  abrir YouTube, el vídeo sigue en el mismo segundo.
- **Ventana de vídeo encima del juego (PiP)**: desde el overlay, el vídeo se
  ve en una ventana (360p desde la 1.10.0, o 240p; sincronizado con
  el audio) mientras juegas; el juego sigue recibiendo los botones. Se arrastra con el dedo y se
  queda donde la sueltas; también hay cuatro posiciones y tres tamaños.
- **OverTube: YouTube dentro del overlay** (desde la 1.6.0; con ese nombre
  desde la 1.7.0): una pantalla nativa con el
  aspecto de YouTube, sin anuncios y sin abrir la app: inicio (con lo
  relacionado con lo último que viste, historial, música, videojuegos,
  noticias y directos), búsqueda con teclado en pantalla y búsquedas recientes,
  resultados y página del vídeo con "A continuación" y reproducción automática.
  Desde la 1.8.0, con **directos** (empiezan donde va la emisión; ±10 s y
  pausa dentro de la última hora que guarda YouTube) y **cuenta de YouTube**
  opcional («Para ti» y «Suscripciones»). Desde la 1.9.0, con una sección de
  **Shorts**: al terminar uno empieza el siguiente.
  Dos tamaños: una **franja** a la izquierda (para usarla con el juego al lado)
  y **pantalla completa**, en cuadrícula como la app de YouTube.
- **Ajustes de OverTube** (la rueda): miniatura, título, progreso, una fila de
  iconos (repetir, −10 s, pausa, +30 s, detener), los dos volúmenes y, en
  submenús, «Ajustes rápidos», «Ventana de vídeo» y «Ayuda y créditos».
- **Ajustes rápidos** (1.9.0): como el menú de acceso rápido de la consola,
  pero dentro de OverTube, que va fluido con el vídeo sonando: hora, batería,
  Wi-Fi, brillo, brillo automático, modo avión y apagar la pantalla.
- **Cola, seguir donde lo dejaste y velocidad** (1.10.0): mantén pulsado un
  vídeo (o ZR) para ponerlo en la cola («Reproducir a continuación»); cada
  vídeo sigue en el segundo en que lo dejaste, con una barra roja en la
  miniatura; y el vídeo se puede ver de 0,75x a 2x sin que cambie el tono de
  la voz.
- **Aviso de versiones nuevas** (1.10.0): en «Ayuda y créditos» sale cuando
  hay una versión nueva de OverTube en GitHub (se puede desactivar).
- **Panel de ajustes y diagnóstico** en español dentro de YouTube.

> **No oficial.** OverTube no tiene relación con YouTube ni con Google
> ni con Nintendo. Usa APIs internas de YouTube que pueden cambiar o dejar de
> funcionar en cualquier momento, y su uso puede ir contra las condiciones de
> YouTube. Si inicias sesión, mejor con una cuenta secundaria: la clave de la
> sesión queda sin cifrar en la SD. Úsalo bajo tu responsabilidad; se ha
> probado en una sola consola (Atmosphère 1.12.3, firmware 23.6.0).

## Capturas

| | |
| --- | --- |
| ![Ventana de vídeo encima del juego](docs/capturas/01-ventana-sobre-juego.jpg) | ![Controles de la ventana](docs/capturas/02-controles-ventana.jpg) |
| Ventana de vídeo encima del juego | Sus controles: ampliar, ±10 s, pausa, ajustes y cerrar |
| ![YouTube dentro del overlay](docs/capturas/03-youtube-sobre-juego.jpg) | ![Página del vídeo](docs/capturas/04-reproduciendo.jpg) |
| OverTube en la franja, con el juego al lado (la barra roja: lo que ya viste) | Página del vídeo con «A continuación» |
| ![Búsqueda](docs/capturas/05-busqueda.jpg) | ![Pantalla completa](docs/capturas/06-pantalla-completa.jpg) |
| Búsqueda con teclado táctil | Pantalla completa, en cuadrícula |
| ![Vídeo a pantalla completa](docs/capturas/07-video-pantalla-completa.jpg) | ![Ajustes de OverTube](docs/capturas/08-ajustes.jpg) |
| El vídeo a pantalla completa | Ajustes de OverTube |
| ![Ajustes rápidos](docs/capturas/09-ajustes-rapidos.jpg) | ![Más ajustes](docs/capturas/10-mas-ajustes.jpg) |
| Ajustes rápidos | Más ajustes |
| ![Tarjeta de reproducción](docs/capturas/11-tarjeta.jpg) | ![En otro juego](docs/capturas/12-otro-juego.jpg) |
| Tarjeta de reproducción (L3 + R3) | La ventana en otro juego |
| ![Cola](docs/capturas/13-cola.jpg) | ![Velocidad](docs/capturas/14-velocidad.jpg) |
| La cola («Reproducir a continuación») | Página del vídeo con «Siguiente (cola)» y la velocidad |

## Instalación

Descarga `WyldTube-<versión>-SD.zip` de
[Releases](https://github.com/wyldts/overtube/releases) y copia su contenido en la raíz de la
tarjeta SD (acepta sobrescribir) y reinicia la consola. Necesitas Atmosphère y,
para el overlay, Tesla (nx-ovlloader + Tesla Menu) o Ultrahand.

**OverTube no necesita la app de YouTube** ni TizenTube: el servicio WyldTube Mini
pide los vídeos a YouTube por su cuenta. La app de YouTube solo hace falta para
la ventana flotante dentro de ella y para seguir con el vídeo al pulsar HOME; si
no la tienes, el módulo de YouTube del ZIP no hace nada.

| Ruta en la SD | Qué es |
| --- | --- |
| `atmosphere/contents/01003A400C3DA000/exefs/` y `05003A400C3DA000/exefs/` | Módulo de YouTube (NxTube + WyldTube) |
| `atmosphere/contents/4200000000005754/` | WyldTube Mini (arranca con la consola) |
| `switch/.overlays/wyldtube-mini.ovl` | Overlay OverTube |
| `config/wyldtube/` | Certificados, clientes de YouTube, estado y registro (`log.txt`); en `licencias/`, los textos de las licencias |

## Uso

| Acción | Cómo |
| --- | --- |
| Abrir el minirreproductor | Opción "MP" de TizenTube en el reproductor |
| Volver al vídeo normal | Toca la ventana flotante, o modo mover + A |
| Mover la ventana | Arrástrala, o pulsa el botón de atajo y usa la cruceta |
| Cambiar el tamaño | En modo mover: R / ZR / + agranda, L / ZL / − encoge |
| Salir del modo mover | B o el botón de atajo (la posición se guarda) |
| Abrir el panel | Botón de atajo sin minirreproductor, o ↑ ↑ ↓ ↓ ← → ← → |
| Seguir viendo fuera de YouTube | En el vídeo, Configuración → "WyldTube Mini (ventana flotante)"; o pulsa HOME mientras suena; o en el panel "Pasar al minirreproductor" |
| Controlar el audio en un juego | Abre el overlay (Tesla: L + ↓ + R3; Ultrahand: ZL + ZR + ↓) → OverTube → la rueda |
| Ver el vídeo encima del juego | En los ajustes de OverTube: "Ventana de vídeo" → "Mostrar la ventana" |
| Volver a YouTube desde la ventana | Toca la ventana y después el icono de ampliar (arriba a la izquierda); la rueda abre los ajustes |
| Ajustes rápidos | En los ajustes, "Ajustes rápidos": brillo, brillo automático, modo avión, apagar la pantalla (cualquier botón o toque la enciende), hora, batería y Wi-Fi |
| Volver al menú desde la ventana | El combo del overlay; B en el menú vuelve a la ventana |
| Quitar la ventana | La X de la ventana; o en los ajustes, "Ventana de vídeo" → "Quitar ventana" |
| Abrir YouTube en el overlay | En Ultrahand, la entrada **OverTube**; o directamente L + R + ↓ (desde la segunda vez, ver abajo) |
| Tarjeta de reproducción | L3 + R3 (pulsar los dos sticks): sale arriba a la derecha con la miniatura, el título, la barra (arrástrala para saltar), −10 s, pausa, +10 s, siguiente y la rueda de ajustes. Con el mando: A pausa, ← / → 10 s, R siguiente, Y ajustes, X abre OverTube. Se cierra con B, con el mismo combo o tocando fuera; si estaba la ventana flotante, vuelve |
| Buscar | La lupa (o X); escribe con el teclado o el táctil. Y borra, X pone un espacio, + busca |
| Teclado táctil | La tecla se marca y se ve en grande bajo el dedo; cuenta al levantarlo, así que puedes deslizar hasta la buena. Mantén "Borrar" para borrar seguido; la × de la caja vacía la búsqueda |
| Pantalla completa / franja | El icono de al lado de la rueda, o en los ajustes "Ventana de vídeo" → "Pantalla completa" |
| Calidad del vídeo | En los ajustes, "Ventana de vídeo" → "Calidad": 360p (por defecto) o 240p |
| Poner un vídeo en la cola | Mantén pulsado el vídeo en una lista (o ZR con él marcado). La ficha «Cola» del inicio los enseña; ahí, mantenerlo pulsado lo quita. Al terminar un vídeo, o con «Siguiente», suena el primero de la cola |
| Seguir donde lo dejaste | Automático: al abrir un vídeo que ya habías empezado sigue en ese segundo (un poco antes). La barra roja de la miniatura dice cuánto viste |
| Velocidad | En los ajustes, «Más ajustes» → «Velocidad» (1x, 1,25x, 1,5x, 1,75x, 2x, 0,75x); también en la página del vídeo. Los directos van siempre a 1x |
| Aviso de versiones nuevas | En los ajustes, «Ayuda y créditos»: dice «Nueva vX» si hay una. Se desactiva en «Ayuda y créditos» → «Avisos de versiones» |
| Si el Mini se ha parado | OverTube lo vuelve a lanzar solo; si no, en los ajustes "Servicio Mini" (A) |
| Iniciar sesión en YouTube | En los ajustes, "Cuenta" (A): abre youtube.com/activate en el móvil o el PC y escribe el código que sale. Para cerrar la sesión, A dos veces en la misma opción |
| Ver un directo | Ficha "En directo" del inicio, o búscalo; en vez del tiempo sale «EN DIRECTO». R no adelanta más allá de lo emitido; L retrocede |
| Pausa y ±10 s (en las listas) | Y pausa o reanuda; L / R (solos) retroceden o avanzan 10 s |
| Ajustes | La rueda (o +); en la ventana flotante, la rueda de sus controles |
| Volumen del juego | En los ajustes, "Volumen del juego" (aparte de "Volumen de OverTube"). Las dos barras enseñan lo que se oye: se mueven con los botones de volumen de la consola |
| Minimizar el vídeo | La flecha de arriba a la izquierda del vídeo (o B): vuelve a la lista y el vídeo sigue en la barra de abajo |
| Aviso y licencias | En los ajustes, "Ayuda y créditos" → "Aviso y licencias" (A) |
| Seguir viendo encima del juego | En la página del vídeo, "Ventana flotante". Mientras se ve, el táctil es de la ventana; para tocar el juego, escóndela en un borde (arrástrala contra él) o ciérrala |

Los combos de OverTube (L + R + ↓) y de la tarjeta (L3 + R3) se apuntan en
Ultrahand la primera vez que abres OverTube desde su menú; desde entonces
funcionan en cualquier juego. Hasta la 1.9.1 el combo de OverTube era R + ↓,
que algunos juegos también usan; al actualizar se cambia solo a L + R + ↓
(si lo habías cambiado tú a otro, se respeta). Si otro overlay ya usaba uno de esos combos, no
se toca. Para cambiarlos: Ultrahand → OverTube → Y ("Key Combo" y "Launch
Modes"). En los ajustes de OverTube se ven los que están puestos.

El botón de atajo por defecto es amarillo (405), L3 o R3; se puede cambiar en
el panel. El relevo al Mini al pulsar HOME se puede desactivar en el panel
("Seguir en WyldTube Mini al pulsar HOME"), y el cierre automático de YouTube
también ("Cerrar YouTube al pasar al Mini"). Si el relevo falla, mira
`config/wyldtube/youtube_log.txt` (lado de YouTube) y `config/wyldtube/log.txt`
(lado del Mini). Las líneas `js: menu ...` dicen qué menús abrió YouTube y si se
añadió la entrada de WyldTube Mini. Si el Mini se cae, en vez de la pantalla de
error de Atmosphère deja `config/wyldtube/crash_mini.txt` (fallo de memoria,
`abort()` o excepción sin capturar, con la cadena de llamadas) y se cierra solo:
la consola sigue funcionando y OverTube lo vuelve a lanzar. El registro de la
vez anterior queda en `config/wyldtube/log_anterior.txt`.

## Cómo funciona

1. `assets/wyldtube.js` (se inyecta después de TizenTube) avisa a la parte
   nativa cada pocos segundos de qué vídeo suena y en qué segundo, mediante
   peticiones a `*.wyldtube.invalid` que intercepta el hook de CSP (no salen a
   Internet).
2. `source/program/TitleSpecific/YouTube/WyldTube.cpp` vigila los mensajes de
   foco de `nn::oe`. Al pasar a segundo plano escribe en
   `config/wyldtube/cmd.txt` la orden `play <id> <segundo>`; al volver lee
   `state.txt`, para el Mini y le pasa el segundo a la página.
3. WyldTube Mini (`mini/sysmodule`) pide a YouTube (InnerTube) la URL del
   audio Opus, lo descarga a trozos en otro hilo, lo desmultiplexa (WebM),
   lo decodifica con libopus y lo reproduce con `audout`. Publica su estado en
   `state.txt` y la miniatura en `thumb.rgba`.
4. El overlay (`mini/overlay`, libtesla) lee ese estado y escribe órdenes en
   `cmd.txt`.
5. Ventana de vídeo: mientras el overlay pide fotogramas, el Mini descarga
   además el vídeo VP9 de baja resolución (itag 242, 240p, o 278, 144p), lo
   decodifica con libvpx siguiendo el reloj del audio y lo convierte a
   RGBA4444 con tramado. El overlay los pide por IPC al servicio `wyldtb`
   (ver `mini/common/wyldtube_mini.hpp`) y los dibuja con su capa visible pero
   sin quedarse los botones (modo "passthrough", añadido a libtesla en
   `mini/overlay/lib/libtesla/tesla.hpp`, marcado con "WyldTube"). Si nadie
   pide fotogramas durante 2,5 s, el Mini deja de descargar y decodificar
   vídeo.
6. **Modo HLS** (desde la 1.3.0): YouTube corta pronto a los clientes sin
   sesión con "Inicia sesión para confirmar que no eres un bot". Si el cliente
   no da enlaces directos (como IOS_PRODUCER, el segundo de la lista desde la
   1.3.3, o IOS), el Mini usa la lista HLS
   (`hlsManifestUrl`): audio AAC por trozos de unos 5 s (ID3 + ADTS,
   `adts.cpp`), decodificado con FAAD2 (`third_party/faad2`, desde la 1.8.0;
   antes era Helix, cuya licencia RPSL no es compatible con la GPL) y pasado
   a 48 kHz (`aac.cpp`), y vídeo VP9 en MP4
   fragmentado (`fmp4.cpp`) con el mismo libvpx. Si la lista no trae VP9 (es
   lo normal con IOS_PRODUCER), desde la 1.4.0 el vídeo es H.264 de 240p (o
   360p con la orden `calidad 360`, que manda OverTube si se elige) en
   MPEG-TS (`ts.cpp`), decodificado con el decodificador H.264 de ffmpeg
   (switch-ffmpeg de devkitPro) enlazado solo, sin la lista de códecs
   (`h264.cpp`). Desde la 1.10.0 el 360p es lo normal (se elige en
   `overlay.txt`, `calidad=360|240`): ocupa unos 2,3 MB de código y otros 2,3 MB de memoria al
   decodificar. Las listas se guardan
   comprimidas (`hls.cpp`). Un cliente bloqueado se deja de usar 30 minutos.
   No todos los vídeos traen lista HLS.

7. **YouTube en el overlay** (1.6.0, `mini/overlay/source/youtube.hpp`): el
   Mini hace las búsquedas y las listas en InnerTube con el cliente de TV
   (`browse.cpp`, sin sesión ni anuncios) y deja el resultado en
   `results.txt` y las miniaturas en `results.rgba` (RGBA4444). El overlay
   escribe la búsqueda en `query.txt` y pide `search`, `related <id>` o
   `history` por `cmd.txt`. La pantalla completa es un lienzo de 960x540 que
   el sistema amplía a toda la pantalla: el cargador de overlays solo da unos
   6 MB de memoria y un lienzo de 1280x720 no cabe con las miniaturas. La capa
   cambia de tamaño sin cerrar el overlay (`Renderer::resize` en libtesla).
   La memoria del framebuffer se aparta una sola vez al arrancar, para el
   lienzo grande, y se reutiliza en cada cambio: así no depende de que quede
   un bloque libre seguido en un heap ya troceado. La caché de letras tiene
   un tope, y la fuente china del sistema sirve de respaldo para los títulos.
   Desde la 1.8.0 las listas se leen sin montar el árbol JSON entero (se
   buscan los vídeos en el texto y se lee cada uno aparte), y el tamaño máximo
   de la respuesta depende de la memoria libre.

8. **Directos** (1.8.0): con `isLive`, el Mini usa la lista HLS en modo
   directo (`HlsPlaylist::SetLive`): los trozos se numeran con el número de
   secuencia de YouTube (`/sq/N/`, el mismo en audio y vídeo) y las
   direcciones de los siguientes salen de la del último cambiando ese número,
   así que la lista no se vuelve a pedir. El instante de cada trozo es número
   × duración, y el reloj de los trozos (PTS de 33 bits, que vuelve a 0 cada
   26,5 h) se pasa a esa cuenta con `LiveClock`, que fija el audio y usa el
   vídeo, para que vayan a la par. Se empieza dos trozos por detrás de lo
   último publicado; un 404 de un trozo que aún no existe se espera (hasta
   unos 45 s; después se vuelve a pedir el vídeo y, si ya no es directo, se
   da por terminado). `state.txt` lleva `live=1` y `position=0` (para que
   YouTube, al volver, vaya a lo que se emite).

9. **Cuenta** (1.8.0, `account.cpp`): inicio de sesión con código del
   cliente de TV de YouTube (OAuth «device flow»: `login` pide el código y
   espera en su propio hilo; el estado y el código van en `login.txt`). La
   clave de la sesión (refresh token) queda en `config/wyldtube/cuenta.txt`
   **sin cifrar**: quien tenga la SD puede usar la cuenta para ver y cambiar
   cosas de YouTube (no la contraseña). `logout` la borra y la anula en
   Google. Solo se usa para `feed home` («Para ti») y `feed subs`
   («Suscripciones»); la reproducción sigue sin sesión, así que los vídeos
   no se apuntan en el historial de la cuenta.

10. **Volumen del juego** (1.8.0, `game_volume.cpp`): `game-volume` baja el
   volumen de la aplicación abierta con `aud:a` (firmware 11.0.0 o más), con
   el pid de `pm:dmnt`, como sys-tune. El sistema lo devuelve a su valor en
   algunos momentos, así que, mientras no esté al 100 %, el Mini lo vuelve a
   poner cada 100 ms. Al 100 % no se toca (y al cerrarse, el Mini lo deja al
   100 %). Se guarda en `state.txt` (`gameVolume`). `aud:a` admite una sola
   sesión: con sys-tune puede no estar disponible (lo dice el registro).
   Las barras de OverTube enseñan lo que se oye (la parte propia por el
   volumen del sistema, que el Mini lee con `audctl` y pone en `state.txt`
   como `systemVolume`), así que se mueven con los botones de volumen. La
   orden `mix overtube|game <0-100>` pide un volumen oído: si pasa del
   volumen del sistema, el Mini sube el del sistema y baja la parte del otro
   para que el otro no cambie.

11. **Ventana flotante** (1.8.0): toma la forma del vídeo (los Shorts, en
   vertical, sin franjas; desde la 1.9.0 también los 4:3, con el mismo alto y
   menos ancho; sin nada sonando vuelve a 16:9). Mientras la ventana está a la
   vista (y desde la 1.9.0 en cualquier pantalla de OverTube, con
   `tsl::cfg::FrameHook`), el táctil del juego se corta (`hid:sys` 507,
   EnableAppletToGetTouchScreen, firmware 14.0.0 o más), así que los toques
   sobre la ventana no le llegan; escondida en el borde o cerrada, el juego
   lo recupera. No se corta solo encima de la ventana porque el sistema
   descarta un toque que empezó con el táctil cortado aunque se devuelva a
   mitad (probado en la consola).

12. **Tarjeta de reproducción y combos** (1.8.0): `source/tarjeta.hpp`. La
   tarjeta va en la capa estrecha (448) pegada a la derecha. Ultrahand lanza
   el overlay con `--tarjeta` por el modo apuntado en `overlays.ini`
   (`mode_args=(--tarjeta)`, `mode_combos=(LS+RS)`); con OverTube ya cargado,
   los dos combos los vigila `tesla.hpp` (exactos, como Ultrahand) y
   `ComboHandler` abre o quita la tarjeta en el hilo principal. Cerrada sin
   ventana flotante, el overlay se oculta y la tarjeta queda arriba de la pila
   para volver al momento. "Siguiente" usa la orden `next` del Mini (el primero
   de los relacionados, los de la reproducción automática).

13. **Shorts** (1.9.0): la orden `shorts` busca (texto en `query.txt`) con el
   filtro «tipo: Shorts» (`params` `EgIQCQ==`) y `ParseVideoList` acepta
   entonces `LOCKUP_CONTENT_TYPE_SHORT` (duración «Shorts»). El Mini guarda
   esa lista: `related` de uno de sus Shorts devuelve los que vienen detrás,
   porque `/next` de un Short solo da vídeos normales. Así «A continuación»,
   la reproducción automática y `next` siguen con Shorts. «Todo» sin sesión
   usa la orden `inicio <id>`: lo relacionado con lo último que viste, pero sin
   ese atajo, para que ahí no salgan Shorts.

14. **Ajustes rápidos** (1.9.0): `QuickGui` en `source/main.cpp`. Brillo con
   `lbl` (`lblSetCurrentBrightnessSetting`, se guarda al salir), batería con
   `psm`, red y modo avión con `nifm:a` (`nifmSetWirelessCommunicationEnabled`;
   solo el Wi-Fi, para que los mandos sigan conectados), hora con `time`, y
   apagar la pantalla con `lblSwitchBacklightOff` (se enciende con cualquier
   botón o toque, y siempre al ocultar el overlay). Los servicios se abren
   dentro de `tsl::hlp::doWithSmSession`, porque Tesla cierra la sesión de sm
   al arrancar. No hay «modo de espera»: simular el botón de encendido
   (`hiddbgSetSleepButtonAutoPilotState`) con el overlay a la vista hizo fallar
   el menú HOME (qlaunch) y reiniciar la consola. El menú de acceso rápido del
   sistema (mantener HOME) no se puede sustituir desde un overlay.

15. **Cola, posiciones y velocidad** (1.10.0): `cola-add` y `cola-first`
   (con la línea del vídeo en `query.txt`), `cola-del <id>` y `cola-clear`
   cambian `config/wyldtube/cola.txt` (hasta 50); `history cola` la lista.
   `next` y el final de un vídeo toman antes el primero de la cola. El Mini
   guarda cada 15 s, al pausar y al parar, el segundo de los vídeos de más de
   30 s en `posiciones.txt` (hasta 200; al acabar uno se borra), y `play <id>`
   sin segundo sigue ahí. `speed <75-200>` cambia la velocidad con WSOLA
   (`stretch.cpp`: trozos de 1536 muestras con ventana de Hann que se solapan
   a la mitad, buscando ±384 muestras el punto más parecido), así que el tono
   no cambia; el reloj del audio cuenta en tiempo del vídeo. `state.txt` lleva
   `speed=` y `queue=`.

16. **Ahorro de batería y memoria** (1.10.0): con la ventana escondida en el
   borde, OverTube pide los fotogramas solo para saber la hora (bit 63 del
   tamaño pedido, `WYLDTUBE_FRAME_INFO_ONLY`), así que el Mini deja de
   decodificar vídeo. El Mini aparta su memoria al arrancar según lo que deja
   libre el sistema: entre 14 y 20 MB, siempre dejando 12 MB libres; con
   menos de 18 MB se queda en 240p. Las miniaturas se reducen con media de
   píxeles y tramado ordenado, en vez de saltar píxeles.

17. **Aviso de versiones** (1.10.0, `browse.cpp`): 2 minutos después de
   arrancar, y después una vez al día, el Mini pregunta a la API pública de
   GitHub cuál es la última versión de OverTube y la deja en
   `actualizacion.txt`. Solo se manda la versión instalada (en el
   User-Agent), nada de la cuenta ni del historial. Si existe
   `sin_avisos.txt` no se pregunta.

Protocolo de órdenes: `<secuencia> play <id> [segundo] | pause | resume |
toggle | stop | seek <±segundos> | volume <0-100> | game-volume <0-100> | mix <overtube|game> <0-100> | replay | autoplay <0/1> |
search [192] | shorts [192] | related <id> [192] | inicio <id> [192] | history [192] | feed <home|subs> [192] |
login | login-cancel | logout | calidad <240|360> | restart-ovl | next | speed <75-200> |
cola-add | cola-first | cola-del <id> | cola-clear | history cola`.

## Límites

- La ventana encima del juego es de **360p** (o 240p / 144p, según el vídeo
  y la memoria) y con 4 bits por canal de color (con tramado). Si el sistema
  no deja memoria para 360p, o se agota, el Mini usa 240p (y una reserva de
  emergencia) hasta que se reinicie. Más resolución no cabe en la memoria del
  sistema ni en la CPU que queda libre fuera del juego.
- Un navegador o la propia app de YouTube no pueden quedarse abiertos a la
  vez que un juego (la Switch solo ejecuta una aplicación), por eso el vídeo
  sobre juegos lo dibuja un overlay.
- El Mini usa entre 16 y 22 MB de la memoria del **sistema** y el núcleo 3 de la CPU
  (el del sistema). No toca la memoria ni los núcleos del juego, también con
  overclock (sys-clk).
- Si YouTube bloquea a todos los clientes y el vídeo no trae lista HLS, el
  Mini no puede reproducirlo (lo dice en el overlay); suele pasarse en unas
  horas.
- YouTube en el overlay no tiene comentarios ni chat en directo. Sin sesión,
  el inicio usa lo relacionado con tu historial. Con sesión, la reproducción
  sigue siendo anónima (no se apunta en el historial de la cuenta) y YouTube
  podría dejar de aceptar este inicio de sesión de clientes no oficiales. En
  pantalla completa la imagen del vídeo es la misma de la ventana (240p o
  360p), ampliada.
- Los directos se ven unos 10-15 s por detrás de la emisión, y solo con el
  cliente que da lista HLS (IOS_PRODUCER).
- Si YouTube cambia su API y el Mini deja de sonar, se puede actualizar
  `config/wyldtube/clients.json` sin recompilar (los valores salen de
  `yt-dlp/extractor/youtube/_base.py`). El motivo del fallo queda en
  `config/wyldtube/log.txt` y en el overlay.

## Compilar

Con devkitPro:

```sh
make all                      # módulo de YouTube (necesita Node.js y Python 3)
make -C mini/sysmodule        # WyldTube Mini
make -C mini/overlay          # overlay
```

Necesita devkitPro (devkitA64 + libnx) con `switch-curl`, `switch-mbedtls`,
`switch-libopus`, `switch-libvpx`, `switch-ffmpeg` y `switch-zlib`. GitHub Actions lo compila todo
y prepara la SD con `.github/workflows/compilar.yml`.

Pruebas del JavaScript:

```sh
cd misc/wyldtube && npm install && npm test
```

## Licencias de terceros

WyldTube es software libre bajo la **AGPL-3.0** (`LICENSE`), como NxTube y
TagNX: quien distribuya binarios tiene que ofrecer también el código fuente.

libtesla (GPL-2.0 o posterior), stb_image y stb_truetype (dominio público), cJSON (MIT),
libcurl, mbedTLS, libopus y libvpx (de devkitPro portlibs). El Mini enlaza
además el decodificador H.264 de FFmpeg (GPL, ver más abajo) y FAAD2 2.11.4
(GPL-2.0 o posterior, `mini/sysmodule/source/third_party/faad2`): *Code from
FAAD2 is copyright (c) Nero AG, www.nero.com*. Los detalles de versiones y
licencias están en [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Los
certificados raíz de `cacert.pem` son los de Google Trust Services (pki.goog).

## Créditos

Creado, diseñado y probado por **Wyld**. Basado en NxTube (thirdrail), que a su vez
parte de TagNX, y en el userscript [TizenTube](https://github.com/reisxd/TizenTube) (reisxd).

---

# NxTube

[![No Maintenance Intended](http://unmaintained.tech/badge.svg)](http://unmaintained.tech/)
[![XMR](https://img.shields.io/badge/tip-FF6600?logo=monero&logoColor=white)](https://trocador.app/anonpay/?ticker_to=xmr&network_to=Mainnet&address=8BT5j9adyhLJNBmMoB491HDzZSHG7phJmDSF16vvM8k56rkjzM9cTz1gpt1CoAwRLbNeaKX1czkkfdGFd8urL5cs7fv9naB&donation=True&simple_mode=False&amount=0.0&name=thirdrail&ticker_from=xmr&network_from=Mainnet&bgcolor=00000000&direct=True)

NxTube is a fork of
[TagNX](https://gbatemp.net/threads/tagnx-a-wip-to-play-some-online-third-party-games-on-banned-switches.665752/)
that injects the [TizenTube](https://github.com/reisxd/TizenTube) userscript into
the Nintendo Switch YouTube app.

![TizenTube settings running in YouTube on Nintendo Switch](docs/images/tizentube-settings.jpg)

NxTube supports official YouTube 2.0.0 (`01003A400C3DA000`). Starting with
NxTube v1.2, it also supports:

- official YouTube 1.0.0 and 1.0.3 (`01003A400C3DA000`)
- retitled patched YouTube 2.0.0 (`05003A400C3DA000`)

Patched YouTube 1.x builds have not been tested on hardware.

YouTube 2.0.0, preferably the official unpatched release, is strongly
recommended. YouTube 1.x uses the outdated Cobalt 19 engine, so NxTube needs
extra compatibility workarounds and cannot use TizenTube OTA updates.

NxTube was tested on emuMMC with `22.1.0|AMS 1.11.1|E` and
`22.5.0|AMS 1.11.2|E`. It has not been tested on sysMMC, and its safety there is
unknown.

## Functionality

NxTube keeps TagNX's patches, which let YouTube start without using Nintendo
account services. NxTube also loads the complete TizenTube userscript, with
features including:

- ad blocking
- SponsorBlock segment skipping
- DeArrow titles and thumbnails
- picture-in-picture

## Updates

On YouTube 2.0.0, NxTube checks the npm registry for the latest
`@foxreis/tizentube` release and downloads its versioned `dist/userScript.js`
from unpkg. After validation, it saves the file in Cobalt `localStorage` and
uses it on the next YouTube window or launch.

If the download, cache operation, or script evaluation fails, NxTube uses the
bundle compiled into `subsdk9`. A small banner appears if the update check or
download fails; successful checks stay quiet.

YouTube 1.x uses Cobalt 19, where OTA updates are disabled. These versions run
the embedded userscript, which can be updated by installing a newer NxTube
build.

## Build

Initialize the pinned TizenTube submodule:

```sh
git submodule update --init --recursive
```

Build the userscript with Node.js and npm:

```sh
sh misc/scripts/build-tizentube.sh
```

Build NxTube with devkitA64 and libnx:

```sh
make clean all
```

## Install

Close YouTube before replacing the files. Copy the release's `atmosphere`
directory to the root of the SD card and merge it with the existing
`atmosphere` directory.

Launch YouTube, open Settings, and look for the TizenTube section.

See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for source revisions,
adaptation notes, and license information.

## AI disclosure

Codex (GPT-5.6 Sol) assisted with development and release preparation.
