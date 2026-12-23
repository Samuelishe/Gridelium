#include "app.hpp"
#include "neon_environment.hpp"

#include <godot_cpp/classes/viewport_texture.hpp>

#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/check_button.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/option_button.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/classes/style_box_texture.hpp>
#include <godot_cpp/classes/system_font.hpp>
#include <godot_cpp/classes/theme_db.hpp>
#include <godot_cpp/classes/translation_server.hpp>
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
    cut = std::clamp(cut, 0.0f, std::min(box.size.x, box.size.y) * 0.47f);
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
    const auto rim = edge.to_html(false);
    const auto top = fill.lightened(0.12f).to_html(false);
    const String shadow = fill.a > 0 ? "#050409" : "none";
    const auto body = String("<defs><linearGradient id='glass' x2='0' y2='1'>"
        "<stop stop-color='#") + top + "'/><stop offset='.48' stop-color='#" + fill.to_html(false) +
        "'/><stop offset='1' stop-color='#" + fill.darkened(0.44f).to_html(false) + "'/></linearGradient></defs>"
        "<path d='M13 3H35L45 13V35L35 45H13L3 35V13Z' fill='" + shadow + "' stroke='#" + rim +
        "' stroke-opacity='" + (halo ? "0.46" : "0.31") + "' stroke-width='1.8'/>"
        "<path d='M14 5H34L43 14V34L34 43H14L5 34V14Z' fill='url(#glass)' fill-opacity='" +
        String::num(fill.a, 3) + "' stroke='#" + rim + "' stroke-width='1.2'/>" +
        "<path d='M7 15L15 7H33L41 15' stroke='#f5e8ff' stroke-opacity='.38' fill='none'/>"
        "<path d='M8 34L15 41H33L40 34' stroke='#0c0715' stroke-opacity='.75' fill='none'/>";
    Ref<StyleBoxTexture> result;
    result.instantiate();
    result->set_texture(svg_texture(body, 48, 48));
    result->set_texture_margin_all(15);
    result->set_content_margin(SIDE_LEFT, 17);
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

constexpr std::array<Vector2, 21> route_nodes{{
    {86, 440}, {229, 285}, {229, 440}, {229, 595}, {369, 361}, {369, 519},
    {506, 237}, {506, 374}, {506, 511}, {506, 648}, {640, 296}, {640, 441}, {640, 587},
    {774, 236}, {774, 375}, {774, 513}, {774, 650}, {908, 292}, {908, 441}, {908, 590}, {1043, 441}
}};
constexpr std::array<std::pair<int, int>, 29> route_links{{
    {1, 2}, {1, 3}, {1, 4}, {2, 5}, {3, 5}, {3, 6}, {4, 6}, {5, 7}, {5, 9},
    {6, 8}, {6, 9}, {6, 10}, {7, 11}, {8, 11}, {9, 12}, {9, 13}, {10, 13},
    {11, 14}, {11, 15}, {12, 15}, {12, 16}, {13, 16}, {13, 17}, {14, 18},
    {15, 18}, {15, 19}, {16, 19}, {16, 20}, {17, 20}
}};
constexpr std::array<int, 7> route_sculptures{1, 5, 7, 9, 10, 15, 21};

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
    const auto normal = chrome(Color{"261c37"}, Color{"826695"}, halo);
    const auto hover = chrome(Color{"362849"}, Color{"c5a9dd"}, halo);
    const auto pressed = chrome(Color{"1b3146"}, Color{"93c6d8"}, halo);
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
    ui_theme->set_stylebox("normal", "NeonPrimary", chrome(Color{"203749"}, Color{"8cbfc9"}, halo));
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
    const auto shadow = chamfer(Rect2(bounds.position + Vector2(1, std::min(5.0f, cut * 0.7f)), bounds.size), cut);
    draw_colored_polygon(shadow, Color(0.018f, 0.011f, 0.031f, 0.84f));
    auto points = chamfer(bounds, cut);
    PackedColorArray paint;
    for (int i = 0; i < points.size(); ++i) {
        const float t = (points[i].y - bounds.position.y) / bounds.size.y;
        const auto top = fill.lightened(0.095f);
        const auto bottom = fill.darkened(0.26f);
        paint.push_back(top.lerp(bottom, t));
    }
    draw_polygon(points, paint);
    points.push_back(points[0]);
    draw_polyline(points, edge.darkened(0.14f), 1.2f, true);
    if (bounds.size.y >= 24) {
        const auto lip = chamfer(bounds.grow(-2.6f), std::max(1.0f, cut - 2.4f));
        auto sheen = edge.lightened(0.38f);
        sheen.a *= 0.52f;
        draw_polyline(PackedVector2Array({lip[7], lip[0], lip[1], lip[2]}), sheen, 1.0f, true);
    }
}

void GrideliumApp::draw_neon_tool(TargetKind kind, const Rect2& bounds, const String& title, float scale, bool enabled) {
    constexpr std::array tools{TargetKind::Number, TargetKind::Pencil, TargetKind::Erase,
        TargetKind::Check, TargetKind::Reveal, TargetKind::Undo, TargetKind::Redo};
    constexpr std::array art{
        "<g fill='#55c7de' stroke='#a8f0f2' stroke-width='1'><path d='M10 9h12v12H10zM26 9h12v12H26zM10 25h12v12H10zM26 25h12v12H26z'/></g><path d='M10 21l3 3h12v-3h-3m4 0 3 3h12v-3h-3M10 37l3 3h12v-3h-3m4 0 3 3h12v-3h-3' fill='#2d719e'/>",
        "<path d='M9 32L31 9q6-5 10 1l1 3-23 25-11 4z' fill='#654bbe' stroke='#d7b6fe' stroke-width='1.5'/><path d='M12 32L35 9q2-1 4 0L16 34Z' fill='#97dbe5'/><path d='M8 42l3-12 9 8z' fill='#c576d5'/><path d='M8 42l2-7 5 5z' fill='#eee3fe'/>",
        "<path d='M7 27l23-17 12 7v10L19 43 7 36z' fill='#60407f' stroke='#d3a4e5' stroke-width='1.5'/><path d='M7 27l12 7 23-17-12-7z' fill='#9a63b9'/><path d='M7 27l12 7 10-7-12-7z' fill='#db97da'/><path d='M19 34v9L7 36v-9z' fill='#af5da7'/>",
        "<path d='M18 31L7 42' stroke='#ae79d9' stroke-width='8' stroke-linecap='round'/><circle cx='28' cy='20' r='14' fill='#2e305c' stroke='#c59fea' stroke-width='2.6'/><circle cx='28' cy='20' r='10.5' fill='#162a3e' stroke='#654b99'/><path d='M22 20l4 4 8-9' fill='none' stroke='#74e1e4' stroke-width='3' stroke-linecap='round'/>",
        "<path d='M24 3l13 8 3 18-15 16-15-8-3-16z' fill='#6c429b' stroke='#e0bafa' stroke-width='1.6'/><path d='M24 3l-5 18 18-10-12 20 15-2-15 16-6-24-9 16-3-16z' fill='#a567ce'/><path d='M24 3l-5 18 6 10 12-20z' fill='#d090e3'/>",
        "<path d='M19 10L7 22l12 9m-11-9h19c11 0 14 10 7 17' fill='none' stroke='#83d9ed' stroke-width='4.2' stroke-linecap='round' stroke-linejoin='round'/>",
        "<path d='M29 10l12 12-12 9m11-9H21C10 22 7 32 14 39' fill='none' stroke='#83d9ed' stroke-width='4.2' stroke-linecap='round' stroke-linejoin='round'/>"
    };
    const auto item = std::ranges::find(tools, kind);
    const auto font = ThemeDB::get_singleton()->get_fallback_font();
    const auto foreground = enabled ? white : Color{"a597b0"};
    if (item == tools.end()) {
        classic_fitted_text(title, bounds.grow(-5 * scale),
            std::max(12, static_cast<int>((kind == TargetKind::Digit ? 34 : 22) * scale)), foreground, font);
        return;
    }
    const auto index = static_cast<std::size_t>(item - tools.begin());
    auto& icon = neon_tools[index];
    if (icon.is_null()) {
        icon = svg_texture(art[index], 48, 48);
    }
    const bool arrow = kind == TargetKind::Undo || kind == TargetKind::Redo;
    const float extent = std::min(bounds.size.y * 0.78f, bounds.size.x * 0.32f);
    const auto center = Vector2(arrow ? bounds.get_center().x : bounds.position.x + 7 * scale + extent / 2,
        bounds.get_center().y);
    if (icon.is_valid()) {
        draw_texture_rect(icon, Rect2(center - Vector2(extent, extent) / 2, Vector2(extent, extent)),
            false, enabled ? Color(1, 1, 1) : Color(0.65f, 0.61f, 0.70f, 0.65f));
    }
    if (!arrow) {
        const float left = center.x + extent / 2 + 2 * scale;
        classic_fitted_text(title, Rect2(left, bounds.position.y, std::max(1.0f, bounds.get_end().x - left - 6 * scale),
            bounds.size.y), std::max(12, static_cast<int>(18 * scale)), foreground, font);
    }
}

namespace {
void draw_neon_art(CanvasItem& canvas, const Ref<Texture2D>& image, const Rect2& bounds, float opacity) {
    if (image.is_valid() && bounds.has_area()) {
        const auto size = image->get_size();
        const auto extent = size * std::min(bounds.size.x / size.x, bounds.size.y / size.y);
        const auto origin = bounds.get_center() - extent / 2;
        constexpr std::array u{0.0f, 0.05f, 0.19f, 0.93f, 1.0f};
        constexpr std::array v{0.0f, 0.055f, 0.88f, 1.0f};
        constexpr std::array edge_u{0.0f, 0.37f, 1.0f, 1.0f, 0.0f};
        constexpr std::array edge_v{0.0f, 1.0f, 1.0f, 0.0f};
        for (std::size_t y = 0; y + 1 < v.size(); ++y) {
            for (std::size_t x = 0; x + 1 < u.size(); ++x) {
                PackedVector2Array vertices, coordinates;
                PackedColorArray colors;
                for (const auto& [i, j] : std::array{std::pair{x, y}, std::pair{x+1, y},
                                                       std::pair{x+1, y+1}, std::pair{x, y+1}}) {
                    const Vector2 uv(u[i], v[j]);
                    coordinates.push_back(uv);
                    vertices.push_back(origin + uv * extent);
                    colors.push_back(Color(1, 1, 1, opacity * edge_u[i] * edge_v[j]));
                }
                canvas.draw_polygon(vertices, colors, coordinates, image);
            }
        }
    }
}
} // namespace

void GrideliumApp::draw_neon_illustration(const Rect2& bounds, float opacity) {
    if (neon_illustration.is_null()) {
        neon_illustration = ResourceLoader::get_singleton()->load("res://art/neon/optical_resonator.png", "Texture2D");
    }
    draw_neon_art(*this, neon_illustration, bounds, opacity);
}

void GrideliumApp::draw_neon_comparator(const Rect2& bounds, float opacity) {
    if (neon_comparator.is_null()) {
        neon_comparator = ResourceLoader::get_singleton()->load("res://art/neon/optical_comparator.png", "Texture2D");
    }
    draw_neon_art(*this, neon_comparator, bounds, opacity);
}

void GrideliumApp::draw_neon_background() {
    const auto size = get_size();
    const PackedVector2Array corners({Vector2{}, Vector2(size.x, 0), size, Vector2(0, size.y)});
    draw_polygon(corners, PackedColorArray({Color{"0d0917"}, Color{"171024"}, Color{"0a0611"}, Color{"150e22"}}));
    if (screen == Screen::Menu) {
        return;
    }
    const auto p = classic_paper_layout();
    const auto center = p.rect(1110, 510, 0, 0).position;
    for (const float radius : {470.0f, 499.0f, 582.0f}) {
        PackedVector2Array arc;
        for (int i = 0; i <= 90; ++i) {
            const auto angle = 6.2831853f * i / 90.0f;
            arc.push_back(center + Vector2(std::cos(angle) * radius, std::sin(angle) * (radius * 0.57f)) * p.scale);
        }
        draw_polyline(arc, Color(0.39f, 0.23f, 0.55f, 0.16f), std::max(1.0f, p.scale), true);
    }
}

void GrideliumApp::draw_neon_pedestal(const Rect2& bounds, float scale) {
    const auto center = bounds.get_center() + Vector2(0, bounds.size.y * 0.29f);
    const auto oval = [&](float x, float y, float drop, Color tint) {
        PackedVector2Array ring;
        for (int i = 0; i < 54; ++i) {
            const float angle = 6.2831853f * i / 54;
            ring.push_back(center + Vector2(std::cos(angle) * x, drop + std::sin(angle) * y));
        }
        draw_colored_polygon(ring, tint.darkened(0.65f));
        ring.push_back(ring[0]);
        draw_polyline(ring, tint, std::max(1.0f, 1.2f * scale), true);
    };
    const float width = bounds.size.x * 0.30f;
    oval(width, width * 0.22f, 12 * scale, Color{"3f3059"});
    oval(width, width * 0.22f, 2 * scale, Color{"725788"});
    oval(width * 0.82f, width * 0.18f, 0, Color{"574272"});
}

void GrideliumApp::draw_neon_form(const char* heading) {
    const auto bounds = form_frame->get_rect();
    const auto width = get_size().x;
    const float top = std::max(12.0f, bounds.position.y - 65.0f);
    const auto font = ui_theme->get_default_font();
    if (screen == Screen::Settings) {
        draw_neon_panel(bounds.grow(16), Color{"191327"}, Color{"765e83"}, 14);
        draw_rect(Rect2(bounds.position + Vector2(-12, 47), Vector2(bounds.size.x + 24, 1)), Color{"473651"});
    } else {
        const auto right = width - bounds.get_end().x - 26;
        if (right > 182) {
            draw_neon_comparator(Rect2(bounds.get_end().x + 4, get_size().y * 0.14f, right + 22,
                get_size().y * 0.74f), 0.94f);
        }
        draw_neon_panel(bounds.grow(16), Color{"1b132b"}, Color{"765e83"}, 15);
    }
    if (heading) {
        classic_fitted_text(text(heading), Rect2(bounds.position.x, top, bounds.size.x, 47),
            screen == Screen::Settings ? 33 : 36, white, font, HORIZONTAL_ALIGNMENT_LEFT);
    }
}

const Ref<Texture2D>& GrideliumApp::neon_medal(campaign::Medal medal) {
    const auto index = static_cast<std::size_t>(medal);
    auto& texture = neon_medals.at(index);
    if (texture.is_valid()) {
        return texture;
    }
    constexpr std::array silhouettes{
        "M24 18H72L91 37V72L71 91H25L5 72V37Z",
        "M48 5L88 25L93 58L72 84L48 99L24 84L3 58L8 25Z",
        "M48 3L69 12L88 25L96 48L91 71L72 89L48 98L23 89L5 71L0 48L9 25L28 12Z",
        "M48 1L62 22L89 15L83 42L98 55L77 70L77 91L60 87L48 101L36 87L19 91L19 70L0 55L13 42L7 15L34 22Z",
    };
    constexpr std::array interiors{
        "<path d='M31 27H65L78 41V66L64 80H31L18 66V41Z' fill='url(#shadow)'/><path d='M26 67L38 43H58L70 67Z' fill='url(#glass)'/><path d='M38 43L48 31L58 43L48 67Z' fill='#ffe1c8' opacity='.74'/>",
        "<path d='M48 16L75 33L79 59L48 87L17 59L21 33Z' fill='url(#shadow)'/><path d='M48 21L69 53L48 78L27 53Z' fill='url(#glass)'/><path d='M48 21V78L27 53Z M12 44L27 56L19 67Z M84 44L69 56L77 67Z' fill='#f2f0ff' opacity='.62'/>",
        "<circle cx='48' cy='51' r='36' fill='url(#shadow)' stroke='url(#edge)' stroke-width='2'/><circle cx='48' cy='51' r='29' fill='url(#glass)'/><path d='M48 25L63 36L73 51L63 65L48 77L32 65L23 51L32 36Z M48 25V77M23 51H73M32 36L63 65M63 36L32 65' fill='none' stroke='#fff0b2' stroke-width='1.7'/><path d='M48 25L55 43L48 51L32 36Z' fill='#fff4cb'/>",
        "<path d='M48 10L81 48L48 92L15 48Z' fill='url(#shadow)' stroke='url(#edge)' stroke-width='2'/><path d='M48 16L74 48L48 83L22 48Z' fill='url(#glass)'/><path d='M48 16L55 50L22 48Z M48 83L55 50L74 48Z' fill='#d7faff' opacity='.72'/><path d='M48 16L41 50L48 83L55 50Z' fill='#f4f0ff' opacity='.76'/><path d='M12 29L28 49L12 56M84 29L68 49L84 56' fill='none' stroke='#cfedff' stroke-width='1.8'/>",
    };
    constexpr std::array highlights{"#ffd4b5", "#f4f1ff", "#ffe99b", "#dcfaff"};
    constexpr std::array metals{"#9b584d", "#707c9f", "#ab741e", "#626eb6"};
    constexpr std::array shadows{"#2d1635", "#252040", "#60331a", "#2c214e"};
    constexpr std::array gems{"#e97d6f", "#998cec", "#e8ae43", "#747cea"};
    const String edge(highlights[index]), metal(metals[index]), dark(shadows[index]), glass(gems[index]);
    const String shape(silhouettes[index]);
    const auto body = String("<defs><linearGradient id='edge' x2='1' y2='1'><stop stop-color='") + edge +
        "'/><stop offset='.38' stop-color='" + metal + "'/><stop offset='.73' stop-color='" + dark +
        "'/><stop offset='1' stop-color='" + edge + "'/></linearGradient><linearGradient id='shadow' x2='0' y2='1'>"
        "<stop stop-color='" + dark + "'/><stop offset='1' stop-color='#090615'/></linearGradient>"
        "<linearGradient id='glass' x2='.85' y2='1'><stop stop-color='" + edge + "'/><stop offset='.54' stop-color='" +
        glass + "'/><stop offset='1' stop-color='" + dark + "'/></linearGradient></defs>"
        "<g transform='translate(8,6)'><path d='" + shape + "' transform='translate(1,4)' fill='#080511' opacity='.8'/>"
        "<path d='" + shape + "' fill='url(#edge)' stroke='" + edge +
        "' stroke-width='1.35'/>" + String(interiors[index]) + "</g>";
    texture = svg_texture(body, 114, 114);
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
    label(camera, text("CONTROL_ORBIT_GESTURE"), 15, true);
    label(camera, text("CONTROL_ZOOM_GESTURE"), 15, true);
    edge_pan_option = toggle(camera, "CONTROL_EDGE", pending_controls.edge_pan);
    reduced_effects_option = toggle(camera, "CONTROL_REDUCED", pending_controls.reduced_effects);
    camera_speed_option = options(camera, "CONTROL_SPEED", true);
    orbit_speed_option = options(camera, "CONTROL_ORBIT_SPEED", true);
    zoom_speed_option = options(camera, "CONTROL_ZOOM_SPEED", true);
    spatial_quality_option = options(camera, "CONTROL_SPATIAL_QUALITY", true);
    for (const auto* quality : {"CONTROL_AA_OFF", "CONTROL_AA_2", "CONTROL_AA_4"}) {
        spatial_quality_option->add_item(text(quality));
    }
    glow_option = options(camera, "CONTROL_GLOW", true);
    for (int level = 0; level < 5; ++level) {
        camera_speed_option->add_item(String::num_int64(level + 1));
        orbit_speed_option->add_item(String::num_int64(level + 1));
        zoom_speed_option->add_item(String::num_int64(level + 1));
        glow_option->add_item(String::num_int64(level));
    }
    camera_view_option = options(camera, "CONTROL_DEFAULT_VIEW", true);
    camera_view_option->add_item(text("CONTROL_ISOMETRIC"));
    camera_view_option->add_item(text("CONTROL_FRONTAL"));
    camera_view_option->select(pending_controls.frontal ? 1 : 0);
    camera_speed_option->select(pending_controls.camera_speed - 1);
    orbit_speed_option->select(pending_controls.orbit_speed - 1);
    zoom_speed_option->select(pending_controls.zoom_speed - 1);
    spatial_quality_option->select(pending_controls.spatial_quality);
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
    orbit_speed_option->select(pending_controls.orbit_speed - 1);
    zoom_speed_option->select(pending_controls.zoom_speed - 1);
    spatial_quality_option->select(pending_controls.spatial_quality);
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

String GrideliumApp::neon_mission_name(int mission) const {
    const auto number = String::num_int64(mission).pad_zeros(2);
    const String key = "NEON_MISSION_" + number;
    return number + String("  ") + String(TranslationServer::get_singleton()->translate(StringName(key)));
}

void GrideliumApp::prepare_neon_map_preview(int mission) {
    auto& preview = classic_map->previews.at(mission);
    if (preview) {
        return;
    }
    preview = make_neon_preview(mission);
}

SubViewport* GrideliumApp::make_neon_preview(int mission) {
    auto* preview = memnew(SubViewport);
    preview->set_use_own_world_3d(true);
    preview->set_transparent_background(true);
    preview->set_disable_input(true);
    preview->set_size({512, 358});
    preview->set_msaa_3d(static_cast<Viewport::MSAA>(player_preferences_data.controls.spatial_quality));
    form_frame->add_child(preview);
    auto* stage = memnew(Node3D);
    preview->add_child(stage);
    build_neon_preview(*stage, mission);
    auto* camera = memnew(Camera3D);
    preview->add_child(camera);
    camera->set_orthogonal(2.15f, 0.05f, 30);
    camera->set_position({2.2f, 2.6f, 5.8f});
    camera->look_at({0, 0.11f, 0});
    camera->make_current();
    preview->set_update_mode(SubViewport::UPDATE_ONCE);
    return preview;
}

void GrideliumApp::layout_neon_map() {
    auto& view = *classic_map;
    const auto p = classic_paper_layout();
    form_frame->set_size(get_size());
    place_classic_paper_control(view.back, p.rect(35, 21, 66, 54));
    place_classic_paper_control(view.home, p.rect(113, 21, 66, 54));
    place_classic_paper_control(view.launch, p.rect(1150, 596, 450, 69));
    place_classic_paper_control(view.setup, p.rect(1150, 682, 450, 64));
    place_classic_paper_control(view.ranking, p.rect(1150, 762, 450, 60));
    place_classic_paper_control(view.requirement, p.rect(1157, 602, 436, 210));
    place_classic_paper_control(status, p.rect(1157, 836, 436, 45));
    place_classic_paper_control(generation_cancel_button, p.rect(1150, 886, 450, 48));
    for (auto* item : {view.launch, view.setup, view.ranking, generation_cancel_button}) {
        item->add_theme_font_size_override("font_size", p.font(28));
    }
    for (auto* item : {view.requirement, status}) {
        item->add_theme_font_override("font", ui_theme->get_default_font());
        item->add_theme_font_size_override("font_size", p.font(24));
        item->add_theme_color_override("font_color", white);
    }
    for (const auto& tile : view.tiles) {
        const auto point = route_nodes.at(tile.mission->number - 1);
        place_classic_paper_control(tile.button, p.rect(point.x - 41, point.y - 41, 82, 82));
    }
    for (const int mission : route_sculptures) {
        prepare_neon_map_preview(mission);
    }
    queue_redraw();
}

void GrideliumApp::draw_neon_map() {
    draw_neon_background();
    const auto p = classic_paper_layout();
    const auto& v = *classic_map;
    const auto route = p.rect(36, 111, 1061, 630);
    draw_neon_panel(route, Color(0.065f, 0.040f, 0.106f, 0.72f), Color{"544264"}, 21 * p.scale);
    const auto exhibit = p.rect(1115, 93, 521, 748);
    draw_neon_panel(exhibit, Color{"211532"}, Color{"82658d"}, 23 * p.scale);
    const auto font = ui_theme->get_default_font();
    const auto say = [&](const String& value, Rect2 box, float size, Color tint = white) {
        classic_fitted_text(value, box, p.font(size), tint, font);
    };
    classic_fitted_text(chapter_name(campaign::Theme::Neon), p.rect(204, 18, 360, 61), p.font(42),
        white, font, HORIZONTAL_ALIGNMENT_LEFT);
    say(text("CLASSIC_MISSIONS_CLEARED") + "  " + String::num_int64(v.completed) + " / " +
        String::num_int64(v.tiles.size()), p.rect(878, 20, 354, 59), 27, Color{"e5c9f3"});
    say(String::num_int64(v.points) + " / " + String::num_int64(v.maximum), p.rect(1330, 18, 270, 61), 36, cyan);
    const auto conduit = [&](int start, int end) {
        const auto a = route_nodes[start - 1], b = route_nodes[end - 1];
        const bool powered = v.tiles[start - 1].available && v.tiles[end - 1].available;
        PackedVector2Array curve;
        for (int i = 0; i <= 36; ++i) {
            const float t = i / 36.0f;
            const float y = std::lerp(a.y, b.y, t * t * (3 - 2 * t));
            curve.push_back(p.rect(std::lerp(a.x, b.x, t), y, 0, 0).position);
        }
        draw_polyline(curve, Color{"10091c"}, 17 * p.scale, true);
        draw_polyline(curve, powered ? Color{"563969"} : Color{"301f3e"}, 12 * p.scale, true);
        draw_polyline(curve, powered ? Color{"906eac"} : Color{"5b456e"}, 6.5f * p.scale, true);
        draw_polyline(curve, powered ? Color{"cab0de"} : Color{"80648e"}, 2.0f * p.scale, true);
    };
    for (const auto& [start, end] : route_links) {
        conduit(start, end);
    }
    for (int start = 18; start <= 20; ++start) {
        conduit(start, 21);
    }
    const auto sculpture = [&](int mission, const Rect2& box, Color tint = Color(1, 1, 1)) {
        if (auto* preview = v.previews[mission]) {
            const Ref<Texture2D> image = preview->get_texture();
            draw_texture_rect(image, box, false, tint);
        }
    };
    constexpr std::array<Vector2, route_sculptures.size()> sculpture_places{{
        {103, 330}, {369, 252}, {507, 153}, {398, 657}, {606, 682}, {774, 303}, {1032, 323},
    }};
    for (std::size_t i = 0; i < route_sculptures.size(); ++i) {
        const auto point = sculpture_places[i];
        const auto box = p.rect(point.x - 64, point.y - 45, 128, 90);
        sculpture(route_sculptures[i], box);
    }
    for (std::size_t index = 0; index < v.tiles.size(); ++index) {
        const auto& tile = v.tiles[index];
        const bool picked = index == v.selected;
        const Color edge = picked || tile.button->has_focus() ? cyan :
            tile.available ? violet.darkened(0.19f).lightened(tile.hover * 0.36f) : Color{"594364"};
        const auto bounds = tile.button->get_rect().grow(-tile.pressed * 3 * p.scale);
        draw_neon_panel(bounds, tile.available ? Color{"382647"}.lerp(Color{"224760"}, picked ? 0.78f : tile.hover * 0.35f) :
            Color{"181120"}, edge, 18 * p.scale);
        const auto tint = tile.available ? white : Color{"b5a5bd"};
        say(String::num_int64(tile.mission->number).pad_zeros(2),
            Rect2(bounds.position, Vector2(bounds.size.x, bounds.size.y * 0.69f)), 36, tint);
        const auto base = bounds.position + Vector2(bounds.size.x * 0.5f, bounds.size.y * 0.76f);
        if (tile.active) {
            draw_circle(base, 4 * p.scale, cyan, false, 2 * p.scale, true);
        } else if (!tile.available) {
            const Rect2 lock(base - Vector2(6, 3) * p.scale, Vector2(12, 9) * p.scale);
            draw_rect(lock, tint, false, 1.4f * p.scale);
            draw_arc(base - Vector2(0, 3) * p.scale, 3.7f * p.scale, 3.14f, 6.28f, 12, tint, 1.4f * p.scale, true);
        } else if (tile.best || tile.archived_points) {
            const int score = tile.best ? *tile.best : *tile.archived_points;
            const auto& medal = neon_medal(campaign::medal_for_points(score));
            if (medal.is_valid()) {
                draw_texture_rect(medal, Rect2(base - Vector2(11, 10) * p.scale, Vector2(22, 22) * p.scale), false);
            }
        }
    }
    say(text("NEON_GROUP_ACCESS"), p.rect(104, 782, 950, 48), 25, Color{"b3a1c7"});
    const auto& tile = v.tiles[v.selected];
    constexpr std::array group_names{"NEON_PERIPHERY", "NEON_TRUNKS", "NEON_CRYSTALS", "NEON_RESONANCE", "NEON_CORE_GROUP"};
    say(text(group_names.at(tile.row)), p.rect(1150, 100, 450, 34), 23, Color{"bc9ac9"});
    say(neon_mission_name(tile.mission->number), p.rect(1115, 137, 520, 71), 47);
    say(puzzle_type_name(campaign::puzzle_type(tile.mission->rules)) + String::utf8(" · 9×9"),
        p.rect(1135, 211, 480, 45), 30, Color{"d8bedf"});
    const auto* status_key = !tile.available ? "MISSION_LOCKED" : tile.active ? "MISSION_IN_PROGRESS" :
        tile.best ? "CLASSIC_MISSION_COMPLETED" : "MISSION_AVAILABLE";
    say(text(status_key), p.rect(1150, 264, 450, 40), 26, tile.available ? cyan : Color{"b9a2c3"});
    const auto showcase = p.rect(1150, 310, 450, 243);
    draw_neon_pedestal(showcase, p.scale);
    sculpture(tile.mission->number, p.rect(1201, 313, 348, 243));
    if (tile.best || tile.archived_points) {
        const int score = tile.best ? *tile.best : *tile.archived_points;
        const auto* key = tile.best ? "MISSION_BEST" : "BUREAU_ARCHIVED_BEST";
        say(text(key).replace("{points}", String::num_int64(score)), p.rect(1170, 555, 410, 37), 27);
    }
}

void GrideliumApp::layout_neon_preparation() {
    const auto p = classic_paper_layout();
    auto& v = *classic_preparation;
    if (!v.neon_preview) {
        v.neon_preview = make_neon_preview(v.mission->number);
    }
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
    say(neon_mission_name(v.mission->number), p.rect(89, 183, 347, 62), 38);
    say(puzzle_type_name(campaign::puzzle_type(v.mission->rules)), p.rect(91, 255, 341, 45), 28, cyan);
    draw_neon_pedestal(p.rect(83, 294, 355, 220), p.scale);
    if (v.neon_preview) {
        draw_texture_rect(v.neon_preview->get_texture(), p.rect(97, 283, 327, 229), false);
    }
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
    const auto badge = p.rect(133, 213, 426, 426);
    draw_neon_pedestal(p.rect(84, 399, 523, 319), p.scale);
    if (art.is_valid()) {
        const auto fit = badge.grow(-35 * p.scale * (1 - progress));
        draw_texture_rect(art, fit, false, Color(1, 1, 1, 0.76f + progress * 0.24f));
    }
    const auto* mission = campaign::find_mission(record.mission_id);
    if (mission) {
        say(neon_mission_name(mission->number) + String::utf8(" · ") + puzzle_type_name(record.type),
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
