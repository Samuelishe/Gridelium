#include "game.hpp"

#include "topology.hpp"

#include <algorithm>
#include <limits>
#include <utility>

namespace gridelium {
namespace {

bool valid_digit(int digit) {
    return digit >= 1 && digit <= 9;
}

bool valid_cell(int cell) {
    return cell >= 0 && cell < cell_count;
}

bool valid_puzzle(const Puzzle& puzzle) {
    if (puzzle.difficulty != Difficulty::Easy && puzzle.difficulty != Difficulty::Medium &&
        puzzle.difficulty != Difficulty::Hard) {
        return false;
    }
    if (!valid_solution(puzzle.solution)) {
        return false;
    }
    for (int cell = 0; cell < cell_count; ++cell) {
        if (puzzle.givens[cell] != 0 && puzzle.givens[cell] != puzzle.solution[cell]) {
            return false;
        }
    }
    return count_solutions(puzzle.givens) == 1;
}

bool valid_count(int limit, int used) {
    return limit >= -1 && used >= 0 && (limit < 0 || used <= limit);
}

bool remaining(int limit, int used) {
    return used < std::numeric_limits<int>::max() && (limit == -1 || used < limit);
}

bool ordinary_cell(Cell cell) {
    return !cell.confirmed && cell.value <= 9 && (cell.notes & ~topology::all_digits) == 0;
}

bool history_matches(const SessionSnapshot& snapshot) {
    if (snapshot.cursor > snapshot.history.size()) {
        return false;
    }
    std::array<Cell, cell_count> reconstructed{};
    const auto matches_cursor = [&] {
        for (int cell = 0; cell < cell_count; ++cell) {
            if (snapshot.puzzle.givens[cell] == 0 && !snapshot.cells[cell].confirmed &&
                snapshot.cells[cell] != reconstructed[cell]) {
                return false;
            }
        }
        return true;
    };

    for (std::size_t index = 0; index < snapshot.history.size(); ++index) {
        if (index == snapshot.cursor && !matches_cursor()) {
            return false;
        }
        const Edit& edit = snapshot.history[index];
        if (!valid_cell(edit.cell) || snapshot.puzzle.givens[edit.cell] != 0 ||
            !ordinary_cell(edit.before) || !ordinary_cell(edit.after) || edit.before == edit.after ||
            edit.before != reconstructed[edit.cell]) {
            return false;
        }
        reconstructed[edit.cell] = edit.after;
    }
    return snapshot.cursor != snapshot.history.size() || matches_cursor();
}

bool valid_snapshot(const SessionSnapshot& snapshot) {
    if (snapshot.elapsed_ms < 0 || !valid_count(snapshot.assist.checks, snapshot.checks_used) ||
        !valid_count(snapshot.assist.reveals, snapshot.reveals_used) || !valid_puzzle(snapshot.puzzle)) {
        return false;
    }
    switch (snapshot.preset) {
    case AssistPreset::None:
    case AssistPreset::Low:
    case AssistPreset::Medium:
    case AssistPreset::High:
    case AssistPreset::Custom:
        break;
    default:
        return false;
    }

    bool solved = true;
    int confirmations = 0;
    for (int cell = 0; cell < cell_count; ++cell) {
        const Cell value = snapshot.cells[cell];
        const auto given = snapshot.puzzle.givens[cell];
        const auto solution = snapshot.puzzle.solution[cell];
        if (given != 0) {
            if (value != Cell{given, 0, false}) {
                return false;
            }
        } else if (value.confirmed) {
            if (value.value != solution || value.notes != 0) {
                return false;
            }
            ++confirmations;
        } else if (!ordinary_cell(value)) {
            return false;
        }
        solved = solved && value.value == solution;
    }
    const auto uses = static_cast<std::int64_t>(snapshot.checks_used) + snapshot.reveals_used;
    return !solved && confirmations >= snapshot.reveals_used && confirmations <= uses && history_matches(snapshot);
}

} // namespace

Assist preset(AssistPreset choice) {
    switch (choice) {
    case AssistPreset::Low:
        return {true, true, 3, 1};
    case AssistPreset::Medium:
        return {true, true, 5, 2};
    case AssistPreset::High:
        return {true, true, -1, -1};
    default:
        return {};
    }
}

Session::Session(Puzzle puzzle, Assist assist, AssistPreset choice) {
    state_.puzzle = std::move(puzzle);
    state_.assist = assist;
    state_.preset = choice;
    for (int cell = 0; cell < cell_count; ++cell) {
        state_.cells[cell].value = state_.puzzle.givens[cell];
    }
}

std::optional<Session> Session::restore(SessionSnapshot snapshot) {
    if (!valid_snapshot(snapshot)) {
        return std::nullopt;
    }
    Session session(snapshot.puzzle, snapshot.assist, snapshot.preset);
    session.state_ = std::move(snapshot);
    return session;
}

bool Session::editable(int cell) const {
    return valid_cell(cell) && state_.puzzle.givens[cell] == 0 && !state_.cells[cell].confirmed;
}

ActionResult Session::apply(Action action, std::int64_t now_ms) {
    if (paused() || won_) {
        return {};
    }
    if (action.kind == ActionKind::Undo || action.kind == ActionKind::Redo) {
        return move_history(action.kind == ActionKind::Redo, now_ms);
    }
    if (!editable(action.cell)) {
        return {};
    }

    Cell& current = state_.cells[action.cell];
    const auto solution = state_.puzzle.solution[action.cell];
    if (action.kind == ActionKind::Check) {
        if (current.value == 0 || !remaining(state_.assist.checks, state_.checks_used)) {
            return {};
        }
        ++state_.checks_used;
        if (current.value != solution) {
            return {Feedback::CheckWrong, true, {}};
        }
        current = {solution, 0, true};
        return {Feedback::CheckCorrect, true, {}};
    }
    if (action.kind == ActionKind::Reveal) {
        if (!remaining(state_.assist.reveals, state_.reveals_used)) {
            return {};
        }
        const bool grid_changed = current.value != solution;
        ++state_.reveals_used;
        current = {solution, 0, true};
        ActionResult result{Feedback::Revealed, true, {}};
        if (grid_changed) {
            check_completion(result, now_ms);
        }
        return result;
    }

    Cell after = current;
    switch (action.kind) {
    case ActionKind::Enter:
    case ActionKind::Promote: {
        if (!valid_digit(action.digit)) {
            return {};
        }
        if (action.kind == ActionKind::Promote &&
            (current.value != 0 || (current.notes & topology::bit(action.digit)) == 0)) {
            return {};
        }
        ActionResult blocked{Feedback::Blocked, false, {}};
        if (state_.assist.block_conflicts) {
            for (int peer = 0; peer < cell_count; ++peer) {
                if (peer != action.cell && topology::peers(action.cell, peer) &&
                    state_.cells[peer].value == action.digit) {
                    blocked.blockers.push_back(peer);
                }
            }
        }
        if (!blocked.blockers.empty()) {
            return blocked;
        }
        // Продвижение и обычный ввод одинаково скрывают набор заметок.
        after.value = static_cast<std::uint8_t>(action.digit);
        break;
    }
    case ActionKind::AddNote:
    case ActionKind::RemoveNote:
        if (!valid_digit(action.digit) || current.value != 0) {
            return {};
        }
        if (action.kind == ActionKind::AddNote) {
            after.notes |= topology::bit(action.digit);
        } else {
            after.notes &= static_cast<std::uint16_t>(~topology::bit(action.digit));
        }
        break;
    case ActionKind::ClearNotes:
        after.notes = 0;
        break;
    case ActionKind::Erase:
        if (current.value != 0) {
            after.value = 0;
        } else {
            after.notes = 0;
        }
        break;
    default:
        return {};
    }
    if (after == current) {
        return {};
    }

    const bool grid_changed = after.value != current.value;
    state_.history.resize(state_.cursor);
    state_.history.push_back({action.cell, current, after});
    ++state_.cursor;
    current = after;

    ActionResult result{Feedback::Changed, true, {}};
    if (grid_changed) {
        check_completion(result, now_ms);
    }
    return result;
}

std::optional<std::size_t> Session::history_target(bool redo) const {
    if (redo) {
        for (std::size_t index = state_.cursor; index < state_.history.size(); ++index) {
            if (editable(state_.history[index].cell)) {
                return index;
            }
        }
    } else {
        for (std::size_t index = state_.cursor; index > 0; --index) {
            if (editable(state_.history[index - 1].cell)) {
                return index - 1;
            }
        }
    }
    return std::nullopt;
}

ActionResult Session::move_history(bool redo, std::int64_t now_ms) {
    const auto target = history_target(redo);
    if (!target) {
        return {};
    }
    const Edit& edit = state_.history[*target];
    Cell& current = state_.cells[edit.cell];
    const Cell replacement = redo ? edit.after : edit.before;
    const bool grid_changed = replacement.value != current.value;
    current = replacement;
    state_.cursor = redo ? *target + 1 : *target;
    ActionResult result{Feedback::Changed, true, {}};
    if (grid_changed) {
        check_completion(result, now_ms);
    }
    return result;
}

void Session::check_completion(ActionResult& result, std::int64_t now_ms) {
    Grid grid{};
    for (int cell = 0; cell < cell_count; ++cell) {
        grid[cell] = state_.cells[cell].value;
        if (grid[cell] == 0) {
            return;
        }
    }
    if (grid == state_.puzzle.solution) {
        pause(now_ms);
        won_ = true;
        result.feedback = Feedback::Won;
    } else {
        result.incorrect_full = true;
        if (result.feedback == Feedback::Changed) {
            result.feedback = Feedback::IncorrectFull;
        }
    }
}

void Session::pause(std::int64_t now_ms) {
    state_.elapsed_ms = elapsed_ms(now_ms);
    resumed_at_ms_.reset();
}

void Session::resume(std::int64_t now_ms) {
    if (!won_ && !resumed_at_ms_) {
        resumed_at_ms_ = std::max<std::int64_t>(0, now_ms);
    }
}

bool Session::paused() const {
    return !resumed_at_ms_;
}

bool Session::won() const {
    return won_;
}

bool Session::can_undo() const {
    return !won_ && history_target(false).has_value();
}

bool Session::can_redo() const {
    return !won_ && history_target(true).has_value();
}

std::int64_t Session::elapsed_ms(std::int64_t now_ms) const {
    if (!resumed_at_ms_ || now_ms <= *resumed_at_ms_) {
        return state_.elapsed_ms;
    }
    const std::int64_t elapsed = now_ms - *resumed_at_ms_;
    const auto capacity = std::numeric_limits<std::int64_t>::max() - state_.elapsed_ms;
    return state_.elapsed_ms + std::min(elapsed, capacity);
}

const SessionSnapshot& Session::state() const {
    return state_;
}

SessionSnapshot Session::snapshot(std::int64_t now_ms) const {
    auto saved = state_;
    saved.elapsed_ms = elapsed_ms(now_ms);
    return saved;
}

} // namespace gridelium
