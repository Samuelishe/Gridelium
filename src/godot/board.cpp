#include "app.hpp"
#include "../core/killer.hpp"

#include <godot_cpp/classes/audio_stream_player.hpp>
#include <godot_cpp/classes/audio_stream_wav.hpp>
#include <godot_cpp/classes/font.hpp>
#include <godot_cpp/classes/input.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/input_event_mouse_motion.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/classes/text_edit.hpp>
#include <godot_cpp/classes/theme_db.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <numbers>

using namespace godot;

namespace gridelium::presentation {
namespace {

const Color field_a = Color::hex(0xf5f0e2ff);
const Color field_b = Color::hex(0xe8e5d6ff);
const Color cream = Color::hex(0xf4eee0ff);
const Color subtle = Color::hex(0xc9b29aff);
const Color mint = Color::hex(0xe1b281ff);
const Color copper = Color::hex(0xf0bd86ff);
const Color slate = Color::hex(0x805c3fff);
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
        return {field_a, field_b, Color{"473020"}, Color{"966b42"}, Color{"e9d2b0"},
                Color{"edd2a6"}, Color{"b39a79"}, Color{"624533"}};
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

Rect2 note_slot(const Rect2& square, Format format, int digit) {
    const int columns = block_columns(format);
    const Vector2 extent(square.size.x / columns, square.size.y / block_rows(format));
    const int index = digit - 1;
    return Rect2(square.position + extent * Vector2(index % columns, index / columns), extent);
}

Rect2 note_area(Rect2 square, PuzzleType type) {
    if (type == PuzzleType::Killer) {
        const float step = square.size.y;
        square.position += Vector2(step * 0.12f, step * 0.32f);
        square.size -= Vector2(step * 0.24f, step * 0.43f);
    }
    return square;
}

int note_font_size(const Rect2& slot, int digit, PuzzleType type) {
    const float height_factor = type == PuzzleType::Killer ? 1.18f : 0.78f;
    return std::max(1, static_cast<int>(std::min(slot.size.x * (digit >= 10 ? 0.83f : 1.0f), slot.size.y * height_factor)));
}

bool is_digit_entry(ActionKind kind) {
    return kind == ActionKind::Enter || kind == ActionKind::Promote;
}

} // namespace

void GrideliumApp::centered_on(CanvasItem& canvas, const String& title, const Rect2& rect, int size,
                               Color color, Ref<Font> font) {
    if (font.is_null()) font = ThemeDB::get_singleton()->get_fallback_font();
    const Vector2 extents = font->get_string_size(title, HORIZONTAL_ALIGNMENT_LEFT, -1, size);
    const float baseline = (font->get_ascent(size) - font->get_descent(size)) * 0.5f;
    canvas.draw_string(font, rect.get_center() + Vector2(-extents.x * 0.5f, baseline), title,
        HORIZONTAL_ALIGNMENT_LEFT, -1, size, color);
}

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
    centered_on(*this, title, rect, size, color);
}

void GrideliumApp::draw_background() {
    const auto size = get_size();
    if (workshop_screen()) {
        draw_workshop_chrome();
        return;
    }
    if (uses_neon_ui() || (screen == Screen::Game && uses_neon_board())) {
        draw_neon_background();
        return;
    }
    if (uses_bureau_ui()) {
        const auto& art = bureau_art(BureauArt::Board);
        if (art.is_valid()) {
            const auto source = art->get_size();
            const auto extent = source * std::max(size.x / source.x, size.y / source.y);
            draw_texture_rect(art, Rect2((size - extent) * 0.5f, extent), false);
            draw_rect(Rect2({}, size), Color(0.025f, 0.06f, 0.10f, 0.52f));
            return;
        }
    }
    const auto colors = shell_theme == campaign::Theme::Neon ? std::pair{Color{"281633"}, Color{"140e25"}} :
        shell_theme == campaign::Theme::Space ? std::pair{Color{"211d3d"}, Color{"090e22"}} :
        std::pair{Color{"2b1d16"}, Color{"170e0b"}};
    for (int band = 0; band < 32; ++band) {
        const float fraction = static_cast<float>(band) / 32.0f;
        draw_rect(Rect2(0, size.y * fraction, size.x, std::ceil(size.y / 32.0f) + 1),
            colors.first.lerp(colors.second, fraction));
    }
}

void GrideliumApp::_draw() {
    if (classic_map) {
        draw_classic_map();
        return;
    }
    if (classic_preparation) {
        draw_classic_preparation();
        return;
    }
    if (classic_victory) {
        draw_classic_victory();
        return;
    }
    if (classic_record_book) {
        draw_classic_record_book();
        return;
    }
    if (player_journal) {
        draw_player_journal();
        return;
    }
    if (screen == Screen::Pause && uses_classic_presentation()) {
        draw_classic_pause();
        return;
    }
    draw_background();
    if (screen == Screen::Menu) {
        draw_menu();
        return;
    }
    if (screen == Screen::Game) {
        if (uses_classic_presentation()) {
            draw_classic_desk();
            if (session && !session->paused()) draw_classic_board();
        } else if (uses_bureau_board()) {
            draw_texture_rect(bureau_art(BureauArt::Board), classic_paper_layout().rect(0, 0, 1672, 941), false);
            if (!session->paused()) draw_bureau_board();
        } else {
            draw_board();
        }
        return;
    }
    if (workshop_screen()) return;
    if (screen == Screen::Pause || screen == Screen::Victory) {
        if (uses_neon_ui() && form_frame) {
            draw_neon_form(nullptr);
        }
        return;
    }
    const char* heading = "GAME_TITLE";
    switch (screen) {
    case Screen::Setup: heading = "SETUP_TITLE"; break;
    case Screen::Settings: heading = "SETTINGS"; break;
    case Screen::Profiles: heading = "PROFILES"; break;
    case Screen::Statistics: heading = "STATISTICS"; break;
    case Screen::CampaignIntro:
    case Screen::Chapters: heading = "CAMPAIGN"; break;
    case Screen::Missions: heading = "CAMPAIGN_MAP"; break;
    case Screen::Mission: heading = "MISSION_DETAILS"; break;
    case Screen::Rankings: heading = "RANKINGS"; break;
    default: break;
    }
    if (uses_bureau_ui() && form_frame) {
        const float title_y = std::max(6.0f, form_frame->get_position().y - 68.0f);
        const float left = get_size().x * 0.15f;
        const float width = get_size().x * 0.70f;
        const Rect2 title(left, title_y, width, 58);
        bureau_sprite(BureauArt::Header, title);
        classic_fitted_text(text(heading).to_upper(), title.grow(-5), 33, cream, bureau_font(true));
        return;
    }
    const float title_y = form_frame ? std::max(15.0f, form_frame->get_position().y - 70.0f) : 15.0f;
    if (uses_neon_ui() && form_frame) {
        draw_neon_form(heading);
        return;
    }
    draw_centered(text(heading), Rect2(130, title_y, std::max(1.0f, get_size().x - 260), 58), 37, cream);
}

Format GrideliumApp::board_format() const {
    return session ? session->state().puzzle.format : Format::Classic;
}

GrideliumApp::GameLayout GrideliumApp::game_layout() const {
    if (uses_neon_board()) {
        const auto size = get_size();
        const float scale = std::clamp(size.y / 750.0f, 0.68f, 1.35f);
        const float rail_width = 249 * scale;
        const Rect2 view(18 * scale, 65 * scale,
            std::max(1.0f, size.x - rail_width - 51 * scale), std::max(1.0f, size.y - 144 * scale));
        return {view, view, Rect2(size.x - rail_width - 19 * scale, 112 * scale, rail_width, 420 * scale), scale};
    }
    if (uses_bureau_board()) {
        return bureau_game_layout();
    }
    if (uses_classic_presentation()) {
        const auto layout = classic_layout();
        return {layout.board, layout.board, {}, layout.scale};
    }
    const auto window = get_size();
    const float scale = std::clamp(window.y / 720.0f, 0.70f, 1.22f);
    const float rail_width = std::round(306.0f * scale);
    const float gap = std::round(32.0f * scale);
    const int size = side(board_format());
    const float available_space = std::min(window.y - 136.0f * scale,
                                          window.x - rail_width - gap - 64.0f * scale);
    const float available_side = size == 9 ? std::min(available_space, 810.0f) : available_space;
    // Целое число пикселей на клетку удерживает все линии сетки на пиксельной сетке.
    const float fit_cell = std::max(1.0f, std::floor(available_side / size));
    const float board_side = fit_cell * size;
    const float height = std::max(board_side, 503.0f * scale);
    const float x = std::round((window.x - board_side - rail_width - gap) * 0.5f);
    const float y = std::round((window.y - height) * 0.5f + 15.0f * scale);
    const float zoom = size == 9 ? 1.0f : board_zoom;
    const float step = std::round(fit_cell * zoom);
    const float zoomed_side = step * size;
    const float visible_side = std::max(1.0f, std::floor(board_side / step)) * step;
    const float margin = std::round((board_side - visible_side) * 0.5f);
    const Vector2 view_origin(x + margin, y + margin);
    const float overflow = zoomed_side - visible_side;
    const Vector2 offset(std::clamp(board_offset.x, -overflow, 0.0f),
                         std::clamp(board_offset.y, -overflow, 0.0f));
    return {
        Rect2(view_origin + (offset / step).round() * step, Vector2(zoomed_side, zoomed_side)),
        Rect2(view_origin, Vector2(visible_side, visible_side)),
        Rect2(x + board_side + gap, y, rail_width, 503.0f * scale),
        scale
    };
}

void GrideliumApp::update_grid_view() {
    if (!board_clip) {
        board_clip = memnew(Control);
        board_clip->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
        board_clip->set_clip_contents(true);
        add_child(board_clip);
        board_canvas = memnew(Control);
        board_canvas->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
        board_clip->add_child(board_canvas);
        board_canvas->connect("draw", callable_mp(this, &GrideliumApp::draw_grid));
    }
    const auto layout = game_layout();
    if ((uses_classic_presentation() || uses_bureau_board() || uses_neon_board()) && !classic_drag_layer) {
        classic_drag_layer = memnew(Control);
        classic_drag_layer->set_mouse_filter(MOUSE_FILTER_IGNORE);
        classic_drag_layer->set_z_index(10);
        classic_drag_layer->hide();
        add_child(classic_drag_layer);
        classic_drag_layer->connect("draw", callable_mp(this, &GrideliumApp::draw_classic_drag));
    }
    if (classic_drag_layer) {
        classic_drag_layer->set_size(get_size());
        if (classic_drag_layer->is_visible()) {
            classic_drag_layer->queue_redraw();
        }
    }
    const float overflow = layout.board.size.x - layout.board_view.size.x;
    board_offset = {std::clamp(board_offset.x, -overflow, 0.0f), std::clamp(board_offset.y, -overflow, 0.0f)};
    board_clip->set_position(layout.board_view.position);
    board_clip->set_size(layout.board_view.size);
    update_neon_view();
    board_canvas->queue_redraw();
    queue_redraw();
}

void GrideliumApp::pan_board(Vector2 by) {
    board_offset += by;
    update_grid_view();
}

void GrideliumApp::zoom_board(Vector2 anchor, float factor) {
    const auto old = game_layout();
    board_zoom = std::clamp(board_zoom * factor, 1.0f, 3.0f);
    const auto next = game_layout();
    const float ratio = next.board.size.x / old.board.size.x;
    board_offset = anchor - next.board_view.position - (anchor - old.board.position) * ratio;
    update_grid_view();
}

void GrideliumApp::show_selected_cell() {
    if (uses_neon_board()) {
        reveal_neon_cell();
        return;
    }
    const auto layout = game_layout();
    const int size = side(board_format());
    const float step = layout.board.size.x / size;
    const Vector2 start = layout.board.position + Vector2(selected % size, selected / size) * step;
    const Vector2 end = start + Vector2(step, step);
    const auto shift = [](float from, float to, float near, float far) {
        if (from < near) return near - from;
        if (to > far) return far - to;
        return 0.0f;
    };
    const auto view = layout.board_view;
    pan_board({shift(start.x, end.x, view.position.x, view.get_end().x),
               shift(start.y, end.y, view.position.y, view.get_end().y)});
}

Rect2 GrideliumApp::target_rect(TargetKind kind, int digit) const {
    if (uses_neon_board()) {
        const auto layout = game_layout();
        const auto scale = layout.rail_scale;
        const auto size = get_size();
        const int side_length = side(board_format());
        const int columns = block_columns(board_format());
        if (kind == TargetKind::Digit && digit >= 1 && digit <= side_length) {
            const auto width = (layout.rail.size.x - (columns - 1) * 8 * scale) / columns;
            const auto height = (side_length == 9 ? 64 : 49) * scale;
            const auto offset = Vector2(((digit - 1) % columns) * (width + 8 * scale),
                87 * scale + ((digit - 1) / columns) * (height + 8 * scale));
            return Rect2(layout.rail.position + offset, Vector2(width, height));
        }
        if (kind == TargetKind::Back) return Rect2(18 * scale, 12 * scale, 48 * scale, 39 * scale);
        if (kind == TargetKind::Pause) return Rect2(size.x - 76 * scale, 12 * scale, 57 * scale, 39 * scale);
        constexpr std::array tools{TargetKind::Number, TargetKind::Pencil, TargetKind::Erase,
            TargetKind::Check, TargetKind::Reveal, TargetKind::Undo, TargetKind::Redo};
        const auto item = std::ranges::find(tools, kind);
        if (item != tools.end()) {
            const float width = (size.x - 96 * scale) / tools.size();
            return Rect2(18 * scale + (item - tools.begin()) * (width + 10 * scale),
                size.y - 62 * scale, width, 44 * scale);
        }
        return {};
    }
    if (uses_bureau_board()) {
        return bureau_target_rect(kind, digit);
    }
    if (uses_classic_presentation()) {
        return classic_target_rect(classic_layout(), kind, digit);
    }
    const auto layout = game_layout();
    const auto p = layout.rail.position;
    const float w = layout.rail.size.x;
    const float scale = layout.rail_scale;
    const float gap = 8 * scale;
    const int size = side(board_format());
    const int columns = size == 9 ? 3 : 4;
    const float key = (w - gap * (columns - 1)) / columns;
    const auto rect = [p, scale](float x, float y, float width, float height) {
        return Rect2(p.x + x, p.y + y * scale, width, height * scale);
    };
    if (kind == TargetKind::Digit && digit >= 1 && digit <= size) {
        const int index = digit - 1;
        return rect((index % columns) * (key + gap),
            52 + (index / columns) * (size == 16 ? 47 : 62), key, size == 16 ? 41 : 54);
    }
    const float half = (w - gap) * 0.5f;
    switch (kind) {
    case TargetKind::Pause: return rect(w - 118 * scale, -55, 118 * scale, 38);
    case TargetKind::Fit: return size == 9 ? Rect2{} : rect(76 * scale, -55, w - 202 * scale, 38);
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
    for (int digit = 1; digit <= side(board_format()); ++digit) {
        const auto bounds = target_rect(TargetKind::Digit, digit);
        if (bounds.has_point(cursor)) {
            return {TargetKind::Digit, digit, bounds};
        }
    }
    for (const auto kind : {TargetKind::Check, TargetKind::Reveal, TargetKind::Erase, TargetKind::Number, TargetKind::Pencil,
            TargetKind::Undo, TargetKind::Redo, TargetKind::Pause, TargetKind::Fit, TargetKind::Back}) {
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

bool GrideliumApp::accepts_drop(TargetKind kind, int cell) const {
    if (cell < 0 || !target_enabled(kind)) {
        return false;
    }
    const auto& state = session->state();
    const auto& destination = state.cells[cell];
    if (state.puzzle.givens[cell] || destination.confirmed) {
        return false;
    }
    switch (kind) {
    case TargetKind::Check: return destination.value != 0;
    case TargetKind::Reveal: return true;
    case TargetKind::Digit: return destination.value == 0;
    case TargetKind::CellValue:
    case TargetKind::CellNote:
        return press && session->can_transfer(Action{
            kind == TargetKind::CellValue ? ActionKind::TransferValue : ActionKind::TransferNote,
            cell, press->target.digit, press->cell, Input::get_singleton()->is_key_pressed(KEY_CTRL)});
    case TargetKind::Erase: return destination.value != 0 || note_at(cell, pointer) != 0;
    default: return false;
    }
}

ActionKind GrideliumApp::drag_entry(const Press& gesture, bool ctrl) const {
    return gesture.right || ctrl ? ActionKind::AddNote : pencil ? ActionKind::ToggleNote : ActionKind::Enter;
}

bool GrideliumApp::dragging_note() const {
    if (!press || press->gesture != Gesture::Drag) {
        return false;
    }
    return press->target.kind == TargetKind::CellNote || (press->target.kind == TargetKind::Digit &&
        drag_entry(*press, Input::get_singleton()->is_key_pressed(KEY_CTRL)) != ActionKind::Enter);
}

void GrideliumApp::draw_target(const Target& target, const String& title, float scale, bool active) {
    const bool enabled = target_enabled(target.kind);
    const bool hovered = enabled && target.bounds.has_point(pointer);
    const bool pressed = enabled && press && press->gesture == Gesture::Click && press->target.kind == target.kind &&
        press->target.digit == target.digit && hovered;
    if (uses_neon_board()) {
        const bool digit = target.kind == TargetKind::Digit;
        const Color rim = !enabled ? Color{"51365f"} : active || hovered ? Color{"70ebff"} :
            digit ? Color{"db58e8"} : Color{"9253ba"};
        const Color glass = pressed ? Color{"152935"} : active || hovered ? Color{"102b43"} :
            enabled ? Color{"1b092c"} : Color{"140d1f"};
        auto box = target.bounds;
        if (pressed) {
            box.position.y += scale;
        }
        const auto controls = player_preferences_data.controls;
        const bool glow = controls.glow > 0 && !controls.reduced_effects;
        const auto a = box.position, b = box.get_end();
        const float cut = std::min(box.size.y * 0.24f, 13.0f * scale);
        PackedVector2Array surface({{a.x + cut, a.y}, {b.x, a.y}, {b.x, b.y - cut},
            {b.x - cut, b.y}, {a.x, b.y}, {a.x, a.y + cut}});
        draw_polygon(surface, PackedColorArray({glass.lightened(0.08f), glass, glass.darkened(0.32f),
            glass, glass, glass}));
        surface.push_back(surface[0]);
        if (glow && (digit || hovered || active)) {
            draw_polyline(surface, Color(rim.r, rim.g, rim.b, hovered || active ? 0.23f : 0.10f),
                8 * scale, true);
            draw_polyline(surface, Color(rim.r, rim.g, rim.b, 0.21f), 4 * scale, true);
        }
        draw_polyline(surface, rim, std::max(1.0f, (active ? 2.0f : 1.3f) * scale), true);
        draw_neon_tool(target.kind, box, title, scale, enabled);
        return;
    }
    const auto fill = active ? Color{"7f5233"} : pressed ? Color{"301c13"} :
        hovered ? Color{"523622"} : enabled ? Color{"38251b"} : Color{"261912"};
    fill_panel(target.bounds, fill, hovered || active ? mint : slate, 9);
    const int size = scaled_font(target.kind == TargetKind::Digit ? 28 : 17, scale);
    const auto color = enabled ? cream : subtle.darkened(0.42f);
    draw_centered(title, target.bounds, size, color);
}

void GrideliumApp::draw_grid() {
    if (!session || session->paused()) {
        return;
    }
    if (uses_neon_board()) {
        draw_neon_digits();
        return;
    }
    const auto layout = game_layout();
    const auto& data = session->state();
    auto& canvas = *board_canvas;
    const auto origin = layout.board.position - layout.board_view.position;
    const int size = side(data.puzzle.format);
    const int rows = block_rows(data.puzzle.format);
    const int columns = block_columns(data.puzzle.format);
    const float step = layout.board.size.x / size;
    const auto now = now_ms();
    const float pulse = std::clamp(static_cast<float>(effect_until_ms - now) / 660.0f, 0.0f, 1.0f);
    const bool bureau = uses_bureau_board();
    const auto palette = bureau ? BoardColors{Color{"0a2540"}, Color{"102c47"}, Color{"172d42"}, Color{"ebdec4"},
        Color{"1b4c62"}, Color{"205973"}, Color{"446b87"}, Color{"a9c5d9"}} : board_colors(board_theme);
    const bool classic = uses_classic_presentation();
    const auto drag = press && press->gesture == Gesture::Drag ? press->target.kind : TargetKind::None;
    const auto pointer_tool = drag != TargetKind::None ? drag : eraser_active ? TargetKind::Erase : TargetKind::None;
    const bool show_selection = selection_active && pointer_tool != TargetKind::Erase;
    const int matching = data.assist.highlight && pointer_tool != TargetKind::Erase ?
        (hover_value ? hover_value : keyboard_value) : 0;
    const int pointer_cell = pointer_tool == TargetKind::None ? -1 : cell_at(pointer);
    const int tool_cell = accepts_drop(pointer_tool, pointer_cell) ? pointer_cell : -1;
    const int erase_note = pointer_tool == TargetKind::Erase ? note_at(tool_cell, pointer) : 0;
    const int note_preview = dragging_note() ? press->target.digit : 0;
    const Ref<Font> digits = bureau ? bureau_font(true) : classic ? classic_numerals : Ref<Font>{};
    const Ref<Font> notes = digits;
    std::array<int, cell_count> cage_membership;
    cage_membership.fill(-1);
    if (data.puzzle.type == PuzzleType::Killer) {
        for (std::size_t cage = 0; cage < data.puzzle.cages.size(); ++cage) {
            for (int cell : data.puzzle.cages[cage].cells) cage_membership[cell] = static_cast<int>(cage);
        }
    }
    const int refused_cage = pulse > 0 && effect == Feedback::Blocked && refusal &&
        (refusal->kind == RefusalKind::CageRepeat || refusal->kind == RefusalKind::CageSum) ? refusal->constraint : -1;
    const int selected_cage = data.puzzle.type == PuzzleType::Killer && show_selection ? cage_membership[selected] : -1;
    std::array<int, max_side * max_side> thermo_membership;
    thermo_membership.fill(-1);
    for (std::size_t index = 0; index < data.puzzle.thermometers.size(); ++index) {
        for (const int cell : data.puzzle.thermometers[index]) {
            thermo_membership[cell] = static_cast<int>(index);
        }
    }

    for (int id = 0; id < cells(data.puzzle.format); ++id) {
        const auto xy = origin + Vector2(step * (id % size), step * (id / size));
        const Rect2 square(xy, Vector2(step, step));
        const auto& cell = data.cells[id];
        const CellFeedback* visual = nullptr;
        float visual_progress = 1.0f;
        if (cell_feedback[id]) {
            auto& entry = cell_feedback[id];
            visual_progress = std::clamp(static_cast<float>(now - entry->started_ms) / entry->duration_ms, 0.0f, 1.0f);
            if (visual_progress < 1.0f) {
                visual = &*entry;
            } else {
                entry.reset();
            }
        }
        const bool alternate = (id / size / rows + id % size / columns) % 2 != 0;
        const bool match = matching > 0 && cell.value == matching;
        const bool conflict = pulse > 0 && std::find(blockers.begin(), blockers.end(), id) != blockers.end();
        const bool chosen = show_selection && id == selected;
        Color background = alternate ? palette.alternate : palette.light;
        if (match) {
            background = palette.match;
        }
        if (selected_cage >= 0 && cage_membership[id] == selected_cage) {
            background = background.lerp(Color{"20a5b5"}, bureau ? 0.24f : 0.17f);
        }
        if (chosen) {
            background = palette.selected;
        }
        if (conflict) {
            background = background.lerp(Color{"e89f83"}, pulse * 0.78f);
        }
        if (classic) {
            const int row = id / size;
            const int col = id % size;
            const int selected_row = selected / size;
            const int selected_col = selected % size;
            const bool related = row == selected_row || col == selected_col ||
                (row / rows == selected_row / rows && col / columns == selected_col / columns);
            auto highlight = Color(0.57f, 0.31f, 0.12f, data.assist.highlight && show_selection && related ? 0.10f : 0.0f);
            if (match) highlight = Color(0.85f, 0.56f, 0.18f, 0.29f);
            if (chosen) highlight = Color(1.0f, 0.77f, 0.34f, 0.26f);
            if (conflict) highlight = Color(0.78f, 0.21f, 0.10f, pulse * 0.55f);
            draw_classic_tile(square, alternate ? 0.985f : 1.0f, highlight);
            if (visual) {
                const float fade = 1.0f - visual_progress;
                switch (visual->effect) {
                case CellEffect::Place:
                    canvas.draw_rect(square.grow(-step * 0.09f), Color(1.0f, 0.89f, 0.68f, fade * 0.21f));
                    break;
                case CellEffect::Reveal:
                    canvas.draw_rect(square.grow(-step * 0.035f), Color(1.0f, 0.79f, 0.33f, fade * 0.37f));
                    break;
                case CellEffect::CheckCorrect:
                    canvas.draw_rect(square.grow(-step * 0.025f), Color(0.28f, 0.48f, 0.33f, fade * 0.17f));
                    break;
                case CellEffect::CheckWrong:
                    canvas.draw_rect(square.grow(-step * 0.025f), Color(0.66f, 0.23f, 0.15f, fade * 0.28f));
                    break;
                case CellEffect::Erase:
                case CellEffect::Rebound: break;
                }
            }
        } else {
            canvas.draw_rect(square, background);
        }
        if (const int path_index = thermo_membership[id]; path_index >= 0) {
            const auto& path = data.puzzle.thermometers[path_index];
            const auto position = std::ranges::find(path, id);
            const auto center = square.get_center();
            const bool active = show_selection && thermo_membership[selected] == path_index;
            const bool rejected = pulse > 0 && effect == Feedback::Blocked && refusal &&
                refusal->kind >= RefusalKind::ThermoOrder && refusal->kind <= RefusalKind::ThermoSpace &&
                refusal->constraint == path_index;
            const Color tube = rejected ? Color(0.92f, 0.30f, 0.39f, pulse * 0.64f) : classic ? Color(0.29f, 0.36f, 0.44f, active ? 0.36f : 0.22f) :
                Color(0.32f, 0.78f, 0.87f, active ? 0.52f : 0.30f);
            const auto link = [&](int peer) {
                const Vector2 direction(peer % size - id % size, peer / size - id / size);
                canvas.draw_line(center, center + direction * step * 0.501f, tube, step * 0.17f, true);
            };
            if (position != path.begin()) {
                link(*(position - 1));
            }
            if (position + 1 != path.end()) {
                link(*(position + 1));
            }
            canvas.draw_circle(center, step * (position == path.begin() ? 0.23f : 0.084f), tube, true, -1, true);
        }
        if (cell.value != 0) {
            Color digit_color = bureau ? (data.puzzle.givens[id] ? Color{"fff0d2"} :
                cell.confirmed ? Color{"a5f0c2"} : Color{"8ce6f4"}) : classic ?
                (data.puzzle.givens[id] ? Color{"321c10"} : cell.confirmed ? Color{"295144"} : Color{"32536a"}) :
                (data.puzzle.givens[id] ? Color{"182d2b"} : cell.confirmed ? Color{"176654"} : Color{"36628a"});
            float digit_scale = classic ? 0.76f : cell.value >= 10 ? 0.54f : 0.60f;
            auto figure = square;
            if (data.puzzle.type == PuzzleType::Killer) {
                figure = note_area(square, data.puzzle.type);
            }
            if (visual && visual->effect == CellEffect::Place) {
                const float settle = (1.0f - visual_progress) * (1.0f - visual_progress);
                figure.position.y -= step * 0.072f * settle;
                digit_scale *= 1.0f + 0.11f * settle;
                digit_color.a = 1.0f - 0.54f * settle;
            } else if (visual && visual->effect == CellEffect::Reveal) {
                digit_color.a = std::lerp(0.15f, 1.0f, std::min(1.0f, visual_progress * 1.6f));
            }
            if (classic || bureau) {
                const auto ink = figure.get_center() - figure.size * digit_scale * 0.5f;
                number_glyphs.draw(canvas, board_theme, cell.value, Rect2(ink, figure.size * digit_scale),
                    digit_color, NumberGlyphs::Role::Display);
            } else {
                centered_on(canvas, digit_string(cell.value), figure, std::max(1, static_cast<int>(step * digit_scale)),
                    digit_color, digits);
            }
            if (cell.confirmed) {
                auto marker = focus;
                marker.a = digit_color.a;
                canvas.draw_circle(xy + Vector2(step * 0.83f, step * 0.16f), 2.6f, marker);
            }
        } else {
            for (int digit = 1; digit <= size; ++digit) {
                if ((cell.notes & (1u << digit)) == 0) {
                    continue;
                }
                const Rect2 note = note_slot(note_area(square, data.puzzle.type), data.puzzle.format, digit);
                if (id == tool_cell && digit == erase_note) {
                    const auto marker = note.grow(-std::min(note.size.x, note.size.y) * 0.09f);
                    canvas.draw_rect(marker, Color(0.96f, 0.75f, 0.40f, 0.40f));
                    canvas.draw_rect(marker, Color{"a46d35"}, false, std::max(1.0f, step * 0.018f));
                } else if (digit == matching) {
                    canvas.draw_circle(note.get_center(), std::min(note.size.x, note.size.y) * 0.43f,
                        classic ? Color{"e4ba75"} : Color{"a9d0b4"});
                }
                if (classic || bureau) {
                    number_glyphs.draw(canvas, board_theme, digit, note, bureau ? Color{"cbeaf0"} : Color{"634028"},
                        NumberGlyphs::Role::Small);
                } else {
                    centered_on(canvas, digit_string(digit), note, note_font_size(note, digit, data.puzzle.type),
                        digit == matching ? Color{"205242"} : Color{"53655d"}, notes);
                }
            }
        }
        if (chosen) {
            if (data.puzzle.type == PuzzleType::Killer) {
                const float margin = step * 0.035f;
                canvas.draw_rect(square.grow(-margin), bureau ? Color{"6dc8df"} : Color{"a6662f"}, false, 1.0f);
            } else if (classic) {
                canvas.draw_rect(square.grow(-step * 0.044f), Color{"aa622b"}, false, std::max(1.0f, step * 0.045f));
                canvas.draw_rect(square.grow(-step * 0.066f), Color{"ffda83"}, false, std::max(1.0f, step * 0.021f));
            } else {
                canvas.draw_rect(square.grow(-2.0f), bureau ? Color{"69e6ec"} : Color{"9e6b37"}, false, 2.5f);
            }
        }
        if (visual) {
            if (visual->effect == CellEffect::Erase) {
                draw_erase_effect(visual->erased, square, visual_progress, classic);
            } else if (visual->effect == CellEffect::Rebound) {
                draw_rebound(visual->rejected_digit, square, visual_progress, classic);
            } else if (classic) {
                draw_classic_feedback(visual->effect, square, visual_progress);
            }
        }
        if (!classic && id == effect_cell && pulse > 0 &&
            (effect == Feedback::CheckCorrect || effect == Feedback::CheckWrong || effect == Feedback::Revealed)) {
            const auto point = xy + Vector2(step * 0.81f, step * 0.78f);
            Color mark = effect == Feedback::CheckWrong ? errors : focus;
            mark.a = pulse;
            if (effect == Feedback::CheckWrong) {
                canvas.draw_line(point + Vector2(-5, -5), point + Vector2(5, 5), mark, 2.5, true);
                canvas.draw_line(point + Vector2(5, -5), point + Vector2(-5, 5), mark, 2.5, true);
            } else {
                canvas.draw_polyline(PackedVector2Array({point + Vector2(-6, 0), point + Vector2(-1, 5),
                    point + Vector2(7, -5)}), mark, 2.5, true);
            }
        }
    }
    if (classic) {
        draw_classic_dividers(layout.board.size.x, step);
    } else {
        for (const bool bold : {false, true}) {
            const Color ink = bold ? palette.bold : palette.fine;
            const float width = bold ? 3.0f : 1.0f;
            for (int line = 0; line <= size; ++line) {
                const float edge = std::clamp(step * line - (bold ? 1.0f : 0.0f), 0.0f, layout.board.size.x - width);
                if ((line % columns == 0) == bold) {
                    canvas.draw_rect(Rect2(origin + Vector2(edge, 0), Vector2(width, layout.board.size.y)), ink);
                }
                if ((line % rows == 0) == bold) {
                    canvas.draw_rect(Rect2(origin + Vector2(0, edge), Vector2(layout.board.size.x, width)), ink);
                }
            }
        }
    }
    if (data.puzzle.type == PuzzleType::Killer) {
        const float inset = step * 0.125f;
        for (int id = 0; id < cell_count; ++id) {
            const Vector2 cell(id % size, id / size);
            const auto xy = origin + cell * step;
            const bool highlighted = cage_membership[id] == selected_cage;
            const auto color = cage_membership[id] == refused_cage ? Color{"e37378"} :
                highlighted ? (bureau ? Color{"4ce5f2"} : Color{"0b6a79"}) :
                bureau ? Color{"f5d88d"} : Color{"826131"};
            const auto same = [&](Vector2 offset) {
                const Vector2 other = cell + offset;
                return other.x >= 0 && other.y >= 0 && other.x < size && other.y < size &&
                    cage_membership[static_cast<int>(other.y) * size + static_cast<int>(other.x)] == cage_membership[id];
            };
            const auto edge = [&](Vector2 outside, Vector2 start, Vector2 along) {
                if (same(outside)) {
                    return;
                }
                // Смещаем вершины контура на углах. Прямые отрезки стыкуются даже через границу блока.
                const auto corner = [&](Vector2 direction) {
                    if (!same(direction)) return inset;
                    return same(direction + outside) ? -inset : 0.0f;
                };
                const float from = corner(-along);
                const float length = step - from - corner(along);
                const Vector2 begin = xy + start * step - outside * inset + along * from;
                const float width = std::max(highlighted || cage_membership[id] == refused_cage ? 1.65f : 1.25f, step * 0.025f);
                const int dashes = std::max(3, static_cast<int>(std::lround(length / (step * 0.24f))));
                const float pattern = length / (dashes - 0.47f);
                for (int dash = 0; dash < dashes; ++dash) {
                    const auto point = begin + along * (pattern * dash);
                    canvas.draw_line(point, point + along * (pattern * 0.53f), color, width, true);
                }
            };
            edge({0, -1}, {0, 0}, {1, 0});
            edge({1, 0}, {1, 0}, {0, 1});
            edge({0, 1}, {0, 1}, {1, 0});
            edge({-1, 0}, {0, 0}, {0, 1});
        }
        const auto face = bureau_font(true);
        for (const auto& cage : data.puzzle.cages) {
            const int anchor = *std::ranges::min_element(cage.cells);
            const auto xy = origin + Vector2(step * (anchor % size + 0.175f), step * (anchor / size + 0.166f));
            const float label_width = cage.sum < 10 ? 0.20f : 0.34f;
            const Rect2 label(xy, Vector2(step * label_width, step * 0.225f));
            const bool highlighted = cage_membership[anchor] == selected_cage;
            canvas.draw_rect(label.grow(0.5f), bureau ? (highlighted ? Color{"1b4c62"} : Color{"102c47"}) : Color{"fff1d8"});
            centered_on(canvas, digit_string(cage.sum), label, std::max(9, static_cast<int>(step * 0.27f)),
                bureau ? (highlighted ? Color{"a2f0ff"} : Color{"fff0ca"}) : Color{"4e3823"}, face);
        }
    }
    if (tool_cell >= 0 && erase_note == 0) {
        const Rect2 square(origin + Vector2(step * (tool_cell % size), step * (tool_cell / size)), Vector2(step, step));
        if (note_preview) {
            const auto slot = note_slot(note_area(square, data.puzzle.type), data.puzzle.format, note_preview).grow(-1);
            canvas.draw_rect(slot, Color(0.96f, 0.75f, 0.40f, 0.25f));
            canvas.draw_rect(slot, copper, false, 1.5f);
        } else {
            canvas.draw_rect(square.grow(-3), copper, false, 3);
        }
    }
}

String GrideliumApp::refusal_text() const {
    if (!refusal || now_ms() >= refusal_until_ms) {
        return {};
    }
    constexpr std::array keys{"REFUSAL_ROW", "REFUSAL_COLUMN", "REFUSAL_BLOCK", "REFUSAL_THERMO_ORDER",
        "REFUSAL_THERMO_LOW", "REFUSAL_THERMO_HIGH", "REFUSAL_THERMO_SPACE", "REFUSAL_CAGE_REPEAT",
        "REFUSAL_CAGE_SUM", "REFUSAL_FIXED", "BOARD_OCCUPIED"};
    return text(keys[static_cast<std::size_t>(refusal->kind)]).replace("{digit}", digit_string(refusal->digit));
}

void GrideliumApp::draw_refusal(Rect2 bounds, int font_size, Color tint) {
    const auto message = refusal_text();
    if (message.is_empty()) {
        return;
    }
    const auto font = ui_theme->get_default_font();
    const auto words = message.split(" ", false);
    std::vector<String> lines;
    String line;
    for (int i = 0; i < words.size(); ++i) {
        const String candidate = line.is_empty() ? words[i] : line + String(" ") + words[i];
        if (!line.is_empty() && font->get_string_size(candidate, HORIZONTAL_ALIGNMENT_LEFT, -1, font_size).x > bounds.size.x - 12) {
            lines.push_back(line);
            line = words[i];
        } else {
            line = candidate;
        }
    }
    lines.push_back(line);
    const float height = bounds.size.y / lines.size();
    for (std::size_t i = 0; i < lines.size(); ++i) {
        classic_fitted_text(lines[i], Rect2(bounds.position + Vector2(4, i * height),
            Vector2(bounds.size.x - 8, height)), font_size, tint, font);
    }
}

void GrideliumApp::draw_board() {
    if (!session || session->paused()) {
        return;
    }
    const auto layout = game_layout();
    const auto& data = session->state();
    const auto now = now_ms();
    const auto palette = board_colors(board_theme);
    const bool neon = uses_neon_board();
    if (!neon) {
        fill_panel(layout.board_view.grow(9), palette.panel, palette.rim, 13);
    }
    const float scale = layout.rail_scale;
    const auto top = neon ? Vector2(80, 40) * scale : layout.board_view.position - Vector2(0, 25 * scale);
    if (neon) {
        const auto heading = playing_preset ? chapter_name(board_theme) + String::utf8("  ·  ") +
            (playing_mission_id.starts_with("neon-") ? neon_mission_name(campaign::find_mission(playing_mission_id)->number) :
                mission_name(campaign::find_mission(playing_mission_id)->number)) + String::utf8("  ·  ") + campaign_preset_name(*playing_preset) :
            chapter_name(board_theme) + String::utf8("  ·  ") + format_name(data.puzzle.format) + String::utf8("  ·  ") +
                difficulty_name(data.puzzle.difficulty) + String::utf8("  ·  ") + assistance_name(data.preset);
        const auto font = neon_display.is_valid() ? neon_display : ui_theme->get_default_font();
        classic_fitted_text(heading, Rect2(82 * scale, 12 * scale, get_size().x - 330 * scale, 39 * scale),
            scaled_font(23, scale), Color{"f6e7ff"}, font, HORIZONTAL_ALIGNMENT_LEFT);
    } else if (playing_preset) {
        const auto* mission = campaign::find_mission(playing_mission_id);
        draw_text_at(chapter_name(board_theme) + "  /  " + mission_name(mission->number)
            + "  /  " + campaign_preset_name(*playing_preset), top, scaled_font(19, scale), mint);
    } else if (!tutorial_playing) {
        const auto type = data.puzzle.type != PuzzleType::Classic ? puzzle_type_name(data.puzzle.type) + "  /  " : String{};
        draw_text_at(type + format_name(data.puzzle.format) + "  /  " + difficulty_name(data.puzzle.difficulty)
            + "  /  " + assistance_name(data.preset),
            top, scaled_font(19, scale), mint);
    }
    if (neon) {
        const Rect2 card(layout.rail.position, Vector2(layout.rail.size.x, 68 * scale));
        const auto bottom = card.get_end();
        const Color accent{"c53ddc"};
        draw_line(Vector2(card.position.x, bottom.y - 6 * scale), Vector2(bottom.x, bottom.y - 6 * scale),
            accent, std::max(1.0f, scale * 1.6f), true);
        const auto font = ui_theme->get_default_font();
        const auto headline = neon_display.is_valid() ? neon_display : font;
        const bool thermo = data.puzzle.type == PuzzleType::Thermo;
        const Rect2 heading = thermo ? Rect2(card.position + Vector2(8, 3) * scale,
            Vector2(card.size.x - 16 * scale, 35 * scale)) : card.grow(-8 * scale);
        classic_fitted_text(puzzle_type_name(data.puzzle.type), heading, scaled_font(24, scale), Color{"f8edff"}, headline);
        if (thermo) {
            classic_fitted_text(text("THERMO_RULE"), Rect2(card.position + Vector2(9, 36) * scale,
                Vector2(card.size.x - 18 * scale, 24 * scale)), scaled_font(16, scale), Color{"d1adf0"}, font);
        }
        draw_centered(clock_text(session->elapsed_ms(now)), Rect2(get_size().x - 231 * scale, 12 * scale,
            145 * scale, 39 * scale), scaled_font(27, scale), Color{"e8f9ff"});
    } else {
        draw_text_at(clock_text(session->elapsed_ms(now)), layout.rail.position - Vector2(0, 23 * scale),
            scaled_font(23, scale), cream);
    }
    const int checks = remaining(data.assist.checks, data.checks_used);
    const int reveals = remaining(data.assist.reveals, data.reveals_used);
    const auto draw_mode = [this, scale](TargetKind kind, const String& title, bool active = false) {
        draw_target({kind, 0, target_rect(kind)}, title, scale, active);
    };
    for (int digit = 1; digit <= side(data.puzzle.format); ++digit) {
        draw_target({TargetKind::Digit, digit, target_rect(TargetKind::Digit, digit)}, digit_string(digit), scale);
    }
    const auto chosen = neon ? String{} : String::utf8("✓  ");
    draw_mode(TargetKind::Number, (!pencil && !eraser_active ? chosen : String{}) + text("DIGIT"), !pencil && !eraser_active);
    draw_mode(TargetKind::Pencil, (pencil ? chosen : String{}) + text("PENCIL"), pencil);
    draw_mode(TargetKind::Check, text("CHECK") + "  " + remaining_text(checks));
    draw_mode(TargetKind::Reveal, text("REVEAL") + "  " + remaining_text(reveals));
    draw_mode(TargetKind::Erase, (eraser_active ? chosen : String{}) + text("ERASE"), eraser_active);
    draw_mode(TargetKind::Undo, text("UNDO"));
    draw_mode(TargetKind::Redo, text("REDO"));
    draw_mode(TargetKind::Pause, neon ? String::utf8("Ⅱ") : text("PAUSE"));
    if (neon) {
        draw_mode(TargetKind::Back, String::utf8("‹"));
    }
    if (tutorial_playing) {
        draw_tutorial_hint();
    } else if (data.puzzle.format != Format::Classic) {
        if (!neon) {
            draw_mode(TargetKind::Fit, text("BOARD_FIT"));
            draw_text_at(text("BOARD_ZOOM_HINT"), layout.rail.position + Vector2(1, 425 * scale),
                scaled_font(13, scale), subtle);
        }
        if (decimal_input) {
            const char* mode = "BOARD_ENTER_DIGIT";
            if (decimal_input->action == ActionKind::AddNote) mode = "BOARD_ENTER_NOTE";
            if (decimal_input->action == ActionKind::RemoveNote) mode = "BOARD_ENTER_REMOVE";
            const auto value = decimal_input->length ? digit_string(decimal_input->value) : String::utf8("…");
            draw_text_at(text(mode) + "  " + value, layout.rail.position + Vector2(1, (neon ? 331 : 452) * scale),
                scaled_font(18, scale), mint);
        } else if (!neon) {
            draw_text_at(text("BOARD_ENTER_HINT"), layout.rail.position + Vector2(1, 452 * scale),
                scaled_font(13, scale), subtle);
        }
    } else if (!neon) {
        draw_text_at(text(settings.drag_digits ? "DRAG_DIGITS_HINT" : "DRAG_HINT"),
            layout.rail.position + Vector2(1, 428 * scale), scaled_font(15, scale), subtle);
        draw_text_at(text("KEY_HINT"), layout.rail.position + Vector2(1, 452 * scale), scaled_font(13, scale), subtle);
    }
    if (incorrect_until_ms > now) {
        const auto notice = neon ? Rect2(layout.rail.position + Vector2(0, 397 * scale), Vector2(layout.rail.size.x, 42 * scale)) :
            Rect2(layout.board_view.position + Vector2(0, layout.board_view.size.y + 16 * scale),
                Vector2(layout.board_view.size.x, 34 * scale));
        Color transient = copper;
        transient.a = std::min(1.0f, static_cast<float>(incorrect_until_ms - now) / 500.0f);
        classic_fitted_text(text("INCORRECT"), notice, scaled_font(18, scale), transient,
            ThemeDB::get_singleton()->get_fallback_font());
    }
    if (!refusal_text().is_empty()) {
        const auto notice = Rect2(layout.rail.position + Vector2(0, (neon ? 359 : 410) * scale),
            Vector2(layout.rail.size.x, (neon ? 65 : 81) * scale));
        if (neon) {
            draw_neon_panel(notice, Color{"28172f"}, Color{"86609b"}, 7 * scale);
        } else {
            fill_panel(notice, Color{"352116"}, Color{"a07148"});
        }
        draw_refusal(notice.grow(-3 * scale), scaled_font(19, scale), Color{"ffe0e4"});
    } else if (message_key) {
        const Rect2 notice(layout.rail.position + Vector2(0, (neon ? 337 : 465) * scale), Vector2(layout.rail.size.x, 38 * scale));
        classic_fitted_text(text(message_key), notice, scaled_font(15, scale), copper,
            ThemeDB::get_singleton()->get_fallback_font());
    } else if (neon && effect_until_ms > now) {
        const char* feedback = nullptr;
        switch (effect) {
        case Feedback::CheckCorrect:
        case Feedback::Revealed: feedback = "BOARD_CONFIRMED"; break;
        case Feedback::CheckWrong: feedback = "BOARD_WRONG_VALUE"; break;
        default: break;
        }
        if (feedback) {
            const Rect2 notice(layout.rail.position + Vector2(0, 357 * scale), Vector2(layout.rail.size.x, 38 * scale));
            classic_fitted_text(text(feedback), notice, scaled_font(17, scale), Color{"f5dbff"},
                ThemeDB::get_singleton()->get_fallback_font());
        }
    }
    if (!neon && press && press->gesture == Gesture::Drag && target_enabled(press->target.kind)) {
        const auto& drag = press->target;
        String title;
        switch (drag.kind) {
        case TargetKind::Digit:
        case TargetKind::CellValue:
        case TargetKind::CellNote: title = digit_string(drag.digit); break;
        case TargetKind::Check: title = text("CHECK"); break;
        case TargetKind::Reveal: title = text("REVEAL"); break;
        case TargetKind::Erase: title = text("ERASE"); break;
        default: break;
        }
        const bool note = dragging_note();
        const bool cell_drag = drag.kind == TargetKind::CellValue || drag.kind == TargetKind::CellNote;
        const auto size = (note ? Vector2(30, 27) : cell_drag ? Vector2(42, 38) : Vector2(130, 38)) * scale;
        const auto position = !cell_drag && layout.board_view.has_point(pointer)
            ? layout.rail.position + Vector2(0, 460 * scale) : pointer + Vector2(15, 12) * scale;
        const Rect2 chip(Vector2(std::clamp(position.x, 0.0f, std::max(0.0f, get_size().x - size.x)),
            std::clamp(position.y, 0.0f, std::max(0.0f, get_size().y - size.y))), size);
        fill_panel(chip, Color{"523522"}, mint, 7);
        draw_centered(title, chip, scaled_font(note ? 13 : 17, scale), cream);
    }
}

int GrideliumApp::cell_at(Vector2 cursor) const {
    if (uses_neon_board()) {
        return neon_cell_at(cursor);
    }
    const auto layout = game_layout();
    if (!layout.board_view.has_point(cursor)) {
        return -1;
    }
    const int size = side(board_format());
    const auto relative = (cursor - layout.board.position) / (layout.board.size.x / size);
    const int row = std::clamp(static_cast<int>(relative.y), 0, size - 1);
    const int column = std::clamp(static_cast<int>(relative.x), 0, size - 1);
    return row * size + column;
}

int GrideliumApp::note_at(int cell, Vector2 cursor) const {
    if (cell < 0 || session->state().cells[cell].value != 0) {
        return 0;
    }
    if (uses_neon_board()) {
        return neon_note_at(cell, cursor);
    }
    const auto board = game_layout().board;
    const Format format = board_format();
    const int size = side(format);
    const int columns = block_columns(format);
    const int rows = block_rows(format);
    const float step = board.size.x / size;
    const auto square = note_area(Rect2(board.position + Vector2(cell % size, cell / size) * step, Vector2(step, step)),
                                  session->state().puzzle.type);
    if (!square.has_point(cursor)) {
        return 0;
    }
    const auto xy = (cursor - square.position) / square.size;
    const int col = std::min(static_cast<int>(xy.x * columns), columns - 1);
    const int row = std::min(static_cast<int>(xy.y * rows), rows - 1);
    const int digit = row * columns + col + 1;
    return (session->state().cells[cell].notes & (1u << digit)) != 0 ? digit : 0;
}

int GrideliumApp::value_at(int cell, Vector2 cursor) const {
    if (cell < 0) {
        return 0;
    }
    const int value = session->state().cells[cell].value;
    if (value == 0) {
        return note_at(cell, cursor);
    }
    if (uses_neon_board()) {
        return neon_glyph_at(cell).has_point(cursor - game_layout().board_view.position) ? value : 0;
    }
    const auto board = game_layout().board;
    const int size = side(board_format());
    const float step = board.size.x / size;
    const auto xy = (cursor - board.position) / step - Vector2(cell % size, cell / size);
    return std::abs(xy.x - 0.5f) <= (value >= 10 ? 0.37f : 0.27f)
        && std::abs(xy.y - 0.5f) <= 0.36f ? value : 0;
}

void GrideliumApp::_input(const Ref<InputEvent>& event) {
    if (inspect_input(event)) {
        return;
    }
    if (confirmation) {
        handle_confirmation_input(event);
        return;
    }
    if (file_dialog || pause_ui_pending) {
        return;
    }
    if (screen == Screen::BookEdit && book_editor.input(event)) {
        get_viewport()->set_input_as_handled();
        return;
    }
    if ((screen == Screen::Workshop || screen == Screen::BookPreview) && handle_preview_input(event)) {
        get_viewport()->set_input_as_handled();
        return;
    }
    const Ref<InputEventKey> key = event;
    if (key.is_valid() && key->get_keycode() == KEY_CTRL && screen == Screen::Game &&
        press && press->gesture == Gesture::Drag) {
        queue_redraw();
        if (classic_drag_layer) {
            classic_drag_layer->queue_redraw();
        }
        get_viewport()->set_input_as_handled();
        return;
    }
    if (key.is_valid() && key->is_pressed() && !key->is_echo()) {
        if (screen == Screen::Settings && binding_capture && capture_binding(key)) {
            get_viewport()->set_input_as_handled();
            return;
        }
        auto* focused = get_viewport()->gui_get_focus_owner();
        if (Object::cast_to<LineEdit>(focused) || Object::cast_to<TextEdit>(focused)) {
            return;
        }
        if (key->get_keycode() == KEY_ESCAPE && screen != Screen::Game && screen != Screen::Pause) {
            get_viewport()->set_input_as_handled();
            navigate_back();
            return;
        }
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
    if (uses_neon_board() && neon_board.gesture != BoardSpace::Gesture::None) {
        neon_board.move(pointer, 0.0016f + player_preferences_data.controls.orbit_speed * 0.00115f,
            neon_board.centers);
        get_viewport()->set_input_as_handled();
        return;
    }
    if (board_panning) {
        pan_board(event->get_relative());
        get_viewport()->set_input_as_handled();
        return;
    }
    update_board_press();
    const auto over = target_at(pointer);
    const bool dragging_eraser = press && press->gesture == Gesture::Drag && press->target.kind == TargetKind::Erase;
    hover_value = eraser_active || dragging_eraser ? 0 :
        over.kind == TargetKind::Digit ? over.digit : value_at(cell_at(pointer), pointer);
    if (tutorial_playing && hover_value) {
        tutorial_highlight();
    }
    if (press && press->gesture == Gesture::Drag && classic_drag_layer &&
        (uses_classic_presentation() || uses_bureau_board() || uses_neon_board())) {
        if (!classic_drag_layer->is_visible()) {
            classic_drag_layer->show();
            if (!uses_neon_board()) {
                Input::get_singleton()->set_mouse_mode(Input::MOUSE_MODE_HIDDEN);
            }
        }
        classic_drag_layer->queue_redraw();
    }
    queue_redraw();
}

void GrideliumApp::update_board_press() {
    if (!press) {
        return;
    }
    const auto kind = press->target.kind;
    if (kind != TargetKind::None && !target_enabled(kind)) {
        clear_board_press();
        return;
    }
    if (press->gesture == Gesture::Click && pointer.distance_squared_to(press->start) >= 36.0f) {
        if (press->cell_drag.kind != TargetKind::None) {
            press->target = press->cell_drag;
            press->gesture = Gesture::Drag;
            return;
        }
        const bool draggable = kind == TargetKind::Check || kind == TargetKind::Reveal || kind == TargetKind::Erase ||
            (kind == TargetKind::Digit && (settings.drag_digits || uses_classic_presentation() ||
                uses_bureau_board() || uses_neon_board()));
        press->gesture = draggable ? Gesture::Drag : Gesture::Canceled;
    }
}

void GrideliumApp::clear_board_press() {
    press.reset();
    if (classic_drag_layer && classic_drag_layer->is_visible()) {
        classic_drag_layer->hide();
        Input::get_singleton()->set_mouse_mode(Input::MOUSE_MODE_VISIBLE);
    }
}

void GrideliumApp::handle_mouse(const Ref<InputEventMouseButton>& event) {
    pointer = event->get_position();
    const auto mouse_button = event->get_button_index();
    if (uses_neon_board()) {
        const bool inside = neon_board.contains(pointer);
        const auto gesture = neon_board.gesture;
        const bool middle = mouse_button == MOUSE_BUTTON_MIDDLE;
        const bool left = mouse_button == MOUSE_BUTTON_LEFT;
        const bool wheel = mouse_button == MOUSE_BUTTON_WHEEL_UP || mouse_button == MOUSE_BUTTON_WHEEL_DOWN;
        if (wheel && inside) {
            if (event->is_pressed()) {
                const float direction = mouse_button == MOUSE_BUTTON_WHEEL_UP ? 1.0f : -1.0f;
                const float units = event->get_factor() > 0 ? event->get_factor() : 1.0f;
                neon_board.zoom_at(pointer, direction * units *
                    (0.06f + player_preferences_data.controls.zoom_speed * 0.035f), neon_board.centers);
            }
            get_viewport()->set_input_as_handled();
            return;
        }
        if (gesture != BoardSpace::Gesture::None) {
            if (!event->is_pressed() && (gesture == BoardSpace::Gesture::Pan ? middle : left)) {
                neon_board.cancel_gesture();
            }
            get_viewport()->set_input_as_handled();
            return;
        }
        if (middle && inside && event->is_pressed() && !press) {
            neon_board.begin(BoardSpace::Gesture::Pan, pointer);
            get_viewport()->set_input_as_handled();
            return;
        }
        if (left && inside && event->is_pressed() && !press && cell_at(pointer) < 0) {
            neon_board.begin(BoardSpace::Gesture::OrbitPending, pointer);
            get_viewport()->set_input_as_handled();
            return;
        }
    }
    if (!uses_neon_board() && board_format() != Format::Classic) {
        const bool on_grid = game_layout().board_view.has_point(pointer);
        if (mouse_button == MOUSE_BUTTON_MIDDLE && (on_grid || board_panning)) {
            board_panning = event->is_pressed();
            clear_board_press();
            decimal_input.reset();
            hover_value = 0;
            get_viewport()->set_input_as_handled();
            return;
        }
        if (board_panning) {
            get_viewport()->set_input_as_handled();
            return;
        }
        if (on_grid && event->is_pressed() && (mouse_button == MOUSE_BUTTON_WHEEL_UP
            || mouse_button == MOUSE_BUTTON_WHEEL_DOWN || mouse_button == MOUSE_BUTTON_WHEEL_LEFT
            || mouse_button == MOUSE_BUTTON_WHEEL_RIGHT)) {
            clear_board_press();
            hover_value = 0;
            if (mouse_button == MOUSE_BUTTON_WHEEL_LEFT || mouse_button == MOUSE_BUTTON_WHEEL_RIGHT) {
                pan_board(Vector2(mouse_button == MOUSE_BUTTON_WHEEL_LEFT ? 48 : -48, 0));
            } else {
                const bool up = mouse_button == MOUSE_BUTTON_WHEEL_UP;
                if (event->is_ctrl_pressed()) {
                    zoom_board(pointer, up ? 1.25f : 0.8f);
                } else {
                    pan_board(event->is_shift_pressed() ? Vector2(up ? 48 : -48, 0) : Vector2(0, up ? 48 : -48));
                }
            }
            get_viewport()->set_input_as_handled();
            return;
        }
    }
    const bool right = mouse_button == MOUSE_BUTTON_RIGHT;
    if (mouse_button != MOUSE_BUTTON_LEFT && !right) {
        return;
    }
    const auto target = target_at(pointer);
    const int cell = cell_at(pointer);
    if (!event->is_pressed()) {
        if (!press || press->right != right) {
            return;
        }
        update_board_press();
        const auto recorded = press;
        clear_board_press();
        if (recorded && recorded->gesture == Gesture::Drag && cell >= 0) {
            if (recorded->target.kind == TargetKind::Erase) {
                dispatch(ActionKind::EraseAt, cell, note_at(cell, pointer), true);
            } else if (recorded->target.kind == TargetKind::CellValue || recorded->target.kind == TargetKind::CellNote) {
                const auto kind = recorded->target.kind == TargetKind::CellValue ? ActionKind::TransferValue : ActionKind::TransferNote;
                dispatch(Action{kind, cell, recorded->target.digit, recorded->cell, event->is_ctrl_pressed()}, true);
            } else {
                perform_target(recorded->target, cell, drag_entry(*recorded, event->is_ctrl_pressed()), true);
            }
        } else if (recorded && recorded->gesture == Gesture::Click) {
            if (recorded->target.kind == TargetKind::None) {
                if (cell >= 0 && cell == recorded->cell) {
                    if (recorded->cell_action) {
                        const auto action = *recorded->cell_action;
                        if (action.digit == note_at(cell, pointer)) {
                            dispatch(action.kind, cell, action.digit, true);
                        }
                    } else {
                        selected = cell;
                        selection_active = true;
                        keyboard_value = 0;
                    }
                }
            } else if (target.kind == recorded->target.kind && target.digit == recorded->target.digit &&
                       !(target.kind == TargetKind::Digit && settings.drag_digits && !uses_classic_presentation() &&
                         !uses_bureau_board() && !uses_neon_board() && !right)) {
                const int active_cell = selection_active && selected == recorded->cell ? selected : -1;
                const auto entry = target.kind == TargetKind::Digit
                    ? drag_entry(*recorded, event->is_ctrl_pressed()) : recorded->digit_action;
                perform_target(recorded->target, active_cell, entry, true);
            }
        }
        queue_redraw();
        get_viewport()->set_input_as_handled();
        return;
    }
    decimal_input.reset();
    if (target.kind != TargetKind::None && (!right || target.kind == TargetKind::Digit)) {
        if (!press && target_enabled(target.kind)) {
            const auto entry = right || event->is_ctrl_pressed() ? ActionKind::AddNote :
                pencil ? ActionKind::ToggleNote : ActionKind::Enter;
            press = Press{target, pointer, selection_active ? selected : -1, entry, {}, right};
        }
        get_viewport()->set_input_as_handled();
        return;
    }
    if (cell < 0 || press) {
        return;
    }
    std::optional<Action> action;
    const int digit = note_at(cell, pointer);
    if (right || eraser_active) {
        action = Action{ActionKind::EraseAt, cell, digit};
    } else if (event->is_double_click() && digit) {
        action = Action{ActionKind::Promote, cell, digit};
    }
    press = Press{{}, pointer, cell, ActionKind::Enter, action, right};
    const auto& state = session->state();
    if (!action && !tutorial_playing) {
        if (const int value = state.cells[cell].value; value != 0) {
            press->cell_drag = {TargetKind::CellValue, value};
        } else if (digit) {
            press->cell_drag = {TargetKind::CellNote, digit};
        }
    }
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
    const int size = side(board_format());
    const bool enter = key == KEY_ENTER || key == KEY_KP_ENTER;
    const bool ctrl = event->is_ctrl_pressed();
    const bool alt = event->is_alt_pressed();
    if (decimal_input) {
        auto& input = *decimal_input;
        const int digit = physical_digit(key);
        if (enter) {
            const auto completed = input;
            decimal_input.reset();
            if (completed.length > 0 && completed.length <= 2 && completed.value > 0 && completed.value <= size) {
                dispatch(completed.action, selected, completed.value);
            } else if (completed.length) {
                notify_message("BOARD_BAD_NUMBER");
            }
        } else if (key == KEY_BACKSPACE) {
            if (input.length) {
                input.value /= 10;
                --input.length;
            }
        } else if (digit || key == KEY_0 || key == KEY_KP_0) {
            if (input.length < 3) {
                input.value = input.value * 10 + digit;
                ++input.length;
            }
        } else if (key != KEY_CTRL && key != KEY_ALT && key != KEY_SHIFT) {
            decimal_input.reset();
            if (key == KEY_SPACE) {
                pause();
            }
        }
        queue_redraw();
        return;
    }
    if (key == KEY_ESCAPE && press) {
        clear_board_press();
        queue_redraw();
        return;
    }
    if (key == KEY_ESCAPE && eraser_active) {
        eraser_active = false;
        queue_redraw();
        return;
    }
    if (key == KEY_SPACE || key == KEY_ESCAPE) {
        pause();
        return;
    }
    if (size > 9 && enter) {
        clear_board_press();
        selection_active = true;
        decimal_input = DecimalInput{alt ? ActionKind::RemoveNote :
            ctrl ? ActionKind::AddNote : pencil ? ActionKind::ToggleNote : ActionKind::Enter};
        queue_redraw();
        return;
    }
    if (uses_neon_board()) {
        const auto& keys = player_preferences_data.controls.keys;
        const bool home_alternative = key == KEY_HOME && !ctrl && !alt && !event->is_shift_pressed()
            && !event->is_meta_pressed() && std::ranges::find(keys, static_cast<std::uint32_t>(KEY_HOME)) == keys.end();
        const bool default_home = key == KEY_HOME && binding_pressed(Binding::View, event);
        if (binding_pressed(Binding::Center, event) || home_alternative || default_home) {
            neon_board.center();
            return;
        }
        if (binding_pressed(Binding::View, event)) {
            neon_board.reset(player_preferences_data.controls.frontal, neon_board.centers.back().x + 0.46f,
                board_format() == Format::Classic);
            neon_board.update(0, neon_board.centers);
            return;
        }
    }
    if (binding_pressed(Binding::Erase, event)) {
        selection_active = true;
        dispatch(ActionKind::Erase, selected);
        return;
    }
    for (const auto& [binding, target] : {std::pair{Binding::Undo, TargetKind::Undo}, {Binding::Redo, TargetKind::Redo},
            {Binding::Notes, TargetKind::Pencil}, {Binding::Check, TargetKind::Check}, {Binding::Reveal, TargetKind::Reveal}}) {
        if (binding_pressed(binding, event)) {
            if (target == TargetKind::Check || target == TargetKind::Reveal) {
                selection_active = true;
            }
            perform_target(Target{target}, selected);
            queue_redraw();
            return;
        }
    }
    if (alt && physical_digit(key) == 0) {
        return;
    }
    if (const int digit = physical_digit(key)) {
        selection_active = true;
        dispatch(alt ? ActionKind::RemoveNote : ctrl ? ActionKind::AddNote :
            pencil ? ActionKind::ToggleNote : ActionKind::Enter, selected, digit);
        return;
    }
    if (ctrl || alt) {
        return;
    }
    int new_cell = selected;
    switch (key) {
    case KEY_UP: new_cell = selected >= size ? selected - size : selected; break;
    case KEY_DOWN: new_cell = selected < size * (size - 1) ? selected + size : selected; break;
    case KEY_LEFT: new_cell = selected % size > 0 ? selected - 1 : selected; break;
    case KEY_RIGHT: new_cell = selected % size < size - 1 ? selected + 1 : selected; break;
    case KEY_F:
        if (size > 9 && !uses_neon_board()) perform_target(Target{TargetKind::Fit}, selected);
        break;
    case KEY_EQUAL:
    case KEY_KP_ADD:
        if (size > 9 && !uses_neon_board()) {
            zoom_board(game_layout().board_view.get_center(), 1.25f);
            show_selected_cell();
        }
        break;
    case KEY_MINUS:
    case KEY_KP_SUBTRACT:
        if (size > 9 && !uses_neon_board()) {
            zoom_board(game_layout().board_view.get_center(), 0.8f);
            show_selected_cell();
        }
        break;
    case KEY_BACKSPACE:
    case KEY_E:
        if (player_preferences_data.controls.keys[static_cast<std::size_t>(Binding::Erase)] ==
            default_bindings[static_cast<std::size_t>(Binding::Erase)]) {
            selection_active = true;
            dispatch(ActionKind::Erase, selected);
        }
        break;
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
        show_selected_cell();
        hover_value = 0;
        keyboard_value = 0;
    }
    if (key == KEY_UP || key == KEY_DOWN || key == KEY_LEFT || key == KEY_RIGHT) {
        selection_active = true;
    }
    queue_redraw();
}

void GrideliumApp::perform_target(Target target, int cell, ActionKind digit_action, bool mouse_input) {
    if (!target_enabled(target.kind)) {
        return;
    }
    switch (target.kind) {
    case TargetKind::Digit: dispatch(digit_action, cell, target.digit, mouse_input); break;
    case TargetKind::Check: dispatch(ActionKind::Check, cell, 0, mouse_input); break;
    case TargetKind::Reveal: dispatch(ActionKind::Reveal, cell, 0, mouse_input); break;
    case TargetKind::Erase:
        eraser_active = !eraser_active;
        if (eraser_active) {
            pencil = false;
            selection_active = false;
            hover_value = 0;
            keyboard_value = 0;
        }
        play_sound(0);
        break;
    case TargetKind::Number:
    case TargetKind::Pencil: {
        const bool toggle = uses_classic_presentation() || uses_bureau_board() || uses_neon_board();
        const bool next = target.kind == TargetKind::Pencil && (eraser_active || !toggle || !pencil);
        if (pencil != next || eraser_active) {
            eraser_active = false;
            pencil = next;
            play_sound(0);
        }
        break;
    }
    case TargetKind::Undo: dispatch(ActionKind::Undo); break;
    case TargetKind::Redo: dispatch(ActionKind::Redo); break;
    case TargetKind::Pause: pause(); break;
    case TargetKind::Back:
        session->pause(now_ms());
        if (tutorial_playing || !playing_mission_id.empty()) {
            handle_command(static_cast<int>(Command::CampaignMap));
        } else if (persist()) {
            show(Screen::Menu);
        }
        if (screen == Screen::Game) {
            session->resume(now_ms());
        }
        break;
    case TargetKind::Fit:
        board_zoom = 1.0f;
        board_offset = {};
        update_grid_view();
        break;
    default: break;
    }
}

void GrideliumApp::dispatch(ActionKind kind, int cell, int digit, bool mouse_input) {
    dispatch(Action{kind, cell, digit}, mouse_input);
}

void GrideliumApp::dispatch(Action action, bool mouse_input) {
    const auto kind = action.kind;
    const int cell = action.cell;
    if (screen != Screen::Game || !session) {
        return;
    }
    if (tutorial_playing && !tutorial_accepts_action(kind, cell, action.digit)) {
        return;
    }
    if (kind == ActionKind::Undo || kind == ActionKind::Redo) {
        clear_cell_feedback();
    }
    const auto now = now_ms();
    const auto before = cell >= 0 && cell < cells(board_format()) ? session->state().cells[cell] : Cell{};
    const auto outcome = session->apply(action, now);
    if (outcome.feedback == Feedback::None && !outcome.changed) {
        return;
    }
    if (outcome.refusal) {
        refusal = outcome.refusal;
        refusal_until_ms = now + 3200;
    }
    if (outcome.feedback == Feedback::Occupied) {
        effect = outcome.feedback;
        effect_cell = cell;
        blockers = outcome.blockers;
        effect_until_ms = now + 660;
        start_cell_feedback(action, before, outcome, now_ms());
        queue_redraw();
        return;
    }
    if (mouse_input && outcome.changed) {
        selected = cell;
        selection_active = !is_digit_entry(kind) && kind != ActionKind::TransferValue && kind != ActionKind::EraseAt;
        keyboard_value = 0;
    }
    if (press && press->target.kind != TargetKind::None && !target_enabled(press->target.kind)) {
        clear_board_press();
    }
    effect = outcome.feedback;
    effect_cell = cell;
    blockers = outcome.blockers;
    blockers.insert(blockers.end(), outcome.refused_cells.begin(), outcome.refused_cells.end());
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
        const auto visual_start = now_ms();
        effect_until_ms = visual_start + 660;
        if (outcome.incorrect_full || effect == Feedback::IncorrectFull) {
            incorrect_until_ms = visual_start + 2700;
        }
        start_cell_feedback(action, before, outcome, visual_start);
        if (effect == Feedback::Blocked || effect == Feedback::CheckWrong) {
            play_sound(1);
        } else if (outcome.changed) {
            play_sound(0);
        }
    }
    queue_redraw();
}

void GrideliumApp::start_cell_feedback(Action action, Cell before, const ActionResult& result, std::int64_t now) {
    if (action.cell < 0 || action.cell >= cells(board_format())) {
        return;
    }
    auto& visual = cell_feedback[action.cell];
    if (result.feedback == Feedback::Occupied) {
        visual = CellFeedback{CellEffect::Rebound, now, 230, {}, action.digit};
        return;
    }
    if (!result.changed) {
        return;
    }
    visual.reset();
    switch (action.kind) {
    case ActionKind::Erase:
    case ActionKind::EraseAt:
    case ActionKind::RemoveNote:
    case ActionKind::ToggleNote:
    case ActionKind::ClearNotes: {
        const auto& after = session->state().cells[action.cell];
        before.value = before.value != after.value ? before.value : 0;
        before.notes &= ~after.notes;
        if (before.value || before.notes) {
            visual = CellFeedback{CellEffect::Erase, now, 275, before};
        }
        return;
    }
    default: break;
    }
    if (!uses_classic_presentation()) {
        return;
    }
    switch (action.kind) {
    case ActionKind::Enter:
    case ActionKind::Promote:
    case ActionKind::TransferValue:
        visual = CellFeedback{CellEffect::Place, now, 180};
        break;
    case ActionKind::Reveal:
        visual = CellFeedback{CellEffect::Reveal, now, 320};
        break;
    case ActionKind::Check:
        if (result.feedback == Feedback::CheckCorrect || result.feedback == Feedback::CheckWrong) {
            const auto mark = result.feedback == Feedback::CheckCorrect ? CellEffect::CheckCorrect : CellEffect::CheckWrong;
            visual = CellFeedback{mark, now, 280};
        }
        break;
    default: break;
    }
}

void GrideliumApp::clear_cell_feedback() {
    cell_feedback.fill(std::nullopt);
    effect_until_ms = 0;
    incorrect_until_ms = 0;
}

void GrideliumApp::draw_erase_effect(const Cell& erased, const Rect2& square, float progress, bool classic) {
    auto& canvas = *board_canvas;
    const float fade = 1.0f - progress;
    const float step = square.size.x;
    const Color ink(0.22f, 0.15f, 0.10f, fade * fade * 0.66f);
    const Ref<Font> font = classic ? classic_numerals : Ref<Font>{};
    auto dust_area = square;
    const auto shifted = [progress](Rect2 rect) {
        rect.position += Vector2(0.065f, -0.025f) * (rect.size.x * progress);
        return rect;
    };
    if (erased.value) {
        const float digit_scale = classic ? 0.76f : erased.value >= 10 ? 0.54f : 0.60f;
        centered_on(canvas, digit_string(erased.value), shifted(square),
            std::max(1, static_cast<int>(step * digit_scale)), ink, font);
    } else {
        const auto format = board_format();
        for (int digit = 1; digit <= side(format); ++digit) {
            if ((erased.notes & (1u << digit)) == 0) {
                continue;
            }
            const auto slot = note_slot(note_area(square, session->state().puzzle.type), format, digit);
            centered_on(canvas, digit_string(digit), shifted(slot), note_font_size(slot, digit, session->state().puzzle.type), ink, font);
            if (std::has_single_bit(erased.notes)) {
                dust_area = slot;
            }
        }
    }
    constexpr std::array<Vector2, 5> dust{{{0.40f, 0.53f}, {0.52f, 0.42f}, {0.64f, 0.50f},
                                           {0.58f, 0.59f}, {0.72f, 0.41f}}};
    const float unit = std::min(dust_area.size.x, dust_area.size.y);
    for (const auto& offset : dust) {
        const auto drift = Vector2(0.14f + offset.x * 0.12f, -0.09f - offset.y * 0.10f) * progress;
        const auto center = dust_area.position + (offset + drift) * dust_area.size;
        const float radius = unit * (0.013f + 0.021f * progress);
        canvas.draw_circle(center, radius * 1.65f, Color(0.67f, 0.48f, 0.28f, fade * 0.13f), true, -1, true);
        canvas.draw_circle(center, radius, Color(0.38f, 0.30f, 0.21f, fade * 0.34f), true, -1, true);
    }
}

void GrideliumApp::draw_rebound(int digit, const Rect2& square, float progress, bool classic) {
    auto& canvas = *board_canvas;
    const float step = square.size.x;
    const float hop = std::sin(std::numbers::pi_v<float> * progress);
    const float recoil = hop * (1.0f + 0.24f * std::sin(3.0f * std::numbers::pi_v<float> * progress));
    const float alpha = std::min(0.92f, (1.0f - progress) * 1.7f);
    const Vector2 extent = Vector2(0.43f - 0.05f * hop, 0.36f + 0.05f * hop) * step;
    const auto center = square.get_center() + Vector2(0.15f + 0.12f * recoil, -0.14f - 0.13f * recoil) * step;
    const Rect2 chip(center - extent * 0.5f, extent);
    const auto& texture = classic_texture(ClassicArt::Keycap);
    if (classic && texture.is_valid()) {
        canvas.draw_texture_rect(texture, chip, false, Color(1, 1, 1, alpha));
    } else {
        canvas.draw_rect(chip, Color(0.89f, 0.76f, 0.58f, alpha));
        canvas.draw_rect(chip, Color(0.56f, 0.37f, 0.23f, alpha), false, 1);
    }
    centered_on(canvas, digit_string(digit), chip, std::max(1, static_cast<int>(extent.y * 0.68f)),
        Color(0.23f, 0.14f, 0.08f, alpha), classic ? classic_numerals : Ref<Font>{});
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
