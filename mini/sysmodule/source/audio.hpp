#pragma once

#include <switch.h>

#include <cstddef>
#include <cstdint>
#include <vector>

// Salida de audio por audout: estéreo, 16 bits, 48 kHz, en bloques de 200 ms.
// No bloquea: el reproductor mete PCM con Push() mientras NeedsData() diga que
// sí, y llama a Pump() a menudo para devolver bloques ya sonados y encolar los
// nuevos.
class AudioOut {
public:
    static constexpr int kSampleRate = 48000;
    static constexpr int kChannels = 2;
    static constexpr int kBlockFrames = kSampleRate / 5;  // 200 ms
    static constexpr int kBlockCount = 10;                // 2 s en cola como mucho

    bool Init();
    void Exit();

    // PCM intercalado (L,R). start_ms: instante del vídeo de la primera muestra.
    void Push(const int16_t* pcm, std::size_t frames, int64_t start_ms);
    bool NeedsData() const;
    // Encola lo pendiente aunque no llene un bloque (final del vídeo).
    void Drain();
    void Pump();

    // Quita todo lo encolado; la posición pasa a ser position_ms.
    void Flush(int64_t position_ms);

    // Instante del vídeo que se está oyendo ahora.
    int64_t PositionMs() const { return m_position_ms; }
    // Igual, pero avanzando entre bloque y bloque (para sincronizar el vídeo).
    int64_t SmoothPositionMs() const;
    // Bloques en la cola del sistema.
    int QueuedBlocks() const { return m_queued; }
    bool PendingEmpty() const { return m_pending_frames == 0; }

    void SetVolume(int percent);
    // Velocidad del vídeo (por ciento): cuánto avanza el vídeo por cada
    // segundo que suena. El audio ya llega estirado (TimeStretch); esto solo
    // cambia la cuenta de la posición. Cambiarla pide un Flush antes.
    void SetSpeed(int percent) { m_speed = percent > 0 ? percent : 100; }

private:
    struct Block {
        AudioOutBuffer buffer;
        int16_t* samples = nullptr;
        int64_t start_ms = 0;
        int64_t media_ms = 0;  // tiempo del vídeo que ocupa (según la velocidad)
        std::size_t frames = 0;
        bool queued = false;
    };

    void Submit(std::size_t frames);
    void Reclaim();

    Block m_blocks[kBlockCount];
    void* m_memory = nullptr;
    std::size_t m_block_bytes = 0;
    bool m_ready = false;
    int m_queued = 0;
    uint64_t m_order = 0;           // para encolar siempre el bloque más antiguo libre

    std::vector<int16_t> m_pending; // PCM que aún no llena un bloque
    std::size_t m_pending_frames = 0;
    int64_t m_pending_start_ms = 0;

    int64_t m_position_ms = 0;
    int64_t m_clock_ms = 0;         // posición en el instante m_clock_at
    int64_t m_clock_at = 0;         // 0 = aún no suena nada desde el último Flush
    float m_software_gain = 1.0f;   // si audout no deja cambiar el volumen
    int m_speed = 100;
};
