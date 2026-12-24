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
#include <godot_cpp/classes/window.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace godot;

namespace gridelium::presentation {
namespace {

const Color violet = Color::hex(0xab53e3ff);
const Color cyan = Color::hex(0x72e9fbff);
const Color white = Color::hex(0xfaf3ffff);
const Color route_magenta = Color::hex(0xff3be9ff);
const Color route_violet = Color::hex(0xab50ffff);
constexpr Vector2 map_exhibit_size{605, 466};
constexpr Vector2 preparation_exhibit_size{826, 697};

void size_neon_preview(SubViewport& viewport, Vector2 bounds) {
    // MSAA разрешает покрытие в пиксели получателя. ViewportTexture не имеет цепочки mipmaps.
    constexpr Vector2 aspect(1008, 706);
    const float scale = std::min(bounds.x / aspect.x, bounds.y / aspect.y);
    const auto pixels = Vector2i((aspect * scale).round()).max({2, 2});
    if (viewport.get_size() != pixels) {
        viewport.set_size(pixels);
        viewport.set_update_mode(SubViewport::UPDATE_ONCE);
    }
}

struct NeonConduit {
    PackedVector2Array path;
    bool powered;
};

Ref<ImageTexture> render_neon_routes(const std::vector<NeonConduit>& conduits, float scale, bool glow,
    Vector2i& origin) {
    // У спаев покрытие определяется расстоянием до общего контура. Концы ветвей не складывают ореолы.
    const float reach = (glow ? 18.0f : 7.5f) * scale + 1;
    Rect2 bounds(conduits.front().path[0], {});
    for (const auto& conduit : conduits) {
        for (const auto& point : conduit.path) {
            bounds = bounds.expand(point);
        }
    }
    bounds = bounds.grow(reach);
    origin = Vector2i(bounds.position.floor());
    const Vector2i size = Vector2i(bounds.get_end().ceil()) - origin;
    const float limit = reach * reach;
    const std::size_t pixel_count = static_cast<std::size_t>(size.x) * size.y;
    std::array distances{std::vector<float>(pixel_count, limit), std::vector<float>(pixel_count, limit)};
    for (const auto& conduit : conduits) {
        auto& field = distances[conduit.powered];
        for (int i = 1; i < conduit.path.size(); ++i) {
            const auto start = conduit.path[i - 1] - Vector2(origin);
            const auto end = conduit.path[i] - Vector2(origin);
            const auto step = end - start;
            const float length_squared = step.length_squared();
            if (length_squared < 0.001f) {
                continue;
            }
            const auto low = Vector2i((start.min(end) - Vector2(reach, reach)).floor()).max({});
            const auto high = Vector2i((start.max(end) + Vector2(reach, reach)).ceil()).min(size);
            for (int y = low.y; y < high.y; ++y) {
                for (int x = low.x; x < high.x; ++x) {
                    const Vector2 delta = Vector2(x + 0.5f, y + 0.5f) - start;
                    const float along = std::clamp(delta.dot(step) / length_squared, 0.0f, 1.0f);
                    auto& d = field[y * size.x + x];
                    d = std::min(d, (delta - step * along).length_squared());
                }
            }
        }
    }
    PackedByteArray data;
    data.resize(pixel_count * 4);
    auto* pixels = data.ptrw();
    for (std::size_t i = 0; i < pixel_count; ++i) {
        Color composite{"220831"};
        const float nearest = std::sqrt(std::min(distances[0][i], distances[1][i]));
        composite.a = std::clamp(7.5f * scale + 0.5f - nearest, 0.0f, 1.0f);
        for (const bool powered : {false, true}) {
            const float squared = distances[powered][i];
            if (squared >= limit) {
                continue;
            }
            const auto tint = powered ? route_magenta : route_violet;
            const float strength = powered ? 0.93f : 0.38f;
            const float distance = std::sqrt(squared);
            const auto coverage = [&](float radius) { return std::clamp(radius * scale + 0.5f - distance, 0.0f, 1.0f); };
            auto rim = tint;
            auto core = tint.lerp(white, 0.84f);
            if (glow) {
                const float falloff = std::clamp(1.0f - distance / (18.0f * scale), 0.0f, 1.0f);
                rim.a = 0.68f * strength * falloff * falloff;
                composite = composite.blend(rim);
            }
            rim.a = strength * coverage(2.85f);
            core.a = strength * coverage(1.20f);
            composite = composite.blend(rim).blend(core);
        }
        const auto rgba = composite.to_rgba32();
        for (int channel = 0; channel < 4; ++channel) {
            pixels[i * 4 + channel] = static_cast<std::uint8_t>(rgba >> (24 - channel * 8));
        }
    }
    return ImageTexture::create_from_image(Image::create_from_data(size.x, size.y, false, Image::FORMAT_RGBA8, data));
}

PackedVector2Array chamfer(const Rect2& box, float cut) {
    const auto a = box.position;
    const auto b = box.get_end();
    cut = std::clamp(cut, 0.0f, std::min(box.size.x, box.size.y) * 0.47f);
    return PackedVector2Array({Vector2(a.x + cut, a.y), Vector2(b.x, a.y), Vector2(b.x, b.y - cut),
        Vector2(b.x - cut, b.y), Vector2(a.x, b.y), Vector2(a.x, a.y + cut)});
}

Ref<ImageTexture> svg_texture(const String& body, int width, int height, float scale = 1.0f) {
    Ref<Image> image;
    image.instantiate();
    const auto dimensions = String(" width='") + String::num_int64(width) + "' height='" + String::num_int64(height) + "'>";
    if (image->load_svg_from_string("<svg xmlns='http://www.w3.org/2000/svg'" + dimensions + body + "</svg>", scale) != OK) {
        return {};
    }
    if (scale > 1.0f) {
        image->generate_mipmaps();
    }
    return ImageTexture::create_from_image(image);
}

Ref<StyleBoxTexture> chrome(Color fill, Color edge, bool halo = true) {
    const auto rim = edge.to_html(false);
    const auto top = fill.lightened(0.048f).to_html(false);
    const String shadow = fill.a > 0 ? "#050409" : "none";
    const auto body = String("<defs><linearGradient id='glass' x2='0' y2='1'>"
        "<stop stop-color='#") + top + "'/><stop offset='.48' stop-color='#" + fill.to_html(false) +
        "'/><stop offset='1' stop-color='#" + fill.darkened(0.23f).to_html(false) + "'/></linearGradient></defs>"
        "<path d='M14 3H45V34L34 45H3V14Z' fill='" + shadow + "' stroke='#" + rim +
        "' stroke-opacity='" + (halo ? "0.30" : "0.12") + "' stroke-width='1.8'/>"
        "<path d='M15 5H43V33L33 43H5V15Z' fill='url(#glass)' fill-opacity='" +
        String::num(fill.a, 3) + "' stroke='#" + rim + "' stroke-width='1.2'/>" +
        "<path d='M7 15L15 7H41' stroke='#f5e8ff' stroke-opacity='.25' fill='none'/>"
        "<path d='M7 41H33L41 33' stroke='#0c0715' stroke-opacity='.32' fill='none'/>";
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
    {128, 234}, {350, 177}, {339, 235}, {328, 293}, {603, 209}, {592, 268},
    {874, 155}, {863, 213}, {852, 271}, {841, 329},
    {868, 411}, {856, 470}, {844, 530},
    {532, 388}, {520, 444}, {507, 500}, {494, 556},
    {456, 656}, {442, 715}, {429, 775}, {751, 720}
}};
constexpr std::array<Color, 3> sector_lights{{Color(0.97f, 0.23f, 0.85f),
    Color(0.68f, 0.35f, 1.0f), Color(0.34f, 0.77f, 1.0f)}};

String elapsed(std::int64_t milliseconds) {
    const auto seconds = milliseconds / 1000;
    return String::num_int64(seconds / 60) + ":" + String::num_int64(seconds % 60).pad_zeros(2);
}

} // namespace

bool GrideliumApp::uses_neon_ui() const {
    return ui_theme_context() == campaign::Theme::Neon;
}

void GrideliumApp::style_neon_controls() {
    if (neon_display.is_null()) {
        neon_display = ResourceLoader::get_singleton()->load("res://art/neon/fonts/RussoOne-Regular.ttf", "FontFile");
    }
    Ref<SystemFont> font;
    font.instantiate();
    font->set_font_names(PackedStringArray({"Segoe UI Variable", "Segoe UI", "Arial"}));
    font->set_font_weight(550);
    ui_theme->set_default_font(font);
    ui_theme->set_default_font_size(workshop_screen() ? 16 : 19);
    const bool halo = !player_preferences_data.controls.reduced_effects && player_preferences_data.controls.glow > 0;
    const auto normal = chrome(Color{"1c102d"}, Color{"9461bd"}, false);
    const auto hover = chrome(Color{"32174b"}, Color{"de94f9"}, halo);
    const auto pressed = chrome(Color{"142d45"}, Color{"71e3fa"}, halo);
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
    ui_theme->set_stylebox("normal", "NeonPrimary", chrome(Color{"142e47"}, Color{"71e8ff"}, halo));
    ui_theme->set_stylebox("hover", "NeonPrimary", chrome(Color{"1b3c53"}, Color{"a3f4ff"}, halo));
    ui_theme->set_type_variation("NeonMission", "Button");
    ui_theme->set_stylebox("normal", "NeonMission", chrome(Color{"220931"}, Color{"ffc8f7"}, halo));
    ui_theme->set_stylebox("hover", "NeonMission", chrome(Color{"3b1254"}, Color{"fff4fe"}, halo));
    ui_theme->set_stylebox("pressed", "NeonMission", chrome(Color{"261341"}, Color{"7be9ff"}, halo));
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
        const auto top = fill.lerp(Color{"4e236f"}, 0.16f);
        const auto bottom = fill.darkened(0.19f);
        paint.push_back(top.lerp(bottom, t));
    }
    draw_polygon(points, paint);
    points.push_back(points[0]);
    draw_polyline(points, edge.darkened(0.14f), 1.2f, true);
    if (bounds.size.y >= 24) {
        const auto lip = chamfer(bounds.grow(-2.6f), std::max(1.0f, cut - 2.4f));
        auto sheen = edge.lightened(0.38f);
        sheen.a *= 0.52f;
        draw_polyline(PackedVector2Array({lip[5], lip[0], lip[1]}), sheen, 1.0f, true);
    }
}

Ref<Texture2D> GrideliumApp::neon_action_icon(Command action) {
    const char* path = nullptr;
    switch (action) {
    case Command::Campaign: path = "M6 3l13 9-13 9z"; break;
    case Command::Play: path = "M3 3h7v7H3zM14 3h7v7h-7zM3 14h7v7H3zM14 14h7v7h-7z"; break;
    case Command::Workshop:
    case Command::QuickPrint: path = "M6 8V3h12v5M6 18H3V8h18v10h-3M6 14h12v8H6zM17 11h1"; break;
    case Command::Settings: path = "M3 6h5m5 0h8M3 12h12m5 0h1M3 18h2m5 0h11M9 3v6m8 0v6M6 15v6"; break;
    case Command::Quit: path = "M10 4H3v16h7M8 12h13m-5-5 5 5-5 5"; break;
    case Command::BookNew: path = "M7 2h11v20H5V5zM8 8h7m-7 4h7m-7 4h4"; break;
    case Command::BookLibrary: path = "M3 4h5v16H3zM10 3h5v17h-5zM16 6l3-1 4 14-4 1z"; break;
    default: return {};
    }
    return svg_texture(String("<g transform='scale(2)' fill='none' stroke='#eaf2ff' stroke-width='1.8' "
        "stroke-linecap='round' stroke-linejoin='round'><path d='") + path + "'/></g>", 48, 48);
}

void GrideliumApp::draw_neon_tool(TargetKind kind, const Rect2& bounds, const String& title, float scale, bool enabled) {
    constexpr std::array tools{TargetKind::Number, TargetKind::Pencil, TargetKind::Erase,
        TargetKind::Check, TargetKind::Reveal, TargetKind::Undo, TargetKind::Redo};
    constexpr std::array art{
        "<g fill='#55c7de' stroke='#a8f0f2' stroke-width='1'><path d='M10 9h12v12H10zM26 9h12v12H26zM10 25h12v12H10zM26 25h12v12H26z'/></g><path d='M10 21l3 3h12v-3h-3m4 0 3 3h12v-3h-3M10 37l3 3h12v-3h-3m4 0 3 3h12v-3h-3' fill='#2d719e'/>",
        "<path d='M9 32L31 9q6-5 10 1l1 3-23 25-11 4z' fill='#654bbe' stroke='#d7b6fe' stroke-width='1.5'/><path d='M12 32L35 9q2-1 4 0L16 34Z' fill='#97dbe5'/><path d='M8 42l3-12 9 8z' fill='#c576d5'/><path d='M8 42l2-7 5 5z' fill='#eee3fe'/>",
        "<path d='M7 27l23-17 12 7v10L19 43 7 36z' fill='#60407f' stroke='#d3a4e5' stroke-width='1.5'/><path d='M7 27l12 7 23-17-12-7z' fill='#9a63b9'/><path d='M7 27l12 7 10-7-12-7z' fill='#db97da'/><path d='M19 34v9L7 36v-9z' fill='#af5da7'/>",
        "<path d='M18 31L7 42' stroke='#ae79d9' stroke-width='8' stroke-linecap='round'/><circle cx='28' cy='20' r='14' fill='#2e305c' stroke='#c59fea' stroke-width='2.6'/><circle cx='28' cy='20' r='10.5' fill='#162a3e' stroke='#654b99'/><path d='M22 20l4 4 8-9' fill='none' stroke='#74e1e4' stroke-width='3' stroke-linecap='round'/>",
        "<path d='M4 24Q24 1 44 24Q24 47 4 24Z' fill='#502a73' stroke='#ecc4ff' stroke-width='2.8'/><circle cx='24' cy='24' r='8' fill='#9deaff'/><circle cx='24' cy='24' r='3.5' fill='#142946'/>",
        "<path d='M19 10L7 22l12 9m-11-9h19c11 0 14 10 7 17' fill='none' stroke='#83d9ed' stroke-width='4.2' stroke-linecap='round' stroke-linejoin='round'/>",
        "<path d='M29 10l12 12-12 9m11-9H21C10 22 7 32 14 39' fill='none' stroke='#83d9ed' stroke-width='4.2' stroke-linecap='round' stroke-linejoin='round'/>"
    };
    const auto item = std::ranges::find(tools, kind);
    const auto font = ThemeDB::get_singleton()->get_fallback_font();
    const auto foreground = enabled ? white : Color{"a597b0"};
    if (kind == TargetKind::Digit) {
        number_glyphs.draw(*this, campaign::Theme::Neon, title.to_int(), bounds, foreground, NumberGlyphs::Role::Key);
        return;
    }
    if (item == tools.end()) {
        classic_fitted_text(title, bounds.grow(-5 * scale),
            std::max(12, static_cast<int>(22 * scale)), foreground, font);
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
        neon_illustration = ResourceLoader::get_singleton()->load("res://art/neon/thermo_gallery.png", "Texture2D");
    }
    draw_neon_art(*this, neon_illustration, bounds, opacity);
}

void GrideliumApp::draw_neon_workshop_art(const Rect2& bounds, float opacity) {
    if (neon_workshop_art.is_null()) {
        neon_workshop_art = ResourceLoader::get_singleton()->load("res://art/neon/workshop_counter.png", "Texture2D");
    }
    draw_neon_art(*this, neon_workshop_art, bounds, opacity);
}

void GrideliumApp::draw_neon_background() {
    const auto size = get_size();
    const PackedVector2Array corners({Vector2{}, Vector2(size.x, 0), size, Vector2(0, size.y)});
    draw_polygon(corners, PackedColorArray({Color{"0d0917"}, Color{"171024"}, Color{"0a0611"}, Color{"150e22"}}));
    if (screen == Screen::Menu) {
        return;
    }
    const auto p = classic_paper_layout();
    if (screen == Screen::Game) {
        draw_rect(Rect2({}, size), Color{"110a1e"});
        const auto header = p.rect(0, 0, 1672, 62);
        draw_rect(header, Color{"140a21"});
        draw_line(Vector2(0, header.get_end().y), Vector2(size.x, header.get_end().y),
            Color{"603177"}, std::max(1.0f, p.scale), true);
        return;
    }
    const auto point = [&](float x, float y) { return p.rect(x, y, 0, 0).position; };
    if (screen == Screen::Mission) {
        const auto a = p.rect(0, 415, 1672, 526);
        draw_polygon(PackedVector2Array({a.position, {a.get_end().x, a.position.y}, a.get_end(), {0, a.get_end().y}}),
            PackedColorArray({Color{"140622"}, Color{"13071f"}, Color{"0c0518"}, Color{"2a103f"}}));
        return;
    }
    const bool stage = screen == Screen::Missions || screen == Screen::Victory ||
        screen == Screen::Chapters || screen == Screen::Pause;
    if (!stage) {
        if (neon_map_terraces.is_null()) {
            neon_map_terraces = ResourceLoader::get_singleton()->load("res://art/neon/route_terraces.webp", "Texture2D");
        }
        if (neon_map_terraces.is_valid()) {
            draw_texture_rect_region(neon_map_terraces, p.rect(0, 489, 1672, 452),
                Rect2(0, 487, 1672, 452), Color(0.43f, 0.34f, 0.54f, 0.46f));
        }
    }
    const auto architectural_edge = [&](const PackedVector2Array& path, Color color) {
        if (stage && !player_preferences_data.controls.reduced_effects && player_preferences_data.controls.glow) {
            color.a = 0.13f;
            draw_polyline(path, color, 15 * p.scale, true);
            draw_polyline(path, color, 6 * p.scale, true);
        }
        color.a = stage ? 0.85f : 0.34f;
        draw_polyline(path, color, std::max(1.0f, 2 * p.scale), true);
    };
    draw_polygon(PackedVector2Array({point(0, 147), point(532, 79), point(818, 123), point(0, 441)}),
        PackedColorArray({Color{"24153d"}, Color{"2c154a"}, Color{"180e2b"}, Color{"10091b"}}));
    draw_polygon(PackedVector2Array({point(1018, 246), point(1428, 107), point(1672, 196), point(1672, 563)}),
        PackedColorArray({Color{"171128"}, Color{"25143f"}, Color{"170f2e"}, Color{"11091e"}}));
    draw_polygon(PackedVector2Array({point(0, 785), point(244, 726), point(718, 895), point(1236, 776),
        point(1672, 844), point(1672, 941), point(0, 941)}),
        PackedColorArray({Color{"1c1034"}, Color{"24153c"}, Color{"180e30"}, Color{"201240"}, Color{"160b2b"},
            Color{"0c0716"}, Color{"0e081a"}}));
    architectural_edge(PackedVector2Array({point(0, 147), point(532, 79), point(818, 123)}), Color{"cd50e8"});
    architectural_edge(PackedVector2Array({point(1018, 246), point(1428, 107), point(1672, 196)}), Color{"8b60df"});
    architectural_edge(PackedVector2Array({point(0, 785), point(244, 726), point(718, 895)}), Color{"b544d3"});
    architectural_edge(PackedVector2Array({point(1012, 826), point(1236, 776), point(1672, 844)}), Color{"55bbd6"});
}

void GrideliumApp::draw_neon_pedestal(const Rect2& bounds, float scale, Color tint) {
    const auto pt = [&](float x, float y) { return bounds.position + bounds.size * Vector2(x, y); };
    const Vector2 a = pt(0.17f, 0.42f), b = pt(0.78f, 0.32f), c = pt(0.97f, 0.57f), d = pt(0.31f, 0.72f);
    const Vector2 drop(0, 22 * scale);
    draw_colored_polygon(PackedVector2Array({a, d, d + drop, a + drop}), Color{"1b0d32"});
    draw_colored_polygon(PackedVector2Array({d, c, c + drop, d + drop}), Color{"281143"});
    draw_polygon(PackedVector2Array({a, b, c, d}),
        PackedColorArray({Color{"38215f"}, Color{"1c1034"}, Color{"302052"}, Color{"502463"}}));
    const auto center = pt(0.51f, 0.48f);
    for (const float radius : {68.0f, 50.0f, 31.0f}) {
        const auto edge = [&](int step) {
            const auto angle = step * (6.2831853f / 36);
            return center + Vector2(std::cos(angle), std::sin(angle) * 0.31f) * radius * scale;
        };
        const Color dim(tint.r, tint.g, tint.b, 0);
        const Color glow(tint.r, tint.g, tint.b, 0.17f);
        for (int i = 0; i < 36; ++i) {
            draw_polygon(PackedVector2Array({center, edge(i), edge(i + 1)}), PackedColorArray({glow, dim, dim}));
        }
    }
    const PackedVector2Array rim({a, d, c});
    draw_polyline(rim, Color(tint.r, tint.g, tint.b, 0.31f), 7 * scale, true);
    draw_polyline(rim, tint, 2 * scale, true);
}

void GrideliumApp::draw_neon_form(const char* heading) {
    const auto bounds = form_frame->get_rect();
    const auto width = get_size().x;
    const float top = std::max(12.0f, bounds.position.y - 65.0f);
    const auto font = ui_theme->get_default_font();
    if (screen == Screen::Pause) {
        const auto p = classic_paper_layout();
        draw_neon_illustration(p.rect(32, 1, 1693, 1128), 0.43f);
        draw_rect(Rect2({}, get_size()), Color(0.027f, 0.010f, 0.052f, 0.55f));
        draw_neon_panel(bounds.grow(19), Color{"211137"}, Color{"c877ed"}, 28);
    } else if (screen == Screen::Settings) {
        draw_neon_panel(bounds.grow(16), Color{"191327"}, Color{"765e83"}, 14);
        draw_rect(Rect2(bounds.position + Vector2(-12, 47), Vector2(bounds.size.x + 24, 1)), Color{"473651"});
    } else {
        const auto right = width - bounds.get_end().x - 26;
        if (right > 182) {
            if (screen == Screen::Setup || screen == Screen::Chapters) {
                draw_neon_illustration(Rect2(bounds.get_end().x - right * 0.28f, get_size().y * 0.08f,
                    right * 1.35f, get_size().y * 0.86f), 1.0f);
            }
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
    texture = svg_texture(body, 114, 114, 4.0f);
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
    for (auto*& previous : classic_map->previews) {
        if (previous) {
            previous->set_update_mode(SubViewport::UPDATE_DISABLED);
            previous->queue_free();
            previous = nullptr;
        }
    }
    preview = make_neon_preview(mission);
    size_neon_preview(*preview, map_exhibit_size * classic_paper_layout().scale);
}

SubViewport* GrideliumApp::make_neon_preview(int mission) {
    auto* preview = memnew(SubViewport);
    preview->set_use_own_world_3d(true);
    preview->set_transparent_background(true);
    preview->set_disable_input(true);
    preview->set_msaa_3d(static_cast<Viewport::MSAA>(player_preferences_data.controls.spatial_quality));
    form_frame->add_child(preview);
    auto* stage = memnew(Node3D);
    preview->add_child(stage);
    const auto& controls = player_preferences_data.controls;
    build_neon_preview(*stage, mission, !controls.reduced_effects && controls.glow > 0);
    auto* camera = memnew(Camera3D);
    preview->add_child(camera);
    camera->set_orthogonal(mission == 14 || mission == 7 ? 2.87f : 2.43f, 0.05f, 30);
    camera->set_position({3.95f, 1.72f, 6.2f});
    camera->look_at({0, 0.20f, 0});
    camera->make_current();
    preview->set_update_mode(SubViewport::UPDATE_ONCE);
    return preview;
}

void GrideliumApp::animate_neon_preview(std::int64_t now) {
    const auto& controls = player_preferences_data.controls;
    if (now < next_neon_preview_ms || controls.reduced_effects || controls.glow == 0 || !get_window()->has_focus()) {
        return;
    }
    SubViewport* viewport = nullptr;
    if (classic_map) {
        auto& map = *classic_map;
        viewport = map.previews[map.tiles[map.selected].mission->number];
    } else if (classic_preparation) {
        viewport = classic_preparation->neon_preview;
    }
    if (viewport) {
        if (auto* camera = viewport->get_camera_3d()) {
            const float angle = std::sin(static_cast<float>(now % 12000) * 0.000523599f) * 0.024f;
            camera->set_position(Vector3(3.95f, 1.72f, 6.2f).rotated(Vector3(0, 1, 0), angle));
            camera->look_at({0, 0.20f, 0});
        }
        viewport->set_update_mode(SubViewport::UPDATE_ONCE);
        if (classic_map) {
            queue_redraw();
        }
        next_neon_preview_ms = now + 42;
    }
}

void GrideliumApp::layout_neon_map() {
    auto& view = *classic_map;
    const auto p = classic_paper_layout();
    form_frame->set_size(get_size());
    place_classic_paper_control(view.home, p.rect(30, 20, 76, 52));
    place_classic_paper_control(view.back, p.rect(117, 20, 76, 52));
    const bool active = view.tiles[view.selected].active;
    place_classic_paper_control(view.launch, p.rect(1123, 679, 505, 79));
    view.launch->set_theme_type_variation("NeonMission");
    place_classic_paper_control(view.setup, p.rect(1123, 768, 505, 61));
    place_classic_paper_control(view.ranking, p.rect(1190, active ? 844 : 783, 369, 63));
    place_classic_paper_control(view.requirement, p.rect(1147, 681, 447, 173));
    place_classic_paper_control(status, p.rect(1153, 874, 442, 35));
    place_classic_paper_control(generation_cancel_button, p.rect(1147, 900, 440, 39));
    for (auto* item : {view.launch, view.setup, view.ranking, generation_cancel_button}) {
        item->add_theme_font_size_override("font_size", p.font(item == view.launch ? 34 : 26));
        if (neon_display.is_valid()) {
            item->add_theme_font_override("font", neon_display);
        }
    }
    for (auto* item : {view.requirement, status}) {
        item->add_theme_font_override("font", ui_theme->get_default_font());
        item->add_theme_font_size_override("font_size", p.font(24));
        item->add_theme_color_override("font_color", white);
    }
    for (const auto& tile : view.tiles) {
        const auto point = route_nodes.at(tile.mission->number - 1);
        const bool lower = tile.mission->number >= 18;
        const float w = lower ? 146 : 131;
        const float h = lower ? 54 : 49;
        place_classic_paper_control(tile.button, p.rect(point.x - w / 2, point.y - h / 2, w, h));
        if (auto* preview = view.previews[tile.mission->number]) {
            size_neon_preview(*preview, map_exhibit_size * p.scale);
        }
    }
    queue_redraw();
}

void GrideliumApp::draw_neon_map() {
    const auto p = classic_paper_layout();
    auto& view = *classic_map;
    const auto point = [&](Vector2 xy) { return p.rect(xy.x, xy.y, 0, 0).position; };
    draw_rect(Rect2({}, get_size()), Color{"0c051b"});
    if (neon_map_terraces.is_null()) {
        neon_map_terraces = ResourceLoader::get_singleton()->load("res://art/neon/route_terraces.webp", "Texture2D");
    }
    if (neon_map_terraces.is_valid()) {
        draw_texture_rect(neon_map_terraces, p.rect(0, 0, 1672, 941), false);
    }
    const auto magenta = route_magenta;
    const Color live{"43defb"};
    const bool halo = !player_preferences_data.controls.reduced_effects &&
        player_preferences_data.controls.glow > 0;
    const auto light = [&](const PackedVector2Array& path, Color tint, float strength, float width) {
        if (halo) {
            for (int pass = 8; pass > 0; --pass) {
                const float radius = 3.3f * pass;
                const float alpha = strength * std::lerp(0.17f, 0.023f, pass / 8.0f);
                const Color falloff(tint.r, tint.g, tint.b, alpha);
                const float stroke = (width + radius) * p.scale;
                draw_polyline(path, falloff, stroke, true);
                if (path[0] != path[path.size() - 1]) {
                    draw_circle(path[0], stroke * 0.5f, falloff, true, -1, true);
                    draw_circle(path[path.size() - 1], stroke * 0.5f, falloff, true, -1, true);
                }
            }
        }
        draw_polyline(path, Color(tint.r, tint.g, tint.b, strength), width * p.scale, true);
        auto core = tint.lerp(white, 0.84f);
        core.a = strength;
        draw_polyline(path, core, width * 0.42f * p.scale, true);
    };
    const auto shade = [&](Vector2 a, Vector2 b, Vector2 c, Vector2 d, Color bright, Color dark) {
        draw_polygon(PackedVector2Array({a, b, c, d}), PackedColorArray({bright, bright, dark, dark}));
    };
    const auto feather_edge = [&](Vector2 a, Vector2 b, Vector2 outside, Color start, Color end) {
        auto clear_start = start, clear_end = end;
        clear_start.a = clear_end.a = 0;
        draw_polygon(PackedVector2Array({a, b, b + outside, a + outside}),
            PackedColorArray({start, end, clear_end, clear_start}));
    };
    const Color header{"110421"};
    shade(point({0, 0}), point({1672, 0}), point({1672, 89}), point({0, 89}),
        Color(header.r, header.g, header.b, 0.89f), Color(header.r, header.g, header.b, 0.57f));
    light(PackedVector2Array({point({0, 89}), point({543, 89})}), magenta, 0.83f, 2.2f);
    light(PackedVector2Array({point({1145, 0}), point({1118, 75}), point({1672, 75})}), magenta, 0.83f, 2.2f);
    const auto fallback = ui_theme->get_default_font();
    const auto display = neon_display.is_valid() ? neon_display : fallback;
    const auto say = [&](const String& value, Rect2 box, float size, Color tint = white) {
        classic_fitted_text(value, box, p.font(size), tint, display);
    };
    classic_fitted_text(chapter_name(campaign::Theme::Neon), p.rect(241, 4, 354, 73), p.font(48),
        white, display, HORIZONTAL_ALIGNMENT_LEFT);
    say(text("CLASSIC_MISSIONS_CLEARED") + "  " + String::num_int64(view.completed) + " / " +
        String::num_int64(view.tiles.size()), p.rect(1136, 11, 284, 54), 23);
    light(PackedVector2Array({point({1430, 19}), point({1430, 51})}), magenta, 0.76f, 1.9f);
    say(String::num_int64(view.points) + " / " + String::num_int64(view.maximum), p.rect(1443, 11, 210, 54), 25);

    std::vector<NeonConduit> conduits;
    const auto unlocked = [&](int mission) { return view.tiles[mission - 1].available; };
    const auto any_unlocked = [&](int first, int last) {
        for (int mission = first; mission <= last; ++mission) {
            if (unlocked(mission)) {
                return true;
            }
        }
        return false;
    };
    const auto rail = [&](std::initializer_list<Vector2> nodes, bool powered) {
        const std::vector<Vector2> route(nodes);
        PackedVector2Array curve;
        curve.push_back(point(route.front()));
        for (std::size_t i = 1; i + 1 < route.size(); ++i) {
            const auto corner = route[i];
            const auto before = corner + (route[i - 1] - corner).limit_length(15.0f);
            const auto after = corner + (route[i + 1] - corner).limit_length(15.0f);
            for (int step = 0; step <= 9; ++step) {
                const float t = step / 9.0f;
                curve.push_back(point(before.lerp(corner, t).lerp(corner.lerp(after, t), t)));
            }
        }
        curve.push_back(point(route.back()));
        conduits.push_back({std::move(curve), powered});
    };
    const auto fan = [&](int first, int last, Vector2 junction, float side, bool linked) {
        for (int mission = first; mission <= last; ++mission) {
            const auto port = route_nodes[mission - 1] + Vector2(side * 45, 0);
            const float dy = port.y - junction.y;
            const float delta = std::abs(port.x - junction.x);
            rail({junction, junction - Vector2(side * std::min(21.0f, delta * 0.17f), 0),
                {port.x + side * std::min(36.0f, std::abs(dy) * 0.38f), port.y}, port}, linked && unlocked(mission));
        }
    };

    // Магистрали сходятся на развязках. Каждая ветка читает доступ именно своей миссии.
    rail({{171, 234}, {205, 234}}, unlocked(1));
    fan(2, 4, {205, 234}, -1, unlocked(1));
    fan(2, 4, {486, 236}, 1, any_unlocked(5, 6));
    rail({{486, 236}, {529, 236}}, any_unlocked(2, 6));
    fan(5, 6, {529, 236}, -1, any_unlocked(2, 4));
    fan(5, 6, {680, 241}, 1, any_unlocked(7, 10));
    rail({{680, 241}, {706, 241}}, any_unlocked(5, 10));
    fan(7, 10, {706, 241}, -1, any_unlocked(5, 6));

    fan(7, 10, {991, 247}, 1, any_unlocked(11, 13));
    const bool east = any_unlocked(7, 10) && any_unlocked(11, 13);
    rail({{991, 247}, {1060, 247}, {1060, 372}, {974, 469}}, east);
    rail({{983, 257}, {1050, 257}, {1050, 370}, {964, 469}}, east);
    fan(11, 13, {964, 469}, 1, any_unlocked(7, 10));

    fan(11, 13, {724, 472}, -1, any_unlocked(14, 17));
    rail({{724, 472}, {687, 472}}, any_unlocked(11, 17));
    fan(14, 17, {687, 472}, 1, any_unlocked(11, 13));

    fan(14, 17, {354, 472}, -1, any_unlocked(18, 20));
    const bool west = any_unlocked(14, 17) && any_unlocked(18, 20);
    rail({{354, 472}, {318, 472}, {246, 620}, {323, 715}}, west);
    rail({{354, 483}, {324, 483}, {260, 620}, {333, 715}}, west);
    fan(18, 20, {323, 715}, -1, any_unlocked(14, 17));

    fan(18, 20, {608, 718}, 1, unlocked(21));
    rail({{608, 718}, {708, 720}}, unlocked(21));
    std::uint32_t route_state = halo;
    for (const auto& tile : view.tiles) {
        route_state = (route_state << 1) | tile.available;
    }
    const Rect2 route_layout = p.rect(0, 0, 1672, 941);
    if (view.neon_routes.is_null() || view.neon_route_layout != route_layout || view.neon_route_state != route_state) {
        view.neon_routes = render_neon_routes(conduits, p.scale, halo, view.neon_route_origin);
        view.neon_route_layout = route_layout;
        view.neon_route_state = route_state;
    }
    if (view.neon_routes.is_valid()) {
        draw_texture(view.neon_routes, view.neon_route_origin);
    }

    if (halo && get_window()->has_focus()) {
        const auto phase = static_cast<float>(now_ms() % 5400) / 5400;
        for (std::size_t i = 0; i < conduits.size(); ++i) {
            const auto& line = conduits[i];
            if (!line.powered || line.path.size() < 26 || i % 4 != 0) {
                continue;
            }
            const float t = std::fmod(phase + 0.19f * i, 1.0f);
            const float sample = t * (line.path.size() - 1);
            const int segment = std::min(static_cast<int>(line.path.size()) - 2, static_cast<int>(sample));
            const auto position = line.path[segment].lerp(line.path[segment + 1], sample - segment);
            const float fade = std::sin(t * 3.1415927f);
            draw_circle(position, 7.5f * p.scale * fade, Color(1, 0.73f, 0.97f, 0.28f * fade), true, -1, true);
            draw_circle(position, 2.15f * p.scale, Color(1, 0.96f, 1, 0.95f * fade), true, -1, true);
        }
    }
    if (neon_spill.is_null()) {
        neon_spill = svg_texture("<defs><radialGradient id='falloff'><stop stop-color='white' stop-opacity='.86'/>"
            "<stop offset='.42' stop-color='white' stop-opacity='.46'/><stop offset='1' stop-color='white' "
            "stop-opacity='0'/></radialGradient></defs><rect width='192' height='100' fill='url(#falloff)'/>", 192, 100);
    }
    for (std::size_t index = 0; index < view.tiles.size(); ++index) {
        const auto& tile = view.tiles[index];
        const bool picked = index == view.selected;
        const auto edge = picked ? live : !tile.available ? Color{"806093"} :
            tile.best ? Color{"7af3bc"} : magenta;
        auto bounds = tile.button->get_rect();
        bounds.position.y += tile.pressed * 4 * p.scale;
        const auto a = bounds.position;
        const auto b = bounds.get_end();
        const Vector2 drop(0, (index >= 17 ? 26 : 22) * p.scale);
        const auto skew = Vector2(bounds.size.y * 0.49f, 0);
        const Vector2 tl = a + skew, tr(b.x, a.y), br = b - skew, bl(a.x, b.y);
        if (halo && tile.available && neon_spill.is_valid()) {
            const Vector2 size = bounds.size * Vector2(1.14f, 2.1f);
            const Vector2 position = bounds.get_center() + Vector2(-6, 37) * p.scale - size * 0.5f;
            draw_texture_rect(neon_spill, Rect2(position, size), false,
                Color(edge.r, edge.g, edge.b, picked ? 0.63f : 0.39f));
        }
        shade(bl + drop, br + drop, br + drop + Vector2(0, 7) * p.scale, bl + drop + Vector2(0, 7) * p.scale,
            Color(0.039f, 0.011f, 0.070f, 0.72f), Color(0.029f, 0.008f, 0.055f, 0));
        const Color front{"190626"}, flank{"100419"};
        const auto front_top = edge.darkened(0.69f), flank_top = edge.darkened(0.85f);
        shade(bl, br, br + drop, bl + drop, front_top, front);
        shade(tr, br, br + drop, tr + drop, flank_top, flank);
        feather_edge(bl, bl + drop, {-1, 0}, front_top, front);
        feather_edge(bl + drop, br + drop, {0, 1}, front, front);
        feather_edge(tr, tr + drop, {1, 0}, flank_top, flank);
        feather_edge(tr + drop, br + drop, Vector2(bounds.size.y, skew.x).normalized(), flank, flank);
        const Color top = picked ? Color{"123955"} : tile.available ? Color{"420d4e"} : Color{"291735"};
        const Color bottom = picked ? Color{"061728"} : Color{"17051f"};
        shade(tl, tr, br, bl, top.lightened(tile.hover * 0.12f), bottom);
        light(PackedVector2Array({tl, tr, br, bl, tl}), edge,
            picked || tile.button->has_focus(true) ? 1.0f : tile.available ? 0.86f + 0.14f * tile.hover : 0.39f,
            picked ? 4.7f : 3.8f);
        const auto tint = tile.available ? white : Color{"b9a9ce"};
        number_glyphs.draw(*this, campaign::Theme::Neon, tile.mission->number, bounds,
            tint, NumberGlyphs::Role::Station, 2);
        const auto badge = tr + Vector2(-15, 11) * p.scale;
        if (tile.active) {
            draw_circle(badge, 3.7f * p.scale, live, false, 1.8f * p.scale, true);
        } else if (!tile.available) {
            const Rect2 lock(badge - Vector2(4, 1) * p.scale, Vector2(8, 6) * p.scale);
            draw_rect(lock, tint, false, std::max(1.0f, p.scale));
            draw_arc(badge - Vector2(0, 1) * p.scale, 2.7f * p.scale, 3.14f, 6.28f, 12, tint, 1.2f * p.scale, true);
        } else if (tile.best || tile.archived_points) {
            const int score = tile.best ? *tile.best : *tile.archived_points;
            const auto& medal = neon_medal(campaign::medal_for_points(score));
            if (medal.is_valid()) {
                draw_texture_rect(medal, Rect2(badge - Vector2(9, 8) * p.scale, Vector2(18, 18) * p.scale), false);
            }
        }
    }

    if (view.launch->is_visible()) {
        const auto rim = chamfer(view.launch->get_rect().grow(-2 * p.scale), 19 * p.scale);
        auto outline = rim;
        outline.push_back(outline[0]);
        light(outline, magenta, 0.89f, 3.3f);
    }
    const auto& tile = view.tiles[view.selected];
    if (auto* preview = view.previews[tile.mission->number]) {
        draw_neon_art(*this, preview->get_texture(), p.rect(1087, 68, map_exhibit_size.x, map_exhibit_size.y), 1.0f);
    }
    number_glyphs.draw(*this, campaign::Theme::Neon, tile.mission->number, p.rect(1139, 486, 133, 99),
        white, NumberGlyphs::Role::Display, 2);
    light(PackedVector2Array({point({1283, 504}), point({1283, 578})}), magenta, 0.90f, 2.4f);
    const auto name = neon_mission_name(tile.mission->number).substr(4);
    classic_fitted_text(name, p.rect(1310, 475, 327, 77), p.font(48), white, display, HORIZONTAL_ALIGNMENT_LEFT);
    classic_fitted_text(puzzle_type_name(campaign::puzzle_type(tile.mission->rules)) + String::utf8(" · 9×9"),
        p.rect(1311, 546, 338, 47), p.font(28), Color{"ebd7f5"}, fallback, HORIZONTAL_ALIGNMENT_LEFT);
    const auto* status_key = !tile.available ? "MISSION_LOCKED" : tile.active ? "MISSION_IN_PROGRESS" :
        tile.best ? "CLASSIC_MISSION_COMPLETED" : "MISSION_AVAILABLE";
    const Color state = tile.available ? live : Color{"ae81c9"};
    const auto tag = p.rect(1261, 608, 223, 49);
    draw_neon_panel(tag, Color{"100b26"}, state, 16 * p.scale);
    say(text(status_key), tag.grow(-6 * p.scale), 24, tile.available ? Color{"a3f5ff"} : white);
    if (tile.best || tile.archived_points) {
        const int score = tile.best ? *tile.best : *tile.archived_points;
        const auto* key = tile.best ? "MISSION_BEST" : "BUREAU_ARCHIVED_BEST";
        say(text(key).replace("{points}", String::num_int64(score)),
            p.rect(1144, tile.active ? 900 : 862, 455, 38), 24);
    }
}

void GrideliumApp::layout_neon_preparation() {
    const auto p = classic_paper_layout();
    auto& v = *classic_preparation;
    if (!v.neon_preview) {
        v.neon_preview = make_neon_preview(v.mission->number);
    }
    size_neon_preview(*v.neon_preview, preparation_exhibit_size * p.scale);
    form_frame->set_size(get_size());
    const auto put = [&](Control* node, float x, float y, float w, float h) {
        place_classic_paper_control(node, p.rect(x, y, w, h));
    };
    put(v.home, 30, 20, 76, 52);
    put(v.back, 117, 20, 76, 52);
    for (std::size_t i = 0; i < v.cards.size(); ++i) {
        put(v.cards[i].button, 806 + i * 197, 385, 181, 86);
    }
    if (v.resume) {
        put(v.resume, 806, 669, 376, 79);
        v.resume->set_theme_type_variation("NeonMission");
        v.resume->add_theme_font_size_override("font_size", p.font(29));
    }
    put(v.start, v.resume ? 1199 : 806, 669, v.resume ? 383 : 776, 79);
    if (!v.resume) {
        v.start->set_theme_type_variation("NeonMission");
    }
    put(v.records, 937, 777, 514, 54);
    put(generation_cancel_button, 1241, 856, 340, 45);
    put(status, 806, 856, 420, 48);
    status->add_theme_font_override("font", ui_theme->get_default_font());
    status->add_theme_font_size_override("font_size", p.font(24));
    for (auto* item : {v.start, v.records, generation_cancel_button}) {
        item->add_theme_font_size_override("font_size", p.font(item == v.start && !v.resume ? 34 : 26));
        if (neon_display.is_valid()) {
            item->add_theme_font_override("font", neon_display);
        }
    }
    if (v.resume && neon_display.is_valid()) {
        v.resume->add_theme_font_override("font", neon_display);
    }
    queue_redraw();
}

void GrideliumApp::draw_neon_preparation() {
    draw_neon_background();
    const auto p = classic_paper_layout();
    const auto& v = *classic_preparation;
    const auto font = ui_theme->get_default_font();
    const auto headline = neon_display.is_valid() ? neon_display : font;
    const auto line = [&](float x, float y, float width, Color tint) {
        const auto box = p.rect(x, y, width, 0);
        draw_line(box.position, box.get_end(), tint, std::max(1.0f, p.scale * 1.7f), true);
    };
    const auto say = [&](const String& value, Rect2 box, float size, Color tint = white) {
        classic_fitted_text(value, box, p.font(size), tint, font);
    };
    classic_fitted_text(chapter_name(campaign::Theme::Neon), p.rect(236, 11, 270, 64), p.font(44),
        white, headline, HORIZONTAL_ALIGNMENT_LEFT);
    line(0, 84, 1672, Color{"ba36cf"});
    const auto exhibit = p.rect(-17, 109, preparation_exhibit_size.x, preparation_exhibit_size.y);
    if (v.neon_preview) {
        draw_neon_art(*this, v.neon_preview->get_texture(), exhibit, 1.0f);
    }

    const Color magenta{"de55ea"};
    number_glyphs.draw(*this, campaign::Theme::Neon, v.mission->number, p.rect(800, 149, 166, 118),
        white, NumberGlyphs::Role::Display, 2);
    draw_rect(p.rect(975, 159, 2.6f, 89), magenta);
    classic_fitted_text(neon_mission_name(v.mission->number).substr(4), p.rect(1010, 137, 577, 77),
        p.font(54), white, headline, HORIZONTAL_ALIGNMENT_LEFT);
    classic_fitted_text(puzzle_type_name(campaign::puzzle_type(v.mission->rules)) + String::utf8(" · 9×9"),
        p.rect(1011, 219, 576, 44), p.font(29), Color{"e0d0ee"}, font, HORIZONTAL_ALIGNMENT_LEFT);
    line(806, 307, 776, magenta);
    classic_fitted_text(text("MISSION_PRESET"), p.rect(806, 324, 776, 46), p.font(29),
        white, headline, HORIZONTAL_ALIGNMENT_LEFT);

    if (v.best) {
        say(text("MISSION_BEST").replace("{points}", String::num_int64(v.best->points)), p.rect(114, 732, 581, 40), 26);
    }
    if (v.archived_points) {
        say(text("BUREAU_ARCHIVED_BEST").replace("{points}", String::num_int64(*v.archived_points)),
            p.rect(114, 775, 581, 36), 23, Color{"d3b8e2"});
    }
    if (v.saved_preset) {
        say(text("MISSION_SAVED_PRESET").replace("{preset}", campaign_preset_name(*v.saved_preset)),
            p.rect(114, 832, 581, 35), 23);
        say(puzzle_type_name(v.saved_type) + String::utf8(" · ") + v.saved_time,
            p.rect(114, 875, 581, 33), 22, Color{"d3b8e2"});
    }
    for (std::size_t i = 0; i < v.cards.size(); ++i) {
        const auto& card = v.cards[i];
        const auto choice = campaign::presets[i];
        const bool chosen = choice == selected_campaign_preset;
        const auto rect = card.button->get_rect().grow(-card.press * 3 * p.scale);
        const Color border = chosen || card.button->has_focus(true) ? cyan : Color{"9254be"}.lightened(card.hover * 0.23f);
        draw_neon_panel(rect, chosen ? Color{"0d2039"} : Color{"1c0b31"}, border, 15 * p.scale);
        say(campaign_preset_name(choice), Rect2(rect.position + Vector2(7, 5) * p.scale,
            Vector2(rect.size.x - 14 * p.scale, 35 * p.scale)), 23, chosen ? Color{"b4faff"} : white);
        number_glyphs.draw(*this, campaign::Theme::Neon, campaign::preset_maximum(choice),
            Rect2(rect.position + Vector2(7, 37) * p.scale, Vector2(rect.size.x - 14 * p.scale, 36 * p.scale)),
            chosen ? cyan : Color{"d8bce8"}, NumberGlyphs::Role::Key);
    }
    line(806, 492, 776, magenta);
    const auto setup = campaign::setup(*v.mission, selected_campaign_preset);
    const auto limit = [](int count) { return count < 0 ? String::utf8("∞") : String::num_int64(count); };
    const auto strip = p.rect(810, 517, 772, 44);
    say(campaign_puzzle_description(setup.difficulty) + String::utf8("    ·    ") +
        text("ASSISTANCE") + "  " + assistance_name(setup.assistance), strip, 24, Color{"e1ccef"});
    const auto checks = text("RECORD_CHECKS") + "  " + limit(setup.assist.checks);
    const auto reveals = text("RECORD_REVEALS") + "  " + limit(setup.assist.reveals);
    draw_neon_tool(TargetKind::Check, p.rect(887, 572, 245, 49), checks, p.scale * 1.25f, true);
    draw_rect(p.rect(1189, 580, 2, 31), magenta);
    draw_neon_tool(TargetKind::Reveal, p.rect(1230, 572, 273, 49), reveals, p.scale * 1.25f, true);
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
    constexpr std::array tiers{"JOURNAL_BRONZE", "JOURNAL_SILVER", "JOURNAL_GOLD", "JOURNAL_PLATINUM"};
    const std::array radiance{Color{"f4a884"}, Color{"c6ceff"}, Color{"ffd375"}, Color{"9fdaff"}};
    const auto tier = static_cast<std::size_t>(medal);
    const float progress = v.started_ms ? std::clamp((now_ms() - v.started_ms) / 620.0f, 0.0f, 1.0f) : 1.0f;
    const auto badge = p.rect(133, 173, 426, 426);
    draw_neon_pedestal(p.rect(79, 426, 526, 264), p.scale, radiance[tier]);
    say(text(tiers[tier]), p.rect(114, 686, 458, 49), 34, radiance[tier]);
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
