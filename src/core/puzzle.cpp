#include "game.hpp"
#include "killer.hpp"

#include "topology.hpp"
#include "thermo.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cstdlib>
#include <limits>
#include <numeric>
#include <random>
#include <utility>

namespace gridelium {
namespace {

using topology::Mask;
using topology::Topology;
using topology::bit;
using Domains = std::array<Mask, max_side * max_side>;
using Thermometers = std::span<const Thermometer>;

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
    Solver(Grid grid, const Topology& topology, Thermometers paths = {})
        : grid_(std::move(grid)), topology_(topology), all_digits_(topology::all_digits(topology.format())),
          paths_(paths) {
        for (int cell = 0; cell < topology_.cell_count(); ++cell) {
            const int digit = grid_[cell];
            if (digit == 0) {
                continue;
            }
            if (digit > topology_.size() || (candidates(cell) & bit(digit)) == 0) {
                valid_ = false;
                return;
            }
            mark(cell, bit(digit));
        }
    }

    [[nodiscard]] bool valid() const { return valid_; }

    [[nodiscard]] Mask candidates(int cell) const {
        return all_digits_ & ~(used_[topology_.unit_index(cell, 0)] |
                               used_[topology_.unit_index(cell, 1)] |
                               used_[topology_.unit_index(cell, 2)]);
    }

    int search(int limit, SearchBudget& budget, Random* random = nullptr, Grid* solution = nullptr) {
        if (!valid_ || !budget.consume()) {
            return 0;
        }

        Domains constrained;
        for (const auto& path : paths_) {
            for (const int cell : path) {
                constrained[cell] = grid_[cell] ? bit(grid_[cell]) : candidates(cell);
            }
            if (!thermo::propagate(path, constrained)) {
                return 0;
            }
        }
        int best_cell = -1;
        int best_count = topology_.size() + 1;
        Mask choices = 0;
        for (int cell = 0; cell < topology_.cell_count(); ++cell) {
            if (grid_[cell] != 0) {
                continue;
            }
            const Mask allowed = paths_.empty() || !on_path_[cell] ? candidates(cell) : constrained[cell];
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

        std::array<int, max_side> digits{};
        std::size_t digit_count = 0;
        for (; choices != 0; choices &= choices - 1) {
            digits[digit_count++] = std::countr_zero(choices);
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
        for (int group = 0; group < 3; ++group) {
            used_[topology_.unit_index(cell, group)] ^= digit;
        }
    }

    Grid grid_;
    const Topology& topology_;
    const Mask all_digits_;
    Thermometers paths_;
    std::array<bool, max_side * max_side> on_path_ = [this] {
        std::array<bool, max_side * max_side> result{};
        for (const auto& path : paths_) {
            for (const int cell : path) {
                result[cell] = true;
            }
        }
        return result;
    }();
    std::array<Mask, 3 * max_side> used_{};
    bool valid_ = true;
};

class LogicalSolver {
public:
    LogicalSolver(Grid grid, const Topology& topology, Thermometers paths = {})
        : grid_(std::move(grid)), topology_(topology), paths_(paths) {
        const Solver solver(grid_, topology_);
        valid_ = solver.valid();
        if (!valid_) {
            return;
        }
        for (int cell = 0; cell < topology_.cell_count(); ++cell) {
            if (grid_[cell] == 0) {
                options_[cell] = solver.candidates(cell);
                ++empty_;
                valid_ = valid_ && options_[cell] != 0;
            }
        }
    }

    [[nodiscard]] std::optional<Difficulty> solve(std::stop_token stop = {}) {
        Difficulty hardest = Difficulty::Easy;
        while (valid_ && !stop.stop_requested()) {
            if (!propagate_thermometers()) {
                return std::nullopt;
            }
            if (empty_ == 0) {
                return hardest;
            }
            if (naked_single()) {
                continue;
            }
            if (hidden_single()) {
                hardest = std::max(hardest, Difficulty::Medium);
                continue;
            }
            if (locked_candidate() || naked_pair() || thermometer_unit()) {
                hardest = Difficulty::Hard;
                continue;
            }
            break;
        }
        return std::nullopt;
    }

private:
    bool propagate_thermometers() {
        Domains constrained;
        for (const auto& path : paths_) {
            for (const int cell : path) {
                constrained[cell] = grid_[cell] ? bit(grid_[cell]) : options_[cell];
            }
            if (!thermo::propagate(path, constrained)) {
                return false;
            }
            for (const int cell : path) {
                if (!grid_[cell]) {
                    options_[cell] = constrained[cell];
                }
            }
        }
        return true;
    }

    void place(int cell, int digit) {
        grid_[cell] = static_cast<std::uint8_t>(digit);
        options_[cell] = 0;
        --empty_;
        for (const int peer : topology_.peers(cell)) {
            remove(peer, bit(digit));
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
        for (int cell = 0; cell < topology_.cell_count(); ++cell) {
            if (std::has_single_bit(options_[cell])) {
                place(cell, std::countr_zero(options_[cell]));
                return true;
            }
        }
        return false;
    }

    bool hidden_single() {
        for (int index = 0; index < 3 * topology_.size(); ++index) {
            const auto unit = topology_.unit(index);
            Mask present = 0;
            for (const int cell : unit) {
                if (grid_[cell] != 0) {
                    present |= bit(grid_[cell]);
                }
            }
            for (int digit = 1; digit <= topology_.size(); ++digit) {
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

    bool locked_candidate() {
        if (!valid_) {
            return false;
        }
        for (int source = 0; source < 3 * topology_.size(); ++source) {
            for (int digit = 1; digit <= topology_.size(); ++digit) {
                const Mask digit_bit = bit(digit);
                for (int group = 0; group < 3; ++group) {
                    // Ищем пересечение блока с линией в обоих направлениях.
                    if ((source < 2 * topology_.size()) == (group < 2)) {
                        continue;
                    }
                    int target = -1;
                    bool shared = true;
                    for (const int cell : topology_.unit(source)) {
                        if ((options_[cell] & digit_bit) == 0) {
                            continue;
                        }
                        const int candidate_unit = topology_.unit_index(cell, group);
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
                    for (const int cell : topology_.unit(target)) {
                        if (topology_.unit_index(cell, source / topology_.size()) != source) {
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
        for (int index = 0; index < 3 * topology_.size(); ++index) {
            const auto unit = topology_.unit(index);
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

    bool thermometer_unit() {
        if (!valid_) {
            return false;
        }
        Domains alternatives;
        for (const auto& path : paths_) {
            Mask possible = 0;
            Mask present = 0;
            for (const int cell : path) {
                possible |= options_[cell];
                if (grid_[cell]) {
                    present |= bit(grid_[cell]);
                }
            }
            for (Mask digits = possible & ~present; digits; digits &= digits - 1) {
                const Mask digit = bit(std::countr_zero(digits));
                for (const int cell : path) {
                    alternatives[cell] = grid_[cell] ? bit(grid_[cell]) : options_[cell] & ~digit;
                }
                if (thermo::propagate(path, alternatives)) {
                    continue;
                }
                // Если без цифры цепочка невозможна, она займёт одну из поддержанных
                // позиций. Общая строка, столбец или блок исключают её в других клетках.
                for (int group = 0; group < 3; ++group) {
                    int unit = -1;
                    bool shared = true;
                    for (const int cell : path) {
                        if ((options_[cell] & digit) == 0) {
                            continue;
                        }
                        const int next = topology_.unit_index(cell, group);
                        if (unit != -1 && next != unit) {
                            shared = false;
                            break;
                        }
                        unit = next;
                    }
                    if (!shared || unit < 0) {
                        continue;
                    }
                    bool reduced = false;
                    for (const int cell : topology_.unit(unit)) {
                        if (std::ranges::find(path, cell) == path.end()) {
                            reduced |= remove(cell, digit);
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

    Grid grid_;
    const Topology& topology_;
    Thermometers paths_;
    Domains options_{};
    int empty_ = 0;
    bool valid_ = true;
};

const Topology* grid_topology(const Grid& grid) {
    for (const auto format : {Format::Classic, Format::Large, Format::ExtraLarge}) {
        if (grid.size() == static_cast<std::size_t>(cells(format))) {
            return &topology::for_format(format);
        }
    }
    return nullptr;
}

bool valid_difficulty(Difficulty difficulty) {
    return difficulty == Difficulty::Easy || difficulty == Difficulty::Medium || difficulty == Difficulty::Hard;
}

bool valid_thermometers(const Puzzle& puzzle) {
    if (puzzle.thermometers.empty()) {
        return false;
    }
    const int size = side(puzzle.format);
    std::array<bool, max_side * max_side> occupied{};
    for (const auto& path : puzzle.thermometers) {
        if (path.size() < 2 || path.size() > static_cast<std::size_t>(size)) {
            return false;
        }
        int previous = -1;
        for (const int cell : path) {
            if (cell < 0 || cell >= cells(puzzle.format) || occupied[cell]) {
                return false;
            }
            if (previous >= 0 && (std::abs(cell / size - previous / size) +
                std::abs(cell % size - previous % size) != 1 || puzzle.solution[previous] >= puzzle.solution[cell])) {
                return false;
            }
            occupied[cell] = true;
            previous = cell;
        }
    }
    return true;
}

std::vector<Thermometer> make_thermometers(const Grid& solution, Format format, Random& random) {
    const int size = side(format);
    const int count = cells(format);
    std::array<int, max_side * max_side> starts{};
    std::iota(starts.begin(), starts.begin() + count, 0);
    shuffle(starts, count, random);
    std::array<bool, max_side * max_side> occupied{};
    std::vector<Thermometer> result;
    int covered = 0;
    const int target = count * (28 + static_cast<int>(random_below(random, 19))) / 100;
    for (int index = 0; index < count && covered < target; ++index) {
        const int start = starts[index];
        if (occupied[start]) {
            continue;
        }
        Thermometer path{start};
        const auto length = 3 + random_below(random, static_cast<std::size_t>(size / 2));
        while (path.size() < length) {
            const int cell = path.back();
            const int x = cell % size, y = cell / size;
            const std::array neighbours{x > 0 ? cell - 1 : -1, y > 0 ? cell - size : -1,
                x + 1 < size ? cell + 1 : -1, y + 1 < size ? cell + size : -1};
            std::array<int, 4> choices{};
            std::size_t available = 0;
            for (const int next : neighbours) {
                if (next >= 0 && !occupied[next] && solution[next] > solution[cell]) {
                    choices[available++] = next;
                }
            }
            if (!available) {
                break;
            }
            path.push_back(choices[random_below(random, available)]);
        }
        if (path.size() >= 2) {
            for (const int cell : path) {
                occupied[cell] = true;
            }
            covered += static_cast<int>(path.size());
            result.push_back(std::move(path));
        }
    }
    return result;
}

std::optional<Puzzle> generate_thermo(Format format, Difficulty difficulty, std::uint64_t seed,
                                     std::stop_token stop) {
    const auto& topology = topology::for_format(format);
    const int count = topology.cell_count();
    const int min_empty = count * 53 / 100;
    Random random(seed);
    for (int attempt = 0; attempt < 32 && !stop.stop_requested(); ++attempt) {
        Puzzle puzzle;
        puzzle.type = PuzzleType::Thermo;
        puzzle.format = format;
        puzzle.generation = thermo_generator_version;
        puzzle.seed = seed;
        puzzle.difficulty = difficulty;
        SearchBudget filling{80'000, stop};
        if (Solver(Grid(count), topology).search(1, filling, &random, &puzzle.solution) != 1) {
            continue;
        }
        puzzle.thermometers = make_thermometers(puzzle.solution, format, random);
        puzzle.givens = puzzle.solution;
        std::array<int, max_side * max_side> order{};
        std::iota(order.begin(), order.begin() + count, 0);
        shuffle(order, count, random);
        int empty = 0;
        for (int index = 0; index < count && !stop.stop_requested(); ++index) {
            const int cell = order[index];
            puzzle.givens[cell] = 0;
            const auto rating = LogicalSolver(puzzle.givens, topology, puzzle.thermometers).solve(stop);
            if (!rating || *rating > difficulty) {
                puzzle.givens[cell] = puzzle.solution[cell];
                continue;
            }
            if (++empty >= min_empty && rating == difficulty) {
                SearchBudget proof{120'000, stop};
                if (Solver(puzzle.givens, topology, puzzle.thermometers).search(2, proof) == 1 && !proof.interrupted) {
                    return puzzle;
                }
            }
        }
    }
    return std::nullopt;
}

std::optional<Puzzle> generate_classic(Difficulty difficulty, std::uint64_t seed, std::stop_token stop) {
    // Параметры, порядок обхода и расход случайных чисел входят в контракт версии 1.
    constexpr int max_attempts = 120;
    constexpr int min_empty = 42;
    const auto& topology = topology::for_format(Format::Classic);
    SearchBudget budget{2'500'000, stop};
    Random random(seed);
    for (int attempt = 0; attempt < max_attempts && !budget.interrupted; ++attempt) {
        Puzzle puzzle;
        puzzle.difficulty = difficulty;
        puzzle.seed = seed;
        if (Solver(Grid(cell_count), topology).search(1, budget, &random, &puzzle.solution) != 1) {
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
            if (Solver(puzzle.givens, topology).search(2, budget) != 1 || budget.interrupted) {
                puzzle.givens[cell] = given;
                if (budget.interrupted) {
                    break;
                }
                continue;
            }
            ++empty;
            if (empty >= min_empty && LogicalSolver(puzzle.givens, topology).solve(stop) == difficulty &&
                !stop.stop_requested()) {
                return puzzle;
            }
        }
    }
    return std::nullopt;
}

std::optional<Puzzle> generate_large(Format format, Difficulty difficulty, std::uint64_t seed,
                                     std::stop_token stop) {
    constexpr int max_attempts = 24;
    constexpr int solution_budget = 40'000;
    const auto& topology = topology::for_format(format);
    const int count = topology.cell_count();
    const int min_empty = count * 55 / 100;
    Random random(seed);
    for (int attempt = 0; attempt < max_attempts && !stop.stop_requested(); ++attempt) {
        Puzzle puzzle;
        puzzle.format = format;
        puzzle.generation = generation_for(format);
        puzzle.difficulty = difficulty;
        puzzle.seed = seed;
        SearchBudget budget{solution_budget, stop};
        if (Solver(Grid(count), topology).search(1, budget, &random, &puzzle.solution) != 1) {
            continue;
        }
        puzzle.givens = puzzle.solution;
        std::array<int, max_side * max_side> order{};
        std::iota(order.begin(), order.begin() + count, 0);
        shuffle(order, count, random);

        int empty = 0;
        for (int index = 0; index < count && !stop.stop_requested(); ++index) {
            const int cell = order[index];
            puzzle.givens[cell] = 0;
            // Логическое решение состоит из обязательных шагов. Если оно достроило
            // поле, задача однозначна. Откатываем удаление, если техник уже не хватает.
            const auto rating = LogicalSolver(puzzle.givens, topology).solve(stop);
            if (!rating || *rating > difficulty) {
                puzzle.givens[cell] = puzzle.solution[cell];
                continue;
            }
            if (++empty >= min_empty && rating == difficulty && !stop.stop_requested()) {
                return puzzle;
            }
        }
    }
    return std::nullopt;
}

template<typename T>
bool parse_number(std::string_view token, T& value) {
    if (token.empty()) {
        return false;
    }
    const auto result = std::from_chars(token.data(), token.data() + token.size(), value);
    return result.ec == std::errc{} && result.ptr == token.data() + token.size();
}

} // namespace

std::string puzzle_code(const Puzzle& puzzle) {
    if (puzzle.type != PuzzleType::Classic) {
        const char* prefix = puzzle.type == PuzzleType::Thermo ? "T" : "K";
        return prefix + std::to_string(puzzle.generation) + "-" + std::to_string(side(puzzle.format)) + "-" +
            std::to_string(static_cast<int>(puzzle.difficulty)) + "-" + std::to_string(puzzle.seed);
    }
    if (puzzle.format == Format::Classic) {
        return std::to_string(puzzle.seed);
    }
    return std::to_string(puzzle.generation) + "-" + std::to_string(side(puzzle.format)) + "-" +
           std::to_string(static_cast<int>(puzzle.difficulty)) + "-" + std::to_string(puzzle.seed);
}

std::optional<PuzzleCode> parse_puzzle_code(std::string_view code) {
    const auto type = code.starts_with('T') ? PuzzleType::Thermo :
        code.starts_with('K') ? PuzzleType::Killer : PuzzleType::Classic;
    if (type != PuzzleType::Classic) {
        code.remove_prefix(1);
    }
    std::array<int, 3> fields{};
    for (int& field : fields) {
        const auto separator = code.find('-');
        if (separator == std::string_view::npos || !parse_number(code.substr(0, separator), field)) {
            return std::nullopt;
        }
        code.remove_prefix(separator + 1);
    }
    const auto format = static_cast<Format>(fields[1]);
    const auto difficulty = static_cast<Difficulty>(fields[2]);
    std::uint64_t seed = 0;
    const bool supported = supports_format(type, format) &&
        (type != PuzzleType::Classic || format != Format::Classic) && fields[0] == generation_for(type, format);
    if (!supported ||
        !valid_difficulty(difficulty) || !parse_number(code, seed)) {
        return std::nullopt;
    }
    return PuzzleCode{format, difficulty, seed, type};
}

bool valid_solution(const Grid& grid) {
    const auto* topology = grid_topology(grid);
    return topology && std::ranges::none_of(grid, [](auto digit) { return digit == 0; }) &&
           Solver(grid, *topology).valid();
}

bool valid_puzzle(const Puzzle& puzzle, bool verify_uniqueness) {
    if (!supports_format(puzzle.type, puzzle.format) || !valid_difficulty(puzzle.difficulty) ||
        puzzle.generation != generation_for(puzzle.type, puzzle.format)) {
        return false;
    }
    const auto size = static_cast<std::size_t>(cells(puzzle.format));
    if (puzzle.givens.size() != size || puzzle.solution.size() != size || !valid_solution(puzzle.solution) ||
        !std::ranges::equal(puzzle.givens, puzzle.solution, [](auto given, auto solved) {
            return given == 0 || given == solved;
        })) {
        return false;
    }
    if (puzzle.type != PuzzleType::Thermo && !puzzle.thermometers.empty()) {
        return false;
    }
    if (puzzle.type == PuzzleType::Killer) {
        return valid_killer_solution(puzzle, puzzle.solution) &&
            (!verify_uniqueness || classify_killer(puzzle) || count_killer_solutions(puzzle) == 1);
    }
    if (!puzzle.cages.empty()) {
        return false;
    }
    if (puzzle.type == PuzzleType::Thermo) {
        // Полное логическое решение однозначно, поскольку каждый шаг обязателен.
        return valid_thermometers(puzzle) && (!verify_uniqueness ||
            LogicalSolver(puzzle.givens, topology::for_format(puzzle.format), puzzle.thermometers).solve() == puzzle.difficulty);
    }
    if (!verify_uniqueness || classify(puzzle.givens)) {
        return true;
    }
    SearchBudget budget{2'500'000, {}};
    return Solver(puzzle.givens, topology::for_format(puzzle.format)).search(2, budget) == 1 && !budget.interrupted;
}

int count_solutions(Grid grid, int limit) {
    const auto* topology = grid_topology(grid);
    if (!topology || limit < 1) {
        return 0;
    }
    SearchBudget budget{std::numeric_limits<std::uint64_t>::max(), {}};
    return Solver(std::move(grid), *topology).search(limit, budget);
}

std::optional<Difficulty> classify(Grid grid) {
    const auto* topology = grid_topology(grid);
    return topology ? LogicalSolver(std::move(grid), *topology).solve() : std::nullopt;
}

std::optional<Difficulty> classify(const Puzzle& puzzle) {
    switch (puzzle.type) {
    case PuzzleType::Thermo:
        if (!valid_puzzle(puzzle, false)) {
            return std::nullopt;
        }
        return LogicalSolver(puzzle.givens, topology::for_format(puzzle.format), puzzle.thermometers).solve();
    case PuzzleType::Killer:
        return classify_killer(puzzle);
    default:
        return classify(puzzle.givens);
    }
}

std::optional<Puzzle> generate(Difficulty difficulty, std::uint64_t seed, std::stop_token stop) {
    return generate(Format::Classic, difficulty, seed, stop);
}

std::optional<Puzzle> generate(Format format, Difficulty difficulty, std::uint64_t seed, std::stop_token stop) {
    if (!valid_format(format) || !valid_difficulty(difficulty) || stop.stop_requested()) {
        return std::nullopt;
    }
    if (format == Format::Classic) {
        return generate_classic(difficulty, seed, stop);
    }
    return generate_large(format, difficulty, seed, stop);
}

std::optional<Puzzle> generate(PuzzleType type, Format format, Difficulty difficulty, std::uint64_t seed, std::stop_token stop) {
    if (!supports_format(type, format) || !valid_difficulty(difficulty) || stop.stop_requested()) {
        return std::nullopt;
    }
    if (type == PuzzleType::Thermo) {
        return generate_thermo(format, difficulty, seed, stop);
    }
    if (type == PuzzleType::Killer && format == Format::Classic) {
        return generate_killer(difficulty, seed, stop);
    }
    return type == PuzzleType::Classic ? generate(format, difficulty, seed, stop) : std::nullopt;
}

} // namespace gridelium
