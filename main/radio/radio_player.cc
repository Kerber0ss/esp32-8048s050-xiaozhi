#include "radio/radio_player.h"
#include "diagnostics.h"
#include "radio/mp3_library.h"

#include <algorithm>
#include <cctype>

#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

#include <esp_aac_dec.h>
#include <esp_audio_simple_dec.h>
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
#include "radio/radio_quality.h"
#include "radio/radio_search.h"
#include "system_info.h"

namespace radio {
namespace {

constexpr char kTag[] = "RadioPlayer";
constexpr size_t kReadChunk = 8192;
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
    if (lower.rfind("audio/", 0) == 0) {
        return false;
    }
    const std::string lower_url = ToLower(url);
    return lower_url.find(".mp3") != std::string::npos;
}

// One source URL for a station: follows redirects, then resolves a single
// m3u/pls playlist level. HLS (.m3u8) is out of scope and reported as such.
bool OpenStream(NetworkInterface* network, panel::RadioStation& station, std::string* error,
                std::unique_ptr<Http>* out_http, std::string* content_type) {
    if (network == nullptr) {
        *error = "сеть недоступна";
        return false;
    }
    std::string url = station.url;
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
        if (auto opened = http->Open("GET", url); !opened) {
            *error = std::string("сеть: ") + opened.error().Name();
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
        const auto type = ToLower(*content_type);
        station.aac =
            type.starts_with("audio/aac") || type.starts_with("audio/x-aac") ||
            (station.aac && (type.empty() || type.starts_with("application/octet-stream")));
        if (!station.aac && !IsMp3ContentType(*content_type, url)) {
            *error = "формат потока не поддерживается: " + *content_type;
            http->Close();
            return false;
        }
        const auto header = http->GetResponseHeader("icy-br");
        const int known = RoksRate(url);
        if (!header.empty()) {
            station.bitrate = ParseRate(header);
        } else if (known) {
            station.bitrate = known;
        }
        if (!AllowedRate(station.bitrate)) {
            *error = station.bitrate ? "поток выше 128 кбит/с" : "сервер не указал битрейт";
            http->Close();
            return false;
        }
        *out_http = std::move(http);
        return true;
    }
    *error = "слишком много редиректов";
    return false;
}

// Keep phase in output-rate ticks. One previous sample bridges MP3 frames.
class Resampler {
public:
    void Reset(int source_rate, int output_rate) {
        source_ = source_rate;
        target_ = output_rate;
        phase_ = 0;
        have_previous_ = false;
    }

    void Process(const int16_t* samples, size_t count, std::vector<int16_t>* out) {
        for (size_t i = 0; i < count; ++i) {
            const int current = samples[i];
            if (have_previous_) {
                while (phase_ < target_) {
                    const int value = previous_ * (target_ - phase_) + current * phase_;
                    out->push_back(static_cast<int16_t>(value / target_));
                    phase_ += source_;
                }
                phase_ -= target_;
            }
            previous_ = current;
            have_previous_ = true;
        }
    }

private:
    int source_ = 1;
    int target_ = 1;
    int phase_ = 0;
    int previous_ = 0;
    bool have_previous_ = false;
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

bool CheckStation(panel::RadioStation& station, std::string& error) {
    if (!panel::IsValidHttpUrl(station.url, false, &error))
        return false;
    const int known = RoksRate(station.url);
    if (known) {
        station.bitrate = known;
        station.aac = known == 32;
        if (!AllowedRate(known))
            error = "выберите поток до 128 кбит/с";
        return AllowedRate(known);
    }
    ApplyCatalogQuality(station);
    std::unique_ptr<Http> http;
    std::string type;
    if (!OpenStream(Board::GetInstance().GetNetwork(), station, &error, &http, &type))
        return false;
    http->Close();
    return true;
}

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
    return status_.local ? Status{} : status_;
}

Status RadioPlayer::GetMusicStatus() {
    std::lock_guard<std::mutex> lock(mutex_);
    auto result = status_.local ? status_ : Status{};
    result.held = result.local && hold_.load();
    return result;
}

bool RadioPlayer::PlayFile(const std::string& path, std::string* error) {
    if (!mp3::Ready() || !mp3::IsTrack(path)) {
        if (error)
            *error = mp3::Ready() ? "Неверный путь MP3" : "SD-карта отключена";
        return false;
    }
    panel::RadioStation track;
    track.url = path;
    track.name = path.substr(path.rfind('/') + 1);
    return Start(track, error, true);
}

void RadioPlayer::HoldFile(bool hold) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (local_ && task_running_)
        hold_.store(hold);
}

void RadioPlayer::StopFile() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!local_)
        return;
    paused_ = false;
    auto_resume_ = false;
    resume_ = {};
    hold_.store(false);
    stop_requested_.store(true);
}

void RadioPlayer::SetState(State state, const std::string& error) {
    if (state == State::kError)
        diagnostics::Record(diagnostics::PlayerError);
    std::lock_guard<std::mutex> lock(mutex_);
    status_.state = state;
    status_.error = error;
}

bool RadioPlayer::Play(const panel::RadioStation& station, std::string* error) {
    {
        // An explicit request replaces whatever a voice turn had paused.
        std::lock_guard<std::mutex> lock(mutex_);
        paused_ = false;
        auto_resume_ = false;
        resume_ = {};
    }
    return Start(station, error);
}

bool RadioPlayer::Start(const panel::RadioStation& station, std::string* error, bool local,
                        size_t offset) {
    auto fail = [error](const std::string& message) {
        if (error != nullptr) {
            *error = message;
        }
        return false;
    };
    if (!local) {
        if (station.bitrate > 128 || RoksRate(station.url) > 128) {
            return fail("выберите поток до 128 кбит/с");
        }
        if (!panel::PanelStorage::GetInstance().GetModules().radio) {
            return fail("модуль радио выключен в панели");
        }
        std::string url_error;
        if (!panel::IsValidHttpUrl(station.url, false, &url_error)) {
            return fail("некорректный URL станции: " + url_error);
        }
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto state = Application::GetInstance().GetDeviceState();
        if (state != kDeviceStateIdle && state != kDeviceStateListening &&
            state != kDeviceStateSpeaking) {
            return fail("устройство занято");
        }
        if (task_running_.load()) {
            return fail("сначала остановите предыдущую станцию");
        }
        stop_requested_.store(false);
        task_running_.store(true);
        if (local && !offset) {
            paused_ = false;
            auto_resume_ = false;
            resume_ = {};
        }
        local_ = local;
        offset_ = offset;
        hold_ = false;
        pending_ = station;
        status_ = {};
        status_.state = State::kConnecting;
        status_.local = local;
        status_.station_id = station.id;
        status_.name = station.name;
        status_.url = station.url;
    }
    if (xTaskCreate(
            [](void* arg) {
                auto* self = static_cast<RadioPlayer*>(arg);
                self->Run(self->pending_);
                self->task_running_.store(false);
                // The voice turn may end while the stream is still closing.
                // Resume only from idle so a new conversation keeps the pause.
                if (Application::GetInstance().GetDeviceState() == kDeviceStateIdle)
                    self->Resume();
                vTaskDelete(nullptr);
            },
            "radio_player", 8192, this, 3, nullptr) != pdPASS) {
        SetState(State::kError, "не удалось создать задачу радио");
        task_running_.store(false);
        return fail("не удалось создать задачу радио");
    }
    return true;
}

void RadioPlayer::Pause() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!task_running_.load() || paused_ || status_.state == State::kError)
            return;
        resume_local_ = local_;
        resume_ = pending_;
        paused_ = true;
        auto_resume_ = true;
    }
    ESP_LOGI(kTag, "Paused for a voice turn");
    stop_requested_.store(true);
}

bool RadioPlayer::Resume() {
    panel::RadioStation station;
    bool local;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!paused_ || !auto_resume_ || task_running_.load())
            return false;
        // One automatic attempt per pause: a failed station must not make the
        // player task restart itself in a loop.
        auto_resume_ = false;
        station = resume_;
        local = resume_local_;
    }
    std::string error;
    if (!Start(station, &error, local, local ? offset_.load() : 0)) {
        ESP_LOGW(kTag, "Resume %s failed: %s", station.name.c_str(), error.c_str());
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        paused_ = false;
        resume_ = {};
    }
    ESP_LOGI(kTag, "Resumed %s", station.name.c_str());
    return true;
}

void RadioPlayer::Stop() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        paused_ = false;
        auto_resume_ = false;
        resume_ = {};
    }
    stop_requested_.store(true);
}

bool RadioPlayer::IsActive() {
    std::lock_guard<std::mutex> lock(mutex_);
    return task_running_.load() || paused_;
}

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
    auto stream = station;
    std::unique_ptr<mp3::File> file;
    if (local_) {
        file = mp3::Open(station.url, offset_);
        if (!file) {
            SetState(State::kError, "Файл MP3 недоступен");
            return;
        }
    } else if (!OpenStream(board.GetNetwork(), stream, &error, &http, &content_type)) {
        ESP_LOGW(kTag, "Open %s failed: %s", station.url.c_str(), error.c_str());
        SetState(State::kError, error);
        SetDisplayMessage("");
        return;
    }
    ESP_LOGI(kTag, "Streaming %s (%s)", station.url.c_str(),
             content_type.empty() ? "unknown" : content_type.c_str());

    // HTTP reads are arbitrary fragments. The simple decoder assembles complete
    // MPEG frames (including across reads) before decoding.
    static const auto mp3 = esp_mp3_dec_register();
    static const auto aac = esp_aac_dec_register();
    const auto registered = stream.aac ? aac : mp3;
    esp_aac_dec_cfg_t options = ESP_AAC_DEC_CONFIG_DEFAULT();
    options.aac_plus_enable = true;
    esp_audio_simple_dec_cfg_t config = {};
    config.dec_type = stream.aac ? ESP_AUDIO_SIMPLE_DEC_TYPE_AAC : ESP_AUDIO_SIMPLE_DEC_TYPE_MP3;
    if (stream.aac) {
        config.dec_cfg = &options;
        config.cfg_size = sizeof(options);
    }
    esp_audio_simple_dec_handle_t decoder = nullptr;
    if (registered != ESP_AUDIO_ERR_OK ||
        esp_audio_simple_dec_open(&config, &decoder) != ESP_AUDIO_ERR_OK) {
        if (http)
            http->Close();
        SetState(State::kError, "не удалось открыть аудиодекодер");
        return;
    }

    std::vector<uint8_t> input(std::clamp<size_t>(stream.bitrate * 48, 2048, kReadChunk));
    std::vector<uint8_t> frame(kInitialFrameBytes);
    std::vector<int16_t> mono;
    std::vector<int16_t> pcm;
    std::vector<int16_t> pending;
    pending.reserve(kWriteFrames);
    Resampler resampler;
    const int output_rate = codec->output_sample_rate() > 0 ? codec->output_sample_rate() : 24000;
    bool started = false;
    int64_t last_write_ms = 0;
    esp_audio_simple_dec_info_t info = {};
    size_t buffered = 0;
    int64_t played_ms = 0;
    const int64_t begun_ms = esp_timer_get_time() / 1000;

    while (!stop_requested_.load() && error.empty()) {
        if (!file && esp_timer_get_time() / 1000 - begun_ms > kMaxSessionMs) {
            ESP_LOGI(kTag, "Session limit reached, stopping");
            break;
        }
        int count;
        if (file) {
            while (hold_ && !stop_requested_)
                vTaskDelay(pdMS_TO_TICKS(25));
            if (stop_requested_)
                break;
            count = file->Read(input.data() + buffered, input.size() - buffered);
            if (count < 0 || static_cast<size_t>(count) > input.size() - buffered) {
                error = "Ошибка чтения SD";
                break;
            }
        } else {
            auto read = http->Read(reinterpret_cast<char*>(input.data() + buffered),
                                   input.size() - buffered);
            if (!read) {
                error = std::string("сеть: ") + read.error().Name();
                break;
            }
            count = *read;
        }
        if (!started && esp_timer_get_time() / 1000 - begun_ms > 15000) {
            error = "нет декодируемых аудиокадров";
            break;
        }
        if (count <= 0) {
            break;  // The stream ended.
        }
        buffered += static_cast<size_t>(count);
        // Prime once. The HTTP client's bounded receive queue then refills
        // while I2S consumes this first batch.
        if (!file && !started && buffered < input.size()) {
            continue;
        }
        esp_audio_simple_dec_raw_t raw = {};
        raw.buffer = input.data();
        raw.len = static_cast<uint32_t>(buffered);
        buffered = 0;
        while (raw.len > 0 && !stop_requested_.load() && error.empty()) {
            esp_audio_simple_dec_out_t out = {};
            out.buffer = frame.data();
            out.len = static_cast<uint32_t>(frame.size());
            raw.consumed = 0;
            const auto result = esp_audio_simple_dec_process(decoder, &raw, &out);
            if (result != ESP_AUDIO_ERR_OK || raw.consumed > raw.len ||
                (!raw.consumed && !out.decoded_size)) {
                error = "ошибка декодирования аудио: " + std::to_string(result);
                break;
            }
            if (file)
                offset_ += raw.consumed;
            raw.buffer += raw.consumed;
            raw.len -= raw.consumed;
            if (!out.decoded_size) {
                continue;
            }
            if (!info.sample_rate) {
                if (esp_audio_simple_dec_get_info(decoder, &info) != ESP_AUDIO_ERR_OK ||
                    info.sample_rate < 8000 || info.sample_rate > 48000 ||
                    info.bits_per_sample != 16 || (info.channel != 1 && info.channel != 2)) {
                    error = "неподдерживаемый формат аудио";
                    break;
                }
                ESP_LOGI(kTag, "%s %d kbps, %lu Hz, %u channels -> %d Hz mono",
                         stream.aac ? "AAC" : "MP3", stream.bitrate,
                         static_cast<unsigned long>(info.sample_rate), info.channel, output_rate);
                resampler.Reset(info.sample_rate, output_rate);
                // Only the player waits. Keep the request alive until the main
                // task acknowledges it, even if Stop arrives in the meantime.
                std::atomic<bool> ready{false};
                Application::GetInstance().Schedule([this, &ready]() {
                    if (!stop_requested_.load() &&
                        !Application::GetInstance().PrepareRadioPlayback()) {
                        Stop();
                    }
                    ready.store(true);
                });
                while (!ready.load()) {
                    vTaskDelay(1);
                }
                if (stop_requested_.load()) {
                    break;
                }
                SetDisplayMessage(station.name.empty() ? "Радио" : station.name.c_str());
            }
            const size_t channels = info.channel;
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
                    if (stop_requested_.load()) {
                        break;
                    }
                    if (codec->WritePlayback(pending.data(), kWriteFrames) != kWriteFrames) {
                        error = "ошибка вывода звука";
                        break;
                    }
                    const int64_t now_ms = esp_timer_get_time() / 1000;
                    if (last_write_ms && now_ms - last_write_ms > 60) {
                        ESP_LOGW(kTag, "PCM write gap: %lld ms",
                                 static_cast<long long>(now_ms - last_write_ms));
                    }
                    last_write_ms = now_ms;
                    played_ms += static_cast<int64_t>(pending.size()) * 1000 / output_rate;
                    pending.clear();
                    if (played_ms % 1000 == 0) {
                        std::lock_guard<std::mutex> lock(mutex_);
                        status_.played_ms = played_ms;
                    }
                    if (!started) {
                        started = true;
                        {
                            std::lock_guard<std::mutex> lock(mutex_);
                            diagnostics::Record(diagnostics::PlayerStart);
                            status_.state = State::kPlaying;
                            status_.started_at_ms = esp_timer_get_time() / 1000;
                        }
                        StartedCallback callback;
                        {
                            std::lock_guard<std::mutex> lock(mutex_);
                            callback = on_started_;
                        }
                        if (!file && callback) {
                            callback(stream);
                        }
                    }
                }
            }
        }
    }

    if (!started && error.empty() && !stop_requested_.load()) {
        error = "поток без звука";
    }
    // Drain the last partial block so the stop is not cut mid-word.
    if (!stop_requested_.load() && error.empty() && !pending.empty()) {
        codec->WritePlayback(pending.data(), static_cast<int>(pending.size()));
    }
    esp_audio_simple_dec_close(decoder);
    if (http)
        http->Close();
    SetDisplayMessage("");
    {
        std::lock_guard<std::mutex> lock(mutex_);
        status_.played_ms = played_ms;
        status_.state = error.empty() ? State::kStopped : State::kError;
        status_.error = error;
    }
    diagnostics::Record(error.empty() ? diagnostics::PlayerStop : diagnostics::PlayerError);
    if (!error.empty()) {
        ESP_LOGW(kTag, "Stopped with error: %s", error.c_str());
    } else {
        ESP_LOGI(kTag, "Stopped after %lld ms", static_cast<long long>(played_ms));
    }
}

}  // namespace radio
