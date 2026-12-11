#pragma once

#include <cctype>
#include <optional>
#include <string>
#include <string_view>

namespace kalwer::video_download {

inline constexpr std::string_view command = "/ytdownload";
inline constexpr std::string_view server_command = "/ytdownload-server";
inline constexpr const char* setup = "Set the server with /ytdownload-server <HTTPS URL>.";
inline constexpr const char* default_server = "https://prol.aridlin.pl/ytdownload/";
inline constexpr std::string_view health_response = "kalwer-ytdownload-v1\n";
inline constexpr const char* unavailable = "The download server is on from 08:00 to 22:30 Warsaw time.";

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

inline std::string page_url(std::string base, std::string_view link) {
    if (link.empty()) return base;
    base += "#url=";
    constexpr char hex[] = "0123456789ABCDEF";
    for (unsigned char byte : link) {
        if ((byte >= 'A' && byte <= 'Z') || (byte >= 'a' && byte <= 'z') ||
            (byte >= '0' && byte <= '9') || byte == '-' || byte == '.' ||
            byte == '_' || byte == '~') {
            base += static_cast<char>(byte);
        } else {
            base += '%';
            base += hex[byte >> 4];
            base += hex[byte & 15];
        }
    }
    return base;
}

} // namespace kalwer::video_download
