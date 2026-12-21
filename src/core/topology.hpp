#pragma once

#include "game.hpp"

#include <array>
#include <cstdint>

namespace gridelium::topology {

using Mask = std::uint16_t;
inline constexpr Mask all_digits = 0x3fe;

constexpr int row(int cell) { return cell / 9; }
constexpr int column(int cell) { return cell % 9; }
constexpr int box(int cell) { return row(cell) / 3 * 3 + column(cell) / 3; }
constexpr Mask bit(int digit) { return static_cast<Mask>(1U << digit); }

constexpr bool peers(int first, int second) {
    return row(first) == row(second) || column(first) == column(second) || box(first) == box(second);
}

constexpr auto units = [] {
    std::array<std::array<int, 9>, 27> group{};
    for (int cell = 0; cell < cell_count; ++cell) {
        group[row(cell)][column(cell)] = cell;
        group[9 + column(cell)][row(cell)] = cell;
        group[18 + box(cell)][row(cell) % 3 * 3 + column(cell) % 3] = cell;
    }
    return group;
}();

} // namespace gridelium::topology
