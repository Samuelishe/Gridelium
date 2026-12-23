#pragma once

#include "game.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gridelium::campaign {

enum class Preset { Easy = 0, Medium = 1, Hard = 2, Expert = 3 };
enum class Tier { Early, Intermediate, Late };
enum class Theme { Classic = 0, Blueprint = 1, Neon = 2, Space = 3 };
enum class Ruleset { Classic9x9 = 0, Killer9x9, Thermo9x9 };
constexpr PuzzleType puzzle_type(Ruleset rules) {
    switch (rules) {
    case Ruleset::Killer9x9: return PuzzleType::Killer;
    case Ruleset::Thermo9x9: return PuzzleType::Thermo;
    default: return PuzzleType::Classic;
    }
}
enum class ContentAccess { Progression, AllContent };
enum class Medal { Bronze, Silver, Gold, Platinum };

[[nodiscard]] constexpr Medal medal_for_points(int points) {
    if (points >= 950) return Medal::Platinum;
    if (points >= 900) return Medal::Gold;
    if (points >= 800) return Medal::Silver;
    return Medal::Bronze;
}

inline constexpr std::array presets{Preset::Easy, Preset::Medium, Preset::Hard, Preset::Expert};
inline constexpr std::array themes{Theme::Classic, Theme::Blueprint, Theme::Neon, Theme::Space};
inline constexpr int score_version = 1;

struct Setup {
    Difficulty difficulty;
    AssistPreset assistance;
    Assist assist;
};

struct Gate {
    std::vector<std::string> missions;
    int required = 0;
};

struct Mission {
    std::string id;
    int number;
    Tier tier;
    Ruleset rules = Ruleset::Classic9x9;
    Gate gate;
};

struct Group {
    std::string id;
    Gate gate;
    std::vector<Mission> missions;
};

struct Chapter {
    std::string id;
    Theme theme;
    std::optional<std::string> previous;
    int required_percent = 0;
    std::vector<Group> groups;
};

struct Record {
    std::string attempt_id;
    std::string mission_id;
    Preset preset;
    Difficulty difficulty;
    Assist assist;
    int checks_used;
    int reveals_used;
    std::int64_t elapsed_ms;
    std::int64_t completed_unix_ms;
    int points;
    int formula_version;
    std::uint64_t seed;
    int generator_version;
    PuzzleType type = PuzzleType::Classic;

    bool operator==(const Record&) const = default;
};

const std::vector<Chapter>& chapters();
[[nodiscard]] int neon_topology_fit(int mission, const Puzzle& puzzle);
const Chapter* find_chapter(std::string_view id);
const Chapter* chapter_for(std::string_view mission_id);
const Mission* find_mission(std::string_view id);
const Group* group_for(std::string_view mission_id);
Setup setup(Tier tier, Preset preset);
Setup setup(const Mission& mission, Preset preset);
int preset_maximum(Preset preset);
int score(Preset preset, Difficulty difficulty, int checks_used, int reveals_used, std::int64_t elapsed_ms);
int chapter_maximum(const Chapter& chapter);
int required_points(const Chapter& chapter, const Chapter& previous);
bool valid_catalog(std::span<const Chapter> catalog);
bool valid_record(const Record& record);
bool better_record(const Record& candidate, const Record& current);

class Progress {
public:
    explicit Progress(std::span<const Record> records = {}, ContentAccess access = ContentAccess::Progression);
    [[nodiscard]] const Record* best(std::string_view mission_id, std::optional<Preset> preset = {},
                                     std::optional<PuzzleType> type = {}) const;
    [[nodiscard]] std::optional<Preset> highest(std::string_view mission_id) const;
    [[nodiscard]] int total(std::string_view chapter_id = {}) const;
    [[nodiscard]] int completed(const Gate& gate) const;
    [[nodiscard]] bool unlocked(const Gate& gate) const;
    [[nodiscard]] bool unlocked(const Chapter& chapter) const;
    [[nodiscard]] bool unlocked(std::string_view mission_id) const;
    [[nodiscard]] bool theme_unlocked(Theme theme) const;

private:
    ContentAccess access_;
    std::vector<Record> best_by_preset_;
};

struct RatingScope {
    std::string chapter_id;
    std::string mission_id;
    std::optional<Preset> preset;
};

struct RatingRow {
    std::string id;
    std::string name;
    int points = 0;
    int missions = 0;
    int place = 0;
    std::optional<Record> record;
};

std::optional<RatingRow> rating_row(std::string_view id, std::string_view name,
                                    const Progress& progress, const RatingScope& scope);
void rank(std::vector<RatingRow>& rows);

} // namespace gridelium::campaign
