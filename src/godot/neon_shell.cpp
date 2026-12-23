#include "app.hpp"

#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/check_button.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/option_button.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/classes/style_box_texture.hpp>
#include <godot_cpp/classes/system_font.hpp>
#include <godot_cpp/classes/v_box_container.hpp>

#include <algorithm>
#include <cmath>

using namespace godot;

namespace gridelium::presentation {
namespace {

const Color violet = Color::hex(0xab53e3ff);
const Color cyan = Color::hex(0x72e9fbff);
const Color white = Color::hex(0xfaf3ffff);

PackedVector2Array chamfer(const Rect2& box, float cut) {
    const auto a = box.position;
    const auto b = box.get_end();
    cut = std::clamp(cut, 0.0f, std::min(box.size.x, box.size.y) / 2);
    return PackedVector2Array({Vector2(a.x + cut, a.y), Vector2(b.x - cut, a.y), Vector2(b.x, a.y + cut),
        Vector2(b.x, b.y - cut), Vector2(b.x - cut, b.y), Vector2(a.x + cut, b.y),
        Vector2(a.x, b.y - cut), Vector2(a.x, a.y + cut)});
}

Ref<ImageTexture> svg_texture(const String& body, int width, int height) {
    Ref<Image> image;
    image.instantiate();
    const auto dimensions = String(" width='") + String::num_int64(width) + "' height='" + String::num_int64(height) + "'>";
    if (image->load_svg_from_string("<svg xmlns='http://www.w3.org/2000/svg'" + dimensions + body + "</svg>") != OK) {
        return {};
    }
    return ImageTexture::create_from_image(image);
}

Ref<StyleBoxTexture> chrome(Color fill, Color edge, bool halo = true) {
    const auto body = String("<path d='M14 4H34L44 14V34L34 44H14L4 34V14Z' stroke='#") + edge.to_html(false) +
        "' stroke-width='6' stroke-opacity='" + (halo ? "0.17" : "0") + "' fill='none'/>" +
        "<path d='M14 4H34L44 14V34L34 44H14L4 34V14Z' fill='#" + fill.to_html(false) +
        "' fill-opacity='" + String::num(fill.a, 3) + "' stroke='#" + edge.to_html(false) + "' stroke-width='1.3'/>";
    Ref<StyleBoxTexture> result;
    result.instantiate();
    result->set_texture(svg_texture(body, 48, 48));
    result->set_texture_margin_all(15);
    result->set_content_margin(SIDE_LEFT, 13);
    result->set_content_margin(SIDE_RIGHT, 13);
    result->set_content_margin(SIDE_TOP, 6);
    result->set_content_margin(SIDE_BOTTOM, 6);
    return result;
}

Ref<StyleBoxFlat> flat(Color fill, Color edge, int width = 1) {
    Ref<StyleBoxFlat> box;
    box.instantiate();
    box->set_bg_color(fill);
    box->set_border_color(edge);
    box->set_border_width_all(width);
    box->set_corner_radius_all(3);
    box->set_content_margin_all(7);
    return box;
}

std::uint32_t event_chord(const Ref<InputEventKey>& event) {
    if (event->get_physical_keycode() != KEY_NONE) {
        return event->get_physical_keycode_with_modifiers();
    }
    return event->get_keycode_with_modifiers();
}

constexpr std::array binding_names{"UNDO", "REDO", "ERASE", "PENCIL", "CHECK", "REVEAL", "CONTROL_SAVE_BOOK",
    "CONTROL_DUPLICATE", "CONTROL_UP", "CONTROL_LEFT", "CONTROL_DOWN", "CONTROL_RIGHT", "CONTROL_CENTER", "CONTROL_VIEW"};

String elapsed(std::int64_t milliseconds) {
    const auto seconds = milliseconds / 1000;
    return String::num_int64(seconds / 60) + ":" + String::num_int64(seconds % 60).pad_zeros(2);
}

} // namespace

bool GrideliumApp::uses_neon_ui() const {
    return ui_theme_context() == campaign::Theme::Neon;
}

void GrideliumApp::style_neon_controls() {
    Ref<SystemFont> font;
    font.instantiate();
    font->set_font_names(PackedStringArray({"Segoe UI Variable", "Segoe UI", "Arial"}));
    ui_theme->set_default_font(font);
    ui_theme->set_default_font_size(workshop_screen() ? 16 : 19);
    const bool halo = !player_preferences_data.controls.reduced_effects && player_preferences_data.controls.glow > 0;
    const auto normal = chrome(Color{"201030"}, violet, halo);
    const auto hover = chrome(Color{"241e42"}, cyan, halo);
    const auto pressed = chrome(Color{"193650"}, cyan, halo);
    const auto disabled = chrome(Color{"181320"}, Color{"594868"}, false);
    const auto focus = chrome(Color(0, 0, 0, 0), Color{"f0ccff"}, false);
    for (const auto* type : {"Button", "CompactButton", "OptionButton", "MenuBadge", "NeonPrimary", "ActiveTab"}) {
        ui_theme->set_stylebox("normal", type, normal);
        ui_theme->set_stylebox("hover", type, hover);
        ui_theme->set_stylebox("pressed", type, pressed);
        ui_theme->set_stylebox("hover_pressed", type, pressed);
        ui_theme->set_stylebox("disabled", type, disabled);
        ui_theme->set_stylebox("focus", type, focus);
        for (const auto* state : {"font_color", "font_hover_color", "font_pressed_color", "font_focus_color"}) {
            ui_theme->set_color(state, type, white);
        }
        ui_theme->set_color("font_disabled_color", type, Color{"a397ab"});
    }
    ui_theme->set_type_variation("NeonPrimary", "Button");
    ui_theme->set_stylebox("normal", "NeonPrimary", chrome(Color{"10263b"}, cyan, halo));
    ui_theme->set_stylebox("normal", "ActiveTab", pressed);
    ui_theme->set_stylebox("focus", "LinkButton", focus);
    ui_theme->set_stylebox("focus", "CheckButton", focus);
    ui_theme->set_stylebox("hover", "CheckButton", flat(Color{"25183a"}, Color{"46325d"}, 0));
    for (const auto* type : {"PanelContainer", "PopupPanel", "TooltipPanel", "AcceptDialog", "PopupMenu"}) {
        ui_theme->set_stylebox("panel", type, flat(Color{"170e26"}, Color{"74428e"}));
    }
    ui_theme->set_stylebox("hover", "PopupMenu", flat(Color{"30214c"}, violet));
    for (const auto* type : {"LineEdit", "TextEdit"}) {
        ui_theme->set_stylebox("normal", type, flat(Color{"120d21"}, Color{"604077"}));
        ui_theme->set_stylebox("focus", type, chrome(Color(0, 0, 0, 0), cyan, false));
        ui_theme->set_color("caret_color", type, cyan);
        ui_theme->set_color("selection_color", type, Color{"553a83"});
    }
    for (const auto* type : {"VScrollBar", "HScrollBar"}) {
        ui_theme->set_stylebox("scroll", type, flat(Color{"180e27"}, Color{"3b244f"}, 0));
        ui_theme->set_stylebox("grabber", type, flat(Color{"7f55ac"}, violet));
        ui_theme->set_stylebox("grabber_highlight", type, flat(Color{"4c859e"}, cyan));
        ui_theme->set_stylebox("grabber_pressed", type, flat(Color{"34758e"}, cyan));
    }
    for (const auto* name : {"unchecked", "checked", "unchecked_disabled", "checked_disabled"}) {
        const String key(name);
        const bool checked = key.begins_with("checked");
        const bool disabled_state = key.ends_with("disabled");
        const auto color = disabled_state ? "#6b596f" : checked ? "#76eafa" : "#aa65d9";
        const auto body = String("<rect x='1' y='2' width='42' height='20' rx='10' stroke='") + color +
            "' fill='#201333'/><circle cx='" + (checked ? "33" : "11") + "' cy='12' r='7' fill='" + color + "'/>";
        ui_theme->set_icon(name, "CheckButton", svg_texture(body, 44, 24));
    }
}

void GrideliumApp::draw_neon_panel(const Rect2& bounds, Color fill, Color edge, float cut) {
    if (bounds.size.x <= 0 || bounds.size.y <= 0) {
        return;
    }
    auto points = chamfer(bounds, cut);
    draw_colored_polygon(points, fill);
    points.push_back(points[0]);
    const auto& controls = player_preferences_data.controls;
    if (!controls.reduced_effects && controls.glow > 0) {
        Color halo = edge;
        halo.a *= 0.035f * controls.glow;
        draw_polyline(points, halo, 7, true);
    }
    draw_polyline(points, edge, 1.35f, true);
}

void GrideliumApp::draw_neon_background() {
    const auto extent = get_size();
    for (int band = 0; band < 28; ++band) {
        const float t = band / 28.0f;
        draw_rect(Rect2(0, t * extent.y, extent.x, std::ceil(extent.y / 28.0f) + 1),
            Color{"0b0718"}.lerp(Color{"150822"}, t * t));
    }
    const auto crystal = [&](Vector2 anchor, float size, Color tint, bool mirror) {
        const float sign = mirror ? -1 : 1;
        const auto p = [&](float x, float y) { return anchor + Vector2(sign * x, y) * size; };
        const auto a = p(-0.65f, -0.65f), b = p(0.43f, -0.21f), c = p(0.73f, 0.42f);
        const auto d = p(-0.11f, 0.67f), e = p(0.06f, 0.16f);
        draw_colored_polygon(PackedVector2Array({a, b, c, d}), Color(0.16f, 0.053f, 0.26f, 0.52f));
        draw_colored_polygon(PackedVector2Array({a, b, e}), Color(0.26f, 0.09f, 0.40f, 0.42f));
        draw_colored_polygon(PackedVector2Array({d, e, c}), Color(0.11f, 0.11f, 0.29f, 0.53f));
        draw_polyline(PackedVector2Array({a, b, c, d, a, e, c}), tint, 1.5f, true);
    };
    const float unit = std::min(extent.x, extent.y);
    crystal({-unit * 0.036f, extent.y * 0.22f}, unit * 0.24f, Color(0.61f, 0.15f, 0.89f, 0.57f), false);
    crystal({extent.x + unit * 0.01f, extent.y * 0.83f}, unit * 0.32f, Color(0.46f, 0.30f, 0.95f, 0.52f), true);
    crystal({extent.x * 0.90f, -unit * 0.067f}, unit * 0.23f, Color(0.67f, 0.21f, 0.90f, 0.45f), true);
}

void GrideliumApp::draw_neon_hero(const Rect2& bounds) {
    const float unit = std::min(bounds.size.x / 7.6f, bounds.size.y / 5);
    const auto transform = [&](float x, float y) {
        return bounds.get_center() + Vector2((x - y) * 0.96f, (x + y - 2) * 0.50f) * unit;
    };
    for (int sum = 0; sum <= 4; ++sum) {
        for (int x = 0; x < 3; ++x) {
            const int y = sum - x;
            if (y < 0 || y >= 3 || (x == 0 && y == 2) || (x == 2 && y == 0)) {
                continue;
            }
            const auto p = transform(x, y);
            const Vector2 a = p + Vector2(0, -0.48f) * unit, b = p + Vector2(0.86f, 0) * unit,
                c = p + Vector2(0, 0.48f) * unit, d = p + Vector2(-0.86f, 0) * unit;
            const Vector2 depth(0, unit * 0.36f);
            const auto tint = x == y && x == 1 ? cyan : violet;
            const auto side_a = Color{"261147"}.lerp(tint, 0.19f);
            const auto side_b = Color{"130a24"}.lerp(tint, 0.12f);
            draw_colored_polygon(PackedVector2Array({d, c, c + depth, d + depth}), side_a);
            draw_colored_polygon(PackedVector2Array({c, b, b + depth, c + depth}), side_b);
            draw_colored_polygon(PackedVector2Array({a, b, c, d}), Color{"180e2f"}.lerp(tint, 0.1f));
            Color glow = tint;
            glow.a = 0.16f;
            const PackedVector2Array edges({a, b, b + depth, c + depth, d + depth, d, a, b, c, d, c, c + depth});
            if (!player_preferences_data.controls.reduced_effects) {
                draw_polyline(edges, glow, unit * 0.09f, true);
            }
            draw_polyline(edges, tint, std::max(1.0f, unit * 0.025f), true);
        }
    }
    const auto tube = [&](Vector2 a, Vector2 b, Color tint, float height) {
        PackedVector2Array points;
        for (int segment = 0; segment <= 24; ++segment) {
            const float t = segment / 24.0f;
            points.push_back(a.lerp(b, t) - Vector2(0, unit * height * std::sin(t * 3.14159265f)));
        }
        Color halo = tint;
        halo.a = 0.25f;
        if (!player_preferences_data.controls.reduced_effects) {
            draw_polyline(points, halo, unit * 0.24f, true);
        }
        draw_polyline(points, tint, unit * 0.11f, true);
        draw_polyline(points, tint.lightened(0.65f), unit * 0.039f, true);
        draw_circle(a, unit * 0.16f, tint, true, -1, true);
        draw_circle(a, unit * 0.084f, tint.lightened(0.68f), true, -1, true);
        draw_circle(b, unit * 0.091f, tint, true, -1, true);
    };
    tube(transform(0, 0), transform(1, 0), Color{"ea6eff"}, 0.66f);
    tube(transform(1, 1), transform(2, 1), cyan, 0.48f);
    tube(transform(1, 2), transform(2, 2), Color{"ea6eff"}, 0.44f);
}

const Ref<Texture2D>& GrideliumApp::neon_medal(campaign::Medal medal) {
    const auto index = static_cast<std::size_t>(medal);
    auto& texture = neon_medals.at(index);
    if (texture.is_null()) {
        constexpr std::array edges{"#ffb189", "#e4e4ff", "#ffdc70", "#94edff"};
        constexpr std::array facets{"#7f382d", "#5c608d", "#846320", "#3956aa"};
        constexpr std::array highlights{"#ea8060", "#a6a9d5", "#edb63f", "#9b7df3"};
        const String rim(edges[index]), dark(facets[index]), light(highlights[index]);
        texture = svg_texture(String("<path d='M52 2L95 27V77L52 102L9 77V27Z' fill='") + dark + "' stroke='" + rim +
            "' stroke-width='2.5'/><path d='M52 2L52 52L9 27Z M52 52L95 77L52 102Z' fill='" + light +
            "'/><path d='M52 10L89 31L52 52L15 31Z M9 27L52 52L9 77Z M95 27L95 77L52 52Z' fill='" + rim +
            "' opacity='.44'/><path d='M52 19L79 36V68L52 85L25 68V36Z' fill='none' stroke='" + rim +
            "' stroke-width='2'/><path d='M52 28L70 52L52 76L34 52Z' fill='" + dark + "' stroke='" + rim +
            "' stroke-width='2.4'/><path d='M52 31L68 52L52 52L36 52Z' fill='" + rim + "' opacity='.8'/>", 104, 104);
    }
    return texture;
}

void GrideliumApp::controls_form(VBoxContainer* page) {
    pending_controls = player_preferences_data.controls;
    auto* columns = memnew(HBoxContainer);
    columns->add_theme_constant_override("separation", 18);
    page->add_child(columns);
    auto* actions = memnew(VBoxContainer);
    auto* camera = memnew(VBoxContainer);
    for (auto* column : {actions, camera}) {
        column->set_h_size_flags(SIZE_EXPAND_FILL);
        column->add_theme_constant_override("separation", 5);
        columns->add_child(column);
    }
    label(actions, text("CONTROL_BOARD"), 19);
    label(camera, text("CONTROL_CAMERA"), 19);
    for (std::size_t index = 0; index < binding_count; ++index) {
        auto* group = index < static_cast<std::size_t>(Binding::Up) ? actions : camera;
        if (index == static_cast<std::size_t>(Binding::SaveBook)) {
            label(actions, text("CONTROL_EDITOR"), 19);
        }
        auto* row = memnew(HBoxContainer);
        group->add_child(row);
        auto* name = memnew(Label);
        name->set_text(text(binding_names[index]));
        name->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
        name->set_h_size_flags(SIZE_EXPAND_FILL);
        name->add_theme_font_size_override("font_size", 15);
        row->add_child(name);
        auto* item = action_button(row, binding_names[index], false);
        item->set_accessibility_name(name->get_text());
        item->set_h_size_flags(SIZE_SHRINK_END);
        item->set_custom_minimum_size({118, 30});
        item->set_theme_type_variation("CompactButton");
        item->add_theme_font_size_override("font_size", 15);
        item->connect("pressed", callable_mp(this, &GrideliumApp::begin_binding).bind(static_cast<int>(index)));
        binding_buttons[index] = item;
    }
    label(actions, text("CONTROL_COPY") + "  Ctrl", 15, true);
    label(camera, text("CONTROL_PAN"), 15, true);
    edge_pan_option = toggle(camera, "CONTROL_EDGE", pending_controls.edge_pan);
    reduced_effects_option = toggle(camera, "CONTROL_REDUCED", pending_controls.reduced_effects);
    camera_speed_option = options(camera, "CONTROL_SPEED", true);
    glow_option = options(camera, "CONTROL_GLOW", true);
    for (int level = 0; level < 5; ++level) {
        camera_speed_option->add_item(String::num_int64(level + 1));
        glow_option->add_item(String::num_int64(level));
    }
    camera_view_option = options(camera, "CONTROL_DEFAULT_VIEW", true);
    camera_view_option->add_item(text("CONTROL_ISOMETRIC"));
    camera_view_option->add_item(text("CONTROL_FRONTAL"));
    camera_view_option->select(pending_controls.frontal ? 1 : 0);
    camera_speed_option->select(pending_controls.camera_speed - 1);
    glow_option->select(pending_controls.glow);
    auto* reset = action_button(actions, "CONTROL_RESET", false);
    reset->connect("pressed", callable_mp(this, &GrideliumApp::reset_controls));
    refresh_bindings();
}

void GrideliumApp::begin_binding(int index) {
    binding_capture = static_cast<std::size_t>(index);
    refresh_bindings();
}

void GrideliumApp::refresh_bindings() {
    for (std::size_t index = 0; index < binding_count; ++index) {
        if (auto* item = binding_buttons[index]) {
            const auto key = static_cast<Key>(pending_controls.keys[index]);
            item->set_text(binding_capture == index ? text("CONTROL_PRESS_KEY") : OS::get_singleton()->get_keycode_string(key));
        }
    }
}

void GrideliumApp::reset_controls() {
    pending_controls = {};
    binding_capture.reset();
    edge_pan_option->set_pressed_no_signal(pending_controls.edge_pan);
    reduced_effects_option->set_pressed_no_signal(pending_controls.reduced_effects);
    camera_view_option->select(0);
    camera_speed_option->select(pending_controls.camera_speed - 1);
    glow_option->select(pending_controls.glow);
    refresh_bindings();
}

bool GrideliumApp::capture_binding(const Ref<InputEventKey>& event) {
    const auto chord = event_chord(event);
    const auto key = chord & key_code_mask;
    if (key == KEY_ESCAPE) {
        binding_capture.reset();
    } else if (key == KEY_CTRL || key == KEY_SHIFT || key == KEY_ALT || key == KEY_META) {
        return true;
    } else if (valid_binding(pending_controls, *binding_capture, chord)) {
        pending_controls.keys[*binding_capture] = chord;
        binding_capture.reset();
    } else {
        notify_message("CONTROL_KEY_CONFLICT");
    }
    refresh_bindings();
    return true;
}

bool GrideliumApp::binding_pressed(Binding binding, const Ref<InputEventKey>& event) const {
    const auto chord = event_chord(event);
    const auto key = player_preferences_data.controls.keys[static_cast<std::size_t>(binding)];
    if (binding == Binding::Redo && key == default_bindings[static_cast<std::size_t>(Binding::Redo)] &&
        chord == (KEY_MASK_CTRL | KEY_MASK_SHIFT | KEY_Z)) {
        return true;
    }
    return chord == key;
}

void GrideliumApp::layout_neon_map() {
    auto& view = *classic_map;
    const auto p = classic_paper_layout();
    form_frame->set_size(get_size());
    place_classic_paper_control(view.back, p.rect(35, 21, 66, 54));
    place_classic_paper_control(view.home, p.rect(113, 21, 66, 54));
    place_classic_paper_control(view.launch, p.rect(1122, 576, 420, 67));
    place_classic_paper_control(view.setup, p.rect(1122, 656, 420, 61));
    place_classic_paper_control(view.ranking, p.rect(1122, 732, 420, 61));
    place_classic_paper_control(view.requirement, p.rect(1126, 484, 417, 302));
    place_classic_paper_control(status, p.rect(1126, 807, 417, 54));
    place_classic_paper_control(generation_cancel_button, p.rect(1122, 867, 420, 48));
    for (auto* item : {view.launch, view.setup, view.ranking, generation_cancel_button}) {
        item->add_theme_font_size_override("font_size", p.font(28));
    }
    for (auto* item : {view.requirement, status}) {
        item->add_theme_font_override("font", ui_theme->get_default_font());
        item->add_theme_font_size_override("font_size", p.font(22));
        item->add_theme_color_override("font_color", white);
    }
    for (const auto& tile : view.tiles) {
        const float x = 105 + (5 - tile.group_size) * 90 + tile.column * 180;
        place_classic_paper_control(tile.button, p.rect(x, 131 + tile.row * 148, 158, 127));
    }
    queue_redraw();
}

void GrideliumApp::draw_neon_map() {
    draw_neon_background();
    const auto p = classic_paper_layout();
    const auto& v = *classic_map;
    const auto font = ui_theme->get_default_font();
    const auto say = [&](const String& value, Rect2 box, float size, Color tint = white) {
        classic_fitted_text(value, box, p.font(size), tint, font);
    };
    say(chapter_name(campaign::Theme::Neon).to_upper(), p.rect(205, 18, 238, 61), 44);
    say(text("CLASSIC_MISSIONS_CLEARED") + "  " + String::num_int64(v.completed) + " / " +
        String::num_int64(v.tiles.size()), p.rect(458, 20, 472, 59), 26, Color{"e5c9f3"});
    say(String::num_int64(v.points) + " / " + String::num_int64(v.maximum), p.rect(1100, 18, 460, 61), 36, cyan);
    for (std::size_t index = 0; index < v.tiles.size(); ++index) {
        const auto& tile = v.tiles[index];
        const bool selected_tile = index == v.selected;
        const Color edge = selected_tile || tile.button->has_focus() ? cyan :
            tile.available ? violet.lightened(tile.hover * 0.23f) : Color{"594364"};
        auto bounds = tile.button->get_rect();
        bounds = bounds.grow(-tile.pressed * 2 * p.scale);
        draw_neon_panel(bounds, tile.available ? Color{"221136"}.lerp(Color{"12314e"}, selected_tile ? 0.61f : tile.hover * 0.25f) :
            Color{"181120"}, edge, 16 * p.scale);
        const auto tint = tile.available ? white : Color{"ad9db9"};
        const auto points = tile.best ? tile.best : tile.archived_points;
        const auto line = points || tile.active || !tile.available;
        const auto top = Rect2(bounds.position + Vector2(12, 6) * p.scale,
            Vector2(bounds.size.x - 24 * p.scale, bounds.size.y * (line ? 0.60f : 0.89f)));
        say(String::num_int64(tile.mission->number).pad_zeros(2), top, 48, tint);
        const auto info = Rect2(bounds.position + Vector2(6, 79) * p.scale, Vector2(bounds.size.x - 12 * p.scale, 39 * p.scale));
        if (tile.active) {
            say(text("MISSION_IN_PROGRESS"), info, 24, cyan);
        } else if (!tile.available) {
            say(text("MISSION_LOCKED"), info, 21, tint);
        } else if (points) {
            const auto& medal = neon_medal(campaign::medal_for_points(*points));
            const Rect2 icon(info.position + Vector2(19, 5) * p.scale, Vector2(29, 29) * p.scale);
            if (medal.is_valid()) {
                draw_texture_rect(medal, icon, false, tile.best ? Color(1, 1, 1) : Color(1, 1, 1, 0.62f));
            }
            say(String::num_int64(*points), Rect2(info.position + Vector2(44, 0) * p.scale,
                info.size - Vector2(51, 0) * p.scale), 26, tint);
        }
    }
    const auto& tile = v.tiles[v.selected];
    draw_neon_panel(p.rect(1083, 116, 499, 748), Color{"160d26"}, violet, 21 * p.scale);
    say(mission_name(tile.mission->number), p.rect(1114, 138, 437, 70), 45);
    say(puzzle_type_name(campaign::puzzle_type(tile.mission->rules)), p.rect(1117, 218, 431, 49), 31, cyan);
    draw_neon_hero(p.rect(1126, 274, 405, 176));
    if (tile.best) {
        say(text("MISSION_BEST").replace("{points}", String::num_int64(*tile.best)), p.rect(1122, 454, 418, 42), 26);
    }
    if (tile.archived_points) {
        say(text("BUREAU_ARCHIVED_BEST").replace("{points}", String::num_int64(*tile.archived_points)),
            p.rect(1122, 500, 418, 38), 23, Color{"c1a9ce"});
    }
}

void GrideliumApp::layout_neon_preparation() {
    const auto p = classic_paper_layout();
    const auto& v = *classic_preparation;
    form_frame->set_size(get_size());
    const auto put = [&](Control* node, float x, float y, float w, float h) {
        place_classic_paper_control(node, p.rect(x, y, w, h));
    };
    put(v.back, 35, 21, 66, 54);
    put(v.home, 113, 21, 66, 54);
    for (std::size_t i = 0; i < v.cards.size(); ++i) {
        put(v.cards[i].button, 494 + i * 273, 234, 251, 359);
    }
    if (v.resume) {
        put(v.resume, 478, 741, 373, 69);
        v.resume->add_theme_font_size_override("font_size", p.font(27));
    }
    put(v.start, v.resume ? 870 : 494, 741, v.resume ? 309 : 684, 69);
    put(v.records, 1196, 741, 370, 69);
    put(generation_cancel_button, 1201, 843, 363, 52);
    put(status, 478, 836, 700, 65);
    status->add_theme_font_override("font", ui_theme->get_default_font());
    status->add_theme_font_size_override("font_size", p.font(24));
    for (auto* item : {v.start, v.records, generation_cancel_button}) {
        item->add_theme_font_size_override("font_size", p.font(26));
    }
    queue_redraw();
}

void GrideliumApp::draw_neon_preparation() {
    draw_neon_background();
    const auto p = classic_paper_layout();
    const auto& v = *classic_preparation;
    const auto font = ui_theme->get_default_font();
    const auto say = [&](const String& value, Rect2 box, float size, Color tint = white) {
        classic_fitted_text(value, box, p.font(size), tint, font);
    };
    say(chapter_name(campaign::Theme::Neon).to_upper(), p.rect(205, 18, 238, 61), 44);
    say(text("MISSION_DETAILS"), p.rect(503, 41, 1038, 86), 50);
    say(text("MISSION_PRESET"), p.rect(495, 150, 1070, 67), 35);
    draw_neon_panel(p.rect(66, 169, 392, 535), Color{"180f2c"}, violet, 20 * p.scale);
    say(mission_name(v.mission->number), p.rect(89, 183, 347, 62), 38);
    say(puzzle_type_name(campaign::puzzle_type(v.mission->rules)), p.rect(91, 255, 341, 45), 28, cyan);
    draw_neon_hero(p.rect(99, 312, 326, 208));
    if (v.best) {
        say(text("MISSION_BEST").replace("{points}", String::num_int64(v.best->points)), p.rect(89, 518, 343, 43), 27);
    }
    if (v.archived_points) {
        say(text("BUREAU_ARCHIVED_BEST").replace("{points}", String::num_int64(*v.archived_points)),
            p.rect(86, 560, 351, 39), 23, Color{"d3b8e2"});
    }
    if (v.saved_preset) {
        say(text("MISSION_SAVED_PRESET").replace("{preset}", campaign_preset_name(*v.saved_preset)),
            p.rect(86, 612, 351, 36), 22);
        say(puzzle_type_name(v.saved_type) + String::utf8(" · ") + v.saved_time,
            p.rect(86, 649, 351, 33), 21, Color{"d3b8e2"});
    }
    for (std::size_t i = 0; i < v.cards.size(); ++i) {
        const auto& card = v.cards[i];
        const auto choice = campaign::presets[i];
        const bool chosen = choice == selected_campaign_preset;
        const auto rect = card.button->get_rect().grow(-card.press * 3 * p.scale);
        const Color border = chosen || card.button->has_focus() ? cyan : violet.lightened(card.hover * 0.22f);
        draw_neon_panel(rect, chosen ? Color{"12263f"} : Color{"211237"}, border, 18 * p.scale);
        const int maximum = campaign::preset_maximum(choice);
        const auto& medal = neon_medal(campaign::medal_for_points(maximum));
        if (medal.is_valid()) {
            draw_texture_rect(medal, Rect2(rect.position + Vector2(43, 36) * p.scale, Vector2(165, 165) * p.scale), false);
        }
        say(campaign_preset_name(choice), Rect2(rect.position + Vector2(12, 216) * p.scale,
            Vector2(rect.size.x - 24 * p.scale, 58 * p.scale)), 33);
        say(String::num_int64(maximum), Rect2(rect.position + Vector2(0, 282) * p.scale,
            Vector2(rect.size.x, 58 * p.scale)), 48, chosen ? cyan : white);
    }
    const auto setup = campaign::setup(*v.mission, selected_campaign_preset);
    const auto strip = p.rect(492, 627, 1073, 69);
    draw_neon_panel(strip, Color{"1b102e"}, violet);
    say(campaign_puzzle_description(setup.difficulty) + String::utf8("    ·    ") +
        text("ASSISTANCE") + "  " + assistance_name(setup.assistance), strip.grow(-9 * p.scale), 27);
}

void GrideliumApp::layout_neon_victory() {
    const auto p = classic_paper_layout();
    const auto& v = *classic_victory;
    form_frame->set_size(get_size());
    place_classic_paper_control(v.back, p.rect(35, 21, 66, 54));
    place_classic_paper_control(v.home, p.rect(113, 21, 66, 54));
    place_classic_paper_control(v.map, p.rect(245, 798, 540, 75));
    place_classic_paper_control(v.replay, p.rect(899, 798, 540, 75));
    place_classic_paper_control(v.retry, p.rect(872, 514, 526, 71));
    for (auto* button : {v.map, v.replay, v.retry}) {
        button->add_theme_font_size_override("font_size", p.font(32));
    }
    place_classic_paper_control(status, p.rect(758, 738, 720, 41));
    status->add_theme_font_override("font", ui_theme->get_default_font());
    status->add_theme_color_override("font_color", white);
    status->add_theme_font_size_override("font_size", p.font(23));
    queue_redraw();
}

void GrideliumApp::draw_neon_victory() {
    draw_neon_background();
    const auto p = classic_paper_layout();
    const auto& v = *classic_victory;
    const auto font = ui_theme->get_default_font();
    const auto say = [&](const String& value, Rect2 box, float size, Color tint = white) {
        classic_fitted_text(value, box, p.font(size), tint, font);
    };
    say(chapter_name(campaign::Theme::Neon).to_upper(), p.rect(205, 18, 238, 61), 44);
    draw_neon_panel(p.rect(650, 142, 923, 578), Color{"180e2b"}, violet, 24 * p.scale);
    say(text("VICTORY"), p.rect(678, 166, 865, 80), 54);
    if (!mission_result) {
        say(text("MISSION_UNSAVED"), p.rect(719, 326, 799, 114), 30);
        return;
    }
    const auto& record = *mission_result;
    const auto medal = campaign::medal_for_points(record.points);
    const auto& art = neon_medal(medal);
    const float progress = v.started_ms ? std::clamp((now_ms() - v.started_ms) / 620.0f, 0.0f, 1.0f) : 1.0f;
    const auto badge = p.rect(140, 258, 411, 411);
    if (art.is_valid()) {
        const auto fit = badge.grow(-35 * p.scale * (1 - progress));
        draw_texture_rect(art, fit, false, Color(1, 1, 1, 0.76f + progress * 0.24f));
    }
    const auto* mission = campaign::find_mission(record.mission_id);
    if (mission) {
        say(mission_name(mission->number) + String::utf8(" · ") + puzzle_type_name(record.type),
            p.rect(696, 253, 830, 51), 31, cyan);
    }
    say(String::num_int64(record.points) + " / " + String::num_int64(campaign::preset_maximum(record.preset)),
        p.rect(698, 314, 826, 109), 87);
    if (v.new_best) {
        say(text("MISSION_NEW_RECORD"), p.rect(700, 421, 820, 48), 31, cyan);
    }
    const std::array values{campaign_preset_name(record.preset), elapsed(record.elapsed_ms),
        String::num_int64(record.checks_used), String::num_int64(record.reveals_used)};
    constexpr std::array keys{"RECORD_PRESET", "TIME", "RECORD_CHECKS", "RECORD_REVEALS"};
    for (std::size_t i = 0; i < keys.size(); ++i) {
        const float x = 693 + i * 212;
        draw_neon_panel(p.rect(x, 483, 199, 93), Color{"231335"}, Color{"713a9b"});
        say(text(keys[i]), p.rect(x + 6, 489, 187, 32), 23, Color{"d8c0ea"});
        say(values[i], p.rect(x + 6, 522, 187, 47), 30);
    }
    if (v.chapter_points) {
        const auto total = String::num_int64(*v.chapter_points) + " / " + String::num_int64(v.chapter_maximum);
        say(text("MISSION_CHAPTER_POINTS").replace("{points}", total), p.rect(696, 594, 830, 49), 29);
        const auto bar = p.rect(710, 656, 800, 16);
        draw_rect(bar, Color{"37274d"});
        const auto filled = bar.size.x * (*v.chapter_points / static_cast<float>(v.chapter_maximum));
        draw_rect(Rect2(bar.position, Vector2(filled, bar.size.y)), cyan);
    }
}

} // namespace gridelium::presentation
