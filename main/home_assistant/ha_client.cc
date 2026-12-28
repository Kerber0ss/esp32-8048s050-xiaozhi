#include "home_assistant/ha_client.h"
#include "diagnostics.h"

#include <algorithm>
#include <memory>
#include <mutex>

#ifdef ESP_PLATFORM
#include <esp_log.h>
#endif
#include <cJSON.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <http.h>
#include <network_interface.h>

#include "board.h"
#include "cjson_utils.h"
#include "device_clock.h"
#include "home_assistant/light_refresh.h"
#include "home_assistant/sumy_schedule.h"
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

bool PerformRequest(const std::string& path, const std::string& body, std::string* response,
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
    auto opened = http->Open(body.empty() ? "GET" : "POST", url);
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
        if (*n < 0 || response->size() + *n > (body.empty() ? 24576u : 65536u)) {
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

bool Request(const std::string& path, const std::string& body, std::string* response,
             std::string* error, bool* retry = nullptr) {
    bool ok = PerformRequest(path, body, response, error, retry);
    if (!ok)
        diagnostics::Record(diagnostics::HaError);
    return ok;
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

namespace {
struct Meter {
    const char* key;
    const char* label;
    int icon;
};
constexpr Meter meters[] = {{"grid", "Сеть", 4},
                            {"voltage", "Напряжение", 3},
                            {"load", "Дом", 5},
                            {"soc", "Заряд АКБ", 2},
                            {"battery", "Мощность АКБ", 2},
                            {"inverter", "Инвертор", 4},
                            {"runtime", "Автономность", 10},
                            {"import", "Мощность сети", 4},
                            {"outputVoltage", "Выход инвертора", 3},
                            {"batteryVoltage", "Напряжение АКБ", 2},
                            {"temperature", "Температура АКБ", 1},
                            {"today", "За сегодня", 5},
                            {"reserve", "Резерв", 2}};
bool ValidMeters(const cJSON* config) {
    if (!cJSON_IsObject(config))
        return false;
    const cJSON* item;
    cJSON_ArrayForEach (item, config) {
        if (!cJSON_IsString(item) || !item->string ||
            cJSON_GetObjectItemCaseSensitive(config, item->string) != item)
            return false;
        std::string id = item->valuestring, key = item->string;
        if (key == "queue") {
            if (!sumy::ValidQueue(id))
                return false;
            continue;
        }
        if (!ValidId(id) || std::none_of(std::begin(meters), std::end(meters),
                                         [&](auto& m) { return key == m.key; }))
            return false;
        if (key == "grid" ? !id.starts_with("binary_sensor.")
                          : !(id.starts_with("sensor.") || id.starts_with("binary_sensor.")))
            return false;
    }
    return true;
}
}  // namespace

bool ValidateDashboard(const cJSON* layout, std::string& error) {
    if (cJSON_IsArray(layout))
        return ValidateCards(layout, error, true);
    auto* pages = cJSON_GetObjectItemCaseSensitive(layout, "pages");
    auto* power = cJSON_GetObjectItemCaseSensitive(layout, "energy");
    if (power && !ValidMeters(power)) {
        error = "Проверьте источники энергии и графика";
        return false;
    }
    error = "Нужно от 1 до 8 панелей";
    if (!cJSON_IsObject(layout) || cJSON_GetArraySize(layout) != (power ? 2 : 1) ||
        !cJSON_IsArray(pages) || !pages->child || cJSON_GetArraySize(pages) > 8)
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

// A separate client keeps HA credentials off the public schedule endpoint.
bool ReadSumy(const std::string& queue, time_t now, sumy::Schedule& schedule) {
    auto* network = Board::GetInstance().GetNetwork();
    if (!network)
        return false;
    auto http = network->CreateHttp(0);
    if (!http)
        return false;
    http->SetTimeout(9000);
    http->SetHeader("Accept", "application/json");
    http->SetHeader("Accept-Encoding", "identity");
    http->SetHeader("Content-Type", "application/x-www-form-urlencoded");
    http->SetContent("cherga=" + queue + "&mobile_v=true");
    if (!http->Open("POST",
                    "https://sm.e-svitlo.com.ua/ip_cabinet/restfull_api/improvise/api_main/"
                    "get_user_disconnections_image_api.json"))
        return false;
    auto status = http->GetStatusCode();
    bool ok = status && *status == 200;
    std::string body;
    char buffer[768];
    while (ok) {
        auto n = http->Read(buffer, sizeof(buffer));
        if (!n || *n < 0 || body.size() + *n > 24576) {
            ok = false;
            break;
        }
        if (!*n)
            break;
        body.append(buffer, *n);
    }
    http->Close();
    if (!ok)
        return false;
    CJsonUniquePtr data(cJSON_Parse(body.c_str()));
    return schedule.Parse(data.get(), queue, now);
}

void LoadSumy(const std::string& queue, time_t now, Timeline& graph) {
    graph.notice = "Суми · " + queue + " · ";
    if (std::string(device_clock::GetTimezone()) != "Europe/Kyiv") {
        graph.notice += "выберите Europe/Kyiv";
        return;
    }
    sumy::Schedule plan;
    if (!ReadSumy(queue, now, plan)) {
        graph.notice += "график недоступен";
        graph.plan_failed = true;
        return;
    }
    graph.has_plan = true;
    graph.tomorrow_published = plan.tomorrow.published;
    graph.today = std::move(plan.today.outages);
    graph.tomorrow = std::move(plan.tomorrow.outages);
    graph.notice += !plan.today.published ? "нет плана на сегодня"
                    : graph.today.empty() ? "сегодня без плановых отключений"
                                          : "план на сегодня";
    if (!plan.tomorrow.published)
        graph.notice += " · завтра нет данных";
    else if (graph.tomorrow.empty())
        graph.notice += " · завтра без отключений";
}

// Derive upcoming transitions locally even if the cached plan is an hour old.
void AddNextTransitions(const Timeline& graph, std::vector<Entity>& result) {
    int off = -1, on = -1;
    auto consider = [&](const std::vector<Span>& slots, int offset) {
        for (auto slot : slots) {
            int a = offset + slot.start, b = offset + slot.end;
            if (a > graph.minute && off < 0 &&
                !(a == 1440 && !graph.today.empty() && graph.today.back().end == 1440))
                off = a;
            if (b > graph.minute && on < 0)
                on = b;
        }
    };
    consider(graph.today, 0);
    consider(graph.tomorrow, 1440);
    if (on == 1440 && !graph.tomorrow.empty() && graph.tomorrow.front().start == 0)
        on += graph.tomorrow.front().end;
    if (on == 2880 || (on == 1440 && !graph.tomorrow_published))
        on = -1;
    auto add = [&](const char* name, int at) {
        char text[32]{};
        if (at >= 0)
            snprintf(text, sizeof(text), "%s%02d:%02d", at >= 1440 ? "Завтра " : "", at / 60 % 24,
                     at % 60);
        result.push_back({"", name, at >= 0 ? text : "Нет данных", false, {}, false, 0});
    };
    add("Отключение", off);
    add("Включение", on);
}

void LoadTimeline(const cJSON* config, Timeline& graph, bool grid_ok) {
    auto now = time(nullptr);
    if (now < 1735689600) {
        graph.notice = "Нет точного времени";
        return;
    }
    graph.minute = Minute(now);
    std::string queue = Field(config, "queue"), grid = Field(config, "grid");
    if (!queue.empty())
        LoadSumy(queue, now, graph);
    else
        graph.notice = "Выберите очередь в веб-панели HA";
    if (grid.empty())
        return;
    if (!grid_ok) {
        graph.history_failed = true;
        graph.notice += " · нет связи с HA";
        return;
    }
    std::string body, err;
    auto path = "/api/history/period/" + Utc(Midnight(now, 0)) + "?filter_entity_id=" + grid +
                "&end_time=" + Utc(now) + "&minimal_response&no_attributes";
    if (Request(path, "", &body, &err)) {
        CJsonUniquePtr data(cJSON_Parse(body.c_str()));
        if (cJSON_IsArray(data.get()) && cJSON_GetArraySize(data.get()) == 1 &&
            graph.ParseHistory(cJSON_GetArrayItem(data.get(), 0), now))
            return;
    }
    graph.history_failed = true;
    graph.actual.clear();
    graph.notice += " · нет истории";
}

bool Power(Panel& page, const cJSON* config, std::vector<Entity>& result, std::string& error) {
    bool light = page.view == View::Light;

    page.timeline = {};
    std::string ids;
    for (const auto& m : meters) {
        std::string key = m.key, id = Field(config, m.key);
        if (id.empty() || (light && key != "grid"))
            continue;
        if (!ids.empty())
            ids += ",";
        ids += "'" + id + "'";
        int i = result.size();
        result.push_back({id, m.label, "", false, {i % 2 * 2, i / 2, 2, 1}, false, m.icon, m.key});
    }
    if (ids.empty() && !light) {
        error = "Выберите источники в веб-панели HA";
        return true;
    }
    if (!ids.empty()) {
        auto rows = Render(
            "[{% for e in [" + ids +
                "] %}{{ [e, (states[e].last_changed.isoformat() if e.startswith('binary_sensor.') "
                "and states(e) in ['on','off'] else (state_attr(e,'unit_of_measurement') or "
                "''))|string, states(e)] "
                "| to_json }}{% if not loop.last %},{% endif %}{% endfor %}]",
            kCards, error, true);
        if (!rows && light) {
            result.front().state = "Нет данных";
            LoadTimeline(config, page.timeline, false);
            error = page.timeline.notice;
            return true;
        }
        if (!rows)
            return false;
        error = "Неполный ответ HA";
        if (cJSON_GetArraySize(rows.get()) != int(result.size()))
            return false;
        int i = 0;
        for (auto& item : result) {
            auto* row = cJSON_GetArrayItem(rows.get(), i++);
            if (item.entity_id != cJSON_GetArrayItem(row, 0)->valuestring)
                return false;
            std::string unit = cJSON_GetArrayItem(row, 1)->valuestring,
                        v = cJSON_GetArrayItem(row, 2)->valuestring;
            if (v.size() > 80 || unit.size() > 40)
                return false;
            if (v == "unavailable" || v == "unknown" || v.empty())
                item.state = "Нет данных";
            else if (item.entity_id.starts_with("binary_sensor.")) {
                item.state = v == "on" ? "Есть" : v == "off" ? "Нет" : "Нет данных";
                if (light && item.entity_id == Field(config, "grid") && (v == "on" || v == "off")) {
                    auto changed = Instant(unit.c_str());
                    auto now = time(nullptr);
                    if (changed && changed <= now) {
                        tm local{};
                        localtime_r(&changed, &local);
                        char buf[24]{};
                        strftime(buf, sizeof(buf), "%d.%m %H:%M", &local);
                        page.timeline.grid_since =
                            std::string(v == "on" ? "Сеть с " : "Нет сети с ") + buf;
                        if (v == "off") {
                            auto mins = (now - changed) / 60;
                            page.timeline.grid_since += " · " + std::to_string(mins / 60) + " ч " +
                                                        std::to_string(mins % 60) + " мин";
                        }
                    }
                }
            } else
                item.state = v + (unit.empty() ? "" : " " + unit);
        }
    }
    if (light)
        LoadTimeline(config, page.timeline, true);
    error = page.timeline.notice;
    return true;
}

bool Update(Panel& panelInfo, const std::string& toggle, std::vector<Entity>& result,
            std::string& error) {
    CJsonUniquePtr layout(cJSON_Parse(panel::PanelStorage::GetInstance().GetHaDashboard().c_str()));
    if (!ValidateDashboard(layout.get(), error))
        return false;
    if (panelInfo.view != View::Home)
        return Power(panelInfo, cJSON_GetObjectItemCaseSensitive(layout.get(), "energy"), result,
                     error);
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

// Navigation never owns this snapshot. Only HA configuration changes invalidate it.
struct LightSnapshot {
    Timeline timeline;
    std::vector<Entity> entities;
    std::string status;
    time_t day = 0, day_end = 0;
};
LightSnapshot light_cache;
LightRefresh light_refresh;
unsigned light_version = 0;

void LightWorker(void* arg) {
    {
        const unsigned version = static_cast<unsigned>(reinterpret_cast<uintptr_t>(arg));
        Panel page;
        page.view = View::Light;
        LightSnapshot next;
        const auto started = time(nullptr);
        next.day = Midnight(started, 0);
        next.day_end = Midnight(started, 1);
        const bool ok = panel::PanelStorage::GetInstance().GetModules().home_assistant &&
                        Update(page, {}, next.entities, next.status);
        auto& graph = page.timeline;
        const bool complete =
            ok && !graph.plan_failed && !graph.history_failed && graph.minute >= 0;
        tm local{};
        localtime_r(&started, &local);
        char stamp[16]{};
        strftime(stamp, sizeof(stamp), "%H:%M", &local);
        std::lock_guard<std::mutex> lock(cache_mutex);
        if (version != light_version) {
            light_refresh.running = false;
        } else {
            light_refresh.Finish(complete);
            const bool same_day = next.day == light_cache.day;
            if (ok && graph.minute >= 0) {
                bool stale = false;
                if (same_day && graph.plan_failed && light_cache.timeline.has_plan) {
                    graph.today = std::move(light_cache.timeline.today);
                    graph.tomorrow = std::move(light_cache.timeline.tomorrow);
                    graph.tomorrow_published = light_cache.timeline.tomorrow_published;
                    graph.has_plan = true;
                    stale = true;
                }
                if (same_day && graph.history_failed && !light_cache.timeline.actual.empty()) {
                    graph.actual = std::move(light_cache.timeline.actual);
                    stale = true;
                }
                next.status =
                    (stale ? std::string("Часть данных устарела · ") : std::string(stamp) + " · ") +
                    next.status;
                next.timeline = std::move(graph);
                light_cache = std::move(next);
            } else if (same_day) {
                light_cache.status = "Данные устарели · " + next.status;
            } else {
                light_cache = {};
                light_cache.status = next.status;
            }
#ifdef ESP_PLATFORM
            ESP_LOGI("Svitlo", "Snapshot %s, plan=%d, history=%u",
                     complete ? "ready" : "incomplete", light_cache.timeline.has_plan,
                     static_cast<unsigned>(light_cache.timeline.actual.size()));
#endif
        }
    }
    vTaskDelete(nullptr);
}

void StartLightLocked(bool opening, bool force) {
    if (!light_refresh.Begin(time(nullptr), opening, force))
        return;
    if (xTaskCreate(LightWorker, "ha_light", 10240,
                    reinterpret_cast<void*>(static_cast<uintptr_t>(light_version)), 1,
                    nullptr) != pdPASS) {
        light_refresh.Finish(false);
        light_cache.status = "Недостаточно памяти";
    }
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
                if (current.view == View::Light) {
                    busy = false;
                    break;
                }
                job->version = revision;
                job->panel = current;
                job->toggle.clear();
                continue;
            }
            if (ok)
                current = std::move(job->panel);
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
    ++light_version;
    light_refresh.Reset();
    light_cache = {};
    auto view = current.view;
    current = Panel{};
    current.view = view;
    cache.clear();
    message.clear();
}

void PollLight() {
    std::lock_guard<std::mutex> lock(cache_mutex);
    if (!busy)
        StartLightLocked(false, false);
}

void RefreshAsync(const std::string& toggle_id, bool force) {
    std::lock_guard<std::mutex> lock(cache_mutex);
    if (current.view == View::Light) {
        StartLightLocked(true, force);
        return;
    }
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

void SelectView(View view) {
    {
        std::lock_guard<std::mutex> lock(cache_mutex);
        if (current.view == view)
            return;
        current.view = view;
        current.timeline = {};
        ++revision;
        cache.clear();
        message.clear();
    }
    RefreshAsync();
}

void ChangePanel(int delta) {
    {
        std::lock_guard<std::mutex> lock(cache_mutex);
        if (current.view != View::Home || current.count < 2)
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
    if (current.view == View::Light) {
        const auto now = time(nullptr);
        if (!light_cache.day || now < light_cache.day || now >= light_cache.day_end) {
            status =
                light_cache.day || light_cache.status.empty() ? "Загрузка…" : light_cache.status;
            return {};
        }
        status = light_cache.status;
        auto rows = light_cache.entities;
        auto& graph = light_cache.timeline;
        graph.minute = Minute(now);
        if (page)
            page->timeline = graph;
        if (graph.has_plan)
            AddNextTransitions(graph, rows);
        return rows;
    }
    status = busy && cache.empty() ? "Загрузка…" : message;
    return cache;
}
}  // namespace ha
