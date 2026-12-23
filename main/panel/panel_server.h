#ifndef PANEL_SERVER_H
#define PANEL_SERVER_H

#include <esp_http_server.h>

#include <mutex>

namespace panel {

// Local HTTP panel on the device LAN address. It is started only while the
// station interface is connected and stopped before the Wi-Fi configuration AP
// takes over port 80.
class PanelServer {
public:
    static PanelServer& GetInstance();

    void Start();
    void Stop();
    bool IsRunning() const;

private:
    PanelServer() = default;
    mutable std::mutex mutex_;
    httpd_handle_t server_ = nullptr;
};

}  // namespace panel

#endif  // PANEL_SERVER_H
