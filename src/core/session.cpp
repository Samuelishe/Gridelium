#include "game.hpp"

#include "killer.hpp"
#include "topology.hpp"
#include "thermo.hpp"

#include <algorithm>
#include <array>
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
    if (snapshot.fixed_history > snapshot.cursor || snapshot.cursor > snapshot.history.size()) {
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
        const auto replay = [&](const CellEdit& change) {
            if (!valid_cell(change.cell, format) || snapshot.puzzle.givens[change.cell] != 0 ||
                !ordinary_cell(change.before, format) || !ordinary_cell(change.after, format) ||
                change.before == change.after || change.before != reconstructed[change.cell]) {
                return false;
            }
            reconstructed[change.cell] = change.after;
            return true;
        };
        if (!replay(edit) || (edit.second && (edit.cell == edit.second->cell || !replay(*edit.second)))) {
            return false;
        }
        if (edit.second && index >= snapshot.fixed_history &&
            (snapshot.cells[edit.cell].confirmed || snapshot.cells[edit.second->cell].confirmed)) {
            return false;
        }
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
    if (action.kind == ActionKind::TransferValue || action.kind == ActionKind::TransferNote) {
        return transfer(action, now_ms);
    }
    if (!editable(action.cell)) {
        if (valid_cell(action.cell, state_.puzzle.format) && valid_digit(action.digit, state_.puzzle.format)
            && (action.kind == ActionKind::Enter || action.kind == ActionKind::AddNote
                || action.kind == ActionKind::ToggleNote)) {
            return {Feedback::Blocked, false, {action.cell}, false, Refusal{RefusalKind::Fixed, action.digit}};
        }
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
        freeze_linked_history(action.cell);
        return {Feedback::CheckCorrect, true, {}};
    }
    if (action.kind == ActionKind::Reveal) {
        if (!remaining(state_.assist.reveals, state_.reveals_used)) {
            return {};
        }
        const bool grid_changed = current.value != solution;
        ++state_.reveals_used;
        current = {solution, 0, true};
        freeze_linked_history(action.cell);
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
                return {Feedback::Occupied, false, {action.cell}, false, Refusal{RefusalKind::Occupied, action.digit}};
            }
            return {};
        }
        if (action.kind == ActionKind::Promote && (current.notes & topology::bit(action.digit)) == 0) {
            return {};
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

    return commit(Edit{{action.cell, current, after}, {}}, now_ms);
}

void Session::collect_conflicts(int cell, const Edit& edit, ActionResult& result) const {
    auto& blockers = result.blockers;
    const auto value_at = [&](int id) {
        if (id == edit.cell) {
            return edit.after.value;
        }
        if (edit.second && id == edit.second->cell) {
            return edit.second->after.value;
        }
        return state_.cells[id].value;
    };
    const auto add_blocker = [&](int id) {
        if (std::ranges::find(blockers, id) == blockers.end()) {
            blockers.push_back(id);
        }
    };

    const int digit = value_at(cell);
    const auto format = state_.puzzle.format;
    const int width = side(format);
    const auto explain = [&](RefusalKind reason, int constraint = -1) {
        if (!result.refusal) {
            result.refusal = Refusal{reason, digit, constraint};
        }
        if (std::ranges::find(result.refused_cells, cell) == result.refused_cells.end()) {
            result.refused_cells.push_back(cell);
        }
    };
    for (const int peer : topology::for_format(format).peers(cell)) {
        if (value_at(peer) != digit) {
            continue;
        }
        explain(peer / width == cell / width ? RefusalKind::Row :
            peer % width == cell % width ? RefusalKind::Column : RefusalKind::Block);
        add_blocker(peer);
    }
    for (std::size_t index = 0; index < state_.puzzle.thermometers.size(); ++index) {
        const auto& path = state_.puzzle.thermometers[index];
        const auto member = std::ranges::find(path, cell);
        if (member == path.end()) {
            continue;
        }
        std::array<topology::Mask, max_side * max_side> domains;
        for (const int member : path) {
            const int value = value_at(member);
            domains[member] = value ? topology::bit(value) : topology::all_digits(state_.puzzle.format);
        }
        if (!thermo::propagate(path, domains)) {
            const int position = static_cast<int>(member - path.begin());
            const int maximum = width - static_cast<int>(path.size()) + position + 1;
            auto reason = RefusalKind::ThermoSpace;
            if (digit <= position) {
                reason = RefusalKind::ThermoLow;
            } else if (digit > maximum) {
                reason = RefusalKind::ThermoHigh;
            } else {
                for (std::size_t i = 0; i < path.size(); ++i) {
                    const int value = value_at(path[i]);
                    const int index_in_path = static_cast<int>(i);
                    if (value && ((index_in_path < position && value >= digit)
                        || (index_in_path > position && value <= digit))) {
                        reason = RefusalKind::ThermoOrder;
                        break;
                    }
                }
            }
            explain(reason, static_cast<int>(index));
            for (const int member : path) {
                if (value_at(member)) {
                    add_blocker(member);
                }
            }
        }
        break;
    }
    if (const int index = cage_index(state_.puzzle, cell); index >= 0) {
        const auto& cage = state_.puzzle.cages[index];
        std::uint32_t used = 0;
        bool repeats = false;
        for (const int peer : cage.cells) {
            if (const int value = value_at(peer); value != 0) {
                const auto bit = topology::bit(value);
                repeats |= (used & bit) != 0;
                used |= bit;
            }
        }
        if (repeats || !cage_has_combination(cage, used)) {
            explain(repeats ? RefusalKind::CageRepeat : RefusalKind::CageSum, index);
            for (const int peer : cage.cells) {
                if (peer != cell && value_at(peer) != 0) {
                    add_blocker(peer);
                }
            }
        }
    }
}

std::expected<Edit, ActionResult> Session::plan_transfer(Action action) const {
    if ((action.kind != ActionKind::TransferValue && action.kind != ActionKind::TransferNote)
        || action.source == action.cell || !valid_cell(action.source, state_.puzzle.format)
        || !valid_cell(action.cell, state_.puzzle.format)
        || !valid_digit(action.digit, state_.puzzle.format)) {
        return std::unexpected(ActionResult{});
    }
    const bool note = action.kind == ActionKind::TransferNote;
    if ((!action.copy || note) && !editable(action.source)) {
        return std::unexpected(ActionResult{Feedback::Blocked, false, {action.source}, false, Refusal{RefusalKind::Fixed, action.digit}});
    }
    const Cell source = state_.cells[action.source];
    const Cell target = state_.cells[action.cell];
    const auto mask = topology::bit(action.digit);
    if (note ? source.value != 0 || (source.notes & mask) == 0 : source.value != action.digit) {
        return std::unexpected(ActionResult{});
    }
    if (!editable(action.cell)) {
        return std::unexpected(ActionResult{Feedback::Blocked, false, {action.cell}, false, Refusal{RefusalKind::Fixed, action.digit}});
    }
    if ((note || action.copy) && target.value != 0) {
        if (!note && target.value == source.value) {
            return std::unexpected(ActionResult{});
        }
        return std::unexpected(ActionResult{Feedback::Occupied, false, {action.cell}, false, Refusal{RefusalKind::Occupied, action.digit}});
    }

    Cell next_source = source;
    Cell next_target = target;
    if (note) {
        next_target.notes |= mask;
        if (!action.copy) {
            next_source.notes &= ~mask;
        }
    } else {
        next_target.value = source.value;
        if (!action.copy) {
            next_source.value = target.value;
        }
    }

    const CellEdit source_change{action.source, source, next_source};
    if (next_target == target) {
        if (next_source == source) {
            return std::unexpected(ActionResult{});
        }
        return Edit{source_change, {}};
    }
    Edit edit{{action.cell, target, next_target}, {}};
    if (next_source != source) {
        edit.second = source_change;
    }
    return edit;
}

bool Session::can_transfer(Action action) const {
    const auto edit = plan_transfer(action);
    return edit && !edit_conflicts(*edit).refusal;
}

ActionResult Session::transfer(Action action, std::int64_t now_ms) {
    auto edit = plan_transfer(action);
    return edit ? commit(std::move(*edit), now_ms) : std::move(edit.error());
}

ActionResult Session::edit_conflicts(const Edit& edit) const {
    ActionResult blocked{Feedback::Blocked, false, {}};
    if (state_.assist.block_conflicts) {
        if (edit.before.value != edit.after.value && edit.after.value) {
            collect_conflicts(edit.cell, edit, blocked);
        }
        if (edit.second && edit.second->before.value != edit.second->after.value && edit.second->after.value) {
            collect_conflicts(edit.second->cell, edit, blocked);
        }
    }
    return blocked;
}

ActionResult Session::commit(Edit edit, std::int64_t now_ms) {
    if (auto blocked = edit_conflicts(edit); blocked.refusal) {
        return blocked;
    }
    const bool first_changed = edit.before.value != edit.after.value;
    const bool second_changed = edit.second && edit.second->before.value != edit.second->after.value;

    state_.history.resize(state_.cursor);
    state_.history.push_back(edit);
    ++state_.cursor;
    state_.cells[edit.cell] = edit.after;
    if (edit.second) {
        state_.cells[edit.second->cell] = edit.second->after;
    }

    ActionResult result{Feedback::Changed, true, {}};
    if (first_changed || second_changed) {
        check_completion(result, now_ms);
    }
    return result;
}

void Session::freeze_linked_history(int cell) {
    auto& history = state_.history;
    if (std::ranges::none_of(history, [cell](const Edit& edit) {
            return edit.second && (edit.cell == cell || edit.second->cell == cell);
        })) {
        return;
    }

    // Вместе с защищённой операцией закрепляются её предшественники по обеим клеткам.
    // Они образуют префикс, через который Undo не проходит. Независимые правки сохраняют порядок.
    std::array<bool, max_side * max_side> fixed_cells{};
    fixed_cells[cell] = true;
    std::vector<bool> fixed(state_.cursor);
    for (auto index = state_.cursor; index > state_.fixed_history; --index) {
        const auto& edit = history[index - 1];
        if (fixed_cells[edit.cell] || (edit.second && fixed_cells[edit.second->cell])) {
            fixed[index - 1] = true;
            fixed_cells[edit.cell] = true;
            if (edit.second) {
                fixed_cells[edit.second->cell] = true;
            }
        }
    }
    std::vector<Edit> updated;
    updated.reserve(history.size());
    for (std::size_t index = 0; index < state_.cursor; ++index) {
        if (index < state_.fixed_history || fixed[index]) {
            updated.push_back(history[index]);
        }
    }
    const auto prior_fixed = state_.fixed_history;
    state_.fixed_history = updated.size();
    for (std::size_t index = prior_fixed; index < state_.cursor; ++index) {
        if (!fixed[index]) {
            updated.push_back(history[index]);
        }
    }

    // Повтор сохраняется, только если обе исходные клетки ещё доступны и совпадают.
    auto values = state_.cells;
    const auto can_repeat = [&](const CellEdit& edit) { return editable(edit.cell) && values[edit.cell] == edit.before; };
    for (auto index = state_.cursor; index < history.size(); ++index) {
        const auto& edit = history[index];
        if (can_repeat(edit) && (!edit.second || can_repeat(*edit.second))) {
            updated.push_back(edit);
            values[edit.cell] = edit.after;
            if (edit.second) {
                values[edit.second->cell] = edit.second->after;
            }
        }
    }
    history = std::move(updated);
}

std::optional<std::size_t> Session::history_target(bool redo) const {
    const auto accessible = [&](const Edit& edit) {
        return editable(edit.cell) && (!edit.second || editable(edit.second->cell));
    };
    if (redo) {
        for (std::size_t index = state_.cursor; index < state_.history.size(); ++index) {
            if (accessible(state_.history[index])) {
                return index;
            }
        }
    } else {
        for (std::size_t index = state_.cursor; index > state_.fixed_history; --index) {
            if (accessible(state_.history[index - 1])) {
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
    const auto apply_change = [&](const CellEdit& change) {
        auto& current = state_.cells[change.cell];
        const Cell replacement = redo ? change.after : change.before;
        const bool changed = replacement.value != current.value;
        current = replacement;
        return changed;
    };
    bool grid_changed = apply_change(edit);
    if (edit.second) {
        grid_changed |= apply_change(*edit.second);
    }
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
