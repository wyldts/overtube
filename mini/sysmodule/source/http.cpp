#include "http.hpp"

#include "util.hpp"
#include "wyldtube_mini.hpp"

#include <curl/curl.h>

namespace {
    struct Sink {
        std::string* out;
        std::size_t max_bytes;
        bool overflow;
    };

    std::size_t WriteToString(char* data, std::size_t size, std::size_t count, void* user) {
        Sink* sink = static_cast<Sink*>(user);
        const std::size_t bytes = size * count;
        if (sink->out->size() + bytes > sink->max_bytes) {
            sink->overflow = true;
            return 0;  // aborta la transferencia
        }
        sink->out->append(data, bytes);
        return bytes;
    }

    struct StreamSink {
        const Http::DataCallback* callback;
        bool cancelled;
    };

    std::size_t WriteToCallback(char* data, std::size_t size, std::size_t count, void* user) {
        StreamSink* sink = static_cast<StreamSink*>(user);
        const std::size_t bytes = size * count;
        if (!(*sink->callback)(data, bytes)) {
            sink->cancelled = true;
            return 0;
        }
        return bytes;
    }

    int g_global_users = 0;
}

bool Http::Init() {
    if (g_global_users++ == 0 && curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
        Log("curl_global_init falló");
        return false;
    }
    m_curl = curl_easy_init();
    m_verify = FileExists(WYLDTUBE_CACERT_PATH);
    if (!m_verify) {
        Log("AVISO: falta %s; HTTPS sin verificar certificados", WYLDTUBE_CACERT_PATH);
    }
    return m_curl != nullptr;
}

void Http::Exit() {
    if (m_curl) {
        curl_easy_cleanup(m_curl);
        m_curl = nullptr;
    }
    if (g_global_users > 0 && --g_global_users == 0) {
        curl_global_cleanup();
    }
}

bool Http::Perform(const std::string& url, const std::vector<std::string>& headers,
                   const std::string* body, const char* range, void* write_callback,
                   void* write_data, Response& response, bool& aborted) {
    aborted = false;
    if (!m_curl) {
        response.error = "curl no iniciado";
        return false;
    }
    CURL* curl = m_curl;
    curl_easy_reset(curl);

    curl_slist* list = nullptr;
    for (const std::string& header : headers) {
        list = curl_slist_append(list, header.c_str());
    }

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, list);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_callback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, write_data);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 60L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 512L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 15L);
    curl_easy_setopt(curl, CURLOPT_BUFFERSIZE, 32768L);
    // Como mucho 2 conexiones guardadas (la de una redirección y su destino).
    curl_easy_setopt(curl, CURLOPT_MAXCONNECTS, 2L);
    if (!m_reuse) {
        curl_easy_setopt(curl, CURLOPT_FORBID_REUSE, 1L);
    }
    char detail[CURL_ERROR_SIZE];
    detail[0] = '\0';
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, detail);
    if (write_callback == reinterpret_cast<void*>(&WriteToCallback)) {
        // En descargas de audio, un 403/404 no debe colarse como si fueran datos.
        curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
    }
    if (m_verify) {
        curl_easy_setopt(curl, CURLOPT_CAINFO, WYLDTUBE_CACERT_PATH);
    } else {
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    }
    if (body) {
        curl_easy_setopt(curl, CURLOPT_POST, 1L);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body->c_str());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(body->size()));
        curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    } else {
        curl_easy_setopt(curl, CURLOPT_HTTPGET, 1L);
    }
    if (range) {
        curl_easy_setopt(curl, CURLOPT_RANGE, range);
    }

    const CURLcode code = curl_easy_perform(curl);
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response.status);
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, nullptr);
    curl_slist_free_all(list);

    if (code == CURLE_WRITE_ERROR) {
        aborted = true;
    }
    if (code != CURLE_OK) {
        // El detalle de curl dice el motivo real (p. ej. «socket: No buffer
        // space available»); el texto genérico solo si no hay detalle.
        response.error = detail[0] ? detail : curl_easy_strerror(code);
        return false;
    }
    if (response.status < 200 || response.status >= 300) {
        response.error = "HTTP " + std::to_string(response.status);
        return false;
    }
    return true;
}

bool Http::Request(const std::string& url, const std::vector<std::string>& headers,
                   const std::string* body, const char* range,
                   std::size_t max_bytes, Response& response) {
    response = Response();
    Sink sink{&response.body, max_bytes, false};
    bool aborted;
    const bool ok = Perform(url, headers, body, range,
                            reinterpret_cast<void*>(&WriteToString), &sink, response, aborted);
    if (!ok && sink.overflow) {
        response.error = "respuesta demasiado grande";
    }
    return ok;
}

bool Http::Stream(const std::string& url, const std::vector<std::string>& headers,
                  const DataCallback& on_data, Response& response) {
    response = Response();
    StreamSink sink{&on_data, false};
    bool aborted;
    const bool ok = Perform(url, headers, nullptr, nullptr,
                            reinterpret_cast<void*>(&WriteToCallback), &sink, response, aborted);
    if (!ok && sink.cancelled) {
        response.error = "cancelado";
    }
    return ok;
}
