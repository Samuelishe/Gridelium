#pragma once

#include "topology.hpp"

#include <bit>

namespace gridelium::thermo {

// Два прохода оставляют только значения с поддержкой всей возрастающей цепочки.
template<class Domains>
bool propagate(const Thermometer& path, Domains& domains) {
    auto first = path.begin();
    for (auto next = first + 1; next != path.end(); ++next, ++first) {
        const auto previous = domains[*first];
        if (!previous) {
            return false;
        }
        domains[*next] &= ~(topology::bit(std::countr_zero(previous) + 1) - 1);
    }
    for (auto next = path.rbegin(), previous = next + 1; previous != path.rend(); ++previous, ++next) {
        const auto following = domains[*next];
        if (!following) {
            return false;
        }
        domains[*previous] &= topology::bit(std::bit_width(following) - 1) - 1;
    }
    return domains[path.front()] != 0;
}

} // namespace gridelium::thermo
