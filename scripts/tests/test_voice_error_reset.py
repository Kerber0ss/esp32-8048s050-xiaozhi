"""Exercise the actual protocol status handlers with a monotonic test clock."""
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

STUBS = r"""
#include <cassert>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include "device_state.h"
using TickType_t = uint32_t;
constexpr TickType_t portMAX_DELAY = UINT32_MAX;
constexpr unsigned MAIN_EVENT_ERROR = 16;
TickType_t pdMS_TO_TICKS(int64_t ms) { return ms / 10; }
int64_t now;
int64_t esp_timer_get_time() { return now; }
void xEventGroupSetBits(unsigned& group, unsigned bits) { group |= bits; }
namespace Lang {
namespace Strings { constexpr auto ERROR = "error"; }
namespace Sounds { constexpr auto OGG_EXCLAMATION = "sound"; }
}
struct Board {
    static Board& GetInstance() { static Board b; return b; }
    Board* GetDisplay() { return this; }
    void HidePairingScreen() {}
    int clocks = 0;
    void UpdateStatusBar(bool force) { assert(force); ++clocks; }
    void SetEmotion(std::string s) { assert(s=="neutral"); }
    void SetChatMessage(std::string role, std::string msg) { assert(role=="system" && msg.empty()); }
};
struct Application {
    std::mutex mutex_;
    unsigned event_group_ = 0;
    std::optional<std::string> pending_protocol_status_;
    std::string last_error_message_;
    int64_t error_until_us_ = 0;
    DeviceState state = kDeviceStateConnecting;
    DeviceState GetDeviceState() const { return state; }
    void SetDeviceState(DeviceState s) { state=s; }
    void StopNotification() { state=kDeviceStateIdle; }
    int alerts = 0;
    void Alert(const char*, const char*, const char*, const char*) { ++alerts; }
    void QueueProtocolStatus(const std::string&);
    void HandleProtocolStatus();
    void ExpireProtocolError();
    void DismissAlert();
    TickType_t ErrorWaitTicks() const;
    void receive(std::string s) {
        QueueProtocolStatus(s);
        assert(event_group_ & MAIN_EVENT_ERROR);
        event_group_=0;
        HandleProtocolStatus();
    }
};
"""

CASES = r"""
int main() {
    Application app;
    auto& display = Board::GetInstance();
    now=50000000;
    assert(app.ErrorWaitTicks()==portMAX_DELAY);
    app.receive("timeout");
    assert(app.alerts==1 && app.state==kDeviceStateIdle);
    assert(app.ErrorWaitTicks()>=200 && app.ErrorWaitTicks()<=201);
    now+=1999999;
    app.ExpireProtocolError();
    assert(display.clocks==0 && app.last_error_message_=="timeout");
    ++now;
    assert(app.ErrorWaitTicks()==0);
    app.ExpireProtocolError();
    app.ExpireProtocolError();
    assert(display.clocks==1 && app.last_error_message_.empty());
    assert(app.ErrorWaitTicks()==portMAX_DELAY);

    // A more recent error has its own deadline.
    app.receive("first");
    now+=1200000;
    app.receive("second");
    now+=800000;
    app.ExpireProtocolError();
    assert(app.last_error_message_=="second" && display.clocks==1);
    app.receive("");
    assert(app.last_error_message_.empty() && display.clocks==2);

    // Another invocation can start before the timeout. No delayed UI or state reset.
    for(auto state : {kDeviceStateConnecting, kDeviceStateListening, kDeviceStateSpeaking}) {
        app.receive("offline");
        app.state=state;
        now+=100000;
        app.ExpireProtocolError();
        assert(app.ErrorWaitTicks()==portMAX_DELAY);
        now+=3000000;
        app.ExpireProtocolError();
        assert(display.clocks==2 && app.state==state && app.last_error_message_.empty());
    }

    // Two notifications before dispatch should apply only the most recent result.
    app.QueueProtocolStatus("stale");
    app.receive("");
    assert(app.state==kDeviceStateSpeaking && display.clocks==2);
    app.QueueProtocolStatus("");
    app.receive("new failure");
    app.HandleProtocolStatus();
    assert(app.last_error_message_=="new failure" && app.state==kDeviceStateIdle);
}
"""


class VoiceErrorResetTests(unittest.TestCase):
    def test_expiry_and_fast_retry(self):
        source = (ROOT / "main/application.cc").read_text()
        start = source.index("void Application::QueueProtocolStatus(")
        end = source.index("void Application::ToggleChatState(", start)
        with tempfile.TemporaryDirectory() as tmp:
            subprocess.run(["c++", "-std=c++17", "-I", ROOT / "main", "-x", "c++",
                            "-", "-o", "test"], input=STUBS + source[start:end] + CASES,
                           text=True, cwd=tmp, check=True)
            subprocess.run(["./test"], cwd=tmp, check=True)
