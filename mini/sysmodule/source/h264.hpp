#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

struct AVCodecContext;
struct AVFrame;
struct AVPacket;

// Decodificador H.264 (el de ffmpeg, solo ese códec: ver h264.cpp) para el
// vídeo HLS de los clientes que no dan VP9, como IOS_PRODUCER.
class H264Decoder {
public:
    ~H264Decoder() { Close(); }

    bool Open();
    void Close();
    bool IsOpen() const { return m_context != nullptr; }

    // Decodifica un fotograma Annex B. Si sale una imagen, queda en el
    // fotograma guardado (ver Last*) y devuelve true en got_image.
    bool Decode(const uint8_t* data, std::size_t size, int64_t dts_ms, int64_t pts_ms,
                bool& got_image);

    // Último fotograma decodificado (planos Y, U, V de 8 bits 4:2:0).
    bool HasImage() const { return m_has_image; }
    const uint8_t* const* Planes() const;
    const int* Strides() const;
    int Width() const;
    int Height() const;
    int64_t PtsMs() const { return m_image_pts_ms; }
    void ForgetImage() { m_has_image = false; }

private:
    AVCodecContext* m_context = nullptr;
    AVPacket* m_packet = nullptr;
    AVFrame* m_frame = nullptr;
    AVFrame* m_image = nullptr;
    bool m_has_image = false;
    int64_t m_image_pts_ms = 0;
};

// Memoria del heap en uso (para el registro).
std::size_t HeapInUse();
// Memoria que malloc ya ha tomado del montón fijo (lo libre de verdad es
// el montón menos esto, más los huecos).
std::size_t HeapArena();
