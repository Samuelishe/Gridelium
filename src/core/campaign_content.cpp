#include "campaign.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <utility>

namespace gridelium::campaign {
namespace {

struct Phase {
    Tier tier;
    std::initializer_list<int> numbers;
};

Chapter make_chapter(std::string id, Theme theme, std::optional<std::string> previous,
                     std::initializer_list<Phase> phases) {
    const int required_percent = previous ? 67 : 0;
    Chapter chapter{std::move(id), theme, std::move(previous), required_percent, {}};
    for (const auto& [tier, numbers] : phases) {
        Group group{chapter.id + '-' + std::to_string(chapter.groups.size() + 1), {}, {}};
        if (!chapter.groups.empty()) {
            group.gate.required = 2;
            for (const auto& mission : chapter.groups.back().missions) {
                group.gate.missions.push_back(mission.id);
            }
        }
        for (const int number : numbers) {
            const auto id_suffix = (number < 10 ? "0" : "") + std::to_string(number);
            const auto rules = theme == Theme::Blueprint ? Ruleset::Killer9x9 :
                theme == Theme::Neon ? Ruleset::Thermo9x9 : Ruleset::Classic9x9;
            group.missions.push_back({chapter.id + '-' + id_suffix, number, tier, rules, {}});
        }
        chapter.groups.push_back(std::move(group));
    }
    return chapter;
}

} // namespace

const std::vector<Chapter>& chapters() {
    // Номер в данных задаёт постоянный ID. Перемещение между группами его не меняет.
    static const std::vector content{
        make_chapter("classic", Theme::Classic, {}, {
            {Tier::Early, {1, 2, 3, 4}}, {Tier::Early, {5, 6, 7, 8}},
            {Tier::Early, {9, 10, 11, 12}}, {Tier::Intermediate, {13, 14, 15}},
        }),
        make_chapter("blueprint", Theme::Blueprint, "classic", {
            {Tier::Early, {1, 2, 3, 4}}, {Tier::Intermediate, {5, 6, 7, 8}},
            {Tier::Intermediate, {9, 10, 11, 12, 13}}, {Tier::Late, {14, 15, 16, 17, 18}},
        }),
        make_chapter("neon", Theme::Neon, "blueprint", {
            {Tier::Intermediate, {1, 2, 3, 4}}, {Tier::Intermediate, {5, 6, 7, 8}},
            {Tier::Intermediate, {9, 10, 11, 12}}, {Tier::Late, {13, 14, 15, 16, 17}},
            {Tier::Late, {18, 19, 20, 21}},
        }),
        make_chapter("space", Theme::Space, "neon", {
            {Tier::Intermediate, {1, 2, 3, 4}}, {Tier::Late, {5, 6, 7, 8, 9}},
            {Tier::Late, {10, 11, 12, 13, 14}}, {Tier::Late, {15, 16, 17, 18, 19}},
            {Tier::Late, {20, 21, 22, 23, 24}},
        }),
    };
    return content;
}

int neon_topology_fit(int mission, const Puzzle& puzzle) {
    struct Profile {
        int short_paths, long_paths, turns, crossings, density, variety;
    };
    constexpr std::array<Profile, 21> profiles{{
        {3,-1, 0, 0,-1, 0}, {2, 2, 0, 0, 0, 2}, {0, 0, 0, 4, 0, 0}, {0, 0, 4, 1, 0, 0},
        {0, 0, 2, 0, 1, 3}, {0, 4,-2, 1, 0, 0}, {1, 1, 2, 0, 0, 1}, {0, 0, 4, 0, 0, 0},
        {0, 2, 1, 0,-1, 0}, {2, 0, 0, 0,-1, 1}, {0, 0, 4, 1, 0, 0}, {1, 1, 0, 0, 0, 3},
        {0, 0, 0, 0, 1,-3}, {0, 0, 2, 2, 0, 0}, {0, 2, 1, 0, 1, 0}, {1, 1, 0, 1, 0, 2},
        {0, 1, 1, 0, 2, 0}, {0, 3,-1, 0,-1, 0}, {0, 1, 1, 3, 1, 0}, {1, 2, 0, 0, 0, 4},
        {0, 1, 2, 2, 1, 1}
    }};
    if (mission < 1 || mission > static_cast<int>(profiles.size()) || puzzle.thermometers.empty()) {
        return 0;
    }
    const auto profile = profiles[mission - 1];
    const int width = side(puzzle.format);
    const auto block = [&](int cell) {
        return (cell / width / block_rows(puzzle.format)) * width + cell % width / block_columns(puzzle.format);
    };
    int score = 0;
    int shortest = width;
    int longest = 0;
    for (const auto& path : puzzle.thermometers) {
        const int length = static_cast<int>(path.size());
        shortest = std::min(shortest, length);
        longest = std::max(longest, length);
        score += (length == 2 ? profile.short_paths : 0) + std::max(0, length - 3) * profile.long_paths;
        score += length * profile.density;
        for (int i = 1; i < length; ++i) {
            if (block(path[i - 1]) != block(path[i])) {
                score += profile.crossings;
            }
            if (i > 1 && path[i] - path[i - 1] != path[i - 1] - path[i - 2]) {
                score += profile.turns;
            }
        }
    }
    return score + (longest - shortest) * profile.variety;
}

} // namespace gridelium::campaign
