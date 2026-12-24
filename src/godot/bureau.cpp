#include "app.hpp"

#include "../core/killer.hpp"

#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/classes/system_font.hpp>

#include <algorithm>
#include <cmath>

using namespace godot;

namespace gridelium::presentation {
namespace {

const Color paper = Color::hex(0xf6e5c5ff);
const Color ink = Color::hex(0x10263aff);
const Color brass = Color::hex(0xccad78ff);
const Color cyan = Color::hex(0x6ce9f2ff);
const Color green = Color::hex(0x32774cff);

String number(std::int64_t value) { return String::num_int64(value); }
String time(std::int64_t milliseconds) {
    const auto seconds = milliseconds / 1000;
    return number(seconds / 60).pad_zeros(2) + ":" + number(seconds % 60).pad_zeros(2);
}

Rect2 fit(const Rect2& box, const Ref<Texture2D>& image) {
    const auto native = image->get_size();
    const auto size = native * std::min(box.size.x / native.x, box.size.y / native.y);
    return Rect2(box.get_center() - size * 0.5f, size);
}

} // namespace

campaign::Theme GrideliumApp::ui_theme_context() const {
    if (screen == Screen::Game && uses_neon_board()) {
        return campaign::Theme::Neon;
    }
    if (screen == Screen::Rankings) {
        return ranking_theme;
    }
    if (screen == Screen::Mission || screen == Screen::Missions) {
        const auto* chapter = campaign::find_chapter(selected_chapter_id);
        return chapter ? chapter->theme : shell_theme;
    }
    if ((screen == Screen::Victory || screen == Screen::Pause) && !playing_mission_id.empty()) {
        const auto* chapter = campaign::chapter_for(playing_mission_id);
        return chapter ? chapter->theme : shell_theme;
    }
    return shell_theme;
}

bool GrideliumApp::uses_bureau_ui() const {
    return ui_theme_context() == campaign::Theme::Blueprint;
}

bool GrideliumApp::uses_bureau_board() const {
    return session && board_theme == campaign::Theme::Blueprint && board_format() == Format::Classic;
}

const Ref<Texture2D>& GrideliumApp::bureau_art(BureauArt kind) {
    static constexpr std::array files{"board.png", "map.png", "setup.png", "victory.png", "records.png", "journal.png",
        "file.svg", "drawing.svg", "draft_mark.svg", "bronze.png", "silver.png", "gold.png", "platinum.png",
        "pencil.png", "eraser.png", "loupe.png", "caliper.png", "nameplate.svg", "preset.png", "menu_hero.png"};
    static_assert(files.size() == static_cast<std::size_t>(BureauArt::Count));
    const auto index = static_cast<std::size_t>(kind);
    auto& asset = bureau_textures[index];
    if (asset.is_null()) {
        asset = ResourceLoader::get_singleton()->load(String("res://art/bureau/") + files[index], "Texture2D");
    }
    return asset;
}

Ref<Font> GrideliumApp::bureau_font(bool bold) {
    auto& face = bureau_fonts[bold];
    if (face.is_null()) {
        Ref<SystemFont> font;
        font.instantiate();
        font->set_font_names(PackedStringArray({"Bahnschrift", "Segoe UI", "Arial"}));
        font->set_font_weight(bold ? 700 : 500);
        face = font;
    }
    return face;
}

const Ref<StyleBox>& GrideliumApp::bureau_control_style(BureauFinish finish, BureauControl state) {
    constexpr auto state_count = static_cast<std::size_t>(BureauControl::Count);
    auto& result = bureau_control_styles[static_cast<std::size_t>(finish) * state_count + static_cast<std::size_t>(state)];
    if (result.is_null()) {
        Ref<BureauButtonStyle> style;
        style.instantiate();
        style->configure(finish, state);
        result = style;
    }
    return result;
}

void GrideliumApp::fit_bureau_button(Button* button, int preferred) {
    const auto style = button->get_theme_stylebox("normal");
    const float width = button->get_size().x - style->get_margin(SIDE_LEFT) - style->get_margin(SIDE_RIGHT);
    const auto face = button->get_theme_font("font");
    const float measured = face->get_string_size(button->get_text(), HORIZONTAL_ALIGNMENT_LEFT, -1, preferred).x;
    const int fitted = width > 0 && measured > width ? std::max(1, static_cast<int>(preferred * width / measured)) : preferred;
    button->add_theme_font_size_override("font_size", fitted);
}

void GrideliumApp::bureau_sprite(BureauArt asset, const Rect2& box, Color tint) {
    const auto& image = bureau_art(asset);
    if (image.is_null() || box.size.x < 1 || box.size.y < 1) return;
    if (asset != BureauArt::Header) {
        const bool preserve = asset == BureauArt::Preset || asset == BureauArt::MenuHero || asset == BureauArt::DraftMark;
        draw_texture_rect(image, preserve ? fit(box, image) : box, false, tint);
        return;
    }
    // У непропорционально широких панелей меняется длина середины, но не форма торцов и крепежа.
    const auto native = image->get_size();
    const Vector2 border(36, 26);
    const float scale = std::min(box.size.y / native.y, box.size.x / (3 * border.x));
    const Vector2 corner = border * scale;
    const std::array source_x{0.0f, border.x, native.x - border.x, native.x};
    const std::array source_y{0.0f, border.y, native.y - border.y, native.y};
    const std::array target_x{0.0f, corner.x, box.size.x - corner.x, box.size.x};
    const std::array target_y{0.0f, corner.y, box.size.y - corner.y, box.size.y};
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col) {
            const Rect2 source(source_x[col], source_y[row],
                source_x[col + 1] - source_x[col], source_y[row + 1] - source_y[row]);
            const Rect2 target(box.position + Vector2(target_x[col], target_y[row]),
                Vector2(target_x[col + 1] - target_x[col], target_y[row + 1] - target_y[row]));
            draw_texture_rect_region(image, target, source, tint);
        }
    }
}

void GrideliumApp::bureau_header(const String& title, float x, float width) {
    const auto p = classic_paper_layout();
    classic_fitted_text(title.to_upper(), p.rect(x, 9, width, 60), p.font(42), paper, bureau_font(true));
}

void GrideliumApp::bureau_drawing(const Rect2& box, bool light) {
    const auto tint = light ? Color(1, 1, 1, 0.86f) : Color(0.14f, 0.36f, 0.50f, 0.82f);
    const auto& drawing = bureau_art(BureauArt::Drawing);
    if (drawing.is_valid()) draw_texture_rect(drawing, fit(box, drawing), false, tint);
}

const Ref<Texture2D>& GrideliumApp::chapter_medal(campaign::Theme theme, campaign::Medal medal) {
    if (theme == campaign::Theme::Neon) {
        return neon_medal(medal);
    }
    if (theme == campaign::Theme::Blueprint) {
        return bureau_art(static_cast<BureauArt>(static_cast<int>(BureauArt::Bronze) + static_cast<int>(medal)));
    }
    return classic_medal_texture(medal);
}

GrideliumApp::GameLayout GrideliumApp::bureau_game_layout() const {
    const auto p = classic_paper_layout();
    const auto grid = p.rect(443, 139, 621, 621);
    return {grid, grid, p.rect(1146, 203, 294, 540), p.scale};
}

Rect2 GrideliumApp::bureau_target_rect(TargetKind kind, int digit) const {
    const auto p = classic_paper_layout();
    if (kind == TargetKind::Digit && digit >= 1 && digit <= 9) {
        const int i = digit - 1;
        return p.rect(1172 + 85 * (i % 3), 234 + 99 * (i / 3), 78, 80);
    }
    switch (kind) {
    case TargetKind::Back: return p.rect(213, 11, 86, 58);
    case TargetKind::Pause: return p.rect(1414, 11, 67, 58);
    case TargetKind::Pencil: return p.rect(120, 799, 345, 114);
    case TargetKind::Erase: return p.rect(473, 799, 216, 114);
    case TargetKind::Check: return p.rect(697, 799, 246, 114);
    case TargetKind::Reveal: return p.rect(950, 799, 300, 114);
    case TargetKind::Undo: return p.rect(1302, 814, 86, 73);
    case TargetKind::Redo: return p.rect(1394, 814, 86, 73);
    default: return {};
    }
}

void GrideliumApp::draw_bureau_board() {
    const auto p = classic_paper_layout();
    const auto& state = session->state();
    const auto& puzzle = state.puzzle;
    const auto& grid = bureau_game_layout().board;
    const auto say = [&](const String& value, Rect2 box, int size, Color color) {
        classic_fitted_text(value, box, p.font(size), color, bureau_font(true));
    };
    bureau_sprite(BureauArt::Header, p.rect(191, 1, 1308, 79));
    const auto* mission = campaign::find_mission(playing_mission_id);
    say(mission ? chapter_name(campaign::Theme::Blueprint).to_upper() : text("JOURNAL_FREE").to_upper(),
        p.rect(313, 8, 478, 59), 36, paper);
    if (mission) say(mission_name(mission->number), p.rect(793, 8, 215, 59), 30, paper);
    say(playing_preset ? campaign_preset_name(*playing_preset) : difficulty_name(puzzle.difficulty),
        p.rect(1013, 8, 190, 59), 28, paper);
    const auto clock = p.rect(1223, 8, 181, 59);
    fill_panel(clock, Color{"090f18"}, brass, p.font(6));
    const auto clock_text = time(session->elapsed_ms(now_ms()));
    const float slot = 159.0f / std::max<std::int64_t>(1, clock_text.length());
    for (int i = 0; i < clock_text.length(); ++i) {
        const auto box = p.rect(1234 + slot * i, 14, slot - 2, 44);
        fill_panel(box, Color{"202d3c"}, Color{"3e5668"}, p.font(3));
        say(clock_text.substr(i, 1), box, 38, paper);
    }
    const auto key = [&](TargetKind kind, int digit, const String& label) {
        const auto box = bureau_target_rect(kind, digit);
        const bool hover = box.has_point(pointer);
        const bool down = hover && press && press->target.kind == kind && press->target.digit == digit &&
            press->gesture == Gesture::Click;
        const bool numeric = kind == TargetKind::Digit;
        const bool active = (kind == TargetKind::Pencil && pencil) || (kind == TargetKind::Erase && eraser_active);
        const auto status = !target_enabled(kind) ? BureauControl::Disabled : down ? BureauControl::Pressed :
            active ? BureauControl::Selected : hover ? BureauControl::Hover : BureauControl::Normal;
        draw_style_box(bureau_control_style(numeric ? BureauFinish::Nickel : BureauFinish::Steel, status), box);
        if (numeric) {
            number_glyphs.draw(*this, campaign::Theme::Blueprint, digit, box, ink, NumberGlyphs::Role::Key);
        } else {
            say(label, box.grow(-5 * p.scale), 31, status == BureauControl::Disabled ? Color{"909da6"} : paper);
        }
    };
    key(TargetKind::Back, 0, String::utf8("←"));
    key(TargetKind::Pause, 0, String::utf8("Ⅱ"));
    key(TargetKind::Undo, 0, String::utf8("↶"));
    key(TargetKind::Redo, 0, String::utf8("↷"));
    fill_panel(grid.grow(5 * p.scale), Color{"081726"}, paper, p.font(3));
    fill_panel(p.rect(1147, 207, 295, 359), Color{"263442"}, brass, p.font(9));
    for (int digit = 1; digit <= 9; ++digit) key(TargetKind::Digit, digit, number(digit));

    const auto type_label = p.rect(237, 195, 183, 87);
    draw_rect(type_label, Color(0.04f, 0.15f, 0.25f, 0.55f));
    draw_rect(type_label, Color{"71879b"}, false, 1.0f);
    const auto type = puzzle_type_name(puzzle.type);
    const auto word = type.rfind(" ");
    if (word > 0) {
        say(type.substr(0, word), p.rect(244, 206, 169, 32), 29, paper);
        say(type.substr(word + 1), p.rect(244, 239, 169, 32), 29, paper);
    } else {
        say(type, type_label.grow(-4), 28, paper);
    }
    bureau_drawing(p.rect(244, 329, 164, 145), true);
    bureau_drawing(p.rect(259, 519, 132, 125), true);
    const int cage = cage_index(puzzle, selected);
    if (cage >= 0) {
        const auto& group = puzzle.cages[cage];
        int entered = 0;
        for (int cell : group.cells) entered += state.cells[cell].value;
        constexpr std::array fields{"BUREAU_CAGE_TOTAL", "BUREAU_CAGE_ENTERED", "BUREAU_CAGE_LEFT"};
        const std::array values{group.sum, entered, group.sum - entered};
        fill_panel(p.rect(1147, 588, 295, 152), Color{"10263b"}, paper, 2);
        for (int index = 0; index < 3; ++index) {
            const float y = 590 + index * 49.0f;
            const auto line = p.rect(1152, y + 48, 284, 0);
            if (index < 2) draw_line(line.position, line.get_end(), Color{"7594a6"});
            classic_fitted_text(text(fields[index]), p.rect(1164, y, 192, 47), p.font(27), paper, bureau_font(),
                                HORIZONTAL_ALIGNMENT_LEFT);
            say(number(values[index]), p.rect(1352, y, 71, 47), 34, index == 2 ? cyan : paper);
        }
    }
    const auto tool = [&](TargetKind kind, BureauArt asset, const char* title, int uses = -2) {
        const auto box = bureau_target_rect(kind, 0);
        const bool active = (kind == TargetKind::Pencil && pencil) || (kind == TargetKind::Erase && eraser_active);
        const bool hover = box.has_point(pointer);
        if (active || hover) fill_panel(box, Color(0.2f, 0.52f, 0.65f, 0.20f), active ? cyan : brass, 5);
        const auto& item = bureau_art(asset);
        const auto icon = Rect2(box.position + Vector2(12, 0) * p.scale, Vector2(box.size.x - 24 * p.scale, 77 * p.scale));
        if (item.is_valid()) draw_texture_rect(item, fit(icon, item), false,
            target_enabled(kind) ? Color(1, 1, 1) : Color(0.73f, 0.76f, 0.79f, 0.72f));
        const auto suffix = uses == -2 ? String{} : String("  ") + (uses < 0 ? String::utf8("∞") : number(uses));
        say(text(title).to_upper() + suffix, Rect2(box.position + Vector2(4, 78) * p.scale,
            Vector2(box.size.x - 8 * p.scale, 34 * p.scale)), 25,
            target_enabled(kind) ? paper : Color{"b0b7bc"});
    };
    for (const float x : {467.0f, 693.0f, 946.0f, 1271.0f}) {
        const auto divider = p.rect(x, 813, 0, 86);
        draw_line(divider.position, divider.get_end(), Color{"6e8394"}, std::max(1.0f, p.scale), true);
    }
    tool(TargetKind::Pencil, BureauArt::Pencil, "CLASSIC_NOTES");
    tool(TargetKind::Erase, BureauArt::Eraser, "ERASE");
    tool(TargetKind::Check, BureauArt::Loupe, "CLASSIC_CHECK",
        state.assist.checks < 0 ? -1 : std::max(0, state.assist.checks - state.checks_used));
    tool(TargetKind::Reveal, BureauArt::Caliper, "CLASSIC_REVEAL",
        state.assist.reveals < 0 ? -1 : std::max(0, state.assist.reveals - state.reveals_used));
    if (!refusal_text().is_empty()) {
        const auto notice = p.rect(135, 661, 278, 86);
        fill_panel(notice, Color{"15293e"}, brass, 3);
        draw_refusal(notice.grow(-4), p.font(24), paper);
    } else if (message_key || incorrect_until_ms > now_ms()) {
        const auto notice = p.rect(238, 677, 175, 76);
        fill_panel(notice, Color{"15293e"}, brass, 3);
        say(text(message_key ? message_key : "INCORRECT"), notice.grow(-4), 20, paper);
    }
}

void GrideliumApp::draw_bureau_map() {
    draw_classic_paper(bureau_art(BureauArt::Map));
    const auto p = classic_paper_layout();
    const auto& view = *classic_map;
    const auto& picked = view.tiles[view.selected];
    const auto say = [&](const String& title, float x, float y, float w, float h, int font, Color color) {
        classic_fitted_text(title, p.rect(x, y, w, h), p.font(font), color, bureau_font(true));
    };
    bureau_header(chapter_name(campaign::Theme::Blueprint), 435, 575);
    say(number(view.completed) + " / " + number(view.tiles.size()) + "   " + text("CLASSIC_MISSIONS_CLEARED"), 1014, 15, 218, 49, 27, paper);
    say(number(view.points) + " / " + number(view.maximum) + "   " + text("CLASSIC_CHAPTER_POINTS"), 1238, 15, 300, 49, 25, paper);
    if (view.archived) {
        say(text("BUREAU_ARCHIVED_COUNT").replace("{count}", number(view.archived)), 1004, 68, 539, 32, 23, paper);
    }
    for (int row = 0; row < 4; ++row) {
        const auto box = p.rect(143, 223 + row * 170, 159, 54);
        draw_rect(box, brass, false, 1.6f * p.scale);
        say(text("BUREAU_SET").replace("{number}", number(row + 1)), 147, 225 + row * 170, 152, 49, 27, paper);
    }
    for (const auto& tile : view.tiles) {
        const auto box = tile.button->get_rect();
        const auto tint = !tile.available ? Color{"b7ac9c"} : tile.button->is_pressed() ? Color{"9ed6d8"} :
            tile.button->is_hovered() ? Color{"dbf1e8"} : Color{"ffffff"};
        bureau_sprite(BureauArt::File, box, tint);
        if (&tile == &picked) draw_rect(box.grow(-3 * p.scale), cyan, false, std::max(2.0f, 3 * p.scale));
        if (tile.button->has_focus()) draw_rect(box.grow(-8 * p.scale), ink, false, 1);
        const auto label = [&](float x, float y, float w, float h) {
            return Rect2(box.position + box.size * Vector2(x, y), box.size * Vector2(w, h));
        };
        classic_fitted_text(number(tile.mission->number).pad_zeros(2), label(0.08f, 0.15f, 0.34f, 0.28f),
            p.font(35), ink, bureau_font(true));
        bureau_sprite(BureauArt::DraftMark, label(0.25f, 0.38f, 0.50f, 0.40f));
        if (!tile.available) {
            const auto& icon = classic_map_texture(ClassicMapArt::Lock);
            if (icon.is_valid()) draw_texture_rect(icon, label(0.72f, 0.18f, 0.17f, 0.20f), false, ink);
        }
        if (tile.best) {
            const auto& medal = chapter_medal(campaign::Theme::Blueprint, campaign::medal_for_points(*tile.best));
            if (medal.is_valid()) draw_texture_rect(medal, fit(label(0.70f, 0.16f, 0.23f, 0.30f), medal), false);
            classic_fitted_text(number(*tile.best), label(0.51f, 0.74f, 0.39f, 0.15f), p.font(24), ink, bureau_font(true));
        }
        if (tile.archived_points) {
            classic_fitted_text(text("BUREAU_ARCHIVE_SHORT"), label(0.10f, 0.74f, 0.44f, 0.15f),
                p.font(19), ink, bureau_font(true));
        }
        if (tile.active) draw_circle(label(0.84f, 0.54f, 0, 0).position, 7 * p.scale, Color{"168d9f"}, true, -1, true);
    }
    say(mission_name(picked.mission->number), 1180, 187, 384, 88, 58, ink);
    say(text(picked.active ? "MISSION_IN_PROGRESS" : picked.best ? "CLASSIC_MISSION_COMPLETED" :
        picked.available ? "MISSION_AVAILABLE" : "MISSION_LOCKED"), 1184, 286, 375, 48, 34, ink);
    say(puzzle_type_name(PuzzleType::Killer), 1184, 343, 375, 45, 32, ink);
    if (picked.archived_points) {
        say(text("BUREAU_ARCHIVED_BEST").replace("{points}", number(*picked.archived_points)), 1184, 387, 375, 34, 23, ink);
    }
    if (picked.available) {
        bureau_drawing(p.rect(1252, 417, 230, 139), false);
        if (picked.best) say(text("MISSION_BEST").replace("{points}", number(*picked.best)), 1195, 547, 354, 50, 26, ink);
    }
}

void GrideliumApp::draw_bureau_preparation() {
    draw_classic_paper(bureau_art(BureauArt::Setup));
    const auto p = classic_paper_layout();
    const auto& v = *classic_preparation;
    const auto say = [&](const String& title, float x, float y, float width, float height, int font, Color color) {
        classic_fitted_text(title, p.rect(x, y, width, height), p.font(font), color, bureau_font(true));
    };
    bureau_sprite(BureauArt::Header, p.rect(243, 1, 1213, 77));
    bureau_header(chapter_name(campaign::Theme::Blueprint), 443, 980);
    say(mission_name(v.mission->number), 141, 191, 331, 78, 56, ink);
    say(puzzle_type_name(PuzzleType::Killer), 141, 282, 334, 65, 34, ink);
    bureau_drawing(p.rect(169, 372, 270, 175), false);
    if (v.best) {
        const auto& medal = chapter_medal(campaign::Theme::Blueprint, campaign::medal_for_points(v.best->points));
        if (medal.is_valid()) draw_texture_rect(medal, fit(p.rect(347, 601, 110, 93), medal), false);
        say(text("AWARD_BEST"), 137, 550, 322, 43, 26, ink);
        say(number(v.best->points), 143, 603, 200, 63, 49, ink);
    } else {
        say(text("PREPARATION_NO_RESULT"), 132, 552, 346, 58, 28, ink);
    }
    if (v.archived_points) {
        say(text("BUREAU_ARCHIVED_BEST").replace("{points}", number(*v.archived_points)), 128, 659, 353, 32, 23, ink);
    }
    if (v.saved_preset) {
        say(text("MISSION_SAVED_PRESET").replace("{preset}", campaign_preset_name(*v.saved_preset)), 128, 695, 353, 40, 27, ink);
        const auto saved_rules = v.saved_type == PuzzleType::Classic ? text("BUREAU_LEGACY") : puzzle_type_name(v.saved_type);
        say(saved_rules + String::utf8(" · ") + v.saved_time, 128, 740, 353, 38, 24, ink);
    }
    say(text("PREPARATION_TITLE"), 584, 145, 885, 68, 57, paper);
    for (std::size_t index = 0; index < v.cards.size(); ++index) {
        const auto preset = campaign::presets[index];
        const bool chosen = preset == selected_campaign_preset;
        const auto& card = v.cards[index];
        const float x = 565 + 243 * index;
        const float y = 247 - 4 * card.hover + 4 * card.press;
        const Rect2 box = p.rect(x, y, 228, 351);
        bureau_sprite(BureauArt::Preset, box, chosen ? Color{"f1faff"} : Color{"ffffff"});
        if (chosen) {
            const auto& plate_image = bureau_art(BureauArt::Preset);
            const auto rim = (plate_image.is_valid() ? fit(box, plate_image) : box).grow(-7 * p.scale);
            Ref<StyleBoxFlat> selection;
            selection.instantiate();
            selection->set_draw_center(false);
            selection->set_corner_radius_all(p.font(12));
            selection->set_border_width_all(std::max(1, static_cast<int>(std::lround(p.scale * 2))));
            selection->set_border_color(Color{"5dc9df"});
            draw_style_box(selection, rim);
        }
        const int maximum = campaign::preset_maximum(preset);
        const auto& medal = chapter_medal(campaign::Theme::Blueprint, campaign::medal_for_points(maximum));
        if (medal.is_valid()) draw_texture_rect(medal, fit(p.rect(x + 34, y + 30, 160, 153), medal), false, Color(1, 1, 1, 0.88f));
        say(campaign_preset_name(preset), x + 14, y + 181, 200, 63, 35, ink);
        say(text("BUREAU_PRESET_MAX"), x + 15, y + 244, 198, 37, 23, ink);
        say(number(maximum), x + 16, y + 278, 196, 55, 47, ink);
    }
    const auto setup = campaign::setup(*v.mission, selected_campaign_preset);
    const auto status = p.rect(602, 622, 860, 65);
    fill_panel(status, Color{"122b43"}, brass, p.font(5));
    say(campaign_puzzle_description(setup.difficulty), 617, 627, 400, 54, 32, paper);
    say(text("PREPARATION_HELP").replace("{assistance}", assistance_name(setup.assistance)), 1041, 627, 405, 54, 32, paper);
}

void GrideliumApp::draw_bureau_victory() {
    draw_classic_paper(bureau_art(BureauArt::Victory));
    const auto p = classic_paper_layout();
    const auto& v = *classic_victory;
    const auto say = [&](const String& title, float x, float y, float width, float height, int font, Color color) {
        classic_fitted_text(title, p.rect(x, y, width, height), p.font(font), color, bureau_font(true));
    };
    bureau_header(chapter_name(campaign::Theme::Blueprint));
    say(text("BUREAU_PROTOCOL").to_upper(), 584, 195, 864, 37, 28, ink);
    const auto* mission = campaign::find_mission(playing_mission_id);
    const auto title = mission ? mission_name(mission->number) + String::utf8(" · ") + text("VICTORY") : text("VICTORY");
    say(title, 543, 233, 962, 65, 49, ink);
    if (!mission_result) {
        say(text("MISSION_UNSAVED"), 546, 359, 940, 55, 37, ink);
        return;
    }
    const auto& record = *mission_result;
    const auto& medal = chapter_medal(campaign::Theme::Blueprint, campaign::medal_for_points(record.points));
    if (medal.is_valid()) draw_texture_rect(medal, fit(p.rect(174, 306, 288, 345), medal), false);
    say(puzzle_type_name(record.type), 610, 304, 810, 52, 35, ink);
    const float tick = v.started_ms ? std::clamp((now_ms() - v.started_ms) / 620.0f, 0.0f, 1.0f) : 1.0f;
    const float shown = 1.0f - (1.0f - tick) * (1.0f - tick);
    const auto stamp = p.rect(533, 383, 254, 106);
    const float offset = (1 - shown) * 11 * p.scale;
    draw_rect(Rect2(stamp.position - Vector2(0, offset), stamp.size), Color(green.r, green.g, green.b, shown), false, 3 * p.scale);
    say(text("BUREAU_ACCEPTED"), 541, 389 - offset / p.scale, 238, 83, 35, green);
    bureau_sprite(BureauArt::Header, p.rect(797, 361, 373, 148));
    say(text("AWARD_ATTEMPT_POINTS"), 818, 372, 331, 46, 31, paper);
    say(number(static_cast<int>(std::lround(record.points * shown))) + " / " + number(campaign::preset_maximum(record.preset)),
        812, 415, 339, 74, 59, paper);
    say(text("MISSION_CAMPAIGN_GAIN").replace("{points}", number(mission_score_gain)), 1180, 365, 327, 62, 30, ink);
    if (v.new_best) say(text("MISSION_NEW_RECORD"), 1180, 433, 327, 57, 28, green);
    const std::array values{campaign_preset_name(record.preset), time(record.elapsed_ms),
        number(record.checks_used), number(record.reveals_used)};
    constexpr std::array keys{"RECORD_PRESET", "TIME", "RECORD_CHECKS", "RECORD_REVEALS"};
    for (std::size_t index = 0; index < keys.size(); ++index) {
        const float x = 538 + index * 244;
        draw_rect(p.rect(x, 534, 242, 94), ink, false, 1);
        say(text(keys[index]), x + 7, 539, 228, 39, 27, ink);
        say(values[index], x + 7, 573, 228, 53, 38, ink);
    }
    say(campaign_puzzle_description(record.difficulty), 540, 632, 480, 37, 25, ink);
    if (v.chapter_points) {
        const int start = std::max(0, *v.chapter_points - mission_score_gain);
        const int points = start + static_cast<int>(std::lround((*v.chapter_points - start) * shown));
        say(text("AWARD_CHAPTER_PROGRESS"), 535, 672, 283, 47, 28, ink);
        const auto bar = p.rect(838, 686, 448, 23);
        fill_panel(bar, ink, brass, 5);
        if (points > 0 && v.chapter_maximum > 0) {
            draw_rect(Rect2(bar.position, Vector2(bar.size.x * points / v.chapter_maximum, bar.size.y)), Color{"3bbed1"});
        }
        say(number(points) + " / " + number(v.chapter_maximum), 1302, 671, 206, 49, 33, ink);
    }
}

} // namespace gridelium::presentation
