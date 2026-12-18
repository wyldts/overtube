#pragma once

#include <switch.h>

class VideoPipeline;

// Servicio "wyldtb" (ver wyldtube_mini.hpp): el overlay pide por aquí los
// fotogramas del vídeo. Servidor CMIF mínimo sobre libnx, en su propio hilo.
class IpcServer {
public:
    bool Start(VideoPipeline* video);

private:
    static constexpr int kMaxSessions = 4;

    static void ThreadEntry(void* self);
    void Run();
    void CloseSession(int index);
    // Atiende la petición que está en la TLS. false = cerrar la sesión.
    bool HandleRequest();

    VideoPipeline* m_video = nullptr;
    Thread m_thread;
    Handle m_handles[1 + kMaxSessions];  // [0] = puerto
    int m_count = 0;
};
