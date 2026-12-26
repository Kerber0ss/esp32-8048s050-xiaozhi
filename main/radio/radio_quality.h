#pragma once

#include <charconv>
#include <string>
#include <string_view>

namespace radio {

inline bool AllowedRate(int kbps) { return kbps > 0 && kbps <= 128; }

inline int ParseRate(std::string_view text) {
    int rate = 0;
    const auto end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, rate);
    return result.ec == std::errc{} && result.ptr == end && rate > 0 ? rate : 0;
}

// These mounts are separate encodings of the same national programme.
inline int RoksRate(std::string_view url) {
    if (!(url.starts_with("https://") || url.starts_with("http://"))) {
        return 0;
    }
    url.remove_prefix(url.find("://") + 3);
    url = url.substr(0, url.find_first_of("?#"));
    if (url == "online.radioroks.ua/RadioROKS")
        return 128;
    if (url == "online.radioroks.ua/RadioROKS_Live")
        return 32;
    if (url == "online.radioroks.ua/RadioROKS_HD")
        return 320;
    return 0;
}

inline int RateRank(int kbps) {
    if (kbps == 64)
        return 0;
    if (kbps == 32)
        return 1;
    return kbps + 2;
}

}  // namespace radio
