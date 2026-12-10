#pragma once
#include <array>
#include <cmath>
#include <cstdint>

namespace kalwer::dither_press {
inline constexpr int width = 240;
inline constexpr int height = 256;
inline constexpr std::uint32_t dark_green = 0xff031a10;
inline constexpr std::uint32_t light_green = 0xff195b36;

inline const auto background = [] {
    // Rising row and backdrop bands adapted from Signal Geometry's Dither Press.
    constexpr std::array<int, 8> stripe_order{0, 4, 2, 6, 1, 5, 3, 7};
    std::array<std::uint32_t, width * height> pixels{};
    for (int y = 0; y < height; ++y) {
        const double v = double(y) / height;
        for (int x = 0; x < width; ++x) {
            const double u = double(x) / width;
            const double cut = u - .48 * v;
            double tone = .05 + .26 * u + .14 * v;
            if (cut > .44 && cut < .72)
                tone = .48 + .32 * (cut - .44) / .28;
            if (u + .60 * v > 1.12)
                tone = .78 - .29 * v;
            const int density = static_cast<int>(std::lround(8 * tone));
            pixels[y * width + x] = stripe_order[(x + y) % 8] < density
                ? light_green : dark_green;
        }
    }
    return pixels;
}();
}
