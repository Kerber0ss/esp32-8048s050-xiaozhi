#pragma once

#include <string>
#include <string_view>

namespace radio {
namespace detail {

inline std::string_view Trim(std::string_view text) {
    while (!text.empty() && text.find_first_of(" ,.!\t\r\n") == 0)
        text.remove_prefix(1);
    while (!text.empty() && text.find_last_of(" ,.!\t\r\n") == text.size() - 1)
        text.remove_suffix(1);
    return text;
}

inline std::string_view StripWakeWord(std::string_view text) {
    text = Trim(text);
    for (std::string_view name : {"Джарвис", "Дарвис", "Jarvis", "Джарвіс"}) {
        if (text.starts_with(name) && text.size() > name.size() &&
            (text[name.size()] == ',' || text[name.size()] == ' ')) {
            text.remove_prefix(name.size());
            return Trim(text);
        }
    }
    return text;
}

// Drop punctuation and collapse spaces so "Выкл., радио!" compares as words.
inline std::string Normalize(std::string_view text) {
    std::string words;
    for (char c : text) {
        if (c == ',' || c == '.' || c == '!' || c == '?' || c == ';' || c == ':')
            continue;
        if (c == ' ' && (words.empty() || words.back() == ' '))
            continue;
        words.push_back(c);
    }
    while (!words.empty() && words.back() == ' ')
        words.pop_back();
    return words;
}

}  // namespace detail

// Only match a stand-alone command. A question, negation or station name
// must not be interpreted as a stop request.
inline bool IsStopCommand(std::string_view text, bool interrupted) {
    if (text.size() > 128)
        return false;
    std::string body = detail::Normalize(detail::StripWakeWord(text));
    auto is_verb = [interrupted](std::string_view verb) {
        return verb == "выключи" || verb == "Выключи" || verb == "отключи" || verb == "Отключи" ||
               verb == "останови" || verb == "Останови" || verb == "выруби" || verb == "Выруби" ||
               verb == "вимкни" || verb == "Вимкни" ||
               (interrupted && (verb == "вык" || verb == "Вык" || verb == "выкл" ||
                                verb == "Выкл" || verb == "стоп" || verb == "Стоп"));
    };
    // The station is usually the last word. Speech recognition also returns
    // near misses such as "радион", so accept a word that starts with it.
    const auto space = body.find_last_of(' ');
    if (space != std::string::npos) {
        const std::string_view tail(body.data() + space + 1, body.size() - space - 1);
        for (std::string_view station : {"ради", "Ради", "раді", "Раді", "radio", "Radio"}) {
            if (tail.starts_with(station)) {
                body.resize(space);
                return is_verb(body);
            }
        }
    }
    // A station is paused for this voice turn: a bare "выключи"/"стоп" can
    // only mean the radio (speech recognition often drops the last word).
    return interrupted && is_verb(body);
}

// "Всё, отмена": end the voice turn and let the paused station play again.
inline bool IsCancelCommand(std::string_view text) {
    if (text.size() > 128)
        return false;
    const std::string body = detail::Normalize(detail::StripWakeWord(text));
    for (std::string_view command : {"отмена", "Отмена", "отбой", "Отбой", "всё отмена",
                                     "Всё отмена", "все отмена", "Все отмена"}) {
        if (body == command)
            return true;
    }
    return false;
}

}  // namespace radio
