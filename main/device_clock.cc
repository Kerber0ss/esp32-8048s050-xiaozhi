#include "device_clock.h"

#include <esp_log.h>
#include <esp_netif.h>
#include <esp_netif_sntp.h>
#include <nvs.h>

#include <sys/time.h>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <ctime>

namespace device_clock {
namespace {

constexpr char kTag[] = "DeviceClock";
constexpr char kNamespace[] = "clock";
constexpr char kTimezoneKey[] = "timezone";
constexpr char kUtc[] = "UTC";
constexpr char kKyiv[] = "Europe/Kyiv";
// EU rule for Kyiv: EET (UTC+2) in winter, EEST (UTC+3) from the last Sunday
// of March to the last Sunday of October; both switches happen at 01:00 UTC.
constexpr char kKyivRule[] = "EET-2EEST,M3.5.0/3,M10.5.0/4";
// Timestamps accepted from the activation response, in milliseconds UTC.
constexpr int64_t kEarliestMs = 1735689600000ll;  // 2025-01-01T00:00:00Z
constexpr int64_t kLatestMs = 4102444800000ll;    // 2100-01-01T00:00:00Z

bool sntp_initialized = false;
std::atomic<bool> time_set{false};

bool ApplyTimezone(const char* timezone) {
    if (setenv("TZ", std::strcmp(timezone, kKyiv) == 0 ? kKyivRule : "UTC0", 1) != 0) {
        ESP_LOGE(kTag, "Failed to apply timezone");
        return false;
    }
    tzset();
    return true;
}

// Reads the stored timezone into out; false when NVS is unavailable or empty.
bool ReadStoredTimezone(char* out, size_t capacity) {
    nvs_handle_t handle;
    if (nvs_open(kNamespace, NVS_READONLY, &handle) != ESP_OK) {
        return false;
    }
    size_t size = capacity;
    const auto err = nvs_get_str(handle, kTimezoneKey, out, &size);
    nvs_close(handle);
    return err == ESP_OK;
}

// Check-and-set for the system clock. It runs on the TCPIP task through
// esp_netif_tcpip_exec(), serialized with the SNTP receiver that also sets
// the time, so a seed cannot roll back a sync that just completed.
bool SeedClockIfNeeded(double timestamp_ms) {
    if (!(timestamp_ms >= static_cast<double>(kEarliestMs) &&
          timestamp_ms < static_cast<double>(kLatestMs))) {
        return false;
    }
    // SNTP or an earlier seed wins; only an unset clock accepts a seed. The
    // timestamp is UTC, so the process timezone is applied separately.
    if (std::time(nullptr) >= kEarliestMs / 1000) {
        return false;
    }
    const auto milliseconds = static_cast<int64_t>(timestamp_ms);
    timeval tv{};
    tv.tv_sec = static_cast<time_t>(milliseconds / 1000);
    tv.tv_usec = static_cast<suseconds_t>((milliseconds % 1000) * 1000);
    if (settimeofday(&tv, nullptr) != 0) {
        ESP_LOGE(kTag, "Failed to seed system time from server_time");
        return false;
    }
    time_set.store(true, std::memory_order_relaxed);
    ESP_LOGI(kTag, "System time seeded from server_time (UTC)");
    return true;
}

struct SeedRequest {
    double timestamp_ms;
    bool seeded;
};

esp_err_t RunSeedRequest(void* context) {
    auto* request = static_cast<SeedRequest*>(context);
    request->seeded = SeedClockIfNeeded(request->timestamp_ms);
    return ESP_OK;
}

}  // namespace

bool IsValidTimezone(const char* timezone) {
    return timezone != nullptr &&
           (std::strcmp(timezone, kUtc) == 0 || std::strcmp(timezone, kKyiv) == 0);
}

const char* GetTimezone() {
    char stored[sizeof(kKyiv)] = {};
    if (ReadStoredTimezone(stored, sizeof(stored)) && IsValidTimezone(stored)) {
        return std::strcmp(stored, kKyiv) == 0 ? kKyiv : kUtc;
    }
    return kUtc;
}

esp_err_t SetTimezone(const char* timezone) {
    if (!IsValidTimezone(timezone)) {
        return ESP_ERR_INVALID_ARG;
    }
    char stored[sizeof(kKyiv)] = {};
    if (ReadStoredTimezone(stored, sizeof(stored)) && std::strcmp(stored, timezone) == 0) {
        // Already stored; keep the running timezone consistent anyway.
        if (!ApplyTimezone(timezone)) {
            return ESP_ERR_NO_MEM;
        }
        return ESP_OK;
    }

    const char* previous = GetTimezone();
    nvs_handle_t handle;
    auto err = nvs_open(kNamespace, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        return err;
    }
    if (!ApplyTimezone(timezone)) {
        nvs_close(handle);
        return ESP_ERR_NO_MEM;
    }
    err = nvs_set_str(handle, kTimezoneKey, timezone);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    if (err != ESP_OK) {
        // Persisting failed; fall back to the previous timezone instead of
        // leaving the running clock on an unsaved value.
        ApplyTimezone(previous);
    }
    return err;
}

bool IsTimeSet() { return time_set.load(std::memory_order_relaxed); }

bool SeedFromServerTime(double timestamp_ms) {
    SeedRequest request{timestamp_ms, false};
    if (esp_netif_tcpip_exec(RunSeedRequest, &request) != ESP_OK) {
        ESP_LOGE(kTag, "Failed to schedule the clock seed on the TCPIP task");
        return false;
    }
    return request.seeded;
}

void Init() { ApplyTimezone(GetTimezone()); }

void NetworkConnected() {
    if (sntp_initialized) {
        // Reconnect after a link loss: restart SNTP so the retry backoff
        // resets and a fresh request goes out immediately. The lwIP SNTP
        // service keeps retrying between disconnects, so it stays registered.
        const auto err = esp_netif_sntp_start();
        if (err != ESP_OK) {
            ESP_LOGW(kTag, "SNTP restart failed: %s", esp_err_to_name(err));
        }
        return;
    }
    esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    config.wait_for_sync = false;
    config.sync_cb = [](struct timeval*) {
        time_set.store(true, std::memory_order_relaxed);
        ESP_LOGI(kTag, "Time synchronized via SNTP");
    };
    const auto err = esp_netif_sntp_init(&config);
    sntp_initialized = err == ESP_OK;
    if (!sntp_initialized) {
        ESP_LOGW(kTag, "SNTP init failed: %s", esp_err_to_name(err));
    }
}

}  // namespace device_clock
