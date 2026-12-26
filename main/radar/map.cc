#include "map.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <string_view>
#include "cjson_utils.h"
namespace radar {
namespace {
#include "geometry.inc"
static_assert(kWidth == Width && kHeight == Height && std::size(kIds) == Snapshot{}.levels.size());
const cJSON* field(const cJSON* obj, const char* key) {
    return cJSON_GetObjectItemCaseSensitive(obj, key);
}
double number(const cJSON* obj, const char* key) { return cJSON_GetNumberValue(field(obj, key)); }
std::string_view str(const cJSON* obj, const char* key) {
    const char* s = cJSON_GetStringValue(field(obj, key));
    return s ? s : "";
}
int lifetime(const cJSON* source, double elapsed, bool target) {
    double age = number(source, "age");
    if (!cJSON_IsTrue(field(source, "fresh")) || !(age >= 0 && age < 30))
        return 0;
    double left = 30 - age;
    auto snapshot = field(source, "snapshotAge");
    if (target && snapshot && !cJSON_IsNull(snapshot)) {
        double ttl = number(source, "ttl"), a = cJSON_GetNumberValue(snapshot);
        if (!(a >= 0 && ttl > a && std::isfinite(ttl)))
            return 0;
        left = std::min(left, ttl - a);
    }
    return int(std::max(0., left - elapsed) * 1000);
}
// NEPTUN uses UTC ISO 8601 with optional fractional seconds. Avoid mktime,
// which applies the device timezone and can shift the start by hours.
int64_t utc(std::string_view text) {
    using namespace std::chrono;
    if (text.size() < 20 || text[4] != '-' || text[7] != '-' || text[10] != 'T' ||
        text[13] != ':' || text[16] != ':')
        return 0;
    auto digits = [&](int pos, int len = 2) {
        int n = 0;
        for (int i = pos; i < pos + len; ++i) {
            if (text[i] < '0' || text[i] > '9')
                return -1;
            n = n * 10 + text[i] - '0';
        }
        return n;
    };
    int y = digits(0, 4), m = digits(5), d = digits(8), h = digits(11), min = digits(14),
        sec = digits(17);
    if (y < 2000 || m < 1 || d < 1 || h < 0 || h > 23 || min < 0 || min > 59 || sec < 0 || sec > 59)
        return 0;
    year_month_day date{year(y), month(unsigned(m)), day(unsigned(d))};
    if (!date.ok())
        return 0;
    auto suffix = text.substr(19);
    if (suffix.front() == '.') {
        suffix.remove_prefix(1);
        auto end = suffix.find_first_not_of("0123456789");
        if (!end || end == std::string_view::npos)
            return 0;
        suffix.remove_prefix(end);
    }
    if (suffix != "Z" && suffix != "+00:00")
        return 0;
    return duration_cast<seconds>(sys_days(date).time_since_epoch()).count() + 3600 * h + 60 * min +
           sec;
}
void region(const cJSON* item, Snapshot& data) {
    auto id = str(item, "id"), level = str(item, "level");
    for (size_t i = 1; i < std::size(kIds); ++i) {
        if (id != kIds[i])
            continue;
        data.levels[i] = level == "red"      ? Level::Red
                         : level == "yellow" ? Level::Yellow
                         : level == "none"   ? Level::Clear
                                             : Level::Unknown;
        if (data.district && (int(i) == data.district || int(i) == Parent(data.district))) {
            auto current = data.levels[i];
            if (current == Level::Red || current == Level::Yellow) {
                const cJSON* alert;
                cJSON_ArrayForEach (alert, field(item, "alerts")) {
                    if (str(alert, "level") != level)
                        continue;
                    int64_t t = utc(str(alert, "since"));
                    if (t && (!data.since || t < data.since))
                        data.since = t;
                }
            }
        }
        break;
    }
}
void target(const cJSON* item, Snapshot& data) {
    auto kind = str(item, "kind");
    // Count explicit district assignments only. Never assign an oblast-wide
    // marker to every district, or use the limited drawing buffer for totals.
    if (data.district && str(item, "districtId") == AreaKey(data.district)) {
        double count = number(item, "count");
        int n = (count >= 1 && count <= 9999 && trunc(count) == count) ? int(count) : 1;
        data.total += n;
        if (kind == "drone" || kind == "shahed" || kind == "shahed-jet" || kind == "fpv" ||
            kind == "recon")
            data.drones += n;
        else if (kind == "missile" || kind == "ballistic" || kind == "banderol")
            data.missiles += n;
        else if (kind == "mig31k" || kind == "aircraft")
            data.planes += n;
        else if (kind == "airbomb")
            data.bombs += n;
        else
            data.other += n;
    }
    if (cJSON_IsTrue(field(item, "areaOnly"))) {
        ++data.area;
        return;
    }
    double lon = number(item, "lon"), lat = number(item, "lat"), heading = number(item, "heading");
    if (!(lon >= 20 && lon <= 42 && lat >= 43 && lat <= 54)) {
        ++data.skipped;
        return;
    }
    constexpr double rad = 3.141592653589793 / 180;
    int x = lround((lon - kLeft) * kScale),
        y = lround((kTop - asinh(tan(lat * rad)) / rad) * kScale);
    if (x < 0 || x >= Width || y < 0 || y >= Height || data.n >= int(data.markers.size())) {
        ++data.skipped;
        return;
    }
    Marker& m = data.markers[data.n++];
    m = {int16_t(x), int16_t(y), int16_t(heading >= 0 && heading <= 360 ? lround(heading) : -1),
         Kind::Other, 0xbcc7d5};
    if (kind == "drone" || kind == "shahed" || kind == "fpv" || kind == "shahed-jet") {
        m.kind = Kind::Drone;
        m.color = kind == "fpv" ? 0xfff9ec : kind == "shahed-jet" ? 0xff6068 : 0x72d1ff;
    } else if (kind == "missile" || kind == "ballistic") {
        m.kind = Kind::Missile;
        m.color = kind == "ballistic" ? 0xff454f : 0xff9b42;
    } else if (kind == "airbomb") {
        m.kind = Kind::Bomb;
        m.color = 0xffda63;
    } else if (kind == "mig31k" || kind == "recon" || kind == "banderol" || kind == "aircraft") {
        m.kind = Kind::Plane;
        m.color = kind == "banderol" ? 0xff6068 : 0xffda63;
    }
}
// Limit cJSON recursion on untrusted input before parsing individual records.
bool shallow(std::string_view json) {
    int depth = 0;
    bool quoted = false;
    for (size_t i = 0; i < json.size(); ++i) {
        char ch = json[i];
        if (!ch)
            return false;
        if (quoted && ch == '\\') {
            ++i;
            continue;
        }
        if (ch == '"')
            quoted = !quoted;
        if (quoted)
            continue;
        if ((ch == '{' || ch == '[') && ++depth > 12)
            return false;
        if ((ch == '}' || ch == ']') && --depth < 0)
            return false;
    }
    return !quoted && !depth;
}
uint16_t rgb(uint32_t c) { return ((c >> 8) & 0xf800) | ((c >> 5) & 0x07e0) | ((c >> 3) & 31); }
}  // namespace
int AreaIndex(std::string_view key) {
    for (size_t i = 1; i < std::size(kIds); ++i)
        if (key == kIds[i])
            return i;
    return 0;
}
int Parent(int i) { return i > 0 && i < int(std::size(kIds)) ? kParents[i] : 0; }
const char* AreaKey(int i) { return Parent(i) ? kIds[i] : ""; }
const char* AreaName(int i) { return Parent(i) ? kNames[i] : ""; }
bool IsDistrict(int i) {
    if (!Parent(i))
        return false;
    if (Parent(i) != i)
        return true;
    // Kyiv city and Sevastopol are reported as their own districts.
    return std::count(std::begin(kParents), std::end(kParents), i) == 1;
}
bool Parse(std::string_view body, Snapshot& out, double now, int district) {
    out.district = IsDistrict(district) ? district : 0;
    if (body.empty() || !shallow(body))
        return false;
    const char* p = body.data();
    const char* end = p + body.size();
    auto take = [&](char c) {
        while (p < end && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t'))
            ++p;
        if (p == end)
            return c == 0;
        if (*p != c)
            return false;
        ++p;
        return true;
    };
    auto read = [&]() { return CJsonUniquePtr(cJSON_ParseWithLengthOpts(p, end - p, &p, false)); };
    if (!take('{'))
        return false;
    double stamp = 0;
    CJsonUniquePtr sources;
    unsigned seen = 0;
    do {
        auto key = read();
        if (!cJSON_IsString(key.get()) || !take(':'))
            return false;
        std::string_view name = key->valuestring;
        unsigned bit = name == "regions" ? 1 : name == "districts" ? 2 : name == "targets" ? 4 : 0;
        if (bit) {
            if ((seen & bit) || !take('['))
                return false;
            seen |= bit;
            if (take(']'))
                continue;
            do {
                auto row = read();
                if (!cJSON_IsObject(row.get()))
                    return false;
                if (bit == 4)
                    target(row.get(), out);
                else
                    region(row.get(), out);
            } while (take(','));
            if (!take(']'))
                return false;
        } else {
            auto v = read();
            if (!v)
                return false;
            if (name == "sources")
                sources = std::move(v);
            if (name == "generatedAt")
                stamp = cJSON_GetNumberValue(v.get());
        }
    } while (take(','));
    if (!take('}') || !take(0) || seen != 7 || !sources || !(stamp > 0 && std::isfinite(stamp)))
        return false;
    if (stamp > 4102444800.)
        return false;
    out.generated = int64_t(stamp);
    if (out.since > out.generated)
        out.since = 0;
    out.level = out.levels[out.district];
    auto parent = out.levels[Parent(out.district)];
    if (parent >= Level::Yellow)
        out.level = std::max(out.level, parent);
    double elapsed = now > 1700000000 ? std::max(0., now - stamp) : 0;
    if (now > 1700000000 && stamp > now + 30)
        return false;
    out.alerts_ms = lifetime(field(sources.get(), "alerts"), elapsed, false);
    out.targets_ms = lifetime(field(sources.get(), "targets"), elapsed, true);
    if (std::all_of(out.levels.begin(), out.levels.end(),
                    [](Level l) { return l == Level::Unknown; }))
        out.alerts_ms = 0;
    out.valid = true;
    return true;
}

void Paint(uint16_t* pixels, const Snapshot& data, bool alerts, bool targets) {
    uint16_t palette[std::size(kIds)]{};
    constexpr uint32_t colors[] = {0x485669, 0x214347, 0xf6c76a, 0xff6878};
    palette[0] = rgb(0x101c29);
    for (unsigned i = 1; i < std::size(kIds); ++i) {
        auto level = alerts ? data.levels[i] : Level::Unknown;
        // District polygons cover nearly all of their oblast. Preserve a
        // region-wide warning even if the district list is incomplete.
        auto parent = alerts ? data.levels[kParents[i]] : Level::Unknown;
        if (parent == Level::Red || parent == Level::Yellow)
            level = std::max(level, parent);
        palette[i] = rgb(colors[int(level)]);
    }
    uint8_t above[Width] = {};
    int x = 0;
    for (size_t i = 0; i < sizeof(kRuns); i += 2) {
        unsigned id = kRuns[i + 1];
        for (unsigned j = 0; j < kRuns[i]; ++j) {
            unsigned other = above[x] != id ? above[x] : (x ? above[x - 1] : 0);
            *pixels++ = other == id                       ? palette[id]
                        : kParents[id] == kParents[other] ? rgb(0x203141)
                                                          : rgb(0xafc4cc);
            above[x] = id;
            if (++x == Width)
                x = 0;
        }
    }
    if (!targets)
        return;
    pixels -= Width * Height;
    // 13 px silhouettes, nose up. An outline keeps markers visible on red areas.
    static constexpr uint16_t shapes[][13] = {
        {64, 64, 224, 224, 496, 496, 1016, 2044, 4094, 8191, 7399, 4321, 224},
        {64, 224, 224, 224, 1016, 4094, 8191, 224, 224, 224, 496, 1016, 64},
        {64, 224, 496, 496, 496, 496, 496, 496, 1016, 2044, 176, 0, 224},
        {64, 224, 496, 1016, 1016, 1016, 1016, 496, 224, 496, 1016, 1016, 0},
        {64, 224, 496, 1016, 2044, 4094, 8191, 4094, 2044, 1016, 496, 224, 64}};
    for (int i = 0; i < data.n; ++i) {
        const auto& m = data.markers[i];
        float a = m.heading * 0.017453293f, c = cosf(a), s = sinf(a);
        for (int pass = 0; pass < 2; ++pass) {
            int r = 1 - pass;
            for (int dy = -9; dy <= 9; ++dy)
                for (int dx = -9; dx <= 9; ++dx) {
                    int u = lroundf(dx * c + dy * s) + 6, v = lroundf(dy * c - dx * s) + 6;
                    if (m.heading < 0 ? dx * dx + dy * dy > 20
                                      : (u < 0 || u >= 13 || v < 0 || v >= 13 ||
                                         !(shapes[int(m.kind)][v] & (1 << u))))
                        continue;
                    for (int y = m.y + dy - r; y <= m.y + dy + r; ++y)
                        for (int xx = m.x + dx - r; xx <= m.x + dx + r; ++xx)
                            if (xx >= 0 && xx < Width && y >= 0 && y < Height)
                                pixels[y * Width + xx] = pass ? rgb(m.color) : 0;
                }
        }
    }
}
void RadarIcon(uint16_t* pixels, uint16_t bg, uint16_t fg) {
    for (int y = -15; y <= 15; y++)
        for (int x = -15; x <= 15; x++) {
            int d = x * x + y * y;
            bool line = (d >= 178 && d <= 212) || (d >= 54 && d <= 76) || d <= 5 ||
                        (x >= 0 && std::abs(x + y) <= 1 && d <= 200) ||
                        (x + 8) * (x + 8) + (y - 6) * (y - 6) <= 5;
            *pixels++ = line ? fg : bg;
        }
}
}  // namespace radar
