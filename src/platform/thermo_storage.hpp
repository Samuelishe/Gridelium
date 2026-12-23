#pragma once

#include "core/game.hpp"

#include <istream>
#include <ostream>
#include <utility>

namespace gridelium::platform {

inline bool read_thermometers(std::istream& input, Puzzle& puzzle) {
    int count = 0;
    if (!(input >> count) || count < 1 || count > cells(puzzle.format) / 2) {
        return false;
    }
    for (int index = 0; index < count; ++index) {
        int length = 0;
        if (!(input >> length) || length < 2 || length > side(puzzle.format)) {
            return false;
        }
        Thermometer path(length);
        for (int& cell : path) {
            if (!(input >> cell) || cell < 0 || cell >= cells(puzzle.format)) {
                return false;
            }
        }
        puzzle.thermometers.push_back(std::move(path));
    }
    return true;
}

inline void write_thermometers(std::ostream& output, const Puzzle& puzzle) {
    output << puzzle.thermometers.size();
    for (const auto& path : puzzle.thermometers) {
        output << ' ' << path.size();
        for (const int cell : path) {
            output << ' ' << cell;
        }
    }
}

} // namespace gridelium::platform
