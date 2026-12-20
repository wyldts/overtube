#pragma once

#include <stdint.h>

// Protocolo compartido entre el sysmodule OverTube Mini, su overlay y el
// módulo de YouTube (WyldTube.cpp, que usa rutas equivalentes con nn::fs).
//
// Órdenes: cualquier cliente escribe cmd.txt con una línea
//     <secuencia> <orden> [argumentos]
// La secuencia es un número que cambia en cada orden (el tick del sistema).
// Órdenes: play <id> <segundo> | pause | resume | toggle | stop |
//          seek <±segundos> | volume <0-100> | replay
//
// Estado: el sysmodule escribe state.txt con líneas clave=valor (state,
// videoId, title, author, position, duration, volume, error, thumb,
// lastVideoId, lastPosition, seq).

#define WYLDTUBE_MINI_VERSION "1.11.0"
#define WYLDTUBE_MINI_PROGRAM_ID 0x4200000000005754ULL

#ifndef WYLDTUBE_DIR  // las pruebas en PC usan otra carpeta
#define WYLDTUBE_DIR "sdmc:/config/overtube"
#endif
#define WYLDTUBE_CMD_PATH WYLDTUBE_DIR "/cmd.txt"
#define WYLDTUBE_STATE_PATH WYLDTUBE_DIR "/state.txt"
#define WYLDTUBE_THUMB_PATH WYLDTUBE_DIR "/thumb.rgba"
#define WYLDTUBE_CLIENTS_PATH WYLDTUBE_DIR "/clients.json"
#define WYLDTUBE_CACERT_PATH WYLDTUBE_DIR "/cacert.pem"
#define WYLDTUBE_LOG_PATH WYLDTUBE_DIR "/log.txt"

// Miniatura: RGBA8888 sin cabecera.
#define WYLDTUBE_THUMB_WIDTH 320
#define WYLDTUBE_THUMB_HEIGHT 180

#define WYLDTUBE_OVERLAY_CONFIG_PATH WYLDTUBE_DIR "/overlay.txt"

// Listas de vídeos para la pantalla de YouTube del overlay (desde la 1.6.0).
// El overlay escribe la búsqueda en query.txt y manda "search", "related <id>"
// o "history"; el Mini responde en results.txt:
//     kind=<search|related|history>
//     arg=<búsqueda o id>
//     status=<loading|ok|error>
//     error=<texto>
//     count=<N>
//     thumbs=<miniaturas ya listas>
//     thumbw=<128, 192 o 256>
//     thumbh=<72, 108 o 144>
//     ---
//     <id>\t<título>\t<canal>\t<duración>\t<visualizaciones y fecha>   (N líneas)
// y en results.rgba, N miniaturas seguidas de thumbw x thumbh en RGBA4444
// (128x72 salvo que la orden lleve 192 o 256 al final: pantalla completa). El Mini
// escribe además el historial (history.txt) y, al cargar un vídeo, pide solo
// su "a continuación" (para la reproducción automática). Orden "autoplay 0/1".
#define WYLDTUBE_QUERY_PATH WYLDTUBE_DIR "/query.txt"
#define WYLDTUBE_RESULTS_PATH WYLDTUBE_DIR "/results.txt"
#define WYLDTUBE_RESULTS_THUMBS_PATH WYLDTUBE_DIR "/results.rgba"
#define WYLDTUBE_HISTORY_PATH WYLDTUBE_DIR "/history.txt"

// Cuenta de YouTube (opcional, para "Para ti" y "Suscripciones"): inicio de
// sesión con código (orden «login»; el código y el estado quedan en
// login.txt: state=code|ok|error|none, code=, url=, error=). La clave de la
// sesión (refresh token) se guarda en cuenta.txt; «logout» la borra.
#define WYLDTUBE_LOGIN_PATH WYLDTUBE_DIR "/login.txt"
#define WYLDTUBE_ACCOUNT_PATH WYLDTUBE_DIR "/cuenta.txt"
#define WYLDTUBE_LIST_THUMB_WIDTH 128
#define WYLDTUBE_LIST_THUMB_HEIGHT 72
#define WYLDTUBE_MAX_RESULTS 30

// Desde la 1.10.0:
// - Cola: cola.txt (líneas <id>\t<título>\t<canal>\t<duración>, la primera suena al
//   acabar el vídeo, antes que la reproducción automática). Órdenes
//   «cola-add» y «cola-first» (el vídeo va en query.txt con el mismo
//   formato; cola-first lo pone el primero), «cola-del <id>» y «cola-clear».
//   «cola» pide la cola como lista (results.txt, como "history").
// - Seguir donde lo dejaste: posiciones.txt (<id>\t<ms>\t<duración ms>, lo
//   más reciente primero). «play <id>» sin segundo empieza donde se dejó.
// - Velocidad: «speed <75-200>» (por ciento; los directos van a 100).
// - Versión nueva: actualizacion.txt (version=<x.y.z>) si en GitHub hay una
//   más nueva; no se mira si existe sin_avisos.txt.
#define WYLDTUBE_QUEUE_PATH WYLDTUBE_DIR "/cola.txt"
#define WYLDTUBE_POSITIONS_PATH WYLDTUBE_DIR "/posiciones.txt"
#define WYLDTUBE_UPDATE_PATH WYLDTUBE_DIR "/actualizacion.txt"
#define WYLDTUBE_NO_UPDATE_CHECK_PATH WYLDTUBE_DIR "/sin_avisos.txt"
#define WYLDTUBE_MAX_QUEUE 50

// ---------------------------------------------------------------------------
// Vídeo para la ventana flotante del overlay (PiP), por IPC.
//
// El Mini registra el servicio "wyldtb". Orden 0 (GetFrame): entra un u64 con
// la secuencia del último fotograma que tiene el overlay; sale una
// WyldTubeFrameInfo y, si hay un fotograma más nuevo, sus píxeles en el
// búfer de salida (HipcMapAlias): width*height valores RGBA4444 de 16 bits,
// en el mismo orden de bits que tsl::Color (r | g<<4 | b<<8 | a<<12).
// Pedir fotogramas mantiene el vídeo encendido; si nadie los pide durante
// unos segundos, el Mini deja de descargar y decodificar vídeo.
// ---------------------------------------------------------------------------
#define WYLDTUBE_SERVICE_NAME "wyldtb"
#define WYLDTUBE_IPC_GET_FRAME 0
// Desde la 1.10.0: con este bit en la secuencia de GetFrame solo se pide la
// información (sin píxeles) y la petición no mantiene el vídeo encendido
// (la ventana escondida en un borde no gasta batería en decodificarlo).
#define WYLDTUBE_FRAME_INFO_ONLY (1ULL << 63)

// Desde la 1.6.1, hasta 360p: como mucho 640x360 píxeles, en horizontal o en
// vertical (lado mayor 640). Antes, 448x256 (un 360p se quedaba en 320x180).
#define WYLDTUBE_MAX_FRAME_WIDTH 640
#define WYLDTUBE_MAX_FRAME_HEIGHT 360
#define WYLDTUBE_MAX_FRAME_BYTES (WYLDTUBE_MAX_FRAME_WIDTH * WYLDTUBE_MAX_FRAME_HEIGHT * 2)

#define WYLDTUBE_FRAME_FLAG_PLAYING   0x1  // suena (no en pausa)
#define WYLDTUBE_FRAME_FLAG_ACTIVE    0x2  // hay un vídeo cargado (sonando o en pausa)
#define WYLDTUBE_FRAME_FLAG_HAS_VIDEO 0x4  // ese vídeo tiene pista de imagen
#define WYLDTUBE_FRAME_FLAG_NEW       0x8  // se han copiado píxeles nuevos
#define WYLDTUBE_FRAME_FLAG_LOADING   0x10 // el Mini está cargando el vídeo
#define WYLDTUBE_FRAME_FLAG_LIVE      0x20 // es un directo (sin duración)

struct WyldTubeFrameInfo {
    uint32_t width;
    uint32_t height;
    uint64_t seq;
    int64_t pts_ms;
    int64_t position_ms;
    int64_t duration_ms;
    uint32_t flags;
    uint32_t reserved;
};
