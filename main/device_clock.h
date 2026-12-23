#ifndef DEVICE_CLOCK_H_
#define DEVICE_CLOCK_H_

#include <esp_err.h>

namespace device_clock {

// Applies the timezone stored in NVS to the process environment (call once at boot).
void Init();
// Starts SNTP after the first IP address is obtained. Does not wait for a
// reply. Later calls (reconnects) restart SNTP so a fresh request goes out
// immediately instead of at the next scheduled retry.
void NetworkConnected();
// True once system time has been set by SNTP or by the activation server.
bool IsTimeSet();
// Seeds the UTC clock from the activation response `server_time.timestamp`
// (milliseconds). Only an unset clock accepts a seed, so a fresh SNTP sync is
// never rolled back. Returns true when the clock was seeded.
bool SeedFromServerTime(double timestamp_ms);
bool IsValidTimezone(const char* timezone);
const char* GetTimezone();
// Stores the timezone in NVS and applies it at once. ESP_ERR_INVALID_ARG for
// an unknown value; NVS failures are returned, never fatal.
esp_err_t SetTimezone(const char* timezone);

}  // namespace device_clock

#endif
