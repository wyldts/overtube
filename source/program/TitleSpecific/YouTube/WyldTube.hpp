#pragma once

#include "lib.hpp"

#include <cstddef>

// WyldTube: integración con YouTube (Cobalt) y con el sysmodule WyldTube Mini.
//
//  - Al pulsar HOME con un vídeo en marcha, escribe en la SD la orden
//    "play <vídeo> <segundo>" para WyldTube Mini, que sigue con el audio.
//  - Al volver a YouTube, para el Mini, lee en qué segundo iba y se lo pasa a
//    wyldtube.js para que el vídeo continúe desde ahí.
//  - Canal JS -> nativo: wyldtube.js abre XHR a https://<orden>.wyldtube.invalid/
//    y el hook de CSP de YouTube.cpp las intercepta (se bloquean: no salen a
//    la red).
//  - Canal nativo -> JS: al recibir la orden "sy" se evalúa un script que deja
//    los datos en window.__wyldtubeInbox.
namespace TitleSpecific::YouTube::WyldTube {
    using EvaluateFn = void (*)(void*, const unsigned char*, unsigned long, const char*);

    // Instala los hooks de nn::oe. Se llama una vez, al arrancar.
    void Install(EvaluateFn evaluate);

    // Se llama cada vez que Cobalt crea la ventana de la página, después de
    // TizenTube: aplica el modo de foco y evalúa wyldtube.js.
    void OnWindowCreated(void* global_environment);

    // Devuelve true si el host es una orden de WyldTube (*.wyldtube.invalid).
    // En ese caso la petición se debe bloquear. resource_type es el tipo de
    // recurso de la comprobación CSP (solo para el diagnóstico).
    bool HandleControlHost(const char* host, std::size_t length, int resource_type);
}
