#pragma once

#include "downloader.hpp"
#include "fmp4.hpp"
#include "h264.hpp"
#include "hls.hpp"
#include "http.hpp"
#include "innertube.hpp"
#include "ts.hpp"
#include "webm.hpp"
#include "wyldtube_mini.hpp"

#include <switch.h>
#include <vpx/vpx_decoder.h>

#include <cstdint>
#include <string>
#include <vector>

// Vídeo de la ventana flotante: descarga el VP9 de baja resolución, lo
// decodifica siguiendo el reloj del audio y deja el último fotograma listo
// (en RGBA4444) para el overlay. Solo trabaja mientras el overlay pide
// fotogramas, para no gastar CPU ni red cuando nadie mira.
class VideoPipeline {
public:
    VideoPipeline() : m_downloader(256 * 1024, 512 * 1024) {}

    bool Start();
    void Exit();

    // Hilo del reproductor.
    void SetStream(const StreamInfo& info);
    void ClearStream();
    void SetClock(int64_t position_ms, int64_t duration_ms, bool playing, bool active,
                  bool loading, uint32_t seek_epoch);
    // Directo: el reloj de los trozos que fijó el audio.
    void SetLiveClock(const LiveClock& clock);

    // Hilo IPC: copia el fotograma si es más nuevo que last_seq.
    void GetFrame(uint64_t last_seq, WyldTubeFrameInfo& info, void* pixels,
                  std::size_t capacity);

private:
    static void ThreadEntry(void* self);
    void Run();
    void CloseStream();
    bool Reposition(int64_t position_ms);
    void EnsureCues();
    void DecodeUntil(int64_t target_ms);
    void Publish(const vpx_image_t* image, int64_t pts_ms);
    void PublishAvc();
    bool ResetCodec();
    bool LoadPlaylist();

    Thread m_thread;
    bool m_thread_started = false;
    Mutex m_mutex;

    // Compartido (m_mutex).
    bool m_quit = false;
    std::string m_shared_url;
    std::string m_shared_user_agent;
    uint64_t m_shared_length = 0;
    uint64_t m_shared_index_end = 0;
    bool m_shared_hls = false;
    bool m_shared_avc = false;
    bool m_shared_live = false;
    LiveClock m_shared_live_clock;
    uint32_t m_stream_generation = 0;
    int64_t m_clock_ms = 0;
    int64_t m_duration_ms = 0;
    bool m_playing = false;
    bool m_active = false;
    bool m_loading = false;
    uint32_t m_seek_epoch = 0;
    int64_t m_last_request_ms = -100000;
    std::vector<uint16_t> m_front;
    uint32_t m_front_width = 0;
    uint32_t m_front_height = 0;
    uint64_t m_front_seq = 0;
    int64_t m_front_pts = 0;

    // Solo el hilo de vídeo.
    Http m_http;
    Downloader m_downloader;
    WebmDemuxer m_demuxer;
    // Modo HLS: m_url es la lista de trozos VP9 (MP4 fragmentado).
    bool m_hls = false;
    bool m_live = false;
    LiveClock m_live_clock;
    HlsPlaylistPtr m_playlist;
    Fmp4Demuxer m_fmp4;
    // H.264 (clientes sin VP9, como IOS_PRODUCER): trozos MPEG-TS.
    bool m_avc = false;
    TsDemuxer m_ts;
    H264Decoder m_h264;
    bool m_logged_memory = false;
    int64_t m_packet_pts_show = 0;  // instante de presentación del paquete (H.264)
    ByteBuffer m_input;
    vpx_codec_ctx_t m_codec;
    bool m_codec_ready = false;
    std::string m_url;
    std::string m_user_agent;
    uint64_t m_length = 0;
    uint64_t m_index_end = 0;
    std::vector<CuePoint> m_cues;
    bool m_cues_loaded = false;
    uint32_t m_open_generation = 0;
    uint32_t m_open_epoch = 0;
    bool m_open = false;
    bool m_failed = false;
    bool m_need_keyframe = true;
    std::vector<uint8_t> m_packet;
    int64_t m_packet_pts = 0;
    bool m_packet_valid = false;
    int64_t m_last_pts = -1;
    int64_t m_catchup_ms = -1;  // tras reposicionar: hasta aquí se está alcanzando al audio
    int64_t m_last_publish_ms = 0;
    std::vector<uint16_t> m_back;
    // Registro cada 30 s (solo H.264).
    int64_t m_stat_since_ms = 0;
    int m_stat_decoded = 0;
    int m_stat_shown = 0;
    int m_stat_height = 0;
};
