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
}

namespace panel::auth {
namespace {
constexpr char kNamespace[] = "panel_auth";
constexpr char kKey[] = "access_v1";
constexpr int64_t kSecond = 1000000;
constexpr int64_t kResultLifetime = 30 * kSecond;
constexpr size_t kLength = 26;
using Digest = std::array<uint8_t, 32>;
struct Credential {
    std::array<uint8_t, 16> salt{};
    Digest password{};
    Digest recovery{};
};
static_assert(sizeof(Credential) == 80);

struct Session {
    std::string token;
    int64_t expires = 0;
};
Mode mode = Mode::StorageError;
Credential saved{};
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

bool Derive(std::string_view password, const Credential& record, Digest& out) {
    psa_key_derivation_operation_t op = PSA_KEY_DERIVATION_OPERATION_INIT;
    bool ok = psa_key_derivation_setup(&op, PSA_ALG_PBKDF2_HMAC(PSA_ALG_SHA_256)) == PSA_SUCCESS &&
              psa_key_derivation_input_integer(&op, PSA_KEY_DERIVATION_INPUT_COST, 600000) ==
                  PSA_SUCCESS &&
              psa_key_derivation_input_bytes(&op, PSA_KEY_DERIVATION_INPUT_SALT, record.salt.data(),
                                             record.salt.size()) == PSA_SUCCESS &&
              psa_key_derivation_input_bytes(&op, PSA_KEY_DERIVATION_INPUT_PASSWORD,
                                             reinterpret_cast<const uint8_t*>(password.data()),
                                             password.size()) == PSA_SUCCESS &&
              psa_key_derivation_output_bytes(&op, out.data(), out.size()) == PSA_SUCCESS;
    psa_key_derivation_abort(&op);
    return ok;
}

// The worker owns all fields except ticket until its release-store. Only
// Finish can commit changes, so an abandoned job never enables protection.
struct Job {
    Action action;
    std::string current, password, ticket, recovery;
    Credential record;
    int64_t completed = 0;
    std::atomic<Result> result{Result::Pending};

    Result Run() {
        if (psa_crypto_init() != PSA_SUCCESS)
            return Result::Unavailable;
        if (action != Action::Enable) {
            Digest actual;
            bool recover = action == Action::Recover;
            if (!(recover ? HashCode(current, actual) : Derive(current, record, actual)))
                return Result::Unavailable;
            const auto& expected = recover ? record.recovery : record.password;
            if (mbedtls_ct_memcmp(actual.data(), expected.data(), actual.size()) != 0)
                return Result::Invalid;
        }
        if (action != Action::Login && action != Action::Disable) {
            esp_fill_random(record.salt.data(), record.salt.size());
            recovery = Generate();
            if (!HashCode(recovery, record.recovery) || !Derive(password, record, record.password))
                return Result::Unavailable;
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
    if (err == ESP_OK)
        err = nvs_commit(handle);
    nvs_close(handle);
    sessions = {};
    mode = Mode::StorageError;
    if (err != ESP_OK)
        return false;
    saved = value ? *value : Credential{};
    mode = value ? Mode::Protected : Mode::Open;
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
    if (done.action != Action::Login) {
        if (!Store(&done.record))
            return Result::Unavailable;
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
    auto err = nvs_open(kNamespace, NVS_READONLY, &handle);
    if (err == ESP_OK) {
        size_t length = sizeof(saved);
        err = nvs_get_blob(handle, kKey, &saved, &length);
        nvs_close(handle);
        if (err == ESP_OK && length != sizeof(saved))
            return Mode::StorageError;
    }
    if (err == ESP_ERR_NVS_NOT_FOUND)
        mode = Mode::Open;
    else if (err == ESP_OK)
        mode = Mode::Protected;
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
    if (current.size() > 128 || password.size() > 128 ||
        (action != Action::Login && action != Action::Disable && password.size() < 8))
        return Result::Invalid;
    job.reset(new (std::nothrow) Job);
    if (!job)
        return Result::Unavailable;
    job->record = saved;
    job->action = action;
    job->current = current;
    job->password = password;
    job->ticket = Generate();
    if (xTaskCreate(Worker, "panel_auth", 6144, job.get(), tskIDLE_PRIORITY, nullptr) != pdPASS) {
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
