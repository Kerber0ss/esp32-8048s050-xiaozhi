#include "service.h"
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <http.h>
#include <network_interface.h>
#include <algorithm>
#include <ctime>
#include <memory>
#include <mutex>
#include "board.h"
#include "panel/panel_storage.h"
namespace radar {
namespace {
std::mutex guard;
Frame cache;
RefreshSchedule schedule;
unsigned revision = 0;

int64_t millisNow() { return esp_timer_get_time() / 1000; }

bool Fetch(Http& http, Feed feed, Snapshot& out) {
    const char* url = feed == Feed::Alerts ? "https://neptun.in.ua/api/v1/alerts"
                                           : "https://neptun.in.ua/api/v1/threats";
    http.SetTimeout(12000);
    http.SetHeader("Accept", "application/json");
    http.SetHeader("Accept-Encoding", "identity");
    if (!http.Open("GET", url))
        return false;
    auto status = http.GetStatusCode();
    ESP_LOGI("Radar", "NEPTUN %s HTTP %d", feed == Feed::Alerts ? "alerts" : "threats",
             status ? int(*status) : 0);
    constexpr size_t limit = 256 * 1024;
    if (status && *status == 200) {
        std::unique_ptr<char, decltype(&heap_caps_free)> body(
            static_cast<char*>(heap_caps_malloc(limit, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)),
            heap_caps_free);
        size_t length = 0;
        auto until = millisNow() + 16000;
        while (body && length < limit && millisNow() < until) {
            auto n = http.Read(body.get() + length, std::min<size_t>(2048, limit - length));
            if (!n || *n < 0)
                break;
            if (!*n) {
                return Parse(feed, {body.get(), length}, out, time(nullptr));
            }
            length += *n;
        }
    }
    return false;
}
void Worker(void* arg) {
    {
        const auto version = static_cast<unsigned>(reinterpret_cast<uintptr_t>(arg));
        std::unique_ptr<Snapshot> data(new (std::nothrow) Snapshot{});
        if (data)
            data->district = AreaIndex(panel::PanelStorage::GetInstance().GetRadarDistrict());
        auto* net = Board::GetInstance().GetNetwork();
        auto http = net ? net->CreateHttp(0) : nullptr;
        bool ok = false;
        if (data && http) {
            // Reuse one TLS session, never run two downloads in parallel.
            http->SetKeepAlive(true);
            for (auto feed : {Feed::Alerts, Feed::Threats}) {
                if (!Fetch(*http, feed, *data)) {
                    http->Close();
                    continue;
                }
                std::lock_guard<std::mutex> lock(guard);
                if (version != revision)
                    break;
                cache.Publish(feed, *data, millisNow());
                ok = true;
            }
            http->Close();
        }
        ESP_LOGI("Radar", "Refresh %s", ok ? "OK" : "unavailable");
        std::lock_guard<std::mutex> lock(guard);
        schedule.Finish(millisNow(), ok);
        if (version == revision && !ok) {
            cache.Fail();
        }
    }
    vTaskDelete(nullptr);
}
}  // namespace
void DistrictChanged(int district) {
    std::lock_guard<std::mutex> lock(guard);
    ++revision;
    ++cache.serial;
    cache.failed = false;
    cache.data.valid = false;
    cache.data.alerts_ms = cache.data.targets_ms = 0;
    cache.data.district = district;
    cache.received = 0;
    schedule.Invalidate();
}
bool Poll(Frame* frame, bool force) {
    std::lock_guard<std::mutex> lock(guard);
    auto now = millisNow();
    if (schedule.Begin(now, frame != nullptr, force)) {
        auto* arg = reinterpret_cast<void*>(static_cast<uintptr_t>(revision));
        if (xTaskCreate(Worker, "radar", 12288, arg, 1, nullptr) != pdPASS) {
            schedule.Finish(now, false);
            cache.Fail();
        }
    }
    if (frame && frame->serial != cache.serial)
        *frame = cache;
    return schedule.busy || schedule.pending;
}
}  // namespace radar
