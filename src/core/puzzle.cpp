#include "game.hpp"

#include "topology.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <limits>
#include <numeric>
#include <random>

namespace gridelium {
namespace {

using topology::Mask;
using topology::all_digits;
using topology::bit;
using topology::box;
using topology::column;
using topology::row;
using topology::units;

using Random = std::mt19937_64;

std::size_t random_below(Random& random, std::size_t bound) {
    // В отличие от std::shuffle, этот выбор задаёт один порядок для всех реализаций STL.
    const auto range = static_cast<std::uint64_t>(bound);
    const auto threshold = (std::uint64_t{0} - range) % range;
    std::uint64_t value;
    do {
        value = random();
    } while (value < threshold);
    return static_cast<std::size_t>(value % range);
}

template<typename T, std::size_t size>
void shuffle(std::array<T, size>& values, std::size_t count, Random& random) {
    for (; count > 1; --count) {
        std::swap(values[count - 1], values[random_below(random, count)]);
    }
}

struct SearchBudget {
    std::uint64_t remaining;
    std::stop_token stop;
    bool interrupted = false;

    bool consume() {
        if (remaining == 0 || stop.stop_requested()) {
            interrupted = true;
            return false;
        }
        --remaining;
        return true;
    }
};

class Solver {
public:
    explicit Solver(Grid grid) : grid_(grid) {
        for (int cell = 0; cell < cell_count; ++cell) {
            const int digit = grid[cell];
            if (digit == 0) {
                continue;
            }
            if (digit > 9 || (candidates(cell) & bit(digit)) == 0) {
                valid_ = false;
                return;
            }
            mark(cell, bit(digit));
        }
    }

    [[nodiscard]] bool valid() const { return valid_; }

    [[nodiscard]] Mask candidates(int cell) const {
        return static_cast<Mask>(all_digits & ~(rows_[row(cell)] | columns_[column(cell)] | boxes_[box(cell)]));
    }

    int search(int limit, SearchBudget& budget, Random* random = nullptr, Grid* solution = nullptr) {
        if (!valid_ || !budget.consume()) {
            return 0;
        }

        int best_cell = -1;
        int best_count = 10;
        Mask choices = 0;
        for (int cell = 0; cell < cell_count; ++cell) {
            if (grid_[cell] != 0) {
                continue;
            }
            const Mask allowed = candidates(cell);
            const int count = std::popcount(allowed);
            if (count == 0) {
                return 0;
            }
            if (count < best_count) {
                best_count = count;
                choices = allowed;
                best_cell = cell;
                if (count == 1) {
                    break;
                }
            }
        }
        if (best_cell == -1) {
            if (solution != nullptr) {
                *solution = grid_;
            }
            return 1;
        }

        std::array<int, 9> digits{};
        std::size_t digit_count = 0;
        for (int digit = 1; digit <= 9; ++digit) {
            if ((choices & bit(digit)) != 0) {
                digits[digit_count++] = digit;
            }
        }
        if (random != nullptr) {
            shuffle(digits, digit_count, *random);
        }

        int solutions = 0;
        for (std::size_t i = 0; i < digit_count && !budget.interrupted && solutions < limit; ++i) {
            const int digit = digits[i];
            grid_[best_cell] = static_cast<std::uint8_t>(digit);
            mark(best_cell, bit(digit));
            solutions += search(limit - solutions, budget, random, solution);
            mark(best_cell, bit(digit));
            grid_[best_cell] = 0;
        }
        return solutions;
    }

private:
    void mark(int cell, Mask digit) {
        rows_[row(cell)] ^= digit;
        columns_[column(cell)] ^= digit;
        boxes_[box(cell)] ^= digit;
    }

    Grid grid_;
    std::array<Mask, 9> rows_{};
    std::array<Mask, 9> columns_{};
    std::array<Mask, 9> boxes_{};
    bool valid_ = true;
};

class LogicalSolver {
public:
    explicit LogicalSolver(Grid grid) : grid_(grid) {
        const Solver solver(grid);
        valid_ = solver.valid();
        if (!valid_) {
            return;
        }
        for (int cell = 0; cell < cell_count; ++cell) {
            if (grid_[cell] == 0) {
                options_[cell] = solver.candidates(cell);
            }
        }
    }

    [[nodiscard]] std::optional<Difficulty> solve() {
        Difficulty hardest = Difficulty::Easy;
        while (valid_) {
            if (complete()) {
                return hardest;
            }
            if (naked_single()) {
                continue;
            }
            if (hidden_single()) {
                hardest = std::max(hardest, Difficulty::Medium);
                continue;
            }
            if (locked_candidate() || naked_pair()) {
                hardest = Difficulty::Hard;
                continue;
            }
            break;
        }
        return std::nullopt;
    }

private:
    [[nodiscard]] bool complete() const {
        return std::ranges::none_of(grid_, [](auto digit) { return digit == 0; });
    }

    void place(int cell, int digit) {
        grid_[cell] = static_cast<std::uint8_t>(digit);
        options_[cell] = 0;
        for (int peer = 0; peer < cell_count; ++peer) {
            if (grid_[peer] == 0 && topology::peers(cell, peer)) {
                remove(peer, bit(digit));
            }
        }
    }

    bool remove(int cell, Mask excluded) {
        const Mask previous = options_[cell];
        if ((previous & excluded) == 0) {
            return false;
        }
        options_[cell] &= static_cast<Mask>(~excluded);
        valid_ = valid_ && options_[cell] != 0;
        return true;
    }

    bool naked_single() {
        for (int cell = 0; cell < cell_count; ++cell) {
            if (std::has_single_bit(options_[cell])) {
                place(cell, std::countr_zero(options_[cell]));
                return true;
            }
        }
        return false;
    }

    bool hidden_single() {
        for (const auto& unit : units) {
            Mask present = 0;
            for (const int cell : unit) {
                if (grid_[cell] != 0) {
                    present |= bit(grid_[cell]);
                }
            }
            for (int digit = 1; digit <= 9; ++digit) {
                const Mask digit_bit = bit(digit);
                if ((present & digit_bit) != 0) {
                    continue;
                }
                int candidate = -1;
                int count = 0;
                for (const int cell : unit) {
                    if ((options_[cell] & digit_bit) != 0) {
                        candidate = cell;
                        ++count;
                    }
                }
                if (count == 0) {
                    valid_ = false;
                    return false;
                }
                if (count == 1) {
                    place(candidate, digit);
                    return true;
                }
            }
        }
        return false;
    }

    static int unit_index(int cell, int group) {
        switch (group) {
        case 0:
            return row(cell);
        case 1:
            return 9 + column(cell);
        default:
            return 18 + box(cell);
        }
    }

    bool locked_candidate() {
        if (!valid_) {
            return false;
        }
        for (int source = 0; source < static_cast<int>(units.size()); ++source) {
            for (int digit = 1; digit <= 9; ++digit) {
                const Mask digit_bit = bit(digit);
                for (int group = 0; group < 3; ++group) {
                    // Ищем пересечение блока с линией в обоих направлениях.
                    if ((source < 18) == (group < 2)) {
                        continue;
                    }
                    int target = -1;
                    bool shared = true;
                    for (const int cell : units[source]) {
                        if ((options_[cell] & digit_bit) == 0) {
                            continue;
                        }
                        const int candidate_unit = unit_index(cell, group);
                        if (target != -1 && target != candidate_unit) {
                            shared = false;
                            break;
                        }
                        target = candidate_unit;
                    }
                    if (!shared || target == -1) {
                        continue;
                    }
                    bool reduced = false;
                    for (const int cell : units[target]) {
                        if (unit_index(cell, source / 9) != source) {
                            reduced |= remove(cell, digit_bit);
                        }
                    }
                    if (reduced) {
                        return true;
                    }
                }
            }
        }
        return false;
    }

    bool naked_pair() {
        if (!valid_) {
            return false;
        }
        for (const auto& unit : units) {
            for (const int first : unit) {
                const Mask pair = options_[first];
                if (std::popcount(pair) != 2) {
                    continue;
                }
                const auto count = std::ranges::count_if(unit, [&](int cell) { return options_[cell] == pair; });
                if (count != 2) {
                    continue;
                }
                bool reduced = false;
                for (const int other : unit) {
                    if (options_[other] != pair) {
                        reduced |= remove(other, pair);
                    }
                }
                if (reduced) {
                    return true;
                }
            }
        }
        return false;
    }

    Grid grid_;
    std::array<Mask, cell_count> options_{};
    bool valid_ = true;
};

} // namespace

bool valid_solution(const Grid& grid) {
    return std::ranges::none_of(grid, [](auto digit) { return digit == 0; }) && Solver(grid).valid();
}

int count_solutions(Grid grid, int limit) {
    if (limit < 1) {
        return 0;
    }
    SearchBudget budget{std::numeric_limits<std::uint64_t>::max(), {}};
    return Solver(grid).search(limit, budget);
}

std::optional<Difficulty> classify(Grid grid) {
    return LogicalSolver(grid).solve();
}

std::optional<Puzzle> generate(Difficulty difficulty, std::uint64_t seed, std::stop_token stop) {
    if (difficulty != Difficulty::Easy && difficulty != Difficulty::Medium && difficulty != Difficulty::Hard) {
        return std::nullopt;
    }

    constexpr int max_attempts = 120;
    constexpr int min_empty = 42;
    SearchBudget budget{2'500'000, stop};
    Random random(seed);
    for (int attempt = 0; attempt < max_attempts && !budget.interrupted; ++attempt) {
        Puzzle puzzle;
        puzzle.difficulty = difficulty;
        puzzle.seed = seed;
        if (Solver(Grid{}).search(1, budget, &random, &puzzle.solution) != 1) {
            return std::nullopt;
        }
        puzzle.givens = puzzle.solution;
        std::array<int, cell_count> order{};
        std::iota(order.begin(), order.end(), 0);
        shuffle(order, order.size(), random);

        int empty = 0;
        for (const int cell : order) {
            const auto given = puzzle.givens[cell];
            puzzle.givens[cell] = 0;
            if (Solver(puzzle.givens).search(2, budget) != 1 || budget.interrupted) {
                puzzle.givens[cell] = given;
                if (budget.interrupted) {
                    break;
                }
                continue;
            }
            ++empty;
            if (empty >= min_empty && classify(puzzle.givens) == difficulty && !stop.stop_requested()) {
                return puzzle;
            }
        }
    }
    return std::nullopt;
}

} // namespace gridelium
