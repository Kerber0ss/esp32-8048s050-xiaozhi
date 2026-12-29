#include "panel_auth.h"

#include <esp_random.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs.h>
#include <psa/crypto.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <memory>
#include <new>

extern "C" {
#include <mbedtls/constant_time.h>
#include "pbkdf2.h"
#include "sha2.h"
}

namespace panel::auth {
namespace {
constexpr char kNamespace[] = "panel_auth";
constexpr char kKey[] = "access_v2";
constexpr char kLegacyKey[] = "access_v1";
constexpr int64_t kSecond = 1000000;
constexpr int64_t kResultLifetime = 30 * kSecond;
constexpr size_t kLength = 26;
constexpr size_t kMinPassword = 8;
constexpr size_t kMaxPassword = 128;
constexpr UBaseType_t kWorkerPriority = tskIDLE_PRIORITY + 1;
using Digest = std::array<uint8_t, 32>;
static_assert(sizeof(cf_sha256_context) <= sizeof(cf_chash_ctx));
static_assert(CF_SHA256_BLOCKSZ <= CF_CHASH_MAXBLK && CF_SHA256_HASHSZ <= CF_MAXHASH);
struct Credential {
    std::array<uint8_t, kMaxPassword> password{};
    uint8_t password_size = 0;
    Digest recovery{};
};
static_assert(sizeof(Credential) == kMaxPassword + 1 + 32);
struct LegacyCredential {
    std::array<uint8_t, 16> salt{};
    Digest password{};
    Digest recovery{};
};
static_assert(sizeof(LegacyCredential) == 80);

struct Session {
    std::string token;
    int64_t expires = 0;
};
Mode mode = Mode::StorageError;
Credential saved{};
LegacyCredential legacy_saved{};
bool legacy = false;
std::array<Session, 4> sessions;
unsigned failures = 0;
int64_t blocked_until = 0;

std::string Generate() {
    constexpr char alphabet[] = "abcdefghijkmnpqrstuvwxyz23456789";
    static_assert(sizeof(alphabet) == 33);
    uint8_t bytes[kLength];
    esp_fill_random(bytes, sizeof(bytes));
    std::string result(kLength, ' ');
    for (size_t i = 0; i < kLength; ++i)
        result[i] = alphabet[bytes[i] & 31];
    return result;
}

bool Equal(std::string_view a, std::string_view b) {
    return a.size() == kLength && b.size() == kLength &&
           mbedtls_ct_memcmp(a.data(), b.data(), kLength) == 0;
}

// Only for the independently generated 130-bit recovery code.
bool HashCode(std::string_view in, Digest& out) {
    size_t written = 0;
    return psa_hash_compute(PSA_ALG_SHA_256, reinterpret_cast<const uint8_t*>(in.data()), in.size(),
                            out.data(), out.size(), &written) == PSA_SUCCESS &&
           written == out.size();
}

bool MatchPassword(std::string_view password, const Credential& record) {
    return password.size() == record.password_size &&
           mbedtls_ct_memcmp(password.data(), record.password.data(), password.size()) == 0;
}

void DeriveLegacy(std::string_view password, const LegacyCredential& record, Digest& out) {
    constexpr uint32_t kIterations = 600000;
    // Only used to verify and migrate old access_v1 records.
    cf_pbkdf2_hmac(reinterpret_cast<const uint8_t*>(password.data()), password.size(),
                   record.salt.data(), record.salt.size(), kIterations, out.data(), out.size(),
                   &cf_sha256);
}

// The worker owns all fields except ticket until its release-store. Only
// Finish can commit changes, so an abandoned job never enables protection.
struct Job {
    Action action;
    std::string current, password, ticket, recovery;
    Credential record;
    bool has_legacy = false;
    bool migrate = false;
    LegacyCredential legacy_record;
    int64_t completed = 0;
    std::atomic<Result> result{Result::Pending};

    void SetPassword(std::string_view value) {
        record.password = {};
        record.password_size = static_cast<uint8_t>(value.size());
        std::copy(value.begin(), value.end(), record.password.begin());
    }

    Result Run() {
        if (psa_crypto_init() != PSA_SUCCESS)
            return Result::Unavailable;
        if (action != Action::Enable) {
            if (action == Action::Recover) {
                Digest actual;
                if (!HashCode(current, actual))
                    return Result::Unavailable;
                if (mbedtls_ct_memcmp(actual.data(), record.recovery.data(), actual.size()) != 0)
                    return Result::Invalid;
            } else if (has_legacy) {
                Digest actual;
                DeriveLegacy(current, legacy_record, actual);
                if (mbedtls_ct_memcmp(actual.data(), legacy_record.password.data(),
                                      actual.size()) != 0)
                    return Result::Invalid;
                if (action == Action::Login) {
                    SetPassword(current);
                    record.recovery = legacy_record.recovery;
                    migrate = true;
                }
            } else if (!MatchPassword(current, record)) {
                return Result::Invalid;
            }
        }
        if (action != Action::Login && action != Action::Disable) {
            recovery = Generate();
            if (!HashCode(recovery, record.recovery))
                return Result::Unavailable;
            SetPassword(password);
        }
        return Result::Success;
    }
};
std::unique_ptr<Job> job;

struct Completion {
    std::string ticket;
    Reply reply;
    Result result = Result::Invalid;
    int64_t expires = 0;
};
Completion completion;

void Worker(void* arg) {
    auto* task = static_cast<Job*>(arg);
    Result result = task->Run();
    std::fill(task->current.begin(), task->current.end(), 0);
    std::fill(task->password.begin(), task->password.end(), 0);
    task->completed = esp_timer_get_time();
    task->result.store(result);
    vTaskDelete(nullptr);
}

bool Store(const Credential* value) {
    nvs_handle_t handle;
    if (nvs_open(kNamespace, NVS_READWRITE, &handle) != ESP_OK)
        return false;
    auto err =
        value ? nvs_set_blob(handle, kKey, value, sizeof(*value)) : nvs_erase_key(handle, kKey);
    if (!value && err == ESP_ERR_NVS_NOT_FOUND)
        err = ESP_OK;
    if (err == ESP_OK) {
        auto legacy_err = nvs_erase_key(handle, kLegacyKey);
        if (legacy_err != ESP_OK && legacy_err != ESP_ERR_NVS_NOT_FOUND)
            err = legacy_err;
    }
    if (err == ESP_OK)
        err = nvs_commit(handle);
    nvs_close(handle);
    sessions = {};
    mode = Mode::StorageError;
    saved = {};
    legacy_saved = {};
    legacy = false;
    if (err != ESP_OK)
        return false;
    if (value) {
        saved = *value;
        mode = Mode::Protected;
    } else {
        mode = Mode::Open;
    }
    return true;
}

Result Complete() {
    auto result = job->result.load();
    if (result == Result::Invalid) {
        if (++failures >= 5) {
            blocked_until = esp_timer_get_time() + 60 * kSecond;
            failures = 0;
            return Result::Limited;
        }
    }
    return result;
}

Result ApplyResult(const Job& done, Result result, Reply& reply) {
    if (result != Result::Success)
        return result;
    failures = 0;
    if (done.action == Action::Disable)
        return Store(nullptr) ? Result::Success : Result::Unavailable;
    if (done.action != Action::Login || done.migrate) {
        if (!Store(&done.record))
            return Result::Unavailable;
        if (done.action != Action::Login)
            reply.recovery = done.recovery;
    }
    auto slot = std::min_element(sessions.begin(), sessions.end(),
                                 [](auto& a, auto& b) { return a.expires < b.expires; });
    reply.cookie = Generate();
    *slot = {reply.cookie, esp_timer_get_time() + 8 * 3600 * kSecond};
    return Result::Success;
}
}  // namespace

Mode GetMode() {
    if (mode != Mode::StorageError)
        return mode;
    nvs_handle_t handle;
    if (nvs_open(kNamespace, NVS_READONLY, &handle) != ESP_OK)
        return mode;
    Credential loaded{};
    size_t length = sizeof(loaded);
    auto err = nvs_get_blob(handle, kKey, &loaded, &length);
    if (err == ESP_OK) {
        nvs_close(handle);
        if (length == sizeof(loaded) && loaded.password_size >= kMinPassword &&
            loaded.password_size <= kMaxPassword) {
            saved = loaded;
            legacy = false;
            mode = Mode::Protected;
        }
        return mode;
    }
    if (err != ESP_ERR_NVS_NOT_FOUND) {
        nvs_close(handle);
        return mode;
    }
    LegacyCredential legacy_loaded{};
    size_t legacy_length = sizeof(legacy_loaded);
    err = nvs_get_blob(handle, kLegacyKey, &legacy_loaded, &legacy_length);
    nvs_close(handle);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        saved = {};
        legacy_saved = {};
        legacy = false;
        mode = Mode::Open;
    } else if (err == ESP_OK && legacy_length == sizeof(legacy_loaded)) {
        legacy_saved = legacy_loaded;
        legacy = true;
        mode = Mode::Protected;
    }
    return mode;
}

bool Allow(std::string_view cookie) {
    if (GetMode() == Mode::Open)
        return true;
    auto now = esp_timer_get_time();
    return mode == Mode::Protected &&
           std::any_of(sessions.begin(), sessions.end(),
                       [&](const Session& s) { return s.expires > now && Equal(s.token, cookie); });
}

Result Begin(Action action, std::string_view current, std::string_view password, Reply& reply) {
    auto now = esp_timer_get_time();
    if (job) {
        if (job->result.load() == Result::Pending)
            return Result::Busy;
        if (!job->ticket.empty() && now - job->completed < kResultLifetime)
            return Result::Busy;
        Complete();
        job.reset();
    }
    if (now < blocked_until)
        return Result::Limited;
    if (GetMode() == Mode::StorageError || (mode == Mode::Open) != (action == Action::Enable))
        return Result::Unavailable;
    if (current.size() > kMaxPassword || password.size() > kMaxPassword ||
        (action != Action::Login && action != Action::Disable && password.size() < kMinPassword))
        return Result::Invalid;
    job.reset(new (std::nothrow) Job);
    if (!job)
        return Result::Unavailable;
    job->record = saved;
    job->has_legacy = legacy;
    if (legacy) {
        job->legacy_record = legacy_saved;
        job->record.recovery = legacy_saved.recovery;
    }
    job->action = action;
    job->current = current;
    job->password = password;
    job->ticket = Generate();
    if (xTaskCreate(Worker, "panel_auth", 6144, job.get(), kWorkerPriority, nullptr) != pdPASS) {
        job.reset();
        return Result::Unavailable;
    }
    completion = {};
    reply.ticket = job->ticket;
    return Result::Pending;
}

Result Finish(std::string_view ticket, Reply& reply) {
    const auto now = esp_timer_get_time();
    if (completion.expires <= now)
        completion = {};
    if (!job || !Equal(ticket, job->ticket)) {
        if (Equal(ticket, completion.ticket)) {
            reply = completion.reply;
            return completion.result;
        }
        return Result::Invalid;
    }
    if (job->result.load() == Result::Pending)
        return Result::Pending;
    const auto result = Complete();
    auto done = std::move(job);
    if (now - done->completed >= kResultLifetime)
        return Result::Unavailable;
    Reply completed_reply;
    const auto finished = ApplyResult(*done, result, completed_reply);
    // A lost response can be fetched again using the same ticket. Never
    // repeat the credential update, rate limit accounting or session creation.
    completion = {std::move(done->ticket), std::move(completed_reply), finished,
                  done->completed + kResultLifetime};
    reply = completion.reply;
    return finished;
}

void Logout(std::string_view cookie) {
    if (Equal(cookie, completion.reply.cookie))
        completion = {};
    for (auto& s : sessions)
        if (Equal(s.token, cookie))
            s = {};
}

void ClearSessions() {
    sessions = {};
    completion = {};
    if (job)
        job->ticket.clear();
}
}  // namespace panel::auth
