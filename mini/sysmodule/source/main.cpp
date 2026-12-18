// WyldTube Mini: sysmodule que sigue reproduciendo el audio de un vídeo de
// YouTube cuando sales de la app (HOME) o mientras juegas.

#include "hls.hpp"
#include "player.hpp"
#include "util.hpp"
#include "wyldtube_mini.hpp"

#include <switch.h>

#include <sys/iosupport.h>
#include <sys/stat.h>

#include <cxxabi.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <new>
#include <typeinfo>

extern "C" {
    // Proceso en segundo plano: sin applet.
    u32 __nx_applet_type = AppletType_None;
    u32 __nx_fs_num_sessions = 1;

    // Montón fijo y pequeño: lo que sobra es para el juego.
    constexpr std::size_t kInnerHeapSize = 0xE00000;  // 14 MiB (audio + vídeo de la ventana)
    alignas(0x1000) char nx_inner_heap[kInnerHeapSize];

    void __libnx_initheap(void);
    void __appInit(void);
    void __appExit(void);
    void __libnx_init_time(void);

    extern char* fake_heap_start;
    extern char* fake_heap_end;

    // Fallos (accesos a memoria indebidos, etc.): en vez de dejar que
    // Atmosphère pare la consola con su pantalla de error (que solo se quita
    // con POWER), el Mini deja un informe y se cierra solo. Como en los módulos
    // de Atmosphère, libnx llama a __libnx_exception_handler con esta pila.
    alignas(16) u8 __nx_exception_stack[0x2000];
    u64 __nx_exception_stack_size = sizeof(__nx_exception_stack);
    void __libnx_exception_handler(ThreadExceptionDump* ctx);

    // abort() (lo llama std::terminate, p. ej. con una excepción sin capturar,
    // y los av_assert de ffmpeg) pasa por aquí: -Wl,--wrap=abort.
    void __wrap_abort(void);
}

extern const std::size_t g_heap_size = kInnerHeapSize;

namespace {
    // Escribe el informe con el sistema de archivos a pelo (sin newlib: el
    // hilo que ha fallado podría tener cogido algún cerrojo de stdio).
    void WriteCrashReport(const char* text, std::size_t size) {
        FsFileSystem* sd = fsdevGetDeviceFileSystem("sdmc");
        if (!sd) return;
        static const char kPath[] = "/config/wyldtube/crash_mini.txt";
        fsFsDeleteFile(sd, kPath);
        if (R_FAILED(fsFsCreateFile(sd, kPath, 0, 0))) return;
        FsFile file;
        if (R_FAILED(fsFsOpenFile(sd, kPath, FsOpenMode_Write | FsOpenMode_Append, &file))) return;
        fsFileWrite(&file, 0, text, size, FsWriteOption_Flush);
        fsFileClose(&file);
    }
}

volatile bool g_low_memory = false;

namespace {
    // abort() o excepción sin capturar: informe con la cadena de llamadas y
    // cierre inmediato. Sin pasar por exit(): __appExit quitaría los sockets
    // con los otros hilos aún en marcha, y uno de ellos fallaría después.
    [[noreturn]] void FatalReport(const char* what, const char* detail) {
        static char text[2048];
        int n = std::snprintf(text, sizeof(text),
                              "WyldTube Mini: %s%s%s (se cerró el Mini, no la consola)\n"
                              "base: __libnx_exception_handler en %016lx\nhilo: %p\n",
                              what, detail ? ": " : "", detail ? detail : "",
                              reinterpret_cast<u64>(&__libnx_exception_handler),
                              static_cast<void*>(threadGetSelf()));
        u64 fp = reinterpret_cast<u64>(__builtin_frame_address(0));
        const u64 start = fp;
        for (int i = 0; i < 24 && n > 0 && n < static_cast<int>(sizeof(text)) - 40; ++i) {
            if (fp < start || fp >= start + 0x40000 || (fp & 7)) break;
            const u64* frame = reinterpret_cast<const u64*>(fp);
            n += std::snprintf(text + n, sizeof(text) - n, "vuelta[%d]=%016lx\n", i, frame[1]);
            fp = frame[0];
        }
        if (n > 0) {
            WriteCrashReport(text, std::min<std::size_t>(static_cast<std::size_t>(n), sizeof(text) - 1));
        }
        svcExitProcess();
        __builtin_unreachable();
    }

    // Reserva de emergencia: si un new no encuentra memoria, se suelta (y
    // el siguiente vídeo irá a 240p) en vez de cerrar el Mini. Una sola vez:
    // si vuelve a faltar, bad_alloc y el informe de OnTerminate.
    constexpr std::size_t kEmergencyReserve = 1024 * 1024;
    void* g_reserve = nullptr;

    void OnOutOfMemory() {
        std::set_new_handler(nullptr);
        if (g_reserve) {
            std::free(g_reserve);
            g_reserve = nullptr;
            g_hls_allow_360 = false;
            g_low_memory = true;  // sin Log aquí: este hilo podría tener su cerrojo
        }
    }

    void OnTerminate() {
        const std::type_info* type = abi::__cxa_current_exception_type();
        FatalReport("excepción sin capturar", type ? type->name() : "(ninguna)");
    }
}

void __wrap_abort(void) {
    FatalReport("abort()", nullptr);
}

void __libnx_exception_handler(ThreadExceptionDump* ctx) {
    static char text[4096];
    int n = std::snprintf(text, sizeof(text),
                          "WyldTube Mini: fallo 0x%x (se cerró el Mini, no la consola)\n"
                          "pc=%016lx lr=%016lx sp=%016lx fp=%016lx far=%016lx esr=%08x\n"
                          "base: __libnx_exception_handler en %016lx\n",
                          ctx->error_desc, ctx->pc.x, ctx->lr.x, ctx->sp.x, ctx->fp.x, ctx->far.x,
                          ctx->esr, reinterpret_cast<u64>(&__libnx_exception_handler));
    for (int i = 0; i < 29 && n > 0 && n < static_cast<int>(sizeof(text)) - 32; ++i) {
        n += std::snprintf(text + n, sizeof(text) - n, "x%d=%016lx%s", i, ctx->cpu_gprs[i].x,
                           i % 3 == 2 ? "\n" : " ");
    }
    // Las direcciones de vuelta de la pila (cadena de fp), con cuidado de no
    // salirse de la pila del hilo.
    u64 fp = ctx->fp.x;
    const u64 sp = ctx->sp.x;
    for (int i = 0; i < 16 && n > 0 && n < static_cast<int>(sizeof(text)) - 40; ++i) {
        if (fp < sp || fp >= sp + 0x40000 || (fp & 7)) break;
        const u64* frame = reinterpret_cast<const u64*>(fp);
        n += std::snprintf(text + n, sizeof(text) - n, "\nvuelta[%d]=%016lx", i, frame[1]);
        fp = frame[0];
    }
    // Qué hay en el heap donde apuntan los registros (p. ej. el «handle» de
    // un archivo o socket estropeado) y qué dispositivos de newlib hay.
    const u64 heap_lo = reinterpret_cast<u64>(nx_inner_heap);
    const u64 heap_hi = heap_lo + kInnerHeapSize - 16;
    for (int i = 0; i < 29 && n > 0 && n < static_cast<int>(sizeof(text)) - 80; ++i) {
        const u64 value = ctx->cpu_gprs[i].x;
        if (value < heap_lo || value > heap_hi || (value & 7)) continue;
        const u64* words = reinterpret_cast<const u64*>(value);
        n += std::snprintf(text + n, sizeof(text) - n, "\n*x%d=%016lx %016lx", i, words[0], words[1]);
    }
    n += n > 0 ? std::snprintf(text + n, sizeof(text) - n, "\ndispositivos:") : 0;
    for (int i = 0; i < STD_MAX && n > 0 && n < static_cast<int>(sizeof(text)) - 40; ++i) {
        const devoptab_t* device = devoptab_list[i];
        if (!device) continue;
        n += std::snprintf(text + n, sizeof(text) - n, " %d=%.8s", i,
                           device->name ? device->name : "?");
    }
    if (n > 0) {
        n = std::min(n, static_cast<int>(sizeof(text)) - 2);
        text[n++] = '\n';
        text[sizeof(text) - 2] = '\n';
        WriteCrashReport(text, std::min<std::size_t>(static_cast<std::size_t>(n), sizeof(text) - 1));
    }
    svcExitProcess();
}

void __libnx_initheap(void) {
    fake_heap_start = nx_inner_heap;
    fake_heap_end = nx_inner_heap + kInnerHeapSize;
}

void __appInit(void) {
    Result rc = smInitialize();
    if (R_FAILED(rc)) {
        diagAbortWithResult(MAKERESULT(Module_Libnx, LibnxError_InitFail_SM));
    }
    if (R_SUCCEEDED(setsysInitialize())) {
        SetSysFirmwareVersion firmware;
        if (R_SUCCEEDED(setsysGetFirmwareVersion(&firmware))) {
            hosversionSet(MAKEHOSVERSION(firmware.major, firmware.minor, firmware.micro));
        }
        setsysExit();
    }
    rc = fsInitialize();
    if (R_FAILED(rc)) {
        diagAbortWithResult(MAKERESULT(Module_Libnx, LibnxError_InitFail_FS));
    }
    fsdevMountSdmc();
    if (R_SUCCEEDED(timeInitialize())) {
        __libnx_init_time();
    }

    static const SocketInitConfig kSocketConfig = {
        // 48 KB por conexión y sitio para 4 a la vez (antes 80 KB y 2): con
        // 2, el audio HLS se quedaba sin conexión («Couldn't connect»).
        .tcp_tx_buf_size = 0x4000,
        .tcp_rx_buf_size = 0x8000,
        .tcp_tx_buf_max_size = 0,
        .tcp_rx_buf_max_size = 0,
        .udp_tx_buf_size = 0x2400,
        .udp_rx_buf_size = 0xA500,
        .sb_efficiency = 4,
        .num_bsd_sessions = 4,  // audio, vídeo y peticiones a la vez
        .bsd_service_type = BsdServiceType_Auto,
    };
    socketInitialize(&kSocketConfig);
}

void __appExit(void) {
    socketExit();
    timeExit();
    fsdevUnmountAll();
    fsExit();
    smExit();
}

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;
    std::set_terminate(&OnTerminate);
    g_reserve = std::malloc(kEmergencyReserve);
    std::set_new_handler(&OnOutOfMemory);
    mkdir("sdmc:/config", 0777);
    mkdir(WYLDTUBE_DIR, 0777);
    LogInit();

    // Si no hay red al arrancar, curl reintentará en cada orden: no hace falta
    // esperar aquí.
    static Player player;
    if (!player.Init()) {
        Log("no se pudo iniciar; el Mini se cierra");
        player.Exit();
        return 0;
    }
    player.Run();
    player.Exit();
    return 0;
}
