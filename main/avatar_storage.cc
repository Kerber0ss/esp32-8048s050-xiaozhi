#include "avatar_storage.h"

#include <mutex>

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_partition.h>
#include <nvs.h>
#include <nvs_flash.h>

namespace avatar {
namespace {

constexpr char kTag[] = "AvatarStorage";
constexpr char kPartition[] = "avatar_data";
constexpr char kNamespace[] = "avatar";
constexpr char kKeyPixels[] = "px";
constexpr char kKeyWidth[] = "w";
constexpr char kKeyHeight[] = "h";

std::mutex storage_mutex;
bool init_done = false;
bool supported = false;
nvs_handle_t handle = 0;

// Opens the avatar partition once. A partition without free pages is erased:
// it holds nothing but the avatar, so the loss is the user photo, not settings.
bool OpenLocked() {
    if (init_done) {
        return supported;
    }
    init_done = true;
    const esp_partition_t* partition = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_NVS, kPartition);
    if (partition == nullptr) {
        ESP_LOGI(kTag, "No %s partition in this layout; user avatar unavailable", kPartition);
        return false;
    }
    esp_err_t err = nvs_flash_init_partition(kPartition);
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(kTag, "Avatar partition init: %s; erasing it", esp_err_to_name(err));
        err = nvs_flash_erase_partition(kPartition);
        if (err == ESP_OK) {
            err = nvs_flash_init_partition(kPartition);
        }
    }
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "Avatar partition init failed: %s", esp_err_to_name(err));
        return false;
    }
    err = nvs_open_from_partition(kPartition, kNamespace, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "Avatar NVS open failed: %s", esp_err_to_name(err));
        return false;
    }
    supported = true;
    return supported;
}

// The metadata is only trusted when it matches the blob byte count; an
// interrupted replacement then reads as "no avatar" instead of a corrupt image.
bool ReadMetaLocked(int* width, int* height, size_t* bytes) {
    uint16_t stored_width = 0;
    uint16_t stored_height = 0;
    if (nvs_get_u16(handle, kKeyWidth, &stored_width) != ESP_OK ||
        nvs_get_u16(handle, kKeyHeight, &stored_height) != ESP_OK || stored_width != kCanvas ||
        stored_height != kCanvas) {
        return false;
    }
    size_t length = 0;
    if (nvs_get_blob(handle, kKeyPixels, nullptr, &length) != ESP_OK || length != kPixelBytes) {
        return false;
    }
    if (width != nullptr) {
        *width = stored_width;
    }
    if (height != nullptr) {
        *height = stored_height;
    }
    if (bytes != nullptr) {
        *bytes = length;
    }
    return true;
}

}  // namespace

Info GetInfo() {
    Info info;
    std::lock_guard<std::mutex> lock(storage_mutex);
    if (!OpenLocked()) {
        return info;
    }
    info.supported = true;
    info.stored = ReadMetaLocked(&info.width, &info.height, &info.bytes);
    return info;
}

bool Load(uint8_t** pixels, size_t* size) {
    if (pixels == nullptr || size == nullptr) {
        return false;
    }
    std::lock_guard<std::mutex> lock(storage_mutex);
    if (!OpenLocked() || !ReadMetaLocked(nullptr, nullptr, nullptr)) {
        return false;
    }
    // PSRAM keeps the 200 KiB photo out of the small internal heap.
    auto* buffer = static_cast<uint8_t*>(heap_caps_malloc(kPixelBytes, MALLOC_CAP_SPIRAM));
    if (buffer == nullptr) {
        ESP_LOGW(kTag, "No PSRAM for the user avatar");
        return false;
    }
    size_t length = kPixelBytes;
    esp_err_t err = nvs_get_blob(handle, kKeyPixels, buffer, &length);
    if (err != ESP_OK || length != kPixelBytes) {
        ESP_LOGW(kTag, "Avatar read failed: %s", esp_err_to_name(err));
        heap_caps_free(buffer);
        return false;
    }
    *pixels = buffer;
    *size = length;
    return true;
}

bool Save(const uint8_t* rgb565, size_t size, std::string* error) {
    auto fail = [error](const char* message) {
        if (error != nullptr) {
            *error = message;
        }
        return false;
    };
    if (rgb565 == nullptr || size != kPixelBytes) {
        return fail("изображение должно быть 320×320 RGB565");
    }
    std::lock_guard<std::mutex> lock(storage_mutex);
    if (!OpenLocked()) {
        return fail("эта сборка не поддерживает аватар (нет раздела avatar_data)");
    }
    esp_err_t err = nvs_set_blob(handle, kKeyPixels, rgb565, size);
    if (err == ESP_OK) {
        err = nvs_set_u16(handle, kKeyWidth, static_cast<uint16_t>(kCanvas));
    }
    if (err == ESP_OK) {
        err = nvs_set_u16(handle, kKeyHeight, static_cast<uint16_t>(kCanvas));
    }
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    if (err != ESP_OK) {
        ESP_LOGE(kTag, "Avatar write failed: %s", esp_err_to_name(err));
        return fail("не удалось записать аватар в NVS");
    }
    ESP_LOGI(kTag, "User avatar stored (%u bytes)", static_cast<unsigned>(size));
    return true;
}

bool Clear() {
    std::lock_guard<std::mutex> lock(storage_mutex);
    if (!OpenLocked()) {
        return false;
    }
    esp_err_t err = nvs_erase_key(handle, kKeyPixels);
    if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND) {
        return false;
    }
    nvs_erase_key(handle, kKeyWidth);
    nvs_erase_key(handle, kKeyHeight);
    return nvs_commit(handle) == ESP_OK;
}

}  // namespace avatar
