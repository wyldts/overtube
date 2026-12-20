#pragma once

#include "aac.hpp"
#include "adts.hpp"
#include "audio.hpp"
#include "browse.hpp"
#include "downloader.hpp"
#include "http.hpp"
#include "innertube.hpp"
#include "ipc_server.hpp"
#include "stretch.hpp"
#include "video.hpp"
#include "webm.hpp"

#include <cstdint>
#include <string>
#include <vector>

struct OpusDecoder;

// Bucle principal del Mini: lee órdenes de cmd.txt, reproduce el audio del
// vídeo y publica el estado en state.txt.
class Player {
public:
    bool Init();
    void Run();
    void Exit();

private:
    enum class State { Idle, Loading, Playing, Paused, Ended, Error };

    void LoadPersistedState();
    void PollCommand();
    void Execute(const std::string& command, const std::string& arg1, const std::string& arg2,
                 const std::string& arg3 = std::string());

    void Load(const std::string& video_id, int64_t start_ms, bool play);
    // offset: byte del audio WebM o, en modo HLS, número de trozo.
    void StartStream(uint64_t offset, bool from_start, int64_t skip_until_ms);
    // Siguiente paquete de audio decodificado en m_pcm (fotogramas, 0 = nada
    // que sonar, -1 = faltan datos).
    int DecodeNext(int64_t& timestamp_ms);
    void SeekTo(int64_t target_ms);
    void Pause();
    void Resume();
    void Stop();
    void Fail(const std::string& message);
    void Recover(int error);
    void EnsureCues();

    void Feed();
    // Audio decodificado hacia la salida (estirado si la velocidad no es 1x).
    void PushAudio(const int16_t* pcm, std::size_t frames, int64_t start_ms);
    void PushStretched(std::size_t frames);
    // Aplica m_speed (los directos van siempre a 1x).
    void ApplySpeed();
    // Guarda por dónde va el vídeo actual (para seguir donde se dejó).
    void RememberCurrent();
    // Directo: dónde va ahora (unos trozos por detrás de lo último publicado)
    // y lo más antiguo que aún se puede ver; ClampLive deja target entre los dos.
    int64_t LiveEdgeMs() const;
    int64_t LiveWindowStartMs() const;
    int64_t ClampLive(int64_t target_ms) const;
    int64_t MapLiveTimestamp(int64_t raw_ms);
    int64_t CurrentMs() const;
    void UpdateVideoClock();
    void CheckCloseApp();
    void WriteState(bool force);

    Http m_http;
    Browser m_browser;
    bool m_browser_ready = false;
    bool m_low_memory_logged = false;
    int m_list_thumb_width = WYLDTUBE_LIST_THUMB_WIDTH;  // la última que pidió el overlay
    Downloader m_downloader{256 * 1024, 768 * 1024};
    VideoPipeline m_video;
    IpcServer m_ipc;
    uint32_t m_seek_epoch = 0;
    AudioOut m_audio;
    WebmDemuxer m_demuxer;
    ByteBuffer m_input;
    OpusDecoder* m_opus = nullptr;
    // Modo HLS: audio AAC por trozos.
    AdtsDemuxer m_adts;
    AacDecoder m_aac;
    bool m_aac_ready = false;
    std::vector<int16_t> m_pcm;
    // Velocidad: la elegida y la que se aplica ahora (los directos, a 100).
    TimeStretch m_stretch;
    std::vector<int16_t> m_stretched;
    int m_speed = 100;
    int m_speed_now = 100;
    bool m_stretch_started = false;
    int64_t m_stretch_base_ms = 0;     // instante del vídeo de la primera muestra estirada
    int64_t m_stretch_out_frames = 0;  // fotogramas estirados desde entonces
    int64_t m_next_position_save_ms = 0;
    int m_queue_count = 0;             // vídeos en la cola (cola.txt)

    State m_state = State::Idle;
    std::string m_video_id;
    StreamInfo m_stream;
    std::string m_error;
    std::string m_thumb_id;
    std::vector<CuePoint> m_cues;
    bool m_cues_loaded = false;
    int64_t m_skip_until_ms = 0;
    int64_t m_paused_ms = 0;
    bool m_input_finished = false;
    bool m_stream_worked = false;   // la URL actual ya dio datos
    int m_recoveries = 0;
    int64_t m_retry_at_ms = 0;      // reintento pendiente tras un fallo de red
    // Directo: reloj común del audio y el vídeo, y el instante (en la cuenta
    // de la lista) del primer trozo pedido tras el último salto.
    LiveClock m_live_clock;
    int64_t m_live_expect_ms = 0;
    bool m_live_check = false;

    int m_volume = 100;
    bool m_autoplay = true;          // al acabar, el primero de "a continuación"
    std::string m_autoplay_next;     // vídeo que se pondrá en la próxima vuelta
    std::string m_last_video_id;
    int64_t m_last_position_ms = 0;

    unsigned long long m_last_sequence = 0;
    bool m_close_app_pending = false;   // cerrar YouTube en cuanto suene
    int64_t m_close_app_deadline_ms = 0;
    int64_t m_next_poll_ms = 0;
    int64_t m_next_state_ms = 0;
    std::string m_last_state_key;
};
