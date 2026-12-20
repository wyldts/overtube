#include "account.hpp"

#include "cJSON.h"
#include "util.hpp"
#include "wyldtube_mini.hpp"

#include <switch.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace account {
namespace {
    // Cliente OAuth público de la app de YouTube para teles (el que usan
    // también SmartTube y otros clientes de TV).
    constexpr char kClientId[] =
        "861556708454-d6dlm3lh05idd8npek18k6be8ba3oc68.apps.googleusercontent.com";
    constexpr char kClientSecret[] = "SboVhoG9s0rNafixCSGGKXAT";
    constexpr char kScope[] =
        "http://gdata.youtube.com https://www.googleapis.com/auth/youtube-paid-content";
    constexpr char kDeviceCodeUrl[] = "https://www.youtube.com/o/oauth2/device/code";
    constexpr char kTokenUrl[] = "https://www.youtube.com/o/oauth2/token";
    constexpr char kRevokeUrl[] = "https://oauth2.googleapis.com/revoke";
    constexpr char kUserAgent[] = "Mozilla/5.0 (ChromiumStylePlatform) Cobalt/Version";
    constexpr std::size_t kMaxResponse = 64 * 1024;

    // Clave de acceso en memoria (dura una hora; se renueva con la de
    // cuenta.txt). La usan el hilo de las listas y el del inicio de sesión.
    Mutex g_mutex = {};
    std::string g_access_token;
    int64_t g_access_until_ms = 0;

    void SetAccess(const std::string& token, int lifetime_s) {
        mutexLock(&g_mutex);
        g_access_token = token;
        g_access_until_ms = token.empty() ? 0 : NowMs() + (lifetime_s - 120) * 1000LL;
        mutexUnlock(&g_mutex);
    }

    // Hilo del inicio de sesión.
    constexpr std::size_t kLoginStack = 0x8000;
    constexpr int kLoginPriority = 0x2F;
    Thread g_login_thread;
    bool g_login_started = false;
    volatile bool g_login_cancel = false;
    volatile bool g_login_running = false;  // el hilo aún espera el código
    // El código que se está esperando (para volver a enseñarlo sin pedir otro).
    std::string g_shown_code;
    std::string g_shown_url;
    volatile int64_t g_code_deadline_ms = 0;

    std::string UrlEncode(const std::string& text) {
        static const char kHex[] = "0123456789ABCDEF";
        std::string out;
        for (unsigned char c : text) {
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                c == '-' || c == '_' || c == '.' || c == '~') {
                out += static_cast<char>(c);
            } else {
                out += '%';
                out += kHex[c >> 4];
                out += kHex[c & 15];
            }
        }
        return out;
    }

    // POST de formulario; devuelve la respuesta JSON (también en errores HTTP:
    // Google explica el motivo en el cuerpo). nullptr si no hay respuesta.
    cJSON* PostForm(Http& http, const char* url, const std::string& form, std::string& error) {
        Http::Response response;
        http.Request(url, {"Content-Type: application/x-www-form-urlencoded",
                           std::string("User-Agent: ") + kUserAgent},
                     &form, nullptr, kMaxResponse, response);
        cJSON* root = response.body.empty() ? nullptr : cJSON_Parse(response.body.c_str());
        if (!root) {
            error = response.error.empty() ? "respuesta ilegible de YouTube" :
                                             "sin conexión con YouTube (" + response.error + ")";
        }
        return root;
    }

    std::string StringOf(const cJSON* object, const char* key) {
        const cJSON* item = cJSON_GetObjectItemCaseSensitive(object, key);
        return cJSON_IsString(item) && item->valuestring ? item->valuestring : "";
    }

    int IntOf(const cJSON* object, const char* key, int fallback) {
        const cJSON* item = cJSON_GetObjectItemCaseSensitive(object, key);
        return cJSON_IsNumber(item) ? item->valueint : fallback;
    }

    void WriteLogin(const char* state, const std::string& code, const std::string& url,
                    int expires_s, const std::string& error) {
        char text[512];
        std::snprintf(text, sizeof(text), "state=%s\ncode=%s\nurl=%s\nexpires=%d\nerror=%s\n",
                      state, code.c_str(), url.c_str(), expires_s, error.c_str());
        WriteWholeFile(WYLDTUBE_LOGIN_PATH, text, std::strlen(text));
    }

    std::string ReadRefreshToken() {
        std::string text;
        if (!ReadWholeFile(WYLDTUBE_ACCOUNT_PATH, text, 4096)) {
            return std::string();
        }
        const char kKey[] = "refresh_token=";
        const std::size_t at = text.find(kKey);
        if (at == std::string::npos) {
            return std::string();
        }
        std::size_t end = text.find_first_of("\r\n", at);
        if (end == std::string::npos) end = text.size();
        return text.substr(at + sizeof(kKey) - 1, end - at - (sizeof(kKey) - 1));
    }

    void Forget() {
        SetAccess(std::string(), 0);
        std::remove(WYLDTUBE_ACCOUNT_PATH);
    }

    void Login(Http& http, const std::function<bool()>& cancelled);

    void LoginEntry(void*) {
        Http http;
        http.SetReuse(false);
        if (http.Init()) {
            Login(http, [] { return g_login_cancel; });
        } else {
            WriteLogin("error", "", "", 0, "No se pudo abrir la conexión");
        }
        http.Exit();
        g_code_deadline_ms = 0;
        g_login_running = false;
    }

    void JoinLogin() {
        if (g_login_started) {
            g_login_cancel = true;
            threadWaitForExit(&g_login_thread);
            threadClose(&g_login_thread);
            g_login_started = false;
        }
        g_login_cancel = false;
    }
}

bool SignedIn() {
    return !ReadRefreshToken().empty();
}

namespace {
void Login(Http& http, const std::function<bool()>& cancelled) {
    std::string error;
    char device_id[40];
    std::snprintf(device_id, sizeof(device_id), "%08x-%04x-4%03x-a%03x-%012llx",
                  static_cast<unsigned>(armGetSystemTick()), static_cast<unsigned>(rand() & 0xFFFF),
                  static_cast<unsigned>(rand() & 0xFFF), static_cast<unsigned>(rand() & 0xFFF),
                  static_cast<unsigned long long>(armGetSystemTick() * 2654435761ULL) & 0xFFFFFFFFFFFFULL);
    const std::string form = std::string("client_id=") + UrlEncode(kClientId) +
        "&scope=" + UrlEncode(kScope) + "&device_id=" + device_id + "&device_model=ytlr%3A%3A";
    WriteLogin("loading", "", "", 0, "");
    cJSON* root = PostForm(http, kDeviceCodeUrl, form, error);
    const std::string device_code = StringOf(root, "device_code");
    const std::string user_code = StringOf(root, "user_code");
    int interval_s = IntOf(root, "interval", 5);
    const int expires_s = IntOf(root, "expires_in", 1800);
    if (root && (device_code.empty() || user_code.empty())) {
        error = "YouTube no dio un código (" + StringOf(root, "error") + ")";
    }
    cJSON_Delete(root);
    if (device_code.empty() || user_code.empty()) {
        Log("cuenta: %s", error.c_str());
        WriteLogin("error", "", "", 0, error);
        return;
    }
    // youtube.com/activate es la página que conoce la gente (la de Google,
    // google.com/device, vale igual).
    const std::string url = "youtube.com/activate";
    Log("cuenta: código pedido; esperando a que se escriba en %s", url.c_str());
    const int64_t deadline = NowMs() + static_cast<int64_t>(expires_s) * 1000;
    // Se sigue esperando aunque se salga de la pantalla del código: si se
    // escribe más tarde, la sesión se guarda igual.
    g_shown_code = user_code;
    g_shown_url = url;
    g_code_deadline_ms = deadline;
    WriteLogin("code", user_code, url, expires_s, "");

    const std::string poll = std::string("client_id=") + UrlEncode(kClientId) +
        "&client_secret=" + UrlEncode(kClientSecret) + "&code=" + UrlEncode(device_code) +
        "&grant_type=" + UrlEncode("http://oauth.net/grant_type/device/1.0");
    for (;;) {
        // Esperar el intervalo que pide Google, atento a una cancelación.
        for (int waited = 0; waited < interval_s * 5; ++waited) {
            if (cancelled()) {
                Log("cuenta: inicio de sesión cancelado");
                WriteLogin("none", "", "", 0, "");
                return;
            }
            svcSleepThread(200'000'000ULL);
        }
        if (NowMs() > deadline) {
            WriteLogin("error", "", "", 0, "El código caducó; vuelve a pedir otro");
            return;
        }
        cJSON* answer = PostForm(http, kTokenUrl, poll, error);
        if (!answer) {
            continue;  // red: se vuelve a probar en el siguiente intervalo
        }
        const std::string refresh = StringOf(answer, "refresh_token");
        const std::string access = StringOf(answer, "access_token");
        const std::string reason = StringOf(answer, "error");
        const int lifetime_s = IntOf(answer, "expires_in", 3600);
        cJSON_Delete(answer);
        if (!refresh.empty()) {
            const std::string text = "refresh_token=" + refresh + "\n";
            if (!WriteWholeFile(WYLDTUBE_ACCOUNT_PATH, text.data(), text.size())) {
                WriteLogin("error", "", "", 0, "No se pudo guardar la sesión en la SD");
                return;
            }
            SetAccess(access, lifetime_s);
            Log("cuenta: sesión iniciada");
            WriteLogin("ok", "", "", 0, "");
            return;
        }
        if (reason == "authorization_pending") {
            continue;
        }
        if (reason == "slow_down") {
            interval_s += 5;
            continue;
        }
        const std::string message = reason == "access_denied" ? "Se rechazó el inicio de sesión" :
                                    reason == "expired_token" ? "El código caducó; vuelve a pedir otro" :
                                    "YouTube no aceptó el inicio de sesión (" + reason + ")";
        Log("cuenta: %s", message.c_str());
        WriteLogin("error", "", "", 0, message);
        return;
    }
}

}  // namespace

void StartLogin() {
    // Ya se está esperando un código con tiempo de sobra: el mismo (si se
    // pidiera otro, el que la persona ya escribió dejaría de valer).
    const int64_t left_ms = g_code_deadline_ms - NowMs();
    if (g_login_started && g_login_running && g_code_deadline_ms != 0 && left_ms > 120 * 1000) {
        Log("cuenta: se vuelve a enseñar el código que se espera");
        WriteLogin("code", g_shown_code, g_shown_url, static_cast<int>(left_ms / 1000), "");
        return;
    }
    JoinLogin();  // otro inicio en marcha: se cancela y se empieza de nuevo
    g_login_running = true;
    Result rc = threadCreate(&g_login_thread, &LoginEntry, nullptr, nullptr, kLoginStack,
                             kLoginPriority, -2);
    if (R_FAILED(rc) || R_FAILED(threadStart(&g_login_thread))) {
        if (R_SUCCEEDED(rc)) threadClose(&g_login_thread);
        g_login_running = false;
        Log("cuenta: no se pudo crear el hilo: 0x%x", rc);
        WriteLogin("error", "", "", 0, "No se pudo empezar el inicio de sesión");
        return;
    }
    g_login_started = true;
}

void CancelLogin() {
    JoinLogin();
}

void Shutdown() {
    JoinLogin();
}

void Logout(Http& http) {
    const std::string refresh = ReadRefreshToken();
    Forget();
    WriteLogin("none", "", "", 0, "");
    if (!refresh.empty()) {
        // Anular la clave también en Google (si falla, ya no está en la SD).
        std::string error;
        cJSON_Delete(PostForm(http, kRevokeUrl, "token=" + UrlEncode(refresh), error));
    }
    Log("cuenta: sesión cerrada");
}

std::string AuthorizationHeader(Http& http, std::string& error) {
    mutexLock(&g_mutex);
    const std::string cached = NowMs() < g_access_until_ms ? g_access_token : std::string();
    mutexUnlock(&g_mutex);
    if (!cached.empty()) {
        return "Authorization: Bearer " + cached;
    }
    const std::string refresh = ReadRefreshToken();
    if (refresh.empty()) {
        error = "Sin sesión: inicia sesión en los ajustes de OverTube (Cuenta)";
        return std::string();
    }
    const std::string form = std::string("client_id=") + UrlEncode(kClientId) +
        "&client_secret=" + UrlEncode(kClientSecret) + "&refresh_token=" + UrlEncode(refresh) +
        "&grant_type=refresh_token";
    cJSON* answer = PostForm(http, kTokenUrl, form, error);
    if (!answer) {
        return std::string();
    }
    const std::string access = StringOf(answer, "access_token");
    const std::string reason = StringOf(answer, "error");
    const int lifetime_s = IntOf(answer, "expires_in", 3600);
    cJSON_Delete(answer);
    if (access.empty()) {
        if (reason == "invalid_grant") {
            // Se cerró la sesión desde la cuenta de Google o caducó.
            Forget();
            WriteLogin("none", "", "", 0, "");
            error = "La sesión ya no vale; vuelve a iniciarla en los ajustes (Cuenta)";
        } else {
            error = "YouTube no renovó la sesión (" + reason + ")";
        }
        Log("cuenta: %s", error.c_str());
        return std::string();
    }
    SetAccess(access, lifetime_s);
    return "Authorization: Bearer " + access;
}

}  // namespace account
