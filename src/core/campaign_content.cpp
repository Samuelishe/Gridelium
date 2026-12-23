#include "campaign.hpp"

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

} // namespace gridelium::campaign
