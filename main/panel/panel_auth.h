#pragma once

#include <string>
#include <string_view>

namespace panel::auth {
enum class Mode { Open, Protected, StorageError };
enum class Action { Login, Enable, Change, Disable, Recover };
enum class Result { Success, Pending, Invalid, Limited, Busy, Unavailable };

struct Reply {
    std::string ticket;
    std::string cookie;
    std::string recovery;
};

// All request methods run on the single HTTP server task. Stop clears state
// only after that task exits. Verification runs separately at low priority.
Mode GetMode();
bool Allow(std::string_view cookie);
Result Begin(Action action, std::string_view current, std::string_view password, Reply& reply);
Result Finish(std::string_view ticket, Reply& reply);
void Logout(std::string_view cookie);
void ClearSessions();
}  // namespace panel::auth
