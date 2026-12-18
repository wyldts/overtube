#include "h264.hpp"

#include "util.hpp"

#include <malloc.h>

#include <cstring>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/log.h>
}

// Solo el decodificador H.264 de ffmpeg. Las funciones que buscan códecs por
// la lista completa (allcodecs.c) se sustituyen por estas: si no, el enlazador
// mete los cientos de códecs de la biblioteca y sus tablas (unos 16 MB de
// memoria, más de lo que tiene el Mini). Así ffmpeg ocupa unos 2,3 MB.
extern "C" {
extern const AVCodec ff_h264_decoder;

const AVCodec* av_codec_iterate(void** opaque) {
    if (*opaque) {
        return nullptr;
    }
    *opaque = reinterpret_cast<void*>(1);
    return &ff_h264_decoder;
}
const AVCodec* avcodec_find_decoder(enum AVCodecID id) {
    return id == AV_CODEC_ID_H264 ? &ff_h264_decoder : nullptr;
}
const AVCodec* avcodec_find_decoder_by_name(const char*) { return nullptr; }
const AVCodec* avcodec_find_encoder(enum AVCodecID) { return nullptr; }
const AVCodec* avcodec_find_encoder_by_name(const char*) { return nullptr; }
}

std::size_t HeapInUse() {
    struct mallinfo info = mallinfo();
    return static_cast<std::size_t>(info.uordblks);
}

std::size_t HeapArena() {
    struct mallinfo info = mallinfo();
    return static_cast<std::size_t>(info.arena);
}

bool H264Decoder::Open() {
    Close();
    av_log_set_level(AV_LOG_QUIET);
    m_context = avcodec_alloc_context3(&ff_h264_decoder);
    if (!m_context) {
        return false;
    }
    m_context->thread_count = 1;  // un solo hilo: el Mini corre en un núcleo
    m_context->flags2 |= AV_CODEC_FLAG2_FAST;
    if (avcodec_open2(m_context, &ff_h264_decoder, nullptr) < 0) {
        Log("vídeo: avcodec_open2 (H.264) falló");
        Close();
        return false;
    }
    m_packet = av_packet_alloc();
    m_frame = av_frame_alloc();
    m_image = av_frame_alloc();
    if (!m_packet || !m_frame || !m_image) {
        Close();
        return false;
    }
    m_has_image = false;
    return true;
}

void H264Decoder::Close() {
    if (m_context) {
        avcodec_free_context(&m_context);
    }
    if (m_packet) {
        av_packet_free(&m_packet);
    }
    if (m_frame) {
        av_frame_free(&m_frame);
    }
    if (m_image) {
        av_frame_free(&m_image);
    }
    m_has_image = false;
}

bool H264Decoder::Decode(const uint8_t* data, std::size_t size, int64_t dts_ms, int64_t pts_ms,
                         bool& got_image) {
    got_image = false;
    if (!m_context) {
        return false;
    }
    // ffmpeg necesita relleno a cero tras los datos: se copian a un búfer suyo.
    av_packet_unref(m_packet);
    if (av_new_packet(m_packet, static_cast<int>(size)) < 0) {
        return false;
    }
    std::memcpy(m_packet->data, data, size);
    m_packet->pts = pts_ms;
    m_packet->dts = dts_ms;
    const int sent = avcodec_send_packet(m_context, m_packet);
    av_packet_unref(m_packet);
    if (sent < 0 && sent != AVERROR(EAGAIN)) {
        return false;
    }
    for (;;) {
        const int received = avcodec_receive_frame(m_context, m_frame);
        if (received < 0) {
            break;
        }
        if (m_frame->format == AV_PIX_FMT_YUV420P || m_frame->format == AV_PIX_FMT_YUVJ420P) {
            av_frame_unref(m_image);
            av_frame_move_ref(m_image, m_frame);
            m_image_pts_ms = m_image->pts != AV_NOPTS_VALUE ? m_image->pts : pts_ms;
            m_has_image = true;
            got_image = true;
        } else {
            av_frame_unref(m_frame);
        }
    }
    return true;
}

const uint8_t* const* H264Decoder::Planes() const { return m_image->data; }
const int* H264Decoder::Strides() const { return m_image->linesize; }
int H264Decoder::Width() const { return m_image->width; }
int H264Decoder::Height() const { return m_image->height; }
