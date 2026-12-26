#include "service.h"
#include <esp_heap_caps.h>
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
bool busy = false;
unsigned revision = 0;
int64_t next_request = 0;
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
void Worker(void*) {
    {
        unsigned version;
        {
            std::lock_guard<std::mutex> lock(guard);
            version = revision;
        }
        std::unique_ptr<Snapshot> data(new (std::nothrow) Snapshot{});
        bool ok = data && Fetch(*data);
        std::lock_guard<std::mutex> lock(guard);
        if (version == revision) {
            cache.received = millisNow();
            if (ok)
                cache.data = *data;
            else
                cache.data.valid = false;
            ++cache.serial;
            if (!ok || (!data->alerts_ms && !data->targets_ms))
                next_request = cache.received + 30000;
        }
        busy = false;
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
    next_request = 0;
}
void Poll(Frame& frame) {
    std::lock_guard<std::mutex> lock(guard);
    if (frame.serial != cache.serial)
        frame = cache;
    auto now = millisNow();
    if (!busy && now >= next_request) {
        busy = true;
        next_request = now + 15000;
        if (xTaskCreate(Worker, "radar", 12288, nullptr, 1, nullptr) != pdPASS) {
            busy = false;
            next_request = now + 30000;
            cache.data.valid = false;
            ++cache.serial;
        }
    }
}
}  // namespace radar
