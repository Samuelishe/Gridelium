#include "app.hpp"

#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/font.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>

#include <algorithm>
#include <cmath>

using namespace godot;

namespace gridelium::presentation {
namespace {

const Color cream = Color::hex(0xf7e0baff);
const Color brass = Color::hex(0xe6bc7fff);
const Color ink = Color::hex(0x311b0fff);

struct MapGeometry {
    Vector2 origin;
    float scale;

    Rect2 rect(float x, float y, float width, float height) const {
        return Rect2(origin + Vector2(x, y) * scale, Vector2(width, height) * scale);
    }

    int font(float units) const {
        return std::max(11, static_cast<int>(std::lround(units * scale)));
    }
};

MapGeometry map_geometry(Vector2 area) {
    constexpr Vector2 design(1672, 941);
    const float scale = std::max(0.01f, std::min(area.x / design.x, area.y / design.y));
    return {(area - design * scale) * 0.5f, scale};
}

void position(Control* node, const Rect2& bounds) {
    node->set_position(bounds.position);
    node->set_size(bounds.size);
}

void clear_button_surface(Button& item) {
    Ref<StyleBoxFlat> empty;
    empty.instantiate();
    empty->set_draw_center(false);
    for (const auto* state : {"normal", "hover", "pressed", "hover_pressed", "focus", "disabled"}) {
        item.add_theme_stylebox_override(state, empty);
    }
    item.set_custom_minimum_size({0, 0});
    item.set_default_cursor_shape(Control::CURSOR_POINTING_HAND);
}

String fraction(int value, int maximum) {
    return String::num_int64(value) + " / " + String::num_int64(maximum);
}

} // namespace

const Ref<Texture2D>& GrideliumApp::classic_map_texture(ClassicMapArt asset) const {
    return classic_map_art[static_cast<std::size_t>(asset)];
}

void GrideliumApp::classic_map_form(const campaign::Chapter& chapter, const CampaignState& data) {
    load_classic_art();
    if (classic_map_texture(ClassicMapArt::Desk).is_null()) {
        constexpr std::array files{"desk.png", "case.png", "available.png", "locked.png", "selection.svg",
            "completed.svg", "lock.svg", "bookmark.svg", "back.svg", "home.svg", "action.svg"};
        static_assert(files.size() == static_cast<std::size_t>(ClassicMapArt::Count));
        for (std::size_t i = 0; i < files.size(); ++i) {
            classic_map_art[i] = ResourceLoader::get_singleton()->load(String("res://art/classic/map/") + files[i], "Texture2D");
        }
    }
    form_frame = memnew(Control);
    form_frame->set_mouse_filter(MOUSE_FILTER_IGNORE);
    add_child(form_frame);

    auto& view = classic_map.emplace();
    const campaign::Progress progress(data.records, content_access());
    view.points = progress.total(chapter.id);
    view.maximum = campaign::chapter_maximum(chapter);
    selected_campaign_preset = data.preferences.last_preset;

    const auto action = [&](const char* title, Command command, bool icon) {
        if (uses_bureau_ui() || uses_neon_ui()) {
            return classic_paper_button(title, command, "award/dark_action.svg", icon, command == Command::ClassicMissionLaunch);
        }
        auto* result = button(form_frame, title, command);
        clear_button_surface(*result);
        result->set_accessibility_name(text(title));
        if (icon) {
            result->set_text("");
            result->set_tooltip_text(text(title));
        }
        result->add_theme_font_override("font", classic_font);
        result->add_theme_color_override("font_color", cream);
        result->add_theme_color_override("font_hover_color", brass.lightened(0.3f));
        result->add_theme_color_override("font_pressed_color", brass.darkened(0.19f));
        result->add_theme_color_override("font_focus_color", brass.lightened(0.3f));
        return result;
    };
    view.back = action("BACK", Command::Back, true);
    view.home = action("MENU", Command::Home, true);
    view.launch = action("MISSION_START", Command::ClassicMissionLaunch, false);
    if (!uses_neon_ui()) {
        for (const auto* state : {"font_color", "font_hover_color", "font_pressed_color", "font_focus_color"}) {
            view.launch->add_theme_color_override(state, ink);
        }
        view.launch->add_theme_color_override("font_disabled_color", ink.lightened(0.28f));
    }
    view.setup = action("MISSION_RESTART", Command::ClassicMissionSetup, false);
    view.ranking = action("CLASSIC_MISSION_RANKING", Command::CampaignMissionRank, false);
    generation_cancel_button = action("CANCEL_GENERATION", Command::CancelGeneration, false);
    generation_cancel_button->hide();

    view.requirement = memnew(Label);
    view.requirement->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
    view.requirement->add_theme_font_override("font", classic_font);
    view.requirement->add_theme_color_override("font_color", cream);
    form_frame->add_child(view.requirement);
    status = memnew(Label);
    status->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
    status->add_theme_font_override("font", classic_font);
    status->add_theme_color_override("font_color", brass);
    form_frame->add_child(status);

    for (std::size_t row = 0; row < chapter.groups.size(); ++row) {
        const auto& group = chapter.groups[row];
        for (std::size_t col = 0; col < group.missions.size(); ++col) {
            const auto& mission = group.missions[col];
            const auto type = campaign::puzzle_type(mission.rules);
            const auto* record = progress.best(mission.id, {}, type);
            const auto* archived = type != PuzzleType::Classic ? progress.best(mission.id, {}, PuzzleType::Classic) : nullptr;
            const bool active = data.active_attempts.contains(mission.id);
            const bool available = progress.unlocked(mission.id);
            String requirement;
            if (!progress.unlocked(group.gate)) requirement = gate_text(group.gate, progress);
            if (!progress.unlocked(mission.gate)) {
                if (!requirement.is_empty()) requirement += "\n";
                requirement += gate_text(mission.gate, progress);
            }
            auto* tile = memnew(Button);
            clear_button_surface(*tile);
            tile->set_accessibility_name(uses_neon_ui() ? neon_mission_name(mission.number) : mission_name(mission.number));
            auto description = text(!available ? "MISSION_LOCKED" : active ? "MISSION_IN_PROGRESS" :
                                    record ? "CLASSIC_MISSION_COMPLETED" : "MISSION_AVAILABLE");
            if (record) {
                description += ". " + text("MISSION_BEST").replace("{points}", String::num_int64(record->points));
            }
            if (archived) {
                description += ". " + text("BUREAU_ARCHIVED_BEST").replace("{points}", String::num_int64(archived->points));
                ++view.archived;
            }
            if (record || archived) {
                ++view.completed;
            }
            tile->set_accessibility_description(description);
            form_frame->add_child(tile);
            const int index = static_cast<int>(view.tiles.size());
            tile->connect("pressed", callable_mp(this, &GrideliumApp::select_classic_mission).bind(index));
            view.tiles.push_back({&mission, tile, static_cast<int>(row), static_cast<int>(col),
                static_cast<int>(group.missions.size()), available, active,
                record ? std::optional{record->points} : std::nullopt,
                archived ? std::optional{archived->points} : std::nullopt, requirement});
        }
    }
    const auto selected_tile = std::ranges::find_if(view.tiles, [&](const ClassicMissionTile& tile) {
        return tile.mission->id == selected_mission_id;
    });
    select_classic_mission(selected_tile == view.tiles.end() ? 0 : static_cast<int>(selected_tile - view.tiles.begin()));
    layout_classic_map();
}

void GrideliumApp::select_classic_mission(int index) {
    const bool busy = generation && !generation->worker.get_stop_token().stop_requested();
    if (!classic_map || confirmation || busy || index < 0 || static_cast<std::size_t>(index) >= classic_map->tiles.size()) {
        return;
    }
    auto& view = *classic_map;
    view.selected = static_cast<std::size_t>(index);
    const auto& tile = view.tiles[view.selected];
    selected_mission_id = tile.mission->id;
    if (uses_neon_ui()) {
        prepare_neon_map_preview(tile.mission->number);
    }
    view.requirement->set_text(tile.requirement);
    view.requirement->set_visible(!tile.requirement.is_empty());
    view.launch->set_visible(tile.available);
    view.setup->set_visible(tile.available && tile.active);
    view.ranking->set_visible(tile.available);
    const auto launch_text = text(tile.active ? "CONTINUE" : tile.best ? "MISSION_REPLAY" : "MISSION_START");
    view.launch->set_text(launch_text);
    view.launch->set_accessibility_name(launch_text);
    if (uses_neon_ui()) {
        layout_neon_map();
    } else if (uses_bureau_ui()) {
        fit_bureau_button(view.launch, classic_paper_layout().font(39));
    }
    queue_redraw();
}

void GrideliumApp::classic_mission_command(Command command) {
    if (!classic_map || generation || classic_map->tiles.empty()) return;
    const auto& tile = classic_map->tiles[classic_map->selected];
    if (!tile.available) return;
    if (command == Command::ClassicMissionSetup || !tile.active) {
        show(Screen::Mission);
    } else {
        request_mission(true);
    }
}

void GrideliumApp::layout_classic_map() {
    if (uses_neon_ui()) {
        layout_neon_map();
        return;
    }
    auto& view = *classic_map;
    const auto layout = map_geometry(get_size());
    form_frame->set_size(get_size());
    if (uses_bureau_ui()) {
        const auto p = classic_paper_layout();
        place_classic_paper_control(view.back, p.rect(248, 12, 82, 57));
        place_classic_paper_control(view.home, p.rect(348, 12, 82, 57));
        place_classic_paper_control(view.launch, p.rect(1194, 598, 363, 80));
        place_classic_paper_control(view.setup, p.rect(1194, 698, 363, 58));
        place_classic_paper_control(view.ranking, p.rect(1194, 773, 363, 58));
        place_classic_paper_control(view.requirement, p.rect(1192, 433, 367, 299));
        place_classic_paper_control(status, p.rect(1190, 834, 372, 26));
        place_classic_paper_control(generation_cancel_button, p.rect(1196, 768, 341, 55));
        for (auto* button : {view.launch, view.setup, view.ranking, generation_cancel_button}) {
            fit_bureau_button(button, p.font(button == view.launch ? 39 : 28));
        }
        for (auto* label : {view.requirement, status}) {
            label->add_theme_font_override("font", bureau_font());
            label->add_theme_font_size_override("font_size", p.font(25));
            label->add_theme_color_override("font_color", Color{"112a40"});
        }
        for (const auto& tile : view.tiles) {
            constexpr float step = 151.0f;
            const float group_offset = (5 - tile.group_size) * step * 0.5f;
            place_classic_paper_control(tile.button, p.rect(321 + group_offset + tile.column * step,
                181 + tile.row * 170, 139, 132));
        }
        queue_redraw();
        return;
    }
    position(view.back, layout.rect(97, 82, 75, 75));
    position(view.home, layout.rect(200, 82, 75, 75));
    position(view.launch, layout.rect(104, 623, 367, 85));
    view.launch->add_theme_font_size_override("font_size", layout.font(35));
    position(view.setup, layout.rect(107, 705, 158, 46));
    position(view.ranking, layout.rect(281, 705, 160, 46));
    for (auto* item : {view.setup, view.ranking, generation_cancel_button}) {
        item->add_theme_font_size_override("font_size", layout.font(23));
    }
    position(generation_cancel_button, layout.rect(107, 772, 235, 42));
    position(view.requirement, layout.rect(109, 612, 420, 135));
    view.requirement->add_theme_font_size_override("font_size", layout.font(23));
    position(status, layout.rect(109, 822, 421, 58));
    status->add_theme_font_size_override("font_size", layout.font(18));
    constexpr std::array<float, 4> rows{218, 400, 570, 741};
    for (const auto& tile : view.tiles) {
        const float step = tile.group_size == 3 ? 207.0f : 185.0f;
        const float center = 1011 + (tile.column - (tile.group_size - 1) * 0.5f) * step;
        const float y = tile.row < static_cast<int>(rows.size()) ? rows[static_cast<std::size_t>(tile.row)] : rows.back();
        position(tile.button, layout.rect(center - 78, y - 76, 156, 152));
    }
    queue_redraw();
}

void GrideliumApp::animate_classic_map(float delta) {
    auto& view = *classic_map;
    const bool busy = generation.has_value();
    for (auto* item : {view.launch, view.setup, view.ranking}) {
        item->set_disabled(busy);
    }
    const auto advance = [delta](float value, bool active, float seconds) {
        const float step = delta / seconds;
        return active ? std::min(1.0f, value + step) : std::max(0.0f, value - step);
    };
    for (auto& tile : view.tiles) {
        tile.hover = advance(tile.hover, !busy && tile.button->is_hovered(), 0.13f);
        tile.pressed = advance(tile.pressed, !busy && tile.button->is_pressed(), 0.07f);
    }
    queue_redraw();
}

void GrideliumApp::draw_classic_map() {
    if (uses_neon_ui()) {
        draw_neon_map();
        return;
    }
    if (uses_bureau_ui()) {
        draw_bureau_map();
        return;
    }
    const auto& view = *classic_map;
    const auto layout = map_geometry(get_size());
    const float s = layout.scale;
    const auto& desk = classic_map_texture(ClassicMapArt::Desk);
    if (desk.is_valid()) {
        const auto size = get_size();
        const auto native = desk->get_size();
        const auto extent = native * std::max(size.x / native.x, size.y / native.y);
        draw_texture_rect(desk, Rect2((size - extent) * 0.5f, extent), false);
    } else {
        draw_background();
    }
    const auto sprite = [this](ClassicMapArt asset, const Rect2& rect, Color tint = Color(1, 1, 1)) {
        const auto& image = classic_map_texture(asset);
        if (image.is_valid()) draw_texture_rect(image, rect, false, tint);
    };
    sprite(ClassicMapArt::Case, layout.rect(545, -21, 937, 931));
    const auto decorated_control = [&](Button* node, ClassicMapArt texture) {
        auto rect = node->get_rect();
        if (node->is_pressed()) rect.position.y += 2 * s;
        const auto tint = node->is_disabled() ? Color{"b6a18c"} : node->is_pressed() ? Color{"d7b184"} :
            node->is_hovered() ? Color{"fff0ce"} : Color{"ffffff"};
        sprite(texture, rect, tint);
        if (node->has_focus()) draw_rect(rect.grow(-2 * s), cream, false, std::max(1.0f, 1.5f * s));
    };
    decorated_control(view.back, ClassicMapArt::Back);
    decorated_control(view.home, ClassicMapArt::Home);
    if (view.launch->is_visible()) decorated_control(view.launch, ClassicMapArt::Action);

    const auto writing = [&](const String& value, const Rect2& area, float units, const Ref<Font>& style) {
        const int size = layout.font(units);
        const float width = style->get_string_size(value, HORIZONTAL_ALIGNMENT_LEFT, -1, size).x;
        const int fitted = width > area.size.x ? std::max(11, static_cast<int>(size * area.size.x / width)) : size;
        const auto baseline = (style->get_ascent(fitted) - style->get_descent(fitted)) * 0.5f;
        draw_string(style, Vector2(area.position.x, area.get_center().y + baseline), value,
                    HORIZONTAL_ALIGNMENT_LEFT, -1, fitted, cream);
    };
    writing(chapter_name(campaign::Theme::Classic), layout.rect(97, 185, 431, 100), 85, classic_font);
    for (const float y : {312.0f, 466.0f}) {
        const auto rule = layout.rect(109, y, 405, 0);
        draw_line(rule.position, rule.get_end(), brass.darkened(0.18f), std::max(1.0f, 1.25f * s), true);
        if (y == 312.0f) {
            const auto center = rule.get_center();
            draw_colored_polygon(PackedVector2Array({center + Vector2(0, -7) * s, center + Vector2(6, 0) * s,
                center + Vector2(0, 7) * s, center + Vector2(-6, 0) * s}), brass);
        }
    }
    draw_line(layout.rect(275, 351, 0, 0).position, layout.rect(275, 426, 0, 0).position, brass.darkened(0.31f), 1, true);
    centered_on(*this, fraction(view.completed, static_cast<int>(view.tiles.size())), layout.rect(96, 343, 161, 54),
                layout.font(43), cream, classic_numerals);
    centered_on(*this, fraction(view.points, view.maximum), layout.rect(292, 343, 239, 54), layout.font(41), cream, classic_numerals);
    centered_on(*this, text("CLASSIC_MISSIONS_CLEARED"), layout.rect(96, 398, 161, 35), layout.font(28), cream, classic_font);
    centered_on(*this, text("CLASSIC_CHAPTER_POINTS"), layout.rect(292, 398, 239, 35), layout.font(28), cream, classic_font);

    if (view.tiles.empty()) return;
    const auto& selected_tile = view.tiles[view.selected];
    writing(mission_name(selected_tile.mission->number), layout.rect(108, 505, 414, 61), 52, classic_regular_numerals);
    const auto state_label = !selected_tile.available ? "MISSION_LOCKED" : selected_tile.active ? "MISSION_IN_PROGRESS" :
        selected_tile.best ? "CLASSIC_MISSION_COMPLETED" : "MISSION_AVAILABLE";
    writing(text(state_label), layout.rect(112, 566, 407, 39), 31, classic_italic);

    for (std::size_t index = 0; index < view.tiles.size(); ++index) {
        const auto& tile = view.tiles[index];
        const auto hit = tile.button->get_rect();
        auto rect = hit;
        rect.position.y += (-4 * tile.hover + 4.5f * tile.pressed) * s;
        const auto tint = Color(1, 1, 1).lerp(Color{"ffe0ad"}, tile.hover * 0.60f).lerp(Color{"caa684"}, tile.pressed);
        sprite(tile.available ? ClassicMapArt::Available : ClassicMapArt::Locked, rect, tint);
        if (index == view.selected) {
            sprite(ClassicMapArt::Selection, rect.grow(7 * s));
        } else if (tile.button->has_focus()) {
            sprite(ClassicMapArt::Selection, rect.grow(2 * s), Color(0.96f, 0.78f, 0.51f, 0.85f));
        }
        const auto number_box = Rect2(rect.position - Vector2(0, 9) * s, rect.size);
        centered_on(*this, String::num_int64(tile.mission->number), number_box, layout.font(82),
                    tile.available ? ink : brass, classic_regular_numerals);
        if (tile.best) {
            const Rect2 score(rect.position + Vector2(20, 110) * s, Vector2(77, 29) * s);
            centered_on(*this, String::num_int64(*tile.best), score, layout.font(27), tile.available ? ink : brass, classic_numerals);
            sprite(ClassicMapArt::Completed, Rect2(rect.position + Vector2(107, 99) * s, Vector2(39, 39) * s));
        }
        if (!tile.available) {
            sprite(ClassicMapArt::Lock, Rect2(rect.position + Vector2(66, 103) * s, Vector2(23, 30) * s));
        }
        if (tile.active) {
            sprite(ClassicMapArt::Bookmark, Rect2(rect.position + Vector2(111, 1) * s, Vector2(34, 48) * s));
        }
    }
}

} // namespace gridelium::presentation
