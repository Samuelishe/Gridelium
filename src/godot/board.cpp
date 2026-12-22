#include "app.hpp"

#include <godot_cpp/classes/audio_stream_player.hpp>
#include <godot_cpp/classes/audio_stream_wav.hpp>
#include <godot_cpp/classes/font.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/input_event_mouse_motion.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/classes/theme_db.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

using namespace godot;

namespace gridelium::presentation {
namespace {

const Color field_a = Color::hex(0xf5f0e2ff);
const Color field_b = Color::hex(0xe8e5d6ff);
const Color cream = Color::hex(0xf4eee0ff);
const Color subtle = Color::hex(0xa6bbb7ff);
const Color mint = Color::hex(0x9bd5b9ff);
const Color copper = Color::hex(0xf0bd86ff);
const Color deep = Color::hex(0x193437ff);
const Color slate = Color::hex(0x416266ff);
const Color errors = Color::hex(0xb3413bff);
const Color focus = Color::hex(0x287963ff);

struct BoardColors {
    Color light;
    Color alternate;
    Color panel;
    Color rim;
    Color match;
    Color selected;
    Color fine;
    Color bold;
};

BoardColors board_colors(campaign::Theme theme) {
    switch (theme) {
    case campaign::Theme::Blueprint:
        return {Color{"e8f1ff"}, Color{"d3e4f9"}, Color{"162c48"}, Color{"7293c4"},
                Color{"b3d1f1"}, Color{"a9c8ed"}, Color{"839ab6"}, Color{"365f93"}};
    case campaign::Theme::Neon:
        return {Color{"fff1fa"}, Color{"f3daee"}, Color{"382039"}, Color{"be6aaf"},
                Color{"f2badf"}, Color{"eaaed4"}, Color{"aa87a4"}, Color{"823572"}};
    case campaign::Theme::Space:
        return {Color{"fff4df"}, Color{"e4e0f6"}, Color{"232047"}, Color{"8b82c3"},
                Color{"f2d1a5"}, Color{"e7c9a5"}, Color{"9b89ad"}, Color{"55447e"}};
    default:
        return {field_a, field_b, Color{"173236"}, Color{"587673"}, Color{"c3dfcb"},
                Color{"bbd9c2"}, Color{"9baaa0"}, Color{"335049"}};
    }
}

String digit_string(int digit) {
    return String::num_int64(digit);
}

String clock_text(std::int64_t milliseconds) {
    const auto seconds = milliseconds / 1000;
    return digit_string(static_cast<int>(seconds / 60)).pad_zeros(2) + ":" +
        digit_string(static_cast<int>(seconds % 60)).pad_zeros(2);
}

int physical_digit(Key code) {
    if (code >= KEY_1 && code <= KEY_9) {
        return static_cast<int>(code - KEY_1 + 1);
    }
    if (code >= KEY_KP_1 && code <= KEY_KP_9) {
        return static_cast<int>(code - KEY_KP_1 + 1);
    }
    return 0;
}

int remaining(int limit, int used) {
    return limit < 0 ? -1 : std::max(0, limit - used);
}

String remaining_text(int limit) {
    return limit < 0 ? String::utf8("∞") : digit_string(limit);
}

int scaled_font(int size, float scale) {
    return std::max(11, static_cast<int>(std::lround(size * scale)));
}

} // namespace

void GrideliumApp::fill_panel(const Rect2& rect, Color background, Color rim, int radius) {
    Ref<StyleBoxFlat> panel;
    panel.instantiate();
    panel->set_bg_color(background);
    panel->set_border_color(rim);
    panel->set_border_width_all(1);
    panel->set_corner_radius_all(radius);
    draw_style_box(panel, rect);
}

void GrideliumApp::draw_text_at(const String& title, Vector2 point, int size, Color color) {
    draw_string(ThemeDB::get_singleton()->get_fallback_font(), point, title, HORIZONTAL_ALIGNMENT_LEFT, -1, size, color);
}

void GrideliumApp::draw_centered(const String& title, const Rect2& rect, int size, Color color) {
    const Ref<Font> font = ThemeDB::get_singleton()->get_fallback_font();
    const Vector2 extents = font->get_string_size(title, HORIZONTAL_ALIGNMENT_LEFT, -1, size);
    const float baseline = (font->get_ascent(size) - font->get_descent(size)) * 0.5f;
    draw_string(font, rect.get_center() + Vector2(-extents.x * 0.5f, baseline), title,
        HORIZONTAL_ALIGNMENT_LEFT, -1, size, color);
}

void GrideliumApp::draw_background() {
    const auto size = get_size();
    for (int band = 0; band < 36; ++band) {
        const float fraction = static_cast<float>(band) / 36.0f;
        draw_rect(Rect2(0, size.y * fraction, size.x, std::ceil(size.y / 36.0f) + 1),
            Color{"112a2f"}.lerp(Color{"091b21"}, fraction));
    }
    for (float x = 18; x < size.x; x += 32) {
        for (float y = 18; y < size.y; y += 32) {
            draw_circle(Vector2(x, y), 0.8, Color(0.48, 0.68, 0.64, 0.16));
        }
    }
}

void GrideliumApp::draw_cover() {
    const auto window = get_size();
    const float scale = std::min(window.x * 0.41f, window.y * 0.77f);
    const Vector2 hub(window.x * 0.73f, window.y * 0.49f);
    const Color line(0.51, 0.74, 0.68, 0.21);
    draw_circle(hub, scale * 0.50f, Color(0.14, 0.27, 0.26, 0.78));
    draw_circle(hub, scale * 0.44f, Color(0.16, 0.30, 0.29, 0.60));
    for (int orbit = 0; orbit < 4; ++orbit) {
        draw_arc(hub, scale * (0.52f + orbit * 0.037f), orbit * 0.36f,
            5.35f + orbit * 0.23f, 100, line, 1.15, true);
    }
    for (int i = 0; i < 24; ++i) {
        const float angle = i * std::numbers::pi_v<float> / 12.0f;
        const Vector2 direction(std::cos(angle), std::sin(angle));
        draw_line(hub + direction * scale * 0.52f, hub + direction * scale * 0.56f, line, 1, true);
    }

    const float squares = scale * 0.63f;
    const auto top_left = hub - Vector2(squares, squares) * 0.5f;
    const float gap = squares * 0.017f;
    const float unit = squares / 3.0f;
    const std::array<int, 9> numbers{0, 7, 0, 2, 0, 9, 0, 4, 0};
    for (int i = 0; i < 9; ++i) {
        const auto xy = top_left + Vector2(unit * (i % 3), unit * (i / 3));
        const Rect2 tile(xy, Vector2(unit - gap, unit - gap));
        const bool accent = i == 5;
        fill_panel(tile, accent ? copper : Color{"234641"}, accent ? copper : Color{"51746b"}, 10);
        if (numbers[i] != 0) {
            draw_centered(digit_string(numbers[i]), tile, static_cast<int>(unit * 0.53f), accent ? deep : mint);
        } else {
            draw_circle(tile.get_center(), 2.25f, Color{"638c80"});
        }
    }
    draw_circle(hub + Vector2(-scale * 0.43f, -scale * 0.35f), 4, copper);
    draw_circle(hub + Vector2(scale * 0.40f, scale * 0.36f), 5, mint);
}

void GrideliumApp::_draw() {
    draw_background();
    if (screen == Screen::Game) {
        draw_board();
        return;
    }
    if (screen == Screen::Workshop) {
        draw_workshop();
    } else if (screen == Screen::Menu || screen == Screen::Setup || screen == Screen::Settings ||
        screen == Screen::Profiles || screen == Screen::About) {
        draw_cover();
    }
    if (screen == Screen::Pause || screen == Screen::Victory) {
        const auto size = get_size();
        const Vector2 hub(size.x * 0.68f, size.y * 0.55f);
        draw_arc(hub, size.y * 0.34f, -1.0f, 4.8f, 88, Color(0.54, 0.78, 0.68, 0.23), 1, true);
        draw_arc(hub, size.y * 0.37f, -0.79f, 5.3f, 88, Color(0.54, 0.78, 0.68, 0.17), 1, true);
        return;
    }
    const float left = std::max(48.0f, (get_size().x - 1088.0f) * 0.5f);
    const char* heading = "GAME_TITLE";
    switch (screen) {
    case Screen::Menu: {
        const float scale = std::clamp(get_size().y / 720.0f, 0.70f, 1.0f);
        draw_text_at(text("TAGLINE"), Vector2(left, 116 * scale), scaled_font(24, scale), mint);
        draw_text_at(text("GAME_TITLE"), Vector2(left - 4, 216 * scale), scaled_font(90, scale), cream);
        draw_line(Vector2(left, 240 * scale), Vector2(left + 88 * scale, 240 * scale), copper, 3, true);
        return;
    }
    case Screen::Setup: heading = "SETUP_TITLE"; break;
    case Screen::Settings: heading = "SETTINGS"; break;
    case Screen::Workshop: heading = "WORKSHOP"; break;
    case Screen::Profiles: heading = "PROFILES"; break;
    case Screen::Statistics: heading = "STATISTICS"; break;
    case Screen::CampaignIntro:
    case Screen::Chapters: heading = "CAMPAIGN"; break;
    case Screen::Missions: heading = "CAMPAIGN_MAP"; break;
    case Screen::Mission: heading = "MISSION_DETAILS"; break;
    case Screen::Rankings: heading = "RANKINGS"; break;
    case Screen::About: heading = "ABOUT"; break;
    default: break;
    }
    draw_text_at(text(heading), Vector2(left, 82), 44, cream);
}

GrideliumApp::GameLayout GrideliumApp::game_layout() const {
    const auto window = get_size();
    const float scale = std::clamp(window.y / 720.0f, 0.70f, 1.22f);
    const float rail_width = std::round(306.0f * scale);
    const float gap = std::round(32.0f * scale);
    const float available_side = std::min({810.0f, window.y - 136.0f * scale,
        window.x - rail_width - gap - 64.0f * scale});
    // Целое число пикселей на клетку удерживает все линии сетки на пиксельной сетке.
    const float board_side = std::max(9.0f, std::floor(available_side / 9.0f) * 9.0f);
    const float height = std::max(board_side, 503.0f * scale);
    const float x = std::round((window.x - board_side - rail_width - gap) * 0.5f);
    const float y = std::round((window.y - height) * 0.5f + 15.0f * scale);
    return {
        Rect2(x, y, board_side, board_side),
        Rect2(x + board_side + gap, y, rail_width, 503.0f * scale),
        scale
    };
}

Rect2 GrideliumApp::target_rect(TargetKind kind, int digit) const {
    const auto layout = game_layout();
    const auto p = layout.rail.position;
    const float w = layout.rail.size.x;
    const float scale = layout.rail_scale;
    const float gap = 8 * scale;
    const float key = (w - gap * 2) / 3.0f;
    const auto rect = [p, scale](float x, float y, float width, float height) {
        return Rect2(p.x + x, p.y + y * scale, width, height * scale);
    };
    if (kind == TargetKind::Digit && digit >= 1 && digit <= 9) {
        const int index = digit - 1;
        return rect((index % 3) * (key + gap), 52 + (index / 3) * 62, key, 54);
    }
    const float half = (w - gap) * 0.5f;
    switch (kind) {
    case TargetKind::Pause: return rect(w - 118 * scale, -55, 118 * scale, 38);
    case TargetKind::Number: return rect(0, 0, half, 41);
    case TargetKind::Pencil: return rect(half + gap, 0, half, 41);
    case TargetKind::Check: return rect(0, 251, half, 51);
    case TargetKind::Reveal: return rect(half + gap, 251, half, 51);
    case TargetKind::Erase: return rect(0, 311, w, 41);
    case TargetKind::Undo: return rect(0, 360, half, 40);
    case TargetKind::Redo: return rect(half + gap, 360, half, 40);
    default: return {};
    }
}

GrideliumApp::Target GrideliumApp::target_at(Vector2 cursor) const {
    for (int digit = 1; digit <= 9; ++digit) {
        const auto bounds = target_rect(TargetKind::Digit, digit);
        if (bounds.has_point(cursor)) {
            return {TargetKind::Digit, digit, bounds};
        }
    }
    for (const auto kind : {TargetKind::Check, TargetKind::Reveal, TargetKind::Erase, TargetKind::Number, TargetKind::Pencil,
            TargetKind::Undo, TargetKind::Redo, TargetKind::Pause}) {
        const auto bounds = target_rect(kind);
        if (bounds.has_point(cursor)) {
            return {kind, 0, bounds};
        }
    }
    return {};
}

bool GrideliumApp::target_enabled(TargetKind kind) const {
    if (!session || session->paused()) {
        return false;
    }
    const auto& data = session->state();
    switch (kind) {
    case TargetKind::Check: return remaining(data.assist.checks, data.checks_used) != 0;
    case TargetKind::Reveal: return remaining(data.assist.reveals, data.reveals_used) != 0;
    case TargetKind::Undo: return session->can_undo();
    case TargetKind::Redo: return session->can_redo();
    case TargetKind::None: return false;
    default: return true;
    }
}

bool GrideliumApp::accepts_drop(Target target, int cell, bool note) const {
    if (cell < 0 || !target_enabled(target.kind)) {
        return false;
    }
    const auto& state = session->state();
    const auto& destination = state.cells[cell];
    if (state.puzzle.givens[cell] || destination.confirmed) {
        return false;
    }
    switch (target.kind) {
    case TargetKind::Check: return destination.value != 0;
    case TargetKind::Reveal: return true;
    case TargetKind::Digit: return !note || destination.value == 0;
    case TargetKind::Erase: return destination.value != 0 || destination.notes != 0;
    default: return false;
    }
}

void GrideliumApp::draw_target(const Target& target, const String& title, float scale, bool active) {
    const bool enabled = target_enabled(target.kind);
    const bool hovered = enabled && target.bounds.has_point(pointer);
    const bool pressed = enabled && press && !press->dragging && press->target.kind == target.kind &&
        press->target.digit == target.digit && hovered;
    const auto fill = active ? Color{"356c61"} : pressed ? Color{"3a6259"} :
        hovered ? Color{"284c4e"} : enabled ? Color{"1a373c"} : Color{"102a30"};
    fill_panel(target.bounds, fill, hovered || active ? mint : slate, 9);
    const int size = scaled_font(target.kind == TargetKind::Digit ? 28 : 17, scale);
    const auto color = enabled ? cream : subtle.darkened(0.42f);
    draw_centered(title, target.bounds, size, color);
}

void GrideliumApp::draw_board() {
    if (!session || session->paused()) {
        return;
    }
    const auto layout = game_layout();
    const auto& data = session->state();
    const float step = layout.board.size.x / 9.0f;
    const auto now = now_ms();
    const int matching = data.assist.highlight ? (hover_value ? hover_value : keyboard_value) : 0;
    const float pulse = std::clamp(static_cast<float>(effect_until_ms - now) / 660.0f, 0.0f, 1.0f);
    const auto palette = board_colors(board_theme);

    fill_panel(layout.board.grow(9), palette.panel, palette.rim, 13);
    for (int id = 0; id < 81; ++id) {
        const auto xy = layout.board.position + Vector2(step * (id % 9), step * (id / 9));
        const Rect2 square(xy, Vector2(step, step));
        const auto& cell = data.cells[id];
        const bool alternate = (id / 27 + id % 9 / 3) % 2 != 0;
        Color background = alternate ? palette.alternate : palette.light;
        if (matching > 0 && cell.value == matching) {
            background = palette.match;
        }
        if (id == selected) {
            background = palette.selected;
        }
        if (pulse > 0 && std::find(blockers.begin(), blockers.end(), id) != blockers.end()) {
            background = background.lerp(Color{"e89f83"}, pulse * 0.78f);
        }
        draw_rect(square, background);
        if (cell.value != 0) {
            const Color digit_color = data.puzzle.givens[id] ? Color{"182d2b"} :
                cell.confirmed ? Color{"176654"} : Color{"36628a"};
            draw_centered(digit_string(cell.value), square, static_cast<int>(step * 0.60f), digit_color);
            if (cell.confirmed) {
                draw_circle(xy + Vector2(step * 0.83f, step * 0.16f), 2.6f, focus);
            }
        } else {
            const float sub = step / 3.0f;
            for (int digit = 1; digit <= 9; ++digit) {
                if ((cell.notes & (1u << digit)) == 0) {
                    continue;
                }
                const int ix = digit - 1;
                const Rect2 note(xy + Vector2(sub * (ix % 3), sub * (ix / 3)), Vector2(sub, sub));
                if (digit == matching) {
                    draw_circle(note.get_center(), sub * 0.43f, Color{"a9d0b4"});
                }
                draw_centered(digit_string(digit), note, static_cast<int>(step * 0.26f),
                    digit == matching ? Color{"205242"} : Color{"53655d"});
            }
        }
        if (id == selected) {
            draw_rect(square.grow(-2.0f), Color{"3b8e71"}, false, 2.5f);
        }
        if (id == effect_cell && pulse > 0 &&
            (effect == Feedback::CheckCorrect || effect == Feedback::CheckWrong || effect == Feedback::Revealed)) {
            const auto point = xy + Vector2(step * 0.81f, step * 0.78f);
            Color mark = effect == Feedback::CheckWrong ? errors : focus;
            mark.a = pulse;
            if (effect == Feedback::CheckWrong) {
                draw_line(point + Vector2(-5, -5), point + Vector2(5, 5), mark, 2.5, true);
                draw_line(point + Vector2(5, -5), point + Vector2(-5, 5), mark, 2.5, true);
            } else {
                draw_polyline(PackedVector2Array({point + Vector2(-6, 0), point + Vector2(-1, 5),
                    point + Vector2(7, -5)}), mark, 2.5, true);
            }
        }
    }
    const auto draw_grid_lines = [&](bool bold) {
        const Color ink = bold ? palette.bold : palette.fine;
        const float width = bold ? 3.0f : 1.0f;
        for (int line = 0; line <= 9; ++line) {
            if ((line % 3 == 0) != bold) {
                continue;
            }
            const float edge = step * line - (bold ? 1.0f : 0.0f);
            draw_rect(Rect2(layout.board.position + Vector2(edge, 0), Vector2(width, layout.board.size.y)), ink);
            draw_rect(Rect2(layout.board.position + Vector2(0, edge), Vector2(layout.board.size.x, width)), ink);
        }
    };
    draw_grid_lines(false);
    draw_grid_lines(true);

    const float scale = layout.rail_scale;
    const auto top = layout.board.position - Vector2(0, 25 * scale);
    if (playing_preset) {
        const auto* mission = campaign::find_mission(playing_mission_id);
        draw_text_at(chapter_name(board_theme) + "  /  " + mission_name(mission->number)
            + "  /  " + campaign_preset_name(*playing_preset), top, scaled_font(19, scale), mint);
    } else if (!tutorial_playing) {
        draw_text_at(difficulty_name(data.puzzle.difficulty) + "  /  " + assistance_name(data.preset),
            top, scaled_font(19, scale), mint);
    }
    draw_text_at(clock_text(session->elapsed_ms(now)), layout.rail.position - Vector2(0, 23 * scale),
        scaled_font(23, scale), cream);
    const int checks = remaining(data.assist.checks, data.checks_used);
    const int reveals = remaining(data.assist.reveals, data.reveals_used);
    const auto draw_mode = [this, scale](TargetKind kind, const String& title, bool active = false) {
        draw_target({kind, 0, target_rect(kind)}, title, scale, active);
    };
    for (int digit = 1; digit <= 9; ++digit) {
        draw_target({TargetKind::Digit, digit, target_rect(TargetKind::Digit, digit)}, digit_string(digit), scale);
    }
    const auto chosen = String::utf8("✓  ");
    draw_mode(TargetKind::Number, (pencil ? String{} : chosen) + text("DIGIT"), !pencil);
    draw_mode(TargetKind::Pencil, (pencil ? chosen : String{}) + text("PENCIL"), pencil);
    draw_mode(TargetKind::Check, text("CHECK") + "  " + remaining_text(checks));
    draw_mode(TargetKind::Reveal, text("REVEAL") + "  " + remaining_text(reveals));
    draw_mode(TargetKind::Erase, text("ERASE"));
    draw_mode(TargetKind::Undo, text("UNDO"));
    draw_mode(TargetKind::Redo, text("REDO"));
    draw_mode(TargetKind::Pause, text("PAUSE"));
    if (tutorial_playing) {
        draw_tutorial_hint();
    } else {
        draw_text_at(text(settings.drag_digits ? "DRAG_DIGITS_HINT" : "DRAG_HINT"),
            layout.rail.position + Vector2(1, 428 * scale), scaled_font(15, scale), subtle);
        draw_text_at(text("KEY_HINT"), layout.rail.position + Vector2(1, 452 * scale), scaled_font(13, scale), subtle);
    }
    if (incorrect_until_ms > now) {
        const auto notice = Rect2(layout.board.position + Vector2(0, layout.board.size.y + 16 * scale),
            Vector2(layout.board.size.x, 34 * scale));
        Color transient = copper;
        transient.a = std::min(1.0f, static_cast<float>(incorrect_until_ms - now) / 500.0f);
        draw_centered(text("INCORRECT"), notice, scaled_font(18, scale), transient);
    }
    if (message_key) {
        const Rect2 notice(layout.rail.position + Vector2(0, 465 * scale), Vector2(layout.rail.size.x, 38 * scale));
        draw_centered(text(message_key), notice, scaled_font(15, scale), copper);
    }
    if (press && press->dragging && target_enabled(press->target.kind)) {
        const auto& drag = press->target;
        const auto target = cell_at(pointer);
        if (accepts_drop(drag, target, press->note)) {
            const Rect2 square(layout.board.position + Vector2(step * (target % 9), step * (target / 9)), Vector2(step, step));
            draw_rect(square.grow(-3), copper, false, 3);
        }
        String title;
        switch (drag.kind) {
        case TargetKind::Digit: title = digit_string(drag.digit); break;
        case TargetKind::Check: title = text("CHECK"); break;
        case TargetKind::Reveal: title = text("REVEAL"); break;
        case TargetKind::Erase: title = text("ERASE"); break;
        default: break;
        }
        const auto size = Vector2(130, 38) * scale;
        const auto position = pointer + Vector2(15, 12) * scale;
        const Rect2 chip(Vector2(std::clamp(position.x, 0.0f, std::max(0.0f, get_size().x - size.x)),
            std::clamp(position.y, 0.0f, std::max(0.0f, get_size().y - size.y))), size);
        fill_panel(chip, Color{"294b49"}, mint, 7);
        draw_centered(title, chip, scaled_font(17, scale), cream);
    }
}

void GrideliumApp::draw_workshop() {
    const auto window = get_size();
    const auto form = form_frame ? form_frame->get_rect() : Rect2(48, 112, 420, 0);
    const float gap = std::clamp(window.x * 0.036f, 24.0f, 46.0f);
    const float left = form.position.x + form.size.x + gap;
    const float top = std::max(96.0f, form.position.y + 4.0f);
    const float region_width = window.x - left - gap;
    const float available_height = window.y - top - 26.0f;
    if (region_width <= 0 || available_height <= 0) {
        return;
    }
    const auto* model = document.pages.empty() ? nullptr :
        &document.pages[std::min(print_page, document.pages.size() - 1)];
    const auto paper = model ? Vector2(model->width_mm, model->height_mm) : Vector2(210, 297);
    const float pixels_per_mm = std::min(region_width / paper.x, available_height / paper.y);
    const auto page_size = paper * pixels_per_mm;
    const Rect2 page(Vector2(std::round(left + (region_width - page_size.x) * 0.5f), std::round(top)), page_size);
    draw_rect(Rect2(page.position + Vector2(7, 8), page.size), Color(0.0, 0.0, 0.0, 0.29f));
    draw_rect(page, Color{"ffffff"});
    if (!model) {
        draw_multiline_string(ThemeDB::get_singleton()->get_fallback_font(),
            Vector2(page.position.x + 12, page.get_center().y), text("PREVIEW_EMPTY"),
            HORIZONTAL_ALIGNMENT_CENTER, std::max(1.0f, page.size.x - 24), 14, -1, Color{"4a5c5b"});
        return;
    }
    for (const auto& stroke : model->strokes) {
        const auto a = page.position + Vector2(stroke.x1_mm, stroke.y1_mm) * pixels_per_mm;
        const auto b = page.position + Vector2(stroke.x2_mm, stroke.y2_mm) * pixels_per_mm;
        const float projected = static_cast<float>(stroke.width_mm) * pixels_per_mm;
        const float solid_width = std::max(1.0f, std::round(projected));
        Color ink{"161616"};
        // Осевая линия остаётся видимой на любом дробном масштабе листа.
        if (a.x == b.x || a.y == b.y) {
            ink.a = std::clamp(projected / solid_width, 0.55f, 1.0f);
            if (a.x == b.x) {
                const float start = std::floor(std::min(a.y, b.y));
                const float height = std::max(1.0f, std::ceil(std::max(a.y, b.y)) - start);
                draw_rect(Rect2(std::round(a.x - solid_width * 0.5f), start, solid_width, height), ink);
            } else {
                const float start = std::floor(std::min(a.x, b.x));
                const float width = std::max(1.0f, std::ceil(std::max(a.x, b.x)) - start);
                draw_rect(Rect2(start, std::round(a.y - solid_width * 0.5f), width, solid_width), ink);
            }
        } else {
            draw_line(a, b, ink, std::max(1.0f, projected), true);
        }
    }
}

int GrideliumApp::cell_at(Vector2 cursor) const {
    const auto board = game_layout().board;
    if (!board.has_point(cursor)) {
        return -1;
    }
    const auto relative = (cursor - board.position) / (board.size.x / 9.0f);
    const int row = std::clamp(static_cast<int>(relative.y), 0, 8);
    const int column = std::clamp(static_cast<int>(relative.x), 0, 8);
    return row * 9 + column;
}

int GrideliumApp::note_at(int cell, Vector2 cursor) const {
    if (cell < 0 || session->state().cells[cell].value != 0) {
        return 0;
    }
    const auto board = game_layout().board;
    const float step = board.size.x / 9.0f;
    const auto xy = (cursor - board.position) / step - Vector2(cell % 9, cell / 9);
    const int col = std::clamp(static_cast<int>(xy.x * 3), 0, 2);
    const int row = std::clamp(static_cast<int>(xy.y * 3), 0, 2);
    const int digit = row * 3 + col + 1;
    if ((session->state().cells[cell].notes & (1u << digit)) == 0) {
        return 0;
    }
    const auto center = Vector2((col + 0.5f) / 3, (row + 0.5f) / 3);
    return std::abs(xy.x - center.x) <= 0.13f && std::abs(xy.y - center.y) <= 0.15f ? digit : 0;
}

int GrideliumApp::value_at(int cell, Vector2 cursor) const {
    if (cell < 0) {
        return 0;
    }
    const int value = session->state().cells[cell].value;
    if (value == 0) {
        return note_at(cell, cursor);
    }
    const auto board = game_layout().board;
    const float step = board.size.x / 9.0f;
    const auto xy = (cursor - board.position) / step - Vector2(cell % 9, cell / 9);
    return std::abs(xy.x - 0.5f) <= 0.27f && std::abs(xy.y - 0.5f) <= 0.36f ? value : 0;
}

void GrideliumApp::_input(const Ref<InputEvent>& event) {
    if (confirmation) {
        handle_confirmation_input(event);
        return;
    }
    if (file_dialog || pause_ui_pending) {
        return;
    }
    const Ref<InputEventKey> key = event;
    if (key.is_valid() && key->is_pressed() && !key->is_echo()) {
        handle_key(key);
    }
    if (screen != Screen::Game || !session) {
        return;
    }
    const Ref<InputEventMouseButton> mouse = event;
    if (mouse.is_valid()) {
        handle_mouse(mouse);
    }
    const Ref<InputEventMouseMotion> motion = event;
    if (motion.is_valid()) {
        handle_motion(motion);
    }
}

void GrideliumApp::handle_motion(const Ref<InputEventMouseMotion>& event) {
    pointer = event->get_position();
    const auto over = target_at(pointer);
    hover_value = over.kind == TargetKind::Digit ? over.digit : value_at(cell_at(pointer), pointer);
    if (tutorial_playing && hover_value) {
        tutorial_highlight();
    }
    if (press) {
        const auto kind = press->target.kind;
        if (!target_enabled(kind)) {
            press.reset();
        } else if (pointer.distance_to(press->start) >= 6.0f) {
            press->dragging = kind == TargetKind::Check || kind == TargetKind::Reveal || kind == TargetKind::Erase ||
                (kind == TargetKind::Digit && settings.drag_digits);
        }
    }
    queue_redraw();
}

void GrideliumApp::handle_mouse(const Ref<InputEventMouseButton>& event) {
    const bool right = event->get_button_index() == MOUSE_BUTTON_RIGHT;
    if (event->get_button_index() != MOUSE_BUTTON_LEFT && !right) {
        return;
    }
    pointer = event->get_position();
    const auto target = target_at(pointer);
    const int cell = cell_at(pointer);
    if (!event->is_pressed()) {
        if (!press || press->right != right) {
            return;
        }
        const auto recorded = *press;
        press.reset();
        if (recorded.dragging) {
            if (accepts_drop(recorded.target, cell, recorded.note)) {
                selected = cell;
                keyboard_value = 0;
                perform_target(recorded.target, cell, recorded.note);
            }
        } else if (target.kind == recorded.target.kind && target.digit == recorded.target.digit &&
            !(target.kind == TargetKind::Digit && settings.drag_digits && !right)) {
            perform_target(recorded.target, selected, recorded.note);
        }
        queue_redraw();
        get_viewport()->set_input_as_handled();
        return;
    }
    if (target.kind != TargetKind::None && (!right || target.kind == TargetKind::Digit)) {
        if (!press && target_enabled(target.kind)) {
            press = Press{target, pointer, right || pencil || event->is_ctrl_pressed(), right, false};
        }
        get_viewport()->set_input_as_handled();
        return;
    }
    if (cell < 0 || press) {
        return;
    }
    selected = cell;
    keyboard_value = 0;
    const int note = note_at(cell, pointer);
    if (right && event->is_ctrl_pressed()) {
        dispatch(ActionKind::ClearNotes, cell);
    } else if (right && note) {
        dispatch(ActionKind::RemoveNote, cell, note);
    } else if (right && value_at(cell, pointer)) {
        dispatch(ActionKind::Erase, cell);
    } else if (!right && event->is_double_click() && note) {
        dispatch(ActionKind::Promote, cell, note);
    }
    queue_redraw();
    get_viewport()->set_input_as_handled();
}

void GrideliumApp::handle_key(const Ref<InputEventKey>& event) {
    const Key key = event->get_physical_keycode() != KEY_NONE ? event->get_physical_keycode() : event->get_keycode();
    if (screen == Screen::Pause) {
        if (key == KEY_ESCAPE || key == KEY_SPACE) {
            get_viewport()->set_input_as_handled();
            resume();
        }
        return;
    }
    if (screen != Screen::Game || !session) {
        return;
    }
    get_viewport()->set_input_as_handled();
    if (key == KEY_ESCAPE && press) {
        press.reset();
        queue_redraw();
        return;
    }
    if (key == KEY_SPACE || key == KEY_ESCAPE) {
        pause();
        return;
    }
    const bool ctrl = event->is_ctrl_pressed();
    const bool alt = event->is_alt_pressed();
    if (alt && physical_digit(key) == 0) {
        return;
    }
    if (ctrl && key == KEY_Z) {
        perform_target(Target{event->is_shift_pressed() ? TargetKind::Redo : TargetKind::Undo}, selected, false);
        return;
    }
    if (ctrl && key == KEY_Y) {
        perform_target(Target{TargetKind::Redo}, selected, false);
        return;
    }
    if (const int digit = physical_digit(key)) {
        dispatch(alt ? ActionKind::RemoveNote : ctrl ? ActionKind::AddNote : ActionKind::Enter, selected, digit);
        return;
    }
    if (ctrl || alt) {
        return;
    }
    int new_cell = selected;
    switch (key) {
    case KEY_UP: new_cell = selected >= 9 ? selected - 9 : selected; break;
    case KEY_DOWN: new_cell = selected < 72 ? selected + 9 : selected; break;
    case KEY_LEFT: new_cell = selected % 9 > 0 ? selected - 1 : selected; break;
    case KEY_RIGHT: new_cell = selected % 9 < 8 ? selected + 1 : selected; break;
    case KEY_BACKSPACE:
    case KEY_DELETE:
    case KEY_E: dispatch(ActionKind::Erase, selected); break;
    case KEY_C:
        perform_target(Target{TargetKind::Check}, selected, false);
        return;
    case KEY_R:
        perform_target(Target{TargetKind::Reveal}, selected, false);
        return;
    case KEY_H:
        if (session->state().assist.highlight) {
            const int value = session->state().cells[selected].value;
            keyboard_value = keyboard_value == value ? 0 : value;
            hover_value = 0;
            if (tutorial_playing && keyboard_value) {
                tutorial_highlight();
            }
        }
        break;
    default: break;
    }
    if (new_cell != selected) {
        selected = new_cell;
        hover_value = 0;
        keyboard_value = 0;
    }
    queue_redraw();
}

void GrideliumApp::perform_target(Target target, int cell, bool note) {
    if (!target_enabled(target.kind)) {
        return;
    }
    switch (target.kind) {
    case TargetKind::Digit: dispatch(note ? ActionKind::AddNote : ActionKind::Enter, cell, target.digit); break;
    case TargetKind::Check: dispatch(ActionKind::Check, cell); break;
    case TargetKind::Reveal: dispatch(ActionKind::Reveal, cell); break;
    case TargetKind::Erase: dispatch(ActionKind::Erase, cell); break;
    case TargetKind::Number:
    case TargetKind::Pencil: {
        const bool next = target.kind == TargetKind::Pencil;
        if (pencil != next) {
            pencil = next;
            play_sound(0);
        }
        break;
    }
    case TargetKind::Undo: dispatch(ActionKind::Undo); break;
    case TargetKind::Redo: dispatch(ActionKind::Redo); break;
    case TargetKind::Pause: pause(); break;
    default: break;
    }
}

void GrideliumApp::dispatch(ActionKind kind, int cell, int digit) {
    if (screen != Screen::Game || !session) {
        return;
    }
    if (tutorial_playing && !tutorial_accepts_action(kind, cell, digit)) {
        return;
    }
    const auto now = now_ms();
    const auto outcome = session->apply(Action{kind, cell, digit}, now);
    if (outcome.feedback == Feedback::None && !outcome.changed) {
        return;
    }
    effect = outcome.feedback;
    effect_cell = cell;
    blockers = outcome.blockers;
    effect_until_ms = now + 660;
    if (outcome.incorrect_full || effect == Feedback::IncorrectFull) {
        incorrect_until_ms = now + 2700;
    }
    if (tutorial_playing) {
        tutorial_action(kind, cell, outcome);
        queue_redraw();
        return;
    }
    if (session->won()) {
        play_sound(2);
        pending_finish = true;
        const bool saved = persist();
        show(Screen::Victory);
        if (!saved) {
            notify_message("SAVE_ERROR");
        }
    } else {
        if (outcome.changed || effect == Feedback::CheckWrong || effect == Feedback::CheckCorrect || effect == Feedback::Revealed) {
            persist();
        }
        if (effect == Feedback::Blocked || effect == Feedback::CheckWrong) {
            play_sound(1);
        } else if (outcome.changed) {
            play_sound(0);
        }
    }
    queue_redraw();
}

void GrideliumApp::play_sound(int sound) {
    if (!audio || !settings.sound) {
        return;
    }
    constexpr int sample_rate = 24000;
    const double duration = sound == 2 ? 0.41 : 0.10;
    const int samples = static_cast<int>(sample_rate * duration);
    PackedByteArray buffer;
    buffer.resize(samples * 2);
    for (int i = 0; i < samples; ++i) {
        const double t = static_cast<double>(i) / sample_rate;
        const double envelope = std::min(t / 0.009, 1.0) * std::pow(1.0 - t / duration, 2.4);
        const double fundamental = sound == 1 ? 225.0 : 492.0;
        double signal = std::sin(t * fundamental * std::numbers::pi * 2.0);
        if (sound == 2) {
            signal += 0.42 * std::sin(t * 659.25 * std::numbers::pi * 2.0) +
                0.33 * std::sin(t * 783.99 * std::numbers::pi * 2.0);
        }
        const auto value = static_cast<std::int16_t>(signal * envelope * 2700);
        const auto sample = static_cast<std::uint16_t>(value);
        buffer.set(i * 2, sample & 0xff);
        buffer.set(i * 2 + 1, sample >> 8);
    }
    Ref<AudioStreamWAV> stream;
    stream.instantiate();
    stream->set_format(AudioStreamWAV::FORMAT_16_BITS);
    stream->set_mix_rate(sample_rate);
    stream->set_data(buffer);
    audio->set_stream(stream);
    audio->play();
}

} // namespace gridelium::presentation
