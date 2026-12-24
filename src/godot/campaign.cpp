#include "app.hpp"

#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/check_button.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/option_button.hpp>
#include <godot_cpp/classes/theme_db.hpp>
#include <godot_cpp/classes/v_box_container.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

using namespace godot;

namespace gridelium::presentation {
namespace {

String number(std::int64_t value) {
    return String::num_int64(value);
}

String duration(std::int64_t milliseconds) {
    const auto seconds = milliseconds / 1000;
    return number(seconds / 60) + ":" + (seconds % 60 < 10 ? "0" : "") + number(seconds % 60);
}

String separator() {
    return String::utf8("   ·   ");
}

std::vector<const campaign::Mission*> missions_in(const campaign::Chapter& chapter) {
    std::vector<const campaign::Mission*> missions;
    for (const auto& group : chapter.groups) {
        for (const auto& mission : group.missions) {
            missions.push_back(&mission);
        }
    }
    return missions;
}

Color chapter_accent(campaign::Theme theme) {
    constexpr std::array<const char*, 4> colors{"abd9bf", "a6cced", "f3a4df", "d4c1f6"};
    return Color{colors[static_cast<std::size_t>(theme)]};
}

enum class TutorialStep {
    Number, Erase, Note, Undo, Redo, Reenter, Match, Check, Reveal, Done
};

} // namespace

String GrideliumApp::chapter_name(campaign::Theme theme) const {
    constexpr std::array keys{"CHAPTER_CLASSIC", "CHAPTER_BLUEPRINT", "CHAPTER_NEON", "CHAPTER_SPACE"};
    return text(keys[static_cast<std::size_t>(theme)]);
}

String GrideliumApp::campaign_preset_name(campaign::Preset preset) const {
    constexpr std::array keys{"EASY", "MEDIUM", "HARD", "VERY_HARD"};
    return text(keys[static_cast<std::size_t>(preset)]);
}

String GrideliumApp::campaign_puzzle_description(Difficulty difficulty) const {
    constexpr std::array keys{"CAMPAIGN_PUZZLE_EASY", "CAMPAIGN_PUZZLE_MEDIUM", "CAMPAIGN_PUZZLE_HARD"};
    return text(keys[static_cast<std::size_t>(difficulty)]);
}

String GrideliumApp::mission_name(int mission) const {
    return text("MISSION_NAME").replace("{number}", number(mission));
}

String GrideliumApp::gate_text(const campaign::Gate& gate, const campaign::Progress& progress) const {
    String choices;
    for (const auto& id : gate.missions) {
        if (const auto* mission = campaign::find_mission(id)) {
            if (!choices.is_empty()) {
                choices += ", ";
            }
            choices += number(mission->number);
        }
    }
    return text("MISSION_GATE").replace("{count}", number(gate.required))
        .replace("{missions}", choices).replace("{done}", number(progress.completed(gate)));
}

campaign::ContentAccess GrideliumApp::content_access() const {
    return dev_mode && !inspect_progression ? campaign::ContentAccess::AllContent : campaign::ContentAccess::Progression;
}

bool GrideliumApp::handle_campaign_command(Command command) {
    switch (command) {
    case Command::Campaign: {
        if (!player_store) {
            notify_message("DATA_ERROR");
            break;
        }
        const auto data = player_store->campaign_state();
        if (!data) {
            notify_message("DATA_ERROR");
            break;
        }
        const bool show_intro = !dev_mode && data->preferences.tutorial == TutorialStatus::Pending;
        show(show_intro ? Screen::CampaignIntro : Screen::Chapters);
        break;
    }
    case Command::CampaignTutorial:
        begin_tutorial();
        break;
    case Command::CampaignSkip: {
        if (!player_store) {
            notify_message("DATA_ERROR");
            break;
        }
        auto data = player_store->campaign_state();
        if (!data) {
            notify_message("DATA_ERROR");
            break;
        }
        data->preferences.tutorial = TutorialStatus::Skipped;
        if (!player_store->save_campaign_preferences(data->preferences)) {
            notify_message("SAVE_ERROR");
            break;
        }
        show(Screen::Chapters);
        break;
    }
    case Command::CampaignMap: {
        const bool tutorial = tutorial_playing;
        if (return_to_campaign_map()) {
            show(tutorial ? Screen::Chapters : Screen::Missions);
        }
        break;
    }
    case Command::CampaignStart:
        request_mission(false);
        break;
    case Command::CampaignContinue:
        request_mission(true);
        break;
    case Command::ClassicMissionLaunch:
    case Command::ClassicMissionSetup:
        classic_mission_command(command);
        break;
    case Command::CampaignRetrySave:
        if (screen == Screen::Victory && !mission_result && persist()) {
            show(Screen::Victory);
        }
        break;
    case Command::CampaignNext:
        open_next_campaign_mission();
        break;
    case Command::CampaignReplay:
        replay_accepted_mission();
        break;
    case Command::Rankings:
        ranking_from_mission = false;
        ranking_theme = shell_theme;
        ranking_scope = ranking_chapter = ranking_mission = ranking_preset = 0;
        show(Screen::Rankings);
        break;
    case Command::CampaignMissionRank: {
        if ((classic_map || classic_preparation) && generation) break;
        const auto& chapters = campaign::chapters();
        const auto found_chapter = std::ranges::find(chapters, selected_chapter_id, &campaign::Chapter::id);
        if (found_chapter == chapters.end()) {
            break;
        }
        const auto missions = missions_in(*found_chapter);
        const auto found_mission = std::ranges::find_if(missions, [this](const auto* mission) {
            return mission->id == selected_mission_id;
        });
        if (found_mission == missions.end()) {
            break;
        }
        ranking_from_mission = true;
        ranking_theme = found_chapter->theme;
        ranking_return = screen;
        ranking_scope = 2;
        ranking_chapter = static_cast<int>(found_chapter - chapters.begin());
        ranking_mission = static_cast<int>(found_mission - missions.begin());
        ranking_preset = 0;
        show(Screen::Rankings);
        break;
    }
    default:
        return false;
    }
    return true;
}

void GrideliumApp::campaign_intro() {
    column = new_column(520, true);
    label(column, text("CAMPAIGN_WELCOME"), 29);
    label(column, text("CAMPAIGN_TUTORIAL_DESC"), 19, true);
    button(column, "CAMPAIGN_TUTORIAL", Command::CampaignTutorial, true)->grab_focus();
    button(column, "CAMPAIGN_SKIP", Command::CampaignSkip);
}

void GrideliumApp::chapters_form() {
    column = new_column(675, true);
    if (!player_store) {
        label(column, text("DATA_ERROR"), 20);
        return;
    }
    const auto data = player_store->campaign_state();
    if (!data) {
        label(column, text("DATA_ERROR"), 20);
        return;
    }
    const campaign::Progress progress(data->records, content_access());
    const auto& chapters = campaign::chapters();
    Button* first_open = nullptr;
    for (std::size_t index = 0; index < chapters.size(); ++index) {
        const auto& chapter = chapters[index];
        const auto title = chapter_name(chapter.theme);
        const auto totals = number(progress.total(chapter.id)) + " / " + number(campaign::chapter_maximum(chapter));
        const bool unlocked = progress.unlocked(chapter);
        auto* entry = action_button(column, "CAMPAIGN_MAP", unlocked && (!uses_neon_ui() || chapter.theme == shell_theme));
        if (uses_neon_ui()) {
            entry->set_custom_minimum_size({0, 55});
            entry->set_text_alignment(HORIZONTAL_ALIGNMENT_LEFT);
            entry->add_theme_font_size_override("font_size", 25);
            entry->add_theme_color_override("font_color", chapter_accent(chapter.theme).lightened(0.46f));
        }
        entry->set_text(title + separator() + totals);
        entry->set_accessibility_name(title);
        entry->set_disabled(!unlocked);
        if (unlocked) {
            entry->connect("pressed", callable_mp(this, &GrideliumApp::campaign_pick_chapter).bind(static_cast<int>(index)));
            if (!first_open) {
                first_open = entry;
            }
        } else if (chapter.previous) {
            if (const auto* previous = campaign::find_chapter(*chapter.previous)) {
                label(column, text("CHAPTER_GATE").replace("{points}", number(campaign::required_points(chapter, *previous)))
                    .replace("{chapter}", chapter_name(previous->theme)), 15, true);
            }
        }
    }
    button(column, "CAMPAIGN_TUTORIAL", Command::CampaignTutorial);
    if (first_open) {
        first_open->grab_focus();
    }
}

void GrideliumApp::campaign_pick_chapter(int index) {
    if (!player_store || index < 0 || index >= static_cast<int>(campaign::chapters().size())) {
        return;
    }
    const auto data = player_store->campaign_state();
    if (!data) {
        notify_message("DATA_ERROR");
        return;
    }
    const auto& chapter = campaign::chapters()[static_cast<std::size_t>(index)];
    if (campaign::Progress(data->records, content_access()).unlocked(chapter)) {
        if (!activate_chapter_shell(chapter.theme)) {
            return;
        }
        selected_chapter_id = chapter.id;
        show(Screen::Missions);
    }
}

bool GrideliumApp::activate_chapter_shell(campaign::Theme theme) {
    if (shell_theme == theme) {
        return true;
    }
    auto data = player_store->campaign_state();
    if (!data) {
        notify_message("DATA_ERROR");
        return false;
    }
    data->preferences.shell_theme = theme;
    if (!player_store->save_campaign_preferences(data->preferences)) {
        notify_message("SAVE_ERROR");
        return false;
    }
    shell_theme = theme;
    create_theme();
    return true;
}

void GrideliumApp::missions_form() {
    const auto* chapter = campaign::find_chapter(selected_chapter_id);
    if (!chapter || !player_store) {
        column = new_column(820, true);
        label(column, text("DATA_ERROR"), 20);
        return;
    }
    const auto data = player_store->campaign_state();
    if (!data) {
        column = new_column(820, true);
        label(column, text("DATA_ERROR"), 20);
        return;
    }
    if (chapter->id == "classic" || chapter->theme == campaign::Theme::Blueprint || chapter->theme == campaign::Theme::Neon) {
        classic_map_form(*chapter, *data);
        return;
    }
    column = new_column(820, true);
    const campaign::Progress progress(data->records, content_access());
    auto* title = label(column, chapter_name(chapter->theme) + separator() + number(progress.total(chapter->id)) +
        " / " + number(campaign::chapter_maximum(*chapter)), 25);
    title->add_theme_color_override("font_color", chapter_accent(chapter->theme));
    Button* first_open = nullptr;
    Button* selected_button = nullptr;
    int group_number = 0;
    for (const auto& group : chapter->groups) {
        auto caption = text("MISSION_PHASE").replace("{number}", number(++group_number));
        label(column, caption, 17);
        if (!progress.unlocked(group.gate)) {
            label(column, gate_text(group.gate, progress), 15, true);
        }
        auto* row = memnew(HBoxContainer);
        row->add_theme_constant_override("separation", 8);
        column->add_child(row);
        std::vector<String> extra_conditions;
        for (const auto& mission : group.missions) {
            auto* card = memnew(VBoxContainer);
            card->set_h_size_flags(Control::SIZE_EXPAND_FILL);
            card->add_theme_constant_override("separation", 4);
            row->add_child(card);
            const auto name = mission_name(mission.number);
            const bool unlocked = progress.unlocked(mission.id);
            auto* entry = action_button(card, "MISSION_DETAILS", unlocked && !first_open);
            entry->set_text(name);
            entry->set_accessibility_name(name);
            entry->set_clip_text(true);
            entry->set_disabled(!unlocked);
            if (unlocked) {
                entry->connect("pressed", callable_mp(this, &GrideliumApp::campaign_pick_mission).bind(mission.number));
                if (!first_open) {
                    first_open = entry;
                }
                if (mission.id == selected_mission_id) {
                    selected_button = entry;
                }
            }
            if (const auto* best = progress.best(mission.id)) {
                const auto highest = progress.highest(mission.id);
                label(card, campaign_preset_name(*highest), 14);
                label(card, text("MISSION_POINTS").replace("{points}", number(best->points)), 14, true);
            }
            if (data->active_attempts.contains(mission.id)) {
                label(card, text("MISSION_IN_PROGRESS"), 14);
            } else if (!unlocked) {
                label(card, text("MISSION_LOCKED"), 14, true);
            } else if (!progress.best(mission.id)) {
                label(card, text("MISSION_AVAILABLE"), 14, true);
            }
            if (!progress.unlocked(mission.gate)) {
                const auto condition = gate_text(mission.gate, progress);
                entry->set_tooltip_text(condition);
                extra_conditions.push_back(name + String(": ") + condition);
            } else if (!unlocked) {
                entry->set_tooltip_text(gate_text(group.gate, progress));
            }
        }
        for (const auto& condition : extra_conditions) {
            label(column, condition, 15, true);
        }
    }
    if (selected_button || first_open) {
        (selected_button ? selected_button : first_open)->grab_focus();
    }
}

void GrideliumApp::campaign_pick_mission(int number) {
    const auto* chapter = campaign::find_chapter(selected_chapter_id);
    if (!chapter || !player_store) {
        return;
    }
    const auto missions = missions_in(*chapter);
    const auto mission = std::ranges::find_if(missions, [number](const auto* item) { return item->number == number; });
    const auto data = player_store->campaign_state();
    if (!data) {
        notify_message("DATA_ERROR");
        return;
    }
    if (mission != missions.end() && campaign::Progress(data->records, content_access()).unlocked((*mission)->id)) {
        selected_mission_id = (*mission)->id;
        selected_campaign_preset = data->preferences.last_preset;
        show(Screen::Mission);
    }
}

void GrideliumApp::mission_form() {
    const auto* chapter = campaign::find_chapter(selected_chapter_id);
    const auto* mission = campaign::find_mission(selected_mission_id);
    if (!chapter || !mission || !player_store) {
        column = new_column(640, true);
        label(column, text("DATA_ERROR"), 20);
        return;
    }
    const auto data = player_store->campaign_state();
    if (!data) {
        column = new_column(640, true);
        label(column, text("DATA_ERROR"), 20);
        return;
    }
    if (chapter->theme == campaign::Theme::Classic || chapter->theme == campaign::Theme::Blueprint ||
        chapter->theme == campaign::Theme::Neon) {
        classic_preparation_form(*mission, *data);
        return;
    }
    column = new_column(640, true);
    const campaign::Progress progress(data->records);
    label(column, chapter_name(chapter->theme) + separator() + mission_name(mission->number), 27);
    if (const auto* best = progress.best(mission->id)) {
        label(column, text("MISSION_BEST").replace("{points}", number(best->points)), 19);
        label(column, text("MISSION_HIGHEST").replace("{preset}", campaign_preset_name(*progress.highest(mission->id))), 16, true);
        String records;
        for (const auto choice : campaign::presets) {
            if (const auto* result = progress.best(mission->id, choice)) {
                if (!records.is_empty()) {
                    records += separator();
                }
                records += campaign_preset_name(choice) + " " + number(result->points);
            }
        }
        label(column, records, 15, true);
    }
    const bool has_attempt = data->active_attempts.contains(mission->id);
    if (has_attempt) {
        const auto attempt = player_store->campaign_attempt(mission->id);
        if (attempt && *attempt) {
            const auto& saved = **attempt;
            label(column, text("MISSION_SAVED_PRESET").replace("{preset}", campaign_preset_name(saved.preset)) +
                separator() + duration(saved.session.state().elapsed_ms), 17);
            button(column, "MISSION_CONTINUE", Command::CampaignContinue, true);
        } else {
            label(column, text("DATA_ERROR"), 17, true);
        }
    }
    mission_preset_option = options(column, "MISSION_PRESET");
    for (const auto choice : campaign::presets) {
        mission_preset_option->add_item(campaign_preset_name(choice));
    }
    mission_preset_option->select(static_cast<int>(selected_campaign_preset));
    mission_preset_option->connect("item_selected", callable_mp(this, &GrideliumApp::campaign_pick_preset));
    mission_setup_description = label(column, "", 16, true);
    campaign_pick_preset(static_cast<int>(selected_campaign_preset));
    button(column, has_attempt ? "MISSION_RESTART" : progress.best(mission->id) ? "MISSION_REPLAY" : "MISSION_START",
        Command::CampaignStart, !has_attempt);
    button(column, "MISSION_RANKING", Command::CampaignMissionRank);
    mission_preset_option->grab_focus();
}

void GrideliumApp::campaign_pick_preset(int index) {
    if (index < 0 || index >= static_cast<int>(campaign::presets.size())) {
        return;
    }
    const auto choice = campaign::presets[static_cast<std::size_t>(index)];
    if (choice != selected_campaign_preset && !generation) {
        auto data = player_store->campaign_state();
        if (!data) {
            notify_message("DATA_ERROR");
        } else {
            data->preferences.last_preset = choice;
            if (player_store->save_campaign_preferences(data->preferences)) {
                selected_campaign_preset = choice;
            } else {
                notify_message("SAVE_ERROR");
            }
        }
    }
    if (classic_preparation) {
        refresh_classic_preparation();
        return;
    }
    mission_preset_option->select(static_cast<int>(selected_campaign_preset));
    if (const auto* mission = campaign::find_mission(selected_mission_id)) {
        const auto setup = campaign::setup(*mission, selected_campaign_preset);
        mission_setup_description->set_text(text("MISSION_SETUP")
            .replace("{difficulty}", difficulty_name(setup.difficulty))
            .replace("{assistance}", assistance_name(setup.assistance))
            .replace("{points}", number(campaign::preset_maximum(selected_campaign_preset))));
    }
}

bool GrideliumApp::preview_bureau_victory() {
    if (!player_store) return false;
    const auto state = player_store->campaign_state();
    if (!state) return false;
    const campaign::Record* latest = nullptr;
    for (const auto& record : state->records) {
        if (record.type == PuzzleType::Killer && (!latest || record.completed_unix_ms > latest->completed_unix_ms)) {
            latest = &record;
        }
    }
    if (!latest) return false;
    const auto* chapter = campaign::chapter_for(latest->mission_id);
    std::vector<campaign::Record> earlier;
    for (const auto& record : state->records) {
        if (record.attempt_id != latest->attempt_id) earlier.push_back(record);
    }
    const campaign::Progress before(earlier);
    const campaign::Progress after(state->records);
    if (const auto* best = before.best(latest->mission_id, {}, latest->type)) mission_previous_best = *best;
    mission_score_gain = after.total(chapter->id) - before.total(chapter->id);
    if (session) {
        suspended_free.emplace(ActiveAttempt{std::move(attempt_id), std::move(*session)});
        session.reset();
    }
    selected_chapter_id = chapter->id;
    selected_mission_id = latest->mission_id;
    playing_mission_id = latest->mission_id;
    playing_preset = latest->preset;
    mission_result = *latest;
    show(Screen::Victory);
    return true;
}

void GrideliumApp::campaign_victory() {
    if (uses_classic_presentation() || uses_bureau_ui() || uses_neon_ui()) {
        classic_victory_form();
        return;
    }
    column = new_column(620, true);
    label(column, text("VICTORY"), 40);
    if (!mission_result) {
        label(column, text("MISSION_UNSAVED"), 18, true);
        button(form_actions, "MISSION_RETRY_SAVE", Command::CampaignRetrySave, true)->grab_focus();
        return;
    }
    const auto& record = *mission_result;
    const auto* chapter = campaign::chapter_for(record.mission_id);
    const auto* mission = campaign::find_mission(record.mission_id);
    if (chapter && mission) {
        label(column, chapter_name(chapter->theme) + separator() + mission_name(mission->number), 19, true);
    }
    label(column, text("MISSION_SCORE").replace("{points}", number(record.points)), 30);
    label(column, text("MISSION_CAMPAIGN_GAIN").replace("{points}", number(mission_score_gain)), 20);
    if (mission_previous_best) {
        label(column, text("MISSION_PREVIOUS").replace("{points}", number(mission_previous_best->points)), 17, true);
    }
    if (!mission_previous_best || campaign::better_record(record, *mission_previous_best)) {
        label(column, text("MISSION_NEW_RECORD"), 20);
    }
    label(column, campaign_preset_name(record.preset) + separator() + duration(record.elapsed_ms), 17, true);
    label(column, text("CHECKS_USED") + " " + number(record.checks_used) + separator() +
        text("REVEALS_USED") + " " + number(record.reveals_used), 15, true);
    if (chapter && player_store) {
        const auto data = player_store->campaign_state();
        if (data) {
            const campaign::Progress progress(data->records);
            const auto chapter_score = number(progress.total(chapter->id)) + " / " + number(campaign::chapter_maximum(*chapter));
            if (const auto* best = progress.best(record.mission_id)) {
                label(column, text("MISSION_BEST").replace("{points}", number(best->points)) + separator() +
                    text("MISSION_HIGHEST").replace("{preset}", campaign_preset_name(*progress.highest(record.mission_id))), 16, true);
            }
            label(column, text("MISSION_CHAPTER_POINTS").replace("{points}", chapter_score), 16, true);
            const bool first_win = std::ranges::none_of(data->records, [&record, chapter](const auto& item) {
                return item.attempt_id != record.attempt_id && campaign::chapter_for(item.mission_id) == chapter;
            });
            if (!dev_mode && chapter->theme != campaign::Theme::Classic && first_win) {
                label(column, text("MISSION_THEME_UNLOCKED").replace("{theme}", chapter_name(chapter->theme)), 17);
            }
        }
    }
}

void GrideliumApp::rankings_form() {
    if (!player_store) {
        column = new_column(745, true);
        label(column, text("DATA_ERROR"), 20);
        return;
    }
    ranking_profiles.clear();
    ranking_errors.clear();
    for (const auto& player : player_store->profiles()) {
        const auto result = player_store->campaign_state(player.id);
        if (result) {
            ranking_profiles.emplace_back(player, campaign::Progress(result->records));
        } else {
            ranking_errors.push_back(player.name);
        }
    }
    if (!ranking_from_mission || ranking_theme != campaign::Theme::Space) {
        classic_record_book_form();
        return;
    }
    column = new_column(745, true);
    auto* by_scope = options(column, "RATING_SCOPE");
    for (const char* key : {"RATING_ALL", "RATING_BY_CHAPTER", "RATING_BY_MISSION"}) {
        by_scope->add_item(text(key));
    }
    by_scope->select(ranking_scope);
    by_scope->connect("item_selected", callable_mp(this, &GrideliumApp::ranking_scope_changed));
    const auto filter_box = [this] {
        auto* box = memnew(VBoxContainer);
        column->add_child(box);
        return box;
    };
    auto* chapter_box = filter_box();
    ranking_chapter_box = chapter_box;
    auto* by_chapter = options(chapter_box, "RATING_CHAPTER");
    for (const auto& chapter : campaign::chapters()) {
        by_chapter->add_item(chapter_name(chapter.theme));
    }
    by_chapter->select(ranking_chapter);
    by_chapter->connect("item_selected", callable_mp(this, &GrideliumApp::ranking_chapter_changed));
    auto* mission_box = filter_box();
    ranking_mission_box = mission_box;
    ranking_mission_option = options(mission_box, "RATING_MISSION");
    update_ranking_missions();
    ranking_mission_option->connect("item_selected", callable_mp(this, &GrideliumApp::ranking_mission_changed));
    auto* preset_box = filter_box();
    ranking_preset_box = preset_box;
    auto* by_preset = options(preset_box, "RATING_PRESET");
    by_preset->add_item(text("FILTER_ALL"));
    for (const auto choice : campaign::presets) {
        by_preset->add_item(campaign_preset_name(choice));
    }
    by_preset->select(ranking_preset);
    by_preset->connect("item_selected", callable_mp(this, &GrideliumApp::ranking_preset_changed));
    ranking_body = filter_box();
    refresh_rankings();
    by_scope->grab_focus();
}

void GrideliumApp::update_ranking_missions() {
    ranking_mission_option->clear();
    const auto& chapter = campaign::chapters()[static_cast<std::size_t>(ranking_chapter)];
    for (const auto* mission : missions_in(chapter)) {
        ranking_mission_option->add_item(chapter.theme == campaign::Theme::Neon ?
            neon_mission_name(mission->number) : mission_name(mission->number));
    }
    ranking_mission_option->select(ranking_mission);
}

void GrideliumApp::refresh_rankings() {
    ranking_chapter_box->set_visible(ranking_scope != 0);
    ranking_mission_box->set_visible(ranking_scope == 2);
    ranking_preset_box->set_visible(ranking_scope == 2);
    campaign::RatingScope scope;
    if (ranking_scope > 0) {
        const auto& chapter = campaign::chapters()[static_cast<std::size_t>(ranking_chapter)];
        scope.chapter_id = chapter.id;
        if (ranking_scope == 2) {
            scope.mission_id = missions_in(chapter)[static_cast<std::size_t>(ranking_mission)]->id;
            if (ranking_preset > 0) {
                scope.preset = campaign::presets[static_cast<std::size_t>(ranking_preset - 1)];
            }
        }
    }
    std::vector<campaign::RatingRow> rows;
    for (const auto& [player, progress] : ranking_profiles) {
        if (auto row = campaign::rating_row(player.id, player.name, progress, scope)) {
            rows.push_back(std::move(*row));
        }
    }
    campaign::rank(rows);
    if (classic_record_book) {
        classic_record_book->rows = std::move(rows);
        for (std::size_t index = 0; index < classic_record_book->tabs.size(); ++index) {
            classic_record_book->tabs[index]->set_pressed_no_signal(static_cast<int>(index) == ranking_scope);
        }
        layout_classic_record_book();
        render_classic_record_rows();
        queue_redraw();
        return;
    }
    while (ranking_body->get_child_count() > 0) {
        auto* child = ranking_body->get_child(0);
        ranking_body->remove_child(child);
        child->queue_free();
    }
    for (const auto& name : ranking_errors) {
        label(ranking_body, text("RATING_PROFILE_ERROR").replace("{name}", String::utf8(name.c_str())), 15, true);
    }
    if (rows.empty()) {
        label(ranking_body, text("RATING_EMPTY"), 20, true);
        return;
    }
    for (const auto& row : rows) {
        auto* player_line = memnew(HBoxContainer);
        player_line->add_theme_constant_override("separation", 10);
        player_line->set_h_size_flags(Control::SIZE_EXPAND_FILL);
        ranking_body->add_child(player_line);
        auto* place = memnew(Label);
        place->set_text(number(row.place) + ".");
        place->set_custom_minimum_size(Vector2(35, 0));
        place->add_theme_font_size_override("font_size", 21);
        player_line->add_child(place);
        auto* name = memnew(Label);
        name->set_text(String::utf8(row.name.c_str()));
        name->set_tooltip_text(name->get_text());
        name->set_clip_text(true);
        name->set_h_size_flags(Control::SIZE_EXPAND_FILL);
        name->add_theme_font_size_override("font_size", 21);
        player_line->add_child(name);
        auto* points = memnew(Label);
        points->set_text(text("MISSION_POINTS").replace("{points}", number(row.points)));
        points->add_theme_font_size_override("font_size", 21);
        player_line->add_child(points);
        if (row.record) {
            const auto& result = *row.record;
            label(ranking_body, campaign_preset_name(result.preset) + separator() + duration(result.elapsed_ms) + separator() +
                text("CHECKS_USED") + " " + number(result.checks_used) + separator() +
                text("REVEALS_USED") + " " + number(result.reveals_used), 15, true);
        } else {
            label(ranking_body, text("RATING_SOLVED").replace("{count}", number(row.missions)), 15, true);
        }
    }
}

void GrideliumApp::ranking_scope_changed(int index) {
    ranking_scope = index;
    refresh_rankings();
}

void GrideliumApp::ranking_chapter_changed(int index) {
    ranking_chapter = index;
    ranking_mission = 0;
    update_ranking_missions();
    refresh_rankings();
}

void GrideliumApp::ranking_mission_changed(int index) {
    ranking_mission = index;
    refresh_rankings();
}

void GrideliumApp::ranking_preset_changed(int index) {
    ranking_preset = index;
    refresh_rankings();
}

campaign::Theme GrideliumApp::free_board_theme() const {
    if (player_store) {
        if (const auto data = player_store->campaign_state()) {
            const auto theme = data->preferences.free_theme;
            if (data->preferences.show_all_themes || campaign::Progress(data->records, content_access()).theme_unlocked(theme)) {
                return theme;
            }
        }
    }
    return campaign::Theme::Classic;
}

void GrideliumApp::free_theme_form() {
    if (!player_store) {
        return;
    }
    const auto data = player_store->campaign_state();
    if (!data) {
        label(column, text("DATA_ERROR"), 15, true);
        return;
    }
    free_theme_option = options(column, "FREE_THEME");
    refresh_free_themes();
    free_theme_option->connect("item_selected", callable_mp(this, &GrideliumApp::free_theme_changed));
    if (!dev_mode) {
        free_theme_visibility = toggle(column, "FREE_THEME_SHOW_ALL", data->preferences.show_all_themes);
        free_theme_visibility->connect("toggled", callable_mp(this, &GrideliumApp::free_theme_visibility_changed));
    }
}

void GrideliumApp::refresh_free_themes() {
    const auto data = player_store->campaign_state();
    if (!data) {
        notify_message("DATA_ERROR");
        return;
    }
    const campaign::Progress progress(data->records, content_access());
    free_theme_options.clear();
    free_theme_option->clear();
    int selection = 0;
    for (const auto candidate : campaign::themes) {
        if (data->preferences.show_all_themes || progress.theme_unlocked(candidate)) {
            if (candidate == data->preferences.free_theme) {
                selection = static_cast<int>(free_theme_options.size());
            }
            free_theme_options.push_back(candidate);
            free_theme_option->add_item(chapter_name(candidate));
        }
    }
    free_theme_option->select(selection);
}

void GrideliumApp::free_theme_changed(int index) {
    if (index < 0 || index >= static_cast<int>(free_theme_options.size())) {
        return;
    }
    auto data = player_store->campaign_state();
    if (!data) {
        notify_message("DATA_ERROR");
        return;
    }
    data->preferences.free_theme = free_theme_options[static_cast<std::size_t>(index)];
    if (!player_store->save_campaign_preferences(data->preferences)) {
        notify_message("SAVE_ERROR");
        refresh_free_themes();
    }
}

void GrideliumApp::free_theme_visibility_changed(bool checked) {
    auto data = player_store->campaign_state();
    if (!data) {
        free_theme_visibility->set_pressed_no_signal(!checked);
        notify_message("DATA_ERROR");
        return;
    }
    data->preferences.show_all_themes = checked;
    if (!player_store->save_campaign_preferences(data->preferences)) {
        free_theme_visibility->set_pressed_no_signal(!checked);
        notify_message("SAVE_ERROR");
        return;
    }
    refresh_free_themes();
}

bool GrideliumApp::tutorial_accepts_action(ActionKind action, int cell, int digit) const {
    if (!tutorial_playing || !session) {
        return true;
    }
    const int expected = session->state().puzzle.solution[tutorial_cell];
    switch (static_cast<TutorialStep>(tutorial_stage)) {
    case TutorialStep::Number:
    case TutorialStep::Reenter:
        return action == ActionKind::Enter && cell == tutorial_cell && digit == expected;
    case TutorialStep::Erase:
        return (action == ActionKind::Erase || action == ActionKind::EraseAt) && cell == tutorial_cell;
    case TutorialStep::Note:
        return (action == ActionKind::AddNote || action == ActionKind::ToggleNote) &&
            cell == tutorial_cell && digit == expected;
    case TutorialStep::Undo:
        return action == ActionKind::Undo;
    case TutorialStep::Redo:
        return action == ActionKind::Redo;
    case TutorialStep::Check:
        return action == ActionKind::Check && cell == tutorial_cell;
    case TutorialStep::Reveal:
        return action == ActionKind::Reveal && cell == tutorial_reveal_cell;
    default:
        return false;
    }
}

void GrideliumApp::tutorial_action(ActionKind, int, const ActionResult& result) {
    if (!tutorial_playing || (!result.changed && result.feedback != Feedback::CheckCorrect &&
        result.feedback != Feedback::Revealed)) {
        return;
    }
    ++tutorial_stage;
    if (static_cast<TutorialStep>(tutorial_stage) == TutorialStep::Reveal) {
        selected = tutorial_reveal_cell;
        selection_active = true;
    }
    if (static_cast<TutorialStep>(tutorial_stage) == TutorialStep::Done) {
        finish_tutorial();
    }
}

void GrideliumApp::tutorial_highlight() {
    if (!tutorial_playing || !session || session->paused() ||
        static_cast<TutorialStep>(tutorial_stage) != TutorialStep::Match) {
        return;
    }
    const int matching = hover_value ? hover_value : keyboard_value;
    if (matching == session->state().puzzle.solution[tutorial_cell]) {
        ++tutorial_stage;
    }
}

void GrideliumApp::draw_tutorial_hint() {
    if (!tutorial_playing || !session || session->paused()) {
        return;
    }
    constexpr std::array hint_keys{"TUTORIAL_NUMBER", "TUTORIAL_ERASE", "TUTORIAL_NOTE", "TUTORIAL_UNDO",
        "TUTORIAL_REDO", "TUTORIAL_REENTER", "TUTORIAL_MATCH", "TUTORIAL_CHECK", "TUTORIAL_REVEAL", "TUTORIAL_DONE"};
    const auto step = static_cast<TutorialStep>(tutorial_stage);
    const int target = step == TutorialStep::Reveal ? tutorial_reveal_cell : tutorial_cell;
    const auto layout = game_layout();
    const float cell = layout.board.size.x / 9.0f;
    const Rect2 guide(layout.board.position + Vector2(cell * (target % 9), cell * (target / 9)), Vector2(cell, cell));
    draw_rect(guide.grow(-4), Color{"ca8655"}, false, 2);
    const auto hint = text(hint_keys[static_cast<std::size_t>(step)])
        .replace("{digit}", number(session->state().puzzle.solution[target]));
    draw_multiline_string(ThemeDB::get_singleton()->get_fallback_font(),
        layout.board.position - Vector2(0, 50 * layout.rail_scale), hint,
        HORIZONTAL_ALIGNMENT_LEFT, layout.board.size.x, static_cast<int>(std::round(17 * layout.rail_scale)),
        3, Color{"f3c08d"});
}

} // namespace gridelium::presentation
