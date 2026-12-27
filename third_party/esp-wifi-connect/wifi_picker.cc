#include "wifi_picker.h"
#include <esp_timer.h>
#include <esp_wifi.h>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include "ssid_manager.h"
#include "wifi_station.h"

ESP_EVENT_DEFINE_BASE(PICKER_EVENT);
namespace {
using State = WifiPicker::State;
using Action = WifiPicker::Action;
struct Command {
    char name[33];
    char key[64];
};
std::mutex view_lock;
WifiPicker::View view;
std::atomic<bool> pending{false}, attached{false};
std::atomic<uint32_t> deadline{0};
uint32_t Now() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }
esp_event_handler_instance_t handler;
// Accessed exclusively from the ESP event loop while attached.
enum class Phase { Idle, Scan, Leaving, Trial, Aborting };
Phase phase = Phase::Idle;
State recovery = State::Ready;
Command candidate{};
std::string previous, previous_key;
std::vector<WifiPicker::Row> nearby;

void Finish() {
    phase = Phase::Idle;
    candidate = {};
    previous.clear();
    previous_key.clear();
    deadline = 0;
    pending = false;
}
}  // namespace

void WifiPicker::Attach(WifiStation* station) {
    attached = esp_event_handler_instance_register(PICKER_EVENT, ESP_EVENT_ANY_ID, Handle, station,
                                                   &handler) == ESP_OK;
}
void WifiPicker::Detach() {
    if (attached.exchange(false)) {
        esp_event_handler_instance_unregister(PICKER_EVENT, ESP_EVENT_ANY_ID, handler);
        Finish();
        nearby.clear();
        recovery = State::Ready;
    }
}

bool WifiPicker::Request(Action action, const std::string& name, const std::string& key) {
    if (!attached || action == Action::Timeout || name.size() > 32 || key.size() > 63 ||
        (action != Action::Scan && name.empty()) || (!key.empty() && key.size() < 8) ||
        pending.exchange(true))
        return false;
    Command cmd{};
    memcpy(cmd.name, name.data(), name.size());
    memcpy(cmd.key, key.data(), key.size());
    if (esp_event_post(PICKER_EVENT, int(action), &cmd, sizeof(cmd), 0) == ESP_OK)
        return true;
    pending = false;
    return false;
}

void WifiPicker::Tick() {
    auto due = deadline.load();
    if (due && int32_t(Now() - due) >= 0)
        esp_event_post(PICKER_EVENT, int(Action::Timeout), nullptr, 0, 0);
}

bool WifiPicker::Read(View& out) {
    std::lock_guard lock(view_lock);
    if (out.revision == view.revision)
        return false;
    out = view;
    return true;
}

void WifiPicker::Publish(WifiStation& s, State state) {
    auto rows = nearby;
    for (const auto& item : SsidManager::GetInstance().GetSsidList()) {
        auto it =
            std::find_if(rows.begin(), rows.end(), [&](auto& r) { return r.name == item.ssid; });
        if (it == rows.end()) {
            rows.push_back({item.ssid, 0, !item.password.empty(), true});
            it = rows.end() - 1;
        }
        it->saved = true;
        it->current = s.IsConnected() && s.ssid_ == it->name;
    }
    std::lock_guard lock(view_lock);
    view.rows = std::move(rows);
    view.state = state;
    ++view.revision;
}

bool WifiPicker::Connect(WifiStation& s, const std::string& name, const std::string& key) {
    wifi_config_t config{};
    if (name.empty() || name.size() > 32 || key.size() > 63)
        return false;
    memcpy(config.sta.ssid, name.data(), name.size());
    memcpy(config.sta.password, key.data(), key.size());
    config.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    config.sta.threshold.authmode = key.empty() ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA_PSK;
    config.sta.listen_interval = 10;
    s.ssid_ = name;
    s.password_ = key;
    s.reconnect_count_ = 0;
    if (s.on_connect_)
        s.on_connect_(name);
    return esp_wifi_set_config(WIFI_IF_STA, &config) == ESP_OK && esp_wifi_connect() == ESP_OK;
}

void WifiPicker::Restore(WifiStation& s, State error) {
    recovery = error;
    Publish(s, error);
    if (!Connect(s, previous, previous_key))
        s.StartScan();
    Finish();
}

void WifiPicker::Handle(void* arg, esp_event_base_t, int32_t id, void* data) {
    auto& s = *static_cast<WifiStation*>(arg);
    const auto action = Action(id);
    if (action == Action::Timeout) {
        const auto due = deadline.load();
        if (!due || int32_t(Now() - due) < 0)
            return;
        if (phase == Phase::Scan) {
            esp_wifi_scan_stop();
            Publish(s, State::Failed);
            Finish();
        } else if (phase == Phase::Trial && esp_wifi_disconnect() == ESP_OK) {
            phase = Phase::Aborting;
            deadline = Now() + 2000;
        } else if (phase == Phase::Leaving && s.IsConnected()) {
            Publish(s, State::Failed);
            Finish();
        } else
            Restore(s, State::Failed);
        return;
    }
    if (!pending || phase != Phase::Idle)
        return;
    if (!s.IsConnected()) {
        Publish(s, State::Busy);
        Finish();
        return;
    }
    if (action == Action::Scan) {
        nearby.clear();
        if (esp_wifi_scan_start(nullptr, false) == ESP_OK) {
            phase = Phase::Scan;
            deadline = Now() + 10000;
            Publish(s, State::Scanning);
            return;
        }
        Publish(s, State::Failed);
        Finish();
        return;
    }
    candidate = *static_cast<Command*>(data);
    auto& manager = SsidManager::GetInstance();
    const auto& saved = manager.GetSsidList();
    auto it = std::find_if(saved.begin(), saved.end(),
                           [](const auto& n) { return n.ssid == candidate.name; });
    if (action == Action::Forget) {
        if (it != saved.end() && s.ssid_ != candidate.name) {
            manager.RemoveSsid(it - saved.begin());
            Publish(s, State::Forgotten);
        } else
            Publish(s, State::Busy);
        Finish();
        return;
    }
    if (s.ssid_ == candidate.name && !candidate.key[0]) {
        Publish(s, State::Connected);
        Finish();
        return;
    }
    if (!candidate.key[0] && it != saved.end() && it->password.size() < sizeof(candidate.key))
        memcpy(candidate.key, it->password.data(), it->password.size());
    previous = s.ssid_;
    previous_key = s.password_;
    // Keep unconfirmed credentials out of driver flash. SsidManager owns persistent profiles.
    if (esp_wifi_set_storage(WIFI_STORAGE_RAM) != ESP_OK || esp_wifi_disconnect() != ESP_OK) {
        Publish(s, State::Failed);
        Finish();
        return;
    }
    phase = Phase::Leaving;
    deadline = Now() + 25000;
    Publish(s, State::Joining);
}

bool WifiPicker::ScanDone(WifiStation& s, bool ok) {
    if (phase != Phase::Scan)
        return false;
    uint16_t count = 0;
    ok = ok && esp_wifi_scan_get_ap_num(&count) == ESP_OK;
    // ESP-IDF returns the strongest AP first. Drop duplicates and release all driver records.
    for (unsigned i = 0; ok && i < count && nearby.size() < 32; ++i) {
        wifi_ap_record_t ap{};
        if (esp_wifi_scan_get_ap_record(&ap) != ESP_OK) {
            ok = false;
            break;
        }
        std::string name(reinterpret_cast<char*>(ap.ssid),
                         strnlen(reinterpret_cast<char*>(ap.ssid), 32));
        if (name.empty() ||
            std::any_of(name.begin(), name.end(),
                        [](unsigned char c) { return c < 32 || c == 127; }) ||
            std::any_of(nearby.begin(), nearby.end(), [&](auto& row) { return row.name == name; }))
            continue;
        nearby.push_back({name, ap.rssi, ap.authmode != WIFI_AUTH_OPEN});
    }
    esp_wifi_clear_ap_list();
    Publish(s, ok ? State::Ready : State::Failed);
    Finish();
    return true;
}

bool WifiPicker::Disconnected(WifiStation& s, int reason) {
    if (phase == Phase::Idle)
        return false;
    if (phase == Phase::Scan) {
        esp_wifi_scan_stop();
        Publish(s, State::Busy);
        Finish();
        return false;
    }
    if (phase == Phase::Leaving) {
        phase = Phase::Trial;
        if (!Connect(s, candidate.name, candidate.key))
            Restore(s, State::Failed);
    } else {
        const bool auth = reason == WIFI_REASON_AUTH_FAIL ||
                          reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
                          reason == WIFI_REASON_HANDSHAKE_TIMEOUT;
        Restore(s, auth                                ? State::Password
                   : reason == WIFI_REASON_NO_AP_FOUND ? State::Missing
                                                       : State::Failed);
    }
    return true;
}

void WifiPicker::GotIp(WifiStation& s) {
    if (phase != Phase::Trial) {
        if (phase == Phase::Idle && recovery != State::Ready) {
            Publish(s, recovery);
            recovery = State::Ready;
        }
        return;
    }
    auto& manager = SsidManager::GetInstance();
    manager.AddSsid(candidate.name, candidate.key);
    const auto& saved = manager.GetSsidList();
    for (size_t i = 1; i < saved.size(); ++i)
        if (saved[i].ssid == candidate.name) {
            manager.SetDefaultSsid(i);
            break;
        }
    Publish(s, State::Connected);
    Finish();
}
