#ifndef AVATAR_STORAGE_H
#define AVATAR_STORAGE_H

#include <cstddef>
#include <cstdint>
#include <string>

namespace avatar {

// The user photo shares the built-in avatar canvas, so LVGL draws both with the
// same widget geometry and no scaling. RGB565 little-endian, stride w*2.
constexpr int kCanvas = 320;
constexpr size_t kPixelBytes = static_cast<size_t>(kCanvas) * kCanvas * 2;

struct Info {
    bool supported = false;  // partition table has the avatar_data partition
    bool stored = false;
    int width = 0;
    int height = 0;
    size_t bytes = 0;
};

Info GetInfo();

// Copies the stored pixels into a PSRAM buffer owned by the caller (free with
// heap_caps_free). Fails when no complete blob is stored, so the caller keeps
// the built-in avatar.
bool Load(uint8_t** pixels, size_t* size);

// Replaces the stored avatar. Only a full canvas RGB565 image is accepted; the
// NVS write is atomic per key, so a power loss leaves either the old or the new
// blob.
bool Save(const uint8_t* rgb565, size_t size, std::string* error);

bool Clear();

}  // namespace avatar

#endif  // AVATAR_STORAGE_H
