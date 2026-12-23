#include "campaign.hpp"

#include <algorithm>
#include <numeric>
#include <ranges>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace gridelium::campaign {
namespace {

struct Recipe {
    Difficulty difficulty;
    AssistPreset assist;
};

constexpr std::array<std::array<Recipe, 4>, 3> recipes{{
    {{{Difficulty::Easy, AssistPreset::High}, {Difficulty::Easy, AssistPreset::Medium},
      {Difficulty::Medium, AssistPreset::Low}, {Difficulty::Medium, AssistPreset::None}}},
    {{{Difficulty::Easy, AssistPreset::High}, {Difficulty::Medium, AssistPreset::Medium},
      {Difficulty::Medium, AssistPreset::Low}, {Difficulty::Hard, AssistPreset::None}}},
    {{{Difficulty::Medium, AssistPreset::High}, {Difficulty::Medium, AssistPreset::Medium},
      {Difficulty::Hard, AssistPreset::Low}, {Difficulty::Hard, AssistPreset::None}}},
}};
constexpr std::array maxima{760, 850, 930, 1000};
constexpr std::array<std::int64_t, 3> reference_ms{600000, 900000, 1500000};

template <class Enum>
std::size_t index(Enum value) {
    return static_cast<std::size_t>(value);
}

bool valid_usage(int used, int limit) {
    return used >= 0 && (limit == -1 || used <= limit);
}

struct Edges {
    std::vector<std::string_view> dependencies;
    std::size_t settled = 0;
};

using Graph = std::unordered_map<std::string_view, Edges>;

bool add_gate(const Gate& gate, Graph& graph, std::string_view target,
              const std::unordered_set<std::string_view>& all_missions) {
    if (gate.required < 0 || static_cast<std::size_t>(gate.required) > gate.missions.size()
        || (gate.required == 0 && !gate.missions.empty())) {
        return false;
    }
    std::unordered_set<std::string_view> unique;
    for (const auto& entry : gate.missions) {
        if (!all_missions.contains(entry) || !unique.insert(entry).second) {
            return false;
        }
        graph.at(target).dependencies.push_back(entry);
    }
    return true;
}

bool acyclic(Graph& graph) {
    std::unordered_map<std::string_view, std::vector<std::string_view>> dependents;
    std::vector<std::string_view> open;
    for (const auto& [id, edges] : graph) {
        if (edges.dependencies.empty()) {
            open.push_back(id);
        }
        for (const auto prerequisite : edges.dependencies) {
            dependents[prerequisite].push_back(id);
        }
    }
    for (std::size_t i = 0; i < open.size(); ++i) {
        for (const auto dependent : dependents[open[i]]) {
            auto& target = graph.at(dependent);
            if (++target.settled == target.dependencies.size()) {
                open.push_back(dependent);
            }
        }
    }
    return open.size() == graph.size();
}

} // namespace

const Chapter* find_chapter(std::string_view id) {
    const auto it = std::ranges::find(chapters(), id, &Chapter::id);
    return it == chapters().end() ? nullptr : &*it;
}

const Chapter* chapter_for(std::string_view mission_id) {
    for (const auto& chapter : chapters()) {
        for (const auto& group : chapter.groups) {
            if (std::ranges::find(group.missions, mission_id, &Mission::id) != group.missions.end()) {
                return &chapter;
            }
        }
    }
    return nullptr;
}

const Group* group_for(std::string_view mission_id) {
    if (const auto* chapter = chapter_for(mission_id)) {
        for (const auto& group : chapter->groups) {
            if (std::ranges::find(group.missions, mission_id, &Mission::id) != group.missions.end()) {
                return &group;
            }
        }
    }
    return nullptr;
}

const Mission* find_mission(std::string_view id) {
    const auto* group = group_for(id);
    return group ? &*std::ranges::find(group->missions, id, &Mission::id) : nullptr;
}

Setup setup(Tier tier, Preset choice) {
    const auto& recipe = recipes.at(index(tier)).at(index(choice));
    return {recipe.difficulty, recipe.assist, gridelium::preset(recipe.assist)};
}

Setup setup(const Mission& mission, Preset choice) {
    auto result = setup(mission.tier, choice);
    if (mission.rules == Ruleset::Killer9x9 || mission.rules == Ruleset::Thermo9x9) {
        constexpr std::array<std::array<Difficulty, 4>, 3> variant_recipes{{
            {Difficulty::Easy, Difficulty::Medium, Difficulty::Medium, Difficulty::Hard},
            {Difficulty::Easy, Difficulty::Medium, Difficulty::Hard, Difficulty::Hard},
            {Difficulty::Medium, Difficulty::Medium, Difficulty::Hard, Difficulty::Hard},
        }};
        result.difficulty = variant_recipes.at(index(mission.tier)).at(index(choice));
    }
    return result;
}

int preset_maximum(Preset choice) {
    return index(choice) < maxima.size() ? maxima[index(choice)] : 0;
}

int score(Preset choice, Difficulty difficulty, int checks_used, int reveals_used, std::int64_t elapsed_ms) {
    const auto maximum = preset_maximum(choice);
    if (maximum == 0 || index(difficulty) >= reference_ms.size()
        || checks_used < 0 || reveals_used < 0 || elapsed_ms < 0) {
        return 0;
    }
    const auto time_reference = reference_ms[index(difficulty)];
    const auto penalty = std::min<std::int64_t>(15, static_cast<std::int64_t>(checks_used) + 4LL * reveals_used);
    const auto assisted_potential = maximum * (100 - penalty);
    // В знаменателе 1000: десятые доли времени и сотые доли помощи.
    // Отдельное деление бонуса точно сохраняет floor и не умножает длинное время.
    const auto time_bonus = assisted_potential * time_reference / std::max(time_reference, elapsed_ms);
    return static_cast<int>((9 * assisted_potential + time_bonus) / 1000);
}

int chapter_maximum(const Chapter& chapter) {
    return std::accumulate(chapter.groups.begin(), chapter.groups.end(), 0, [](int total, const Group& group) {
        return total + static_cast<int>(group.missions.size()) * preset_maximum(Preset::Expert);
    });
}

int required_points(const Chapter& chapter, const Chapter& previous) {
    return static_cast<int>((static_cast<std::int64_t>(chapter_maximum(previous)) * chapter.required_percent + 99) / 100);
}

bool valid_catalog(std::span<const Chapter> catalog) {
    std::unordered_map<std::string_view, const Chapter*> by_chapter;
    std::unordered_set<std::string_view> all_missions;
    Graph graph;
    int roots = 0;
    for (const auto& chapter : catalog) {
        if (chapter.id.empty() || chapter.groups.empty() || chapter.required_percent < 0 || chapter.required_percent > 100
            || index(chapter.theme) >= themes.size() || !by_chapter.try_emplace(chapter.id, &chapter).second
            || !graph.try_emplace(chapter.id).second) {
            return false;
        }
        if (!chapter.previous) {
            ++roots;
            if (chapter.required_percent != 0) {
                return false;
            }
        }
        std::unordered_set<int> numbers;
        for (const auto& group : chapter.groups) {
            if (group.id.empty() || group.missions.empty() || !graph.try_emplace(group.id).second) {
                return false;
            }
            for (const auto& mission : group.missions) {
                if (mission.id.empty() || mission.number <= 0 || !numbers.insert(mission.number).second
                    || index(mission.tier) >= recipes.size() ||
                    (mission.rules < Ruleset::Classic9x9 || mission.rules > Ruleset::Thermo9x9)
                    || !graph.try_emplace(mission.id).second) {
                    return false;
                }
                all_missions.insert(mission.id);
            }
        }
    }
    for (const auto& chapter : catalog) {
        if (chapter.previous) {
            const auto previous = by_chapter.find(*chapter.previous);
            if (previous == by_chapter.end()) {
                return false;
            }
            auto& edges = graph.at(chapter.id).dependencies;
            edges.push_back(*chapter.previous);
            if (chapter.required_percent > 0) {
                for (const auto& group : previous->second->groups) {
                    for (const auto& mission : group.missions) {
                        edges.push_back(mission.id);
                    }
                }
            }
        }
        for (const auto& group : chapter.groups) {
            graph.at(group.id).dependencies.push_back(chapter.id);
            if (!add_gate(group.gate, graph, group.id, all_missions)) {
                return false;
            }
            for (const auto& mission : group.missions) {
                graph.at(mission.id).dependencies.push_back(group.id);
                if (!add_gate(mission.gate, graph, mission.id, all_missions)) {
                    return false;
                }
            }
        }
    }
    // Все числовые пороги достижимы при завершении предшественников из графа.
    return roots == 1 && acyclic(graph);
}

bool valid_record(const Record& record) {
    const auto* mission = find_mission(record.mission_id);
    return !record.attempt_id.empty() && mission && record.completed_unix_ms >= 0
        && (record.type == PuzzleType::Classic ||
            (record.type == puzzle_type(mission->rules) &&
             record.generator_version == generation_for(record.type, Format::Classic)))
        && record.generator_version > 0 && record.formula_version == score_version
        && valid_usage(record.checks_used, record.assist.checks) && valid_usage(record.reveals_used, record.assist.reveals)
        && record.points > 0
        && record.points == score(record.preset, record.difficulty, record.checks_used, record.reveals_used, record.elapsed_ms);
}

bool better_record(const Record& candidate, const Record& current) {
    if (candidate.points != current.points) {
        return candidate.points > current.points;
    }
    return std::tie(candidate.elapsed_ms, candidate.reveals_used, candidate.checks_used)
        < std::tie(current.elapsed_ms, current.reveals_used, current.checks_used);
}

Progress::Progress(std::span<const Record> records, ContentAccess access) : access_(access) {
    for (const auto& record : records) {
        const auto it = std::ranges::find_if(best_by_preset_, [&](const Record& known) {
            return known.mission_id == record.mission_id && known.preset == record.preset && known.type == record.type;
        });
        if (it == best_by_preset_.end()) {
            best_by_preset_.push_back(record);
        } else if (better_record(record, *it)) {
            *it = record;
        }
    }
}

const Record* Progress::best(std::string_view mission_id, std::optional<Preset> choice, std::optional<PuzzleType> type) const {
    const Record* record = nullptr;
    for (const auto& candidate : best_by_preset_) {
        if (candidate.mission_id == mission_id && (!choice || *choice == candidate.preset) && (!type || *type == candidate.type)
            && (!record || better_record(candidate, *record))) {
            record = &candidate;
        }
    }
    return record;
}

std::optional<Preset> Progress::highest(std::string_view mission_id) const {
    for (const auto choice : presets | std::views::reverse) {
        if (best(mission_id, choice)) {
            return choice;
        }
    }
    return {};
}

int Progress::total(std::string_view chapter_id) const {
    int points = 0;
    for (const auto& chapter : chapters()) {
        if (!chapter_id.empty() && chapter.id != chapter_id) {
            continue;
        }
        for (const auto& group : chapter.groups) {
            for (const auto& mission : group.missions) {
                if (const auto* record = best(mission.id)) {
                    points += record->points;
                }
            }
        }
    }
    return points;
}

int Progress::completed(const Gate& gate) const {
    return static_cast<int>(std::ranges::count_if(gate.missions, [&](const auto& mission) { return best(mission); }));
}

bool Progress::unlocked(const Gate& gate) const {
    return access_ == ContentAccess::AllContent || completed(gate) >= gate.required;
}

bool Progress::unlocked(const Chapter& chapter) const {
    if (access_ == ContentAccess::AllContent || !chapter.previous) {
        return true;
    }
    const auto* previous = find_chapter(*chapter.previous);
    return previous && total(previous->id) >= required_points(chapter, *previous) && unlocked(*previous);
}

bool Progress::unlocked(std::string_view mission_id) const {
    const auto* chapter = chapter_for(mission_id);
    if (!chapter || !unlocked(*chapter)) {
        return false;
    }
    const auto* group = group_for(mission_id);
    const auto* mission = find_mission(mission_id);
    return unlocked(group->gate) && unlocked(mission->gate);
}

bool Progress::theme_unlocked(Theme theme) const {
    return theme == Theme::Classic || std::ranges::any_of(chapters(), [&](const Chapter& chapter) {
        return chapter.theme == theme && (access_ == ContentAccess::AllContent || total(chapter.id) > 0);
    });
}

std::optional<RatingRow> rating_row(std::string_view id, std::string_view name,
                                    const Progress& progress, const RatingScope& scope) {
    RatingRow row{std::string(id), std::string(name), 0, 0, 0, {}};
    if (!scope.mission_id.empty()) {
        const auto* mission = find_mission(scope.mission_id);
        if (!mission) {
            return {};
        }
        if (const auto* record = progress.best(scope.mission_id, scope.preset, puzzle_type(mission->rules))) {
            row.record = *record;
            row.points = record->points;
            row.missions = 1;
        }
    } else {
        for (const auto& chapter : chapters()) {
            if (!scope.chapter_id.empty() && chapter.id != scope.chapter_id) {
                continue;
            }
            for (const auto& group : chapter.groups) {
                for (const auto& mission : group.missions) {
                    if (const auto* record = progress.best(mission.id, {}, puzzle_type(mission.rules))) {
                        ++row.missions;
                        row.points += record->points;
                    }
                }
            }
        }
    }
    return row.missions > 0 ? std::optional(std::move(row)) : std::nullopt;
}

void rank(std::vector<RatingRow>& rows) {
    std::ranges::sort(rows, [](const auto& left, const auto& right) {
        if (left.points != right.points) {
            return left.points > right.points;
        }
        return std::tie(left.name, left.id) < std::tie(right.name, right.id);
    });
    for (std::size_t i = 0; i < rows.size(); ++i) {
        rows[i].place = i == 0 || rows[i - 1].points != rows[i].points ? static_cast<int>(i + 1) : rows[i - 1].place;
    }
}

} // namespace gridelium::campaign
