#pragma once
#include "map.h"
namespace radar {
struct Frame {
    Snapshot data;
    int64_t received = 0;
    unsigned serial = 0;
};
// Called by the LVGL timer only while the radar page is open.
void Poll(Frame& frame);
void DistrictChanged(int district);
}  // namespace radar
