#include "YouTube.hpp"
#include "WyldTube.hpp"

#include "nxtube_ota_bootstrap_js.h"
#include "tizentube_js.h"

#include <cstddef>
#include <cstring>

#ifndef NXTUBE_DIAGNOSTIC_OVERLAY
#define NXTUBE_DIAGNOSTIC_OVERLAY 0
#endif

namespace TitleSpecific::YouTube {
    namespace {
        using EvaluateEmbeddedScriptFn = void (*)(void*, const unsigned char*, unsigned long, const char*);

        struct CobaltStringPiece {
            const char* data;
            std::size_t length;
        };

        using ModernGurlSchemeIsFn = bool (*)(const void*, CobaltStringPiece);
        using GurlHostNoBracketsPieceFn = CobaltStringPiece (*)(const void*);
        using LegacyGurlSchemeIsFn = bool (*)(const void*, const char*);
        using GurlSpecFn = const void* (*)(const void*);
        using LegacyStringPieceConstructorFn = void (*)(CobaltStringPiece*,
                                                        const void*);

        constexpr int kCspResourceImage = 1;
        constexpr int kCspResourceXhr = 6;

        constexpr const char* kV8EvaluateEmbeddedScriptSymbol =
            "_ZN6cobalt6script3v8c20V8cGlobalEnvironment22EvaluateEmbeddedScriptEPKhmPKc";
        constexpr const char* kV8CreateWindowGlobalSymbol =
            "_ZN6cobalt6script3v8c20V8cGlobalEnvironment18CreateGlobalObjectINS_3dom6WindowEEEvRK13scoped_refptrIT_EPNS0_19EnvironmentSettingsE";
        constexpr const char* kMozjsEvaluateEmbeddedScriptSymbol =
            "_ZN6cobalt6script5mozjs22MozjsGlobalEnvironment22EvaluateEmbeddedScriptEPKhmPKc";
        constexpr const char* kMozjsCreateWindowGlobalSymbol =
            "_ZN6cobalt6script5mozjs22MozjsGlobalEnvironment18CreateGlobalObjectINS_3dom6WindowEEEvRK13scoped_refptrIT_EPNS0_19EnvironmentSettingsE";
        constexpr const char* kCspCanLoadSymbol =
            "_ZNK6cobalt3dom17CspDelegateSecure7CanLoadENS0_11CspDelegate12ResourceTypeERK4GURLb";
        constexpr const char* kModernGurlSchemeIsSymbol =
            "_ZNK4GURL8SchemeIsEN4base16BasicStringPieceINSt3__112basic_stringIcNS2_11char_traitsIcEENS2_9allocatorIcEEEEEE";
        constexpr const char* kGurlHostNoBracketsPieceSymbol =
            "_ZNK4GURL19HostNoBracketsPieceEv";
        constexpr const char* kLegacyGurlSchemeIsSymbol =
            "_ZNK4GURL8SchemeIsEPKc";
        constexpr const char* kGurlSpecSymbol =
            "_ZNK4GURL4specEv";
        constexpr const char* kLegacyStringPieceConstructorSymbol =
            "_ZN4base8internal17StringPieceDetailINSt3__112basic_stringIcNS2_11char_traitsIcEENS2_9allocatorIcEEEEEC1ERKS8_";

        EvaluateEmbeddedScriptFn g_evaluate_embedded_script = nullptr;
        ModernGurlSchemeIsFn g_modern_gurl_scheme_is = nullptr;
        GurlHostNoBracketsPieceFn g_gurl_host_no_brackets_piece = nullptr;
        LegacyGurlSchemeIsFn g_legacy_gurl_scheme_is = nullptr;
        GurlSpecFn g_gurl_spec = nullptr;
        LegacyStringPieceConstructorFn g_legacy_string_piece_constructor =
            nullptr;

#if NXTUBE_DIAGNOSTIC_OVERLAY
        constexpr char kEnableDiagnosticOverlayScript[] =
            "window.__nxtubeDiagnosticOverlayEnabled=true;";
#endif

        template<std::size_t Size>
        bool StringPieceEquals(CobaltStringPiece piece,
                               const char (&expected)[Size]) {
            constexpr std::size_t expected_length = Size - 1;
            return piece.data && piece.length == expected_length &&
                std::memcmp(piece.data, expected, expected_length) == 0;
        }

        bool ExtractHostFromHttpsSpec(CobaltStringPiece spec,
                                      CobaltStringPiece* host) {
            constexpr char prefix[] = "https://";
            constexpr std::size_t prefix_length = sizeof(prefix) - 1;

            if (!spec.data || spec.length <= prefix_length ||
                std::memcmp(spec.data, prefix, prefix_length) != 0) {
                return false;
            }

            std::size_t authority_end = prefix_length;
            while (authority_end < spec.length &&
                   spec.data[authority_end] != '/' &&
                   spec.data[authority_end] != '?' &&
                   spec.data[authority_end] != '#') {
                ++authority_end;
            }

            std::size_t host_start = prefix_length;
            for (std::size_t i = host_start; i < authority_end; ++i) {
                if (spec.data[i] == '@') {
                    host_start = i + 1;
                }
            }

            if (host_start >= authority_end || spec.data[host_start] == '[') {
                return false;
            }

            std::size_t host_end = host_start;
            while (host_end < authority_end && spec.data[host_end] != ':') {
                ++host_end;
            }
            if (host_end == host_start) {
                return false;
            }

            *host = {spec.data + host_start, host_end - host_start};
            return true;
        }

        bool GetHttpsHost(const void* url, CobaltStringPiece* host) {
            if (g_modern_gurl_scheme_is &&
                g_gurl_host_no_brackets_piece) {
                if (!g_modern_gurl_scheme_is(url, {"https", 5})) {
                    return false;
                }
                *host = g_gurl_host_no_brackets_piece(url);
                return host->data != nullptr;
            }

            if (!g_legacy_gurl_scheme_is || !g_gurl_spec ||
                !g_legacy_string_piece_constructor ||
                !g_legacy_gurl_scheme_is(url, "https")) {
                return false;
            }

            const void* spec_string = g_gurl_spec(url);
            if (!spec_string) {
                return false;
            }

            CobaltStringPiece spec{};
            g_legacy_string_piece_constructor(&spec, spec_string);
            return ExtractHostFromHttpsSpec(spec, host);
        }

        bool IsAllowedNetworkRequest(int resource_type, const void* url,
                                     CobaltStringPiece* allowed_host) {
            CobaltStringPiece host{};
            if (!GetHttpsHost(url, &host)) {
                return false;
            }

            bool allowed = false;

            if (resource_type == kCspResourceXhr) {
                allowed =
                    StringPieceEquals(host, "sponsor.ajay.app") ||
                    StringPieceEquals(host, "registry.npmjs.org") ||
                    StringPieceEquals(host, "unpkg.com") ||
                    StringPieceEquals(host, "api.github.com");
            } else if (resource_type == kCspResourceImage) {
                allowed = StringPieceEquals(host, "dearrow-thumb.ajay.app");
            }

            if (allowed && allowed_host) {
                *allowed_host = host;
            }
            return allowed;
        }

        void Evaluate(void* global_environment, const unsigned char* script,
                      unsigned long script_size, const char* filename) {
            if (g_evaluate_embedded_script) {
                g_evaluate_embedded_script(global_environment, script, script_size, filename);
            }
        }
    }

    HOOK_DEFINE_TRAMPOLINE(CspCanLoad) {
        static bool Callback(void* delegate, int resource_type, const void* url,
                             bool did_redirect) {
            // Órdenes de wyldtube.js: se atienden y se bloquean (no salen a
            // la red ni generan informes CSP). Se aceptan con cualquier tipo
            // de recurso: wyldtube.js las manda por XHR y como imagen, por si
            // en esta versión de Cobalt uno de los dos no pasa por aquí.
            CobaltStringPiece control_host{};
            if (GetHttpsHost(url, &control_host) &&
                WyldTube::HandleControlHost(control_host.data,
                                            control_host.length, resource_type)) {
                return false;
            }

            CobaltStringPiece allowed_host{};
            if (IsAllowedNetworkRequest(resource_type, url, &allowed_host)) {
                Logging.Log(EXL_LOG_PREFIX "CSP allowed https://%.*s\n",
                            static_cast<int>(allowed_host.length),
                            allowed_host.data);
                return true;
            }

            return Orig(delegate, resource_type, url, did_redirect);
        }
    };

    HOOK_DEFINE_TRAMPOLINE(CreateWindowGlobal) {
        static void Callback(void* global_environment, const void* window,
                             void* environment_settings) {
            Orig(global_environment, window, environment_settings);

#if NXTUBE_DIAGNOSTIC_OVERLAY
            Evaluate(
                global_environment,
                reinterpret_cast<const unsigned char*>(
                    kEnableDiagnosticOverlayScript),
                sizeof(kEnableDiagnosticOverlayScript) - 1,
                "nxtube_enable_diagnostic_overlay.js");
#endif

            // The OTA bootstrap gets first chance to run a validated npm
            // bundle cached in localStorage. The complete embedded bundle is
            // then installed as the first-launch/offline/runtime fallback.
            Evaluate(global_environment, nxtube_ota_bootstrap_js,
                     nxtube_ota_bootstrap_js_size,
                     "nxtube_ota_bootstrap.js");
            Evaluate(global_environment, tizentube_js, tizentube_js_size,
                     "tizentube.js");

            // WyldTube va después de TizenTube y no depende de él, así que
            // sobrevive a las actualizaciones OTA de TizenTube.
            WyldTube::OnWindowCreated(global_environment);
        }
    };

    void StartupCallback() {
    }

    void InstallHooks() {
        uintptr_t evaluate_embedded_script = 0;
        const char* create_window_global_symbol = nullptr;
        uintptr_t modern_gurl_scheme_is = 0;
        uintptr_t gurl_host_no_brackets_piece = 0;
        uintptr_t legacy_gurl_scheme_is = 0;
        uintptr_t gurl_spec = 0;
        uintptr_t legacy_string_piece_constructor = 0;
        nn::ro::LookupSymbol(&evaluate_embedded_script,
                             kV8EvaluateEmbeddedScriptSymbol);
        if (evaluate_embedded_script) {
            create_window_global_symbol = kV8CreateWindowGlobalSymbol;
        } else {
            nn::ro::LookupSymbol(&evaluate_embedded_script,
                                 kMozjsEvaluateEmbeddedScriptSymbol);
            if (evaluate_embedded_script) {
                create_window_global_symbol = kMozjsCreateWindowGlobalSymbol;
            }
        }
        if (!evaluate_embedded_script) {
            return;
        }

        g_evaluate_embedded_script =
            reinterpret_cast<EvaluateEmbeddedScriptFn>(evaluate_embedded_script);
        WyldTube::Install(g_evaluate_embedded_script);

        if (!CreateWindowGlobal::InstallAtSymbol(create_window_global_symbol)) {
            g_evaluate_embedded_script = nullptr;
            return;
        }

        nn::ro::LookupSymbol(&modern_gurl_scheme_is,
                             kModernGurlSchemeIsSymbol);
        nn::ro::LookupSymbol(&gurl_host_no_brackets_piece,
                             kGurlHostNoBracketsPieceSymbol);
        if (modern_gurl_scheme_is && gurl_host_no_brackets_piece) {
            g_modern_gurl_scheme_is =
                reinterpret_cast<ModernGurlSchemeIsFn>(
                    modern_gurl_scheme_is);
            g_gurl_host_no_brackets_piece =
                reinterpret_cast<GurlHostNoBracketsPieceFn>(
                    gurl_host_no_brackets_piece);
        } else {
            nn::ro::LookupSymbol(&legacy_gurl_scheme_is,
                                 kLegacyGurlSchemeIsSymbol);
            nn::ro::LookupSymbol(&gurl_spec, kGurlSpecSymbol);
            nn::ro::LookupSymbol(&legacy_string_piece_constructor,
                                 kLegacyStringPieceConstructorSymbol);
            if (!legacy_gurl_scheme_is || !gurl_spec ||
                !legacy_string_piece_constructor) {
                Logging.Log(EXL_LOG_PREFIX "CSP URL helpers unavailable\n");
                return;
            }

            g_legacy_gurl_scheme_is =
                reinterpret_cast<LegacyGurlSchemeIsFn>(
                    legacy_gurl_scheme_is);
            g_gurl_spec = reinterpret_cast<GurlSpecFn>(gurl_spec);
            g_legacy_string_piece_constructor =
                reinterpret_cast<LegacyStringPieceConstructorFn>(
                    legacy_string_piece_constructor);
        }

        if (!CspCanLoad::InstallAtSymbol(kCspCanLoadSymbol)) {
            Logging.Log(EXL_LOG_PREFIX "CSP allowlist hook unavailable\n");
        }
    }
}
