#include "wake_word_config.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <mutex>

#include <esp_log.h>
#include <nvs.h>

#include <esp_wn_models.h>

namespace wake_word {
namespace {

constexpr char kTag[] = "WakeWordConfig";
constexpr char kNamespace[] = "wakeword";
constexpr char kKeyEnabled[] = "enabled";
constexpr char kKeyModel[] = "model";
constexpr char kKeyThreshold[] = "threshold";
constexpr size_t kMaxModelLength = 32;

std::mutex runtime_mutex;
RuntimeStatus runtime_status;

bool ReadString(nvs_handle_t handle, const char* key, std::string& out) {
    size_t length = 0;
    if (nvs_get_str(handle, key, nullptr, &length) != ESP_OK || length == 0) {
        return false;
    }
    std::string value(length, '\0');
    if (nvs_get_str(handle, key, value.data(), &length) != ESP_OK) {
        return false;
    }
    while (!value.empty() && value.back() == '\0') {
        value.pop_back();
    }
    out = std::move(value);
    return !out.empty();
}

double ParseThresholdToken(const std::string& token) {
    char* end = nullptr;
    double value = std::strtod(token.c_str(), &end);
    if (end == token.c_str() || *end != '\0') {
        return 0.0;
    }
    if (value < 0.4 || value > 0.9999) {
        return 0.0;
    }
    return value;
}

double ParseDefaultThreshold(const char* model_info) {
    if (model_info == nullptr) {
        return 0.0;
    }
    // Format: (type)_(version)_(label)_(window)_(threshold90)_(threshold95)
    std::vector<std::string> tokens;
    std::string text(model_info);
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('_', start);
        if (end == std::string::npos) {
            end = text.size();
        }
        tokens.push_back(text.substr(start, end - start));
        if (end == text.size()) {
            break;
        }
        start = end + 1;
    }
    if (tokens.size() < 2) {
        return 0.0;
    }
    double threshold = ParseThresholdToken(tokens[tokens.size() - 2]);
    if (threshold == 0.0) {
        threshold = ParseThresholdToken(tokens.back());
    }
    return threshold;
}

}  // namespace

bool BuildSupportsWakeWord() {
#if defined(CONFIG_USE_AFE_WAKE_WORD) || defined(CONFIG_USE_ESP_WAKE_WORD) || \
    defined(CONFIG_USE_CUSTOM_WAKE_WORD)
    return true;
#else
    return false;
#endif
}

std::string DefaultModel() {
#ifdef CONFIG_WAKE_WORD_DEFAULT_MODEL
    return CONFIG_WAKE_WORD_DEFAULT_MODEL;
#else
    return {};
#endif
}

bool IsValidThreshold(int threshold, std::string* error) {
    if (threshold == 0 || (threshold >= kMinThreshold && threshold <= kMaxThreshold)) {
        return true;
    }
    if (error != nullptr) {
        *error = "порог должен быть от 0.4 до 0.9999";
    }
    return false;
}

bool IsValidModelName(const std::string& model) {
    if (model.size() > kMaxModelLength) {
        return false;
    }
    if (model.empty()) {
        return true;
    }
    for (unsigned char c : model) {
        if (!std::islower(c) && !std::isdigit(c) && c != '_') {
            return false;
        }
    }
    return true;
}

Config LoadConfig() {
    Config config;
    config.enabled = BuildSupportsWakeWord();
    config.model = DefaultModel();
    config.threshold = 0;

    nvs_handle_t handle = 0;
    if (nvs_open(kNamespace, NVS_READONLY, &handle) != ESP_OK) {
        return config;
    }
    uint8_t enabled = 0;
    if (nvs_get_u8(handle, kKeyEnabled, &enabled) == ESP_OK) {
        config.enabled = enabled != 0;
    }
    std::string model;
    if (ReadString(handle, kKeyModel, model)) {
        config.model = std::move(model);
        config.model_explicit = true;
    }
    int32_t threshold = 0;
    if (nvs_get_i32(handle, kKeyThreshold, &threshold) == ESP_OK && threshold >= kMinThreshold &&
        threshold <= kMaxThreshold) {
        config.threshold = threshold;
    }
    nvs_close(handle);

    if (!BuildSupportsWakeWord()) {
        config.enabled = false;
    }
    return config;
}

bool SaveConfig(const Config& config, std::string* error) {
    if (!IsValidThreshold(config.threshold, error)) {
        return false;
    }
    if (!IsValidModelName(config.model)) {
        if (error != nullptr) {
            *error = "некорректное имя модели wake word";
        }
        return false;
    }

    nvs_handle_t handle = 0;
    esp_err_t err = nvs_open(kNamespace, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        ESP_LOGW(kTag, "nvs_open failed: %s", esp_err_to_name(err));
        if (error != nullptr) {
            *error = "не удалось открыть настройки wake word";
        }
        return false;
    }

    bool ok = true;
    uint8_t enabled = config.enabled ? 1 : 0;
    err = nvs_set_u8(handle, kKeyEnabled, enabled);
    if (err != ESP_OK) {
        ESP_LOGW(kTag, "nvs_set_u8(%s) failed: %s", kKeyEnabled, esp_err_to_name(err));
        ok = false;
    }
    if (ok) {
        if (config.model.empty()) {
            err = nvs_erase_key(handle, kKeyModel);
            ok = err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND;
        } else {
            err = nvs_set_str(handle, kKeyModel, config.model.c_str());
            ok = err == ESP_OK;
        }
        if (!ok) {
            ESP_LOGW(kTag, "failed to save wake word model: %s", esp_err_to_name(err));
        }
    }
    if (ok) {
        if (config.threshold == 0) {
            err = nvs_erase_key(handle, kKeyThreshold);
            ok = err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND;
        } else {
            err = nvs_set_i32(handle, kKeyThreshold, config.threshold);
            ok = err == ESP_OK;
        }
        if (!ok) {
            ESP_LOGW(kTag, "failed to save wake word threshold: %s", esp_err_to_name(err));
        }
    }
    if (ok) {
        err = nvs_commit(handle);
        ok = err == ESP_OK;
        if (!ok) {
            ESP_LOGW(kTag, "nvs_commit failed: %s", esp_err_to_name(err));
        }
    }
    nvs_close(handle);
    if (!ok && error != nullptr) {
        *error = "не удалось сохранить настройки wake word (NVS)";
    }
    return ok;
}

std::vector<ModelInfo> ListModels(srmodel_list_t* models) {
    std::vector<ModelInfo> result;
    if (models == nullptr) {
        return result;
    }
    const size_t prefix_length = std::strlen(ESP_WN_PREFIX);
    for (int i = 0; i < models->num; ++i) {
        const char* name = models->model_name != nullptr ? models->model_name[i] : nullptr;
        if (name == nullptr || std::strncmp(name, ESP_WN_PREFIX, prefix_length) != 0) {
            continue;
        }
        ModelInfo info;
        info.model = name;
        char* words = esp_srmodel_get_wake_words(models, const_cast<char*>(name));
        if (words != nullptr) {
            info.phrase = words;
            std::free(words);
        }
        if (info.phrase.empty()) {
            info.phrase = name;
        }
        info.default_threshold =
            ParseDefaultThreshold(models->model_info != nullptr ? models->model_info[i] : nullptr);
        result.push_back(std::move(info));
    }
    std::sort(result.begin(), result.end(),
              [](const ModelInfo& a, const ModelInfo& b) { return a.model < b.model; });
    return result;
}

bool ModelAvailable(srmodel_list_t* models, const std::string& model) {
    for (const auto& info : ListModels(models)) {
        if (info.model == model) {
            return true;
        }
    }
    return false;
}

void SetRuntimeStatus(const RuntimeStatus& status) {
    std::lock_guard<std::mutex> lock(runtime_mutex);
    runtime_status = status;
}

RuntimeStatus GetRuntimeStatus() {
    std::lock_guard<std::mutex> lock(runtime_mutex);
    return runtime_status;
}

}  // namespace wake_word
