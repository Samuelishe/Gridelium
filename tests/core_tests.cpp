#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "core/game.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <iostream>
#include <set>
#include <stop_token>
#include <vector>

namespace {

using namespace gridelium;

const Puzzle& fixture() {
    static const auto puzzle = generate(Difficulty::Easy, 9);
    REQUIRE(puzzle.has_value());
    return *puzzle;
}

std::vector<int> empty_cells(const Puzzle& puzzle) {
    std::vector<int> result;
    for (int cell = 0; cell < cell_count; ++cell) {
        if (puzzle.givens[cell] == 0) {
            result.push_back(cell);
        }
    }
    return result;
}

bool allowed(const Grid& grid, int cell, int digit) {
    const int row = cell / 9;
    const int column = cell % 9;
    const int block_start = (row / 3 * 3) * 9 + column / 3 * 3;
    for (int offset = 0; offset < 9; ++offset) {
        if (grid[row * 9 + offset] == digit || grid[offset * 9 + column] == digit ||
            grid[block_start + offset / 3 * 9 + offset % 3] == digit) {
            return false;
        }
    }
    return true;
}

int solve_oracle(Grid& grid, int limit, Grid& solution) {
    // Независимая проверка сканирует поле, не использует маски, топологию или поиск генератора.
    int best = -1;
    int best_count = 10;
    std::array<int, 9> best_digits{};
    for (int cell = cell_count - 1; cell >= 0; --cell) {
        if (grid[cell] != 0) {
            continue;
        }
        std::array<int, 9> digits{};
        int count = 0;
        for (int digit = 9; digit >= 1; --digit) {
            if (allowed(grid, cell, digit)) {
                digits[count++] = digit;
            }
        }
        if (count == 0) {
            return 0;
        }
        if (count < best_count) {
            best = cell;
            best_count = count;
            best_digits = digits;
        }
    }
    if (best < 0) {
        solution = grid;
        return 1;
    }
    int found = 0;
    for (int choice = 0; choice < best_count && found < limit; ++choice) {
        grid[best] = static_cast<std::uint8_t>(best_digits[choice]);
        found += solve_oracle(grid, limit - found, solution);
        grid[best] = 0;
    }
    return found;
}

bool solve_singles(Grid grid, bool hidden) {
    bool changed;
    do {
        changed = false;
        for (int cell = 0; cell < cell_count; ++cell) {
            if (grid[cell] != 0) {
                continue;
            }
            int count = 0;
            int sole_digit = 0;
            for (int digit = 1; digit <= 9; ++digit) {
                if (!allowed(grid, cell, digit)) {
                    continue;
                }
                sole_digit = digit;
                ++count;
                if (hidden) {
                    int row_candidates = 0;
                    int column_candidates = 0;
                    int box_candidates = 0;
                    for (int position = 0; position < cell_count; ++position) {
                        if (grid[position] != 0 || !allowed(grid, position, digit)) {
                            continue;
                        }
                        row_candidates += position / 9 == cell / 9;
                        column_candidates += position % 9 == cell % 9;
                        box_candidates += position / 27 == cell / 27 &&
                                          position % 9 / 3 == cell % 9 / 3;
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
    CHECK(count_solutions({}, 3) == 3);
    CHECK(count_solutions({}, 0) == 0);
    CHECK_FALSE(classify({}).has_value());
}

TEST_CASE("generation is bounded, diverse, reproducible and classified") {
    constexpr int sample_count = 128;
    std::set<Grid> seen;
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
            CHECK(seen.insert(puzzle->givens).second);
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

} // namespace
