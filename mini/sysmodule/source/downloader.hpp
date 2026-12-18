#pragma once

#include "hls.hpp"
#include "http.hpp"
#include "webm.hpp"

#include <switch.h>

#include <cstdint>
#include <string>
#include <vector>

// Descarga el audio (o el vídeo) en un hilo aparte, a trozos de "chunk" bytes
// con "&range=", para que la red no detenga la reproducción. Guarda como mucho
// high_water bytes por delante de lo que ya se ha leído.
class Downloader {
public:
    Downloader(std::size_t chunk, std::size_t high_water)
        : m_chunk(chunk), m_high_water(high_water) {}

    bool Start();
    void Exit();

    // Empieza a descargar url desde el byte offset (descarta lo anterior).
    void Open(const std::string& url, const std::string& user_agent,
              uint64_t content_length, uint64_t offset);
    // Modo HLS: descarga entero cada trozo de la lista desde first_segment
    // (antes, el de inicialización si lo hay). Un trozo solo se entrega
    // completo, así que un reintento nunca repite datos.
    void OpenSegments(const HlsPlaylistPtr& playlist, const std::string& user_agent,
                      std::size_t first_segment);
    void Close();

    // Pasa a out todo lo descargado. Devuelve los bytes copiados.
    std::size_t Read(ByteBuffer& out);

    // Fin del archivo y todo leído.
    bool Finished();
    // Error permanente: código HTTP (403, 404...) o -1 si es de red.
    int Error();

private:
    static void ThreadEntry(void* self);
    void Run();
    bool Fetch(uint64_t generation, const std::string& url, const std::string& user_agent,
               uint64_t from, uint64_t to, int& http_status);
    bool FetchSegment(uint64_t generation, const std::string& url,
                      const std::string& user_agent, int& http_status);

    const std::size_t m_chunk;
    const std::size_t m_high_water;
    Thread m_thread;
    bool m_thread_started = false;
    Mutex m_mutex;
    CondVar m_wake;
    Http m_http;

    // Protegido por m_mutex.
    bool m_quit = false;
    uint64_t m_generation = 0;
    std::string m_url;
    std::string m_user_agent;
    uint64_t m_length = 0;       // bytes (o, en modo HLS, piezas que bajar)
    uint64_t m_next_offset = 0;  // byte (o pieza) siguiente
    HlsPlaylistPtr m_playlist;   // modo HLS si no es nulo
    std::size_t m_first_segment = 0;
    bool m_with_init = false;    // la pieza 0 es el trozo de inicialización
    std::vector<uint8_t> m_data;
    int m_error = 0;
    int m_live_waits = 0;        // 404 seguidos en directo (trozo aún no publicado)

    // Solo del hilo de descarga: el trozo HLS que está llegando. Se reutiliza
    // (sin soltar su memoria) para no pedir y soltar bloques grandes cada
    // pocos segundos, que trocean el heap.
    std::vector<uint8_t> m_segment;
};
