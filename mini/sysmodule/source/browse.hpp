#pragma once

#include "browse_parse.hpp"
#include "http.hpp"
#include "wyldtube_mini.hpp"

#include <switch.h>

#include <cstdint>
#include <string>
#include <vector>

// Listas de vídeos para la pantalla de YouTube del overlay: búsqueda,
// "a continuación" de un vídeo e historial. Trabaja en su propio hilo para no
// cortar el audio, y deja el resultado en results.txt y results.rgba (ver
// wyldtube_mini.hpp). Una petición nueva cancela la anterior.
class Browser {
public:
    bool Start();
    void Exit();

    // Hilo del reproductor. kind: "search" (arg = búsqueda), "shorts" (arg =
    // búsqueda, solo Shorts), "related" (arg = id del vídeo), "inicio" (como
    // related, para la pestaña Todo: nunca con Shorts) o "history". thumb_width: 128 (overlay estrecho) o
    // 256 (pantalla completa); el alto es 9/16.
    void Request(const std::string& kind, const std::string& arg, int thumb_width);

    // Hilo del reproductor: apunta un vídeo en el historial.
    // Cualquier hilo: el primero de "a continuación" del vídeo id, si ya se
    // pidió esa lista (para la reproducción automática).
    bool NextAfter(const std::string& id, VideoItem& next);

    static void AddToHistory(const std::string& id, const std::string& title,
                             const std::string& channel);

private:
    static void ThreadEntry(void* self);
    void Run();
    void Serve(const std::string& kind, const std::string& arg, int thumb_width);
    bool Fetch(const std::string& kind, const std::string& arg, std::vector<VideoItem>& items,
               std::string& error);
    bool Cancelled();
    // Si toca, mira en GitHub si hay una versión más nueva (actualizacion.txt).
    void CheckForUpdate();
    void WriteResults(const std::string& kind, const std::string& arg, const char* status,
                      const std::string& error, const std::vector<VideoItem>& items,
                      std::size_t thumbs, int thumb_width);

    Thread m_thread;
    bool m_thread_started = false;
    Mutex m_mutex;
    CondVar m_wake;
    Http m_http;

    // Protegido por m_mutex.
    bool m_quit = false;
    bool m_pending = false;
    std::string m_kind;
    std::string m_arg;
    int m_thumb_width = WYLDTUBE_LIST_THUMB_WIDTH;
    std::string m_related_id;
    std::vector<VideoItem> m_related;
    // La última lista de Shorts: "a continuación" de uno de ellos son los que
    // vienen detrás (YouTube solo da vídeos normales).
    std::vector<VideoItem> m_shorts;
    int64_t m_next_update_check_ms = 0;  // solo el hilo de listas
};
