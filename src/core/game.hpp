#pragma once

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace gridelium {

inline constexpr int cell_count = 81;
inline constexpr int generator_version = 1;
inline constexpr int killer_generator_version = 1;
inline constexpr int thermo_generator_version = 1;
inline constexpr int max_side = 16;
using Grid = std::vector<std::uint8_t>;

enum class Format { Classic = 9, Large = 12, ExtraLarge = 16 };

constexpr bool valid_format(Format format) {
    return format == Format::Classic || format == Format::Large || format == Format::ExtraLarge;
}

constexpr int side(Format format) { return static_cast<int>(format); }
constexpr int cells(Format format) { return side(format) * side(format); }
constexpr int block_rows(Format format) { return format == Format::ExtraLarge ? 4 : 3; }
constexpr int block_columns(Format format) { return format == Format::Classic ? 3 : 4; }
constexpr int generation_for(Format format) { return format == Format::Classic ? generator_version : 2; }

enum class Difficulty { Easy, Medium, Hard };
enum class PuzzleType { Classic, Killer, Thermo };

constexpr bool supports_format(PuzzleType type, Format format) {
    return valid_format(format) && (type == PuzzleType::Classic || type == PuzzleType::Thermo ||
        (type == PuzzleType::Killer && format == Format::Classic));
}

constexpr int generation_for(PuzzleType type, Format format) {
    switch (type) {
    case PuzzleType::Killer: return killer_generator_version;
    case PuzzleType::Thermo: return thermo_generator_version;
    default: return generation_for(format);
    }
}

using Thermometer = std::vector<int>;

struct Cage {
    int sum = 0;
    std::vector<int> cells;
    bool operator==(const Cage&) const = default;
};

struct Puzzle {
    Grid givens = Grid(cell_count);
    Grid solution = Grid(cell_count);
    Difficulty difficulty = Difficulty::Easy;
    std::uint64_t seed = 0;
    Format format = Format::Classic;
    int generation = generator_version;
    PuzzleType type = PuzzleType::Classic;
    std::vector<Cage> cages;
    std::vector<Thermometer> thermometers;

    bool operator==(const Puzzle&) const = default;
};

struct PuzzleCode {
    Format format;
    Difficulty difficulty;
    std::uint64_t seed;
    PuzzleType type = PuzzleType::Classic;
};

[[nodiscard]] std::string puzzle_code(const Puzzle& puzzle);
[[nodiscard]] std::optional<PuzzleCode> parse_puzzle_code(std::string_view code);
[[nodiscard]] bool valid_solution(const Grid& grid);
[[nodiscard]] bool valid_puzzle(const Puzzle& puzzle, bool verify_uniqueness = true);
[[nodiscard]] int count_solutions(Grid grid, int limit = 2);
[[nodiscard]] std::optional<Difficulty> classify(Grid grid);
[[nodiscard]] std::optional<Difficulty> classify(const Puzzle& puzzle);
[[nodiscard]] std::optional<Puzzle> generate(Difficulty difficulty, std::uint64_t seed,
                                             std::stop_token stop = {});
[[nodiscard]] std::optional<Puzzle> generate(Format format, Difficulty difficulty, std::uint64_t seed,
                                             std::stop_token stop = {});
[[nodiscard]] std::optional<Puzzle> generate(PuzzleType type, Format format, Difficulty difficulty,
                                             std::uint64_t seed, std::stop_token stop = {});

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
    std::uint32_t notes = 0;
    bool confirmed = false;

    bool operator==(const Cell&) const = default;
};

struct CellEdit {
    int cell = 0;
    Cell before{};
    Cell after{};

    bool operator==(const CellEdit&) const = default;
};

struct Edit : CellEdit {
    std::optional<CellEdit> second;

    bool operator==(const Edit&) const = default;
};

struct SessionSnapshot {
    Puzzle puzzle{};
    Assist assist{};
    AssistPreset preset = AssistPreset::None;
    std::vector<Cell> cells = std::vector<Cell>(cell_count);
    std::vector<Edit> history;
    std::size_t cursor = 0;
    std::size_t fixed_history = 0;
    int checks_used = 0;
    int reveals_used = 0;
    std::int64_t elapsed_ms = 0;

    bool operator==(const SessionSnapshot&) const = default;
};

enum class ActionKind { Enter, AddNote, RemoveNote, ClearNotes, Erase, Promote, Check, Reveal, Undo, Redo, ToggleNote, EraseAt, TransferValue, TransferNote };

struct Action {
    ActionKind kind;
    int cell = -1;
    int digit = 0;
    int source = -1;
    bool copy = false;
};

enum class Feedback { None, Changed, Blocked, CheckCorrect, CheckWrong, Revealed, IncorrectFull, Won, Occupied };

enum class RefusalKind { Row, Column, Block, ThermoOrder, ThermoLow, ThermoHigh, ThermoSpace,
    CageRepeat, CageSum, Fixed, Occupied };

struct Refusal {
    RefusalKind kind;
    int digit;
    int constraint = -1;
};

struct ActionResult {
    Feedback feedback = Feedback::None;
    bool changed = false;
    std::vector<int> blockers;
    bool incorrect_full = false;
    std::optional<Refusal> refusal{};
    std::vector<int> refused_cells{};
};

class Session {
public:
    // Для новой игры нужна проверенная головоломка. Внешние данные проходят через restore().
    Session(Puzzle puzzle, Assist assist, AssistPreset choice);
    // Проверенная сессия позволяет повторно использовать проверку только для той же задачи.
    [[nodiscard]] static std::optional<Session> restore(SessionSnapshot snapshot, const Session* verified = nullptr);
    ActionResult apply(Action action, std::int64_t now_ms);
    [[nodiscard]] bool can_transfer(Action action) const;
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
    void collect_conflicts(int cell, const Edit& edit, ActionResult& result) const;
    [[nodiscard]] std::expected<Edit, ActionResult> plan_transfer(Action action) const;
    [[nodiscard]] ActionResult edit_conflicts(const Edit& edit) const;
    ActionResult transfer(Action action, std::int64_t now_ms);
    ActionResult commit(Edit edit, std::int64_t now_ms);
    void freeze_linked_history(int cell);
    [[nodiscard]] std::optional<std::size_t> history_target(bool redo) const;
    ActionResult move_history(bool redo, std::int64_t now_ms);
    void check_completion(ActionResult& result, std::int64_t now_ms);

    SessionSnapshot state_;
    std::optional<std::int64_t> resumed_at_ms_;
    bool won_ = false;
};

} // namespace gridelium
