#include "video.hpp"

#include "util.hpp"
#include "video_convert.hpp"

#include <vpx/vp8dx.h>

#include <cstdio>
#include <cstring>

namespace {
    constexpr std::size_t kThreadStack = 0x40000;  // ffmpeg (H.264) usa más pila
    constexpr int kThreadPriority = 0x2E;      // por debajo del audio
    constexpr int64_t kRequestTimeoutMs = 2500; // sin peticiones: vídeo apagado
    constexpr int64_t kMaxLagMs = 4000;         // más retraso: saltar
    constexpr int kMaxDecodesPerRound = 12;
    constexpr std::size_t kMaxIndexBytes = 2 * 1024 * 1024;
    constexpr std::size_t kMaxPlaylist = 64 * 1024 * 1024;  // se lee por partes

}

bool VideoPipeline::Start() {
    mutexInit(&m_mutex);
    if (!m_http.Init() || !m_downloader.Start()) {
        Log("vídeo: no se pudo iniciar la descarga");
        return false;
    }
    Result rc = threadCreate(&m_thread, &VideoPipeline::ThreadEntry, this, nullptr, kThreadStack,
                             kThreadPriority, -2);
    if (R_FAILED(rc) || R_FAILED(threadStart(&m_thread))) {
        Log("vídeo: no se pudo crear el hilo: 0x%x", rc);
        return false;
    }
    m_thread_started = true;
    return true;
}

void VideoPipeline::Exit() {
    if (m_thread_started) {
        mutexLock(&m_mutex);
        m_quit = true;
        mutexUnlock(&m_mutex);
        threadWaitForExit(&m_thread);
        threadClose(&m_thread);
        m_thread_started = false;
    }
    CloseStream();
    m_downloader.Exit();
    m_http.Exit();
}

void VideoPipeline::SetStream(const StreamInfo& info) {
    mutexLock(&m_mutex);
    m_shared_url = info.video_url;
    m_shared_user_agent = info.user_agent;
    m_shared_length = info.video_length;
    m_shared_index_end = info.video_index_end;
    m_shared_hls = info.hls;
    m_shared_avc = info.video_codec == "avc";
    m_shared_live = info.live;
    ++m_stream_generation;
    m_front_seq = 0;  // el fotograma anterior es de otro vídeo
    mutexUnlock(&m_mutex);
}

void VideoPipeline::ClearStream() {
    StreamInfo empty;
    SetStream(empty);
}

void VideoPipeline::SetClock(int64_t position_ms, int64_t duration_ms, bool playing, bool active,
                             bool loading, uint32_t seek_epoch) {
    mutexLock(&m_mutex);
    m_clock_ms = position_ms;
    m_duration_ms = duration_ms;
    m_playing = playing;
    m_active = active;
    m_loading = loading;
    m_seek_epoch = seek_epoch;
    mutexUnlock(&m_mutex);
}

void VideoPipeline::SetLiveClock(const LiveClock& clock) {
    mutexLock(&m_mutex);
    m_shared_live_clock = clock;
    mutexUnlock(&m_mutex);
}

void VideoPipeline::GetFrame(uint64_t last_seq, WyldTubeFrameInfo& info, void* pixels,
                             std::size_t capacity) {
    std::memset(&info, 0, sizeof(info));
    const bool info_only = (last_seq & WYLDTUBE_FRAME_INFO_ONLY) != 0;
    last_seq &= ~WYLDTUBE_FRAME_INFO_ONLY;
    mutexLock(&m_mutex);
    if (!info_only) m_last_request_ms = NowMs();  // solo quien mira mantiene el vídeo
    info.position_ms = m_clock_ms;
    info.duration_ms = m_duration_ms;
    if (m_playing) info.flags |= WYLDTUBE_FRAME_FLAG_PLAYING;
    if (m_active) info.flags |= WYLDTUBE_FRAME_FLAG_ACTIVE;
    if (m_loading) info.flags |= WYLDTUBE_FRAME_FLAG_LOADING;
    if (!m_shared_url.empty()) info.flags |= WYLDTUBE_FRAME_FLAG_HAS_VIDEO;
    if (m_shared_live) info.flags |= WYLDTUBE_FRAME_FLAG_LIVE;
    info.width = m_front_width;
    info.height = m_front_height;
    info.seq = m_front_seq;
    info.pts_ms = m_front_pts;
    const std::size_t bytes = static_cast<std::size_t>(m_front_width) * m_front_height * 2;
    if (!info_only && m_front_seq != 0 && m_front_seq != last_seq && pixels && bytes <= capacity &&
        m_front.size() * 2 >= bytes) {
        std::memcpy(pixels, m_front.data(), bytes);
        info.flags |= WYLDTUBE_FRAME_FLAG_NEW;
    }
    mutexUnlock(&m_mutex);
}

void VideoPipeline::ThreadEntry(void* self) {
    static_cast<VideoPipeline*>(self)->Run();
}

bool VideoPipeline::ResetCodec() {
    if (m_avc) {
        if (!m_logged_memory) {
            Log("vídeo: memoria en uso antes de H.264: %u KB",
                static_cast<unsigned>(HeapInUse() / 1024));
        }
        if (!m_h264.Open()) {
            Log("vídeo: no se pudo abrir el decodificador H.264");
            return false;
        }
        return true;
    }
    if (m_codec_ready) {
        vpx_codec_destroy(&m_codec);
        m_codec_ready = false;
    }
    vpx_codec_dec_cfg_t config = {};
    config.threads = 1;
    if (vpx_codec_dec_init(&m_codec, vpx_codec_vp9_dx(), &config, 0) != VPX_CODEC_OK) {
        Log("vídeo: vpx_codec_dec_init falló");
        return false;
    }
    m_codec_ready = true;
    return true;
}

void VideoPipeline::CloseStream() {
    if (m_open) {
        m_downloader.Close();
    }
    if (m_codec_ready) {
        vpx_codec_destroy(&m_codec);  // libera los fotogramas de referencia
        m_codec_ready = false;
    }
    m_h264.Close();
    m_input.Clear();
    m_packet.clear();
    m_packet.shrink_to_fit();
    m_packet_valid = false;
    m_open = false;
    // La estadística de 30 s vuelve a empezar con el vídeo: con la ventana
    // cerrada no hay nada que medir (m_last_pts queda en -1).
    m_stat_since_ms = 0;
    m_stat_decoded = 0;
    m_stat_shown = 0;
}

// Modo HLS: la lista de trozos del vídeo, la primera vez que hace falta.
bool VideoPipeline::LoadPlaylist() {
    if (m_playlist) {
        return true;
    }
    Http::Response response;
    auto playlist = std::make_shared<HlsPlaylist>();
    playlist->Begin(m_url);
    std::size_t received = 0;
    const bool downloaded = m_http.Stream(m_url, {"User-Agent: " + m_user_agent},
        [&playlist, &received](const void* data, std::size_t size) {
            received += size;
            playlist->Feed(static_cast<const char*>(data), size);
            return received <= kMaxPlaylist;
        }, response);
    if (!downloaded || response.status != 200) {
        Log("vídeo: no se pudo bajar la lista HLS (%s)", response.error.empty() ?
            std::to_string(response.status).c_str() : response.error.c_str());
        if (response.status == 403 || response.status == 404) {
            m_failed = true;
        }
        return false;
    }
    // El VP9 va en MP4 fragmentado (con trozo de inicialización); el H.264, en
    // MPEG-TS.
    if (!playlist->Finish() || (!m_avc && playlist->InitUrl().empty())) {
        Log("vídeo: lista HLS ilegible o sin MP4 fragmentado");
        m_failed = true;
        return false;
    }
    if (m_live) {
        playlist->SetLive();
        if (!playlist->Live()) {
            Log("vídeo: el directo no trae números de trozo; solo audio");
            m_failed = true;
            return false;
        }
    }
    m_playlist = playlist;
    Log("vídeo: HLS %s en %u trozos", m_avc ? "H.264" : "VP9",
        static_cast<unsigned>(playlist->Count()));
    return true;
}

void VideoPipeline::EnsureCues() {
    if (m_cues_loaded || m_hls) {
        return;
    }
    m_cues_loaded = true;
    if (!m_index_end || m_index_end >= kMaxIndexBytes) {
        return;
    }
    char range[48];
    std::snprintf(range, sizeof(range), "%crange=0-%llu",
                  m_url.find('?') == std::string::npos ? '?' : '&',
                  static_cast<unsigned long long>(m_index_end));
    Http::Response response;
    if (!m_http.Request(m_url + range, {"User-Agent: " + m_user_agent}, nullptr, nullptr,
                        kMaxIndexBytes, response)) {
        Log("vídeo: índice: %s", response.error.c_str());
        if (response.status == 403) {
            m_failed = true;
        }
        return;
    }
    if (!ParseWebmIndex(reinterpret_cast<const uint8_t*>(response.body.data()),
                        response.body.size(), m_cues)) {
        Log("vídeo: índice ilegible");
        m_cues.clear();
    }
}

bool VideoPipeline::Reposition(int64_t position_ms) {
    CloseStream();
    if (m_hls) {
        if (!LoadPlaylist() || !ResetCodec()) {
            return false;
        }
        // Cada trozo empieza con un fotograma clave.
        m_fmp4.Reset();
        m_ts.Reset();
        m_input.Clear();
        m_need_keyframe = true;
        m_last_pts = -1;
        m_catchup_ms = position_ms;
        m_last_publish_ms = NowMs();
        m_downloader.OpenSegments(m_playlist, m_user_agent, m_playlist->SegmentAt(position_ms));
        m_open = true;
        return true;
    }
    EnsureCues();
    if (m_failed || !ResetCodec()) {
        return false;
    }
    uint64_t offset = 0;
    for (const CuePoint& cue : m_cues) {
        if (cue.time_ms <= position_ms) {
            offset = cue.offset;
        } else {
            break;
        }
    }
    m_demuxer.SetTrackType(1);
    m_demuxer.Reset(offset == 0);
    m_input.Clear();
    m_need_keyframe = true;
    m_last_pts = -1;
    m_catchup_ms = position_ms;
    m_last_publish_ms = NowMs();
    m_downloader.Open(m_url, m_user_agent, m_length, offset);
    m_open = true;
    return true;
}

void VideoPipeline::Publish(const vpx_image_t* image, int64_t pts_ms) {
    int width = 0;
    int height = 0;
    if (!ConvertToRgba4444(image, WYLDTUBE_MAX_FRAME_WIDTH, WYLDTUBE_MAX_FRAME_HEIGHT, m_back,
                           width, height)) {
        return;
    }
    mutexLock(&m_mutex);
    m_front.swap(m_back);
    m_front_width = static_cast<uint32_t>(width);
    m_front_height = static_cast<uint32_t>(height);
    m_front_pts = pts_ms;
    ++m_front_seq;
    if (m_front_seq == 0) {
        m_front_seq = 1;
    }
    mutexUnlock(&m_mutex);
}

void VideoPipeline::PublishAvc() {
    int width = 0;
    int height = 0;
    if (!ConvertPlanesToRgba4444(m_h264.Planes(), m_h264.Strides(), m_h264.Width(),
                                 m_h264.Height(), WYLDTUBE_MAX_FRAME_WIDTH,
                                 WYLDTUBE_MAX_FRAME_HEIGHT, m_back, width, height)) {
        return;
    }
    mutexLock(&m_mutex);
    m_front.swap(m_back);
    m_front_width = static_cast<uint32_t>(width);
    m_front_height = static_cast<uint32_t>(height);
    m_front_pts = m_h264.PtsMs();
    ++m_front_seq;
    if (m_front_seq == 0) {
        m_front_seq = 1;
    }
    mutexUnlock(&m_mutex);
}

void VideoPipeline::DecodeUntil(int64_t target_ms) {
    const vpx_image_t* last_image = nullptr;
    int64_t last_image_pts = 0;
    for (int decoded = 0; decoded < kMaxDecodesPerRound;) {
        if (!m_packet_valid) {
            OpusPacket packet;  // sirve para cualquier paquete del WebM
            bool need_data;
            bool packet_ready;
            if (m_avc) {
                const TsDemuxer::Result result = m_ts.Next(m_input, packet);
                need_data = result == TsDemuxer::Result::NeedData;
                packet_ready = result == TsDemuxer::Result::Packet;
            } else if (m_hls) {
                const Fmp4Demuxer::Result result = m_fmp4.Next(m_input, packet);
                need_data = result == Fmp4Demuxer::Result::NeedData;
                packet_ready = result == Fmp4Demuxer::Result::Packet;
            } else {
                const WebmDemuxer::Result result = m_demuxer.Next(m_input, packet);
                need_data = result == WebmDemuxer::Result::NeedData;
                packet_ready = result == WebmDemuxer::Result::Packet;
            }
            if (!need_data && !packet_ready) {
                continue;
            }
            if (need_data) {
                if (m_downloader.Read(m_input) > 0) {
                    continue;
                }
                const int error = m_downloader.Error();
                if (error > 0) {
                    Log("vídeo: HTTP %d; la ventana mostrará solo la miniatura", error);
                    m_failed = true;
                    CloseStream();
                    return;
                }
                if (error < 0) {
                    // Red: se vuelve a intentar desde donde va el audio.
                    m_open = false;
                }
                break;
            }
            m_packet.assign(packet.data, packet.data + packet.size);
            m_packet_pts = packet.timestamp_ms;
            m_packet_pts_show = m_avc ? m_ts.LastPtsMs() : packet.timestamp_ms;
            if (m_live) {
                m_packet_pts = m_live_clock.Map(m_packet_pts);
                m_packet_pts_show = m_live_clock.Map(m_packet_pts_show);
            }
            m_packet_valid = true;
        }
        if (m_packet_pts > target_ms) {
            break;  // aún no toca
        }
        m_packet_valid = false;
        if (m_avc) {
            if (m_need_keyframe) {
                if (!H264HasIdr(m_packet.data(), m_packet.size())) {
                    continue;
                }
                m_need_keyframe = false;
            }
            ++decoded;
            ++m_stat_decoded;
            bool got_image = false;
            if (!m_h264.Decode(m_packet.data(), m_packet.size(), m_packet_pts,
                               m_packet_pts_show, got_image)) {
                m_need_keyframe = true;
                continue;
            }
            if (got_image) {
                m_stat_height = m_h264.Height();
            }
            if (!m_logged_memory && got_image) {
                m_logged_memory = true;
                Log("vídeo: H.264 %dx%d decodificando; memoria en uso: %u KB", m_h264.Width(),
                    m_h264.Height(), static_cast<unsigned>(HeapInUse() / 1024));
            }
            m_last_pts = m_packet_pts;
            continue;
        }
        if (m_need_keyframe) {
            vpx_codec_stream_info_t info = {};
            info.sz = sizeof(info);
            if (vpx_codec_peek_stream_info(vpx_codec_vp9_dx(), m_packet.data(),
                                           static_cast<unsigned int>(m_packet.size()),
                                           &info) != VPX_CODEC_OK || !info.is_kf) {
                continue;
            }
            m_need_keyframe = false;
        }
        ++decoded;
        if (vpx_codec_decode(&m_codec, m_packet.data(), static_cast<unsigned int>(m_packet.size()),
                             nullptr, 0) != VPX_CODEC_OK) {
            m_need_keyframe = true;  // fotograma dañado: esperar al siguiente clave
            last_image = nullptr;
            continue;
        }
        vpx_codec_iter_t iterator = nullptr;
        const vpx_image_t* image;
        while ((image = vpx_codec_get_frame(&m_codec, &iterator)) != nullptr) {
            last_image = image;
            last_image_pts = m_packet_pts;
        }
        m_last_pts = m_packet_pts;
    }
    // Solo se convierte el último: los anteriores ya llegan tarde. Mientras
    // se alcanza al audio tras un salto, no se enseña el avance rápido (salvo
    // si tarda tanto que la ventana se quedaría congelada).
    if (m_avc) {
        // El decodificador guarda la última imagen: se enseña si es nueva.
        if (m_h264.HasImage() && (m_h264.PtsMs() >= target_ms - 300 ||
                                  NowMs() - m_last_publish_ms > 1000)) {
            PublishAvc();
            m_h264.ForgetImage();
            m_last_publish_ms = NowMs();
            ++m_stat_shown;
        }
        // Cada 30 s, cuánto se decodifica y se enseña y cuánto se va por
        // detrás del audio (para saber si el tamaño elegido va fluido).
        const int64_t now = NowMs();
        if (m_stat_since_ms == 0) {
            m_stat_since_ms = now;
        } else if (now - m_stat_since_ms >= 30000 && m_last_pts >= 0) {
            Log("vídeo: %dp, en 30 s %d fotogramas decodificados y %d mostrados; "
                "retraso %lld ms; memoria %u KB", m_stat_height, m_stat_decoded, m_stat_shown,
                static_cast<long long>(target_ms - m_last_pts),
                static_cast<unsigned>(HeapInUse() / 1024));
            m_stat_since_ms = now;
            m_stat_decoded = 0;
            m_stat_shown = 0;
        }
        return;
    }
    const bool caught_up = last_image_pts >= target_ms - 300;
    if (last_image && (caught_up || NowMs() - m_last_publish_ms > 1000)) {
        Publish(last_image, last_image_pts);
        m_last_publish_ms = NowMs();
    }
}

void VideoPipeline::Run() {
    for (;;) {
        mutexLock(&m_mutex);
        if (m_quit) {
            mutexUnlock(&m_mutex);
            return;
        }
        const bool wanted = NowMs() - m_last_request_ms < kRequestTimeoutMs;
        const bool active = m_active && !m_shared_url.empty();
        const uint32_t generation = m_stream_generation;
        const uint32_t epoch = m_seek_epoch;
        const int64_t clock = m_clock_ms;
        if (generation != m_open_generation) {
            m_url = m_shared_url;
            m_user_agent = m_shared_user_agent;
            m_length = m_shared_length;
            m_index_end = m_shared_index_end;
            m_hls = m_shared_hls;
            m_avc = m_shared_hls && m_shared_avc;
            m_live = m_shared_hls && m_shared_live;
        }
        m_live_clock = m_shared_live_clock;
        mutexUnlock(&m_mutex);

        if (generation != m_open_generation) {
            CloseStream();
            m_open_generation = generation;
            m_cues.clear();
            m_cues_loaded = false;
            m_playlist.reset();
            m_failed = false;
        }
        // En directo, el vídeo espera a que el audio fije el reloj.
        if (!wanted || !active || m_failed || (m_live && !m_live_clock.valid)) {
            if (m_open || m_codec_ready) {
                CloseStream();
            }
            svcSleepThread(100'000'000ULL);
            continue;
        }

        // Tras reposicionar se empieza en el fotograma clave anterior, que
        // puede quedar varios segundos atrás: eso no cuenta como retraso.
        const bool catching_up = m_last_pts < m_catchup_ms;
        const bool lagging = m_open && m_last_pts >= 0 && !catching_up &&
                             clock - m_last_pts > kMaxLagMs;
        if (!m_open || epoch != m_open_epoch || lagging) {
            m_open_epoch = epoch;
            if (!Reposition(clock + (lagging ? 500 : 0))) {
                svcSleepThread(500'000'000ULL);
                continue;
            }
        }

        DecodeUntil(clock);

        int64_t wait_ms = 15;
        if (m_packet_valid) {
            wait_ms = m_packet_pts - clock;
            if (wait_ms < 4) wait_ms = 4;
            if (wait_ms > 40) wait_ms = 40;
        }
        svcSleepThread(static_cast<uint64_t>(wait_ms) * 1'000'000ULL);
    }
}
