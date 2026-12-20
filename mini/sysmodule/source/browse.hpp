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
//
// Las listas crecen: al llegar al final, el overlay pide "más" y se añade la
// página siguiente de YouTube (o lo que sobró de la anterior). Se guardan las
// últimas listas para poder volver a una sin pedirla otra vez.
class Browser {
public:
    // Fresh: pedirla a YouTube. Keep: la misma de antes, si el Mini la tiene
    // (al volver a ella; focus dice por dónde empezar las miniaturas). More:
    // más vídeos de la lista que hay ahora en results.txt.
    enum class Mode { Fresh, Keep, More };

    bool Start();
    void Exit();

    // Hilo del reproductor. kind: "search" (arg = búsqueda), "shorts" (arg =
    // búsqueda, solo Shorts), "related" (arg = id del vídeo), "inicio" (como
    // related, para la pestaña Todo: nunca con Shorts) o "history". thumb_width: 128 (overlay estrecho) o
    // 256 (pantalla completa); el alto es 9/16.
    void Request(const std::string& kind, const std::string& arg, int thumb_width,
                 Mode mode = Mode::Fresh, int focus = 0);

    // Hilo del reproductor: apunta un vídeo en el historial.
    // Cualquier hilo: el primero de "a continuación" del vídeo id, si ya se
    // pidió esa lista (para la reproducción automática).
    bool NextAfter(const std::string& id, VideoItem& next);

    static void AddToHistory(const std::string& id, const std::string& title,
                             const std::string& channel);

private:
    // Una lista ya pedida (solo la toca el hilo de listas).
    struct List {
        std::string kind;
        std::string arg;
        std::vector<VideoItem> items;  // las que ya tiene el overlay
        std::vector<VideoItem> spare;  // llegadas de más: para el siguiente "más"
        std::string continuation;      // página siguiente en YouTube ("" = no hay)
        int64_t used_ms = 0;
    };

    static void ThreadEntry(void* self);
    void Run();
    void Serve(const std::string& kind, const std::string& arg, int thumb_width, Mode mode,
               int focus);
    void ServeMore(int thumb_width);
    // Pone la lista en results.txt y baja las miniaturas que falten, empezando
    // por la de focus.
    void Show(List& list, int thumb_width, int focus);
    // Una página: la primera (continuation vacía) o la siguiente. Deja en
    // next la que viene después ("" si no hay más).
    bool Fetch(const std::string& kind, const std::string& arg, const std::string& continuation,
               std::vector<VideoItem>& items, std::string& next, std::string& error);
    List* Find(const std::string& kind, const std::string& arg);
    List& Store(const std::string& kind, const std::string& arg);
    static const char* MoreState(const List& list);
    bool Cancelled();
    // Si toca, mira en GitHub si hay una versión más nueva (actualizacion.txt).
    void CheckForUpdate();
    void WriteResults(const std::string& kind, const std::string& arg, const char* status,
                      const std::string& error, const std::vector<VideoItem>& items,
                      std::size_t thumbs, int thumb_width, const char* more = "0");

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
    Mode m_mode = Mode::Fresh;
    int m_focus = 0;
    std::string m_related_id;
    std::vector<VideoItem> m_related;
    // La última lista de Shorts: "a continuación" de uno de ellos son los que
    // vienen detrás (YouTube solo da vídeos normales).
    std::vector<VideoItem> m_shorts;
    int64_t m_next_update_check_ms = 0;  // solo el hilo de listas

    // Solo el hilo de listas.
    std::vector<List> m_lists;  // las últimas pedidas (pocas)
    // La que está en results.txt, y qué miniaturas de results.rgba ya están
    // (de qué lista y tamaño son).
    std::string m_shown_kind;
    std::string m_shown_arg;
    std::string m_file_kind;
    std::string m_file_arg;
    int m_file_width = 0;
    std::vector<bool> m_file_has;
};
