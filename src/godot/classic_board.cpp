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
    const bool pressed = hovered && press && !press->dragging && press->target.kind == kind && press->target.digit == digit;
    const bool active = (kind == TargetKind::Pencil && pencil) ||
        (kind == TargetKind::Digit && session->state().cells[selected].value == digit);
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
        centered_on(*this, number(digit), number_box, font_size(48, s), dark_ink, classic_numerals);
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
    if (message_key || incorrect_until_ms > now) {
        const auto notice = Rect2(divider.position + Vector2(-40, 93) * s, Vector2(330, 73) * s);
        fill_panel(notice, Color{"352116"}, Color{"a07148"});
        centered_on(*this, text(message_key ? message_key : "INCORRECT"), notice, font_size(16, s), ivory, classic_font);
    }
}

void GrideliumApp::draw_classic_drag() {
    if (!press || !press->dragging) {
        return;
    }
    const auto drag = press->target;
    const float step = classic_layout().board.size.x / side(Format::Classic);
    ClassicArt item = ClassicArt::Keycap;
    Vector2 hotspot(0.5f, 0.5f);
    Vector2 size(0.78f, 0.78f);
    switch (drag.kind) {
    case TargetKind::Erase:
        item = ClassicArt::Eraser;
        hotspot = {0.20f, 0.5f};
        size = {1.16f, 0.50f};
        break;
    case TargetKind::Check:
        item = ClassicArt::Check;
        hotspot = {0.245f, 0.49f};
        size = {1.32f, 0.67f};
        break;
    case TargetKind::Reveal:
        item = ClassicArt::Reveal;
        hotspot = {0.83f, 0.85f};
        size = {1.37f, 0.59f};
        break;
    default: break;
    }
    const auto& art = classic_texture(item);
    const auto extent = contain(Rect2(Vector2(), size * step), art).size;
    const Rect2 ghost(pointer - extent * hotspot, extent);
    if (art.is_valid()) {
        classic_drag_layer->draw_texture_rect(art, ghost, false, Color(1, 1, 1, 0.94f));
    }
    if (drag.digit) {
        centered_on(*classic_drag_layer, number(drag.digit), ghost, font_size(0.54f, step), dark_ink, classic_numerals);
    }
}

void GrideliumApp::start_classic_feedback(ActionKind action, int cell, Cell before, const ActionResult& result,
                                          std::int64_t now) {
    if (!result.changed || cell < 0 || cell >= cell_count) {
        return;
    }
    auto& visual = classic_feedback[cell];
    visual.reset();
    switch (action) {
    case ActionKind::Enter:
    case ActionKind::Promote:
        visual = ClassicFeedback{ClassicEffect::Place, {}, now, 180};
        break;
    case ActionKind::Erase:
    case ActionKind::RemoveNote:
    case ActionKind::ClearNotes: {
        const auto& after = session->state().cells[cell];
        before.value = before.value != after.value ? before.value : 0;
        before.notes &= ~after.notes;
        if (before.value || before.notes) {
            visual = ClassicFeedback{ClassicEffect::Erase, before, now, 275};
        }
        break;
    }
    case ActionKind::Reveal:
        visual = ClassicFeedback{ClassicEffect::Reveal, {}, now, 320};
        break;
    case ActionKind::Check:
        if (result.feedback == Feedback::CheckCorrect || result.feedback == Feedback::CheckWrong) {
            const auto mark = result.feedback == Feedback::CheckCorrect ? ClassicEffect::CheckCorrect : ClassicEffect::CheckWrong;
            visual = ClassicFeedback{mark, {}, now, 280};
        }
        break;
    default: break;
    }
}

void GrideliumApp::clear_classic_feedback() {
    classic_feedback.fill(std::nullopt);
    if (uses_classic_presentation()) {
        effect_until_ms = 0;
        incorrect_until_ms = 0;
    }
}

void GrideliumApp::draw_classic_feedback(const ClassicFeedback& feedback, const Rect2& square, float progress) {
    auto& canvas = *board_canvas;
    const float step = square.size.x;
    const float fade = 1.0f - progress;
    if (feedback.effect == ClassicEffect::Erase) {
        auto erased = square;
        erased.position += Vector2(0.065f, -0.025f) * (step * progress);
        const Color ink(0.22f, 0.15f, 0.10f, fade * fade * 0.66f);
        if (feedback.erased.value) {
            centered_on(canvas, number(feedback.erased.value), erased, font_size(0.76f, step), ink, classic_numerals);
        } else {
            const Vector2 slot = erased.size / 3.0f;
            for (int digit = 1; digit <= 9; ++digit) {
                if ((feedback.erased.notes & (1u << digit)) == 0) continue;
                const int index = digit - 1;
                const Rect2 note(erased.position + Vector2(index % 3, index / 3) * slot, slot);
                centered_on(canvas, number(digit), note, font_size(0.26f, step), ink, classic_numerals);
            }
        }
        constexpr std::array<Vector2, 5> dust{{{0.40f, 0.53f}, {0.52f, 0.42f}, {0.64f, 0.50f},
                                               {0.58f, 0.59f}, {0.72f, 0.41f}}};
        for (const auto& offset : dust) {
            const auto drift = Vector2(0.14f + offset.x * 0.12f, -0.09f - offset.y * 0.10f) * progress;
            const auto center = square.position + (offset + drift) * step;
            const float radius = step * (0.013f + 0.021f * progress);
            canvas.draw_circle(center, radius * 1.65f, Color(0.67f, 0.48f, 0.28f, fade * 0.13f), true, -1, true);
            canvas.draw_circle(center, radius, Color(0.38f, 0.30f, 0.21f, fade * 0.34f), true, -1, true);
        }
        return;
    }

    if (feedback.effect == ClassicEffect::CheckCorrect || feedback.effect == ClassicEffect::CheckWrong) {
        const bool correct = feedback.effect == ClassicEffect::CheckCorrect;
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
    if (feedback.effect == ClassicEffect::Reveal) {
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
