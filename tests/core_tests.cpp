#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "core/campaign.hpp"
#include "core/game.hpp"
#include "core/killer.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <iostream>
#include <limits>
#include <set>
#include <stop_token>
#include <string>
#include <unordered_set>
#include <vector>

namespace {

using namespace gridelium;

const Puzzle& fixture() {
    static const auto puzzle = generate(Difficulty::Easy, 9);
    REQUIRE(puzzle.has_value());
    return *puzzle;
}

TEST_CASE("Killer cages form a connected partition and exclude otherwise valid classic solutions") {
    Puzzle puzzle = fixture();
    puzzle.type = PuzzleType::Killer;
    puzzle.givens.assign(cell_count, 0);
    for (int cell = 0; cell < cell_count; ++cell) {
        puzzle.cages.push_back({puzzle.solution[cell], {cell}});
    }
    REQUIRE(valid_puzzle(puzzle));
    CHECK(classify_killer(puzzle) == Difficulty::Easy);
    CHECK(count_killer_solutions(puzzle) == 1);
    auto alternate = puzzle.solution;
    for (auto& number : alternate) {
        number = number == 9 ? 1 : number + 1;
    }
    CHECK(valid_solution(alternate));
    CHECK_FALSE(valid_killer_solution(puzzle, alternate));

    auto invalid = puzzle.cages;
    invalid.pop_back();
    CHECK_FALSE(valid_cages(invalid));
    invalid.front().cells.push_back(1);
    CHECK_FALSE(valid_cages(invalid));
    invalid = puzzle.cages;
    invalid.front().cells.push_back(cell_count - 1);
    invalid.front().sum += invalid.back().sum;
    invalid.pop_back();
    CHECK_FALSE(valid_cages(invalid));
}

TEST_CASE("Killer uses visible cage constraints and keeps rejected input out of history") {
    Puzzle puzzle = fixture();
    puzzle.type = PuzzleType::Killer;
    puzzle.givens.assign(cell_count, 0);
    for (int cell = 0; cell < cell_count; ++cell) {
        puzzle.cages.push_back({puzzle.solution[cell], {cell}});
    }
    const int correct = puzzle.solution[0];
    const int wrong = correct == 9 ? 1 : correct + 1;
    Session assisted(puzzle, {true, true, 0, 0}, AssistPreset::Custom);
    assisted.resume(0);
    CHECK(assisted.apply({ActionKind::Enter, 0, wrong}, 0).feedback == Feedback::Blocked);
    CHECK(assisted.state().history.empty());
    CHECK(assisted.apply({ActionKind::AddNote, 0, correct}, 0).changed);
    CHECK(assisted.apply({ActionKind::AddNote, 0, wrong}, 0).changed);
    CHECK(assisted.apply({ActionKind::EraseAt, 0, wrong}, 0).changed);
    const auto remaining = assisted.state().cells[0].notes;
    CHECK(assisted.apply({ActionKind::Undo}, 0).changed);
    CHECK(assisted.state().cells[0].notes != remaining);
    CHECK(assisted.apply({ActionKind::Redo}, 0).changed);
    CHECK(assisted.state().cells[0].notes == remaining);

    Session unassisted(puzzle, {}, AssistPreset::None);
    unassisted.resume(0);
    CHECK(unassisted.apply({ActionKind::Enter, 0, wrong}, 0).changed);
    CHECK(unassisted.apply({ActionKind::Enter, 0, correct}, 0).feedback == Feedback::Occupied);
}

TEST_CASE("Killer codes carry the rules and reproduce the exact generated cages") {
    constexpr std::uint64_t seed = 403;
    for (const auto difficulty : {Difficulty::Easy, Difficulty::Medium, Difficulty::Hard}) {
        const auto puzzle = generate(PuzzleType::Killer, Format::Classic, difficulty, seed);
        REQUIRE(puzzle);
        const auto code = parse_puzzle_code(puzzle_code(*puzzle));
        REQUIRE(code);
        CHECK(code->type == PuzzleType::Killer);
        CHECK(code->format == Format::Classic);
        CHECK(code->difficulty == difficulty);
        CHECK(classify_killer(*puzzle) == difficulty);
        CHECK(count_killer_solutions(*puzzle) == 1);
        CHECK(generate(code->type, code->format, code->difficulty, code->seed) == puzzle);
    }
    CHECK_FALSE(parse_puzzle_code("K1-16-1-403"));
    std::stop_source stop;
    stop.request_stop();
    CHECK_FALSE(generate_killer(Difficulty::Hard, seed, stop.get_token()));
}

TEST_CASE("The current Bureau records exclude legacy puzzles without removing their progression") {
    using namespace campaign;
    const Record legacy{"old", "blueprint-01", Preset::Expert, Difficulty::Medium, {},
        0, 0, 120000, 1, 1000, score_version, 17, generator_version};
    const Record current{"new", "blueprint-01", Preset::Medium, Difficulty::Medium, {},
        0, 0, 120000, 2, 850, score_version, 19, killer_generator_version, PuzzleType::Killer};
    const std::array records{legacy, current};
    CHECK(valid_record(legacy));
    CHECK(valid_record(current));
    const Progress progress(records);
    CHECK(progress.total("blueprint") == 1000);
    const auto mission = rating_row("dev", "Engineer", progress, {{}, "blueprint-01", {}});
    REQUIRE(mission);
    REQUIRE(mission->record);
    CHECK(mission->record->type == PuzzleType::Killer);
    CHECK(mission->points == 850);
    const auto chapter = rating_row("dev", "Engineer", progress, {"blueprint", {}, {}});
    REQUIRE(chapter);
    CHECK(chapter->points == 850);
}

std::vector<int> empty_cells(const Puzzle& puzzle) {
    std::vector<int> result;
    for (int cell = 0; cell < cells(puzzle.format); ++cell) {
        if (puzzle.givens[cell] == 0) {
            result.push_back(cell);
        }
    }
    return result;
}

struct OracleDimensions {
    int size = 9;
    int height = 3;
    int width = 3;
};

bool allowed(const Grid& grid, int cell, int digit, OracleDimensions dimensions = {}) {
    const auto [size, height, width] = dimensions;
    const int row = cell / size;
    const int column = cell % size;
    const int block_start = (row / height * height) * size + column / width * width;
    for (int offset = 0; offset < size; ++offset) {
        if (grid[row * size + offset] == digit || grid[offset * size + column] == digit ||
            grid[block_start + offset / width * size + offset % width] == digit) {
            return false;
        }
    }
    return true;
}

class ExactCover {
public:
    ExactCover(const Grid& grid, OracleDimensions dimensions) : grid_(grid), dimensions_(dimensions) {
        const auto [size, height, width] = dimensions;
        const int count = size * size;
        const int columns = 4 * count;
        links_.resize(columns + 1);
        for (int column = 0; column <= columns; ++column) {
            links_[column] = {column, column, (column + columns) % (columns + 1),
                              (column + 1) % (columns + 1), column, 0};
        }

        // Точное покрытие использует ограничения «один раз», включая
        // принадлежность каждому числу в каждой строке, столбце и блоке.
        for (int cell = 0; cell < count; ++cell) {
            const int row = cell / size;
            const int column = cell % size;
            const int box = row / height * (size / width) + column / width;
            for (int digit = 0; digit < size; ++digit) {
                if (grid[cell] != 0 && grid[cell] != digit + 1) {
                    continue;
                }
                const int choice = cell * size + digit;
                const int first = static_cast<int>(links_.size());
                const std::array requirements{1 + cell, 1 + count + row * size + digit,
                                              1 + 2 * count + column * size + digit,
                                              1 + 3 * count + box * size + digit};
                for (int offset = 0; offset < 4; ++offset) {
                    const int head = requirements[offset];
                    const int up = links_[head].up;
                    const int index = static_cast<int>(links_.size());
                    links_.push_back({up, head, first + (offset + 3) % 4, first + (offset + 1) % 4, head, choice});
                    links_[up].down = index;
                    links_[head].up = index;
                    ++links_[head].count;
                }
            }
        }
    }

    int search(int limit, Grid& solution) {
        if (links_[0].right == 0) {
            solution = grid_;
            return 1;
        }
        int best = links_[0].right;
        for (int column = links_[best].right; column != 0; column = links_[column].right) {
            if (links_[column].count < links_[best].count) {
                best = column;
            }
        }

        int found = 0;
        cover(best);
        for (int row = links_[best].down; row != best && found < limit; row = links_[row].down) {
            const int choice = links_[row].choice;
            grid_[choice / dimensions_.size] = static_cast<std::uint8_t>(choice % dimensions_.size + 1);
            for (int link = links_[row].right; link != row; link = links_[link].right) {
                cover(links_[link].column);
            }
            found += search(limit - found, solution);
            for (int link = links_[row].left; link != row; link = links_[link].left) {
                uncover(links_[link].column);
            }
        }
        uncover(best);
        return found;
    }

private:
    struct Link {
        int up;
        int down;
        int left;
        int right;
        int column;
        int choice;
        int count = 0;
    };

    void cover(int column) {
        const auto& head = links_[column];
        links_[head.left].right = head.right;
        links_[head.right].left = head.left;
        for (int row = head.down; row != column; row = links_[row].down) {
            for (int index = links_[row].right; index != row; index = links_[index].right) {
                const auto& link = links_[index];
                links_[link.up].down = link.down;
                links_[link.down].up = link.up;
                --links_[link.column].count;
            }
        }
    }

    void uncover(int column) {
        const auto& head = links_[column];
        for (int row = head.up; row != column; row = links_[row].up) {
            for (int index = links_[row].left; index != row; index = links_[index].left) {
                const auto& link = links_[index];
                links_[link.up].down = index;
                links_[link.down].up = index;
                ++links_[link.column].count;
            }
        }
        links_[head.left].right = column;
        links_[head.right].left = column;
    }

    Grid grid_;
    OracleDimensions dimensions_;
    std::vector<Link> links_;
};

int solve_oracle(const Grid& grid, int limit, Grid& solution, OracleDimensions dimensions = {}) {
    return ExactCover(grid, dimensions).search(limit, solution);
}

bool solve_singles(Grid grid, bool hidden, OracleDimensions dimensions = {}) {
    const auto [size, height, width] = dimensions;
    bool changed;
    do {
        changed = false;
        for (int cell = 0; cell < size * size; ++cell) {
            if (grid[cell] != 0) {
                continue;
            }
            int count = 0;
            int sole_digit = 0;
            for (int digit = 1; digit <= size; ++digit) {
                if (!allowed(grid, cell, digit, dimensions)) {
                    continue;
                }
                sole_digit = digit;
                ++count;
                if (hidden) {
                    int row_candidates = 0;
                    int column_candidates = 0;
                    int box_candidates = 0;
                    for (int position = 0; position < size * size; ++position) {
                        if (grid[position] != 0 || !allowed(grid, position, digit, dimensions)) {
                            continue;
                        }
                        row_candidates += position / size == cell / size;
                        column_candidates += position % size == cell % size;
                        box_candidates += position / (height * size) == cell / (height * size) &&
                                          position % size / width == cell % size / width;
                    }
                    if (row_candidates == 1 || column_candidates == 1 || box_candidates == 1) {
                        count = 1;
                        break;
                    }
                }
            }
            if (count == 1) {
                grid[cell] = static_cast<std::uint8_t>(sole_digit);
                changed = true;
            }
        }
    } while (changed);
    return valid_solution(grid);
}

TEST_CASE("completed grids, contradictions and solution limits") {
    const auto solved = fixture().solution;
    CHECK(valid_solution(solved));
    CHECK(count_solutions(solved) == 1);
    Grid broken = solved;
    broken[0] = broken[1];
    CHECK_FALSE(valid_solution(broken));
    CHECK(count_solutions(broken) == 0);
    broken[0] = 10;
    CHECK(count_solutions(broken) == 0);
    CHECK_FALSE(classify(broken).has_value());
    broken = solved;
    broken[0] = 0;
    CHECK_FALSE(valid_solution(broken));
    CHECK(count_solutions(broken) == 1);
    CHECK(count_solutions(Grid(cell_count), 3) == 3);
    CHECK(count_solutions(Grid(cell_count), 0) == 0);
    CHECK_FALSE(classify(Grid(cell_count)).has_value());
}

TEST_CASE("generation is bounded, diverse, reproducible and classified") {
    constexpr int sample_count = 512;
    std::unordered_set<std::string> seen;
    for (const Difficulty difficulty : {Difficulty::Easy, Difficulty::Medium, Difficulty::Hard}) {
        std::chrono::nanoseconds total{};
        std::chrono::nanoseconds worst{};
        int generated = 0;
        for (int index = 0; index < sample_count; ++index) {
            const auto seed = static_cast<std::uint64_t>(index) * 0x9e3779b97f4a7c15ULL;
            CAPTURE(static_cast<int>(difficulty));
            CAPTURE(seed);
            const auto begin = std::chrono::steady_clock::now();
            const auto puzzle = generate(difficulty, seed);
            const auto elapsed = std::chrono::steady_clock::now() - begin;
            total += elapsed;
            worst = std::max(worst, elapsed);
            CHECK(puzzle.has_value());
            if (!puzzle) {
                continue;
            }
            ++generated;
            CHECK(valid_solution(puzzle->solution));
            CHECK(puzzle->difficulty == difficulty);
            CHECK(puzzle->seed == seed);
            CHECK(classify(puzzle->givens) == difficulty);
            CHECK(solve_singles(puzzle->givens, false) == (difficulty == Difficulty::Easy));
            CHECK(solve_singles(puzzle->givens, true) == (difficulty != Difficulty::Hard));
            CHECK(seen.emplace(puzzle->givens.begin(), puzzle->givens.end()).second);
            auto independent_grid = puzzle->givens;
            Grid independent_solution{};
            CHECK(solve_oracle(independent_grid, 2, independent_solution) == 1);
            CHECK(independent_solution == puzzle->solution);
            if (index < 4) {
                CHECK(generate(difficulty, seed) == puzzle);
            }
        }
        using Milliseconds = std::chrono::duration<double, std::milli>;
        std::cout << "Difficulty " << static_cast<int>(difficulty) << ": " << generated
                  << "/" << sample_count << ", mean " << Milliseconds(total).count() / sample_count
                  << " ms, max " << Milliseconds(worst).count() << " ms\n";
    }
    CHECK(seen.size() == 3 * sample_count);
    CHECK_FALSE(generate(static_cast<Difficulty>(-1), 2).has_value());
    std::stop_source source;
    source.request_stop();
    CHECK_FALSE(generate(Difficulty::Hard, 2, source.get_token()).has_value());
}

TEST_CASE("classic codes still produce the version one grids") {
    const std::array givens{
        "543901860000768000086000912058000100060010300430090200010604720324079008000085400",
        "543901860000768000086000912058000100060010300430090200000604720324079008000085400",
        "060000410007020000100400000000692070300018206000000008000700100605000000090000002",
    };
    const std::array solutions{
        "543921867192768543786453912258347196967512384431896275815634729324179658679285431",
        "543921867192768543786453912258347196967512384431896275815634729324179658679285431",
        "562983417947125863138476529854692371379518246216347958423769185685231794791854632",
    };
    const auto digits = [](const Grid& grid) {
        std::string text;
        for (auto digit : grid) {
            text += static_cast<char>('0' + digit);
        }
        return text;
    };
    for (std::size_t index = 0; index < givens.size(); ++index) {
        const auto puzzle = generate(static_cast<Difficulty>(index), 9);
        REQUIRE(puzzle.has_value());
        CHECK(puzzle->format == Format::Classic);
        CHECK(puzzle->generation == 1);
        CHECK(puzzle_code(*puzzle) == "9");
        CHECK(digits(puzzle->givens) == givens[index]);
        CHECK(digits(puzzle->solution) == solutions[index]);
    }
}

TEST_CASE("large grids have one solution, use the requested techniques and reproduce their codes") {
    constexpr int sample_count = 100;
    for (const Format format : {Format::Large, Format::ExtraLarge}) {
        std::unordered_set<std::string> seen;
        const OracleDimensions dimensions = format == Format::Large ? OracleDimensions{12, 3, 4} :
                                                                     OracleDimensions{16, 4, 4};
        for (const Difficulty difficulty : {Difficulty::Easy, Difficulty::Medium, Difficulty::Hard}) {
            std::chrono::nanoseconds total{};
            std::chrono::nanoseconds worst{};
            int generated = 0;
            for (int index = 0; index < sample_count; ++index) {
                const auto seed = static_cast<std::uint64_t>(index) * 0x9e3779b97f4a7c15ULL;
                CAPTURE(dimensions.size);
                CAPTURE(static_cast<int>(difficulty));
                CAPTURE(seed);
                const auto begin = std::chrono::steady_clock::now();
                const auto puzzle = generate(format, difficulty, seed);
                const auto elapsed = std::chrono::steady_clock::now() - begin;
                total += elapsed;
                worst = std::max(worst, elapsed);
                CHECK(puzzle.has_value());
                if (!puzzle) {
                    continue;
                }
                ++generated;
                CHECK(puzzle->format == format);
                CHECK(puzzle->difficulty == difficulty);
                CHECK(puzzle->generation == 2);
                CHECK(valid_puzzle(*puzzle));
                CHECK(classify(puzzle->givens) == difficulty);
                CHECK(seen.emplace(puzzle->givens.begin(), puzzle->givens.end()).second);
                if (index < 12) {
                    CHECK(solve_singles(puzzle->givens, false, dimensions) == (difficulty == Difficulty::Easy));
                    CHECK(solve_singles(puzzle->givens, true, dimensions) == (difficulty != Difficulty::Hard));
                    auto independent_grid = puzzle->givens;
                    Grid independent_solution;
                    REQUIRE(solve_oracle(independent_grid, 2, independent_solution, dimensions) == 1);
                    CHECK(independent_solution == puzzle->solution);
                    bool valid = true;
                    for (int cell = 0; cell < dimensions.size * dimensions.size; ++cell) {
                        const auto value = independent_solution[cell];
                        independent_solution[cell] = 0;
                        valid = valid && value >= 1 && value <= dimensions.size &&
                                allowed(independent_solution, cell, value, dimensions);
                        independent_solution[cell] = value;
                    }
                    CHECK(valid);
                }
                if (index < 3) {
                    const auto code = parse_puzzle_code(puzzle_code(*puzzle));
                    REQUIRE(code.has_value());
                    CHECK(generate(code->format, code->difficulty, code->seed) == puzzle);
                }
            }
            using Milliseconds = std::chrono::duration<double, std::milli>;
            std::cout << dimensions.size << " x " << dimensions.size << ", difficulty "
                      << static_cast<int>(difficulty) << ": " << generated << "/" << sample_count
                      << ", mean " << Milliseconds(total).count() / sample_count
                      << " ms, max " << Milliseconds(worst).count() << " ms\n";
        }
        CHECK(seen.size() == 3 * sample_count);
    }
    CHECK_FALSE(parse_puzzle_code("3-16-1-20"));
    CHECK_FALSE(parse_puzzle_code("2-25-1-20"));
    CHECK_FALSE(parse_puzzle_code("2-12-3-20"));
    CHECK_FALSE(parse_puzzle_code("2-12-1-18446744073709551616"));
    CHECK_FALSE(parse_puzzle_code("2-12-1-20x"));
    CHECK_FALSE(generate(static_cast<Format>(25), Difficulty::Hard, 1));
    std::stop_source source;
    source.request_stop();
    CHECK_FALSE(generate(Format::ExtraLarge, Difficulty::Hard, 2, source.get_token()));
}

TEST_CASE("large sessions support two-digit values and preserve candidate history and confirmations") {
    for (const Format format : {Format::Large, Format::ExtraLarge}) {
        const auto puzzle = generate(format, Difficulty::Easy, 42);
        REQUIRE(puzzle.has_value());
        const int size = side(format);
        const auto blanks = empty_cells(*puzzle);
        const auto high_digit = std::ranges::find_if(blanks, [&](int cell) { return puzzle->solution[cell] == size; });
        REQUIRE(high_digit != blanks.end());
        const int target = *high_digit;
        const int other = blanks.back() == target ? blanks.front() : blanks.back();
        Session session(*puzzle, preset(AssistPreset::High), AssistPreset::High);
        session.resume(1);
        CHECK_FALSE(session.apply({ActionKind::AddNote, target, size + 1}, 2).changed);
        CHECK_FALSE(session.apply({ActionKind::AddNote, size * size, size}, 2).changed);
        CHECK(session.apply({ActionKind::AddNote, target, size}, 2).changed);
        CHECK(session.apply({ActionKind::AddNote, target, 9}, 2).changed);
        CHECK(session.state().cells[target].notes == ((1U << size) | (1U << 9)));
        CHECK(session.apply({ActionKind::RemoveNote, target, size}, 2).changed);
        CHECK(session.state().cells[target].notes == (1U << 9));
        CHECK(session.apply({ActionKind::Undo}, 2).changed);
        CHECK(session.apply({ActionKind::Promote, target, size}, 3).changed);
        CHECK(session.state().cells[target].value == size);
        CHECK(session.apply({ActionKind::Undo}, 4).changed);
        const auto saved = session.snapshot(5);
        auto restored = Session::restore(saved);
        REQUIRE(restored);
        CHECK(restored->state() == saved);
        restored->resume(6);
        CHECK(restored->apply({ActionKind::Redo}, 7).changed);
        CHECK(restored->apply({ActionKind::Check, target}, 8).feedback == Feedback::CheckCorrect);
        CHECK(restored->state().cells[target] == Cell{static_cast<std::uint8_t>(size), 0, true});
        CHECK(restored->apply({ActionKind::Undo}, 9).feedback == Feedback::None);
        CHECK(restored->apply({ActionKind::Reveal, other}, 10).feedback == Feedback::Revealed);
        CHECK(Session::restore(restored->snapshot(10)).has_value());

        auto broken = saved;
        broken.puzzle.format = Format::Classic;
        CHECK_FALSE(Session::restore(std::move(broken)));
        broken = saved;
        broken.cells.pop_back();
        CHECK_FALSE(Session::restore(std::move(broken)));
        broken = saved;
        broken.cells[target].notes |= 1U << (size + 1);
        CHECK_FALSE(Session::restore(std::move(broken)));

        for (const int cell : blanks) {
            if (cell != target && cell != other) {
                CHECK(restored->apply({ActionKind::Enter, cell, puzzle->solution[cell]}, 11).changed);
            }
        }
        CHECK(restored->won());
    }
}

TEST_CASE("rectangular blocks reject a visible two-digit conflict outside the same row and column") {
    const auto puzzle = generate(Format::Large, Difficulty::Easy, 42);
    REQUIRE(puzzle);
    Session session(*puzzle, preset(AssistPreset::High), AssistPreset::High);
    session.resume(1);
    int target = -1;
    int blocker = -1;
    for (int given = 0; given < 144 && blocker < 0; ++given) {
        if (puzzle->givens[given] < 10) {
            continue;
        }
        for (const int blank : empty_cells(*puzzle)) {
            const bool same_block = given / 36 == blank / 36 && given % 12 / 4 == blank % 12 / 4;
            if (same_block && given / 12 != blank / 12 && given % 12 != blank % 12) {
                target = blank;
                blocker = given;
                break;
            }
        }
    }
    REQUIRE(blocker >= 0);
    const auto result = session.apply({ActionKind::Enter, target, puzzle->givens[blocker]}, 2);
    CHECK(result.feedback == Feedback::Blocked);
    CHECK(std::ranges::find(result.blockers, blocker) != result.blockers.end());
    CHECK(session.state().cells[target].value == 0);
    CHECK(session.state().history.empty());
}

TEST_CASE("givens and candidate state obey editable actions") {
    const auto& puzzle = fixture();
    const auto empty = empty_cells(puzzle);
    const int cell = empty.front();
    const int other = empty.back();
    Session game(puzzle, {}, AssistPreset::None);
    game.resume(0);
    const auto given = std::ranges::find_if(puzzle.givens, [](auto digit) { return digit != 0; });
    const int fixed = static_cast<int>(given - puzzle.givens.begin());
    CHECK_FALSE(game.apply({ActionKind::Erase, fixed}, 1).changed);
    CHECK_FALSE(game.apply({ActionKind::Enter, -1, 1}, 1).changed);
    CHECK_FALSE(game.apply({ActionKind::Enter, cell, 10}, 1).changed);
    CHECK(game.apply({ActionKind::AddNote, cell, 5}, 2).changed);
    CHECK(game.apply({ActionKind::AddNote, cell, 8}, 2).changed);
    CHECK(game.apply({ActionKind::AddNote, other, 5}, 2).changed);
    REQUIRE(game.apply({ActionKind::Promote, cell, 5}, 3).changed);
    CHECK(game.state().cells[cell] == Cell{5, (1U << 5) | (1U << 8), false});
    CHECK(game.state().cells[other].notes == (1U << 5));
    REQUIRE(game.apply({ActionKind::Undo}, 4).changed);
    CHECK(game.state().cells[cell] == Cell{0, (1U << 5) | (1U << 8), false});
    REQUIRE(game.apply({ActionKind::Redo}, 5).changed);
    REQUIRE(game.apply({ActionKind::Erase, cell}, 6).changed);
    CHECK(game.state().cells[cell] == Cell{0, (1U << 5) | (1U << 8), false});
    REQUIRE(game.apply({ActionKind::RemoveNote, cell, 5}, 7).changed);
    CHECK(game.state().cells[cell].notes == (1U << 8));
    REQUIRE(game.apply({ActionKind::ClearNotes, cell}, 8).changed);
    CHECK(game.state().cells[cell].notes == 0);
    REQUIRE(game.apply({ActionKind::Undo}, 9).changed);
    CHECK(game.state().cells[cell].notes == (1U << 8));
    REQUIRE(game.apply({ActionKind::AddNote, cell, 7}, 10).changed);
    CHECK_FALSE(game.can_redo());
}

TEST_CASE("visible blockers are exact and apply only to ordinary input") {
    const auto& puzzle = fixture();
    int target = -1;
    int blocker = -1;
    for (const int cell : empty_cells(puzzle)) {
        for (int peer = cell / 9 * 9; peer < cell / 9 * 9 + 9; ++peer) {
            if (puzzle.givens[peer] != 0) {
                target = cell;
                blocker = peer;
                break;
            }
        }
        if (target != -1) {
            break;
        }
    }
    REQUIRE(target != -1);
    const int digit = puzzle.givens[blocker];
    Session assisted(puzzle, preset(AssistPreset::Low), AssistPreset::Low);
    assisted.resume(0);
    CHECK(assisted.apply({ActionKind::AddNote, target, digit}, 1).changed);
    const auto refusal = assisted.apply({ActionKind::Promote, target, digit}, 2);
    CHECK(refusal.feedback == Feedback::Blocked);
    CHECK_FALSE(refusal.changed);
    CHECK(std::ranges::find(refusal.blockers, blocker) != refusal.blockers.end());
    for (int cell : refusal.blockers) {
        CHECK(assisted.state().cells[cell].value == digit);
        CHECK((cell / 9 == target / 9 || cell % 9 == target % 9 ||
               (cell / 27 == target / 27 && cell % 9 / 3 == target % 9 / 3)));
    }
    CHECK(assisted.state().cells[target].notes == (1U << digit));

    Session unassisted(puzzle, {}, AssistPreset::None);
    unassisted.resume(0);
    CHECK(unassisted.apply({ActionKind::Enter, target, digit}, 1).changed);
    CHECK(unassisted.state().cells[target].value == digit);
}

TEST_CASE("help spends separate limits and protects notes and history") {
    const auto& puzzle = fixture();
    const auto empty = empty_cells(puzzle);
    const int first = empty[0];
    const int second = empty[1];
    const int third = empty[2];
    const int correct = puzzle.solution[first];
    const int wrong = correct % 9 + 1;
    Session game(puzzle, {false, true, 2, 1}, AssistPreset::Custom);
    game.resume(0);
    CHECK_FALSE(game.apply({ActionKind::Check, first}, 1).changed);
    CHECK_FALSE(game.apply({ActionKind::Reveal, 81}, 1).changed);
    CHECK(game.state().checks_used == 0);
    CHECK(game.state().reveals_used == 0);
    REQUIRE(game.apply({ActionKind::AddNote, first, 7}, 2).changed);
    REQUIRE(game.apply({ActionKind::Enter, first, wrong}, 3).changed);
    const auto incorrect = game.apply({ActionKind::Check, first}, 4);
    CHECK(incorrect.feedback == Feedback::CheckWrong);
    CHECK(incorrect.changed);
    CHECK(game.state().cells[first] == Cell{static_cast<std::uint8_t>(wrong), 1U << 7, false});
    REQUIRE(game.apply({ActionKind::AddNote, second, 7}, 5).changed);
    REQUIRE(game.apply({ActionKind::Erase, first}, 6).changed);
    REQUIRE(game.apply({ActionKind::Enter, first, correct}, 6).changed);
    CHECK(game.apply({ActionKind::Check, first}, 7).feedback == Feedback::CheckCorrect);
    CHECK(game.state().cells[first] == Cell{static_cast<std::uint8_t>(correct), 0, true});
    CHECK(game.state().checks_used == 2);
    CHECK_FALSE(game.apply({ActionKind::Erase, first}, 8).changed);
    CHECK_FALSE(game.apply({ActionKind::Reveal, first}, 8).changed);
    CHECK(game.state().reveals_used == 0);
    REQUIRE(game.apply({ActionKind::Undo}, 9).changed);
    CHECK(game.state().cells[second].notes == 0);
    CHECK(game.state().cells[first].confirmed);
    CHECK(game.state().checks_used == 2);
    REQUIRE(game.apply({ActionKind::Redo}, 10).changed);
    CHECK(game.state().cells[second].notes == (1U << 7));
    CHECK(game.apply({ActionKind::Reveal, third}, 11).feedback == Feedback::Revealed);
    CHECK(game.state().reveals_used == 1);
    CHECK(game.state().cells[third] == Cell{puzzle.solution[third], 0, true});
    REQUIRE(game.apply({ActionKind::Enter, second, puzzle.solution[second]}, 12).changed);
    CHECK_FALSE(game.apply({ActionKind::Check, second}, 13).changed);
    CHECK_FALSE(game.apply({ActionKind::Reveal, second}, 13).changed);
    CHECK(game.state().cells[second].notes == (1U << 7));
    REQUIRE(game.apply({ActionKind::Undo}, 14).changed);
    auto restored = Session::restore(game.snapshot(14));
    REQUIRE(restored.has_value());
    CHECK(restored->state().cells[first].confirmed);
    CHECK(restored->state().cells[third].confirmed);
    CHECK(restored->state().checks_used == 2);
    CHECK(restored->state().reveals_used == 1);
    CHECK(restored->can_redo());
    restored->resume(15);
    REQUIRE(restored->apply({ActionKind::Redo}, 16).changed);
    CHECK(restored->state().cells[second].value == puzzle.solution[second]);
}

TEST_CASE("Value transfer previews and copies fixed values without changing their source") {
    const auto& puzzle = fixture();
    const auto blanks = empty_cells(puzzle);
    const int given = static_cast<int>(std::ranges::find_if(puzzle.givens,
        [](auto value) { return value != 0; }) - puzzle.givens.begin());
    REQUIRE(given < cell_count);
    const int confirmed = blanks[0];
    const int editable = blanks[1];
    const int target = blanks[2];
    Session game(puzzle, {false, true, 0, 1}, AssistPreset::Custom);
    game.resume(0);
    REQUIRE(game.apply({ActionKind::Reveal, confirmed}, 1).feedback == Feedback::Revealed);
    REQUIRE(game.apply({ActionKind::Enter, editable, 1}, 2).changed);
    REQUIRE(game.apply({ActionKind::AddNote, target, 9}, 3).changed);
    for (const int source : {given, confirmed, editable}) {
        CAPTURE(source);
        const auto source_before = game.state().cells[source];
        const auto target_before = game.state().cells[target];
        const auto history_before = game.state().cursor;
        Action transfer{ActionKind::TransferValue, target, source_before.value, source};
        if (source != editable) {
            CHECK_FALSE(game.can_transfer(transfer));
            CHECK(game.apply(transfer, 4).refusal->kind == RefusalKind::Fixed);
            auto swap = transfer;
            swap.cell = editable;
            CHECK(game.apply(swap, 4).refusal->kind == RefusalKind::Fixed);
            CHECK_FALSE(game.apply({ActionKind::EraseAt, source}, 4).changed);
        }
        transfer.copy = true;
        CHECK(game.can_transfer(transfer));
        REQUIRE(game.apply(transfer, 5).changed);
        CHECK(game.state().cursor == history_before + 1);
        CHECK_FALSE(game.state().history.back().second.has_value());
        CHECK(game.state().cells[source] == source_before);
        CHECK(game.state().cells[target] == Cell{source_before.value, target_before.notes, false});
        REQUIRE(game.apply({ActionKind::Undo}, 6).changed);
        CHECK(game.state().cells[target] == target_before);
        REQUIRE(game.apply({ActionKind::Redo}, 7).changed);
        CHECK(game.state().cells[target].value == source_before.value);
        REQUIRE(game.apply({ActionKind::Undo}, 8).changed);
    }
    const Action fixed_target{ActionKind::TransferValue, given, 1, editable, true};
    CHECK_FALSE(game.can_transfer(fixed_target));
    CHECK(game.apply(fixed_target, 9).refusal->kind == RefusalKind::Fixed);
    const Action confirmed_target{ActionKind::TransferValue, confirmed, 1, editable, true};
    CHECK_FALSE(game.can_transfer(confirmed_target));
    CHECK(game.apply(confirmed_target, 9).refusal->kind == RefusalKind::Fixed);
    const int occupied_source = puzzle.givens[given] != 1 ? given : confirmed;
    REQUIRE(game.apply({ActionKind::Enter, target, game.state().cells[occupied_source].value % 9 + 1}, 9).changed);
    const Action occupied{ActionKind::TransferValue, target, game.state().cells[occupied_source].value, occupied_source, true};
    CHECK_FALSE(game.can_transfer(occupied));
    CHECK(game.apply(occupied, 10).refusal->kind == RefusalKind::Occupied);
}

TEST_CASE("Copying a given uses the same conflict rules as direct entry") {
    const auto& puzzle = fixture();
    const int target = empty_cells(puzzle).front();
    const auto row = target / 9;
    int source = row * 9;
    while (source < (row + 1) * 9 && !puzzle.givens[source]) {
        ++source;
    }
    REQUIRE(source < (row + 1) * 9);
    const Action copy{ActionKind::TransferValue, target, puzzle.givens[source], source, true};
    Session game(puzzle, {true, true, 0, 0}, AssistPreset::Custom);
    game.resume(0);
    CHECK_FALSE(game.can_transfer(copy));
    const auto copied = game.apply(copy, 1);
    const auto direct = game.apply({ActionKind::Enter, target, copy.digit}, 1);
    REQUIRE(copied.refusal.has_value());
    REQUIRE(direct.refusal.has_value());
    CHECK(copied.refusal->kind == RefusalKind::Row);
    CHECK(copied.refusal->kind == direct.refusal->kind);
    CHECK(copied.blockers == direct.blockers);
    CHECK(game.state().history.empty());
}

TEST_CASE("pause controls the active clock and snapshot preserves redo") {
    const auto& puzzle = fixture();
    const int cell = empty_cells(puzzle).front();
    Session game(puzzle, {}, AssistPreset::None);
    CHECK(game.paused());
    CHECK_FALSE(game.apply({ActionKind::Enter, cell, 1}, 1).changed);
    game.resume(100);
    game.resume(200);
    game.pause(1100);
    game.pause(5000);
    CHECK(game.elapsed_ms(7000) == 1000);
    game.resume(7000);
    REQUIRE(game.apply({ActionKind::AddNote, cell, 2}, 7100).changed);
    REQUIRE(game.apply({ActionKind::Enter, cell, 1}, 7200).changed);
    REQUIRE(game.apply({ActionKind::Undo}, 7300).changed);
    const auto saved = game.snapshot(7400);
    auto restored = Session::restore(saved);
    REQUIRE(restored.has_value());
    CHECK(restored->paused());
    CHECK(restored->can_redo());
    CHECK(restored->snapshot(10000) == saved);
    auto earlier_balance = saved;
    earlier_balance.preset = AssistPreset::Low;
    earlier_balance.assist = {true, true, 7, 2};
    const auto rebalanced = Session::restore(earlier_balance);
    REQUIRE(rebalanced.has_value());
    CHECK(rebalanced->snapshot(10000) == earlier_balance);
    restored->resume(10000);
    CHECK(restored->apply({ActionKind::Redo}, 10001).changed);
    CHECK(restored->state().cells[cell] == Cell{1, 1U << 2, false});
    CHECK(restored->elapsed_ms(10001) == 1401);

    auto bad = saved;
    bad.cursor = bad.history.size() + 1;
    CHECK_FALSE(Session::restore(bad).has_value());
    bad = saved;
    bad.cells[cell].notes = 1U << 12;
    CHECK_FALSE(Session::restore(bad).has_value());
    bad = saved;
    bad.history.front().before.value = 9;
    CHECK_FALSE(Session::restore(bad).has_value());
    bad = saved;
    bad.checks_used = 1;
    CHECK_FALSE(Session::restore(bad).has_value());
}

TEST_CASE("an incorrect full grid remains editable and completion stops time") {
    const auto& puzzle = fixture();
    const auto empty = empty_cells(puzzle);
    const int incorrect_cell = empty.back();
    Session game(puzzle, {}, AssistPreset::None);
    game.resume(1000);
    for (const int cell : empty) {
        const int digit = cell == incorrect_cell ? puzzle.solution[cell] % 9 + 1 : puzzle.solution[cell];
        const auto result = game.apply({ActionKind::Enter, cell, digit}, 1200);
        CHECK(result.feedback == (cell == incorrect_cell ? Feedback::IncorrectFull : Feedback::Changed));
        CHECK(result.blockers.empty());
        CHECK(result.incorrect_full == (cell == incorrect_cell));
    }
    CHECK_FALSE(game.won());
    REQUIRE(game.apply({ActionKind::Erase, incorrect_cell}, 1340).changed);
    CHECK(game.apply({ActionKind::Enter, incorrect_cell, puzzle.solution[incorrect_cell]}, 1350).feedback ==
          Feedback::Won);
    CHECK(game.won());
    CHECK(game.paused());
    game.resume(2000);
    CHECK(game.elapsed_ms(2100) == 350);
    CHECK_FALSE(game.apply({ActionKind::Undo}, 2100).changed);
    CHECK_FALSE(Session::restore(game.snapshot(2100)).has_value());
}

TEST_CASE("reveal can fill an incorrect grid without losing either feedback outcome") {
    const auto& puzzle = fixture();
    const auto empty = empty_cells(puzzle);
    Session game(puzzle, {false, false, 0, 1}, AssistPreset::Custom);
    game.resume(0);
    for (const int cell : empty) {
        if (cell == empty.back()) {
            break;
        }
        const int digit = cell == empty.front() ? puzzle.solution[cell] % 9 + 1 : puzzle.solution[cell];
        CHECK(game.apply({ActionKind::Enter, cell, digit}, 1).changed);
    }
    const auto result = game.apply({ActionKind::Reveal, empty.back()}, 2);
    CHECK(result.feedback == Feedback::Revealed);
    CHECK(result.incorrect_full);
    CHECK_FALSE(game.won());
    CHECK(game.state().cells[empty.back()].confirmed);
    CHECK(game.state().reveals_used == 1);
}

using campaign::Preset;
using campaign::Progress;
using campaign::Record;

Record campaign_result(std::string id, std::string mission, Preset preset, std::int64_t elapsed_ms = 0,
                       int checks = 0, int reveals = 0) {
    const auto* definition = campaign::find_mission(mission);
    REQUIRE(definition != nullptr);
    const auto setup = campaign::setup(definition->tier, preset);
    return {std::move(id), std::move(mission), preset, setup.difficulty, setup.assist, checks, reveals,
            elapsed_ms, 1234, campaign::score(preset, setup.difficulty, checks, reveals, elapsed_ms),
            campaign::score_version, 9, generator_version};
}

TEST_CASE("campaign content has 78 stable missions and rejects unsatisfiable dependencies") {
    const auto& catalog = campaign::chapters();
    REQUIRE(catalog.size() == 4);
    CHECK(campaign::valid_catalog(catalog));
    CHECK(campaign::find_mission("classic-01") == &catalog[0].groups[0].missions[0]);
    CHECK(campaign::find_mission("space-24") == &catalog[3].groups.back().missions.back());
    CHECK(campaign::find_mission("space-25") == nullptr);
    CHECK(campaign::chapter_for("neon-03") == &catalog[2]);
    CHECK(campaign::group_for("blueprint-06") == &catalog[1].groups[1]);
    const std::array expected_maxima{15000, 18000, 21000, 24000};
    for (std::size_t i = 0; i < catalog.size(); ++i) {
        CHECK(campaign::chapter_maximum(catalog[i]) == expected_maxima[i]);
    }

    auto modified = catalog;
    std::swap(modified.front().groups.front().missions[0], modified.front().groups.front().missions[1]);
    CHECK(campaign::valid_catalog(modified));
    modified.front().groups.front().missions[0].gate = {{"classic-01"}, 1};
    CHECK(campaign::valid_catalog(modified));
    modified.front().groups.front().missions[1].gate = {{"classic-02"}, 1};
    CHECK_FALSE(campaign::valid_catalog(modified));

    modified = catalog;
    modified.front().groups.front().gate = {{"blueprint-01"}, 1};
    CHECK_FALSE(campaign::valid_catalog(modified));
    modified = catalog;
    modified[1].required_percent = 101;
    CHECK_FALSE(campaign::valid_catalog(modified));
    modified = catalog;
    modified.front().groups[1].gate.required = 5;
    CHECK_FALSE(campaign::valid_catalog(modified));
    modified.front().groups[1].gate = {{"classic-01", "classic-01"}, 2};
    CHECK_FALSE(campaign::valid_catalog(modified));
    modified.front().groups[1].gate = {{"ghost-01"}, 1};
    CHECK_FALSE(campaign::valid_catalog(modified));
}

TEST_CASE("campaign gates open multiple missions and compare prior chapter against exact threshold") {
    const auto& catalog = campaign::chapters();
    CHECK(Progress().unlocked(catalog[0]));
    CHECK_FALSE(Progress().unlocked(catalog[1]));
    CHECK(Progress().unlocked("classic-01"));
    CHECK(Progress().unlocked("classic-04"));
    CHECK_FALSE(Progress().unlocked("classic-05"));
    std::vector attempts{campaign_result("1", "classic-01", Preset::Hard)};
    CHECK_FALSE(Progress(attempts).unlocked("classic-05"));
    attempts.push_back(campaign_result("2", "classic-03", Preset::Hard));
    CHECK(Progress(attempts).unlocked("classic-05"));
    CHECK(Progress(attempts).unlocked("classic-08"));
    CHECK_FALSE(Progress(attempts).unlocked("classic-09"));
    CHECK(Progress(attempts).unlocked("classic-01"));

    // Десять миссий по 930, одна миссия с результатом вблизи 750.
    REQUIRE(campaign::required_points(catalog[1], catalog[0]) == 10050);
    for (const auto id : {"classic-02", "classic-04", "classic-05", "classic-06", "classic-07", "classic-08",
                          "classic-09", "classic-10"}) {
        attempts.push_back(campaign_result(id, id, Preset::Hard));
    }
    REQUIRE(Progress(attempts).total("classic") == 9300);
    attempts.push_back(campaign_result("near", "classic-11", Preset::Easy, 626000, 1));
    REQUIRE(Progress(attempts).total("classic") == 10049);
    CHECK_FALSE(Progress(attempts).unlocked(catalog[1]));
    attempts.back() = campaign_result("threshold", "classic-11", Preset::Easy, 618000, 1);
    REQUIRE(Progress(attempts).total("classic") == 10050);
    CHECK(Progress(attempts).unlocked(catalog[1]));
    CHECK(Progress(attempts).unlocked("blueprint-01"));
    CHECK_FALSE(Progress(attempts).unlocked("blueprint-05"));
}

TEST_CASE("all chapters are reachable without completing all missions or using a higher preset") {
    std::vector<Record> attempts;
    for (const auto& chapter : campaign::chapters()) {
        REQUIRE(Progress(attempts).unlocked(chapter));
        CHECK(Progress(attempts).theme_unlocked(chapter.theme) == (chapter.theme == campaign::Theme::Classic));
        for (const auto& group : chapter.groups) {
            for (const auto& mission : group.missions) {
                REQUIRE(Progress(attempts).unlocked(mission.id));
                if (&mission != &chapter.groups.back().missions.back()) {
                    attempts.push_back(campaign_result(mission.id, mission.id, Preset::Easy));
                }
            }
        }
        CHECK(Progress(attempts).theme_unlocked(chapter.theme));
        CHECK(Progress(attempts).total(chapter.id) < campaign::chapter_maximum(chapter));
    }
    CHECK(attempts.size() == 74);
}

TEST_CASE("campaign preset recipes and integer score are deterministic at their bounds") {
    using campaign::Tier;
    const std::array expected_difficulties{
        std::array{Difficulty::Easy, Difficulty::Easy, Difficulty::Medium, Difficulty::Medium},
        std::array{Difficulty::Easy, Difficulty::Medium, Difficulty::Medium, Difficulty::Hard},
        std::array{Difficulty::Medium, Difficulty::Medium, Difficulty::Hard, Difficulty::Hard},
    };
    const std::array expected_assistance{AssistPreset::High, AssistPreset::Medium, AssistPreset::Low, AssistPreset::None};
    const std::array expected_points{760, 850, 930, 1000};
    for (std::size_t phase = 0; phase < expected_difficulties.size(); ++phase) {
        for (std::size_t index = 0; index < campaign::presets.size(); ++index) {
            const auto preset = campaign::presets[index];
            const auto settings = campaign::setup(static_cast<Tier>(phase), preset);
            CHECK(settings.difficulty == expected_difficulties[phase][index]);
            CHECK(settings.assistance == expected_assistance[index]);
            CHECK(settings.assist == gridelium::preset(settings.assistance));
            CHECK(campaign::preset_maximum(preset) == expected_points[index]);
            CHECK(campaign::score(preset, settings.difficulty, 0, 0, 0) == expected_points[index]);
        }
    }
    CHECK(campaign::score(Preset::Easy, Difficulty::Easy, 0, 0, 600000) == 760);
    CHECK(campaign::score(Preset::Easy, Difficulty::Easy, 0, 0, 600001) == 759);
    CHECK(campaign::score(Preset::Easy, Difficulty::Easy, 1, 1, 1200000) == 685);
    CHECK(campaign::score(Preset::Medium, Difficulty::Medium, 0, 0, 1800000) == 807);
    CHECK(campaign::score(Preset::Expert, Difficulty::Hard, 0, 0, 3000000) == 950);
    CHECK(campaign::score(Preset::Expert, Difficulty::Hard, 0, 0, std::numeric_limits<std::int64_t>::max()) == 900);
    CHECK(campaign::score(Preset::Hard, Difficulty::Hard, std::numeric_limits<int>::max(),
                          std::numeric_limits<int>::max(), std::numeric_limits<std::int64_t>::max()) == 711);
    CHECK(campaign::score(Preset::Easy, Difficulty::Easy, 0, 0, -1) == 0);
    CHECK(campaign::score(Preset::Easy, Difficulty::Easy, -1, 0, 600000) == 0);
}

TEST_CASE("campaign records improve per mission without farming and keep independent preset achievements") {
    std::vector attempts{campaign_result("easy", "classic-01", Preset::Easy),
                         campaign_result("hard", "classic-01", Preset::Hard),
                         campaign_result("expert", "classic-01", Preset::Expert, std::numeric_limits<std::int64_t>::max()),
                         campaign_result("slower", "classic-01", Preset::Hard, 3000000),
                         campaign_result("another", "classic-02", Preset::Medium)};
    CHECK(std::ranges::all_of(attempts, campaign::valid_record));
    const Progress progress(attempts);
    REQUIRE(progress.best("classic-01"));
    CHECK(progress.best("classic-01")->attempt_id == "hard");
    CHECK(progress.highest("classic-01") == Preset::Expert);
    REQUIRE(progress.best("classic-01", Preset::Easy));
    CHECK(progress.best("classic-01", Preset::Easy)->points == 760);
    CHECK_FALSE(progress.best("classic-01", Preset::Medium));
    CHECK(progress.total() == 1780);
    attempts.push_back(attempts.front());
    CHECK(Progress(attempts).total() == 1780);
    auto corrupt = attempts.front();
    ++corrupt.points;
    CHECK_FALSE(campaign::valid_record(corrupt));

    const auto slow = campaign_result("slow", "classic-01", Preset::Easy, 1000, 4);
    const auto fast = campaign_result("fast", "classic-01", Preset::Easy, 900, 0, 1);
    const auto fewer_reveals = campaign_result("fewer-reveals", "classic-01", Preset::Easy, 900, 4);
    CHECK(slow.points == fast.points);
    CHECK(campaign::better_record(fast, slow));
    CHECK(campaign::better_record(fewer_reveals, fast));
    const auto fewer_checks = campaign_result("fewer-checks", "classic-01", Preset::Easy, 900, 15);
    const auto more_checks = campaign_result("more-checks", "classic-01", Preset::Easy, 900, 20);
    CHECK(fewer_checks.points == more_checks.points);
    CHECK(campaign::better_record(fewer_checks, more_checks));
    const auto exact_tie = campaign_result("aaa-exact-tie", "classic-01", Preset::Easy, 900, 15);
    const std::vector exact_history{fewer_checks, exact_tie};
    const Progress exact_progress(exact_history);
    CHECK_FALSE(campaign::better_record(exact_tie, fewer_checks));
    CHECK(exact_progress.best("classic-01", Preset::Easy)->attempt_id == "fewer-checks");
}

TEST_CASE("local rankings use best mission records and competition positions for equal points") {
    const std::vector first{campaign_result("a", "classic-01", Preset::Hard, 1000),
                            campaign_result("b", "classic-01", Preset::Easy),
                            campaign_result("c", "classic-02", Preset::Easy)};
    const std::vector second{campaign_result("d", "classic-01", Preset::Hard)};
    const std::vector third{campaign_result("e", "classic-01", Preset::Medium)};
    const campaign::RatingScope mission{"classic", "classic-01", {}};
    std::vector<campaign::RatingRow> rows{
        campaign::rating_row("1", "Amy", Progress(first), mission).value(),
        campaign::rating_row("2", "Sam", Progress(second), mission).value(),
        campaign::rating_row("3", "Ben", Progress(third), mission).value(),
    };
    campaign::rank(rows);
    CHECK(rows[0].name == "Amy");
    CHECK(rows[0].place == 1);
    CHECK(rows[1].place == 1);
    CHECK(rows[2].place == 3);
    CHECK_FALSE(campaign::rating_row("4", "Missing", Progress(), mission));
    CHECK_FALSE(campaign::rating_row("2", "Sam", Progress(second), {"classic", "classic-01", Preset::Easy}));
    CHECK(campaign::rating_row("1", "Amy", Progress(first), {"classic", "classic-01", Preset::Easy})->points == 760);
    const auto total = campaign::rating_row("1", "Amy", Progress(first), {});
    REQUIRE(total);
    CHECK(total->points == 1690);
    CHECK(total->missions == 2);
}

} // namespace
