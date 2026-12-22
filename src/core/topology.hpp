#pragma once

#include "game.hpp"

#include <array>
#include <cstdint>
#include <span>

namespace gridelium::topology {

using Mask = std::uint32_t;
constexpr Mask bit(int digit) { return Mask{1} << digit; }
constexpr Mask all_digits(Format format) { return bit(side(format) + 1) - 2; }

class Topology {
public:
    constexpr explicit Topology(Format format) : format_(format) {
        const int size = side(format);
        const int height = block_rows(format);
        const int width = block_columns(format);
        for (int cell = 0; cell < cells(format); ++cell) {
            const int row = cell / size;
            const int column = cell % size;
            const int box = row / height * (size / width) + column / width;
            memberships_[cell] = {row, size + column, 2 * size + box};
            units_[row][column] = cell;
            units_[size + column][row] = cell;
            units_[2 * size + box][row % height * width + column % width] = cell;
        }
        for (int cell = 0; cell < cells(format); ++cell) {
            for (int peer = 0; peer < cells(format); ++peer) {
                if (cell != peer && related(cell, peer)) {
                    peers_[cell][peer_counts_[cell]++] = peer;
                }
            }
        }
    }

    [[nodiscard]] Format format() const { return format_; }
    [[nodiscard]] int size() const { return side(format_); }
    [[nodiscard]] int cell_count() const { return cells(format_); }
    [[nodiscard]] int unit_index(int cell, int group) const { return memberships_[cell][group]; }
    [[nodiscard]] std::span<const int> unit(int index) const {
        return {units_[index].data(), static_cast<std::size_t>(size())};
    }
    [[nodiscard]] std::span<const int> peers(int cell) const {
        return {peers_[cell].data(), peer_counts_[cell]};
    }

private:
    [[nodiscard]] constexpr bool related(int first, int second) const {
        const auto& a = memberships_[first];
        const auto& b = memberships_[second];
        return a[0] == b[0] || a[1] == b[1] || a[2] == b[2];
    }

    static constexpr int max_cells = max_side * max_side;
    static constexpr int max_peers = 3 * (max_side - 1);
    Format format_;
    std::array<std::array<int, 3>, max_cells> memberships_{};
    std::array<std::array<int, max_side>, 3 * max_side> units_{};
    std::array<std::array<int, max_peers>, max_cells> peers_{};
    std::array<std::size_t, max_cells> peer_counts_{};
};

inline const Topology& for_format(Format format) {
    static constexpr Topology classic(Format::Classic);
    static constexpr Topology large(Format::Large);
    static constexpr Topology extra_large(Format::ExtraLarge);
    switch (format) {
    case Format::Large:
        return large;
    case Format::ExtraLarge:
        return extra_large;
    default:
        return classic;
    }
}

} // namespace gridelium::topology
