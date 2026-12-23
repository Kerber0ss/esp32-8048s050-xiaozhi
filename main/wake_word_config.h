#ifndef WAKE_WORD_CONFIG_H
#define WAKE_WORD_CONFIG_H

#include <string>
#include <vector>

#include <model_path.h>

// Persistent wake-word selection and runtime state shared by the audio engine
// and the local panel. Threshold values are stored as ten-thousandths:
// 0 means the model default, otherwise 4000..9999 (0.4..0.9999).
namespace wake_word {

constexpr int kMinThreshold = 4000;
constexpr int kMaxThreshold = 9999;

struct Config {
    bool enabled = false;
    std::string model;
    int threshold = 0;
    // True when model came from NVS rather than CONFIG_WAKE_WORD_DEFAULT_MODEL.
    bool model_explicit = false;
};

struct ModelInfo {
    std::string model;
    std::string phrase;
    double default_threshold = 0.0;
};

struct RuntimeStatus {
    bool initialized = false;
    bool requested_enabled = false;
    std::string requested_model;
    int requested_threshold = 0;
    std::string active_model;
    int active_threshold = 0;
    std::string error;
};

bool BuildSupportsWakeWord();
std::string DefaultModel();

Config LoadConfig();
bool SaveConfig(const Config& config, std::string* error);

bool IsValidThreshold(int threshold, std::string* error = nullptr);
bool IsValidModelName(const std::string& model);

// Lists WakeNet models available in the loaded srmodels.bin.
std::vector<ModelInfo> ListModels(srmodel_list_t* models);
bool ModelAvailable(srmodel_list_t* models, const std::string& model);

void SetRuntimeStatus(const RuntimeStatus& status);
RuntimeStatus GetRuntimeStatus();

}  // namespace wake_word

#endif  // WAKE_WORD_CONFIG_H
