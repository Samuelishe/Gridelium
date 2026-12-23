#include "game.hpp"

#include "killer.hpp"
#include "topology.hpp"

#include <algorithm>
#include <limits>
#include <utility>

namespace gridelium {
namespace {

bool valid_digit(int digit, Format format) {
    return digit >= 1 && digit <= side(format);
}

bool valid_cell(int cell, Format format) {
    return cell >= 0 && cell < cells(format);
}

bool valid_count(int limit, int used) {
    return limit >= -1 && used >= 0 && (limit < 0 || used <= limit);
}

bool remaining(int limit, int used) {
    return used < std::numeric_limits<int>::max() && (limit == -1 || used < limit);
}

bool ordinary_cell(Cell cell, Format format) {
    return !cell.confirmed && cell.value <= side(format) && (cell.notes & ~topology::all_digits(format)) == 0;
}

bool history_matches(const SessionSnapshot& snapshot) {
    if (snapshot.cursor > snapshot.history.size()) {
        return false;
    }
    const Format format = snapshot.puzzle.format;
    const int count = cells(format);
    std::vector<Cell> reconstructed(count);
    const auto matches_cursor = [&] {
        for (int cell = 0; cell < count; ++cell) {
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
        if (!valid_cell(edit.cell, format) || snapshot.puzzle.givens[edit.cell] != 0 ||
            !ordinary_cell(edit.before, format) || !ordinary_cell(edit.after, format) || edit.before == edit.after ||
            edit.before != reconstructed[edit.cell]) {
            return false;
        }
        reconstructed[edit.cell] = edit.after;
    }
    return snapshot.cursor != snapshot.history.size() || matches_cursor();
}

bool valid_snapshot(const SessionSnapshot& snapshot, bool verified_puzzle) {
    if (snapshot.elapsed_ms < 0 || !valid_count(snapshot.assist.checks, snapshot.checks_used) ||
        !valid_count(snapshot.assist.reveals, snapshot.reveals_used) || (!verified_puzzle && !valid_puzzle(snapshot.puzzle))) {
        return false;
    }
    const Format format = snapshot.puzzle.format;
    const int count = cells(format);
    if (snapshot.cells.size() != static_cast<std::size_t>(count)) {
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
    for (int cell = 0; cell < count; ++cell) {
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
        } else if (!ordinary_cell(value, format)) {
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
    const int count = cells(state_.puzzle.format);
    state_.cells.resize(count);
    for (int cell = 0; cell < count; ++cell) {
        state_.cells[cell].value = state_.puzzle.givens[cell];
    }
}

std::optional<Session> Session::restore(SessionSnapshot snapshot, const Session* verified) {
    if (!valid_snapshot(snapshot, verified && verified->state().puzzle == snapshot.puzzle)) {
        return std::nullopt;
    }
    Session session(snapshot.puzzle, snapshot.assist, snapshot.preset);
    session.state_ = std::move(snapshot);
    return session;
}

bool Session::editable(int cell) const {
    return valid_cell(cell, state_.puzzle.format) && state_.puzzle.givens[cell] == 0 && !state_.cells[cell].confirmed;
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
    const Format format = state_.puzzle.format;
    switch (action.kind) {
    case ActionKind::Enter:
    case ActionKind::Promote: {
        if (!valid_digit(action.digit, format)) {
            return {};
        }
        if (current.value != 0) {
            if (action.kind == ActionKind::Enter && current.value != action.digit) {
                return {Feedback::Occupied, false, {}};
            }
            return {};
        }
        if (action.kind == ActionKind::Promote && (current.notes & topology::bit(action.digit)) == 0) {
            return {};
        }
        ActionResult blocked{Feedback::Blocked, false, {}};
        if (state_.assist.block_conflicts) {
            for (const int peer : topology::for_format(format).peers(action.cell)) {
                if (state_.cells[peer].value == action.digit) {
                    blocked.blockers.push_back(peer);
                }
            }
            if (const int index = cage_index(state_.puzzle, action.cell); index >= 0) {
                const auto& cage = state_.puzzle.cages[index];
                auto used = topology::bit(action.digit);
                std::vector<int> filled;
                bool repeats = false;
                for (int peer : cage.cells) {
                    if (peer != action.cell && state_.cells[peer].value) {
                        const auto bit = topology::bit(state_.cells[peer].value);
                        repeats |= (used & bit) != 0;
                        used |= bit;
                        filled.push_back(peer);
                    }
                }
                if (repeats || !cage_has_combination(cage, used)) {
                    if (filled.empty()) {
                        filled.push_back(action.cell);
                    }
                    for (int peer : filled) {
                        if (std::ranges::find(blocked.blockers, peer) == blocked.blockers.end()) {
                            blocked.blockers.push_back(peer);
                        }
                    }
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
    case ActionKind::ToggleNote: {
        if (!valid_digit(action.digit, format) || current.value != 0) {
            return {};
        }
        const auto mask = topology::bit(action.digit);
        if (action.kind == ActionKind::AddNote) {
            after.notes |= mask;
        } else if (action.kind == ActionKind::ToggleNote) {
            after.notes ^= mask;
        } else {
            after.notes &= ~mask;
        }
        break;
    }
    case ActionKind::ClearNotes:
        after.notes = 0;
        break;
    case ActionKind::Erase:
    case ActionKind::EraseAt:
        if (current.value != 0) {
            after.value = 0;
        } else if (action.kind == ActionKind::Erase) {
            after.notes = 0;
        } else if (valid_digit(action.digit, format)) {
            after.notes &= ~topology::bit(action.digit);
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
    if (std::ranges::any_of(state_.cells, [](const Cell& cell) { return cell.value == 0; })) {
        return;
    }
    bool solved = std::ranges::equal(state_.cells, state_.puzzle.solution, {}, &Cell::value);
    if (state_.puzzle.type == PuzzleType::Killer) {
        Grid values;
        values.reserve(state_.cells.size());
        for (const auto& cell : state_.cells) {
            values.push_back(cell.value);
        }
        solved = valid_killer_solution(state_.puzzle, values);
    }
    if (solved) {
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
