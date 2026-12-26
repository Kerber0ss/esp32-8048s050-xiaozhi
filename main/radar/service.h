#pragma once
#include "map.h"
#include "refresh.h"
namespace radar {
struct Frame {
    Snapshot data;
    int64_t received = 0;
    unsigned serial = 0;
};
// Idle timer passes nullptr for background refresh without copying map data.
void Poll(Frame* frame = nullptr, bool opening = false);
void DistrictChanged(int district);
}  // namespace radar
