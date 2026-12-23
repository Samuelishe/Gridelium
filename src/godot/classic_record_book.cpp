#include "app.hpp"

#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/color_rect.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/option_button.hpp>
#include <godot_cpp/classes/panel_container.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/scroll_container.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/classes/style_box_texture.hpp>
#include <godot_cpp/classes/v_box_container.hpp>

#include <algorithm>

using namespace godot;

namespace gridelium::presentation {
namespace {

const Color ink = Color::hex(0x432412ff);
const Color caption = Color::hex(0x78502fff);
const Color ivory = Color::hex(0xf6dfb8ff);
constexpr std::array mission_columns{0.0f, 0.14f, 0.485f, 0.66f, 0.815f, 1.0f};
constexpr std::array summary_columns{0.0f, 0.14f, 0.49f, 0.73f, 1.0f};

float column_edge(bool mission, int index) {
    return mission ? mission_columns[index] : summary_columns[index];
}

String number(std::int64_t value) {
    return String::num_int64(value);
}

String elapsed_time(std::int64_t milliseconds) {
    const auto seconds = milliseconds / 1000;
    return number(seconds / 60) + ":" + number(seconds % 60).pad_zeros(2);
}

Ref<Texture2D> book_art(const char* file) {
    return ResourceLoader::get_singleton()->load(String("res://art/classic/records/") + file, "Texture2D");
}

Ref<StyleBoxFlat> paper_style(Color fill, Color border, int radius, int width = 1) {
    Ref<StyleBoxFlat> style;
    style.instantiate();
    style->set_bg_color(fill);
    style->set_border_color(border);
    style->set_border_width_all(width);
    style->set_corner_radius_all(radius);
    return style;
}

Ref<StyleBoxTexture> paper_texture(const Ref<Texture2D>& art, Color tint, float margin = 0) {
    Ref<StyleBoxTexture> style;
    style.instantiate();
    style->set_texture(art);
    style->set_modulate(tint);
    style->set_texture_margin(SIDE_LEFT, margin);
    style->set_texture_margin(SIDE_RIGHT, margin);
    if (margin > 0) {
        style->set_content_margin(SIDE_LEFT, 11);
        style->set_content_margin(SIDE_RIGHT, 11);
    }
    return style;
}

void bounds(Control& child, float left, float top, float right, float bottom, float inset = 0) {
    child.set_anchor_and_offset(SIDE_RIGHT, right, -inset);
    child.set_anchor_and_offset(SIDE_BOTTOM, bottom, 0);
    child.set_anchor_and_offset(SIDE_LEFT, left, inset);
    child.set_anchor_and_offset(SIDE_TOP, top, 0);
}

} // namespace

OptionButton* GrideliumApp::classic_paper_filter(const char* key) {
    const auto selector = book_art("filter.svg");
    const auto normal = paper_texture(selector, Color{"ffffff"}, 13);
    const auto hover = paper_texture(selector, Color{"fff1d8"}, 13);
    auto* item = memnew(OptionButton);
    item->set_clip_text(true);
    item->set_fit_to_longest_item(false);
    item->set_text_alignment(HORIZONTAL_ALIGNMENT_CENTER);
    item->set_accessibility_name(text(key));
    item->set_tooltip_text(text(key));
    if (uses_neon_ui()) {
        form_frame->add_child(item);
        return item;
    }
    item->add_theme_font_override("font", classic_font);
    item->add_theme_icon_override("arrow", book_art("arrow.svg"));
    item->add_theme_stylebox_override("normal", normal);
    item->add_theme_stylebox_override("hover", hover);
    item->add_theme_stylebox_override("pressed", hover);
    item->add_theme_stylebox_override("focus", paper_style(Color(0, 0, 0, 0), Color{"e6be78"}, 11, 2));
    for (const auto* state : {"font_color", "font_hover_color", "font_pressed_color", "font_focus_color"}) {
        item->add_theme_color_override(state, ink);
    }
    if (uses_bureau_ui()) {
        item->add_theme_font_override("font", bureau_font(true));
        item->add_theme_stylebox_override("normal", bureau_control_style(BureauFinish::Nickel));
        item->add_theme_stylebox_override("hover", bureau_control_style(BureauFinish::Nickel, BureauControl::Hover));
        item->add_theme_stylebox_override("pressed", bureau_control_style(BureauFinish::Nickel, BureauControl::Pressed));
    }
    form_frame->add_child(item);
    return item;
}

void GrideliumApp::classic_record_book_form() {
    load_classic_art();
    if (classic_book_cover.is_null()) {
        classic_book_cover = book_art("book.png");
        classic_book_laurel = book_art("laurel.svg");
    }
    form_frame = memnew(Control);
    form_frame->set_mouse_filter(MOUSE_FILTER_IGNORE);
    add_child(form_frame);
    auto& view = classic_record_book.emplace();
    view.back = classic_paper_button("BACK", Command::Back, "map/back.svg", true, false);
    view.home = classic_paper_button("MENU", Command::Home, "map/home.svg", true, false);

    const auto wood = book_art("tab.svg");
    const auto selected_tab = book_art("tab_selected.svg");
    const auto normal = paper_texture(wood, Color{"ffffff"}, 35);
    const auto hover = paper_texture(wood, Color{"ffe6c3"}, 35);
    const auto selected = paper_texture(selected_tab, Color{"ffffff"}, 35);
    const auto focus = paper_style(Color(0, 0, 0, 0), Color{"e6be78"}, 11, 2);
    constexpr std::array tab_names{"RECORD_CAMPAIGN", "RECORD_CHAPTERS", "RECORD_MISSIONS"};
    for (std::size_t index = 0; index < view.tabs.size(); ++index) {
        auto* tab = action_button(form_frame, tab_names[index], false);
        tab->set_custom_minimum_size({0, 0});
        tab->set_clip_text(true);
        tab->set_toggle_mode(true);
        if (uses_neon_ui()) {
            tab->connect("pressed", callable_mp(this, &GrideliumApp::ranking_scope_changed).bind(static_cast<int>(index)));
            view.tabs[index] = tab;
            continue;
        }
        tab->add_theme_font_override("font", classic_bold);
        tab->add_theme_stylebox_override("normal", normal);
        tab->add_theme_stylebox_override("hover", hover);
        tab->add_theme_stylebox_override("pressed", selected);
        tab->add_theme_stylebox_override("hover_pressed", selected);
        tab->add_theme_stylebox_override("focus", focus);
        tab->add_theme_color_override("font_color", ivory);
        tab->add_theme_color_override("font_hover_color", ivory.lightened(0.18f));
        tab->add_theme_color_override("font_focus_color", ivory);
        tab->add_theme_color_override("font_pressed_color", ink);
        if (uses_bureau_ui()) {
            tab->add_theme_font_override("font", bureau_font(true));
            tab->add_theme_stylebox_override("normal", bureau_control_style(BureauFinish::Nickel));
            tab->add_theme_stylebox_override("hover", bureau_control_style(BureauFinish::Nickel, BureauControl::Hover));
            tab->add_theme_stylebox_override("pressed", bureau_control_style(BureauFinish::Nickel, BureauControl::Selected));
            tab->add_theme_stylebox_override("hover_pressed", bureau_control_style(BureauFinish::Nickel, BureauControl::Selected));
            for (const auto* state : {"font_color", "font_hover_color", "font_pressed_color", "font_focus_color", "font_hover_pressed_color"}) {
                tab->add_theme_color_override(state, Color{"11263b"});
            }
        }
        tab->connect("pressed", callable_mp(this, &GrideliumApp::ranking_scope_changed).bind(static_cast<int>(index)));
        view.tabs[index] = tab;
    }
    constexpr std::array filter_names{"RATING_CHAPTER", "RATING_MISSION", "RATING_PRESET"};
    for (std::size_t index = 0; index < view.filters.size(); ++index) {
        view.filters[index] = classic_paper_filter(filter_names[index]);
    }
    auto* by_chapter = view.filters[0];
    ranking_chapter_box = by_chapter;
    for (const auto& chapter : campaign::chapters()) by_chapter->add_item(chapter_name(chapter.theme));
    by_chapter->select(ranking_chapter);
    by_chapter->connect("item_selected", callable_mp(this, &GrideliumApp::ranking_chapter_changed));
    ranking_mission_option = view.filters[1];
    ranking_mission_box = ranking_mission_option;
    update_ranking_missions();
    ranking_mission_option->connect("item_selected", callable_mp(this, &GrideliumApp::ranking_mission_changed));
    auto* by_preset = view.filters[2];
    ranking_preset_box = by_preset;
    by_preset->add_item(text("RECORD_ALL_PRESETS"));
    for (auto preset : campaign::presets) by_preset->add_item(campaign_preset_name(preset));
    by_preset->select(ranking_preset);
    by_preset->connect("item_selected", callable_mp(this, &GrideliumApp::ranking_preset_changed));

    view.scroll = memnew(ScrollContainer);
    view.scroll->set_horizontal_scroll_mode(ScrollContainer::SCROLL_MODE_DISABLED);
    view.scroll->set_vertical_scroll_mode(ScrollContainer::SCROLL_MODE_RESERVE);
    view.scroll->set_follow_focus(true);
    form_frame->add_child(view.scroll);
    ranking_body = memnew(VBoxContainer);
    ranking_body->set_h_size_flags(Control::SIZE_EXPAND_FILL);
    view.scroll->add_child(ranking_body);

    layout_classic_record_book();
    refresh_rankings();
    view.tabs[static_cast<std::size_t>(ranking_scope)]->grab_focus();
}

void GrideliumApp::layout_classic_record_book() {
    const auto layout = classic_paper_layout();
    auto& view = *classic_record_book;
    if (uses_neon_ui()) {
        form_frame->set_size(get_size());
        place_classic_paper_control(view.back, layout.rect(35, 21, 66, 54));
        place_classic_paper_control(view.home, layout.rect(113, 21, 66, 54));
        for (std::size_t i = 0; i < view.tabs.size(); ++i) {
            place_classic_paper_control(view.tabs[i], layout.rect(374 + i * 311, 187, 296, 60));
            view.tabs[i]->add_theme_font_size_override("font_size", layout.font(32));
        }
        for (std::size_t i = 0; i < view.filters.size(); ++i) {
            const float width = i == 0 ? 350 : 380;
            place_classic_paper_control(view.filters[i], layout.rect(241 + i * 397, 266, width, 58));
            view.filters[i]->add_theme_font_size_override("font_size", layout.font(27));
        }
        const float top = ranking_scope == 0 ? 337.0f : 404.0f;
        place_classic_paper_control(view.scroll, layout.rect(156, top, 1362, 855 - top));
        if (view.row_scale != layout.scale) {
            render_classic_record_rows();
        }
        queue_redraw();
        return;
    }
    form_frame->set_size(get_size());
    if (uses_bureau_ui()) {
        place_classic_paper_control(view.back, layout.rect(276, 12, 82, 57));
        place_classic_paper_control(view.home, layout.rect(371, 12, 82, 57));
        for (std::size_t index = 0; index < view.tabs.size(); ++index) {
            place_classic_paper_control(view.tabs[index], layout.rect(373 + index * 354, 222, 331, 71));
            view.tabs[index]->add_theme_font_size_override("font_size", layout.font(35));
        }
        constexpr std::array columns{351.0f, 772.0f, 1116.0f};
        constexpr std::array widths{405.0f, 327.0f, 325.0f};
        for (std::size_t index = 0; index < view.filters.size(); ++index) {
            place_classic_paper_control(view.filters[index], layout.rect(columns[index], 307, widths[index], 57));
            view.filters[index]->add_theme_font_size_override("font_size", layout.font(27));
        }
        const float y = ranking_scope == 0 ? 364.0f : 437.0f;
        place_classic_paper_control(view.scroll, layout.rect(349, y, 1094, 801 - y));
        if (view.row_scale != layout.scale) render_classic_record_rows();
        queue_redraw();
        return;
    }
    place_classic_paper_control(view.back, layout.rect(53, 19, 83, 83));
    place_classic_paper_control(view.home, layout.rect(145, 19, 83, 83));
    for (std::size_t index = 0; index < view.tabs.size(); ++index) {
        place_classic_paper_control(view.tabs[index], layout.rect(541 + 307 * index, 218, 304, 77));
        view.tabs[index]->add_theme_font_size_override("font_size", layout.font(35));
    }
    for (std::size_t index = 0; index < view.filters.size(); ++index) {
        place_classic_paper_control(view.filters[index], layout.rect(551 + 310 * index, 313, 274, 54));
        view.filters[index]->add_theme_font_size_override("font_size", layout.font(28));
    }
    const float shift = ranking_scope == 0 ? 52.0f : 0.0f;
    place_classic_paper_control(view.scroll, layout.rect(512, 479 - shift, 1003, 360 + shift));
    if (view.row_scale != layout.scale && (view.row_scale > 0 || !view.rows.empty())) {
        render_classic_record_rows();
    } else {
        view.row_scale = layout.scale;
    }
    queue_redraw();
}

void GrideliumApp::render_classic_record_rows() {
    auto& view = *classic_record_book;
    const auto layout = classic_paper_layout();
    const bool bureau = uses_bureau_ui();
    const bool neon = uses_neon_ui();
    view.row_scale = layout.scale;
    while (ranking_body->get_child_count()) {
        auto* existing = ranking_body->get_child(0);
        ranking_body->remove_child(existing);
        existing->queue_free();
    }
    view.scroll->set_v_scroll(0);
    ranking_body->add_theme_constant_override("separation", layout.font(14) / 2);
    const auto notice = [&](const String& message, float height) {
        auto* item = label(ranking_body, message, layout.font(25));
        item->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_CENTER);
        item->set_vertical_alignment(VERTICAL_ALIGNMENT_CENTER);
        item->set_custom_minimum_size({0, height * layout.scale});
        item->add_theme_font_override("font", neon ? ui_theme->get_default_font() : bureau ? bureau_font() : classic_font);
        item->add_theme_color_override("font_color", neon ? Color{"dfc4ef"} : caption);
    };
    for (const auto& name : ranking_errors) {
        notice(text("RATING_PROFILE_ERROR").replace("{name}", String::utf8(name.c_str())), 52);
    }
    if (ranking_scope == 0 ||
        (ranking_scope > 0 && (campaign::chapters()[static_cast<std::size_t>(ranking_chapter)].theme == campaign::Theme::Blueprint ||
        campaign::chapters()[static_cast<std::size_t>(ranking_chapter)].theme == campaign::Theme::Neon))) {
        notice(text("BUREAU_RANKING_CURRENT"), 48);
    }
    if (view.rows.empty()) {
        notice(text("RATING_EMPTY"), 194);
        return;
    }

    const bool mission = ranking_scope == 2;
    const auto wreath = book_art("place.svg");
    const std::array accents{Color{"9a6a26"}, Color{"7d7770"}, Color{"975d39"}};
    for (const auto& result : view.rows) {
        auto* row = memnew(Control);
        row->set_custom_minimum_size({0, (neon ? 78.0f : mission ? (bureau ? 84.0f : 112.0f) : 78.0f) * layout.scale});
        row->set_h_size_flags(Control::SIZE_EXPAND_FILL);
        row->set_mouse_filter(MOUSE_FILTER_IGNORE);
        ranking_body->add_child(row);
        const bool podium = result.place >= 1 && result.place <= 3;
        const auto metal = podium ? accents[static_cast<std::size_t>(result.place - 1)] : Color{"b48d62"};
        auto* panel = memnew(PanelContainer);
        panel->set_mouse_filter(MOUSE_FILTER_IGNORE);
        if (neon) {
            const bool own = result.id == loaded_profile_id;
            panel->add_theme_stylebox_override("panel", paper_style(own ? Color{"163456"} : Color{"24123b"},
                own ? Color{"63ddef"} : Color{"63347f"}, 4, 1));
        } else {
            panel->add_theme_stylebox_override("panel", paper_style(podium ? Color(0.99f, 0.91f, 0.72f, 0.49f) :
                Color(0.99f, 0.94f, 0.81f, 0.28f), metal, layout.font(13), podium ? 2 : 1));
        }
        row->add_child(panel);
        bounds(*panel, 0, 0, 1, 1);
        for (int index = 1; index < (mission ? 5 : 4); ++index) {
            auto* rule = memnew(ColorRect);
            rule->set_color(neon ? Color{"53316e"} : Color(0.56f, 0.36f, 0.18f, 0.35f));
            rule->set_mouse_filter(MOUSE_FILTER_IGNORE);
            row->add_child(rule);
            const auto edge = column_edge(mission, index);
            rule->set_anchor_and_offset(SIDE_RIGHT, edge, 1);
            rule->set_anchor_and_offset(SIDE_BOTTOM, 0.91f, 0);
            rule->set_anchor_and_offset(SIDE_LEFT, edge, 0);
            rule->set_anchor_and_offset(SIDE_TOP, 0.09f, 0);
        }

        if (podium && !bureau && !neon) {
            auto* leaves = memnew(PanelContainer);
            leaves->set_mouse_filter(MOUSE_FILTER_IGNORE);
            leaves->add_theme_stylebox_override("panel", paper_texture(wreath, metal.lightened(0.25f)));
            row->add_child(leaves);
            bounds(*leaves, 0.014f, 0.10f, 0.126f, 0.90f);
        }

        const auto field = [&](int index, const String& value, float font_size, const Ref<Font>& face,
                               HorizontalAlignment align, float top = 0, float bottom = 1) {
            auto* item = memnew(Label);
            item->set_text(value);
            item->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
            item->set_clip_text(true);
            item->set_horizontal_alignment(align);
            item->set_vertical_alignment(VERTICAL_ALIGNMENT_CENTER);
            item->add_theme_font_override("font", neon ? ui_theme->get_default_font() : bureau ? bureau_font(index != 4) : face);
            item->add_theme_font_size_override("font_size", layout.font(font_size));
            item->add_theme_color_override("font_color", neon ? Color{"fbf4ff"} : ink);
            row->add_child(item);
            bounds(*item, column_edge(mission, index), top, column_edge(mission, index + 1), bottom, 9 * layout.scale);
            return item;
        };
        field(0, number(result.place), podium ? 48 : 34, classic_numerals, HORIZONTAL_ALIGNMENT_CENTER);
        auto* name = field(1, String::utf8(result.name.c_str()), 36, classic_bold, HORIZONTAL_ALIGNMENT_LEFT,
                           0, mission ? 0.66f : 1.0f);
        name->set_mouse_filter(MOUSE_FILTER_PASS);
        name->set_tooltip_text(name->get_text());
        field(2, number(result.points), podium ? 54 : 39, classic_numerals, HORIZONTAL_ALIGNMENT_CENTER);
        if (mission && result.record) {
            const auto& record = *result.record;
            field(3, elapsed_time(record.elapsed_ms), 35, classic_numerals, HORIZONTAL_ALIGNMENT_CENTER);
            auto* level = field(4, campaign_preset_name(record.preset), 25, classic_font, HORIZONTAL_ALIGNMENT_CENTER);
            level->set_mouse_filter(MOUSE_FILTER_PASS);
            level->set_tooltip_text(campaign_puzzle_description(record.difficulty));
            const auto tools = text("RECORD_CHECKS") + ": " + number(record.checks_used) + String::utf8("  ·  ") +
                text("RECORD_REVEALS") + ": " + number(record.reveals_used);
            auto* info = field(1, tools, 20, classic_italic, HORIZONTAL_ALIGNMENT_LEFT, 0.60f, 0.96f);
            info->add_theme_color_override("font_color", neon ? Color{"d3b3e7"} : caption);
            info->set_mouse_filter(MOUSE_FILTER_PASS);
            info->set_tooltip_text(tools);
        } else {
            field(3, number(result.missions), 34, classic_numerals, HORIZONTAL_ALIGNMENT_CENTER);
        }
    }
}

void GrideliumApp::draw_classic_record_book() {
    if (uses_neon_ui()) {
        draw_neon_background();
        const auto p = classic_paper_layout();
        const auto font = ui_theme->get_default_font();
        draw_neon_panel(p.rect(120, 102, 1432, 796), Color{"160c29"}, Color{"a34dd8"}, 25 * p.scale);
        classic_fitted_text(chapter_name(campaign::Theme::Neon).to_upper(), p.rect(207, 19, 235, 60), p.font(44),
            Color{"fff2ff"}, font);
        classic_fitted_text(text("RANKINGS"), p.rect(402, 113, 870, 62), p.font(53), Color{"fff2ff"}, font);
        const float y = ranking_scope == 0 ? 266.0f : 333.0f;
        draw_neon_panel(p.rect(156, y, 1346, 59), Color{"231138"}, Color{"754797"}, 10 * p.scale);
        constexpr std::array mission_fields{"RECORD_PLACE", "RECORD_PLAYER", "CLASSIC_CHAPTER_POINTS", "TIME", "RECORD_PRESET"};
        constexpr std::array summary{"RECORD_PLACE", "RECORD_PLAYER", "CLASSIC_CHAPTER_POINTS", "CLASSIC_MISSIONS_CLEARED"};
        const bool mission = ranking_scope == 2;
        for (int i = 0; i < (mission ? 5 : 4); ++i) {
            const float offset = column_edge(mission, i);
            const float width = column_edge(mission, i + 1) - offset;
            classic_fitted_text(text(mission ? mission_fields[i] : summary[i]),
                p.rect(156 + offset * 1346 + 9, y + 4, width * 1346 - 18, 51), p.font(28), Color{"efd9fc"}, font,
                i == 1 ? HORIZONTAL_ALIGNMENT_LEFT : HORIZONTAL_ALIGNMENT_CENTER);
        }
        return;
    }
    if (uses_bureau_ui()) {
        draw_classic_paper(bureau_art(BureauArt::Records));
        const auto p = classic_paper_layout();
        bureau_header(chapter_name(campaign::Theme::Blueprint), 468, 896);
        classic_fitted_text(text("RANKINGS"), p.rect(427, 128, 960, 78), p.font(59),
                            Color{"11283b"}, bureau_font(true));
        const float y = ranking_scope == 0 ? 306.0f : 379.0f;
        const auto header = p.rect(347, y, 1094, 59);
        fill_panel(header, Color{"152e49"}, Color{"657e90"}, 4);
        constexpr std::array missions{"RECORD_PLACE", "RECORD_PLAYER", "CLASSIC_CHAPTER_POINTS", "TIME", "RECORD_PRESET"};
        constexpr std::array summary{"RECORD_PLACE", "RECORD_PLAYER", "CLASSIC_CHAPTER_POINTS", "CLASSIC_MISSIONS_CLEARED"};
        const bool show_mission = ranking_scope == 2;
        for (int index = 0; index < (show_mission ? 5 : 4); ++index) {
            const float left = column_edge(show_mission, index);
            const float width = column_edge(show_mission, index + 1) - left;
            classic_fitted_text(text(show_mission ? missions[index] : summary[index]),
                p.rect(347 + left * 1073, y + 3, width * 1073, 52), p.font(28), Color{"f4e3c7"}, bureau_font(true));
        }
        return;
    }
    draw_classic_paper(classic_book_cover);
    const auto layout = classic_paper_layout();
    const auto say = [&](const String& value, Rect2 box, float size, Color color, const Ref<Font>& font) {
        classic_fitted_text(value, box, layout.font(size), color, font, HORIZONTAL_ALIGNMENT_CENTER);
    };
    if (classic_book_laurel.is_valid()) {
        draw_texture_rect(classic_book_laurel, layout.rect(582, 94, 790, 106), false);
    }
    say(text("RANKINGS"), layout.rect(698, 87, 582, 101), 76, ink, classic_bold);
    if (ranking_scope > 0) {
        const auto& chapter = campaign::chapters()[static_cast<std::size_t>(ranking_chapter)];
        say(text("RECORD_CHAPTER_NUMBER").replace("{number}", number(ranking_chapter + 1)),
            layout.rect(245, 246, 217, 42), 30, ivory, classic_regular_numerals);
        say(chapter_name(chapter.theme), layout.rect(249, 289, 208, 53), 36, ivory, classic_bold);
    } else {
        say(text("RECORD_CAMPAIGN"), layout.rect(249, 266, 208, 65), 34, ivory, classic_bold);
    }
    const float shift = ranking_scope == 0 ? 52.0f : 0.0f;
    const auto left = layout.rect(527, 402 - shift, 441, 0);
    const auto right = layout.rect(1004, 402 - shift, 477, 0);
    for (const auto& rule : {left, right}) {
        draw_line(rule.position, rule.get_end(), caption, std::max(1.0f, 1.5f * layout.scale), true);
    }
    const auto diamond = layout.rect(986, 402 - shift, 0, 0).position;
    draw_polyline(PackedVector2Array({diamond + Vector2(0, -9) * layout.scale, diamond + Vector2(7, 0) * layout.scale,
        diamond + Vector2(0, 9) * layout.scale, diamond + Vector2(-7, 0) * layout.scale,
        diamond + Vector2(0, -9) * layout.scale}), caption, std::max(1.0f, 1.5f * layout.scale), true);

    const bool mission = ranking_scope == 2;
    constexpr std::array mission_heads{"RECORD_PLACE", "RECORD_PLAYER", "CLASSIC_CHAPTER_POINTS", "TIME", "RECORD_PRESET"};
    constexpr std::array summary_heads{"RECORD_PLACE", "RECORD_PLAYER", "CLASSIC_CHAPTER_POINTS", "CLASSIC_MISSIONS_CLEARED"};
    const float width = 1003 * layout.scale - 12;
    const auto header_x = layout.rect(512, 0, 0, 0).position.x;
    const auto header_y = layout.rect(0, 423 - shift, 0, 0).position.y;
    for (int index = 0; index < (mission ? 5 : 4); ++index) {
        const float left_edge = column_edge(mission, index);
        const float right_edge = column_edge(mission, index + 1);
        const Rect2 box(header_x + left_edge * width, header_y, (right_edge - left_edge) * width, 49 * layout.scale);
        say(text(mission ? mission_heads[index] : summary_heads[index]), box, 29, ink, classic_bold);
        if (index > 0) {
            draw_line(box.position + Vector2(0, 8) * layout.scale, box.position + Vector2(0, 42) * layout.scale,
                      Color(0.47f, 0.30f, 0.15f, 0.57f), 1, true);
        }
    }
}

} // namespace gridelium::presentation
