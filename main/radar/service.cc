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
#if __has_include("local_endpoint.h")
#include "local_endpoint.h"
#else
#define RADAR_STATE_URL ""
#endif

namespace radar {
namespace {
std::mutex guard;
Frame cache;
RefreshSchedule schedule;
unsigned revision = 0;

int64_t millisNow() { return esp_timer_get_time() / 1000; }

bool Fetch(Snapshot& out) {
    if (!RADAR_STATE_URL[0])
        return false;
    auto net = Board::GetInstance().GetNetwork();
    if (!net)
        return false;
    auto http = net->CreateHttp(0);
    if (!http)
        return false;
    http->SetTimeout(6000);
    http->SetHeader("Accept", "application/json");
    http->SetHeader("Cache-Control", "no-cache");
    if (!http->Open("GET", RADAR_STATE_URL))
        return false;
    auto status = http->GetStatusCode();
    constexpr size_t limit = 256 * 1024;
    if (status && *status == 200) {
        std::unique_ptr<char, decltype(&heap_caps_free)> body(
            static_cast<char*>(heap_caps_malloc(limit, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)),
            heap_caps_free);
        size_t length = 0;
        auto until = millisNow() + 8000;
        while (body && length < limit && millisNow() < until) {
            auto n = http->Read(body.get() + length, std::min<size_t>(2048, limit - length));
            if (!n || *n < 0)
                break;
            if (!*n) {
                http->Close();
                auto key = panel::PanelStorage::GetInstance().GetRadarDistrict();
                return Parse({body.get(), length}, out, time(nullptr), AreaIndex(key));
            }
            length += *n;
        }
    }
    http->Close();
    return false;
}
void Worker(void* arg) {
    {
        const auto version = static_cast<unsigned>(reinterpret_cast<uintptr_t>(arg));
        std::unique_ptr<Snapshot> data(new (std::nothrow) Snapshot{});
        bool ok = data && Fetch(*data);
        const bool fresh = ok && (data->alerts_ms || data->targets_ms);
        ESP_LOGI("Radar", "Refresh %s", fresh ? "OK" : "unavailable");
        std::lock_guard<std::mutex> lock(guard);
        schedule.Finish(millisNow(), fresh);
        if (version == revision) {
            cache.received = millisNow();
            if (ok)
                cache.data = *data;
            else
                cache.data.valid = false;
            ++cache.serial;
        }
    }
    vTaskDelete(nullptr);
}
}  // namespace
void DistrictChanged(int district) {
    std::lock_guard<std::mutex> lock(guard);
    ++revision;
    ++cache.serial;
    cache.data.valid = false;
    cache.data.district = district;
    cache.received = 0;
    schedule.Invalidate();
}
void Poll(Frame* frame, bool opening) {
    std::lock_guard<std::mutex> lock(guard);
    auto now = millisNow();
    if (RADAR_STATE_URL[0] && schedule.Begin(now, frame != nullptr, opening)) {
        auto* arg = reinterpret_cast<void*>(static_cast<uintptr_t>(revision));
        if (xTaskCreate(Worker, "radar", 12288, arg, 1, nullptr) != pdPASS) {
            schedule.Finish(now, false);
            cache.data.valid = false;
            cache.received = now;
            ++cache.serial;
        }
    }
    if (frame && frame->serial != cache.serial)
        *frame = cache;
}
}  // namespace radar
