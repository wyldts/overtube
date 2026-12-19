#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

// Cambia la velocidad del audio sin cambiar el tono (WSOLA): toma trozos de
// 32 ms de la entrada, separados según la velocidad, y los solapa a la mitad
// en la salida. Cada trozo se busca (±8 ms) donde mejor encaja con el
// anterior, para que la voz no suene a eco ni a trompicones.
// PCM estéreo de 16 bits intercalado (L, R), 48 kHz.
class TimeStretch {
public:
    static constexpr int kChannels = 2;

    TimeStretch();

    // Por ciento: 75 = más lento, 200 = el doble de rápido.
    void SetSpeed(int percent);
    // Olvida todo lo pendiente (tras un salto).
    void Reset();

    void Push(const int16_t* pcm, std::size_t frames);
    // Añade a out (intercalado) lo que ya está listo. Devuelve los fotogramas añadidos.
    std::size_t Pull(std::vector<int16_t>& out);
    // Final del vídeo: lo que queda del último trozo.
    std::size_t Flush(std::vector<int16_t>& out);

private:
    static constexpr int kWindow = 1536;        // 32 ms
    static constexpr int kHop = kWindow / 2;    // salida: 16 ms por trozo
    static constexpr int kSearch = 384;         // ±8 ms de búsqueda
    static constexpr int kCompare = kHop / 2;   // lo que se compara al buscar

    int Mono(int64_t frame) const;
    int64_t BestStart(int64_t nominal) const;

    std::vector<int16_t> m_in;   // entrada pendiente; m_in[0] es el fotograma m_in_base
    int64_t m_in_base = 0;
    double m_nominal = 0;        // dónde tocaría el siguiente trozo (fotograma de la entrada)
    int64_t m_prev = -1;         // dónde empezó el trozo anterior (-1: aún ninguno)
    std::vector<float> m_window;
    std::vector<float> m_tail;   // segunda mitad del trozo anterior, ya con la ventana
    int m_speed = 100;
};
