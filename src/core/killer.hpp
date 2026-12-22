#pragma once

#include "game.hpp"

namespace gridelium {

inline constexpr int max_cage_size = 5;

[[nodiscard]] int cage_index(const Puzzle& puzzle, int cell);
[[nodiscard]] bool valid_cages(const std::vector<Cage>& cages);
[[nodiscard]] bool valid_killer_solution(const Puzzle& puzzle, const Grid& grid);
[[nodiscard]] bool cage_has_combination(const Cage& cage, std::uint32_t used_digits);
[[nodiscard]] int count_killer_solutions(const Puzzle& puzzle, int limit = 2, std::stop_token stop = {});
[[nodiscard]] std::optional<Difficulty> classify_killer(const Puzzle& puzzle, std::stop_token stop = {});
[[nodiscard]] std::optional<Puzzle> generate_killer(Difficulty difficulty, std::uint64_t seed, std::stop_token stop = {});

} // namespace gridelium
