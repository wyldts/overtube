#include "stretch.hpp"

#include <cmath>

TimeStretch::TimeStretch() {
    // Hann periódica: dos ventanas solapadas a la mitad suman 1.
    m_window.resize(kWindow);
    for (int i = 0; i < kWindow; ++i) {
        m_window[i] = 0.5f - 0.5f * std::cos(2.0f * 3.14159265f * i / kWindow);
    }
    m_tail.assign(static_cast<std::size_t>(kHop) * kChannels, 0.0f);
}

void TimeStretch::SetSpeed(int percent) {
    m_speed = percent < 50 ? 50 : percent > 250 ? 250 : percent;
}

void TimeStretch::Reset() {
    m_in.clear();
    m_in_base = 0;
    m_nominal = 0;
    m_prev = -1;
    m_tail.assign(static_cast<std::size_t>(kHop) * kChannels, 0.0f);
}

void TimeStretch::Push(const int16_t* pcm, std::size_t frames) {
    m_in.insert(m_in.end(), pcm, pcm + frames * kChannels);
}

int TimeStretch::Mono(int64_t frame) const {
    const std::size_t i = static_cast<std::size_t>(frame - m_in_base) * kChannels;
    return (m_in[i] + m_in[i + 1]) >> 1;
}

// Entre nominal ± kSearch, el comienzo que más se parece a cómo seguía el
// trozo anterior (correlación normalizada, cada 2 posiciones y 4 muestras).
int64_t TimeStretch::BestStart(int64_t nominal) const {
    if (m_prev < 0) {
        return nominal;
    }
    const int64_t natural = m_prev + kHop;
    int64_t lo = nominal - kSearch;
    if (lo < m_in_base) lo = m_in_base;
    const int64_t hi = nominal + kSearch;
    int64_t best = nominal < m_in_base ? m_in_base : nominal;
    double best_score = -1e30;
    for (int64_t start = lo; start <= hi; start += 2) {
        int64_t dot = 0;
        int64_t energy = 1;
        for (int j = 0; j < kCompare; j += 4) {
            const int a = Mono(natural + j);
            const int b = Mono(start + j);
            dot += static_cast<int64_t>(a) * b;
            energy += static_cast<int64_t>(b) * b;
        }
        const double score = static_cast<double>(dot) / std::sqrt(static_cast<double>(energy));
        if (score > best_score) {
            best_score = score;
            best = start;
        }
    }
    return best;
}

std::size_t TimeStretch::Pull(std::vector<int16_t>& out) {
    std::size_t produced = 0;
    for (;;) {
        const int64_t available = m_in_base + static_cast<int64_t>(m_in.size() / kChannels);
        const int64_t nominal = static_cast<int64_t>(m_nominal + 0.5);
        // Hace falta toda la zona de búsqueda (o el primer trozo entero).
        const int64_t needed = (m_prev < 0 ? nominal : nominal + kSearch) + kWindow;
        if (available < needed) {
            break;
        }
        const int64_t start = BestStart(nominal);

        // Primera mitad: se suma a la cola del trozo anterior y ya es salida.
        const std::size_t base = static_cast<std::size_t>(start - m_in_base) * kChannels;
        for (int i = 0; i < kHop; ++i) {
            for (int c = 0; c < kChannels; ++c) {
                float v = m_tail[static_cast<std::size_t>(i) * kChannels + c] +
                          m_window[i] * m_in[base + static_cast<std::size_t>(i) * kChannels + c];
                v = v > 32767.0f ? 32767.0f : v < -32768.0f ? -32768.0f : v;
                out.push_back(static_cast<int16_t>(std::lrint(v)));
            }
        }
        // Segunda mitad: espera al trozo siguiente.
        for (int i = 0; i < kHop; ++i) {
            for (int c = 0; c < kChannels; ++c) {
                m_tail[static_cast<std::size_t>(i) * kChannels + c] =
                    m_window[kHop + i] * m_in[base + static_cast<std::size_t>(kHop + i) * kChannels + c];
            }
        }
        produced += kHop;
        m_prev = start;
        m_nominal += kHop * m_speed / 100.0;

        // Lo que ya no se puede usar se tira.
        int64_t keep_from = static_cast<int64_t>(m_nominal + 0.5) - kSearch;
        if (m_prev + kHop < keep_from) keep_from = m_prev + kHop;
        if (keep_from > m_in_base) {
            const std::size_t drop = static_cast<std::size_t>(keep_from - m_in_base) * kChannels;
            m_in.erase(m_in.begin(), m_in.begin() + static_cast<long>(drop < m_in.size() ? drop : m_in.size()));
            m_in_base = keep_from;
        }
    }
    return produced;
}

std::size_t TimeStretch::Flush(std::vector<int16_t>& out) {
    std::size_t produced = Pull(out);
    if (m_prev >= 0) {
        for (float v : m_tail) {
            v = v > 32767.0f ? 32767.0f : v < -32768.0f ? -32768.0f : v;
            out.push_back(static_cast<int16_t>(std::lrint(v)));
        }
        produced += kHop;
    }
    Reset();
    return produced;
}
