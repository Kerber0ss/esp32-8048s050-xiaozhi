#include "home_assistant/ha_client.h"

#include <algorithm>
#include <memory>
#include <mutex>

#include <esp_log.h>
#include <cJSON.h>
#include <http.h>
#include <network_interface.h>

#include "board.h"
#include "cjson_utils.h"
#include "panel/panel_storage.h"
#include "panel/panel_validation.h"
#include "system_info.h"

namespace ha {
namespace {

constexpr char kTag[] = "HomeAssistant";
constexpr int kHttpTimeoutMs = 6000;
constexpr size_t kMaxEntities = 40;

std::mutex cache_mutex;
std::vector<Entity> cache;

bool IsToggleable(const std::string& entity_id) {
    static const char* kDomains[] = {"light.", "switch.", "input_boolean.",
                                     "fan.",   "script.", "scene."};
    for (const char* domain : kDomains) {
        if (entity_id.rfind(domain, 0) == 0) {
            return true;
        }
    }
    return false;
}

bool Request(const char* method, const std::string& url, const std::string& body,
             std::string* response, std::string* error) {
    auto network = Board::GetInstance().GetNetwork();
    if (network == nullptr) {
        *error = "сеть недоступна";
        return false;
    }
    auto http = network->CreateHttp(0);
    if (!http) {
        *error = "не удалось создать HTTP-клиент";
        return false;
    }
    http->SetTimeout(kHttpTimeoutMs);
    http->SetHeader("Authorization",
                    "Bearer " + panel::PanelStorage::GetInstance().GetHomeAssistantToken());
    http->SetHeader("Content-Type", "application/json");
    http->SetHeader("Accept", "application/json");
    http->SetHeader("User-Agent", SystemInfo::GetUserAgent());
    if (!body.empty()) {
        http->SetContent(std::string(body));
    }
    if (!http->Open(method, url)) {
        *error = std::string("сеть: ") + http->GetStatusCode().error().Name();
        return false;
    }
    auto status = http->GetStatusCode();
    if (!status) {
        http->Close();
        *error = "не удалось получить HTTP-ответ";
        return false;
    }
    if (*status < 200 || *status >= 300) {
        http->Close();
        *error = "HTTP " + std::to_string(*status);
        return false;
    }
    *response = http->ReadAll();
    http->Close();
    return true;
}

}  // namespace

bool FetchEntities(std::vector<Entity>* out, std::string* error) {
    if (out == nullptr) {
        return false;
    }
    out->clear();
    const auto config = panel::PanelStorage::GetInstance().GetHomeAssistant();
    if (config.url.empty()) {
        *error = "URL Home Assistant не задан";
        return false;
    }
    if (!config.has_token) {
        *error = "токен Home Assistant не задан";
        return false;
    }
    std::string url;
    if (!panel::JoinUrlPath(config.url, "/api/states", url, error)) {
        return false;
    }
    std::string body;
    if (!Request("GET", url, "", &body, error)) {
        return false;
    }
    CJsonUniquePtr root(cJSON_ParseWithLength(body.data(), body.size()));
    if (!root || !cJSON_IsArray(root.get())) {
        *error = "некорректный ответ Home Assistant";
        return false;
    }
    const cJSON* item = nullptr;
    cJSON_ArrayForEach (item, root.get()) {
        if (out->size() >= kMaxEntities) {
            break;
        }
        const cJSON* entity_id = cJSON_GetObjectItemCaseSensitive(item, "entity_id");
        const cJSON* state = cJSON_GetObjectItemCaseSensitive(item, "state");
        if (!cJSON_IsString(entity_id) || !cJSON_IsString(state)) {
            continue;
        }
        Entity entity;
        entity.entity_id = entity_id->valuestring;
        entity.state = state->valuestring;
        entity.can_toggle = IsToggleable(entity.entity_id);
        const cJSON* attributes = cJSON_GetObjectItemCaseSensitive(item, "attributes");
        const cJSON* name = attributes == nullptr
                                ? nullptr
                                : cJSON_GetObjectItemCaseSensitive(attributes, "friendly_name");
        entity.name = cJSON_IsString(name) ? name->valuestring : entity.entity_id;
        out->push_back(std::move(entity));
    }
    {
        std::lock_guard<std::mutex> lock(cache_mutex);
        cache = *out;
    }
    return true;
}

bool Toggle(const std::string& entity_id, std::string* error) {
    const size_t dot = entity_id.find('.');
    if (dot == std::string::npos || dot == 0 || !IsToggleable(entity_id)) {
        *error = "эта сущность не переключается";
        return false;
    }
    const auto config = panel::PanelStorage::GetInstance().GetHomeAssistant();
    std::string url;
    if (!panel::JoinUrlPath(config.url, "/api/services/" + entity_id.substr(0, dot) + "/toggle",
                            url, error)) {
        return false;
    }
    const std::string body = "{\"entity_id\":\"" + entity_id + "\"}";
    std::string response;
    return Request("POST", url, body, &response, error);
}

std::vector<Entity> GetCachedEntities() {
    std::lock_guard<std::mutex> lock(cache_mutex);
    return cache;
}

}  // namespace ha
