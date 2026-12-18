#include "ipc_server.hpp"

#include "util.hpp"
#include "video.hpp"
#include "wyldtube_mini.hpp"

#include <cstring>

namespace {
    constexpr std::size_t kThreadStack = 0x8000;
    constexpr int kThreadPriority = 0x2C;
    constexpr Result kResultUnknownCommand = MAKERESULT(Module_Libnx, LibnxError_BadInput);

    // Escribe la respuesta CMIF en la TLS.
    void WriteResponse(Result result, const void* data, std::size_t size) {
        void* base = armGetTls();
        const u32 words = static_cast<u32>((16 + sizeof(CmifOutHeader) + size + 3) / 4);
        HipcRequest hipc = hipcMakeRequestInline(base, .type = CmifCommandType_Invalid,
                                                 .num_data_words = words);
        auto* header = static_cast<CmifOutHeader*>(cmifGetAlignedDataStart(hipc.data_words, base));
        header->magic = CMIF_OUT_HEADER_MAGIC;
        header->version = 0;
        header->result = result;
        header->token = 0;
        if (size) {
            std::memcpy(header + 1, data, size);
        }
    }
}

bool IpcServer::Start(VideoPipeline* video) {
    m_video = video;
    Result rc = smRegisterService(&m_handles[0], smEncodeName(WYLDTUBE_SERVICE_NAME), false,
                                  kMaxSessions);
    if (R_FAILED(rc)) {
        Log("no se pudo registrar el servicio %s: 0x%x", WYLDTUBE_SERVICE_NAME, rc);
        return false;
    }
    m_count = 1;
    rc = threadCreate(&m_thread, &IpcServer::ThreadEntry, this, nullptr, kThreadStack,
                      kThreadPriority, -2);
    if (R_FAILED(rc) || R_FAILED(threadStart(&m_thread))) {
        Log("no se pudo crear el hilo IPC: 0x%x", rc);
        return false;
    }
    return true;
}

void IpcServer::ThreadEntry(void* self) {
    static_cast<IpcServer*>(self)->Run();
}

void IpcServer::CloseSession(int index) {
    svcCloseHandle(m_handles[index]);
    for (int i = index; i + 1 < m_count; ++i) {
        m_handles[i] = m_handles[i + 1];
    }
    --m_count;
}

bool IpcServer::HandleRequest() {
    void* base = armGetTls();
    const HipcParsedRequest request = hipcParseRequest(base);
    if (request.meta.type == CmifCommandType_Close) {
        return false;
    }
    if (request.meta.type != CmifCommandType_Request) {
        WriteResponse(kResultUnknownCommand, nullptr, 0);
        return true;
    }
    const auto* header =
        static_cast<const CmifInHeader*>(cmifGetAlignedDataStart(request.data.data_words, base));
    if (header->magic != CMIF_IN_HEADER_MAGIC) {
        WriteResponse(kResultUnknownCommand, nullptr, 0);
        return true;
    }

    switch (header->command_id) {
    case WYLDTUBE_IPC_GET_FRAME: {
        uint64_t last_seq = 0;
        std::memcpy(&last_seq, header + 1, sizeof(last_seq));
        void* pixels = nullptr;
        std::size_t capacity = 0;
        if (request.meta.num_recv_buffers >= 1) {
            pixels = hipcGetBufferAddress(&request.data.recv_buffers[0]);
            capacity = hipcGetBufferSize(&request.data.recv_buffers[0]);
        }
        WyldTubeFrameInfo info;
        m_video->GetFrame(last_seq, info, pixels, capacity);
        WriteResponse(0, &info, sizeof(info));
        return true;
    }
    default:
        WriteResponse(kResultUnknownCommand, nullptr, 0);
        return true;
    }
}

void IpcServer::Run() {
    for (;;) {
        s32 index = -1;
        Result rc = svcReplyAndReceive(&index, m_handles, m_count, INVALID_HANDLE, UINT64_MAX);
        if (R_FAILED(rc)) {
            if (rc == KERNELRESULT(ConnectionClosed) && index > 0 && index < m_count) {
                CloseSession(index);
            } else {
                svcSleepThread(10'000'000ULL);
            }
            continue;
        }
        if (index == 0) {
            Handle session;
            if (R_SUCCEEDED(svcAcceptSession(&session, m_handles[0]))) {
                if (m_count < 1 + kMaxSessions) {
                    m_handles[m_count++] = session;
                } else {
                    svcCloseHandle(session);
                }
            }
            continue;
        }
        if (index < 0 || index >= m_count) {
            continue;
        }
        if (!HandleRequest()) {
            CloseSession(index);
            continue;
        }
        // Solo responder: sin esperar nada (devuelve "tiempo agotado").
        s32 unused;
        rc = svcReplyAndReceive(&unused, nullptr, 0, m_handles[index], 0);
        if (rc != KERNELRESULT(TimedOut) && R_FAILED(rc)) {
            CloseSession(index);
        }
    }
}
