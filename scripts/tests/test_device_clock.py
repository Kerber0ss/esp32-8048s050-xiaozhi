"""Host tests for the device clock: timezone persistence, DST rules, time seeding.

Compiles main/device_clock.cc against small stubs for the ESP-IDF headers it
uses (esp_err, esp_log, esp_netif_sntp, nvs) and runs each scenario in its own
process, selected by name, so the module-level state starts fresh per case.
"""

import os
import shlex
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

ESP_ERR_H = r"""
#pragma once
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL 0x101
#define ESP_ERR_NO_MEM 0x103
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_NVS_NOT_FOUND 0x105
#define ESP_ERR_NVS_NO_FREE_PAGES 0x106
#define ESP_ERR_NVS_NOT_ENOUGH_SPACE 0x107
#ifdef __cplusplus
const char* esp_err_to_name(esp_err_t err);
#endif
"""

ESP_LOG_H = r"""
#pragma once
// The stubs consume `tag` so the module's log tag is not reported unused.
#define ESP_LOGE(tag, format, ...) ((void)(tag))
#define ESP_LOGW(tag, format, ...) ((void)(tag))
#define ESP_LOGI(tag, format, ...) ((void)(tag))
#define ESP_LOGD(tag, format, ...) ((void)(tag))
"""

ESP_NETIF_H = r"""
#pragma once
#include "esp_err.h"
typedef esp_err_t (*esp_netif_callback_fn)(void* ctx);
esp_err_t esp_netif_tcpip_exec(esp_netif_callback_fn fn, void* ctx);
"""

ESP_NETIF_SNTP_H = r"""
#pragma once
#include <stdbool.h>
#include <sys/time.h>
#include "esp_err.h"
typedef struct {
    bool wait_for_sync;
    bool start;
    void (*sync_cb)(struct timeval*);
    const char* servers[1];
} esp_sntp_config_t;
#define ESP_NETIF_SNTP_DEFAULT_CONFIG(server) \
    { .wait_for_sync = true, .start = true, .sync_cb = nullptr, .servers = { server } }
esp_err_t esp_netif_sntp_init(const esp_sntp_config_t* config);
esp_err_t esp_netif_sntp_start(void);
void esp_netif_sntp_deinit(void);
"""

NVS_H = r"""
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
typedef uint32_t nvs_handle_t;
typedef enum { NVS_READONLY = 0, NVS_READWRITE = 1 } nvs_open_mode_t;
esp_err_t nvs_open(const char* ns, nvs_open_mode_t mode, nvs_handle_t* out);
esp_err_t nvs_get_str(nvs_handle_t handle, const char* key, char* out, size_t* size);
esp_err_t nvs_set_str(nvs_handle_t handle, const char* key, const char* value);
esp_err_t nvs_commit(nvs_handle_t handle);
esp_err_t nvs_close(nvs_handle_t handle);
"""

DRIVER = r"""
#include "device_clock.h"

#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "nvs.h"

#include <cassert>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <iostream>
#include <map>
#include <string>
#include <sys/time.h>

// ---- fake NVS ----
static std::map<std::string, std::string> g_nvs_store;
static bool g_nvs_open_fail = false;
static bool g_nvs_set_fail = false;
static bool g_nvs_commit_fail = false;

esp_err_t nvs_open(const char*, nvs_open_mode_t, nvs_handle_t* out) {
    if (g_nvs_open_fail) {
        return ESP_FAIL;
    }
    *out = 1;
    return ESP_OK;
}

esp_err_t nvs_get_str(nvs_handle_t, const char* key, char* out, size_t* size) {
    const auto it = g_nvs_store.find(key);
    if (it == g_nvs_store.end()) {
        return ESP_ERR_NVS_NOT_FOUND;
    }
    if (it->second.size() + 1 > *size) {
        *size = it->second.size() + 1;
        return ESP_ERR_NVS_NOT_ENOUGH_SPACE;
    }
    std::memcpy(out, it->second.data(), it->second.size() + 1);
    *size = it->second.size() + 1;
    return ESP_OK;
}

esp_err_t nvs_set_str(nvs_handle_t, const char* key, const char* value) {
    if (g_nvs_set_fail) {
        return ESP_ERR_NVS_NO_FREE_PAGES;
    }
    g_nvs_store[key] = value;
    return ESP_OK;
}

esp_err_t nvs_commit(nvs_handle_t) {
    return g_nvs_commit_fail ? ESP_ERR_NVS_NO_FREE_PAGES : ESP_OK;
}

esp_err_t nvs_close(nvs_handle_t) {
    return ESP_OK;
}

// ---- fake SNTP ----
static esp_sntp_config_t g_sntp_config;
static int g_sntp_init_calls = 0;
static int g_sntp_start_calls = 0;
static esp_err_t g_sntp_init_result = ESP_OK;

esp_err_t esp_netif_sntp_init(const esp_sntp_config_t* config) {
    ++g_sntp_init_calls;
    g_sntp_config = *config;
    return g_sntp_init_result;
}

esp_err_t esp_netif_sntp_start() {
    ++g_sntp_start_calls;
    return ESP_OK;
}

void esp_netif_sntp_deinit() {}

// Runs the callback inline, like the real TCPIP dispatch would from another task.
static int g_tcpip_calls = 0;

esp_err_t esp_netif_tcpip_exec(esp_netif_callback_fn fn, void* ctx) {
    ++g_tcpip_calls;
    return fn(ctx);
}

const char* esp_err_to_name(esp_err_t err) {
    return err == ESP_OK ? "ESP_OK" : "ESP_ERR";
}

// ---- helpers ----
static void reset_state() {
    g_nvs_store.clear();
    g_nvs_open_fail = false;
    g_nvs_set_fail = false;
    g_nvs_commit_fail = false;
    g_sntp_init_calls = 0;
    g_sntp_start_calls = 0;
    g_tcpip_calls = 0;
    g_sntp_init_result = ESP_OK;
    std::memset(&g_sntp_config, 0, sizeof(g_sntp_config));
    const timeval zero{0, 0};
    settimeofday(&zero, nullptr);
    unsetenv("TZ");
    tzset();
}

// Local wall-clock hour for a UTC instant under the applied timezone.
static int local_hour(int year, int month, int day, int hour_utc, int minute_utc) {
    struct tm key{};
    key.tm_year = year - 1900;
    key.tm_mon = month - 1;
    key.tm_mday = day;
    key.tm_hour = hour_utc;
    key.tm_min = minute_utc;
    const time_t utc = timegm(&key);
    struct tm local{};
    localtime_r(&utc, &local);
    return local.tm_hour;
}

static constexpr char kKyivRule[] = "EET-2EEST,M3.5.0/3,M10.5.0/4";

static bool set_wall_time(time_t sec, suseconds_t usec) {
    timeval tv{sec, usec};
    return settimeofday(&tv, nullptr) == 0;
}

// True when the host allows changing the system clock (needs root on macOS).
static bool clock_writable() {
    struct timeval saved{};
    gettimeofday(&saved, nullptr);
    const bool ok = set_wall_time(1767225600, 0);
    set_wall_time(saved.tv_sec, saved.tv_usec);
    return ok;
}

// ---- cases ----
static void case_valid_timezones() {
    assert(device_clock::IsValidTimezone("UTC"));
    assert(device_clock::IsValidTimezone("Europe/Kyiv"));
    assert(!device_clock::IsValidTimezone("Europe/Moscow"));
    assert(!device_clock::IsValidTimezone("utc"));
    assert(!device_clock::IsValidTimezone("UTC "));
    assert(!device_clock::IsValidTimezone(""));
    assert(!device_clock::IsValidTimezone(nullptr));
}

static void case_nvs_roundtrip() {
    reset_state();
    // Empty NVS falls back to UTC without failing.
    assert(std::strcmp(device_clock::GetTimezone(), "UTC") == 0);
    device_clock::Init();
    assert(std::strcmp(getenv("TZ"), "UTC0") == 0);

    assert(device_clock::SetTimezone("Europe/Kyiv") == ESP_OK);
    assert(g_nvs_store["timezone"] == "Europe/Kyiv");
    assert(std::strcmp(device_clock::GetTimezone(), "Europe/Kyiv") == 0);
    assert(std::strcmp(getenv("TZ"), kKyivRule) == 0);

    // A reboot re-applies the stored timezone from NVS.
    assert(device_clock::SetTimezone("UTC") == ESP_OK);
    assert(std::strcmp(getenv("TZ"), "UTC0") == 0);
    assert(device_clock::SetTimezone("Europe/Kyiv") == ESP_OK);
    unsetenv("TZ");
    tzset();
    device_clock::Init();
    assert(std::strcmp(getenv("TZ"), kKyivRule) == 0);

    // A stored value outside the known set falls back to UTC.
    g_nvs_store["timezone"] = "Europe/Moscow";
    assert(std::strcmp(device_clock::GetTimezone(), "UTC") == 0);
}

static void case_invalid_value() {
    reset_state();
    device_clock::Init();
    assert(device_clock::SetTimezone("Europe/Kyiv") == ESP_OK);
    assert(device_clock::SetTimezone("Europe/Moscow") == ESP_ERR_INVALID_ARG);
    assert(device_clock::SetTimezone("") == ESP_ERR_INVALID_ARG);
    assert(device_clock::SetTimezone(nullptr) == ESP_ERR_INVALID_ARG);
    // Neither the store nor the running timezone changed.
    assert(g_nvs_store["timezone"] == "Europe/Kyiv");
    assert(std::strcmp(getenv("TZ"), kKyivRule) == 0);
}

static void case_nvs_errors() {
    reset_state();
    device_clock::Init();
    assert(device_clock::SetTimezone("Europe/Kyiv") == ESP_OK);

    // Write failure: the error is returned and the running timezone rolls back.
    g_nvs_set_fail = true;
    assert(device_clock::SetTimezone("UTC") == ESP_ERR_NVS_NO_FREE_PAGES);
    assert(std::strcmp(getenv("TZ"), kKyivRule) == 0);
    g_nvs_set_fail = false;

    // Commit failure: same rollback, no panic.
    g_nvs_commit_fail = true;
    assert(device_clock::SetTimezone("UTC") == ESP_ERR_NVS_NO_FREE_PAGES);
    assert(std::strcmp(getenv("TZ"), kKyivRule) == 0);
    g_nvs_commit_fail = false;

    // Open failure: reads default to UTC, writes return the error.
    g_nvs_open_fail = true;
    assert(std::strcmp(device_clock::GetTimezone(), "UTC") == 0);
    assert(device_clock::SetTimezone("UTC") == ESP_FAIL);
    assert(std::strcmp(getenv("TZ"), kKyivRule) == 0);
}

static void case_dst_rules() {
    reset_state();
    device_clock::SetTimezone("Europe/Kyiv");
    // Winter is EET (UTC+2), summer is EEST (UTC+3).
    assert(local_hour(2026, 1, 15, 12, 0) == 14);
    assert(local_hour(2026, 7, 1, 12, 0) == 15);
    // Spring switch: last Sunday of March 2026 at 01:00 UTC.
    assert(local_hour(2026, 3, 29, 0, 30) == 2);
    assert(local_hour(2026, 3, 29, 1, 30) == 4);
    // Autumn switch: last Sunday of October 2026 at 01:00 UTC.
    assert(local_hour(2026, 10, 25, 0, 30) == 3);
    assert(local_hour(2026, 10, 25, 1, 30) == 3);

    device_clock::SetTimezone("UTC");
    assert(local_hour(2026, 1, 15, 12, 0) == 12);
    assert(local_hour(2026, 7, 1, 12, 0) == 12);
}

static void case_seed_guard() {
    reset_state();
    assert(!device_clock::IsTimeSet());
    // Out-of-range and non-finite timestamps are rejected regardless of the clock.
    assert(!device_clock::SeedFromServerTime(1735689599999.0)); // 2024-12-31T23:59:59.999Z
    assert(!device_clock::SeedFromServerTime(4102444800000.0)); // 2100-01-01T00:00:00Z
    assert(!device_clock::SeedFromServerTime(std::nan("")));
    assert(!device_clock::IsTimeSet());

    // The host clock holds real time, so a seed must lose to it and never
    // roll a fresh clock back.
    struct timeval before{};
    gettimeofday(&before, nullptr);
    assert(before.tv_sec >= 1735689600);
    assert(!device_clock::SeedFromServerTime(1767225600000.0)); // 2026-01-01
    assert(!device_clock::SeedFromServerTime(1893456000000.0)); // 2030-01-01
    struct timeval after{};
    gettimeofday(&after, nullptr);
    assert(after.tv_sec == before.tv_sec);
    assert(!device_clock::IsTimeSet());
    // Every seed attempt goes through the TCPIP dispatch.
    assert(g_tcpip_calls > 0);
}

static void case_seed_effect() {
    if (!clock_writable()) {
        std::cout << "[skip] seeding an unset clock needs root for settimeofday\n";
        std::exit(77);
    }
    reset_state();
    assert(!device_clock::IsTimeSet());

    // A valid seed sets the UTC clock.
    assert(device_clock::SeedFromServerTime(1767225600000.0)); // 2026-01-01T00:00:00Z
    assert(std::time(nullptr) == 1767225600);
    assert(device_clock::IsTimeSet());

    // A fresh clock wins: later seeds never roll it back.
    assert(!device_clock::SeedFromServerTime(1893456000000.0)); // 2030-01-01
    assert(std::time(nullptr) == 1767225600);

    // Sub-second part of the timestamp is preserved.
    assert(set_wall_time(0, 0));
    assert(device_clock::SeedFromServerTime(1767225600123.0));
    struct timeval tv{};
    gettimeofday(&tv, nullptr);
    assert(tv.tv_sec == 1767225600);
    assert(tv.tv_usec == 123000);

    // The seed stores pure UTC; a local timezone is applied only when
    // displaying, never baked into the clock.
    device_clock::SetTimezone("Europe/Kyiv");
    struct tm local{};
    const time_t utc = 1767225600;
    localtime_r(&utc, &local);
    assert(local.tm_year == 126 && local.tm_mon == 0 && local.tm_mday == 1);
    assert(local.tm_hour == 2 && local.tm_min == 0); // EET +2, not +4
}

static void case_sntp_lifecycle() {
    reset_state();
    device_clock::Init();
    assert(!device_clock::IsTimeSet());

    // First connect starts SNTP without waiting for a reply.
    device_clock::NetworkConnected();
    assert(g_sntp_init_calls == 1);
    assert(g_sntp_start_calls == 0);
    assert(g_sntp_config.wait_for_sync == false);
    assert(g_sntp_config.sync_cb != nullptr);
    assert(std::strcmp(g_sntp_config.servers[0], "pool.ntp.org") == 0);

    // The sync callback marks the time as set.
    timeval tv{1767225600, 0};
    g_sntp_config.sync_cb(&tv);
    assert(device_clock::IsTimeSet());

    // Reconnects restart SNTP instead of initializing it a second time,
    // even when several connect events arrive (e.g. flapping links).
    device_clock::NetworkConnected();
    assert(g_sntp_init_calls == 1);
    assert(g_sntp_start_calls == 1);
    device_clock::NetworkConnected();
    assert(g_sntp_init_calls == 1);
    assert(g_sntp_start_calls == 2);
    assert(device_clock::IsTimeSet());
}

static void case_sntp_init_failure() {
    reset_state();
    g_sntp_init_result = ESP_ERR_NO_MEM;
    device_clock::NetworkConnected();
    assert(g_sntp_init_calls == 1);
    // The failure is not sticky: the next connect retries the init.
    device_clock::NetworkConnected();
    assert(g_sntp_init_calls == 2);
    assert(g_sntp_start_calls == 0);
}

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "usage: device_clock_test <case>\n";
        return 2;
    }
    const std::string name = argv[1];
    if (name == "valid_timezones") case_valid_timezones();
    else if (name == "nvs_roundtrip") case_nvs_roundtrip();
    else if (name == "invalid_value") case_invalid_value();
    else if (name == "nvs_errors") case_nvs_errors();
    else if (name == "dst_rules") case_dst_rules();
    else if (name == "seed_guard") case_seed_guard();
    else if (name == "seed_effect") case_seed_effect();
    else if (name == "sntp_lifecycle") case_sntp_lifecycle();
    else if (name == "sntp_init_failure") case_sntp_init_failure();
    else {
        std::cerr << "unknown case: " << name << "\n";
        return 2;
    }
    return 0;
}
"""

STUB_FILES = {
    "esp_err.h": ESP_ERR_H,
    "esp_log.h": ESP_LOG_H,
    "esp_netif.h": ESP_NETIF_H,
    "esp_netif_sntp.h": ESP_NETIF_SNTP_H,
    "nvs.h": NVS_H,
}


@unittest.skipUnless(shutil.which("c++"), "requires a host C++ compiler")
class DeviceClockTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.tmp.cleanup)
        directory = Path(cls.tmp.name)
        for name, content in STUB_FILES.items():
            (directory / name).write_text(content, encoding="utf-8")
        driver = directory / "device_clock_test.cc"
        driver.write_text(DRIVER, encoding="utf-8")
        cls.binary = directory / "device_clock_test"
        compiler = shlex.split(os.environ.get("CXX", "c++"))
        subprocess.run(
            compiler
            + [
                "-std=c++23",
                "-Wall",
                "-Wextra",
                "-Werror",
                f"-I{ROOT / 'main'}",
                f"-I{directory}",
                str(driver),
                str(ROOT / "main/device_clock.cc"),
                "-o",
                str(cls.binary),
            ],
            check=True,
        )

    def run_case(self, case):
        result = subprocess.run([str(self.binary), case], capture_output=True, text=True)
        if result.returncode == 77:
            self.skipTest(result.stderr.strip() or "case needs a writable system clock")
        if result.returncode != 0:
            self.fail(f"case {case} failed ({result.returncode}):\n{result.stderr}")

    def test_valid_timezones(self):
        self.run_case("valid_timezones")

    def test_nvs_roundtrip(self):
        self.run_case("nvs_roundtrip")

    def test_invalid_value(self):
        self.run_case("invalid_value")

    def test_nvs_errors(self):
        self.run_case("nvs_errors")

    def test_dst_rules(self):
        self.run_case("dst_rules")

    def test_seed_guard(self):
        self.run_case("seed_guard")

    def test_seed_effect(self):
        self.run_case("seed_effect")

    def test_sntp_lifecycle(self):
        self.run_case("sntp_lifecycle")

    def test_sntp_init_failure(self):
        self.run_case("sntp_init_failure")


if __name__ == "__main__":
    unittest.main()
