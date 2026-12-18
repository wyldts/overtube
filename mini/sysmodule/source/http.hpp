#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

typedef void CURL;

// Cliente HTTPS mínimo sobre libcurl. Reutiliza la conexión entre peticiones.
class Http {
public:
    bool Init();
    void Exit();

    // false = cerrar la conexión al acabar cada petición. La Switch da a cada
    // programa memoria de red para pocas conexiones a la vez: las que se
    // quedan abiertas sin usar dejan sin sitio a las descargas.
    void SetReuse(bool reuse) { m_reuse = reuse; }

    struct Response {
        long status = 0;
        std::string body;
        std::string error;
    };

    // GET si body es nullptr, POST si no. range: "inicio-fin" o nullptr.
    // max_bytes limita el tamaño de la respuesta.
    bool Request(const std::string& url, const std::vector<std::string>& headers,
                 const std::string* body, const char* range,
                 std::size_t max_bytes, Response& response);

    // GET que entrega los datos a medida que llegan. Si on_data devuelve
    // false la descarga se corta (y la función devuelve false con
    // response.error = "cancelado").
    using DataCallback = std::function<bool(const void* data, std::size_t size)>;
    bool Stream(const std::string& url, const std::vector<std::string>& headers,
                const DataCallback& on_data, Response& response);

private:
    bool Perform(const std::string& url, const std::vector<std::string>& headers,
                 const std::string* body, const char* range, void* write_callback,
                 void* write_data, Response& response, bool& aborted);

    CURL* m_curl = nullptr;
    bool m_verify = true;
    bool m_reuse = true;
};
