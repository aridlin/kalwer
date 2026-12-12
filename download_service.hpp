#pragma once

#include <cctype>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <cstdint>
#include <filesystem>
#include <stdexcept>

namespace kalwer::video_download {

inline constexpr std::string_view command = "/ytdownload";
inline constexpr std::string_view server_command = "/ytdownload-server";
inline constexpr const char* setup = "Set the server with /ytdownload-server <HTTPS URL>.";
inline constexpr const char* default_server = "https://prol.aridlin.pl/ytdownload/";
inline constexpr std::string_view health_response = "kalwer-ytdownload-v1\n";
inline constexpr const char* unavailable = "Download server is on 08:00–22:30 Warsaw time.";

inline std::string_view argument(std::string_view input) {
    const auto separator = input.find(' ');
    if (separator == input.npos) return {};
    input.remove_prefix(separator);
    const auto first = input.find_first_not_of(" \t");
    if (first == input.npos) return {};
    return input.substr(first, input.find_last_not_of(" \t") - first + 1);
}

inline std::optional<std::string> endpoint(std::string_view url) {
    if (url.size() > 512 || url.find_first_not_of(
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~:/") != url.npos)
        return std::nullopt;
    const bool https = url.starts_with("https://");
    if (!https && !url.starts_with("http://")) return std::nullopt;
    const auto address = url.substr(https ? 8 : 7);
    const auto authority = address.substr(0, address.find('/'));
    const auto colon = authority.find(':');
    const auto host = authority.substr(0, colon);
    if (host.empty() || !std::isalnum(static_cast<unsigned char>(host.front())) ||
        (!https && host != "localhost" && host != "127.0.0.1"))
        return std::nullopt;
    if (colon != authority.npos) {
        const auto port = authority.substr(colon + 1);
        if (port.empty() || port.find_first_not_of("0123456789") != port.npos) return std::nullopt;
        unsigned value = 0;
        for (char digit : port) {
            value = value * 10 + static_cast<unsigned>(digit - '0');
            if (value > 65535) return std::nullopt;
        }
        if (!value) return std::nullopt;
    }
    while (!url.empty() && url.back() == '/') url.remove_suffix(1);
    return std::string(url) + '/';
}

inline std::string encode(std::string_view link) {
    std::string encoded;
    constexpr char hex[] = "0123456789ABCDEF";
    for (unsigned char byte : link) {
        if ((byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z') ||
            (byte >= '0' && byte <= '9') || byte == '-' || byte == '.' ||
            byte == '_' || byte == '~') {
            encoded += static_cast<char>(byte);
        } else {
            encoded += '%';
            encoded += hex[byte >> 4];
            encoded += hex[byte & 15];
        }
    }
    return encoded;
}

struct Options {
    std::string title;
    std::vector<int> heights;
    bool audio = false;
};

inline std::string parameters(const std::string& token, const std::string& url) {
    return "token=" + encode(token) + "&url=" + encode(url);
}

inline std::string filename(std::string title, const std::string& kind) {
    for (auto& c : title) {
        if (static_cast<unsigned char>(c) < 32 || std::string_view("\\/:*?\"<>|").find(c) != std::string_view::npos)
            c = '_';
    }
    const auto first = title.find_first_not_of(" .");
    if (first == title.npos || title.size() > 160) title = "Video";
    else title = title.substr(first, title.find_last_not_of(" .") - first + 1);
    return title + "." + kind;
}

inline std::string progress(std::uint64_t bytes) {
    return bytes < 1024 * 1024 ? std::to_string(bytes / 1024) + " KiB received"
        : std::to_string(bytes / (1024 * 1024)) + " MiB received";
}
} // namespace kalwer::video_download
