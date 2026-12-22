#include "app.hpp"

#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/option_button.hpp>
#include <godot_cpp/classes/v_box_container.hpp>

#include <algorithm>
#include <array>
#include <ctime>
#include <limits>
#include <utility>

using namespace godot;

namespace gridelium::presentation {
namespace {

std::string profile_utf8(const String& value) {
    const auto utf8 = value.strip_edges().utf8();
    return std::string(utf8.get_data(), static_cast<std::size_t>(utf8.length()));
}

String from_utf8(const std::string& value) {
    return String::utf8(value.data(), static_cast<std::int64_t>(value.size()));
}

String duration_text(std::int64_t ms) {
    const auto elapsed = ms / 1000;
    const auto hours = elapsed / 3600;
    auto minutes = String::num_int64((elapsed / 60) % 60).pad_zeros(2);
    const auto seconds = String::num_int64(elapsed % 60).pad_zeros(2);
    if (hours != 0) {
        minutes = String::num_int64(hours) + String(":") + minutes;
    }
    return minutes + String(":") + seconds;
}

String date_text(std::int64_t unix_ms) {
    if (unix_ms < 0 || unix_ms / 1000 > std::numeric_limits<std::time_t>::max()) {
        return {};
    }
    const auto seconds = static_cast<std::time_t>(unix_ms / 1000);
    std::tm date{};
#ifdef _WIN32
    if (localtime_s(&date, &seconds) != 0) {
#else
    if (!localtime_r(&seconds, &date)) {
#endif
        return {};
    }
    return String::num_int64(date.tm_mday).pad_zeros(2) + String(".") +
        String::num_int64(date.tm_mon + 1).pad_zeros(2) + String(".") +
        String::num_int64(date.tm_year + 1900);
}

const char* name_error(const std::error_code& error) {
    if (error == std::errc::invalid_argument) {
        return "PROFILE_NAME_INVALID";
    }
    if (error == std::errc::file_exists) {
        return "PROFILE_NAME_DUPLICATE";
    }
    return "SAVE_ERROR";
}

} // namespace

void GrideliumApp::apply_profile(PlayerPreferences preferences, std::optional<ActiveAttempt> loaded) {
    player_preferences_data = preferences;
    settings.russian = preferences.russian;
    settings.drag_digits = preferences.drag_digits;
    settings.sound = preferences.sound;
    loaded_profile_id = player_store->active_id();
    suspended_free.reset();
    playing_mission_id.clear();
    playing_preset.reset();
    tutorial_playing = false;
    mission_result.reset();
    mission_previous_best.reset();
    selected_chapter_id.clear();
    selected_mission_id.clear();
    if (loaded) {
        attempt_id = std::move(loaded->id);
        session.emplace(std::move(loaded->session));
    } else {
        attempt_id.clear();
        session.reset();
    }
    pending_finish = false;
    completion_time_ms.reset();
    pending_puzzle.reset();
    reset_workshop();
    if (generation) {
        generation->worker.request_stop();
    }
    selected = 0;
    pencil = false;
    board_zoom = 1.0f;
    board_offset = {};
    effect_until_ms = 0;
    incorrect_until_ms = 0;
    change_language();
}

void GrideliumApp::profiles_form() {
    column = new_column(510);
    profile_option = nullptr;
    profile_name = nullptr;
    if (!player_store) {
        button(column, "QUIT", Command::Quit);
        return;
    }
    const auto& players = player_store->profiles();
    if (players.empty() && !profile_name_action) {
        profile_name_action = Command::ProfileCreate;
    }
    if (profile_name_action) {
        const bool rename = *profile_name_action == Command::ProfileRename;
        const auto chosen = std::ranges::find(players, chosen_profile_id, &Profile::id);
        const auto initial = rename && chosen != players.end() ? from_utf8(chosen->name)
            : players.empty() ? text("DEFAULT_PLAYER") : String{};
        label(column, text(rename ? "PROFILE_RENAME" : "PROFILE_CREATE"), 26);
        profile_name = field(column, "PROFILE_NAME", initial, 48);
        profile_name->connect("text_submitted", callable_mp(this, &GrideliumApp::submit_profile_name));
        button(column, rename ? "PROFILE_SAVE" : "PROFILE_CREATE", Command::ProfileSaveName, true);
        button(column, players.empty() ? "QUIT" : "CANCEL", players.empty() ? Command::Quit : Command::ProfileCancelName);
        profile_name->grab_focus();
        profile_name->select_all();
        return;
    }
    profile_option = options(column, "PROFILE_CHOOSE");
    profile_option->set_clip_text(true);
    const std::string selection = chosen_profile_id.empty() ? player_store->active_id() : chosen_profile_id;
    for (const auto& player : players) {
        auto title = from_utf8(player.name);
        if (player.id == player_store->active_id()) {
            title += String("  /  ") + text("PROFILE_CURRENT");
        }
        profile_option->add_item(title);
        if (player.id == selection) {
            profile_option->select(profile_option->get_item_count() - 1);
        }
    }
    button(column, "PROFILE_USE", Command::ProfileUse, true);
    button(column, "PROFILE_CREATE", Command::ProfileCreate);
    button(column, "PROFILE_RENAME", Command::ProfileRename);
    button(column, "PROFILE_DELETE", Command::ProfileDelete);
    button(column, loaded_profile_id.empty() ? "QUIT" : "MENU",
        loaded_profile_id.empty() ? Command::Quit : Command::Menu);
    profile_option->grab_focus();
}

void GrideliumApp::submit_profile_name(const String&) {
    manage_profile(Command::ProfileSaveName);
}

void GrideliumApp::manage_profile(Command command) {
    if (!player_store) {
        return;
    }
    if (profile_option) {
        const auto index = profile_option->get_selected();
        const auto& players = player_store->profiles();
        if (index >= 0 && static_cast<std::size_t>(index) < players.size()) {
            chosen_profile_id = players[static_cast<std::size_t>(index)].id;
        }
    }
    switch (command) {
    case Command::ProfileCreate:
    case Command::ProfileRename:
        profile_name_action = command;
        show(Screen::Profiles);
        break;
    case Command::ProfileCancelName:
        profile_name_action.reset();
        show(Screen::Profiles);
        break;
    case Command::ProfileSaveName: {
        if (!profile_name_action || !profile_name) {
            return;
        }
        const auto name = profile_utf8(profile_name->get_text());
        if (*profile_name_action == Command::ProfileRename) {
            const auto updated = player_store->rename(chosen_profile_id, name);
            if (!updated) {
                notify_message(name_error(updated.error()));
                return;
            }
            profile_name_action.reset();
            show(Screen::Profiles);
        } else {
            const auto created = player_store->create(name);
            if (!created) {
                notify_message(name_error(created.error()));
                return;
            }
            profile_name_action.reset();
            chosen_profile_id = created->id;
            show(Screen::Profiles);
            select_profile(created->id);
        }
        break;
    }
    case Command::ProfileUse:
        if (!chosen_profile_id.empty()) {
            select_profile(chosen_profile_id);
        }
        break;
    case Command::ProfileDelete: {
        const auto& players = player_store->profiles();
        const auto chosen = std::ranges::find(players, chosen_profile_id, &Profile::id);
        if (chosen == players.end()) {
            return;
        }
        const auto id = chosen->id;
        const auto message = text("PROFILE_DELETE_CONFIRM").replace("{name}", from_utf8(chosen->name));
        open_confirmation(message, false, text("PROFILE_DELETE"), [this, id] {
            const bool was_active = player_store->active_id() == id;
            if (!player_store->erase(id)) {
                notify_message("SAVE_ERROR");
                return;
            }
            if (was_active) {
                apply_profile(PlayerPreferences{}, std::nullopt);
            }
            chosen_profile_id.clear();
            show(Screen::Profiles);
        });
        break;
    }
    default:
        break;
    }
}

void GrideliumApp::select_profile(const std::string& id, bool discard_unsaved) {
    if (!player_store) {
        return;
    }
    if (id == loaded_profile_id) {
        show(Screen::Menu);
        return;
    }
    const auto preferences = player_store->player_preferences(id);
    auto attempt = player_store->load_attempt(id);
    if (!preferences || !attempt) {
        notify_message("DATA_ERROR");
        return;
    }
    if (session && !session->paused() && !session->won()) {
        session->pause(now_ms());
    }
    if (!discard_unsaved && !persist()) {
        open_confirmation(text("PROFILE_SWITCH_WITHOUT_SAVE"), false, text("PROFILE_USE"),
            [this, id] { select_profile(id, true); });
        return;
    }
    if (!player_store->activate(id)) {
        notify_message("SAVE_ERROR");
        return;
    }
    apply_profile(*preferences, std::move(*attempt));
    show(Screen::Menu);
}

void GrideliumApp::statistics_form() {
    column = new_column(640, false, true);
    player_results.clear();
    assistance_filters.clear();
    if (!player_store) {
        button(form_actions, "MENU", Command::Menu);
        return;
    }
    auto results = player_store->history();
    if (!results) {
        label(column, text("DATA_ERROR"), 21);
        button(form_actions, "MENU", Command::Menu);
        return;
    }
    player_results = std::move(*results);
    if (player_results.empty()) {
        label(column, text("STATS_EMPTY"), 23);
        button(form_actions, "MENU", Command::Menu);
        return;
    }

    auto* by_format = options(column, "PUZZLE_FORMAT");
    by_format->add_item(text("STATS_ALL_FORMATS"));
    for (const auto format : {Format::Classic, Format::Large, Format::ExtraLarge}) {
        by_format->add_item(format_name(format));
    }
    by_format->select(format_filter);
    by_format->connect("item_selected", callable_mp(this, &GrideliumApp::select_statistics_filter).bind(2));

    auto* by_difficulty = options(column, "DIFFICULTY");
    by_difficulty->add_item(text("FILTER_ALL"));
    for (const auto difficulty : {Difficulty::Easy, Difficulty::Medium, Difficulty::Hard}) {
        by_difficulty->add_item(difficulty_name(difficulty));
    }
    by_difficulty->select(difficulty_filter);
    by_difficulty->connect("item_selected", callable_mp(this, &GrideliumApp::select_statistics_filter).bind(0));

    auto* by_assist = options(column, "ASSISTANCE");
    by_assist->set_clip_text(true);
    by_assist->add_item(text("FILTER_ALL"));
    assistance_filters.push_back({});
    for (const auto& result : player_results) {
        const auto matching = std::ranges::find_if(assistance_filters, [&](const auto& filter) {
            return filter.preset == result.preset && filter.assist == result.assist;
        });
        if (matching != assistance_filters.end()) {
            continue;
        }
        assistance_filters.push_back({std::nullopt, result.preset, result.assist});
        const auto value = [](int limit) {
            return limit < 0 ? String::utf8("∞") : String::num_int64(limit);
        };
        auto title = assistance_name(result.preset);
        title += String("  /  ") + text("CHECK") + String(" ") + value(result.assist.checks);
        title += String("  /  ") + text("REVEAL") + String(" ") + value(result.assist.reveals);
        if (result.preset == AssistPreset::Custom || result.assist != preset(result.preset)) {
            title += String("  /  ") + text("STATS_BLOCK") + String(" ") + text(result.assist.block_conflicts ? "YES" : "NO");
            title += String("  /  ") + text("STATS_MATCH") + String(" ") + text(result.assist.highlight ? "YES" : "NO");
        }
        by_assist->add_item(title);
    }
    by_assist->select(assistance_filter);
    by_assist->connect("item_selected", callable_mp(this, &GrideliumApp::select_statistics_filter).bind(1));
    statistics_body = memnew(VBoxContainer);
    statistics_body->add_theme_constant_override("separation", 8);
    column->add_child(statistics_body);
    button(form_actions, "MENU", Command::Menu);
    refresh_statistics();
    by_difficulty->grab_focus();
}

void GrideliumApp::select_statistics_filter(int index, int filter) {
    switch (filter) {
    case 0: difficulty_filter = index; break;
    case 1: assistance_filter = index; break;
    case 2: format_filter = index; break;
    }
    refresh_statistics();
}

void GrideliumApp::refresh_statistics() {
    while (statistics_body->get_child_count() != 0) {
        auto* old = statistics_body->get_child(0);
        statistics_body->remove_child(old);
        old->queue_free();
    }
    auto filters = assistance_filters[static_cast<std::size_t>(assistance_filter)];
    constexpr std::array formats{Format::Classic, Format::Large, Format::ExtraLarge};
    if (format_filter > 0 && std::cmp_less_equal(format_filter, formats.size())) {
        filters.format = formats[format_filter - 1];
    }
    if (difficulty_filter > 0) {
        filters.difficulty = static_cast<Difficulty>(difficulty_filter - 1);
    }
    const auto matched = filter_results(player_results, filters);
    const auto summary = summarize_results(matched);
    if (matched.empty()) {
        label(statistics_body, text("STATS_NO_MATCH"), 21, true);
        return;
    }
    auto* metrics = memnew(HBoxContainer);
    metrics->add_theme_constant_override("separation", 12);
    statistics_body->add_child(metrics);
    const auto metric = [&](const char* title, const String& value) {
        auto* item = memnew(VBoxContainer);
        item->set_h_size_flags(Control::SIZE_EXPAND_FILL);
        metrics->add_child(item);
        label(item, text(title), 15, true);
        label(item, value, 28);
    };
    metric("STATS_SOLVED", String::num_uint64(summary.solved));
    metric("STATS_TOTAL", duration_text(summary.total_elapsed_ms));
    if (summary.average_elapsed_ms) {
        metric("STATS_AVERAGE", duration_text(*summary.average_elapsed_ms));
    }
    if (summary.best_elapsed_ms) {
        metric("STATS_BEST", duration_text(*summary.best_elapsed_ms));
    } else {
        label(statistics_body, text("STATS_COMPARABLE"), 15, true);
    }
    std::array<unsigned, 3> distribution{};
    for (const auto& result : matched) {
        const auto tier = static_cast<std::size_t>(result.difficulty);
        if (tier < distribution.size()) {
            ++distribution[tier];
        }
    }
    String spread;
    for (std::size_t tier = 0; tier < distribution.size(); ++tier) {
        if (!spread.is_empty()) {
            spread += String("   /   ");
        }
        spread += difficulty_name(static_cast<Difficulty>(tier)) + String(" ") + String::num_int64(distribution[tier]);
    }
    label(statistics_body, spread, 17);
    label(statistics_body, text("CHECKS_USED") + String(" ") + String::num_int64(summary.checks_used) +
        String("   /   ") + text("REVEALS_USED") + String(" ") + String::num_int64(summary.reveals_used), 17, true);
    label(statistics_body, text("STATS_RECENT"), 23);
    for (std::size_t row = 0; row < std::min<std::size_t>(6, matched.size()); ++row) {
        const auto& result = matched[row];
        const auto date = result.completed_unix_ms ? date_text(*result.completed_unix_ms) : text("STATS_IMPORTED");
        label(statistics_body, format_name(static_cast<Format>(result.size)) + String("   /   ") +
            duration_text(result.elapsed_ms) + String("   /   ") +
            difficulty_name(result.difficulty) + String("   /   ") + assistance_name(result.preset) +
            (date.is_empty() ? String{} : String("   /   ") + date), 16, true);
    }
}

} // namespace gridelium::presentation
