#include "app.hpp"

#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/font.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/classes/style_box_texture.hpp>

#include <algorithm>
#include <cmath>

using namespace godot;

namespace gridelium::presentation {
namespace {

const Color ink = Color::hex(0x3e200fff);
const Color ivory = Color::hex(0xf6dcabff);
const Color brass = Color::hex(0xc4914dff);

String number(std::int64_t value) {
    return String::num_int64(value);
}

String fraction(int value, int maximum) {
    return number(value) + " / " + number(maximum);
}

String elapsed_time(std::int64_t milliseconds) {
    const auto seconds = milliseconds / 1000;
    return number(seconds / 60) + ":" + number(seconds % 60).pad_zeros(2);
}

Ref<Texture2D> artwork(const char* file) {
    return ResourceLoader::get_singleton()->load(String("res://art/classic/") + file, "Texture2D");
}

Ref<StyleBoxTexture> skin(const Ref<Texture2D>& image, Color tint, bool icon) {
    Ref<StyleBoxTexture> result;
    result.instantiate();
    result->set_texture(image);
    result->set_modulate(tint);
    if (!icon) {
        result->set_texture_margin(SIDE_LEFT, 31);
        result->set_texture_margin(SIDE_RIGHT, 31);
        result->set_content_margin(SIDE_LEFT, 15);
        result->set_content_margin(SIDE_RIGHT, 15);
    }
    return result;
}

const campaign::Mission* next_mission_after(std::string_view id) {
    bool previous = false;
    for (const auto& chapter : campaign::chapters()) {
        for (const auto& group : chapter.groups) {
            for (const auto& mission : group.missions) {
                if (previous) return &mission;
                previous = mission.id == id;
            }
        }
    }
    return nullptr;
}

} // namespace

Rect2 GrideliumApp::ClassicPaperLayout::rect(float x, float y, float width, float height) const {
    return Rect2(origin + Vector2(x, y) * scale, Vector2(width, height) * scale);
}

int GrideliumApp::ClassicPaperLayout::font(float size) const {
    return std::max(11, static_cast<int>(std::lround(size * scale)));
}

GrideliumApp::ClassicPaperLayout GrideliumApp::classic_paper_layout() const {
    const auto area = get_size();
    constexpr Vector2 design(1672, 941);
    const float scale = std::max(0.01f, std::min(area.x / design.x, area.y / design.y));
    return {(area - design * scale) * 0.5f, scale};
}

void GrideliumApp::draw_classic_paper(const Ref<Texture2D>& image) {
    draw_background();
    if (image.is_valid()) {
        draw_texture_rect(image, classic_paper_layout().rect(0, 0, 1672, 941), false);
    }
}

void GrideliumApp::place_classic_paper_control(Control* control, const Rect2& box) {
    control->set_position(box.position);
    control->set_size(box.size);
}

void GrideliumApp::classic_fitted_text(const String& value, const Rect2& box, int size, Color color,
                                       const Ref<Font>& face, HorizontalAlignment alignment) {
    if (face.is_null() || box.size.x < 1 || box.size.y < 1 || value.is_empty()) return;
    const auto measure = [&](const String& title, int height) {
        return face->get_string_size(title, HORIZONTAL_ALIGNMENT_LEFT, -1, height).x;
    };
    const float desired = measure(value, size);
    const float font_height = face->get_height(size);
    const float scale = std::min({1.0f, box.size.x / std::max(1.0f, desired), box.size.y / std::max(1.0f, font_height)});
    const int fitted = std::max(1, static_cast<int>(size * scale));
    const float baseline = (face->get_ascent(fitted) - face->get_descent(fitted)) * 0.5f;
    const float width = std::min(box.size.x, measure(value, fitted));
    const float offset = alignment == HORIZONTAL_ALIGNMENT_RIGHT ? box.size.x - width :
        alignment == HORIZONTAL_ALIGNMENT_CENTER ? (box.size.x - width) * 0.5f : 0.0f;
    draw_string(face, Vector2(box.position.x + offset, box.get_center().y + baseline), value,
                HORIZONTAL_ALIGNMENT_LEFT, static_cast<int>(std::ceil(box.size.x)), fitted, color);
}

Button* GrideliumApp::classic_paper_button(const char* key, Command command, const char* asset, bool icon, bool light) {
    auto* item = button(form_frame, key, command);
    item->set_custom_minimum_size({0, 0});
    item->set_clip_text(true);
    item->set_accessibility_name(text(key));
    if (icon) {
        item->set_text("");
        item->set_tooltip_text(text(key));
    }
    if (uses_neon_ui()) {
        if (light) {
            item->set_theme_type_variation("NeonPrimary");
        }
        if (icon) {
            const auto file = command == Command::Back ? "res://art/back.svg" : "res://art/home.svg";
            item->set_button_icon(ResourceLoader::get_singleton()->load(file, "Texture2D"));
            item->set_expand_icon(true);
            item->set_icon_alignment(HORIZONTAL_ALIGNMENT_CENTER);
            item->add_theme_constant_override("icon_max_width", 28);
        }
        return item;
    }
    if (uses_bureau_ui()) {
        const auto finish = light ? BureauFinish::Nickel : BureauFinish::Steel;
        item->add_theme_stylebox_override("normal", bureau_control_style(finish));
        item->add_theme_stylebox_override("hover", bureau_control_style(finish, BureauControl::Hover));
        item->add_theme_stylebox_override("pressed", bureau_control_style(finish, BureauControl::Pressed));
        item->add_theme_stylebox_override("disabled", bureau_control_style(finish, BureauControl::Disabled));
        item->add_theme_font_override("font", bureau_font(true));
        for (const auto* state : {"font_color", "font_hover_color", "font_pressed_color", "font_focus_color", "font_disabled_color"}) {
            item->add_theme_color_override(state, light ? Color{"11283b"} : Color{"f5e5c8"});
        }
        if (icon) {
            const auto file = command == Command::Back ? "res://art/back.svg" : "res://art/home.svg";
            item->set_button_icon(ResourceLoader::get_singleton()->load(file, "Texture2D"));
            item->set_expand_icon(true);
            item->set_icon_alignment(HORIZONTAL_ALIGNMENT_CENTER);
            item->add_theme_constant_override("icon_max_width", 35);
        }
        return item;
    }
    const auto image = artwork(asset);
    item->add_theme_stylebox_override("normal", skin(image, Color{"ffffff"}, icon));
    item->add_theme_stylebox_override("hover", skin(image, Color{"ffeecf"}, icon));
    item->add_theme_stylebox_override("pressed", skin(image, Color{"ceaa80"}, icon));
    item->add_theme_stylebox_override("disabled", skin(image, Color{"ad957d"}, icon));
    Ref<StyleBoxFlat> focus;
    focus.instantiate();
    focus->set_draw_center(false);
    focus->set_border_width_all(2);
    focus->set_border_color(light ? Color{"81542d"} : Color{"ffe3a6"});
    focus->set_corner_radius_all(icon ? 30 : 13);
    item->add_theme_stylebox_override("focus", focus);
    item->add_theme_font_override("font", classic_bold);
    for (const auto* state : {"font_color", "font_hover_color", "font_pressed_color", "font_focus_color", "font_disabled_color"}) {
        item->add_theme_color_override(state, light ? ink : ivory);
    }
    return item;
}

const Ref<Texture2D>& GrideliumApp::classic_medal_texture(campaign::Medal medal) {
    constexpr std::array files{"award/bronze.png", "award/silver.png", "award/gold.png", "award/platinum.png"};
    const auto index = static_cast<std::size_t>(medal);
    auto& texture = classic_medals[index];
    if (texture.is_null()) {
        texture = artwork(files[index]);
    }
    return texture;
}

void GrideliumApp::classic_victory_form() {
    load_classic_art();
    if (classic_award_case.is_null()) {
        classic_award_case = artwork("award/case.png");
        classic_award_laurel = artwork("award/laurel.svg");
        classic_award_plaque = artwork("award/plaque.svg");
    }
    form_frame = memnew(Control);
    form_frame->set_mouse_filter(MOUSE_FILTER_IGNORE);
    add_child(form_frame);

    auto& view = classic_victory.emplace();
    view.back = classic_paper_button("BACK", Command::Back, "map/back.svg", true, false);
    view.home = classic_paper_button("MENU", Command::Home, "map/home.svg", true, false);
    view.map = classic_paper_button("AWARD_MAP", Command::CampaignMap, "award/dark_action.svg", false, false);
    view.next_button = classic_paper_button("AWARD_NEXT", Command::CampaignNext, "map/action.svg", false, true);
    view.retry = classic_paper_button("MISSION_RETRY_SAVE", Command::CampaignRetrySave, "map/action.svg", false, true);
    if (uses_bureau_ui() || uses_neon_ui()) {
        view.replay = classic_paper_button("MISSION_REPLAY", Command::CampaignReplay, "map/action.svg", false, true);
        view.replay->set_visible(mission_result.has_value());
        view.next_button->hide();
    }
    view.retry->set_visible(!mission_result);
    status = memnew(Label);
    status->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_CENTER);
    status->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
    status->add_theme_font_override("font", classic_font);
    status->add_theme_color_override("font_color", ink);
    form_frame->add_child(status);
    if (mission_result) {
        const auto& record = *mission_result;
        classic_medal_texture(campaign::medal_for_points(record.points));
        view.started_ms = now_ms();
        view.new_best = !mission_previous_best || campaign::better_record(record, *mission_previous_best);
        view.best = std::max(record.points, mission_previous_best ? mission_previous_best->points : 0);
        const auto* chapter = campaign::chapter_for(record.mission_id);
        if (chapter && player_store) {
            if (const auto data = player_store->campaign_state()) {
                const campaign::Progress progress(data->records, content_access());
                view.chapter_points = progress.total(chapter->id);
                view.chapter_maximum = campaign::chapter_maximum(*chapter);
                view.highest = progress.highest(record.mission_id);
                const auto* next = next_mission_after(record.mission_id);
                if (next && progress.unlocked(next->id)) view.next = next;
            }
        }
    }
    view.next_button->set_disabled(!view.next);
    layout_classic_victory();
    (view.retry->is_visible() ? view.retry : view.replay ? view.replay : view.next ? view.next_button : view.map)->grab_focus();
}

void GrideliumApp::open_next_campaign_mission() {
    if (!classic_victory || !classic_victory->next || !mission_result || !player_store) return;
    const auto* next = classic_victory->next;
    const auto* chapter = campaign::chapter_for(next->id);
    const auto data = player_store->campaign_state();
    if (!chapter || !data) {
        notify_message("DATA_ERROR");
        return;
    }
    if (!campaign::Progress(data->records, content_access()).unlocked(next->id) ||
        !activate_chapter_shell(chapter->theme) || !return_to_campaign_map()) return;
    selected_chapter_id = chapter->id;
    selected_mission_id = next->id;
    selected_campaign_preset = data->preferences.last_preset;
    show(Screen::Mission);
}

void GrideliumApp::replay_accepted_mission() {
    if (mission_result && player_store && return_to_campaign_map()) {
        show(Screen::Mission);
    }
}

void GrideliumApp::layout_classic_victory() {
    if (uses_neon_ui()) {
        layout_neon_victory();
        return;
    }
    const auto layout = classic_paper_layout();
    const auto& view = *classic_victory;
    form_frame->set_size(get_size());
    if (uses_bureau_ui()) {
        place_classic_paper_control(view.back, layout.rect(246, 12, 80, 56));
        place_classic_paper_control(view.home, layout.rect(342, 12, 80, 56));
        place_classic_paper_control(view.map, layout.rect(525, 740, 453, 91));
        place_classic_paper_control(view.replay, layout.rect(1011, 740, 480, 91));
        place_classic_paper_control(view.retry, layout.rect(839, 441, 385, 69));
        for (auto* button : {view.map, view.replay, view.retry}) {
            fit_bureau_button(button, layout.font(36));
        }
        place_classic_paper_control(status, layout.rect(536, 708, 961, 32));
        status->add_theme_font_size_override("font_size", layout.font(23));
        queue_redraw();
        return;
    }
    place_classic_paper_control(view.back, layout.rect(46, 18, 82, 82));
    place_classic_paper_control(view.home, layout.rect(131, 18, 82, 82));
    place_classic_paper_control(view.next_button, layout.rect(333, 808, 527, 99));
    place_classic_paper_control(view.map, layout.rect(927, 819, 403, 81));
    place_classic_paper_control(view.retry, layout.rect(984, 374, 463, 73));
    view.next_button->add_theme_font_size_override("font_size", layout.font(37));
    view.map->add_theme_font_size_override("font_size", layout.font(31));
    view.retry->add_theme_font_size_override("font_size", layout.font(29));
    place_classic_paper_control(status, layout.rect(1000, 744, 436, 39));
    status->add_theme_font_size_override("font_size", layout.font(17));
    queue_redraw();
}

void GrideliumApp::draw_classic_victory() {
    if (uses_neon_ui()) {
        draw_neon_victory();
        return;
    }
    if (uses_bureau_ui()) {
        draw_bureau_victory();
        return;
    }
    draw_classic_paper(classic_award_case);
    const auto pane = classic_paper_layout();
    const auto& view = *classic_victory;
    const auto say = [&](const String& text, Rect2 box, int units, Color color, const Ref<Font>& font,
                         HorizontalAlignment align = HORIZONTAL_ALIGNMENT_CENTER) {
        classic_fitted_text(text, box, pane.font(units), color, font, align);
    };
    const auto divider = [&](float left, float right, float y, Color color) {
        const auto rule = pane.rect(left, y, right - left, 0);
        draw_line(rule.position, rule.get_end(), color, std::max(1.0f, pane.scale), true);
    };

    if (classic_award_laurel.is_valid()) {
        draw_texture_rect(classic_award_laurel, pane.rect(320, 82, 506, 84), false);
    }
    say(text("VICTORY"), pane.rect(373, 78, 402, 64), 40, ivory, classic_bold);
    divider(438, 713, 150, brass);
    if (const auto* mission = campaign::find_mission(playing_mission_id)) {
        say(chapter_name(campaign::Theme::Classic) + String::utf8("  ·  ") + mission_name(mission->number),
            pane.rect(335, 153, 478, 55), 30, ivory, classic_regular_numerals);
    }
    say(text("AWARD_RESULT"), pane.rect(983, 96, 467, 65), 50, ink, classic_bold);
    divider(1060, 1377, 175, brass.darkened(0.20f));
    if (!mission_result) {
        say(text("MISSION_UNSAVED"), pane.rect(982, 258, 468, 79), 29, ink, classic_font);
        return;
    }

    const auto& record = *mission_result;
    const auto t = std::clamp(static_cast<float>(now_ms() - view.started_ms) / 620.0f, 0.0f, 1.0f);
    const auto eased = 1.0f - (1.0f - t) * (1.0f - t);
    const auto medal = static_cast<std::size_t>(campaign::medal_for_points(record.points));
    const auto& medal_art = classic_medals[medal];
    if (medal_art.is_valid()) {
        const auto full = pane.rect(371, 204, 393, 350);
        const auto native = medal_art->get_size();
        const auto extent = native * std::min(full.size.x / native.x, full.size.y / native.y) * (0.90f + 0.10f * eased);
        const auto center = full.get_center() - Vector2(0, (1.0f - eased) * 6 * pane.scale);
        draw_texture_rect(medal_art, Rect2(center - extent * 0.5f, extent), false, Color(1, 1, 1, 0.55f + 0.45f * eased));
    }
    const int count = static_cast<int>(std::lround(record.points * eased));
    say(fraction(count, campaign::preset_maximum(record.preset)), pane.rect(322, 549, 500, 89), 83, ivory, classic_numerals);
    constexpr std::array names{"AWARD_BRONZE", "AWARD_SILVER", "AWARD_GOLD", "AWARD_PLATINUM"};
    say(text(names[medal]) + String::utf8("  ·  ") + text("AWARD_ATTEMPT_POINTS"),
        pane.rect(328, 639, 490, 46), 27, ivory, classic_font);
    if (view.new_best) {
        const auto badge = pane.rect(366, 685, 414, 57);
        if (classic_award_plaque.is_valid()) {
            draw_texture_rect(classic_award_plaque, badge, false);
        } else {
            fill_panel(badge, brass, ink);
        }
        say(text("MISSION_NEW_RECORD"), badge.grow(-4 * pane.scale), 27, ink, classic_bold);
    }

    const std::array rows{
        std::pair{"MISSION_PRESET", campaign_preset_name(record.preset)},
        std::pair{"TIME", elapsed_time(record.elapsed_ms)},
        std::pair{"RECORD_CHECKS", number(record.checks_used)},
        std::pair{"RECORD_REVEALS", number(record.reveals_used)},
        std::pair{"AWARD_GAIN", String("+") + number(mission_score_gain)},
        std::pair{"AWARD_BEST", number(view.best)}
    };
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const float y = 198.0f + 54.0f * i;
        say(text(rows[i].first), pane.rect(1000, y, 278, 52), 30, ink, classic_font, HORIZONTAL_ALIGNMENT_LEFT);
        say(rows[i].second, pane.rect(1280, y, 154, 52), 32, ink,
            i == 0 ? classic_font : classic_numerals, HORIZONTAL_ALIGNMENT_RIGHT);
        if (i + 1 < rows.size()) divider(1001, 1433, y + 56, Color(0.52f, 0.31f, 0.13f, 0.43f));
    }
    divider(1064, 1370, 550, brass.darkened(0.18f));
    if (view.chapter_points) {
        const int start = std::max(0, *view.chapter_points - mission_score_gain);
        const int progress = start + static_cast<int>(std::lround((*view.chapter_points - start) * eased));
        say(text("AWARD_CHAPTER_PROGRESS"), pane.rect(1001, 571, 272, 53), 30, ink, classic_font, HORIZONTAL_ALIGNMENT_LEFT);
        say(fraction(progress, view.chapter_maximum), pane.rect(1273, 571, 171, 53), 31, ink, classic_numerals,
            HORIZONTAL_ALIGNMENT_RIGHT);
        const auto track = pane.rect(998, 635, 451, 30);
        fill_panel(track, Color{"69482a"}, Color{"523118"}, pane.font(13));
        fill_panel(track.grow(-2 * pane.scale), Color{"392416"}, Color{"dba457"}, pane.font(11));
        const auto inner = track.grow(-5 * pane.scale);
        const float percent = view.chapter_maximum > 0 ? std::clamp(static_cast<float>(progress) / view.chapter_maximum, 0.0f, 1.0f) : 0;
        if (percent > 0) {
            const Rect2 fill(inner.position, Vector2(inner.size.x * percent, inner.size.y));
            fill_panel(fill, Color{"d6a353"}, Color{"ffe2a1"}, pane.font(8));
        }
    } else {
        say(text("DATA_ERROR"), pane.rect(1000, 572, 436, 72), 22, ink, classic_font);
    }
    const auto best_preset = view.highest.value_or(record.preset);
    say(campaign_puzzle_description(record.difficulty),
        pane.rect(998, 668, 450, 23), 18, ink, classic_font);
    say(text("MISSION_HIGHEST").replace("{preset}", campaign_preset_name(best_preset)),
        pane.rect(998, 691, 450, 23), 18, ink, classic_font);
    if (mission_previous_best) {
        say(text("MISSION_PREVIOUS").replace("{points}", number(mission_previous_best->points)),
            pane.rect(998, 715, 450, 23), 18, ink, classic_regular_numerals);
    }
}

} // namespace gridelium::presentation
