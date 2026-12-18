#pragma once

#include "hls.hpp"
#include "http.hpp"

#include <cstdint>
#include <string>

struct StreamInfo {
    std::string url;         // audio Opus en WebM
    std::string user_agent;  // el del cliente que dio la URL
    std::string title;
    std::string author;
    uint64_t content_length = 0;
    int64_t duration_ms = 0;
    int itag = 0;
    uint64_t index_end = 0;  // último byte del índice (Cues); 0 = desconocido
    int client_index = -1;   // posición del cliente en clients.json

    // Vídeo VP9 (WebM) de baja resolución para la ventana flotante (PiP).
    // video_url vacío = no hay.
    std::string video_url;
    uint64_t video_length = 0;
    uint64_t video_index_end = 0;
    int video_itag = 0;
    int video_width = 0;
    int video_height = 0;
    std::string video_codec;  // "vp9" o "avc" (H.264, solo en modo HLS)

    // Modo HLS (si YouTube no da enlaces directos a este cliente, p. ej.
    // IOS): el audio AAC por trozos, con la lista ya descargada, y la lista
    // del vídeo VP9 (se descarga al abrir la ventana flotante; vacía = no
    // hay). En este modo url está vacía y video_url es la lista del vídeo.
    bool hls = false;
    HlsPlaylistPtr hls_audio;

    // Directo (solo en modo HLS): sin duración; los instantes son número de
    // trozo × duración del trozo (ver HlsPlaylist). live_loaded_ms es cuándo
    // se leyó la lista (para calcular dónde va el directo ahora).
    bool live = false;
    int64_t live_loaded_ms = 0;
};

// Pide a YouTube (InnerTube /player) la URL del audio Opus del vídeo, probando
// los clientes de clients.json en orden a partir de first_client (para saltar
// uno cuyas URL ha rechazado el servidor de vídeo).
bool ResolveStream(Http& http, const std::string& video_id, StreamInfo& info,
                   std::string& error, int first_client = 0);

// URL de la miniatura (mqdefault) del vídeo; "thumbnailUrl" en clients.json la
// cambia (con %s en lugar del id).
std::string ThumbnailUrl(const std::string& video_id);
