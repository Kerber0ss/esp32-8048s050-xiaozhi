#pragma once
#include <esp_event.h>
#include <string>
#include <vector>

class WifiStation;

// Commands run on the station event loop. Only the password-free view crosses back to LVGL.
class WifiPicker {
public:
    enum class Action { Scan, Join, Forget, Timeout };
    enum class State {
        Ready,
        Scanning,
        Joining,
        Connected,
        Failed,
        Password,
        Missing,
        Forgotten,
        Busy
    };
    struct Row {
        std::string name;
        int signal = 0;
        bool locked = false, saved = false, current = false;
    };
    struct View {
        unsigned revision = 0;
        State state = State::Ready;
        std::vector<Row> rows;
    };
    static bool Request(Action action, const std::string& name = {}, const std::string& key = {});
    static bool Read(View& view);
    static void Tick();

private:
    friend class WifiStation;
    static void Attach(WifiStation* station);
    static void Detach();
    static void Handle(void*, esp_event_base_t, int32_t, void*);
    static bool ScanDone(WifiStation&, bool ok);
    static bool Disconnected(WifiStation&, int reason);
    static void GotIp(WifiStation&);
    static void Restore(WifiStation&, State error);
    static bool Connect(WifiStation&, const std::string&, const std::string&);
    static void Publish(WifiStation&, State state);
};
