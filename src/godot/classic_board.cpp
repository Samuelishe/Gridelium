#include "app.hpp"

#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/style_box_texture.hpp>
#include <godot_cpp/classes/system_font.hpp>
#include <godot_cpp/classes/v_box_container.hpp>

#include <algorithm>
#include <cmath>

using namespace godot;

namespace gridelium::presentation {
namespace {

constexpr Vector2 design_size(1672, 941);
const Color ivory = Color::hex(0xf8e2b7ff);
const Color gold = Color::hex(0xe1ad67ff);
const Color dark_ink = Color::hex(0x351d11ff);

Rect2 contain(const Rect2& box, const Ref<Texture2D>& texture) {
    if (texture.is_null()) return box;
    const auto native = texture->get_size();
    const auto extent = native * std::min(box.size.x / native.x, box.size.y / native.y);
    return Rect2(box.get_center() - extent * 0.5f, extent);
}

int font_size(float size, float scale) {
    return std::max(10, static_cast<int>(std::lround(size * scale)));
}

String number(int value) {
    return String::num_int64(value);
}

int available_uses(int limit, int spent) {
    return limit < 0 ? -1 : std::max(0, limit - spent);
}

Ref<Font> serif(bool bold = false, bool italic = false, bool lining = false) {
    Ref<SystemFont> font;
    font.instantiate();
    font->set_font_names(lining ? PackedStringArray({"Times New Roman", "Georgia"}) :
                                 PackedStringArray({"Georgia", "Times New Roman"}));
    font->set_font_weight(bold ? 700 : 400);
    font->set_font_italic(italic);
    return font;
}

Ref<StyleBoxTexture> pause_button_style(const char* name) {
    Ref<StyleBoxTexture> style;
    style.instantiate();
    style->set_texture(ResourceLoader::get_singleton()->load(String("res://art/") + name, "Texture2D"));
    style->set_texture_margin(SIDE_LEFT, 18);
    style->set_texture_margin(SIDE_RIGHT, 18);
    return style;
}

} // namespace

bool GrideliumApp::uses_classic_presentation() const {
    if (!session || playing_mission_id.empty() || board_format() != Format::Classic) return false;
    const auto* chapter = campaign::chapter_for(playing_mission_id);
    return chapter && chapter->id == "classic";
}

Rect2 GrideliumApp::ClassicLayout::box(float x, float y, float width, float height) const {
    return Rect2(origin + Vector2(x, y) * scale, Vector2(width, height) * scale);
}

GrideliumApp::ClassicLayout GrideliumApp::classic_layout() const {
    const auto extent = get_size();
    const float scale = std::max(0.01f, std::min(extent.x / design_size.x, extent.y / design_size.y));
    const float compact = std::clamp((730.0f - extent.y) / 190.0f, 0.0f, 1.0f);
    const auto origin = (extent - design_size * scale) * 0.5f;
    const float board_side = 9 * std::max(1.0f, std::floor((657 + 45 * compact) * scale / 9));
    const float left = std::round(extent.x * 0.5f - board_side * 0.5f);
    const float top = std::round(origin.y + (100 - 28 * compact) * scale);
    const Rect2 board(left, top, board_side, board_side);
    const float tray_width = board_side + (148 - 42 * compact) * scale;
    const Rect2 tray(extent.x * 0.5f - tray_width * 0.5f, board.get_end().y + 32 * scale,
                     tray_width, (112 - 9 * compact) * scale);
    return {origin, scale, compact, board, tray};
}

Rect2 GrideliumApp::classic_target_rect(const ClassicLayout& layout, TargetKind kind, int digit) const {
    if (kind == TargetKind::Digit && digit >= 1 && digit <= 9) {
        const auto& tray = layout.tray;
        const float stride = (tray.size.x - 44 * layout.scale) / 9;
        const float size = std::min(stride - 9 * layout.scale, tray.size.y - 30 * layout.scale);
        return Rect2(tray.position + Vector2(22 * layout.scale + (digit - 0.5f) * stride - size * 0.5f,
                                             (tray.size.y - size) * 0.5f), Vector2(size, size));
    }
    switch (kind) {
    case TargetKind::Back: return layout.box(175 - layout.compactness * 17, 78, 62, 62);
    case TargetKind::Pause: return layout.box(1451, 78, 74, 74);
    case TargetKind::Pencil: return layout.box(1240, 216, 288, 86);
    case TargetKind::Erase: return layout.box(1282, 319, 218, 92);
    case TargetKind::Check: return layout.box(1273, 424, 250, 113);
    case TargetKind::Reveal: return layout.box(1273, 550, 250, 106);
    case TargetKind::Undo: return layout.box(1291, 699, 83, 67);
    case TargetKind::Redo: return layout.box(1418, 699, 83, 67);
    default: return {};
    }
}

const Ref<Texture2D>& GrideliumApp::classic_texture(ClassicArt asset) const {
    return classic_art[static_cast<std::size_t>(asset)];
}

void GrideliumApp::load_classic_art() {
    if (classic_font.is_valid()) return;
    constexpr std::array files{"desk.png", "frame.png", "ceramic.png", "tray.png", "keycap.png",
        "pencil.png", "eraser.png", "check.png", "reveal.png", "watch.png", "medallion.svg", "back.svg",
        "pause.svg", "undo.svg", "redo.svg"};
    static_assert(files.size() == static_cast<std::size_t>(ClassicArt::Count));
    for (std::size_t i = 0; i < files.size(); ++i) {
        classic_art[i] = ResourceLoader::get_singleton()->load(String("res://art/classic/") + files[i], "Texture2D");
    }
    classic_font = serif();
    classic_bold = serif(true);
    classic_italic = serif(false, true);
    classic_numerals = serif(true, false, true);
    classic_regular_numerals = serif(false, false, true);
}

void GrideliumApp::draw_classic_desk() {
    const auto& desk = classic_texture(ClassicArt::Desk);
    if (desk.is_null()) return;
    const auto extent = get_size();
    const auto native = desk->get_size();
    const auto cover = native * std::max(extent.x / native.x, extent.y / native.y);
    draw_texture_rect(desk, Rect2((extent - cover) * 0.5f, cover), false);
}

void GrideliumApp::draw_classic_tile(const Rect2& bounds, float tint, Color highlight) {
    auto& canvas = *board_canvas;
    canvas.draw_rect(bounds, Color{"ae8963"});
    const auto& tile = classic_texture(ClassicArt::Ceramic);
    if (tile.is_valid()) {
        canvas.draw_texture_rect_region(tile, bounds, Rect2(Vector2(), tile->get_size()).grow(-3), Color(tint, tint, tint));
    } else {
        canvas.draw_rect(bounds.grow(-1), Color{"e9d4b1"});
    }
    if (highlight.a > 0) canvas.draw_rect(bounds.grow(-1), highlight);
}

void GrideliumApp::draw_classic_dividers(float side, float step) {
    auto& canvas = *board_canvas;
    const float width = std::max(3.0f, step * 0.079f);
    for (const float line : {3 * step, 6 * step}) {
        const auto brass_strip = [&](bool horizontal) {
            const auto strip = [&, horizontal](float offset, float thick, Color color) {
                const auto pos = line - width * 0.5f + offset;
                canvas.draw_rect(horizontal ? Rect2(0, pos, side, thick) : Rect2(pos, 0, thick, side), color);
            };
            strip(0, width + 0.8f, Color{"5b341b"});
            strip(width * 0.10f, width * 0.71f, Color{"ae753d"});
            strip(width * 0.14f, width * 0.27f, Color{"f4c985"});
        };
        brass_strip(true);
        brass_strip(false);
    }
}

void GrideliumApp::draw_classic_target(const ClassicLayout& layout, TargetKind kind, const char* label_key,
                                       int digit, int uses_left) {
    const auto bounds = classic_target_rect(layout, kind, digit);
    const float s = layout.scale;
    const bool enabled = target_enabled(kind);
    const bool hovered = enabled && bounds.has_point(pointer);
    const bool pressed = hovered && press && press->gesture == Gesture::Click && press->target.kind == kind &&
        press->target.digit == digit;
    const bool active = (kind == TargetKind::Pencil && pencil) ||
        (kind == TargetKind::Erase && eraser_active) ||
        (kind == TargetKind::Digit && selection_active && session->state().cells[selected].value == digit);
    const auto shade = !enabled ? Color(0.62f, 0.53f, 0.45f, 0.57f) : pressed ? Color{"c39468"} :
        (hovered || active) ? Color{"fff0d2"} : Color{"ffffff"};
    const auto texture = [&](ClassicArt item, Rect2 box, Color tint) {
        const auto& art = classic_texture(item);
        if (pressed) box.position.y += std::max(1.0f, 2.5f * s);
        if (art.is_valid()) draw_texture_rect(art, contain(box, art), false, tint);
    };

    if (kind == TargetKind::Digit) {
        if (active || hovered) {
            fill_panel(bounds.grow(2.2f * s), Color(0.93f, 0.48f, 0.14f, 0.48f), gold, font_size(11, s));
        }
        texture(ClassicArt::Keycap, bounds, active && !pressed ? Color{"ffcf88"} : shade);
        auto number_box = bounds;
        if (pressed) number_box.position.y += 2 * s;
        number_glyphs.draw(*this, campaign::Theme::Classic, digit, number_box, dark_ink, NumberGlyphs::Role::Key);
        return;
    }

    if (kind == TargetKind::Back || kind == TargetKind::Pause) {
        if (hovered) fill_panel(bounds.grow(-1.0f * s), Color(0.78f, 0.41f, 0.12f, 0.24f), Color(0, 0, 0, 0), font_size(37, s));
        texture(ClassicArt::Medallion, bounds, shade);
        texture(kind == TargetKind::Back ? ClassicArt::Back : ClassicArt::Pause, bounds.grow(-bounds.size.x * 0.19f), shade);
        return;
    }

    if (kind == TargetKind::Undo || kind == TargetKind::Redo) {
        if (hovered) draw_circle(bounds.get_center(), 29 * s, Color(0.85f, 0.51f, 0.20f, 0.14f), true, -1, true);
        texture(kind == TargetKind::Undo ? ClassicArt::Undo : ClassicArt::Redo, bounds.grow(-7 * s), shade);
        return;
    }

    const float caption_y = bounds.get_end().y - 29 * s;
    const Rect2 caption(bounds.position.x, caption_y, bounds.size.x, 29 * s);
    const auto label_color = !enabled ? Color{"c0aa8e"} : hovered || active ? Color{"ffe9ad"} : ivory;
    if (kind == TargetKind::Pencil) {
        const Rect2 halo(bounds.position, Vector2(bounds.size.x, 63 * s));
        if (active) {
            fill_panel(halo.grow(3 * s), Color(0.84f, 0.48f, 0.17f, 0.10f), Color(0.68f, 0.38f, 0.16f, 0.25f), font_size(33, s));
            fill_panel(halo, Color(0.82f, 0.47f, 0.15f, 0.13f), gold, font_size(30, s));
        } else if (hovered) {
            fill_panel(halo, Color(0.81f, 0.47f, 0.18f, 0.12f), Color(0.79f, 0.52f, 0.27f, 0.51f), font_size(30, s));
        }
        texture(ClassicArt::Pencil, layout.box(1248, 225, 273, 48), shade);
    } else if (kind == TargetKind::Erase) {
        if (active) {
            const auto halo = layout.box(1298, 322, 187, 63);
            fill_panel(halo, Color(0.82f, 0.47f, 0.15f, 0.13f), gold, font_size(30, s));
        }
        texture(ClassicArt::Eraser, layout.box(1304, 324, 175, 58), shade);
    } else {
        const bool check = kind == TargetKind::Check;
        const auto art_box = check ? layout.box(1283, 426, 175, 80) : layout.box(1283, 555, 174, 70);
        texture(check ? ClassicArt::Check : ClassicArt::Reveal, art_box, shade);
        const auto counter = layout.box(1469, check ? 447 : 565, 54, 54);
        texture(ClassicArt::Medallion, counter, shade);
        centered_on(*this, uses_left < 0 ? String::utf8("∞") : number(uses_left), counter.grow(-3 * s),
                    font_size(29, s), label_color, classic_numerals);
    }
    if (hovered && kind != TargetKind::Pencil) {
        const Vector2 middle = caption.get_center() + Vector2(0, 11 * s);
        draw_line(middle - Vector2(37 * s, 0), middle + Vector2(37 * s, 0), gold, 1, true);
    }
    centered_on(*this, text(label_key), caption, font_size(24, s), label_color, classic_font);
}

void GrideliumApp::draw_classic_board() {
    const auto layout = classic_layout();
    const float s = layout.scale;
    const auto& board = layout.board;
    const auto rim = board.grow(22 * s);
    for (int band = 4; band > 0; --band) {
        auto shadow = rim.grow(band * 2.4f * s);
        shadow.position += Vector2(5, 8) * s;
        fill_panel(shadow, Color(0.04f, 0.018f, 0.009f, 0.10f), Color(0, 0, 0, 0), font_size(8, s));
    }

    const auto& frame = classic_texture(ClassicArt::Frame);
    if (frame.is_valid()) {
        // Фаски занимают один и тот же отступ вокруг рабочей сетки при любом размере окна.
        constexpr std::array<float, 4> src_x{0, 46, 781, 828};
        constexpr std::array<float, 4> src_y{0, 46, 811, 859};
        const std::array dst_x{rim.position.x, board.position.x, board.get_end().x, rim.get_end().x};
        const std::array dst_y{rim.position.y, board.position.y, board.get_end().y, rim.get_end().y};
        for (int y = 0; y < 3; ++y) {
            for (int x = 0; x < 3; ++x) {
                if (x == 1 && y == 1) continue;
                draw_texture_rect_region(frame,
                    Rect2(dst_x[x], dst_y[y], dst_x[x + 1] - dst_x[x], dst_y[y + 1] - dst_y[y]),
                    Rect2(src_x[x], src_y[y], src_x[x + 1] - src_x[x], src_y[y + 1] - src_y[y]));
            }
        }
    } else {
        fill_panel(rim, Color{"684123"}, gold);
    }

    const auto& tray = classic_texture(ClassicArt::Tray);
    if (tray.is_valid()) draw_texture_rect(tray, layout.tray, false);
    for (int i = 1; i <= 9; ++i) draw_classic_target(layout, TargetKind::Digit, nullptr, i);

    draw_classic_target(layout, TargetKind::Back);
    const float title_x = 286 - layout.compactness * 23;
    const auto title_pos = layout.box(title_x, 110, 0, 0).position;
    const auto text_pos = [&](float y) { return layout.box(title_x, y, 0, 0).position; };
    draw_line(layout.box(title_x - 25, 83, 0, 0).position, layout.box(title_x - 25, 182, 0, 0).position,
              Color(0.76f, 0.53f, 0.32f, 0.65f), std::max(1.0f, s), true);
    const auto* mission = campaign::find_mission(playing_mission_id);
    draw_string(classic_bold, title_pos, chapter_name(campaign::Theme::Classic), HORIZONTAL_ALIGNMENT_LEFT, -1,
                font_size(34, s), ivory);
    if (mission) draw_string(classic_regular_numerals, text_pos(147), mission_name(mission->number), HORIZONTAL_ALIGNMENT_LEFT, -1,
                             font_size(26, s), ivory);
    if (playing_preset) {
        const float width = (rim.position.x - title_pos.x) / s - 14;
        classic_fitted_text(campaign_preset_name(*playing_preset), layout.box(title_x, 158, width, 35),
                            font_size(25, s), Color{"ebca9b"}, classic_italic, HORIZONTAL_ALIGNMENT_LEFT);
    }

    const auto& state = session->state();
    const auto& watch = classic_texture(ClassicArt::Watch);
    const auto clock = layout.box(1267, 10, 156, 183);
    if (watch.is_valid()) draw_texture_rect(watch, contain(clock, watch), false);
    const auto elapsed = session->elapsed_ms(now_ms()) / 1000;
    const auto time = String::num_int64(elapsed / 60).pad_zeros(2) + ":" + number(static_cast<int>(elapsed % 60)).pad_zeros(2);
    centered_on(*this, time, layout.box(1291, 84, 108, 60), font_size(time.length() > 5 ? 31 : 37, s), dark_ink, classic_numerals);

    draw_classic_target(layout, TargetKind::Pause);
    draw_classic_target(layout, TargetKind::Pencil, "CLASSIC_NOTES");
    draw_classic_target(layout, TargetKind::Erase, "ERASE");
    draw_classic_target(layout, TargetKind::Check, "CLASSIC_CHECK", 0, available_uses(state.assist.checks, state.checks_used));
    draw_classic_target(layout, TargetKind::Reveal, "CLASSIC_REVEAL", 0, available_uses(state.assist.reveals, state.reveals_used));
    const auto divider = layout.box(1271, 686, 250, 0);
    draw_line(divider.position, divider.get_end(), Color{"aa7646"}, std::max(1.0f, s), true);
    draw_line(layout.box(1396, 709, 0, 0).position, layout.box(1396, 757, 0, 0).position, Color{"87613d"}, 1.0f, true);
    const auto jewel = divider.get_center();
    draw_colored_polygon(PackedVector2Array({jewel + Vector2(0, -4) * s, jewel + Vector2(4, 0) * s,
        jewel + Vector2(0, 4) * s, jewel + Vector2(-4, 0) * s}), gold);
    draw_classic_target(layout, TargetKind::Undo);
    draw_classic_target(layout, TargetKind::Redo);

    const auto now = now_ms();
    if (!refusal_text().is_empty()) {
        const auto notice = layout.box(1254, 779, 286, 78);
        fill_panel(notice, Color{"352116"}, Color{"a07148"});
        draw_refusal(notice.grow(-4 * s), font_size(23, s), ivory);
    } else if (message_key || incorrect_until_ms > now) {
        const auto notice = Rect2(divider.position + Vector2(-40, 93) * s, Vector2(330, 73) * s);
        fill_panel(notice, Color{"352116"}, Color{"a07148"});
        centered_on(*this, text(message_key ? message_key : "INCORRECT"), notice, font_size(16, s), ivory, classic_font);
    }
}

void GrideliumApp::draw_classic_drag() {
    if (!press || press->gesture != Gesture::Drag) {
        return;
    }
    const auto drag = press->target;
    if (uses_neon_board()) {
        const bool note = dragging_note();
        const auto title = drag.digit ? number(drag.digit) : text(drag.kind == TargetKind::Erase ? "ERASE" :
            drag.kind == TargetKind::Check ? "CHECK" : "REVEAL");
        const auto extent = drag.digit ? (note ? Vector2(31, 27) : Vector2(44, 39)) : Vector2(108, 38);
        const Rect2 badge(pointer + Vector2(13, 10), extent);
        classic_drag_layer->draw_style_box(ui_theme->get_stylebox("normal", "NeonPrimary"), badge.grow(4));
        if (drag.digit) {
            number_glyphs.draw(*classic_drag_layer, campaign::Theme::Neon, drag.digit, badge,
                Color{"f8efff"}, note ? NumberGlyphs::Role::Small : NumberGlyphs::Role::Key);
        } else {
            centered_on(*classic_drag_layer, title, badge, 18, Color{"f8efff"});
        }
        return;
    }
    const float step = game_layout().board.size.x / side(Format::Classic);
    const bool note = dragging_note();
    const bool bureau = uses_bureau_board();
    ClassicArt item = ClassicArt::Keycap;
    std::optional<BureauArt> bureau_item;
    Vector2 hotspot(0.5f, 0.5f);
    Vector2 size = note ? Vector2(0.32f, 0.32f) : Vector2(0.78f, 0.78f);
    switch (drag.kind) {
    case TargetKind::Erase:
        item = ClassicArt::Eraser;
        bureau_item = BureauArt::Eraser;
        hotspot = bureau ? Vector2(0.19f, 0.76f) : Vector2(0.20f, 0.5f);
        size = {1.16f, 0.50f};
        break;
    case TargetKind::Check:
        item = ClassicArt::Check;
        bureau_item = BureauArt::Loupe;
        hotspot = bureau ? Vector2(0.32f, 0.50f) : Vector2(0.245f, 0.49f);
        size = {1.32f, 0.67f};
        break;
    case TargetKind::Reveal:
        item = ClassicArt::Reveal;
        bureau_item = BureauArt::Caliper;
        hotspot = bureau ? Vector2(0.09f, 0.90f) : Vector2(0.83f, 0.85f);
        size = {1.37f, 0.59f};
        break;
    default: break;
    }
    const bool drawn_keycap = bureau && drag.digit != 0;
    const auto art = bureau && bureau_item ? bureau_art(*bureau_item) : drawn_keycap ? Ref<Texture2D>{} : classic_texture(item);
    const auto extent = drawn_keycap ? size * step : contain(Rect2(Vector2(), size * step), art).size;
    // Рабочая точка предмета остаётся на указателе, по которому определяется цель на поле.
    const Rect2 ghost(pointer - extent * hotspot, extent);
    if (drawn_keycap) {
        classic_drag_layer->draw_style_box(bureau_control_style(BureauFinish::Nickel), ghost);
    } else if (art.is_valid()) {
        classic_drag_layer->draw_texture_rect(art, ghost, false, Color(1, 1, 1, 0.94f));
    }
    if (drag.digit) {
        number_glyphs.draw(*classic_drag_layer, board_theme, drag.digit, ghost, dark_ink,
            note ? NumberGlyphs::Role::Small : NumberGlyphs::Role::Key);
    }
}

void GrideliumApp::draw_classic_feedback(CellEffect effect, const Rect2& square, float progress) {
    auto& canvas = *board_canvas;
    const float step = square.size.x;
    const float fade = 1.0f - progress;
    if (effect == CellEffect::CheckCorrect || effect == CellEffect::CheckWrong) {
        const bool correct = effect == CellEffect::CheckCorrect;
        auto accent = correct ? Color{"43806a"} : Color{"a44036"};
        accent.a = std::min(1.0f, fade * 2.0f);
        const auto corner = square.position + square.size * 0.79f;
        const float unit = step * (0.11f - 0.015f * fade);
        const float line = std::max(1.3f, step * 0.031f);
        if (correct) {
            canvas.draw_polyline(PackedVector2Array({corner + Vector2(-1, 0) * unit,
                corner + Vector2(-0.28f, 0.63f) * unit, corner + Vector2(0.98f, -0.73f) * unit}), accent, line, true);
        } else {
            canvas.draw_line(corner - Vector2(unit, unit), corner + Vector2(unit, unit), accent, line, true);
            canvas.draw_line(corner + Vector2(-unit, unit), corner + Vector2(unit, -unit), accent, line, true);
        }
    }
    if (effect == CellEffect::Reveal) {
        const auto rim = square.grow(-step * 0.046f);
        canvas.draw_rect(rim, Color(0.94f, 0.65f, 0.20f, fade * 0.32f), false, step * 0.075f);
        canvas.draw_rect(rim, Color(1.0f, 0.88f, 0.44f, fade * 0.89f), false, step * 0.027f);
    }
}

void GrideliumApp::classic_pause_form() {
    column = new_column(370);
    auto* heading = label(column, text("PAUSED"), 49);
    heading->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_CENTER);
    heading->add_theme_font_override("font", classic_bold);
    const auto action = [this](const char* title, Command command, bool primary) {
        auto* item = button(column, title, command, primary);
        item->set_custom_minimum_size({0, 51});
        item->add_theme_font_override("font", classic_font);
        item->add_theme_font_size_override("font_size", 23);
        item->add_theme_stylebox_override("normal", pause_button_style(primary ? "brass.svg" : "wood.svg"));
        item->add_theme_stylebox_override("hover", pause_button_style(primary ? "brass_hover.svg" : "wood_hover.svg"));
        item->add_theme_stylebox_override("pressed", pause_button_style(primary ? "brass_pressed.svg" : "wood_pressed.svg"));
        return item;
    };
    action("RESUME", Command::Resume, true)->grab_focus();
    action("COPY_CODE", Command::CopyCode, false);
    action("LEAVE_ATTEMPT", Command::CampaignMap, false);
}

void GrideliumApp::draw_classic_pause() {
    draw_classic_desk();
    draw_rect(Rect2({}, get_size()), Color(0.06f, 0.028f, 0.013f, 0.58f));
    if (!form_frame) return;
    const auto panel = form_frame->get_rect().grow(27);
    fill_panel(Rect2(panel.position + Vector2(4, 8), panel.size), Color(0.04f, 0.018f, 0.009f, 0.50f), Color(0, 0, 0, 0), 14);
    fill_panel(panel, Color(0.15f, 0.083f, 0.050f, 0.96f), Color{"b1814d"}, 14);
    draw_rect(panel.grow(-5), Color(0.75f, 0.51f, 0.29f, 0.21f), false, 1.0f);
}

} // namespace gridelium::presentation
