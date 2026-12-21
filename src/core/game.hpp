#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stop_token>
#include <vector>

namespace gridelium {

inline constexpr int cell_count = 81;
inline constexpr int generator_version = 1;
using Grid = std::array<std::uint8_t, cell_count>;

enum class Difficulty { Easy, Medium, Hard };

struct Puzzle {
    Grid givens{};
    Grid solution{};
    Difficulty difficulty = Difficulty::Easy;
    std::uint64_t seed = 0;

    bool operator==(const Puzzle&) const = default;
};

[[nodiscard]] bool valid_solution(const Grid& grid);
[[nodiscard]] int count_solutions(Grid grid, int limit = 2);
[[nodiscard]] std::optional<Difficulty> classify(Grid grid);
[[nodiscard]] std::optional<Puzzle> generate(Difficulty difficulty, std::uint64_t seed,
                                             std::stop_token stop = {});

struct Assist {
    bool block_conflicts = false;
    bool highlight = false;
    int checks = 0;
    int reveals = 0;

    bool operator==(const Assist&) const = default;
};

enum class AssistPreset { None, Low, Medium, High, Custom };

[[nodiscard]] Assist preset(AssistPreset choice);

struct Cell {
    std::uint8_t value = 0;
    std::uint16_t notes = 0;
    bool confirmed = false;

    bool operator==(const Cell&) const = default;
};

struct Edit {
    int cell = 0;
    Cell before{};
    Cell after{};

    bool operator==(const Edit&) const = default;
};

struct SessionSnapshot {
    Puzzle puzzle{};
    Assist assist{};
    AssistPreset preset = AssistPreset::None;
    std::array<Cell, cell_count> cells{};
    std::vector<Edit> history;
    std::size_t cursor = 0;
    int checks_used = 0;
    int reveals_used = 0;
    std::int64_t elapsed_ms = 0;

    bool operator==(const SessionSnapshot&) const = default;
};

enum class ActionKind { Enter, AddNote, RemoveNote, ClearNotes, Erase, Promote, Check, Reveal, Undo, Redo };

struct Action {
    ActionKind kind;
    int cell = -1;
    int digit = 0;
};

enum class Feedback { None, Changed, Blocked, CheckCorrect, CheckWrong, Revealed, IncorrectFull, Won };

struct ActionResult {
    Feedback feedback = Feedback::None;
    bool changed = false;
    std::vector<int> blockers;
    bool incorrect_full = false;
};

class Session {
public:
    // Для новой игры нужна проверенная головоломка. Внешние данные проходят через restore().
    Session(Puzzle puzzle, Assist assist, AssistPreset choice);
    [[nodiscard]] static std::optional<Session> restore(SessionSnapshot snapshot);
    ActionResult apply(Action action, std::int64_t now_ms);
    void pause(std::int64_t now_ms);
    void resume(std::int64_t now_ms);
    [[nodiscard]] bool paused() const;
    [[nodiscard]] bool won() const;
    [[nodiscard]] bool can_undo() const;
    [[nodiscard]] bool can_redo() const;
    [[nodiscard]] std::int64_t elapsed_ms(std::int64_t now_ms) const;
    [[nodiscard]] const SessionSnapshot& state() const;
    [[nodiscard]] SessionSnapshot snapshot(std::int64_t now_ms) const;

private:
    [[nodiscard]] bool editable(int cell) const;
    [[nodiscard]] std::optional<std::size_t> history_target(bool redo) const;
    ActionResult move_history(bool redo, std::int64_t now_ms);
    void check_completion(ActionResult& result, std::int64_t now_ms);

    SessionSnapshot state_;
    std::optional<std::int64_t> resumed_at_ms_;
    bool won_ = false;
};

} // namespace gridelium
