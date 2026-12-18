#include "app_control.hpp"

#include "util.hpp"

#include <switch.h>

namespace {
    // YouTube (aplicación normal y su variante).
    constexpr u64 kYouTubeProgramIds[] = {0x01003A400C3DA000ULL, 0x05003A400C3DA000ULL};

    bool IsYouTube(u64 program_id) {
        for (const u64 id : kYouTubeProgramIds) {
            if (program_id == id) {
                return true;
            }
        }
        return false;
    }
}

bool CloseYouTubeIfRunning() {
    u64 pid = 0;
    Result rc = pmdmntInitialize();
    if (R_FAILED(rc)) {
        Log("cerrar YouTube: pm:dmnt no disponible (0x%x)", rc);
        return false;
    }
    rc = pmdmntGetApplicationProcessId(&pid);
    pmdmntExit();
    if (R_FAILED(rc) || pid == 0) {
        Log("cerrar YouTube: no hay ninguna aplicación abierta");
        return false;
    }

    u64 program_id = 0;
    rc = pminfoInitialize();
    if (R_SUCCEEDED(rc)) {
        rc = pminfoGetProgramId(&program_id, pid);
        pminfoExit();
    }
    if (R_FAILED(rc)) {
        Log("cerrar YouTube: no se sabe qué aplicación está abierta (0x%x)", rc);
        return false;
    }
    if (!IsYouTube(program_id)) {
        Log("cerrar YouTube: la aplicación abierta es %016llx, no YouTube; no se cierra",
            static_cast<unsigned long long>(program_id));
        return false;
    }

    // Vía normal: NS avisa al sistema, como al cerrar desde el menú HOME.
    rc = nsdevInitialize();
    if (R_SUCCEEDED(rc)) {
        rc = nsdevTerminateApplication();
        nsdevExit();
        if (R_SUCCEEDED(rc)) {
            Log("YouTube cerrado (ns)");
            return true;
        }
    }
    Log("cerrar YouTube: ns:dev falló (0x%x); se prueba con pm", rc);

    rc = pmshellInitialize();
    if (R_SUCCEEDED(rc)) {
        rc = pmshellTerminateProcess(pid);
        pmshellExit();
        if (R_SUCCEEDED(rc)) {
            Log("YouTube cerrado (pm)");
            return true;
        }
    }
    Log("cerrar YouTube: no se pudo (0x%x)", rc);
    return false;
}
