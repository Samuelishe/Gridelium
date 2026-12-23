#include "app.hpp"

#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/font.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/option_button.hpp>
#include <godot_cpp/classes/panel_container.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/scroll_container.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/classes/style_box_texture.hpp>
#include <godot_cpp/classes/v_box_container.hpp>

#include <algorithm>
#include <ctime>
#include <limits>
#include <ranges>
#include <set>

using namespace godot;

namespace gridelium::presentation {
namespace {

const Color ink = Color::hex(0x3e2513ff);
const Color quiet = Color::hex(0x715236ff);
const Color moss = Color::hex(0x29351aff);
const Color ivory = Color::hex(0xf6dfb8ff);
const Color brass = Color::hex(0xbd915cff);
constexpr std::array formats{Format::Classic, Format::Large, Format::ExtraLarge};
constexpr std::array medal_names{"JOURNAL_BRONZE", "JOURNAL_SILVER", "JOURNAL_GOLD", "JOURNAL_PLATINUM"};
constexpr std::size_t history_page_size = 20;

String number(std::int64_t value) {
    return String::num_int64(value);
}

String duration(std::int64_t milliseconds) {
    const auto seconds = milliseconds / 1000;
    const auto minutes = seconds / 60;
    const auto minutes_text = minutes >= 60 ? number(minutes / 60) + String(":") + number(minutes % 60).pad_zeros(2) : number(minutes);
    return minutes_text + String(":") + number(seconds % 60).pad_zeros(2);
}

String date(std::int64_t unix_ms) {
    if (unix_ms < 0 || unix_ms / 1000 > std::numeric_limits<std::time_t>::max()) {
        return {};
    }
    const auto seconds = static_cast<std::time_t>(unix_ms / 1000);
    std::tm local{};
#ifdef _WIN32
    if (localtime_s(&local, &seconds) != 0) {
#else
    if (!localtime_r(&seconds, &local)) {
#endif
        return {};
    }
    return number(local.tm_mday).pad_zeros(2) + String(".") + number(local.tm_mon + 1).pad_zeros(2) + String(".") +
        number(local.tm_year + 1900);
}

Ref<Texture2D> artwork(const char* file) {
    return ResourceLoader::get_singleton()->load(String("res://art/classic/journal/") + file, "Texture2D");
}

Ref<StyleBoxTexture> tab_surface(const Ref<Texture2D>& art, Color tint) {
    Ref<StyleBoxTexture> style;
    style.instantiate();
    style->set_texture(art);
    style->set_modulate(tint);
    return style;
}

} // namespace

void GrideliumApp::statistics_form() {
    if (!player_store) {
        column = new_column(640, true);
        label(column, text("DATA_ERROR"), 21);
        return;
    }
    load_classic_art();
    if (journal_desk.is_null()) {
        journal_desk = artwork("desk.png");
        journal_nameplate = artwork("nameplate.svg");
    }
    for (std::size_t index = 0; index < medal_names.size(); ++index) {
        classic_medal_texture(static_cast<campaign::Medal>(index));
    }
    form_frame = memnew(Control);
    form_frame->set_mouse_filter(MOUSE_FILTER_IGNORE);
    add_child(form_frame);
    auto& view = player_journal.emplace();
    auto free = player_store->history();
    const auto campaign_data = player_store->campaign_state();
    view.free_missing = !free;
    view.campaign_missing = !campaign_data;
    if (free) {
        view.free = std::move(*free);
    }
    const auto profile = std::ranges::find(player_store->profiles(), loaded_profile_id, &Profile::id);
    if (profile != player_store->profiles().end()) {
        view.name = String::utf8(profile->name.c_str());
    }
    load_journal_overview(campaign_data ? std::span<const campaign::Record>(campaign_data->records) : std::span<const campaign::Record>{});
    if (uses_bureau_ui() || uses_neon_ui()) {
        const auto& chapters = campaign::chapters();
        view.current_chapter = static_cast<std::size_t>(std::ranges::find(chapters, ui_theme_context(),
            &campaign::Chapter::theme) - chapters.begin());
    }
    view.chapter = view.current_chapter;

    view.back = classic_paper_button("BACK", Command::Back, "map/back.svg", true, false);
    view.home = classic_paper_button("MENU", Command::Home, "map/home.svg", true, false);
    constexpr std::array tabs{"JOURNAL_OVERVIEW", "RECORD_CAMPAIGN", "JOURNAL_FREE"};
    const bool bureau = uses_bureau_ui();
    const bool neon = uses_neon_ui();
    Ref<StyleBoxFlat> focus;
    focus.instantiate();
    focus->set_draw_center(false);
    focus->set_border_width_all(1);
    focus->set_corner_radius_all(10);
    focus->set_expand_margin_all(-5);
    focus->set_border_color(Color{"d9ad72"});
    for (std::size_t index = 0; index < tabs.size(); ++index) {
        auto* tab = action_button(form_frame, tabs[index], false);
        tab->set_clip_text(true);
        tab->set_custom_minimum_size({0, 0});
        tab->set_toggle_mode(true);
        tab->add_theme_font_override("font", neon ? ui_theme->get_default_font() : bureau ? bureau_font(true) : classic_bold);
        if (bureau) {
            tab->add_theme_stylebox_override("normal", bureau_control_style(BureauFinish::Steel));
            tab->add_theme_stylebox_override("hover", bureau_control_style(BureauFinish::Steel, BureauControl::Hover));
            tab->add_theme_stylebox_override("pressed", bureau_control_style(BureauFinish::Nickel, BureauControl::Selected));
            tab->add_theme_stylebox_override("hover_pressed", bureau_control_style(BureauFinish::Nickel, BureauControl::Selected));
        } else if (!neon) {
            const auto leather = artwork("leather_tab.svg");
            const auto paper = artwork("paper_tab.svg");
            tab->add_theme_stylebox_override("normal", tab_surface(leather, Color{"ffffff"}));
            tab->add_theme_stylebox_override("hover", tab_surface(leather, Color{"ffddac"}));
            tab->add_theme_stylebox_override("pressed", tab_surface(paper, Color{"ffffff"}));
            tab->add_theme_stylebox_override("hover_pressed", tab_surface(paper, Color{"ffffff"}));
        }
        if (!neon) {
            tab->add_theme_stylebox_override("focus", focus);
        }
        view.tabs[index] = tab;
        tab->connect("pressed", callable_mp(this, &GrideliumApp::select_journal_tab).bind(static_cast<int>(index)));
    }

    constexpr std::array filters{"RATING_CHAPTER", "PUZZLE_FORMAT", "DIFFICULTY", "ASSISTANCE"};
    for (std::size_t index = 0; index < filters.size(); ++index) {
        view.filters[index] = classic_paper_filter(filters[index]);
        view.filters[index]->connect("item_selected", callable_mp(this, &GrideliumApp::select_journal_filter).bind(static_cast<int>(index)));
    }
    for (const auto& chapter : campaign::chapters()) {
        view.filters[0]->add_item(chapter_name(chapter.theme));
    }
    view.filters[0]->select(static_cast<int>(view.chapter));
    view.filters[1]->add_item(text("STATS_ALL_FORMATS"));
    for (const auto format : formats) {
        view.filters[1]->add_item(format_name(format));
    }
    view.filters[1]->add_item(format_name(Format::Classic) + String::utf8(" · ") + text("CLASSIC_RULES_SHORT"));
    view.filters[1]->add_item(format_name(Format::Classic) + String::utf8(" · ") + text("KILLER_SHORT"));
    view.filters[1]->add_item(puzzle_type_name(PuzzleType::Thermo));
    for (const auto format : formats) {
        view.filters[1]->add_item(format_name(format) + String::utf8(" · ") + text("THERMO_SHORT"));
    }
    view.filters[2]->add_item(text("JOURNAL_ALL_DIFFICULTIES"));
    for (int level = 0; level < 3; ++level) {
        view.filters[2]->add_item(difficulty_name(static_cast<Difficulty>(level)));
    }
    view.filters[3]->add_item(text("JOURNAL_ALL_ASSISTANCE"));
    for (std::size_t index = 1; index < view.filters.size(); ++index) {
        view.filters[index]->select(0);
    }
    view.assistance_filters.push_back({});
    for (const auto& result : view.free) {
        const auto known = std::ranges::find_if(view.assistance_filters, [&](const auto& filter) {
            return filter.preset == result.preset && filter.assist == result.assist;
        });
        if (known != view.assistance_filters.end()) {
            continue;
        }
        view.assistance_filters.push_back({std::nullopt, result.preset, result.assist});
        const auto limit = [](int count) { return count < 0 ? String::utf8("∞") : number(count); };
        auto caption = assistance_name(result.preset) + String(" / ") +
            text("RECORD_CHECKS") + String(" ") + limit(result.assist.checks) + String(" / ") +
            text("RECORD_REVEALS") + String(" ") + limit(result.assist.reveals);
        if (result.preset == AssistPreset::Custom || result.assist != preset(result.preset)) {
            caption += String(" / ") + text("STATS_BLOCK") + String(" ") + text(result.assist.block_conflicts ? "YES" : "NO");
            caption += String(" / ") + text("STATS_MATCH") + String(" ") + text(result.assist.highlight ? "YES" : "NO");
        }
        view.filters[3]->add_item(caption);
    }

    view.scroll = memnew(ScrollContainer);
    view.scroll->set_horizontal_scroll_mode(ScrollContainer::SCROLL_MODE_DISABLED);
    view.scroll->set_vertical_scroll_mode(ScrollContainer::SCROLL_MODE_RESERVE);
    form_frame->add_child(view.scroll);
    view.list = memnew(VBoxContainer);
    view.list->set_h_size_flags(Control::SIZE_EXPAND_FILL);
    view.scroll->add_child(view.list);
    view.previous = classic_paper_button("JOURNAL_OLDER", Command::JournalOlder, "award/dark_action.svg", false, false);
    view.next = classic_paper_button("JOURNAL_NEWER", Command::JournalNewer, "award/dark_action.svg", false, false);
    select_journal_tab(0);
    view.tabs[0]->grab_focus();
}

void GrideliumApp::load_journal_overview(std::span<const campaign::Record> records) {
    auto& view = *player_journal;
    view.progress = campaign::Progress(records);
    struct Recent {
        std::optional<std::int64_t> completed;
        const campaign::Record* mission = nullptr;
        const AttemptResult* free = nullptr;
    };
    std::vector<Recent> recent;
    recent.reserve(records.size() + view.free.size());
    std::set<std::string_view> known_attempts;
    std::vector<AttemptResult> combined;
    combined.reserve(recent.capacity());
    for (const auto& record : records) {
        if (!known_attempts.insert(record.attempt_id).second) {
            continue;
        }
        ++view.mission_attempts[{record.mission_id, record.type}];
        combined.push_back({{}, record.difficulty, AssistPreset::Custom, record.assist, record.checks_used,
            record.reveals_used, record.elapsed_ms, record.completed_unix_ms, record.type});
        recent.push_back({record.completed_unix_ms, &record, nullptr});
    }
    for (const auto& result : view.free) {
        if (known_attempts.insert(result.attempt_id).second) {
            combined.push_back(result);
            recent.push_back({result.completed_unix_ms, nullptr, &result});
        }
    }
    view.overview = summarize_results(combined);
    const auto& chapters = campaign::chapters();
    view.chapters.resize(chapters.size());
    for (std::size_t index = 0; index < chapters.size(); ++index) {
        const auto& chapter = chapters[index];
        auto& tally = view.chapters[index];
        if (view.progress.unlocked(chapter)) {
            view.current_chapter = index;
        }
        tally.maximum = campaign::chapter_maximum(chapter);
        for (const auto& group : chapter.groups) {
            for (const auto& mission : group.missions) {
                ++tally.missions;
                const auto type = campaign::puzzle_type(mission.rules);
                if (type != PuzzleType::Classic && view.progress.best(mission.id, {}, PuzzleType::Classic)) {
                    ++tally.archived;
                }
                if (const auto found = view.mission_attempts.find({mission.id, type}); found != view.mission_attempts.end()) {
                    tally.attempts += found->second;
                }
                if (const auto* best = view.progress.best(mission.id, {}, type);
                    best && (!tally.best || campaign::better_record(*best, *tally.best))) {
                    tally.best = best;
                }
                if (const auto* record = view.progress.best(mission.id)) {
                    ++tally.cleared;
                    tally.points += record->points;
                    const auto medal = static_cast<std::size_t>(campaign::medal_for_points(record->points));
                    ++tally.medals[medal];
                    ++view.medals[medal];
                }
            }
        }
    }
    const auto recent_count = std::min<std::size_t>(8, recent.size());
    std::ranges::partial_sort(recent, recent.begin() + static_cast<std::ptrdiff_t>(recent_count),
        std::ranges::greater{}, &Recent::completed);
    for (std::size_t index = 0; index < recent_count; ++index) {
        const auto& item = recent[index];
        if (item.mission) {
            const auto& record = *item.mission;
            const auto* mission = campaign::find_mission(record.mission_id);
            const auto* chapter = campaign::chapter_for(record.mission_id);
            auto title = chapter_name(chapter->theme) + String::utf8(" · ") + (chapter->theme == campaign::Theme::Neon
                ? neon_mission_name(mission->number) : mission_name(mission->number));
            if (record.type != campaign::puzzle_type(mission->rules)) {
                title += String::utf8(" · ") + text("BUREAU_LEGACY");
            }
            view.recent.push_back({{title, campaign_preset_name(record.preset), duration(record.elapsed_ms),
                text("MISSION_POINTS").replace("{points}", number(record.points))}, campaign::medal_for_points(record.points),
                date(record.completed_unix_ms), chapter->theme});
        } else {
            const auto& result = *item.free;
            const auto title = (result.type != PuzzleType::Classic ? puzzle_type_name(result.type) : text("JOURNAL_FREE")) +
                String::utf8(" · ") + format_name(static_cast<Format>(result.size));
            view.recent.push_back({{title, difficulty_name(result.difficulty), duration(result.elapsed_ms), {}},
                {}, result.completed_unix_ms ? date(*result.completed_unix_ms) : text("STATS_IMPORTED")});
        }
    }
}

void GrideliumApp::select_journal_tab(int index) {
    auto& view = *player_journal;
    view.page = static_cast<JournalPage>(index);
    for (std::size_t item = 0; item < view.tabs.size(); ++item) {
        auto* tab = view.tabs[item];
        const bool active = static_cast<int>(item) == index;
        tab->set_pressed_no_signal(active);
        for (const auto* state : {"font_color", "font_hover_color", "font_pressed_color", "font_focus_color", "font_hover_pressed_color"}) {
            tab->add_theme_color_override(state, uses_neon_ui() ? Color{"fcf0ff"} : active ? moss : ivory);
        }
    }
    refresh_journal();
}

void GrideliumApp::select_journal_filter(int index, int filter) {
    auto& view = *player_journal;
    if (filter == 0) {
        view.chapter = static_cast<std::size_t>(index);
    } else {
        view.history_page = 0;
    }
    refresh_journal();
}

void GrideliumApp::turn_journal_history(int step) {
    auto& view = *player_journal;
    view.history_page = std::clamp(view.history_page + step, 0, view.history_pages - 1);
    refresh_journal();
}

void GrideliumApp::refresh_journal() {
    auto& view = *player_journal;
    view.rows.clear();
    view.notice = String{};
    view.headings = {};
    if (view.page == JournalPage::Overview) {
        view.rows = view.recent;
        if (view.rows.empty()) {
            view.notice = text("STATS_EMPTY");
        }
    } else if (view.page == JournalPage::Campaign) {
        if (view.campaign_missing) {
            view.notice = text("DATA_ERROR");
        } else {
            view.headings = {text("MISSION_DETAILS"), text("JOURNAL_ATTEMPTS"), text("RECORD_PRESET"),
                text("TIME"), text("CLASSIC_CHAPTER_POINTS")};
            const auto& chapter = campaign::chapters()[view.chapter];
            for (const auto& group : chapter.groups) {
                for (const auto& mission : group.missions) {
                    const auto type = campaign::puzzle_type(mission.rules);
                    const auto* best = view.progress.best(mission.id, {}, type);
                    const auto name = chapter.theme == campaign::Theme::Neon ? neon_mission_name(mission.number) : mission_name(mission.number);
                    const auto add_result = [&](const campaign::Record& result, const String& caption) {
                        const auto count = view.mission_attempts.at({mission.id, result.type});
                        view.rows.push_back({{caption, number(count), campaign_preset_name(result.preset),
                            duration(result.elapsed_ms), number(result.points)}, campaign::medal_for_points(result.points), caption,
                            chapter.theme});
                    };
                    if (best) {
                        add_result(*best, name);
                    } else {
                        const auto access = content_access() == campaign::ContentAccess::AllContent || view.progress.unlocked(mission.id);
                        const auto status = text(access ? "MISSION_AVAILABLE" : "MISSION_LOCKED");
                        view.rows.push_back({{name + String::utf8(" · ") + status, {}, {}, {}, {}}, {}, {}});
                    }
                    if (type != PuzzleType::Classic) {
                        if (const auto* archived = view.progress.best(mission.id, {}, PuzzleType::Classic)) {
                            add_result(*archived, name + String::utf8(" · ") + text("BUREAU_LEGACY"));
                        }
                    }
                }
            }
        }
    } else {
        const int size = view.filters[1]->get_selected();
        const int difficulty = view.filters[2]->get_selected();
        auto filter = view.assistance_filters[static_cast<std::size_t>(view.filters[3]->get_selected())];
        const int size_count = static_cast<int>(formats.size());
        if (size > 0 && size <= size_count) {
            filter.format = formats[static_cast<std::size_t>(size - 1)];
        } else if (size > size_count && size <= size_count + 2) {
            filter.format = Format::Classic;
            filter.type = size == size_count + 1 ? PuzzleType::Classic : PuzzleType::Killer;
        } else if (size >= size_count + 3) {
            filter.type = PuzzleType::Thermo;
            if (size > size_count + 3) {
                filter.format = formats[static_cast<std::size_t>(size - size_count - 4)];
            }
        }
        if (difficulty > 0) {
            filter.difficulty = static_cast<Difficulty>(difficulty - 1);
        }
        auto matched = filter_results(view.free, filter);
        view.free_summary = summarize_results(matched);
        view.distribution.fill(0);
        for (const auto& result : matched) {
            ++view.distribution[static_cast<std::size_t>(result.difficulty)];
        }
        view.history_pages = std::max(1, static_cast<int>((matched.size() + history_page_size - 1) / history_page_size));
        if (matched.empty()) {
            view.notice = text(view.free_missing ? "DATA_ERROR" : view.free.empty() ? "JOURNAL_FREE_EMPTY" : "STATS_NO_MATCH");
        } else {
            view.headings = {text("PUZZLE_FORMAT"), text("DIFFICULTY"), text("ASSISTANCE"), text("TIME"), text("JOURNAL_DATE")};
            const auto first = static_cast<std::size_t>(view.history_page) * history_page_size;
            for (std::size_t index = first; index < std::min(first + history_page_size, matched.size()); ++index) {
                const auto& result = matched[index];
                const auto completed = result.completed_unix_ms ? date(*result.completed_unix_ms) : text("STATS_IMPORTED");
                auto format = format_name(static_cast<Format>(result.size));
                if (result.type == PuzzleType::Killer) {
                    format = text("KILLER_SHORT") + String(" ") + format;
                } else if (result.type == PuzzleType::Thermo) {
                    format = text("THERMO_SHORT") + String(" ") + format;
                }
                view.rows.push_back({{format, difficulty_name(result.difficulty),
                    assistance_name(result.preset), duration(result.elapsed_ms), completed}, {}, {}});
            }
        }
    }
    layout_player_journal();
    view.scroll->set_v_scroll(0);
}

void GrideliumApp::layout_player_journal() {
    const auto layout = classic_paper_layout();
    const auto& view = *player_journal;
    const bool overview = view.page == JournalPage::Overview;
    const bool campaign_page = view.page == JournalPage::Campaign;
    const bool bureau = uses_bureau_ui();
    const float page_inset = bureau ? 42.0f : 0.0f;
    form_frame->set_size(get_size());
    const auto place = [&](Control* item, float x, float y, float width, float height) {
        place_classic_paper_control(item, layout.rect(x, y, width, height));
    };
    place(view.back, bureau ? 220 : 60, 9, bureau ? 80 : 74, bureau ? 59 : 74);
    place(view.home, bureau ? 318 : 151, 9, bureau ? 80 : 74, bureau ? 59 : 74);
    for (std::size_t index = 0; index < view.tabs.size(); ++index) {
        auto* tab = view.tabs[index];
        place(tab, 392 + 302 * index, bureau ? 150 : 88, 299, 70);
        tab->add_theme_font_size_override("font_size", layout.font(index == 2 ? 30 : 34));
    }
    view.filters[0]->set_visible(campaign_page);
    place(view.filters[0], 627 + page_inset, 250, 342, 52);
    constexpr std::array filter_lefts{627.0f, 876.0f, 1126.0f};
    constexpr std::array filter_widths{239.0f, 240.0f, 315.0f};
    for (std::size_t index = 1; index < view.filters.size(); ++index) {
        auto* item = view.filters[index];
        item->set_visible(!overview && !campaign_page);
        place(item, filter_lefts[index - 1] + page_inset - index * page_inset / 3, 250,
            filter_widths[index - 1] - page_inset / 3, 52);
        item->add_theme_font_size_override("font_size", layout.font(22));
        item->set_tooltip_text(item->get_text());
    }
    view.filters[0]->add_theme_font_size_override("font_size", layout.font(26));
    const bool paging = !overview && !campaign_page && view.history_pages > 1;
    view.previous->set_visible(paging);
    view.next->set_visible(paging);
    view.previous->set_disabled(view.history_page + 1 >= view.history_pages);
    view.next->set_disabled(view.history_page == 0);
    place(view.next, 926, 843, 152, 35);
    place(view.previous, 1297, 843, 151, 35);
    view.previous->add_theme_font_size_override("font_size", layout.font(19));
    view.next->add_theme_font_size_override("font_size", layout.font(19));
    const float top = overview ? 743.0f : campaign_page ? 648.0f : 665.0f;
    const float bottom = paging ? (bureau ? 802.0f : 817.0f) : bureau ? 823.0f : 868.0f;
    if (overview && uses_neon_ui()) {
        place(view.scroll, 78, 570, 770, 292);
    } else {
        place(view.scroll, 626 + page_inset, top, 832 - page_inset, bottom - top);
    }
    render_journal_rows();
    queue_redraw();
}

void GrideliumApp::render_journal_rows() {
    const auto layout = classic_paper_layout();
    auto& view = *player_journal;
    while (view.list->get_child_count()) {
        auto* child = view.list->get_child(0);
        view.list->remove_child(child);
        child->queue_free();
    }
    const bool overview = view.page == JournalPage::Overview;
    const bool free = view.page == JournalPage::Free;
    const bool neon = uses_neon_ui();
    view.list->add_theme_constant_override("separation", layout.font(10) / 2);
    const auto make_row = [&](const JournalRow& values, bool heading) {
        const auto height = layout.scale * (heading ? 36.0f : overview ? 65.0f : 46.0f);
        auto* panel = memnew(PanelContainer);
        panel->set_custom_minimum_size({0, height});
        Ref<StyleBoxFlat> style;
        style.instantiate();
        style->set_bg_color(heading ? Color(0, 0, 0, 0) :
            neon ? Color{"241439"} : Color(1.0f, 0.95f, 0.83f, 0.37f));
        if (!heading) {
            style->set_border_color(neon ? Color{"643781"} : Color{"bd9b70"});
            style->set_border_width_all(1);
        }
        style->set_corner_radius_all(7);
        style->set_content_margin(SIDE_LEFT, 10 * layout.scale);
        style->set_content_margin(SIDE_RIGHT, 10 * layout.scale);
        panel->add_theme_stylebox_override("panel", style);
        panel->set_tooltip_text(values.tooltip);
        view.list->add_child(panel);
        auto* row = memnew(HBoxContainer);
        row->add_theme_constant_override("separation", layout.font(13) / 2);
        panel->add_child(row);
        if (!free) {
            auto* slot = memnew(Control);
            slot->set_mouse_filter(MOUSE_FILTER_IGNORE);
            const Vector2 slot_size(51 * layout.scale, height);
            slot->set_custom_minimum_size(slot_size);
            row->add_child(slot);
            if (values.medal) {
                const auto& texture = chapter_medal(values.theme, *values.medal);
                if (texture.is_valid()) {
                    const auto size = texture->get_size();
                    const auto extent = size * std::min(slot_size.x / size.x, (height - 7 * layout.scale) / size.y);
                    auto* badge = memnew(PanelContainer);
                    badge->set_mouse_filter(MOUSE_FILTER_IGNORE);
                    badge->add_theme_stylebox_override("panel", tab_surface(texture, Color{"ffffff"}));
                    slot->add_child(badge);
                    badge->set_position((slot_size - extent) * 0.5f);
                    badge->set_size(extent);
                }
            }
        }
        const std::array<float, 5> ratios = overview ? (neon ? std::array{2.95f, 1.86f, 0.84f, 1.07f, 0.0f} :
            std::array{3.5f, 1.15f, 0.95f, 1.12f, 0.0f}) :
            free ? std::array{1.0f, 1.12f, 1.25f, 1.0f, 1.34f} : std::array{2.35f, 1.0f, 1.2f, 0.85f, 0.9f};
        for (std::size_t index = 0; index < (overview ? 4 : 5); ++index) {
            auto* cell = memnew(Label);
            cell->set_text(values.fields[index]);
            cell->set_clip_text(true);
            cell->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
            cell->set_horizontal_alignment(index == 0 ? HORIZONTAL_ALIGNMENT_LEFT : HORIZONTAL_ALIGNMENT_CENTER);
            cell->set_vertical_alignment(VERTICAL_ALIGNMENT_CENTER);
            cell->set_h_size_flags(Control::SIZE_EXPAND_FILL);
            cell->set_stretch_ratio(ratios[index]);
            cell->add_theme_font_override("font", neon ? ui_theme->get_default_font() : uses_bureau_ui() ? bureau_font(heading) :
                heading ? classic_bold : classic_regular_numerals);
            const int font_size = heading ? 21 : overview && index == 0 ? 27 : neon && overview && index == 1 ? 21 : 23;
            cell->add_theme_font_size_override("font_size", layout.font(font_size));
            cell->add_theme_color_override("font_color", neon ? Color{"f5e6ff"} : heading ? moss : ink);
            row->add_child(cell);
        }
    };
    if (!view.headings[0].is_empty()) {
        make_row({view.headings, {}, {}}, true);
    }
    if (!view.notice.is_empty()) {
        auto* empty = label(view.list, view.notice, layout.font(24), true);
        empty->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_CENTER);
        empty->set_vertical_alignment(VERTICAL_ALIGNMENT_CENTER);
        empty->set_custom_minimum_size({0, 69 * layout.scale});
        empty->add_theme_font_override("font", neon ? ui_theme->get_default_font() : classic_italic);
        empty->add_theme_color_override("font_color", neon ? Color{"d8c0e9"} : quiet);
    }
    for (const auto& row : view.rows) {
        make_row(row, false);
    }
}

void GrideliumApp::draw_player_journal() {
    const bool bureau = uses_bureau_ui();
    const bool neon = uses_neon_ui();
    if (neon) {
        draw_neon_background();
    } else {
        draw_classic_paper(bureau ? bureau_art(BureauArt::Journal) : journal_desk);
    }
    const auto layout = classic_paper_layout();
    const auto& view = *player_journal;
    if (neon && view.page == JournalPage::Overview) {
        const auto font = ui_theme->get_default_font();
        const Color text_color{"f8edfc"}, muted{"d6b9e5"}, line_color{"7844a0"}, bar_color{"64d9f0"};
        const auto write = [&](const String& value, float x, float y, float w, float h, float size,
                               HorizontalAlignment align = HORIZONTAL_ALIGNMENT_LEFT) {
            classic_fitted_text(value, layout.rect(x, y, w, h), layout.font(size), text_color, font, align);
        };
        write(text("STATISTICS"), 494, 5, 712, 74, 59, HORIZONTAL_ALIGNMENT_CENTER);
        for (const auto& panel : {layout.rect(55, 190, 797, 295), layout.rect(877, 190, 738, 295),
                                  layout.rect(55, 505, 797, 379), layout.rect(877, 505, 738, 379)}) {
            draw_neon_panel(panel, Color{"1a102e"}, line_color, 18 * layout.scale);
        }
        write(view.name, 86, 212, 730, 60, 48);
        const std::array values{number(view.overview.solved), number(view.progress.total()), duration(view.overview.total_elapsed_ms)};
        constexpr std::array labels{"STATS_SOLVED", "CLASSIC_CHAPTER_POINTS", "STATS_TOTAL"};
        for (std::size_t i = 0; i < values.size(); ++i) {
            const float y = 289 + i * 54;
            draw_neon_panel(layout.rect(88, y, 727, 44), Color{"21163c"}, line_color, 8 * layout.scale);
            write(text(labels[i]), 104, y, 489, 44, 27);
            write(values[i], 602, y, 195, 44, 28, HORIZONTAL_ALIGNMENT_RIGHT);
        }
        write(text("JOURNAL_AWARDS"), 908, 207, 672, 57, 35);
        for (std::size_t i = 0; i < view.medals.size(); ++i) {
            const auto& medal = neon_medal(static_cast<campaign::Medal>(i));
            const float x = 907 + i * 170;
            if (medal.is_valid()) {
                draw_texture_rect(medal, layout.rect(x + 28, 278, 104, 104), false,
                    Color(1, 1, 1, view.medals[i] ? 1.0f : 0.38f));
            }
            write(text(medal_names[i]), x, 388, 163, 33, 24, HORIZONTAL_ALIGNMENT_CENTER);
            write(number(view.medals[i]), x, 424, 163, 39, 30, HORIZONTAL_ALIGNMENT_CENTER);
        }
        write(text("STATS_RECENT"), 87, 519, 726, 47, 34);
        write(text("RECORD_CAMPAIGN"), 910, 519, 675, 47, 34);
        if (view.campaign_missing) {
            write(text("JOURNAL_CAMPAIGN_UNAVAILABLE"), 910, 585, 670, 52, 28);
        } else {
            for (std::size_t i = 0; i < view.chapters.size(); ++i) {
                const float y = 592 + 64 * i;
                const auto& tally = view.chapters[i];
                const auto theme = campaign::chapters()[i].theme;
                write(chapter_name(theme), 911, y, 264, 42, 28);
                const auto track = layout.rect(1191, y + 15, 275, 12);
                draw_rect(track, Color{"4c3364"});
                const float ratio = tally.maximum ? tally.points / static_cast<float>(tally.maximum) : 0;
                if (ratio > 0) {
                    draw_rect(Rect2(track.position, Vector2(track.size.x * ratio, track.size.y)), bar_color);
                }
                classic_fitted_text(number(tally.cleared) + "/" + number(tally.missions), layout.rect(1484, y, 95, 42),
                    layout.font(26), muted, font, HORIZONTAL_ALIGNMENT_RIGHT);
            }
        }
        return;
    }
    if (neon) {
        draw_neon_panel(layout.rect(154, 192, 420, 687), Color{"190f2b"}, Color{"9d50c7"}, 19 * layout.scale);
        draw_neon_panel(layout.rect(606, 192, 878, 687), Color{"190f2b"}, Color{"9d50c7"}, 19 * layout.scale);
    }
    // Переплёт КБ шире. Правая страница начинается после металлических колец.
    const auto page_x = [bureau](float x) {
        return bureau && x >= 626 ? x + (1460 - x) * 0.055f : x;
    };
    const auto say = [&](const String& value, float x, float y, float w, float h, float size, Color color,
                         const Ref<Font>& font, HorizontalAlignment align = HORIZONTAL_ALIGNMENT_CENTER) {
        const auto tone = neon ? (color == quiet || color == moss ? Color{"dcbdef"} : Color{"fbf2ff"}) : color;
        classic_fitted_text(value, layout.rect(page_x(x), y, x >= 626 ? page_x(x + w) - page_x(x) : w, h), layout.font(size), tone,
            neon ? ui_theme->get_default_font() : bureau ? bureau_font(font == classic_bold || font == classic_numerals) : font, align);
    };
    const auto rule = [&](float left, float right, float y, Color color) {
        const auto line = layout.rect(page_x(left), y, page_x(right) - page_x(left), 0);
        draw_line(line.position, line.get_end(), neon ? Color{"69378e"} : color, std::max(1.0f, layout.scale), true);
    };
    const auto medal = [&](campaign::Theme theme, std::size_t index, Rect2 box, bool earned) {
        const auto& art = chapter_medal(theme, static_cast<campaign::Medal>(index));
        if (art.is_valid()) {
            const auto size = art->get_size();
            const auto extent = size * std::min(box.size.x / size.x, box.size.y / size.y);
            draw_texture_rect(art, Rect2(box.get_center() - extent * 0.5f, extent), false, Color(1, 1, 1, earned ? 1.0f : 0.30f));
        }
    };
    const auto heading = [&](const char* key, float y) {
        say(text(key), 638, y, 793, 47, 34, moss, classic_bold, HORIZONTAL_ALIGNMENT_LEFT);
    };
    const auto medals = [&](campaign::Theme theme, const std::array<int, 4>& counts, float y, bool compact) {
        const float height = compact ? bureau ? 54.0f : 70.0f : 121.0f;
        for (std::size_t index = 0; index < counts.size(); ++index) {
            const float x = 637 + 198 * index;
            medal(theme, index, layout.rect(page_x(x + 34), y, 130, height), counts[index] != 0);
            say(text(medal_names[index]), x, y + height + 2, 198, 30, compact ? 21 : 26, ink, classic_bold);
            say(number(counts[index]), x, y + height + 30, 198, compact && bureau ? 29 : 40,
                compact ? 31 : 40, ink, classic_numerals);
        }
    };

    if (bureau) {
        bureau_sprite(BureauArt::Header, layout.rect(201, 0, 1283, 76));
        bureau_header(chapter_name(campaign::Theme::Blueprint), 451, 982);
        say(text("STATISTICS"), 488, 76, 705, 68, 59, ivory, classic_bold);
        draw_style_box(bureau_control_style(BureauFinish::Nickel), layout.rect(223, 272, 344, 82));
    } else if (neon) {
        say(text("STATISTICS"), 497, 5, 700, 75, 61, ivory, classic_bold);
        say(chapter_name(campaign::Theme::Neon).to_upper(), 194, 196, 334, 67, 47, ivory, classic_bold);
    } else {
        say(text("STATISTICS"), 495, 1, 700, 76, 67, ivory, classic_bold);
        rule(414, 517, 47, brass);
        rule(1170, 1273, 47, brass);
        say(text("GAME_TITLE"), 194, 196, 334, 67, 47, ivory, classic_bold);
    }
    if (!bureau && !neon && journal_nameplate.is_valid()) {
        draw_texture_rect(journal_nameplate, layout.rect(208, 276, 314, 73), false);
    }
    say(view.name, bureau ? 257 : 240, 281, bureau ? 275 : 251, 58, 47, ink, classic_bold);
    if (bureau) {
        bureau_drawing(layout.rect(264, 374, 254, 170), true);
    } else {
        const auto top_medal = std::ranges::find_if(view.medals | std::views::reverse, [](int count) { return count != 0; });
        if (top_medal != (view.medals | std::views::reverse).end()) {
            medal(neon ? campaign::Theme::Neon : campaign::Theme::Classic,
                static_cast<std::size_t>(top_medal.base() - view.medals.begin() - 1),
                layout.rect(265, 362, 200, 162), true);
        } else {
            say(text(view.campaign_missing ? "DATA_ERROR" : "JOURNAL_NO_MEDALS"), 189, 383, 347, 106, 27, ivory, classic_italic);
        }
    }
    const std::array totals{number(view.overview.solved), duration(view.overview.total_elapsed_ms),
        number(view.overview.checks_used), number(view.overview.reveals_used)};
    constexpr std::array captions{"STATS_SOLVED", "STATS_TOTAL", "RECORD_CHECKS", "RECORD_REVEALS"};
    rule(191, 528, 544, brass);
    for (std::size_t index = 0; index < totals.size(); ++index) {
        const float y = 552 + 65 * index;
        say(text(captions[index]), 193, y, 207, 60, 33, ivory, classic_bold, HORIZONTAL_ALIGNMENT_LEFT);
        say(totals[index], 404, y, 124, 60, 45, ivory, classic_numerals, HORIZONTAL_ALIGNMENT_RIGHT);
        rule(191, 528, y + 62, brass.darkened(0.20f));
    }
    if (view.free_missing || view.campaign_missing) {
        say(text("JOURNAL_PARTIAL"), 190, 823, 338, 36, 19, ivory, classic_font);
    }

    if (view.page != JournalPage::Free) {
        const bool overview = view.page == JournalPage::Overview;
        const auto index = overview ? view.current_chapter : view.chapter;
        const auto& tally = view.chapters[index];
        const auto& chapter = campaign::chapters()[index];
        const float y = overview ? 247.0f : 311.0f;
        if (!view.campaign_missing) {
            heading("JOURNAL_CHAPTER_PROGRESS", y);
            say(number(tally.points) + " / " + number(tally.maximum), 1112, y, 320, 47, 40, ink,
                classic_numerals, HORIZONTAL_ALIGNMENT_RIGHT);
            const auto bar = layout.rect(page_x(639), y + 67, page_x(1432) - page_x(639), 29);
            fill_panel(bar, neon ? Color{"38234f"} : bureau ? Color{"486278"} : Color{"a77b43"},
                neon ? Color{"995bbb"} : bureau ? ink : Color{"775128"}, layout.font(13));
            const auto inside = bar.grow(-4 * layout.scale);
            fill_panel(inside, neon ? Color{"251b39"} : bureau ? Color{"b7cccf"} : Color{"b79a70"},
                neon ? Color{"4b345e"} : bureau ? ink : Color{"62401e"}, layout.font(10));
            if (tally.points > 0) {
                const auto fill = Rect2(inside.position, Vector2(inside.size.x * tally.points / tally.maximum, inside.size.y));
                fill_panel(fill, neon ? Color{"64dff4"} : bureau ? Color{"2594af"} : Color{"46542b"},
                    neon ? Color{"a9f7ff"} : bureau ? ink : Color{"38401c"}, layout.font(8));
            }
            const auto missions = text("JOURNAL_MISSION_COUNT").replace("{done}", number(tally.cleared)).replace("{total}", number(tally.missions));
            say(chapter_name(chapter.theme) + String::utf8(" · ") + missions, 641, y + 108, 786, 42, 28,
                quiet, classic_italic, HORIZONTAL_ALIGNMENT_LEFT);
        } else {
            say(text("JOURNAL_CAMPAIGN_UNAVAILABLE"), 640, y, 792, 80, 26, quiet, classic_italic);
        }
        if (overview) {
            heading("JOURNAL_AWARDS", 413);
            rule(820, 1431, 443, brass);
            if (!view.campaign_missing) {
                medals(ui_theme_context(), view.medals, 470, false);
            }
            heading("STATS_RECENT", 685);
            rule(1068, 1431, 716, brass);
        } else if (!view.campaign_missing) {
            const auto attempts = text("JOURNAL_ATTEMPT_TOTAL").replace("{count}", number(tally.attempts));
            const auto best = tally.best ? text("MISSION_BEST").replace("{points}", number(tally.best->points)) : text("PREPARATION_NO_RESULT");
            say(attempts, 640, 467, 355, 36, 26, moss, classic_bold, HORIZONTAL_ALIGNMENT_LEFT);
            say(best, 1000, 467, 430, 36, 26, moss, classic_bold, HORIZONTAL_ALIGNMENT_RIGHT);
            medals(chapter.theme, tally.medals, 507, true);
            String achievement;
            if (tally.cleared == tally.missions) {
                achievement = text("JOURNAL_CHAPTER_COMPLETE");
            }
            if (chapter.theme != campaign::Theme::Classic && view.progress.theme_unlocked(chapter.theme)) {
                if (!achievement.is_empty()) {
                    achievement += String::utf8(" · ");
                }
                achievement += text("JOURNAL_THEME_EARNED");
            }
            if (tally.archived) {
                if (!achievement.is_empty()) {
                    achievement += String::utf8(" · ");
                }
                achievement += text("BUREAU_ARCHIVED_COUNT").replace("{count}", number(tally.archived));
            }
            say(achievement, 640, 622, 790, 24, 20, quiet, classic_italic, HORIZONTAL_ALIGNMENT_LEFT);
        }
        return;
    }

    const auto dash = String::utf8("—");
    const auto& summary = view.free_summary;
    const std::array values{
        number(summary.solved), duration(summary.total_elapsed_ms),
        summary.average_elapsed_ms ? duration(*summary.average_elapsed_ms) : dash,
        summary.best_elapsed_ms ? duration(*summary.best_elapsed_ms) : dash
    };
    constexpr std::array metrics{"STATS_SOLVED", "STATS_TOTAL", "STATS_AVERAGE", "STATS_BEST"};
    for (std::size_t index = 0; index < metrics.size(); ++index) {
        const float x = 635 + index * 202;
        say(text(metrics[index]), x, 319, 192, 37, 25, moss, classic_bold);
        say(view.free_missing ? dash : values[index], x, 355, 192, 55, 45, ink, classic_numerals);
    }
    if (summary.solved != 0 && !summary.best_elapsed_ms) {
        say(text("STATS_COMPARABLE"), 638, 415, 795, 34, 20, quiet, classic_italic);
    }
    heading("JOURNAL_DISTRIBUTION", 451);
    const auto peak = std::ranges::max(view.distribution);
    for (std::size_t index = 0; index < view.distribution.size(); ++index) {
        const float y = 505 + 36 * index;
        say(difficulty_name(static_cast<Difficulty>(index)), 642, y, 135, 32, 23, ink, classic_font, HORIZONTAL_ALIGNMENT_LEFT);
        const auto bar = layout.rect(page_x(784), y + 9, page_x(1358) - page_x(784), 14);
        fill_panel(bar, neon ? Color{"322443"} : Color{"d6bb92"}, neon ? Color{"7f459f"} : Color{"ba9460"}, layout.font(6));
        if (view.distribution[index] != 0) {
            fill_panel(Rect2(bar.position, Vector2(bar.size.x * view.distribution[index] / peak, bar.size.y)),
                neon ? Color{"63cbec"} : Color{"657144"}, neon ? Color{"8ee8ff"} : Color{"485127"}, layout.font(6));
        }
        say(view.free_missing ? dash : number(view.distribution[index]), 1368, y, 65, 32, 24, ink,
            classic_numerals, HORIZONTAL_ALIGNMENT_RIGHT);
    }
    heading("JOURNAL_HISTORY", 613);
    if (!view.free_missing) {
        const auto usage = text("RECORD_CHECKS") + String(" ") + number(summary.checks_used) + String::utf8(" · ") +
            text("RECORD_REVEALS") + String(" ") + number(summary.reveals_used);
        say(usage, 1034, 619, 397, 37, 22, quiet, classic_regular_numerals, HORIZONTAL_ALIGNMENT_RIGHT);
    }
    if (view.history_pages > 1) {
        say(number(view.history_page + 1) + " / " + number(view.history_pages), 1097, 842, 183, 36, 24, ink, classic_numerals);
    }
}

} // namespace gridelium::presentation
