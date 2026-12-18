#include "innertube.hpp"

#include "cJSON.h"
#include "default_clients_json.h"
#include "util.hpp"
#include "wyldtube_mini.hpp"

#include <cstdlib>
#include <cstring>

namespace {
    constexpr char kPlayerUrl[] =
        "https://www.youtube.com/youtubei/v1/player?prettyPrint=false";
    constexpr std::size_t kMaxResponse = 3 * 1024 * 1024;
    constexpr std::size_t kMaxMaster = 512 * 1024;
    // Lista de trozos del audio: unos 240 B por cada 5 s (4 MB = más de 20 h).
    constexpr std::size_t kMaxPlaylist = 64 * 1024 * 1024;  // se lee por partes
    // Opus en WebM, de mejor a peor calidad.
    constexpr int kPreferredItags[] = {251, 250, 249};

    const char* StringOf(const cJSON* object, const char* key) {
        const cJSON* item = cJSON_GetObjectItemCaseSensitive(object, key);
        return cJSON_IsString(item) ? item->valuestring : nullptr;
    }

    // clients.json de la SD si existe; si no, el que va dentro del binario.
    cJSON* LoadClients() {
        std::string text;
        if (ReadWholeFile(WYLDTUBE_CLIENTS_PATH, text, 64 * 1024)) {
            cJSON* root = cJSON_Parse(text.c_str());
            if (root) {
                return root;
            }
            Log("clients.json no es JSON válido; uso el de serie");
        }
        std::string embedded(reinterpret_cast<const char*>(default_clients_json),
                             default_clients_json_size);
        return cJSON_Parse(embedded.c_str());
    }

    std::string BuildRequest(const cJSON* client, const std::string& video_id) {
        cJSON* root = cJSON_CreateObject();
        cJSON* context = cJSON_AddObjectToObject(root, "context");
        cJSON* client_object = cJSON_AddObjectToObject(context, "client");
        cJSON_AddStringToObject(client_object, "clientName", StringOf(client, "name"));
        cJSON_AddStringToObject(client_object, "clientVersion",
                                StringOf(client, "version"));
        cJSON_AddStringToObject(client_object, "hl", "es");
        cJSON_AddStringToObject(client_object, "gl", "ES");
        const cJSON* extra = cJSON_GetObjectItemCaseSensitive(client, "context");
        const cJSON* field = nullptr;
        cJSON_ArrayForEach(field, extra) {
            cJSON_AddItemToObject(client_object, field->string,
                                  cJSON_Duplicate(field, true));
        }
        cJSON_AddStringToObject(root, "videoId", video_id.c_str());
        cJSON_AddBoolToObject(root, "contentCheckOk", true);
        cJSON_AddBoolToObject(root, "racyCheckOk", true);
        char* printed = cJSON_PrintUnformatted(root);
        std::string body = printed ? printed : "";
        cJSON_free(printed);
        cJSON_Delete(root);
        return body;
    }

    bool PickFormat(const cJSON* formats, StreamInfo& info) {
        for (int itag : kPreferredItags) {
            const cJSON* format = nullptr;
            cJSON_ArrayForEach(format, formats) {
                const cJSON* item = cJSON_GetObjectItemCaseSensitive(format, "itag");
                const char* url = StringOf(format, "url");
                if (!cJSON_IsNumber(item) || item->valueint != itag || !url) {
                    continue;
                }
                const char* length = StringOf(format, "contentLength");
                const char* duration = StringOf(format, "approxDurationMs");
                info.url = url;
                info.itag = itag;
                info.content_length = length ? std::strtoull(length, nullptr, 10) : 0;
                if (duration) {
                    info.duration_ms = std::strtoll(duration, nullptr, 10);
                }
                const cJSON* index = cJSON_GetObjectItemCaseSensitive(format, "indexRange");
                const char* index_end = StringOf(index, "end");
                info.index_end = index_end ? std::strtoull(index_end, nullptr, 10) : 0;
                return info.content_length > 0;
            }
        }
        return false;
    }

    // VP9 en WebM: 240p y, si no hay, 144p. Más resolución no cabe en la
    // memoria del Mini ni hace falta en una ventana pequeña.
    constexpr int kPreferredVideoItags[] = {242, 278};

    void PickVideo(const cJSON* formats, StreamInfo& info) {
        for (int itag : kPreferredVideoItags) {
            const cJSON* format = nullptr;
            cJSON_ArrayForEach(format, formats) {
                const cJSON* item = cJSON_GetObjectItemCaseSensitive(format, "itag");
                const char* url = StringOf(format, "url");
                const char* length = StringOf(format, "contentLength");
                if (!cJSON_IsNumber(item) || item->valueint != itag || !url || !length) {
                    continue;
                }
                const cJSON* width = cJSON_GetObjectItemCaseSensitive(format, "width");
                const cJSON* height = cJSON_GetObjectItemCaseSensitive(format, "height");
                const cJSON* index = cJSON_GetObjectItemCaseSensitive(format, "indexRange");
                const char* index_end = StringOf(index, "end");
                info.video_url = url;
                info.video_itag = itag;
                info.video_length = std::strtoull(length, nullptr, 10);
                info.video_index_end = index_end ? std::strtoull(index_end, nullptr, 10) : 0;
                info.video_width = cJSON_IsNumber(width) ? width->valueint : 0;
                info.video_height = cJSON_IsNumber(height) ? height->valueint : 0;
                return;
            }
        }
    }

    // Sin enlaces directos: la lista HLS (audio AAC y vídeo VP9 por trozos).
    bool LoadHls(Http& http, const char* master_url, const char* user_agent, bool live,
                 StreamInfo& info, std::string& error) {
        const std::vector<std::string> headers = {std::string("User-Agent: ") + user_agent};
        Http::Response master;
        if (!http.Request(master_url, headers, nullptr, nullptr, kMaxMaster, master) ||
            master.status != 200) {
            error = "no se pudo bajar la lista HLS (" +
                (master.error.empty() ? "HTTP " + std::to_string(master.status) : master.error) + ")";
            return false;
        }
        HlsChoice choice;
        // VP9 si lo hay; si no, H.264 (el de IOS_PRODUCER), que el Mini
        // decodifica con el decodificador H.264 de ffmpeg (solo ese códec).
        if (!PickHlsVariants(master.body, master_url, true, true, choice)) {
            error = "la lista HLS no trae audio aparte";
            return false;
        }
        Http::Response audio;
        auto playlist = std::make_shared<HlsPlaylist>();
        playlist->Begin(choice.audio_url);
        std::size_t received = 0;
        const bool downloaded = http.Stream(choice.audio_url, headers,
            [&playlist, &received](const void* data, std::size_t size) {
                received += size;
                playlist->Feed(static_cast<const char*>(data), size);
                return received <= kMaxPlaylist;
            }, audio);
        if (!downloaded || audio.status != 200) {
            Log("lista del audio HLS: %s", audio.error.empty() ?
                std::to_string(audio.status).c_str() : audio.error.c_str());
            error = "no se pudo bajar la lista del audio HLS";
            return false;
        }
        if (!playlist->Finish()) {
            error = "lista del audio HLS ilegible";
            return false;
        }
        if (live) {
            playlist->SetLive();
            if (!playlist->Live()) {
                error = "este directo no se puede seguir (lista HLS sin números de trozo)";
                return false;
            }
            info.live = true;
            info.live_loaded_ms = NowMs();
            info.duration_ms = 0;
            Log("directo: trozos de %lld ms, del %llu al %llu",
                static_cast<long long>(playlist->SegmentMs()),
                static_cast<unsigned long long>(playlist->FirstSequence()),
                static_cast<unsigned long long>(playlist->LastSequence()));
        }
        info.hls = true;
        info.hls_audio = playlist;
        info.url.clear();
        if (!live && info.duration_ms <= 0) {
            info.duration_ms = playlist->DurationMs();
        }
        info.video_url = choice.video_url;
        info.video_width = choice.video_width;
        info.video_height = choice.video_height;
        info.video_codec = choice.video_codec;
        Log("HLS: audio AAC en %u trozos; vídeo %s", static_cast<unsigned>(playlist->Count()),
            choice.video_url.empty() ? "no (sin vídeo pequeño)" :
            choice.video_codec == "avc" ? "H.264" : "VP9");
        return true;
    }

    // Clientes a los que YouTube ha pedido "confirmar que no eres un bot": no
    // se vuelven a probar en un rato (insistir alarga el bloqueo).
    constexpr int kMaxParked = 16;
    constexpr int64_t kParkMs = 30 * 60 * 1000;
    int64_t g_parked_until[kMaxParked] = {};

    bool TryClient(Http& http, const char* player_url, const cJSON* client,
                   const std::string& video_id, StreamInfo& info, std::string& error,
                   bool& bot_check) {
        bot_check = false;
        const char* name = StringOf(client, "name");
        const char* version = StringOf(client, "version");
        const char* user_agent = StringOf(client, "userAgent");
        const cJSON* id = cJSON_GetObjectItemCaseSensitive(client, "id");
        if (!name || !version || !user_agent || !cJSON_IsNumber(id)) {
            error = "cliente mal configurado";
            return false;
        }

        const std::string body = BuildRequest(client, video_id);
        std::vector<std::string> headers = {
            "Content-Type: application/json",
            std::string("User-Agent: ") + user_agent,
            "X-YouTube-Client-Name: " + std::to_string(id->valueint),
            std::string("X-YouTube-Client-Version: ") + version,
            "Origin: https://www.youtube.com",
        };
        Http::Response response;
        if (!http.Request(player_url, headers, &body, nullptr, kMaxResponse, response)) {
            error = "no se pudo contactar con YouTube (" + response.error + ")";
            return false;
        }

        cJSON* root = cJSON_Parse(response.body.c_str());
        if (!root) {
            error = "respuesta de YouTube ilegible";
            return false;
        }
        bool ok = false;
        const cJSON* playability = cJSON_GetObjectItemCaseSensitive(root, "playabilityStatus");
        const char* status = StringOf(playability, "status");
        if (!status || std::strcmp(status, "OK") != 0) {
            const char* reason = StringOf(playability, "reason");
            error = std::string("YouTube no deja reproducirlo: ") +
                (reason ? reason : status ? status : "sin motivo");
            bot_check = status && std::strcmp(status, "LOGIN_REQUIRED") == 0;
        } else {
            const cJSON* details = cJSON_GetObjectItemCaseSensitive(root, "videoDetails");
            const char* title = StringOf(details, "title");
            const char* author = StringOf(details, "author");
            const char* seconds = StringOf(details, "lengthSeconds");
            info.title = title ? title : "";
            info.author = author ? author : "";
            if (seconds) {
                info.duration_ms = std::strtoll(seconds, nullptr, 10) * 1000;
            }
            const bool live = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(details, "isLive"));
            const cJSON* streaming = cJSON_GetObjectItemCaseSensitive(root, "streamingData");
            const cJSON* formats = cJSON_GetObjectItemCaseSensitive(streaming, "adaptiveFormats");
            // En directo, solo HLS (los enlaces directos de un directo no
            // tienen tamaño y van por trozos de otra manera).
            ok = !live && PickFormat(formats, info);
            const char* hls = StringOf(streaming, "hlsManifestUrl");
            if (!ok && hls) {
                ok = LoadHls(http, hls, user_agent, live, info, error);
                if (ok) {
                    info.user_agent = user_agent;
                }
            } else if (!ok) {
                error = live ? "YouTube no ofrece este directo en HLS con este cliente" :
                               "YouTube no ofrece audio Opus ni HLS con este cliente";
            } else {
                info.user_agent = user_agent;
                PickVideo(formats, info);
                if (info.video_url.empty()) {
                    Log("sin vídeo VP9 de baja resolución: solo audio");
                }
            }
        }
        cJSON_Delete(root);
        Log("cliente %s %s: %s", name, version, ok ? "OK" : error.c_str());
        return ok;
    }
}

bool ResolveStream(Http& http, const std::string& video_id, StreamInfo& info,
                   std::string& error, int first_client) {
    cJSON* config = LoadClients();
    const cJSON* clients = cJSON_GetObjectItemCaseSensitive(config, "clients");
    if (!cJSON_IsArray(clients) || cJSON_GetArraySize(clients) == 0) {
        cJSON_Delete(config);
        error = "no hay clientes de YouTube configurados";
        return false;
    }
    // "playerUrl" opcional (para pruebas o si YouTube cambia la ruta).
    const char* player_url = StringOf(config, "playerUrl");
    if (!player_url) {
        player_url = kPlayerUrl;
    }
    bool ok = false;
    bool blocked = false;     // algún cliente está bloqueado por "no eres un bot"
    bool no_formats = false;  // alguno respondió, pero sin audio Opus ni HLS
    int index = 0;
    // Primera vuelta: los clientes no aparcados. Segunda, solo si nada ha
    // funcionado: los aparcados, por si YouTube ya los deja.
    for (int pass = 0; pass < 2 && !ok; ++pass) {
        bool skipped = false;
        index = 0;
        const cJSON* client = nullptr;
        cJSON_ArrayForEach(client, clients) {
            const bool parked = index < kMaxParked && NowMs() < g_parked_until[index];
            if (index >= first_client && parked == (pass == 1)) {
                info = StreamInfo();
                bool bot_check = false;
                if (TryClient(http, player_url, client, video_id, info, error, bot_check)) {
                    info.client_index = index;
                    if (index < kMaxParked) {
                        g_parked_until[index] = 0;
                    }
                    ok = true;
                    break;
                }
                if (error.find("no ofrece") != std::string::npos) {
                    no_formats = true;
                }
                if (bot_check && index < kMaxParked) {
                    g_parked_until[index] = NowMs() + kParkMs;
                    blocked = true;
                    Log("cliente %d bloqueado por YouTube: no se usa en 30 min", index);
                }
            } else if (index >= first_client && parked) {
                skipped = true;
                blocked = true;
            }
            ++index;
        }
        if (!skipped) {
            break;
        }
    }
    if (!ok && first_client > 0 && index <= first_client) {
        error = "ningún cliente de YouTube más que probar";
    } else if (!ok && blocked && no_formats) {
        error = "YouTube bloquea al Mini (pide confirmar que no eres un bot) y este "
                "vídeo no tiene la alternativa HLS; prueba más tarde";
    }
    cJSON_Delete(config);
    return ok;
}

std::string ThumbnailUrl(const std::string& video_id) {
    std::string url = "https://i.ytimg.com/vi/%s/mqdefault.jpg";
    cJSON* config = LoadClients();
    const char* custom = StringOf(config, "thumbnailUrl");
    if (custom && std::strstr(custom, "%s")) {
        url = custom;
    }
    cJSON_Delete(config);
    const std::size_t at = url.find("%s");
    return url.substr(0, at) + video_id + url.substr(at + 2);
}
