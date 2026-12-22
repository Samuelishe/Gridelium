#include "killer.hpp"

#include "topology.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <numeric>
#include <random>
#include <utility>

namespace gridelium {
namespace {

using topology::Mask;
using topology::bit;
using Domains = std::array<Mask, cell_count>;
using Random = std::mt19937_64;
constexpr int size = 9;
constexpr Mask digits = topology::all_digits(Format::Classic);
constexpr int unit_total = 27;

struct SumCombinations {
    std::array<std::array<std::vector<Mask>, 46>, max_cage_size + 1> by_size_and_sum;

    SumCombinations() {
        for (Mask mask = 2; mask <= digits; mask += 2) {
            const auto count = std::popcount(mask);
            if (count > max_cage_size) {
                continue;
            }
            int sum = 0;
            for (Mask remaining = mask; remaining; remaining &= remaining - 1) {
                sum += std::countr_zero(remaining);
            }
            by_size_and_sum[count][sum].push_back(mask);
        }
    }
};

const std::vector<Mask>& combinations(const Cage& cage) {
    static const SumCombinations table;
    return table.by_size_and_sum[cage.cells.size()][cage.sum];
}

bool adjacent(int first, int second) {
    return std::abs(first / size - second / size) + std::abs(first % size - second % size) == 1;
}

bool restrict_to(Mask& domain, Mask mask, bool& changed) {
    const auto next = domain & mask;
    changed |= next != domain;
    domain = next;
    return next != 0;
}

bool unit_pass(Domains& domains, bool hidden, bool& changed) {
    const auto& topology = topology::for_format(Format::Classic);
    for (int index = 0; index < unit_total; ++index) {
        const auto unit = topology.unit(index);
        Mask fixed = 0;
        for (int cell : unit) {
            const Mask domain = domains[cell];
            if (std::has_single_bit(domain)) {
                if (fixed & domain) {
                    return false;
                }
                fixed |= domain;
            }
        }
        for (int cell : unit) {
            if (!std::has_single_bit(domains[cell]) && !restrict_to(domains[cell], ~fixed, changed)) {
                return false;
            }
        }
        if (!hidden) {
            continue;
        }
        for (int digit = 1; digit <= size; ++digit) {
            const Mask flag = bit(digit);
            int location = -1;
            int occurrences = 0;
            for (int cell : unit) {
                if (domains[cell] & flag) {
                    location = cell;
                    ++occurrences;
                }
            }
            if (occurrences == 0 || (occurrences == 1 && !restrict_to(domains[location], flag, changed))) {
                return false;
            }
        }
    }
    return true;
}

void cage_assignments(const std::array<Mask, max_cage_size>& positions, int count, int at, Mask remaining,
                      std::array<Mask, max_cage_size>& placement, std::array<Mask, max_cage_size>& supports,
                      Mask& mandatory) {
    if (at >= count) {
        Mask used = 0;
        for (int i = 0; i < count; ++i) {
            supports[i] |= placement[i];
            used |= placement[i];
        }
        mandatory &= used;
        return;
    }
    if (at >= max_cage_size) {
        return;
    }
    for (Mask options = remaining & positions[at]; options; options &= options - 1) {
        const Mask candidate = options & (~options + 1);
        placement[at] = candidate;
        cage_assignments(positions, count, at + 1, remaining ^ candidate, placement, supports, mandatory);
    }
}

bool cage_pass(Domains& domains, const std::vector<Cage>& cages, int techniques, bool& changed) {
    const auto& topology = topology::for_format(Format::Classic);
    for (const auto& cage : cages) {
        std::array<Mask, max_cage_size> can_use{};
        Mask fixed = 0;
        Mask possible = 0;
        for (std::size_t i = 0; i < cage.cells.size(); ++i) {
            const auto domain = domains[cage.cells[i]];
            if (std::has_single_bit(domain) && (fixed & domain)) {
                return false;
            }
            fixed |= std::has_single_bit(domain) ? domain : 0;
            possible |= domain;
            can_use[i] = domain;
        }
        std::array<Mask, max_cage_size> support{};
        Mask mandatory = digits;
        Mask union_mask = 0;
        for (Mask combination : combinations(cage)) {
            if ((combination & fixed) != fixed || (combination & possible) != combination) {
                continue;
            }
            if (techniques == 0) {
                union_mask |= combination;
            } else {
                std::array<Mask, max_cage_size> placement{};
                cage_assignments(can_use, static_cast<int>(cage.cells.size()), 0, combination, placement, support, mandatory);
            }
        }
        for (std::size_t i = 0; i < cage.cells.size(); ++i) {
            const Mask mask = techniques == 0 ? union_mask & (std::has_single_bit(can_use[i]) ? digits : ~fixed) : support[i];
            if (!restrict_to(domains[cage.cells[i]], mask, changed)) {
                return false;
            }
        }
        if (techniques < 2) {
            continue;
        }
        // Если обязательная цифра области целиком ограничена одной линией или блоком,
        // в остальной части этой единицы её быть не может.
        for (Mask flags = mandatory; flags; flags &= flags - 1) {
            const Mask flag = flags & (~flags + 1);
            const auto pivot = std::ranges::find_if(cage.cells, [&](int id) { return domains[id] & flag; });
            if (pivot == cage.cells.end()) {
                return false;
            }
            for (int group = 0; group < 3; ++group) {
                const int unit = topology.unit_index(*pivot, group);
                if (std::ranges::any_of(cage.cells, [&](int id) {
                    return (domains[id] & flag) && topology.unit_index(id, group) != unit;
                })) {
                    continue;
                }
                for (int id : topology.unit(unit)) {
                    if (std::ranges::find(cage.cells, id) == cage.cells.end() && !restrict_to(domains[id], ~flag, changed)) {
                        return false;
                    }
                }
            }
        }
    }
    return true;
}

bool deduce(Domains& domains, const std::vector<Cage>& cages, int techniques) {
    bool changed = true;
    while (changed) {
        changed = false;
        if (!unit_pass(domains, techniques >= 1, changed) || !cage_pass(domains, cages, techniques, changed)) {
            return false;
        }
    }
    return true;
}

Domains initial_domains(const Puzzle& puzzle) {
    Domains initial;
    for (int i = 0; i < cell_count; ++i) {
        initial[i] = puzzle.givens[i] == 0 ? digits : bit(puzzle.givens[i]);
    }
    return initial;
}

int first_branch(const Domains& domains) {
    int index = -1;
    int smallest = size + 1;
    for (int cell = 0; cell < cell_count; ++cell) {
        const auto choices = std::popcount(domains[cell]);
        if (choices > 1 && choices < smallest) {
            smallest = choices;
            index = cell;
        }
    }
    return index;
}

int search(Domains domains, const std::vector<Cage>& cages, int limit, int& budget, std::stop_token stop) {
    if (budget <= 0 || stop.stop_requested()) {
        return 0;
    }
    --budget;
    if (!deduce(domains, cages, 2)) {
        return 0;
    }
    const int cell = first_branch(domains);
    if (cell < 0) {
        return 1;
    }
    int count = 0;
    for (Mask options = domains[cell]; options && count < limit && budget > 0; options &= options - 1) {
        auto guess = domains;
        guess[cell] = options & (~options + 1);
        count += search(guess, cages, limit - count, budget, stop);
    }
    return count;
}

std::optional<Difficulty> rate(Domains domains, const std::vector<Cage>& cages, std::stop_token stop) {
    for (int stage = 0; stage < 3 && !stop.stop_requested(); ++stage) {
        if (!deduce(domains, cages, stage)) {
            return {};
        }
        if (first_branch(domains) < 0) {
            return static_cast<Difficulty>(stage);
        }
    }
    // Одна гипотеза с немедленным противоречием исключает кандидата.
    // Внутри гипотезы выполняются только конечные логические проходы.
    int probes = 0;
    bool changed = true;
    while (changed && probes < 180 && !stop.stop_requested()) {
        changed = false;
        for (int count = 2; count <= 3; ++count) {
            for (int cell = 0; cell < cell_count && probes < 180 && !stop.stop_requested(); ++cell) {
                if (std::popcount(domains[cell]) != count) {
                    continue;
                }
                for (Mask options = domains[cell]; options && probes < 180; options &= options - 1) {
                    const Mask flag = options & (~options + 1);
                    auto assumption = domains;
                    assumption[cell] = flag;
                    ++probes;
                    if (!deduce(assumption, cages, 2)) {
                        domains[cell] &= ~flag;
                        changed = true;
                        if (!domains[cell] || !deduce(domains, cages, 2)) {
                            return {};
                        }
                        if (first_branch(domains) < 0) {
                            return Difficulty::Hard;
                        }
                        break;
                    }
                }
            }
        }
    }
    return {};
}

template<class T>
void shuffle(std::vector<T>& items, Random& random) {
    for (std::size_t i = items.size(); i > 1; --i) {
        std::swap(items[i - 1], items[random() % i]);
    }
}

std::vector<Cage> partition(const Grid& solved, Random& random, int maximum_size) {
    std::vector<std::pair<int, int>> edges;
    for (int cell = 0; cell < cell_count; ++cell) {
        if (cell % size < size - 1) edges.emplace_back(cell, cell + 1);
        if (cell / size < size - 1) edges.emplace_back(cell, cell + size);
    }
    shuffle(edges, random);
    std::array<std::vector<int>, cell_count> parts;
    std::array<Mask, cell_count> masks{};
    std::array<int, cell_count> owner;
    std::iota(owner.begin(), owner.end(), 0);
    for (int i = 0; i < cell_count; ++i) {
        parts[i].push_back(i);
        masks[i] = bit(solved[i]);
    }
    for (const auto& [from, to] : edges) {
        const int a = owner[from];
        const int b = owner[to];
        if (a == b || (masks[a] & masks[b]) || parts[a].size() + parts[b].size() > static_cast<std::size_t>(maximum_size)) {
            continue;
        }
        if (parts[a].size() > 1 && parts[b].size() > 1 && random() % 4 == 0) {
            continue;
        }
        for (int cell : parts[b]) {
            owner[cell] = a;
            parts[a].push_back(cell);
        }
        masks[a] |= masks[b];
        parts[b].clear();
    }
    std::vector<Cage> result;
    for (auto& part : parts) {
        if (part.empty()) {
            continue;
        }
        std::ranges::sort(part);
        int sum = 0;
        for (int cell : part) sum += solved[cell];
        result.push_back({sum, std::move(part)});
    }
    std::ranges::sort(result, {}, [](const Cage& cage) { return cage.cells.front(); });
    return result;
}

bool valid_clues(const Puzzle& puzzle) {
    return puzzle.type == PuzzleType::Killer && puzzle.format == Format::Classic &&
        puzzle.givens.size() == cell_count && std::ranges::all_of(puzzle.givens, [](int digit) { return digit <= size; }) &&
        valid_cages(puzzle.cages);
}

} // namespace

int cage_index(const Puzzle& puzzle, int cell) {
    for (std::size_t index = 0; index < puzzle.cages.size(); ++index) {
        if (std::ranges::find(puzzle.cages[index].cells, cell) != puzzle.cages[index].cells.end()) {
            return static_cast<int>(index);
        }
    }
    return -1;
}

bool valid_cages(const std::vector<Cage>& cages) {
    std::array<bool, cell_count> covered{};
    for (const auto& cage : cages) {
        if (cage.cells.empty() || cage.cells.size() > max_cage_size || cage.sum < 1 || cage.sum > 45 ||
            combinations(cage).empty()) {
            return false;
        }
        for (int cell : cage.cells) {
            if (cell < 0 || cell >= cell_count || std::exchange(covered[cell], true)) {
                return false;
            }
        }
        std::array<bool, max_cage_size> connected{};
        connected[0] = true;
        for (std::size_t pass = 1; pass < cage.cells.size(); ++pass) {
            for (std::size_t i = 0; i < cage.cells.size(); ++i) {
                for (std::size_t j = 0; j < cage.cells.size(); ++j) {
                    connected[i] |= connected[j] && adjacent(cage.cells[i], cage.cells[j]);
                }
            }
        }
        if (std::ranges::find(connected.begin(), connected.begin() + cage.cells.size(), false) != connected.begin() + cage.cells.size()) {
            return false;
        }
    }
    return std::ranges::all_of(covered, [](bool value) { return value; });
}

bool valid_killer_solution(const Puzzle& puzzle, const Grid& grid) {
    if (grid.size() != cell_count || !valid_clues(puzzle) || !valid_solution(grid)) {
        return false;
    }
    for (const auto& cage : puzzle.cages) {
        Mask seen = 0;
        int sum = 0;
        for (int cell : cage.cells) {
            const int digit = grid[cell];
            if (seen & bit(digit)) {
                return false;
            }
            seen |= bit(digit);
            sum += digit;
        }
        if (sum != cage.sum) {
            return false;
        }
    }
    return true;
}

bool cage_has_combination(const Cage& cage, std::uint32_t used_digits) {
    return std::ranges::any_of(combinations(cage), [used_digits](Mask combination) {
        return (used_digits & combination) == used_digits;
    });
}

int count_killer_solutions(const Puzzle& puzzle, int limit, std::stop_token stop) {
    if (limit < 1 || !valid_clues(puzzle)) {
        return 0;
    }
    int budget = 100'000;
    const int result = search(initial_domains(puzzle), puzzle.cages, limit, budget, stop);
    return budget > 0 && !stop.stop_requested() ? result : -1;
}

std::optional<Difficulty> classify_killer(const Puzzle& puzzle, std::stop_token stop) {
    return valid_clues(puzzle) ? rate(initial_domains(puzzle), puzzle.cages, stop) : std::nullopt;
}

std::optional<Puzzle> generate_killer(Difficulty difficulty, std::uint64_t seed, std::stop_token stop) {
    if (difficulty < Difficulty::Easy || difficulty > Difficulty::Hard) {
        return {};
    }
    Random random(seed);
    for (int base = 0; base < 12 && !stop.stop_requested(); ++base) {
        auto source = generate(Difficulty::Easy, random(), stop);
        if (!source) {
            continue;
        }
        Puzzle puzzle;
        puzzle.type = PuzzleType::Killer;
        puzzle.solution = std::move(source->solution);
        puzzle.difficulty = difficulty;
        puzzle.seed = seed;
        puzzle.generation = killer_generator_version;
        for (int attempt = 0; attempt < 30 && !stop.stop_requested(); ++attempt) {
            const int cap = 2 + (attempt / 5) % 4;
            puzzle.cages = partition(puzzle.solution, random, cap);
            const auto singleton_count = std::ranges::count_if(puzzle.cages, [](const Cage& cage) { return cage.cells.size() == 1; });
            if (singleton_count > 19 || classify_killer(puzzle, stop) != difficulty) {
                continue;
            }
            if (count_killer_solutions(puzzle, 2, stop) == 1) {
                return puzzle;
            }
        }
    }
    return {};
}

} // namespace gridelium
