#pragma once
#include <charconv>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>

namespace kalwer::delaypress {
struct Command {
    std::string input;
    int seconds;
};

inline int parse_seconds(std::string_view value) {
    if (value.ends_with('s') || value.ends_with('S')) value.remove_suffix(1);
    int seconds = 0;
    const auto [end, error] = std::from_chars(value.data(), value.data()+value.size(), seconds);
    return error == std::errc{} && end == value.data()+value.size() &&
           seconds >= 1 && seconds <= 86400 ? seconds : 0;
}

inline std::optional<Command> parse_command(const std::string& command) {
    std::istringstream in(command);
    std::string verb, key, delay, extra;
    if (!(in >> verb >> key >> delay) || in >> extra) return {};
    for (auto& c : verb) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    if (verb != "/delaypress") return {};
    int seconds = parse_seconds(delay);
    const int first = parse_seconds(key);
    if (first && (!seconds || key.ends_with('s') || key.ends_with('S'))) {
        std::swap(key, delay);
        seconds = first;
    }
    if (!seconds) return {};
    return Command{std::move(key), seconds};
}
}
