![OverTube: YouTube en tu Nintendo Switch mientras juegas](docs/banner.png)

OverTube lleva YouTube a la Nintendo Switch mientras juegas: el vídeo sigue
sonando fuera de la app, se ve en una ventana encima del juego y hay un YouTube
completo dentro del overlay. Esto es lo que trae:

- **YouTube dentro del overlay**: una pantalla con el aspecto de YouTube, sin
  anuncios y sin abrir la app. Tiene inicio (con lo relacionado con lo último
  que viste, historial, música, videojuegos, noticias y directos), búsqueda con
  teclado en pantalla, **Shorts**, **directos**, página del vídeo con
  «A continuación» y reproducción automática, y **cuenta de YouTube** opcional
  («Para ti» con tus recomendaciones y «Suscripciones»). Las listas **cargan
  más vídeos al llegar al final** y se **recargan deslizando hacia abajo**,
  como en la app. Se usa en una **franja** a la izquierda, con el juego al
  lado, o a **pantalla completa**.
- **Vídeo encima del juego**: una ventana de vídeo (360p o 240p) mientras
  juegas, y el juego sigue recibiendo los botones. Se arrastra con el dedo, se
  esconde en un borde y tiene varias posiciones y tamaños.
- **El vídeo sigue sonando fuera de la app**: con OverTube Mini, el vídeo no se
  corta al pulsar HOME ni al abrir un juego.
- **Cola, seguir donde lo dejaste y velocidad**: pon vídeos en la cola para que
  suenen después; cada vídeo sigue en el segundo en que lo dejaste, y se puede
  ver de 0,75x a 2x sin que cambie el tono de la voz.
- **Tarjeta de reproducción** (L3 + R3): pausa, ±10 s y siguiente sin salir
  del juego.
- **Ajustes rápidos**: hora, batería, Wi-Fi, brillo, modo avión y apagar la
  pantalla sin salir de OverTube.
- **Volumen de OverTube y del juego** por separado.
- **Ventana flotante dentro de la app de YouTube** (si la tienes): el
  minirreproductor se arrastra, cambia de tamaño y se pega a los bordes.
- **Aviso de versiones nuevas** en «Ayuda y créditos».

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

### Qué necesitas

| Dependencia | Para qué | Dónde se descarga |
| --- | --- | --- |
| **Atmosphère** | El firmware personalizado: arranca OverTube Mini con la consola y carga el módulo de la app de YouTube. Si tu Switch ya ejecuta homebrew, lo tienes. Probado con Atmosphère 1.12.3 y firmware 23.6.0. | [github.com/Atmosphere-NX/Atmosphere](https://github.com/Atmosphere-NX/Atmosphere) |
| **Ultrahand** | El menú de overlays: abre OverTube encima de los juegos. Es lo único que hay que instalar aparte. Su `sdout.zip` ya trae nx-ovlloader, así que no hace falta nada más. | [github.com/ppkantorski/Ultrahand-Overlay](https://github.com/ppkantorski/Ultrahand-Overlay) |

En lugar de Ultrahand también vale Tesla:
[nx-ovlloader](https://github.com/ppkantorski/nx-ovlloader) +
[Tesla Menu](https://github.com/WerWolv/Tesla-Menu).

Además hace falta conexión a Internet (Wi-Fi), porque los vídeos llegan
directamente de YouTube.

Todo lo demás (decodificador de audio y de vídeo, certificados, librerías) va
dentro del ZIP: no hay que instalar nada aparte.

**OverTube no necesita la app de YouTube**: el servicio OverTube Mini pide los
vídeos a YouTube por su cuenta y el overlay trae su propio YouTube (búsqueda,
inicio, Shorts, historial, cola y cuenta opcional). Si no tienes la app, las
carpetas de su módulo se quedan en la SD sin hacer nada.

### Pasos

1. Descarga `OverTube-<versión>-SD.zip` de
   [Releases](https://github.com/wyldts/overtube/releases).
2. Descomprímelo en la raíz de la tarjeta SD y acepta sobrescribir.
3. Reinicia la consola.

### Qué archivos lleva el ZIP

| Ruta en la SD | Qué es | ¿Puede reemplazar algo? |
| --- | --- | --- |
| `atmosphere/contents/01003A400C3DA000/exefs/` (`main.npdm` y `subsdk9`) | Módulo de la app de YouTube: ventana flotante y paso al Mini al pulsar HOME | **Sí**, si ya tenías otro mod para la app de YouTube |
| `atmosphere/contents/05003A400C3DA000/exefs/` (`main.npdm` y `subsdk9`) | El mismo módulo, en la segunda carpeta de la app de YouTube | **Sí**, igual que el anterior |
| `atmosphere/contents/4200000000005754/` (`exefs.nsp`, `toolbox.json` y `flags/boot2.flag`) | OverTube Mini, el servicio que suena y arranca con la consola | No, ese número es solo de OverTube |
| `switch/.overlays/overtube.ovl` | El overlay OverTube | No |
| `config/overtube/` (`cacert.pem`, `clients.json` y `licencias/`) | Certificados, clientes de YouTube y textos de las licencias. Aquí se guardan también tus ajustes, la cola, el historial y el registro (`log.txt`) | No |

- **Otros mods de la app de YouTube:** solo las dos carpetas del módulo de
  YouTube pueden pisar algo. Si tenías NxTube, que usa las mismas carpetas,
  OverTube lo sustituye; no pierdes nada, porque OverTube está basado en NxTube
  y lo incluye. Cualquier otro mod de la app de YouTube también quedaría
  sustituido.
- **Ultrahand:** no se reemplaza ningún archivo suyo. La primera vez que abres
  OverTube se añade su sección en `config/ultrahand/overlays.ini` (atajo y modo
  tarjeta), sin quitarle a otro overlay un atajo que ya use.
- **Si ya tenías OverTube:** copia el ZIP encima y reinicia. Se conservan tus
  ajustes, tu cuenta, tu cola y tu historial.

### Desinstalar

Borra las cinco rutas de la tabla y reinicia la consola.

## Uso

| Acción | Cómo |
| --- | --- |
| Abrir el minirreproductor | Opción "MP" en el reproductor |
| Volver al vídeo normal | Toca la ventana flotante, o modo mover + A |
| Mover la ventana | Arrástrala, o pulsa el botón de atajo y usa la cruceta |
| Cambiar el tamaño | En modo mover: R / ZR / + agranda, L / ZL / − encoge |
| Salir del modo mover | B o el botón de atajo (la posición se guarda) |
| Abrir el panel | Botón de atajo sin minirreproductor, o ↑ ↑ ↓ ↓ ← → ← → |
| Seguir viendo fuera de YouTube | En el vídeo, Configuración → "OverTube Mini (ventana flotante)"; o pulsa HOME mientras suena; o en el panel "Pasar al minirreproductor" |
| Controlar el audio en un juego | Abre el overlay (Tesla: L + ↓ + R3; Ultrahand: ZL + ZR + ↓) → OverTube → la rueda |
| Ver el vídeo encima del juego | En los ajustes de OverTube: "Ventana de vídeo" → "Mostrar la ventana" |
| Volver a YouTube desde la ventana | Toca la ventana y después el icono de ampliar (arriba a la izquierda); la rueda abre los ajustes |
| Ajustes rápidos | En los ajustes, "Ajustes rápidos": brillo, brillo automático, modo avión, apagar la pantalla (cualquier botón o toque la enciende), hora, batería y Wi-Fi |
| Volver al menú desde la ventana | El combo del overlay; B en el menú vuelve a la ventana |
| Quitar la ventana | La X de la ventana; o en los ajustes, "Ventana de vídeo" → "Quitar ventana" |
| Abrir YouTube en el overlay | En Ultrahand, la entrada **OverTube**; o directamente L + R + ↓ (desde la segunda vez, ver abajo) |
| Tarjeta de reproducción | L3 + R3 (pulsar los dos sticks): sale arriba a la derecha con la miniatura, el título, la barra (arrástrala para saltar), −10 s, pausa, +10 s, siguiente y la rueda de ajustes. Con el mando: A pausa, ← / → 10 s, R siguiente, Y ajustes, X abre OverTube. Se cierra con B, con el mismo combo o tocando fuera; si estaba la ventana flotante, vuelve |
| Buscar | La lupa (o X); escribe con el teclado o el táctil. Y borra, X pone un espacio, + busca |
| Más vídeos y recargar | Al llegar al final de cualquier lista (Todo, Shorts, Suscripciones, Historial, búsquedas…) se cargan más solos; mientras llegan sale un circulito. Arriba del todo, desliza hacia abajo con el dedo y suelta para recargarla (o pulsa A en la pestaña) |
| Teclado táctil | La tecla se marca y se ve en grande bajo el dedo; cuenta al levantarlo, así que puedes deslizar hasta la buena. Mantén "Borrar" para borrar seguido; la × de la caja vacía la búsqueda |
| Pantalla completa / franja | El icono de al lado de la rueda, o en los ajustes "Ventana de vídeo" → "Pantalla completa" |
| Calidad del vídeo | En los ajustes, "Ventana de vídeo" → "Calidad": 360p (por defecto) o 240p |
| Poner un vídeo en la cola | Mantén pulsado el vídeo en una lista (o ZR con él marcado). La ficha «Cola» del inicio los enseña; ahí, mantenerlo pulsado lo quita. Al terminar un vídeo, o con «Siguiente», suena el primero de la cola |
| Seguir donde lo dejaste | Automático: al abrir un vídeo que ya habías empezado sigue en ese segundo (un poco antes). La barra roja de la miniatura dice cuánto viste |
| Velocidad | En los ajustes, «Más ajustes» → «Velocidad» (1x, 1,25x, 1,5x, 1,75x, 2x, 0,75x); también en la página del vídeo. Los directos van siempre a 1x |
| Aviso de versiones nuevas | En los ajustes, «Ayuda y créditos»: dice «Nueva vX» si hay una. Se desactiva en «Ayuda y créditos» → «Avisos de versiones» |
| Si el Mini se ha parado | OverTube lo vuelve a lanzar solo; si no, en los ajustes "Servicio Mini" (A) |
| Iniciar sesión en YouTube | En los ajustes, "Cuenta" (A): abre youtube.com/activate en el móvil o el PC y escribe el código que sale. Puedes salir con B: el código sigue valiendo hasta que caduque y la sesión se guarda igual. Con sesión, «Todo» pasa a «Para ti» con las recomendaciones de tu cuenta. Para cerrar la sesión, A dos veces en la misma opción |
| Ver un directo | Ficha "En directo" del inicio, o búscalo; en vez del tiempo sale «EN DIRECTO». R no adelanta más allá de lo emitido; L retrocede |
| Pausa y ±10 s (en las listas) | Y pausa o reanuda; L / R (solos) retroceden o avanzan 10 s |
| Ajustes | La rueda (o +); en la ventana flotante, la rueda de sus controles |
| Volumen del juego | En los ajustes, "Volumen del juego" (aparte de "Volumen de OverTube"). Las dos barras enseñan lo que se oye: se mueven con los botones de volumen de la consola |
| Minimizar el vídeo | La flecha de arriba a la izquierda del vídeo (o B): vuelve a la lista y el vídeo sigue en la barra de abajo |
| Aviso y licencias | En los ajustes, "Ayuda y créditos" → "Aviso y licencias" (A) |
| Seguir viendo encima del juego | En la página del vídeo, "Ventana flotante". Mientras se ve, el táctil es de la ventana; para tocar el juego, escóndela en un borde (arrástrala contra él) o ciérrala |

Los atajos de OverTube (L + R + ↓) y de la tarjeta (L3 + R3) se apuntan en
Ultrahand la primera vez que abres OverTube desde su menú; desde entonces
funcionan en cualquier juego. Si otro overlay ya usaba uno de ellos, no se
toca. Para cambiarlos: Ultrahand → OverTube → Y («Key Combo» y «Launch
Modes»). En los ajustes de OverTube se ven los que están puestos.

En la app de YouTube, el botón de atajo por defecto es amarillo (405), L3 o R3,
y se puede cambiar en el panel. Ahí también se puede desactivar que el vídeo
siga en OverTube Mini al pulsar HOME y que YouTube se cierre al pasar al Mini.

## Actualizaciones

Cuando hay una versión nueva, OverTube lo dice en «Ayuda y créditos» (el aviso
se puede desactivar ahí mismo). Para actualizar, descarga el ZIP de
[la última versión](https://github.com/wyldts/overtube/releases/latest),
descomprímelo encima en la SD y reinicia la consola: no pierdes nada.

## Límites

- La ventana de vídeo encima del juego es de 360p como mucho: más resolución no
  cabe en la memoria que la consola deja libre fuera del juego. Si falta
  memoria (por ejemplo, con muchos otros módulos del sistema instalados), baja
  sola a 240p.
- OverTube no toca la memoria ni la CPU del juego, también con overclock.
- No hay comentarios ni chat en directo. Los directos se ven unos 10-15 s por
  detrás de la emisión.
- Con sesión iniciada, lo que ves no se apunta en el historial de tu cuenta.
- Si YouTube cambia algo por su lado, puede que algún vídeo deje de sonar un
  tiempo; OverTube lo dice en el overlay y se arregla en una versión nueva.

## Licencias

OverTube es software libre bajo la **AGPL-3.0** (`LICENSE`), como NxTube y
TagNX: quien distribuya el programa tiene que ofrecer también su código.

Usa libtesla, stb, cJSON, libcurl, mbedTLS, libopus, libvpx, el decodificador
H.264 de FFmpeg y FAAD2 (*Code from FAAD2 is copyright (c) Nero AG,
www.nero.com*). Sus licencias están en
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) y, dentro de la consola, en
«Ayuda y créditos» → «Aviso y licencias».

## Créditos

Creado, diseñado y probado por **Wyld**. Basado en NxTube (thirdrail), que a su vez
parte de TagNX, y en el userscript [TizenTube](https://github.com/reisxd/TizenTube) (reisxd).
