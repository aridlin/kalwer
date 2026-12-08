#pragma once
#include <array>
#include <cstdint>

namespace kalwer::dither_press {
// Rising stripe, density three, from BotFury's Dumb-ass Dither atlas.
inline constexpr std::array<unsigned, 8> stripe{21, 138, 69, 162, 81, 168, 84, 42};
inline constexpr int size = 16;
inline constexpr auto tile = [] {
  std::array<std::uint32_t, size * size> pixels{};
  for (int y = 0; y < size; ++y)
    for (int x = 0; x < size; ++x)
      pixels[y * size + x] = stripe[y / 2] & (1u << (x / 2))
                                ? 0xff43231b : 0xff191815;
  return pixels;
}();
}
