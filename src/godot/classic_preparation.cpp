#include "app.hpp"

#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/font.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>

#include <algorithm>

using namespace godot;

namespace gridelium::presentation {
namespace {

const Color ivory = Color::hex(0xf9e4bcff);
const Color ink = Color::hex(0x38210fff);
const Color brass = Color::hex(0xd4a96cff);
constexpr std::array<float, 4> card_x{580, 804, 1028, 1252};
constexpr std::array medal_names{"AWARD_BRONZE", "AWARD_SILVER", "AWARD_GOLD", "AWARD_PLATINUM"};

Ref<Texture2D> artwork(const char* file) {
    return ResourceLoader::get_singleton()->load(String("res://art/classic/") + file, "Texture2D");
}

Rect2 contained(const Ref<Texture2D>& art, Rect2 box) {
    const auto size = art->get_size();
    const auto extent = size * std::min(box.size.x / size.x, box.size.y / size.y);
    return Rect2(box.get_center() - extent * 0.5f, extent);
}

} // namespace

void GrideliumApp::classic_preparation_form(const campaign::Mission& mission, const CampaignState& data) {
    load_classic_art();
    if (classic_preparation_desk.is_null()) {
        classic_preparation_desk = artwork("preparation/desk.png");
        classic_preset_ceramic = artwork("preparation/ceramic.svg");
        classic_preset_brass = artwork("preparation/brass.svg");
        classic_preset_checkmark = artwork("preparation/checkmark.svg");
        classic_mission_chip = artwork("map/available.png");
        classic_preparation_laurel = artwork("award/laurel.svg");
    }
    form_frame = memnew(Control);
    form_frame->set_mouse_filter(MOUSE_FILTER_IGNORE);
    add_child(form_frame);
    auto& view = classic_preparation.emplace();
    view.mission = &mission;
    const campaign::Progress progress(data.records, content_access());
    if (const auto* best = progress.best(mission.id, {}, campaign::puzzle_type(mission.rules))) {
        view.best = *best;
        classic_medal_texture(campaign::medal_for_points(best->points));
    }
    if (campaign::puzzle_type(mission.rules) != PuzzleType::Classic) {
        if (const auto* archived = progress.best(mission.id, {}, PuzzleType::Classic)) {
            view.archived_points = archived->points;
        }
    }
    const bool has_attempt = data.active_attempts.contains(mission.id);
    if (has_attempt) {
        const auto attempt = player_store->campaign_attempt(mission.id);
        if (attempt && *attempt) {
            const auto& saved = **attempt;
            view.saved_preset = saved.preset;
            view.saved_type = saved.session.state().puzzle.type;
            const auto seconds = saved.session.state().elapsed_ms / 1000;
            view.saved_time = String::num_int64(seconds / 60) + ":" + String::num_int64(seconds % 60).pad_zeros(2);
        }
    }

    view.back = classic_paper_button("BACK", Command::Back, "map/back.svg", true, false);
    view.home = classic_paper_button("MENU", Command::Home, "map/home.svg", true, false);
    Ref<StyleBoxFlat> empty;
    empty.instantiate();
    empty->set_draw_center(false);
    Ref<StyleBoxFlat> focus;
    focus.instantiate();
    focus->set_draw_center(false);
    focus->set_border_width_all(1);
    focus->set_border_color(Color{"815a32"});
    focus->set_corner_radius_all(11);
    focus->set_expand_margin_all(-9);
    for (std::size_t index = 0; index < campaign::presets.size(); ++index) {
        const auto preset = campaign::presets[index];
        const int maximum = campaign::preset_maximum(preset);
        const auto medal = campaign::medal_for_points(maximum);
        const auto award = text("PREPARATION_POTENTIAL").replace("{medal}", text(medal_names[static_cast<std::size_t>(medal)]));
        const auto maximum_text = text("PREPARATION_UP_TO").replace("{points}", String::num_int64(maximum));
        String description = maximum_text + String("\n") + award;
        if (const auto* best = progress.best(mission.id, preset, campaign::puzzle_type(mission.rules))) {
            description += String("\n") + text("MISSION_BEST").replace("{points}", String::num_int64(best->points));
        }
        auto* control = memnew(Button);
        control->set_toggle_mode(true);
        control->set_accessibility_name(campaign_preset_name(preset));
        control->set_accessibility_description(description);
        control->set_tooltip_text(description);
        control->set_default_cursor_shape(CURSOR_POINTING_HAND);
        for (const auto* state : {"normal", "hover", "pressed", "hover_pressed", "disabled"}) {
            control->add_theme_stylebox_override(state, empty);
        }
        if (uses_neon_ui()) {
            control->add_theme_stylebox_override("focus", empty);
        } else {
            control->add_theme_stylebox_override("focus", focus);
        }
        form_frame->add_child(control);
        view.cards[index].button = control;
        control->connect("pressed", callable_mp(this, &GrideliumApp::campaign_pick_preset).bind(static_cast<int>(index)));
        control->connect("button_down", callable_mp(this, &GrideliumApp::hold_classic_preset).bind(static_cast<int>(index), true));
        control->connect("button_up", callable_mp(this, &GrideliumApp::hold_classic_preset).bind(static_cast<int>(index), false));
        classic_medal_texture(medal);
    }
    const auto* start_key = has_attempt ? "MISSION_RESTART" : view.best ? "MISSION_REPLAY" : "MISSION_START";
    view.start = classic_paper_button(start_key, Command::CampaignStart,
        view.saved_preset ? "award/dark_action.svg" : "preparation/action.svg", false, !view.saved_preset);
    if (view.saved_preset) {
        view.resume = classic_paper_button("MISSION_CONTINUE", Command::CampaignContinue, "preparation/action.svg", false, true);
    }
    view.records = classic_paper_button("MISSION_RANKING", Command::CampaignMissionRank, "award/dark_action.svg", false, false);
    generation_cancel_button = classic_paper_button("CANCEL_GENERATION", Command::CancelGeneration,
        "award/dark_action.svg", false, false);
    const bool busy = generation && !generation->worker.get_stop_token().stop_requested();
    generation_cancel_button->set_visible(busy);
    status = memnew(Label);
    status->set_mouse_filter(MOUSE_FILTER_IGNORE);
    status->set_clip_text(true);
    status->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_CENTER);
    status->set_vertical_alignment(VERTICAL_ALIGNMENT_CENTER);
    status->add_theme_font_override("font", classic_font);
    status->add_theme_color_override("font_color", ivory);
    form_frame->add_child(status);
    if (has_attempt && !view.saved_preset) {
        status->set_text(text("DATA_ERROR"));
    }
    if (busy) {
        status->set_text(text("GENERATING"));
    }
    refresh_classic_preparation();
    layout_classic_preparation();
    view.cards[static_cast<std::size_t>(selected_campaign_preset)].button->grab_focus();
}

void GrideliumApp::refresh_classic_preparation() {
    auto& view = *classic_preparation;
    for (std::size_t index = 0; index < view.cards.size(); ++index) {
        view.cards[index].button->set_pressed_no_signal(campaign::presets[index] == selected_campaign_preset);
    }
    queue_redraw();
}

void GrideliumApp::hold_classic_preset(int index, bool held) {
    if (classic_preparation) {
        classic_preparation->cards[static_cast<std::size_t>(index)].held = held;
    }
}

void GrideliumApp::animate_classic_preparation(float delta) {
    auto& view = *classic_preparation;
    const bool busy = generation.has_value();
    bool dirty = false;
    for (auto& card : view.cards) {
        card.button->set_disabled(busy);
        const float old_hover = card.hover;
        const float old_press = card.press;
        card.hover += std::clamp(static_cast<float>(!busy && card.button->is_hovered()) - card.hover, -9.0f * delta, 9.0f * delta);
        card.press += std::clamp(static_cast<float>(!busy && card.held) - card.press, -18.0f * delta, 18.0f * delta);
        dirty |= card.hover != old_hover || card.press != old_press;
    }
    view.start->set_disabled(busy);
    view.records->set_disabled(busy);
    if (view.resume) {
        view.resume->set_disabled(busy);
    }
    if (dirty) {
        queue_redraw();
    }
}

void GrideliumApp::layout_classic_preparation() {
    if (uses_neon_ui()) {
        layout_neon_preparation();
        return;
    }
    const auto layout = classic_paper_layout();
    const auto& view = *classic_preparation;
    form_frame->set_size(get_size());
    const auto place = [&](Control* item, float x, float y, float w, float h) {
        place_classic_paper_control(item, layout.rect(x, y, w, h));
    };
    if (uses_bureau_ui()) {
        place(view.back, 267, 12, 82, 56);
        place(view.home, 358, 12, 82, 56);
        for (std::size_t index = 0; index < view.cards.size(); ++index) {
            place(view.cards[index].button, 565 + 243 * index, 247, 228, 351);
        }
        if (view.resume) {
            place(view.resume, 548, 720, 317, 82);
            fit_bureau_button(view.resume, layout.font(29));
        }
        place(view.start, view.resume ? 883 : 575, 718, view.resume ? 322 : 593, 85);
        place(view.records, 1222, 720, 297, 82);
        place(generation_cancel_button, 1218, 835, 300, 51);
        place(status, 546, 849, 645, 44);
        fit_bureau_button(view.start, layout.font(33));
        fit_bureau_button(view.records, layout.font(27));
        fit_bureau_button(generation_cancel_button, layout.font(23));
        status->add_theme_font_size_override("font_size", layout.font(24));
        queue_redraw();
        return;
    }
    place(view.back, 35, 13, 80, 80);
    place(view.home, 134, 13, 80, 80);
    for (std::size_t index = 0; index < view.cards.size(); ++index) {
        place(view.cards[index].button, card_x[index], 264, 202, 342);
    }
    if (view.resume) {
        place(view.resume, 356, 779, 410, 103);
        place(view.start, 783, 789, 315, 83);
        view.resume->add_theme_font_size_override("font_size", layout.font(29));
        view.start->add_theme_font_size_override("font_size", layout.font(26));
    } else {
        place(view.start, 434, 770, 663, 120);
        view.start->add_theme_font_size_override("font_size", layout.font(46));
    }
    place(view.records, 1147, 786, 381, 91);
    view.records->add_theme_font_size_override("font_size", layout.font(32));
    place(generation_cancel_button, 1150, 886, 374, 43);
    generation_cancel_button->add_theme_font_size_override("font_size", layout.font(21));
    place(status, 411, 894, 680, 37);
    status->add_theme_font_size_override("font_size", layout.font(22));
    queue_redraw();
}

void GrideliumApp::draw_classic_preparation() {
    if (uses_neon_ui()) {
        draw_neon_preparation();
        return;
    }
    if (uses_bureau_ui()) {
        draw_bureau_preparation();
        return;
    }
    draw_classic_paper(classic_preparation_desk);
    const auto layout = classic_paper_layout();
    const auto& view = *classic_preparation;
    const auto say = [&](const String& value, Rect2 box, float units, Color color, const Ref<Font>& font) {
        classic_fitted_text(value, box, layout.font(units), color, font, HORIZONTAL_ALIGNMENT_CENTER);
    };
    const auto line = [&](float left, float right, float y, Color color) {
        const auto rule = layout.rect(left, y, right - left, 0);
        draw_line(rule.position, rule.get_end(), color, std::max(1.0f, layout.scale), true);
    };
    const auto picture = [&](const Ref<Texture2D>& art, Rect2 box, Color tint = Color(1, 1, 1)) {
        if (art.is_valid()) {
            draw_texture_rect(art, contained(art, box), false, tint);
        }
    };
    const auto& mission = *view.mission;
    say(chapter_name(campaign::Theme::Classic), layout.rect(124, 170, 376, 72), 56, ivory, classic_bold);
    line(166, 460, 246, brass);
    say(mission_name(mission.number), layout.rect(127, 253, 370, 55), 43, ivory, classic_regular_numerals);
    const float chip_x = view.best ? 153.0f : 223.0f;
    const auto chip = layout.rect(chip_x, 329, 165, 162);
    picture(classic_mission_chip, chip);
    say(String::num_int64(mission.number), chip, 88, ink, classic_numerals);
    if (view.best) {
        const auto& record = *view.best;
        picture(classic_medals[static_cast<std::size_t>(campaign::medal_for_points(record.points))],
            layout.rect(331, 322, 150, 171));
        line(174, 452, 511, brass);
        say(text("AWARD_BEST"), layout.rect(127, 523, 370, 45), 33, ivory, classic_bold);
        if (classic_preparation_laurel.is_valid()) {
            draw_texture_rect(classic_preparation_laurel, layout.rect(169, 576, 286, 74), false);
        }
        say(String::num_int64(record.points), layout.rect(220, 566, 185, 83), 74, ivory, classic_numerals);
        say(campaign_preset_name(record.preset), layout.rect(142, 647, 340, 36), 29, ivory, classic_font);
    } else {
        say(text("PREPARATION_NO_RESULT"), layout.rect(125, 510, 372, 48), 29, ivory, classic_font);
    }
    if (view.saved_preset) {
        const auto note = text("MISSION_SAVED_PRESET").replace("{preset}", campaign_preset_name(*view.saved_preset));
        const float y = view.best ? 678.0f : 587.0f;
        say(note + String::utf8("  ·  ") + view.saved_time, layout.rect(126, y, 355, 28), 22, ivory, classic_regular_numerals);
    }

    say(text("PREPARATION_TITLE"), layout.rect(599, 111, 854, 65), 54, ivory, classic_bold);
    line(742, 1306, 183, brass);
    line(629, 806, 225, brass.darkened(0.14f));
    line(1247, 1424, 225, brass.darkened(0.14f));
    const auto badge = layout.rect(806, 201, 441, 48);
    fill_panel(badge, Color{"e1c397"}, Color{"a97a41"}, layout.font(10));
    say(text("PREPARATION_MAXIMUM"), badge.grow(-7 * layout.scale), 24, ink, classic_bold);
    for (std::size_t index = 0; index < view.cards.size(); ++index) {
        const auto& card = view.cards[index];
        const auto preset = campaign::presets[index];
        const bool chosen = preset == selected_campaign_preset;
        const int maximum = campaign::preset_maximum(preset);
        const float x = card_x[index];
        const float y = 265 - 3 * card.hover + 4 * card.press - (chosen ? 3.0f : 0.0f);
        const auto plate = layout.rect(x, y, 202, 342);
        const Color tone = (chosen ? Color{"ffdf9e"} : Color{"fff7e7"})
            .lightened(0.32f * card.hover).darkened(0.09f * card.press);
        if (classic_preset_ceramic.is_valid()) {
            draw_texture_rect(classic_preset_ceramic, plate, false, tone);
        }
        if (chosen && classic_preset_brass.is_valid()) {
            draw_texture_rect(classic_preset_brass, plate, false);
        }
        const auto& medal = classic_medals[static_cast<std::size_t>(campaign::medal_for_points(maximum))];
        picture(medal, layout.rect(x + 47, y + 29, 108, 102), Color(1, 0.97f, 0.93f, chosen ? 0.86f : 0.74f));
        const auto title = campaign_preset_name(preset);
        const auto split = title.find(" ");
        if (preset == campaign::Preset::Expert && split > 0) {
            say(title.substr(0, split), layout.rect(x + 15, y + 128, 172, 31), 32, ink, classic_bold);
            say(title.substr(split + 1), layout.rect(x + 15, y + 158, 172, 31), 32, ink, classic_bold);
        } else {
            say(title, layout.rect(x + 15, y + 133, 172, 56), 34, ink, classic_bold);
        }
        line(x + 47, x + 155, y + 200, Color{"9c7746"});
        say(String::num_int64(maximum), layout.rect(x + 16, y + 212, 170, 70), 60, ink, classic_numerals);
        if (chosen) {
            picture(classic_preset_checkmark, layout.rect(x + 79, y + 285, 44, 32));
        }
    }

    const auto setup = campaign::setup(mission.tier, selected_campaign_preset);
    const auto details = layout.rect(674, 630, 700, 61);
    fill_panel(details, Color{"d7b47b"}, Color{"93622d"}, layout.font(16));
    fill_panel(details.grow(-4 * layout.scale), Color{"f4dfb6"}, Color{"ffe9ba"}, layout.font(13));
    say(campaign_puzzle_description(setup.difficulty),
        layout.rect(688, 632, 327, 58), 30, ink, classic_bold);
    say(text("PREPARATION_HELP").replace("{assistance}", assistance_name(setup.assistance)),
        layout.rect(1030, 632, 329, 58), 30, ink, classic_bold);
    const auto sep = layout.rect(1023, 647, 0, 28);
    draw_line(sep.position, sep.get_end(), Color{"936e40"}, std::max(1.0f, layout.scale), true);
}

} // namespace gridelium::presentation
