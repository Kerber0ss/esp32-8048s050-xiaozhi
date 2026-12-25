#include "radio/radio_player.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

#include <esp_log.h>
#include <esp_mp3_dec.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <http.h>
#include <network_interface.h>

#include "application.h"
#include "audio_codec.h"
#include "board.h"
#include "display.h"
#include "panel/panel_storage.h"
#include "panel/panel_validation.h"
#include "system_info.h"

namespace radio {
namespace {

constexpr char kTag[] = "RadioPlayer";
constexpr size_t kReadChunk = 4096;
constexpr size_t kInitialFrameBytes = 8192;
constexpr int kMaxRedirects = 3;
constexpr int kConnectTimeoutMs = 8000;
constexpr int64_t kMaxSessionMs = 30 * 60 * 1000;
constexpr size_t kMaxPlaylistBytes = 4096;
constexpr size_t kWriteFrames = 480;  // 20 ms at 24 kHz

std::string ToLower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

bool IsPlaylistContentType(const std::string& content_type) {
    const std::string lower = ToLower(content_type);
    return lower.find("mpegurl") != std::string::npos || lower.find("scpls") != std::string::npos ||
           lower.find("playlist") != std::string::npos;
}

bool IsMp3ContentType(const std::string& content_type, const std::string& url) {
    const std::string lower = ToLower(content_type);
    if (lower.empty() || lower.find("audio/mpeg") != std::string::npos ||
        lower.find("audio/mp3") != std::string::npos ||
        lower.find("audio/x-mp3") != std::string::npos ||
        lower.find("application/octet-stream") != std::string::npos) {
        return true;
    }
    // Some icecast servers answer with audio/aacp or audio/ogg; those are
    // different codecs, not MP3 with a wrong label.
    if (lower.rfind("audio/", 0) == 0) {
        return false;
    }
    const std::string lower_url = ToLower(url);
    return lower_url.find(".mp3") != std::string::npos;
}

// One source URL for a station: follows redirects, then resolves a single
// m3u/pls playlist level. HLS (.m3u8) is out of scope and reported as such.
bool OpenStream(NetworkInterface* network, const std::string& source_url, std::string* error,
                std::unique_ptr<Http>* out_http, std::string* content_type) {
    if (network == nullptr) {
        *error = "сеть недоступна";
        return false;
    }
    std::string url = source_url;
    for (int attempt = 0; attempt <= kMaxRedirects; ++attempt) {
        auto http = network->CreateHttp(0);
        if (!http) {
            *error = "не удалось создать HTTP-клиент";
            return false;
        }
        http->SetTimeout(kConnectTimeoutMs);
        // No Icy-MetaData: the server then keeps metadata out of the stream.
        http->SetHeader("Icy-MetaData", "0");
        http->SetHeader("Accept", "audio/mpeg, audio/*;q=0.5, */*;q=0.1");
        http->SetHeader("User-Agent", SystemInfo::GetUserAgent());
        if (!http->Open("GET", url)) {
            *error = std::string("сеть: ") + http->GetStatusCode().error().Name();
            return false;
        }
        auto status = http->GetStatusCode();
        if (!status) {
            *error = "не удалось получить HTTP-ответ";
            return false;
        }
        const int code = *status;
        if (code >= 300 && code < 400) {
            const std::string location = http->GetResponseHeader("Location");
            http->Close();
            if (location.empty() || !panel::ResolveRedirect(url, location, url, error)) {
                *error = error->empty() ? "редирект без Location" : *error;
                return false;
            }
            continue;
        }
        if (code != 200) {
            *error = "HTTP " + std::to_string(code);
            http->Close();
            return false;
        }
        *content_type = http->GetResponseHeader("Content-Type");
        if (ToLower(url).find(".m3u8") != std::string::npos) {
            *error = "HLS-потоки (.m3u8) не поддерживаются";
            http->Close();
            return false;
        }
        if (IsPlaylistContentType(*content_type)) {
            std::string body;
            body.reserve(kMaxPlaylistBytes);
            char buffer[512];
            while (body.size() < kMaxPlaylistBytes) {
                auto read = http->Read(buffer, sizeof(buffer));
                if (!read || *read <= 0) {
                    break;
                }
                body.append(buffer, static_cast<size_t>(*read));
            }
            http->Close();
            std::string next;
            size_t start = 0;
            while (start < body.size()) {
                size_t end = body.find('\n', start);
                if (end == std::string::npos) {
                    end = body.size();
                }
                std::string line = body.substr(start, end - start);
                start = end + 1;
                line.erase(0, line.find_first_not_of(" \t\r\n"));
                line.erase(line.find_last_not_of(" \t\r\n") + 1);
                if (line.empty() || line[0] == '#') {
                    continue;
                }
                const size_t http_pos = line.find("http://");
                const size_t https_pos = line.find("https://");
                size_t pos = std::min(http_pos == std::string::npos ? line.size() : http_pos,
                                      https_pos == std::string::npos ? line.size() : https_pos);
                if (pos < line.size()) {
                    next = line.substr(pos);
                    break;
                }
            }
            if (next.empty()) {
                *error = "в плейлисте нет адреса потока";
                return false;
            }
            if (!panel::IsValidHttpUrl(next, false, error)) {
                return false;
            }
            if (attempt == kMaxRedirects) {
                *error = "слишком много вложенных плейлистов";
                return false;
            }
            url = next;
            continue;
        }
        if (!IsMp3ContentType(*content_type, url)) {
            *error = "формат потока не поддерживается: " + *content_type;
            http->Close();
            return false;
        }
        *out_http = std::move(http);
        return true;
    }
    *error = "слишком много редиректов";
    return false;
}

// Linear resampler with a rolling input buffer; keeps its phase between calls
// so chunk boundaries do not click.
class Resampler {
public:
    void Reset(int source_rate, int output_rate) {
        step_ = source_rate > 0 ? static_cast<double>(source_rate) / output_rate : 1.0;
        position_ = 0.0;
        buffer_.clear();
    }

    void Process(const int16_t* samples, size_t count, std::vector<int16_t>* out) {
        buffer_.insert(buffer_.end(), samples, samples + count);
        if (buffer_.size() < 2) {
            return;
        }
        while (position_ + 1.0 < static_cast<double>(buffer_.size())) {
            const size_t index = static_cast<size_t>(position_);
            const double fraction = position_ - static_cast<double>(index);
            const double value = buffer_[index] * (1.0 - fraction) + buffer_[index + 1] * fraction;
            out->push_back(static_cast<int16_t>(std::lround(value)));
            position_ += step_;
        }
        const size_t consumed = static_cast<size_t>(position_);
        if (consumed > 0) {
            buffer_.erase(buffer_.begin(), buffer_.begin() + static_cast<ptrdiff_t>(consumed));
            position_ -= static_cast<double>(consumed);
        }
    }

private:
    double step_ = 1.0;
    double position_ = 0.0;
    std::vector<int16_t> buffer_;
};

void SetDisplayMessage(const char* text) {
    auto display = Board::GetInstance().GetDisplay();
    if (display == nullptr) {
        return;
    }
    if (text[0] == '\0') {
        display->ClearChatMessages();
    } else {
        display->SetChatMessage("assistant", text);
    }
}

}  // namespace

RadioPlayer& RadioPlayer::GetInstance() {
    static RadioPlayer instance;
    return instance;
}

void RadioPlayer::SetOnStarted(StartedCallback callback) {
    std::lock_guard<std::mutex> lock(mutex_);
    on_started_ = std::move(callback);
}

Status RadioPlayer::GetStatus() {
    std::lock_guard<std::mutex> lock(mutex_);
    return status_;
}

void RadioPlayer::SetState(State state, const std::string& error) {
    std::lock_guard<std::mutex> lock(mutex_);
    status_.state = state;
    status_.error = error;
}

bool RadioPlayer::Play(const panel::RadioStation& station, std::string* error) {
    auto fail = [error](const std::string& message) {
        if (error != nullptr) {
            *error = message;
        }
        return false;
    };
    if (!panel::PanelStorage::GetInstance().GetModules().radio) {
        return fail("модуль радио выключен в панели");
    }
    std::string url_error;
    if (!panel::IsValidHttpUrl(station.url, false, &url_error)) {
        return fail("некорректный URL станции: " + url_error);
    }
    if (Application::GetInstance().GetDeviceState() != kDeviceStateIdle) {
        return fail("радио включается только в режиме ожидания");
    }
    // A previous task closes the codec and the HTTP connection on its way out.
    for (int i = 0; i < 400 && task_running_.load(); ++i) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    if (task_running_.load()) {
        return fail("предыдущая станция ещё останавливается");
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        pending_ = station;
        status_ = {};
        status_.state = State::kConnecting;
        status_.station_id = station.id;
        status_.name = station.name;
        status_.url = station.url;
    }
    stop_requested_.store(false);
    task_running_.store(true);
    if (xTaskCreate(
            [](void* arg) {
                auto* self = static_cast<RadioPlayer*>(arg);
                panel::RadioStation station;
                {
                    std::lock_guard<std::mutex> lock(self->mutex_);
                    station = self->pending_;
                }
                self->Run(station);
                self->task_running_.store(false);
                vTaskDelete(nullptr);
            },
            "radio_player", 8192, this, 3, nullptr) != pdPASS) {
        task_running_.store(false);
        SetState(State::kError, "не удалось создать задачу радио");
        return fail("не удалось создать задачу радио");
    }
    return true;
}

void RadioPlayer::Stop() { stop_requested_.store(true); }

void RadioPlayer::Run(const panel::RadioStation& station) {
    auto& board = Board::GetInstance();
    auto codec = board.GetAudioCodec();
    if (codec == nullptr) {
        SetState(State::kError, "аудиокодек недоступен");
        return;
    }
    std::string error;
    std::string content_type;
    std::unique_ptr<Http> http;
    if (!OpenStream(board.GetNetwork(), station.url, &error, &http, &content_type)) {
        ESP_LOGW(kTag, "Open %s failed: %s", station.url.c_str(), error.c_str());
        SetState(State::kError, error);
        SetDisplayMessage("");
        return;
    }
    ESP_LOGI(kTag, "Streaming %s (%s)", station.url.c_str(),
             content_type.empty() ? "unknown" : content_type.c_str());

    void* decoder = nullptr;
    if (esp_mp3_dec_open(nullptr, 0, &decoder) != ESP_AUDIO_ERR_OK) {
        http->Close();
        SetState(State::kError, "не удалось открыть MP3-декодер");
        return;
    }

    std::vector<uint8_t> input(kReadChunk);
    std::vector<uint8_t> frame(kInitialFrameBytes);
    std::vector<int16_t> mono;
    std::vector<int16_t> pcm;
    std::vector<int16_t> pending;
    pending.reserve(kWriteFrames);
    Resampler resampler;
    const int output_rate = codec->output_sample_rate() > 0 ? codec->output_sample_rate() : 24000;
    bool started = false;
    bool first = true;
    int64_t played_ms = 0;
    const int64_t begun_ms = esp_timer_get_time() / 1000;

    SetDisplayMessage(station.name.empty() ? "Радио" : station.name.c_str());

    while (!stop_requested_.load()) {
        if (esp_timer_get_time() / 1000 - begun_ms > kMaxSessionMs) {
            ESP_LOGI(kTag, "Session limit reached, stopping");
            break;
        }
        auto read = http->Read(reinterpret_cast<char*>(input.data()), input.size());
        if (!read) {
            error = std::string("сеть: ") + read.error().Name();
            break;
        }
        if (*read <= 0) {
            break;  // The stream ended.
        }
        esp_audio_dec_in_raw_t raw = {};
        raw.buffer = input.data();
        raw.len = static_cast<uint32_t>(*read);
        while (raw.len > 0 && !stop_requested_.load()) {
            esp_audio_dec_out_frame_t out = {};
            out.buffer = frame.data();
            out.len = static_cast<uint32_t>(frame.size());
            esp_audio_dec_info_t info = {};
            esp_audio_err_t result = esp_mp3_dec_decode(decoder, &raw, &out, &info);
            if (result == ESP_AUDIO_ERR_BUFF_NOT_ENOUGH) {
                frame.resize(std::max<size_t>(out.needed_size, frame.size() * 2));
                continue;
            }
            if (result != ESP_AUDIO_ERR_OK) {
                // A damaged frame: skip its input bytes and resynchronise.
                if (raw.consumed == 0) {
                    raw.len = 0;
                } else {
                    raw.buffer += raw.consumed;
                    raw.len -= raw.consumed;
                }
                continue;
            }
            raw.buffer += raw.consumed;
            raw.len -= raw.consumed;
            if (first) {
                first = false;
                if (info.sample_rate == 0) {
                    error = "декодер не сообщил частоту дискретизации";
                    break;
                }
                resampler.Reset(static_cast<int>(info.sample_rate), output_rate);
            }
            const size_t channels = info.channel == 0 ? 1 : info.channel;
            const size_t frame_samples = out.decoded_size / (2 * channels);
            const auto* samples = reinterpret_cast<const int16_t*>(frame.data());
            mono.resize(frame_samples);
            if (channels == 1) {
                std::copy(samples, samples + frame_samples, mono.begin());
            } else {
                for (size_t i = 0; i < frame_samples; ++i) {
                    int32_t sum = 0;
                    for (size_t c = 0; c < channels; ++c) {
                        sum += samples[i * channels + c];
                    }
                    mono[i] = static_cast<int16_t>(sum / static_cast<int32_t>(channels));
                }
            }
            pcm.clear();
            resampler.Process(mono.data(), mono.size(), &pcm);
            for (int16_t sample : pcm) {
                pending.push_back(sample);
                if (pending.size() >= kWriteFrames) {
                    codec->WritePlayback(pending.data(), static_cast<int>(pending.size()));
                    played_ms += static_cast<int64_t>(pending.size()) * 1000 / output_rate;
                    pending.clear();
                    if (!started) {
                        started = true;
                        {
                            std::lock_guard<std::mutex> lock(mutex_);
                            status_.state = State::kPlaying;
                            status_.started_at_ms = esp_timer_get_time() / 1000;
                        }
                        StartedCallback callback;
                        {
                            std::lock_guard<std::mutex> lock(mutex_);
                            callback = on_started_;
                        }
                        if (callback) {
                            callback(station);
                        }
                    }
                }
            }
        }
    }

    // Drain the last partial block so the stop is not cut mid-word.
    if (!stop_requested_.load() && !pending.empty()) {
        codec->WritePlayback(pending.data(), static_cast<int>(pending.size()));
    }
    esp_mp3_dec_close(decoder);
    http->Close();
    SetDisplayMessage("");
    {
        std::lock_guard<std::mutex> lock(mutex_);
        status_.played_ms = played_ms;
        status_.state = error.empty() ? State::kStopped : State::kError;
        status_.error = error;
    }
    if (!error.empty()) {
        ESP_LOGW(kTag, "Stopped with error: %s", error.c_str());
    } else {
        ESP_LOGI(kTag, "Stopped after %lld ms", static_cast<long long>(played_ms));
    }
}

}  // namespace radio
