#pragma once

#include <algorithm>
#include <cstring>
#include "power_timeline.h"

namespace ha::sumy {
inline bool ValidQueue(const std::string& value) {
    return value.size() == 3 && value[0] >= '1' && value[0] <= '6' && value[1] == '.' &&
           (value[2] == '1' || value[2] == '2');
}

inline int Clock(const char* value) {
    if (strlen(value) != 5 || value[2] != ':')
        return -1;
    for (int i : {0, 1, 3, 4})
        if (value[i] < '0' || value[i] > '9')
            return -1;
    int h = (value[0] - '0') * 10 + value[1] - '0', m = (value[3] - '0') * 10 + value[4] - '0';
    return (m < 60 && h * 60 + m <= 1440) ? h * 60 + m : -1;
}

struct Day {
    bool published = false;
    std::vector<Span> outages;
    bool Parse(const cJSON* day, const std::string& queue, time_t date) {
        char expected[16]{};
        tm local{};
        localtime_r(&date, &local);
        strftime(expected, sizeof(expected), "%d.%m.%Y", &local);
        if (!cJSON_IsObject(day) || strcmp(Field(day, "date_today"), expected))
            return false;
        if (cJSON_GetObjectItemCaseSensitive(day, "cherga_n") && queue != Field(day, "cherga_n"))
            return false;
        auto missing = cJSON_GetObjectItemCaseSensitive(day, "no_data");
        if (!cJSON_IsBool(missing))
            return false;
        if (cJSON_IsTrue(missing))
            return true;
        // Some published half-hour grids contain only status 3, with the actual
        // planned outages supplied separately in lst_time_disc. Take the union.
        for (bool extra : {false, true}) {
            auto list =
                cJSON_GetObjectItemCaseSensitive(day, extra ? "lst_time_disc" : "gpv_schedule");
            if (extra && (!list || cJSON_IsNull(list)))
                continue;
            if (!cJSON_IsArray(list) || cJSON_GetArraySize(list) > 96)
                return false;
            const cJSON* item;
            cJSON_ArrayForEach (item, list) {
                if (cJSON_GetObjectItemCaseSensitive(item, "cherga") &&
                    queue != Field(item, "cherga"))
                    return false;
                int a = Clock(Field(item, "start_time")), b = Clock(Field(item, "end_time"));
                if (b == 0 && a > 0)
                    b = 1440;
                if (a < 0 || b <= a)
                    return false;
                if (!extra) {
                    auto status = cJSON_GetObjectItemCaseSensitive(item, "status");
                    if (!cJSON_IsNumber(status))
                        return false;
                    if (status->valuedouble == 3)
                        continue;
                    if (status->valuedouble != 1)
                        return false;
                }
                outages.push_back({a, b, false});
            }
        }
        std::sort(outages.begin(), outages.end(),
                  [](const Span& a, const Span& b) { return a.start < b.start; });
        size_t n = 0;
        for (auto slot : outages) {
            if (n && slot.start <= outages[n - 1].end)
                outages[n - 1].end = std::max(outages[n - 1].end, slot.end);
            else
                outages[n++] = slot;
        }
        outages.resize(n);
        published = true;
        return true;
    }
};
struct Schedule {
    Day today, tomorrow;
    bool Parse(const cJSON* root, const std::string& queue, time_t now) {
        auto data = cJSON_GetObjectItemCaseSensitive(root, "data");
        if (!ValidQueue(queue) || !today.Parse(data, queue, now))
            return false;
        auto next = cJSON_GetObjectItemCaseSensitive(data, "dict_tom");
        return !next || cJSON_IsNull(next) || tomorrow.Parse(next, queue, Midnight(now, 1));
    }
};
}  // namespace ha::sumy
