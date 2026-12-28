#pragma once
#include <chrono>
#include <cstdio>
#include <ctime>
#include <string>
#include <vector>
#include "cjson_utils.h"

namespace ha {
struct Span {
    int start, end;  // Local minutes from midnight, end exclusive.
    bool powered;
};

inline const char* Field(const cJSON* item, const char* key) {
    auto* v = cJSON_GetObjectItemCaseSensitive(item, key);
    return cJSON_IsString(v) ? v->valuestring : "";
}

// HA history can use UTC or explicit offsets and fractional seconds.
inline time_t Instant(const char* text) {
    using namespace std::chrono;
    int y, m, d, h, min, s, n = 0;
    if (sscanf(text, "%4d-%2d-%2dT%2d:%2d:%2d%n", &y, &m, &d, &h, &min, &s, &n) != 6 || y < 2024 ||
        y > 2100 || m < 1 || d < 1 || h < 0 || h > 23 || min < 0 || min > 59 || s < 0 || s > 59)
        return 0;
    year_month_day date{year{y}, month{unsigned(m)}, day{unsigned(d)}};
    if (!date.ok())
        return 0;
    text += n;
    if (*text == '.') {
        ++text;
        while (*text >= '0' && *text <= '9')
            ++text;
    }
    int offset = 0;
    if (*text != 'Z' || text[1]) {
        int oh, om;
        if ((*text != '+' && *text != '-') || sscanf(text + 1, "%2d:%2d%n", &oh, &om, &n) != 2 ||
            n != 5 || text[6] || oh < 0 || oh > 14 || om < 0 || om > 59)
            return 0;
        offset = (*text == '-' ? -1 : 1) * (oh * 60 + om);
    }
    return duration_cast<seconds>(sys_days{date}.time_since_epoch()).count() + 3600 * h +
           60 * (min - offset) + s;
}

inline int Minute(time_t t) {
    tm local{};
    localtime_r(&t, &local);
    return local.tm_hour * 60 + local.tm_min;
}

inline time_t Midnight(time_t now, int days) {
    tm local{};
    localtime_r(&now, &local);
    local.tm_mday += days;
    local.tm_hour = local.tm_min = local.tm_sec = 0;
    local.tm_isdst = -1;
    return mktime(&local);
}

inline std::string Utc(time_t t) {
    tm utc{};
    gmtime_r(&t, &utc);
    char buf[32]{};
    strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &utc);
    return buf;
}

struct Timeline {
    std::vector<Span> today, tomorrow, actual;
    std::string notice, grid_since;
    int minute = -1;
    bool has_plan = false, tomorrow_published = false;
    bool plan_failed = false, history_failed = false;

    bool ParseHistory(const cJSON* rows, time_t now) {
        if (!cJSON_IsArray(rows) || cJSON_GetArraySize(rows) > 96)
            return false;
        auto start = Midnight(now, 0), middle = Midnight(now, 1);
        auto add = [](std::vector<Span>& bars, time_t from, time_t to, time_t low, time_t high,
                      bool on) {
            if (from >= high || to <= low || from >= to)
                return;
            int a = from <= low ? 0 : Minute(from), b = to >= high ? 1440 : Minute(to);
            if (b > a)
                bars.push_back({a, b, on});
        };
        time_t previous = 0;
        std::string state;
        const cJSON* row;
        cJSON_ArrayForEach (row, rows) {
            auto t = Instant(Field(row, "last_changed"));
            if (!t || t < previous || t > now + 60)
                return false;
            if (state == "on" || state == "off")
                add(actual, previous, t, start, middle, state == "on");
            previous = t;
            state = Field(row, "state");
        }
        if (state == "on" || state == "off")
            add(actual, previous, now, start, middle, state == "on");
        return true;
    }
};
}  // namespace ha
