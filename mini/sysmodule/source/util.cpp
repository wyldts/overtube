#include "util.hpp"

#include "wyldtube_mini.hpp"

#include <switch.h>

#include <cstdarg>
#include <cstdio>
#include <sys/stat.h>
#include <unistd.h>

namespace {
    constexpr long kMaxLogSize = 128 * 1024;
    bool g_log_ready = false;
    Mutex g_log_mutex;
}

// El archivo se abre y se cierra en cada línea: la Switch no deja abrir un
// archivo que otro proceso tiene abierto para escribir, y el overlay (o un FTP)
// no podría leer el registro mientras el Mini sigue en marcha.
void LogInit() {
    mutexInit(&g_log_mutex);
    // El registro de la vez anterior se guarda: si el Mini se cayó, sus
    // últimas líneas dicen qué estaba haciendo.
    std::remove(WYLDTUBE_DIR "/log_anterior.txt");
    std::rename(WYLDTUBE_LOG_PATH, WYLDTUBE_DIR "/log_anterior.txt");
    FILE* file = std::fopen(WYLDTUBE_LOG_PATH, "w");
    if (file) {
        std::fclose(file);
        g_log_ready = true;
    }
    Log("OverTube Mini %s arrancado", WYLDTUBE_MINI_VERSION);
}

void Log(const char* format, ...) {
    if (!g_log_ready) {
        return;
    }
    mutexLock(&g_log_mutex);
    FILE* file = std::fopen(WYLDTUBE_LOG_PATH, "a");
    if (file) {
        std::fseek(file, 0, SEEK_END);
        if (std::ftell(file) > kMaxLogSize) {
            std::fclose(file);
            file = std::fopen(WYLDTUBE_LOG_PATH, "w");
        }
    }
    if (file) {
        const int64_t ms = NowMs();
        std::fprintf(file, "[%lld.%03lld] ", static_cast<long long>(ms / 1000),
                     static_cast<long long>(ms % 1000));
        va_list args;
        va_start(args, format);
        std::vfprintf(file, format, args);
        va_end(args);
        std::fputc('\n', file);
        std::fclose(file);
    }
    mutexUnlock(&g_log_mutex);
}

bool ReadWholeFile(const char* path, std::string& out, std::size_t max_size) {
    out.clear();
    FILE* file = std::fopen(path, "rb");
    if (!file) {
        return false;
    }
    char chunk[1024];
    std::size_t read;
    while ((read = std::fread(chunk, 1, sizeof(chunk), file)) > 0) {
        if (out.size() + read > max_size) {
            std::fclose(file);
            return false;
        }
        out.append(chunk, read);
    }
    std::fclose(file);
    return true;
}

namespace {
    bool ReplaceWithTemporary(const char* path, const std::string& temporary);
}

bool WriteWholeFile(const char* path, const void* data, std::size_t size) {
    std::string temporary = std::string(path) + ".tmp";
    FILE* file = std::fopen(temporary.c_str(), "wb");
    if (!file) {
        return false;
    }
    const bool ok = std::fwrite(data, 1, size, file) == size;
    std::fclose(file);
    if (!ok) {
        std::remove(temporary.c_str());
        return false;
    }
    return ReplaceWithTemporary(path, temporary);
}

bool WriteZeroFile(const char* path, std::size_t size) {
    static const char kZeros[4096] = {};
    std::string temporary = std::string(path) + ".tmp";
    FILE* file = std::fopen(temporary.c_str(), "wb");
    if (!file) {
        return false;
    }
    bool ok = true;
    for (std::size_t done = 0; ok && done < size;) {
        const std::size_t chunk = size - done < sizeof(kZeros) ? size - done : sizeof(kZeros);
        ok = std::fwrite(kZeros, 1, chunk, file) == chunk;
        done += chunk;
    }
    std::fclose(file);
    if (!ok) {
        std::remove(temporary.c_str());
        return false;
    }
    return ReplaceWithTemporary(path, temporary);
}

namespace {
bool ReplaceWithTemporary(const char* path, const std::string& temporary) {
    // Si otro proceso (overlay, YouTube) tiene el archivo abierto justo ahora,
    // no se puede borrar: se reintenta unos milisegundos.
    for (int attempt = 0; attempt < 5; ++attempt) {
        std::remove(path);
        if (std::rename(temporary.c_str(), path) == 0) {
            return true;
        }
        svcSleepThread(3'000'000ULL);
    }
    std::remove(temporary.c_str());
    return false;
}
}  // namespace

bool FileExists(const char* path) {
    struct stat info;
    return stat(path, &info) == 0;
}

int64_t NowMs() {
    return static_cast<int64_t>(armTicksToNs(armGetSystemTick()) / 1000000ULL);
}
