#include "app.hpp"

#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/option_button.hpp>
#include <godot_cpp/classes/v_box_container.hpp>

#include <algorithm>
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
    const auto state = player_store->campaign_state();
    shell_theme = state ? state->preferences.shell_theme : campaign::Theme::Classic;
    if (ui_theme.is_valid()) {
        create_theme();
    }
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
    selection_active = true;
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
    if (loaded_profile_id.empty()) button(column, "QUIT", Command::Quit);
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

} // namespace gridelium::presentation
