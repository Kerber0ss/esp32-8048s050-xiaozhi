#include "panel_validation.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <vector>

namespace panel {
namespace {

bool EqualsIgnoreCase(const std::string& value, const char* expected) {
    size_t expected_len = 0;
    while (expected[expected_len] != '\0') {
        expected_len++;
    }
    if (value.size() != expected_len) {
        return false;
    }
    for (size_t i = 0; i < value.size(); i++) {
        if (std::tolower(static_cast<unsigned char>(value[i])) !=
            std::tolower(static_cast<unsigned char>(expected[i]))) {
            return false;
        }
    }
    return true;
}

bool HasControlOrSpace(const std::string& value) {
    for (unsigned char c : value) {
        if (c <= 0x20 || c == 0x7F) {
            return true;
        }
    }
    return false;
}

bool ParsePort(const std::string& text, int& port) {
    if (text.empty() || text.size() > 5) {
        return false;
    }
    long value = 0;
    for (unsigned char c : text) {
        if (!std::isdigit(c)) {
            return false;
        }
        value = value * 10 + (c - '0');
    }
    if (value < 1 || value > 65535) {
        return false;
    }
    port = static_cast<int>(value);
    return true;
}

bool ParseIPv4(const std::string& host, int octets[4]) {
    std::vector<std::string> parts;
    size_t start = 0;
    while (true) {
        size_t dot = host.find('.', start);
        if (dot == std::string::npos) {
            parts.push_back(host.substr(start));
            break;
        }
        parts.push_back(host.substr(start, dot - start));
        start = dot + 1;
    }
    if (parts.size() != 4) {
        return false;
    }
    for (size_t i = 0; i < 4; i++) {
        const std::string& part = parts[i];
        if (part.empty() || part.size() > 3) {
            return false;
        }
        for (unsigned char c : part) {
            if (!std::isdigit(c)) {
                return false;
            }
        }
        long value = std::strtol(part.c_str(), nullptr, 10);
        if (value < 0 || value > 255) {
            return false;
        }
        octets[i] = static_cast<int>(value);
    }
    return true;
}

bool IsPrivateHost(const std::string& host) {
    std::string lower = host;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    if (lower == "localhost" || lower == "0.0.0.0" || lower == "::" || lower == "::1") {
        return true;
    }
    if (lower.size() > 6 && lower.compare(lower.size() - 6, 6, ".local") == 0) {
        return true;
    }
    if (lower.size() > 6 && lower.compare(lower.size() - 6, 6, ".arpa") == 0) {
        return true;
    }
    bool numeric_literal = std::all_of(lower.begin(), lower.end(),
                                       [](unsigned char c) { return std::isdigit(c) || c == '.'; });
    if (numeric_literal) {
        // Reject non-canonical numeric IPv4 forms (for example 2130706433 or 0177.0.0.1).
        int octets[4] = {};
        if (ParseIPv4(lower, octets)) {
            if (octets[0] == 0 || octets[0] == 10 || octets[0] == 127) {
                return true;
            }
            if (octets[0] == 169 && octets[1] == 254) {
                return true;
            }
            if (octets[0] == 172 && octets[1] >= 16 && octets[1] <= 31) {
                return true;
            }
            if (octets[0] == 192 && octets[1] == 168) {
                return true;
            }
            if (octets[0] == 100 && octets[1] >= 64 && octets[1] <= 127) {
                return true;
            }
            return octets[0] >= 224;
        }
        return true;
    }

    int octets[4] = {};
    if (ParseIPv4(lower, octets)) {
        if (octets[0] == 0 || octets[0] == 10 || octets[0] == 127) {
            return true;
        }
        if (octets[0] == 169 && octets[1] == 254) {
            return true;
        }
        if (octets[0] == 172 && octets[1] >= 16 && octets[1] <= 31) {
            return true;
        }
        if (octets[0] == 192 && octets[1] == 168) {
            return true;
        }
        if (octets[0] == 100 && octets[1] >= 64 && octets[1] <= 127) {
            return true;
        }
        if (octets[0] >= 224) {
            return true;
        }
        return false;
    }

    if (lower.find(':') != std::string::npos) {
        // Bracketed IPv6 literal. Reject loopback, unspecified, unique-local and link-local.
        if (lower == "::1" || lower == "::") {
            return true;
        }
        if (lower.rfind("fe80:", 0) == 0 || lower.rfind("fc", 0) == 0 ||
            lower.rfind("fd", 0) == 0 || lower.rfind("ff", 0) == 0) {
            return true;
        }
    }
    return false;
}

bool IsValidHost(const std::string& host) {
    if (host.empty() || host.size() > 253) {
        return false;
    }
    if (host.find(':') != std::string::npos) {
        // IPv6 literal: allow hex digits, colons and embedded dots.
        for (unsigned char c : host) {
            if (!std::isxdigit(c) && c != ':' && c != '.') {
                return false;
            }
        }
        return true;
    }
    if (host.front() == '.' || host.back() == '.' || host.find("..") != std::string::npos) {
        return false;
    }
    for (unsigned char c : host) {
        if (!std::isalnum(c) && c != '-' && c != '.') {
            return false;
        }
    }
    return true;
}

void SetError(std::string* error, const char* message) {
    if (error != nullptr) {
        *error = message;
    }
}

}  // namespace

std::string ParsedUrl::authority() const {
    bool ipv6 = host.find(':') != std::string::npos;
    std::string result = ipv6 ? "[" + host + "]" : host;
    bool default_port = (scheme == "http" && port == 80) || (scheme == "https" && port == 443);
    if (port > 0 && !default_port) {
        result += ":" + std::to_string(port);
    }
    return result;
}

std::string ParsedUrl::origin() const { return scheme + "://" + authority(); }

bool ParseHttpUrl(const std::string& url, bool allow_private_host, ParsedUrl& out,
                  std::string* error, size_t max_length) {
    if (url.empty()) {
        SetError(error, "empty URL");
        return false;
    }
    if (url.size() > max_length) {
        SetError(error, "URL is too long");
        return false;
    }
    for (unsigned char c : url) {
        if (c < 0x20 || c == 0x7F || c == ' ') {
            SetError(error, "URL contains whitespace or control characters");
            return false;
        }
    }

    size_t scheme_end = url.find("://");
    if (scheme_end == std::string::npos) {
        SetError(error, "URL scheme is missing");
        return false;
    }
    std::string scheme = url.substr(0, scheme_end);
    if (EqualsIgnoreCase(scheme, "http")) {
        scheme = "http";
    } else if (EqualsIgnoreCase(scheme, "https")) {
        scheme = "https";
    } else {
        SetError(error, "only http:// and https:// are supported");
        return false;
    }

    size_t host_start = scheme_end + 3;
    size_t authority_end = url.find_first_of("/?#", host_start);
    std::string authority = authority_end == std::string::npos
                                ? url.substr(host_start)
                                : url.substr(host_start, authority_end - host_start);
    if (authority.empty()) {
        SetError(error, "URL host is missing");
        return false;
    }
    if (authority.find('@') != std::string::npos) {
        SetError(error, "credentials in URLs are not allowed");
        return false;
    }

    std::string host;
    int port = scheme == "https" ? 443 : 80;
    if (authority.front() == '[') {
        size_t close = authority.find(']');
        if (close == std::string::npos || close == 1) {
            SetError(error, "malformed IPv6 host");
            return false;
        }
        host = authority.substr(1, close - 1);
        std::string rest = authority.substr(close + 1);
        if (!rest.empty()) {
            if (rest.front() != ':' || !ParsePort(rest.substr(1), port)) {
                SetError(error, "malformed port");
                return false;
            }
        }
    } else {
        size_t colon = authority.rfind(':');
        if (colon != std::string::npos) {
            if (authority.find(':') != colon) {
                SetError(error, "IPv6 hosts must be bracketed");
                return false;
            }
            host = authority.substr(0, colon);
            if (!ParsePort(authority.substr(colon + 1), port)) {
                SetError(error, "malformed port");
                return false;
            }
        } else {
            host = authority;
        }
    }
    if (!IsValidHost(host)) {
        SetError(error, "malformed host");
        return false;
    }
    if (!allow_private_host && IsPrivateHost(host)) {
        SetError(error, "local and private addresses are not allowed for public streams");
        return false;
    }

    out.scheme = scheme;
    out.host = host;
    out.port = port;
    out.path = authority_end == std::string::npos ? "/" : url.substr(authority_end);
    if (out.path.empty()) {
        out.path = "/";
    }
    return true;
}

bool IsValidHttpUrl(const std::string& url, bool allow_private_host, std::string* error,
                    size_t max_length) {
    ParsedUrl parsed;
    return ParseHttpUrl(url, allow_private_host, parsed, error, max_length);
}

bool IsValidText(const std::string& value, size_t max_length, bool allow_empty,
                 std::string* error) {
    if (!allow_empty && value.empty()) {
        SetError(error, "value must not be empty");
        return false;
    }
    if (value.size() > max_length) {
        SetError(error, "value is too long");
        return false;
    }
    for (unsigned char c : value) {
        if (c < 0x20 || c == 0x7F) {
            SetError(error, "value contains control characters");
            return false;
        }
    }
    return true;
}

bool IsValidSecret(const std::string& value, size_t max_length, std::string* error) {
    if (value.empty()) {
        SetError(error, "value must not be empty");
        return false;
    }
    if (value.size() > max_length) {
        SetError(error, "value is too long");
        return false;
    }
    if (HasControlOrSpace(value)) {
        SetError(error, "value contains whitespace or control characters");
        return false;
    }
    return true;
}

bool IsValidStationId(const std::string& id) {
    if (id.empty() || id.size() > 16) {
        return false;
    }
    for (unsigned char c : id) {
        if (!std::isxdigit(c) || (c >= 'A' && c <= 'F')) {
            return false;
        }
    }
    return true;
}

bool JoinUrlPath(const std::string& base_url, const std::string& path, std::string& out,
                 std::string* error) {
    ParsedUrl base;
    if (!ParseHttpUrl(base_url, true, base, error)) {
        return false;
    }
    if (!path.empty() && path.front() != '/' && path.front() != '?') {
        SetError(error, "path must start with /");
        return false;
    }
    std::string base_path = base.path;
    size_t query = base_path.find_first_of("?#");
    if (query != std::string::npos) {
        base_path.resize(query);
    }
    while (!base_path.empty() && base_path.back() == '/') {
        base_path.pop_back();
    }
    if (!path.empty() && path.front() == '/') {
        out = base.origin() + base_path + path;
    } else if (!path.empty() && path.front() == '?') {
        out = base.origin() + (base_path.empty() ? "/" : base_path) + path;
    } else {
        out = base.origin() + base_path + "/" + path;
    }
    return true;
}

bool ResolveRedirect(const std::string& base_url, const std::string& location, std::string& out,
                     std::string* error) {
    if (location.empty()) {
        SetError(error, "empty redirect location");
        return false;
    }
    ParsedUrl base;
    if (!ParseHttpUrl(base_url, true, base, error)) {
        return false;
    }
    if (location.rfind("http://", 0) == 0 || location.rfind("https://", 0) == 0) {
        out = location;
        return true;
    }
    if (location.rfind("//", 0) == 0) {
        out = base.scheme + ":" + location;
        return true;
    }
    if (location.front() == '/') {
        out = base.origin() + location;
        return true;
    }
    if (location.front() == '?') {
        std::string base_path = base.path;
        size_t query = base_path.find('#');
        if (query != std::string::npos) {
            base_path.resize(query);
        }
        query = base_path.find('?');
        if (query != std::string::npos) {
            base_path.resize(query);
        }
        out = base.origin() + base_path + location;
        return true;
    }
    std::string base_path = base.path;
    size_t cut = base_path.find_first_of("?#");
    if (cut != std::string::npos) {
        base_path.resize(cut);
    }
    size_t slash = base_path.rfind('/');
    if (slash == std::string::npos) {
        base_path = "/";
    } else {
        base_path.resize(slash + 1);
    }
    out = base.origin() + base_path + location;
    return true;
}

}  // namespace panel
