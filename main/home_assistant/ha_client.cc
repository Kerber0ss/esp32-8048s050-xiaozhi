#include "home_assistant/ha_client.h"

#include <algorithm>
#include <memory>
#include <mutex>

#include <cJSON.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <http.h>
#include <network_interface.h>

#include "board.h"
#include "cjson_utils.h"
#include "panel/panel_storage.h"
#include "panel/panel_validation.h"
#include "system_info.h"

namespace ha {
namespace {

constexpr int kHttpTimeoutMs = 6000;
constexpr int kPage = 80;
constexpr int kCards = 20;
std::string message;
unsigned revision = 0;
bool busy = false;

bool ValidId(const std::string& id) {
    const auto dot = id.find('.');
    return id.size() <= 255 && dot != std::string::npos && dot > 0 && dot + 1 < id.size() &&
           id.rfind('.') == dot &&
           id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_.") == std::string::npos;
}

std::mutex cache_mutex;
std::vector<Entity> cache;

bool IsToggleable(const std::string& entity_id) {
    static const char* kDomains[] = {"light.", "switch.", "input_boolean.", "fan."};
    for (const char* domain : kDomains) {
        if (entity_id.rfind(domain, 0) == 0) {
            return true;
        }
    }
    return false;
}

bool Request(const std::string& path, const std::string& body, std::string* response,
             std::string* error) {
    auto& store = panel::PanelStorage::GetInstance();
    std::string token, url;
    auto config = store.GetHomeAssistant(&token);
    if (!store.GetModules().home_assistant || config.url.empty() || token.empty()) {
        *error = "Включите и настройте HA в веб-панели";
        return false;
    }
    if (!panel::JoinUrlPath(config.url, path, url, error))
        return false;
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
    http->SetHeader("Authorization", "Bearer " + token);
    http->SetHeader("Content-Type", "application/json");
    http->SetHeader("Accept", "*/*");
    http->SetHeader("User-Agent", SystemInfo::GetUserAgent());
    if (!body.empty()) {
        http->SetContent(std::string(body));
    }
    auto opened = http->Open("POST", url);
    if (!opened) {
        *error = std::string("сеть: ") + opened.error().Name();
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
    char chunk[768];
    while (response) {
        auto n = http->Read(chunk, sizeof(chunk));
        if (!n || *n < 0 || response->size() + *n > 65536) {
            http->Close();
            *error = "Ошибка чтения или слишком большой ответ HA";
            return false;
        }
        if (*n == 0)
            break;
        response->append(chunk, *n);
    }
    http->Close();
    return true;
}

}  // namespace

bool ValidateDashboard(const cJSON* cards, std::string& error) {
    error = "Проверьте список карточек HA (до 20 без повторов)";
    if (!cJSON_IsArray(cards) || cJSON_GetArraySize(cards) > kCards)
        return false;
    std::vector<std::string> ids;
    const cJSON* card;
    cJSON_ArrayForEach (card, cards) {
        auto id = cJSON_GetObjectItemCaseSensitive(card, "id");
        auto name = cJSON_GetObjectItemCaseSensitive(card, "name");
        if (!cJSON_IsObject(card) || cJSON_GetArraySize(card) != 2 || !cJSON_IsString(id) ||
            !cJSON_IsString(name) || !ValidId(id->valuestring) ||
            std::find(ids.begin(), ids.end(), id->valuestring) != ids.end())
            return false;
        std::string title = name->valuestring;
        if (title.size() > 96 ||
            std::any_of(title.begin(), title.end(), [](unsigned char c) { return c < 32; })) {
            error = "Подпись до 96 байт без переносов строк";
            return false;
        }
        ids.emplace_back(id->valuestring);
    }
    error.clear();
    return true;
}

namespace {
// Project just the fields the terminal needs on HA. A full /api/states
// response including attributes and histories can exceed the board's RAM.
CJsonUniquePtr Render(const std::string& source, int limit, std::string& error) {
    CJsonUniquePtr request(cJSON_CreateObject());
    if (!request || !cJSON_AddStringToObject(request.get(), "template", source.c_str())) {
        error = "Недостаточно памяти";
        return {};
    }
    CJsonStringUniquePtr json(cJSON_PrintUnformatted(request.get()));
    std::string reply;
    if (!json) {
        error = "Недостаточно памяти";
        return {};
    }
    if (!Request("/api/template", json.get(), &reply, &error))
        return {};
    CJsonUniquePtr rows(cJSON_Parse(reply.c_str()));
    if (!cJSON_IsArray(rows.get()) || cJSON_GetArraySize(rows.get()) > limit) {
        error = "Некорректный ответ HA";
        return {};
    }
    const cJSON* row;
    cJSON_ArrayForEach (row, rows.get()) {
        if (!cJSON_IsArray(row) || cJSON_GetArraySize(row) != 3 ||
            !cJSON_IsString(cJSON_GetArrayItem(row, 0)) ||
            !ValidId(cJSON_GetArrayItem(row, 0)->valuestring) ||
            !cJSON_IsString(cJSON_GetArrayItem(row, 1)) ||
            !cJSON_IsString(cJSON_GetArrayItem(row, 2))) {
            error = "Некорректная сущность HA";
            return {};
        }
    }
    return rows;
}

constexpr char kFields[] =
    "{{ [e, (state_attr(e,'friendly_name') or e)|string|truncate(80,true), "
    "states(e)|truncate(48,true)] | to_json }}{% if not loop.last %},{% endif %}{% endfor %}]";

bool Update(const std::string& toggle, std::vector<Entity>& result, std::string& error) {
    CJsonUniquePtr cards(cJSON_Parse(panel::PanelStorage::GetInstance().GetHaDashboard().c_str()));
    if (!ValidateDashboard(cards.get(), error))
        return false;
    if (!cards->child)
        return true;
    std::string ids;
    const cJSON* card;
    bool allowed = false;
    cJSON_ArrayForEach (card, cards.get()) {
        std::string id = cJSON_GetObjectItemCaseSensitive(card, "id")->valuestring;
        if (!ids.empty())
            ids += ",";
        ids += "'" + id + "'";
        allowed |= toggle == id && IsToggleable(id);
    }
    if (!toggle.empty()) {
        if (!allowed) {
            error = "Карточка изменилась";
            return false;
        }
        if (!Request("/api/services/" + toggle.substr(0, toggle.find('.')) + "/toggle",
                     "{\"entity_id\":\"" + toggle + "\"}", nullptr, &error))
            return false;
    }
    auto rows = Render("[{% for e in [" + ids + "] %}" + kFields, kCards, error);
    if (!rows)
        return false;
    if (cJSON_GetArraySize(rows.get()) != cJSON_GetArraySize(cards.get())) {
        error = "Неполный ответ HA";
        return false;
    }
    card = cards->child;
    const cJSON* row;
    cJSON_ArrayForEach (row, rows.get()) {
        std::string id = cJSON_GetArrayItem(row, 0)->valuestring;
        if (id != cJSON_GetObjectItemCaseSensitive(card, "id")->valuestring) {
            error = "Неожиданная сущность HA";
            return false;
        }
        std::string name = cJSON_GetObjectItemCaseSensitive(card, "name")->valuestring;
        if (name.empty())
            name = cJSON_GetArrayItem(row, 1)->valuestring;
        std::string state = cJSON_GetArrayItem(row, 2)->valuestring;
        result.push_back(
            {id, name, state, IsToggleable(id) && state != "unavailable" && state != "unknown"});
        card = card->next;
    }
    return true;
}

struct Job {
    unsigned version;
    std::string toggle;
};
void Worker(void* arg) {
    {
        std::unique_ptr<Job> job(static_cast<Job*>(arg));
        for (;;) {
            std::vector<Entity> entities;
            std::string error;
            bool ok = Update(job->toggle, entities, error);
            std::lock_guard<std::mutex> lock(cache_mutex);
            if (revision != job->version) {
                // A save raced the request. Read the latest dashboard, never replay a toggle.
                job->version = revision;
                job->toggle.clear();
                continue;
            }
            busy = false;
            if (ok)
                cache = std::move(entities);
            message = error;
            break;
        }
    }
    vTaskDelete(nullptr);
}
}  // namespace

CJsonUniquePtr Catalog(int offset, std::string& error) {
    return Render("[{% for e in (states | map(attribute='entity_id') | sort | list)[" +
                      std::to_string(offset) + ":" + std::to_string(offset + kPage) + "] %}" +
                      kFields,
                  kPage, error);
}

void Invalidate() {
    std::lock_guard<std::mutex> lock(cache_mutex);
    ++revision;
    cache.clear();
    message.clear();
}

void RefreshAsync(const std::string& toggle_id) {
    std::lock_guard<std::mutex> lock(cache_mutex);
    if (busy)
        return;
    busy = true;
    auto job = new Job{revision, toggle_id};
    if (xTaskCreate(Worker, "ha_update", 8192, job, 2, nullptr) != pdPASS) {
        delete job;
        busy = false;
        message = "Недостаточно памяти";
    }
}

std::vector<Entity> GetCachedEntities(std::string& status) {
    std::lock_guard<std::mutex> lock(cache_mutex);
    status = busy && cache.empty() ? "Загрузка…" : message;
    return cache;
}
}  // namespace ha
