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
Panel current;

bool ValidId(const std::string& id) {
    const auto dot = id.find('.');
    return id.size() <= 255 && dot != std::string::npos && dot > 0 && dot + 1 < id.size() &&
           id.rfind('.') == dot &&
           id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_.") == std::string::npos;
}

std::mutex cache_mutex;
std::vector<Entity> cache;

bool IsButton(const std::string& id) {
    return id.rfind("button.", 0) == 0 || id.rfind("input_button.", 0) == 0;
}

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
             std::string* error, bool* retry = nullptr) {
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
    // Only the background dashboard reader gets the longer timeout.
    http->SetTimeout(retry ? 12000 : kHttpTimeoutMs);
    auto transient = [&](const NetworkError& reason) {
        if (retry && reason.code != NetworkErrc::InvalidArgument &&
            reason.code != NetworkErrc::AuthRejected && reason.code != NetworkErrc::TlsFailed)
            *retry = true;
        *error = reason.code == NetworkErrc::Timeout ? "HA не ответил вовремя"
                                                     : std::string("Сеть HA: ") + reason.Name();
        return false;
    };
    http->SetHeader("Authorization", "Bearer " + token);
    http->SetHeader("Content-Type", "application/json");
    http->SetHeader("Accept", "*/*");
    http->SetHeader("User-Agent", SystemInfo::GetUserAgent());
    if (!body.empty()) {
        http->SetContent(std::string(body));
    }
    auto opened = http->Open("POST", url);
    if (!opened) {
        return transient(opened.error());
    }
    auto status = http->GetStatusCode();
    if (!status) {
        http->Close();
        return transient(status.error());
    }
    if (*status < 200 || *status >= 300) {
        http->Close();
        if (retry && (*status == 408 || *status == 502 || *status == 503 || *status == 504))
            *retry = true;
        *error = "HTTP " + std::to_string(*status);
        return false;
    }
    char chunk[768];
    while (response) {
        auto n = http->Read(chunk, sizeof(chunk));
        if (!n) {
            http->Close();
            return transient(n.error());
        }
        if (*n < 0 || response->size() + *n > 65536) {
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

// Legacy dashboards are a stack of full-width rows.
bool ReadBox(const cJSON* card, int index, Box& box) {
    auto* value = cJSON_GetObjectItemCaseSensitive(card, "box");
    if (!value) {
        box = {0, index, 4, 1};
        return true;
    }
    if (!cJSON_IsArray(value) || cJSON_GetArraySize(value) != 4)
        return false;
    int* fields[] = {&box.x, &box.y, &box.w, &box.h};
    for (int i = 0; i < 4; ++i) {
        auto* number = cJSON_GetArrayItem(value, i);
        if (!cJSON_IsNumber(number) || number->valuedouble != number->valueint ||
            number->valueint < 0 || number->valueint > 20)
            return false;
        *fields[i] = number->valueint;
    }
    return box.w >= 1 && box.h >= 1 && box.h <= 5 && box.x + box.w <= 4 && box.y + box.h <= 20;
}
}  // namespace

static bool ValidateCards(const cJSON* cards, std::string& error, bool legacy) {
    error = "Проверьте список карточек HA (до 20 без повторов)";
    if (!cJSON_IsArray(cards) || cJSON_GetArraySize(cards) > kCards)
        return false;
    bool occupied[20][4] = {};
    std::vector<std::string> ids;
    const cJSON* card;
    cJSON_ArrayForEach (card, cards) {
        auto id = cJSON_GetObjectItemCaseSensitive(card, "id");
        auto name = cJSON_GetObjectItemCaseSensitive(card, "name");
        auto icon = cJSON_GetObjectItemCaseSensitive(card, "icon");
        if (icon && (!cJSON_IsNumber(icon) || icon->valuedouble != icon->valueint ||
                     icon->valueint < 1 || icon->valueint > kIconCount))
            return false;
        if (!cJSON_IsObject(card) ||
            cJSON_GetArraySize(card) !=
                (cJSON_GetObjectItemCaseSensitive(card, "box") ? 3 : 2) + (icon ? 1 : 0) ||
            !cJSON_IsString(id) || !cJSON_IsString(name) || !ValidId(id->valuestring) ||
            std::find(ids.begin(), ids.end(), id->valuestring) != ids.end())
            return false;
        Box box;
        if (!ReadBox(card, ids.size(), box) ||
            (!legacy && (!cJSON_GetObjectItemCaseSensitive(card, "box") || box.y + box.h > 5))) {
            error = "Некорректная позиция или размер плитки";
            return false;
        }
        for (int y = box.y; y < box.y + box.h; ++y) {
            for (int x = box.x; x < box.x + box.w; ++x) {
                if (occupied[y][x]) {
                    error = "Плитки перекрываются";
                    return false;
                }
                occupied[y][x] = true;
            }
        }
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

bool ValidateDashboard(const cJSON* layout, std::string& error) {
    if (cJSON_IsArray(layout))
        return ValidateCards(layout, error, true);
    auto* pages = cJSON_GetObjectItemCaseSensitive(layout, "pages");
    error = "Нужно от 1 до 8 панелей";
    if (!cJSON_IsObject(layout) || cJSON_GetArraySize(layout) != 1 || !cJSON_IsArray(pages) ||
        !pages->child || cJSON_GetArraySize(pages) > 8)
        return false;
    const cJSON* page;
    cJSON_ArrayForEach (page, pages) {
        auto* title = cJSON_GetObjectItemCaseSensitive(page, "title");
        error = "Укажите название панели (до 48 байт)";
        if (!cJSON_IsObject(page) || cJSON_GetArraySize(page) != 2 || !cJSON_IsString(title))
            return false;
        std::string name = title->valuestring;
        if (name.find_first_not_of(' ') == std::string::npos || name.size() > 48 ||
            std::any_of(name.begin(), name.end(), [](unsigned char c) { return c < 32; }))
            return false;
        if (!ValidateCards(cJSON_GetObjectItemCaseSensitive(page, "cards"), error, false))
            return false;
    }
    return true;
}

namespace {
// Project just the fields the terminal needs on HA. A full /api/states
// response including attributes and histories can exceed the board's RAM.
CJsonUniquePtr Render(const std::string& source, int limit, std::string& error,
                      bool dashboard = false) {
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
    // Retry only this read-only template, never the preceding service action
    // or the catalog request running on the panel server.
    for (int attempt = 0;; ++attempt) {
        bool retry = false;
        reply.clear();
        error.clear();
        if (Request("/api/template", json.get(), &reply, &error, dashboard ? &retry : nullptr))
            break;
        if (!retry || attempt != 0)
            return {};
        vTaskDelay(pdMS_TO_TICKS(800));
    }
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

bool Update(Panel& panelInfo, const std::string& toggle, std::vector<Entity>& result,
            std::string& error) {
    CJsonUniquePtr layout(cJSON_Parse(panel::PanelStorage::GetInstance().GetHaDashboard().c_str()));
    if (!ValidateDashboard(layout.get(), error))
        return false;
    auto* cards = layout.get();
    if (auto* pages = cJSON_GetObjectItemCaseSensitive(layout.get(), "pages")) {
        panelInfo.count = cJSON_GetArraySize(pages);
        if (panelInfo.index >= panelInfo.count)
            panelInfo.index = 0;
        auto* page = cJSON_GetArrayItem(pages, panelInfo.index);
        panelInfo.title = cJSON_GetObjectItemCaseSensitive(page, "title")->valuestring;
        cards = cJSON_GetObjectItemCaseSensitive(page, "cards");
    } else
        panelInfo = Panel{};

    if (!cards->child)
        return true;
    std::string ids;
    const cJSON* card;
    bool allowed = false;
    cJSON_ArrayForEach (card, cards) {
        std::string id = cJSON_GetObjectItemCaseSensitive(card, "id")->valuestring;
        if (!ids.empty())
            ids += ",";
        ids += "'" + id + "'";
        allowed |= toggle == id && (IsToggleable(id) || IsButton(id));
    }
    if (!toggle.empty()) {
        if (!allowed) {
            error = "Карточка изменилась";
            return false;
        }
        if (!Request("/api/services/" + toggle.substr(0, toggle.find('.')) +
                         (IsButton(toggle) ? "/press" : "/toggle"),
                     "{\"entity_id\":\"" + toggle + "\"}", nullptr, &error))
            return false;
    }
    auto rows = Render("[{% for e in [" + ids + "] %}" + kFields, kCards, error, true);
    if (!rows)
        return false;
    if (cJSON_GetArraySize(rows.get()) != cJSON_GetArraySize(cards)) {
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
        auto& item = result.back();
        if (auto icon = cJSON_GetObjectItemCaseSensitive(card, "icon"))
            item.icon = icon->valueint;
        item.button = IsButton(id);
        if (item.button)
            item.can_toggle = state != "unavailable";
        ReadBox(card, result.size() - 1, item.box);
        card = card->next;
    }
    return true;
}

struct Job {
    unsigned version;
    Panel panel;
    std::string toggle;
};
void Worker(void* arg) {
    {
        std::unique_ptr<Job> job(static_cast<Job*>(arg));
        for (;;) {
            std::vector<Entity> entities;
            std::string error;
            bool ok = Update(job->panel, job->toggle, entities, error);
            std::lock_guard<std::mutex> lock(cache_mutex);
            if (revision != job->version) {
                // A save raced the request. Read the latest dashboard, never replay a toggle.
                job->version = revision;
                job->panel = current;
                job->toggle.clear();
                continue;
            }
            current = job->panel;
            busy = false;
            if (ok)
                cache = std::move(entities);
            message = !ok && !cache.empty() ? "Старые данные. " + error : error;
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
    current = Panel{};
    cache.clear();
    message.clear();
}

void RefreshAsync(const std::string& toggle_id) {
    std::lock_guard<std::mutex> lock(cache_mutex);
    if (busy)
        return;
    busy = true;
    auto job = new Job{revision, current, toggle_id};
    if (xTaskCreate(Worker, "ha_update", 8192, job, 2, nullptr) != pdPASS) {
        delete job;
        busy = false;
        message = "Недостаточно памяти";
    }
}

void ChangePanel(int delta) {
    {
        std::lock_guard<std::mutex> lock(cache_mutex);
        if (current.count < 2)
            return;
        current.index = (current.index + delta + current.count) % current.count;
        current.title = "...";
        ++revision;
        cache.clear();
        message.clear();
    }
    RefreshAsync();
}

std::vector<Entity> GetCachedEntities(std::string& status, Panel* page) {
    std::lock_guard<std::mutex> lock(cache_mutex);
    if (page)
        *page = current;
    status = busy && cache.empty() ? "Загрузка…" : message;
    return cache;
}
}  // namespace ha
