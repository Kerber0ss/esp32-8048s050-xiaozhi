#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>

namespace sunton_avatar {
constexpr int kSide = 320;

// Every plate shares the neutral portrait's outline. Walk in from the frame
// edges to the bright rim, preserving the dark pupils, mouth and neck.
// Both inputs are little-endian RGB565. No mask or second frame is stored.
inline void Composite(uint8_t* pixels, const uint8_t* neutral, uint16_t background) {
    auto green = [&](int i) { return ((neutral[2 * i + 1] & 7) << 3) | (neutral[2 * i] >> 5); };
    auto edge = [&](int i, int step) {
        // The original edge is antialiased against black. Restore the missing
        // background contribution using the brighter adjacent rim as reference.
        int g = green(i);
        if (g < 16) {
            std::memcpy(pixels + 2 * i, &background, 2);
            return true;
        }
        int peak = std::max(green(i + step), green(i + 2 * step));
        if (peak > g + 3) {
            uint16_t v;
            std::memcpy(&v, pixels + 2 * i, 2);
            auto mix = [&](int shift, int mask) {
                int c = (v >> shift) & mask, bg = (background >> shift) & mask;
                return std::min(mask, c + bg * (peak - g) / peak) << shift;
            };
            v = mix(11, 31) | mix(5, 63) | mix(0, 31);
            std::memcpy(pixels + 2 * i, &v, 2);
        }
        return false;
    };
    // Scan the crown vertically to follow the gap between the tufts.
    // Stop before the outer tips, where the hair curls back over itself.
    constexpr int crown = 60, inset = 130;
    for (int x = inset; x < kSide - inset; ++x) {
        for (int y = 0; y < crown; ++y) {
            if (!edge(y * kSide + x, kSide))
                break;
        }
    }
    for (int y = 0; y < kSide; ++y) {
        const int limit = y < crown ? inset : kSide / 2;
        int left = y * kSide, right = left + kSide - 1;
        while (left < y * kSide + limit && edge(left, 1))
            ++left;
        while (right >= (y + 1) * kSide - limit && edge(right, -1))
            --right;
    }
}
}  // namespace sunton_avatar
