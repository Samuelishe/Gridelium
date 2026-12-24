#include "app.hpp"

#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/link_button.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/style_box_texture.hpp>
#include <godot_cpp/classes/system_font.hpp>
#include <godot_cpp/classes/v_box_container.hpp>

#include <algorithm>
#include <cmath>

using namespace godot;

namespace gridelium::presentation {
namespace {

Ref<Texture2D> art(const char* file) {
    return ResourceLoader::get_singleton()->load(String("res://art/") + String(file), "Texture2D");
}

Ref<StyleBoxTexture> bevel(const char* file) {
    Ref<StyleBoxTexture> box;
    box.instantiate();
    box->set_texture(art(file));
    box->set_texture_margin(SIDE_LEFT, 18);
    box->set_texture_margin(SIDE_RIGHT, 18);
    // Центр масштабируется по высоте, фаски сохраняют ширину.
    box->set_content_margin(SIDE_LEFT, 16);
    box->set_content_margin(SIDE_RIGHT, 16);
    box->set_content_margin(SIDE_TOP, 4);
    box->set_content_margin(SIDE_BOTTOM, 4);
    return box;
}

struct MenuGeometry {
    float scale;
    float left;
    float top;
};

MenuGeometry menu_geometry(Vector2 area) {
    const float scale = std::min(area.x / 1672.0f, area.y / 941.0f);
    return {scale, std::max(22.0f, area.x * 0.065f), (area.y - 941.0f * scale) * 0.5f};
}

} // namespace

void GrideliumApp::menu_form() {
    form_frame = memnew(Control);
    form_frame->set_mouse_filter(MOUSE_FILTER_IGNORE);
    form_frame->set_size(get_size());
    add_child(form_frame);
    if (menu_art.is_null()) {
        menu_art = art("menu_walnut.png");
        menu_mark = art("gridelium_mark.svg");
        Ref<SystemFont> font;
        font.instantiate();
        PackedStringArray families;
        families.push_back("Georgia");
        families.push_back("Times New Roman");
        font->set_font_names(families);
        display_font = font;
    }
    menu_title = memnew(Label);
    menu_title->set_text(text("GAME_TITLE"));
    menu_title->add_theme_font_override("font", display_font);
    menu_title->add_theme_color_override("font_color", Color{"f4dfb7"});
    menu_title->add_theme_color_override("font_shadow_color", Color{"301709"});
    menu_title->add_theme_constant_override("shadow_offset_y", 3);
    form_frame->add_child(menu_title);

    greeting = memnew(Label);
    greeting->set_text(text("GREETING") + String(","));
    greeting->add_theme_font_override("font", display_font);
    greeting->add_theme_color_override("font_color", Color{"f0d4a9"});
    form_frame->add_child(greeting);
    player_link = memnew(LinkButton);
    player_link->set_focus_mode(FOCUS_ALL);
    player_link->set_tooltip_text(text("PROFILES"));
    player_link->add_theme_font_override("font", display_font);
    player_link->add_theme_color_override("font_color", Color{"e9965c"});
    player_link->add_theme_color_override("font_hover_color", Color{"ffc58a"});
    player_link->add_theme_color_override("font_focus_color", Color{"ffe2a6"});
    player_link->add_theme_color_override("font_pressed_color", Color{"c27141"});
    form_frame->add_child(player_link);
    if (player_store) {
        const auto& profiles = player_store->profiles();
        const auto active = std::ranges::find(profiles, player_store->active_id(), &Profile::id);
        if (active != profiles.end()) {
            player_link->set_text(String::utf8(active->name.c_str()));
        }
    }
    player_link->connect("pressed", callable_mp(this, &GrideliumApp::handle_command).bind(static_cast<int>(Command::Profiles)));

    const auto wood = bevel("wood.svg");
    const auto hover = bevel("wood_hover.svg");
    const auto pressed = bevel("wood_pressed.svg");
    menu_items.clear();
    const auto entry = [&](const char* key, Command action, bool primary) {
        auto* item = button(form_frame, key, action, primary);
        if (uses_neon_ui()) {
            item->set_clip_text(true);
            item->set_button_icon(neon_action_icon(action));
            item->set_expand_icon(true);
            item->set_icon_alignment(HORIZONTAL_ALIGNMENT_LEFT);
            menu_items.push_back(item);
            return;
        }
        item->add_theme_font_override("font", display_font);
        item->add_theme_stylebox_override("normal", primary ? bevel("brass.svg") : wood);
        item->add_theme_stylebox_override("hover", primary ? bevel("brass_hover.svg") : hover);
        item->add_theme_stylebox_override("pressed", primary ? bevel("brass_pressed.svg") : pressed);
        if (uses_bureau_ui()) {
            const auto finish = primary ? BureauFinish::Nickel : BureauFinish::Steel;
            item->add_theme_font_override("font", bureau_font(true));
            item->add_theme_stylebox_override("normal", bureau_control_style(finish));
            item->add_theme_stylebox_override("hover", bureau_control_style(finish, BureauControl::Hover));
            item->add_theme_stylebox_override("pressed", bureau_control_style(finish, BureauControl::Pressed));
            for (const auto* state : {"font_color", "font_pressed_color", "font_hover_color", "font_focus_color"}) {
                item->add_theme_color_override(state, primary ? Color{"132b41"} : Color{"f6e6c5"});
            }
        }
        item->set_clip_text(true);
        menu_items.push_back(item);
    };
    entry("CAMPAIGN", Command::Campaign, true);
    entry("PLAY", Command::Play, false);
    entry("WORKSHOP", Command::Workshop, false);
    entry("SETTINGS", Command::Settings, false);
    entry("QUIT", Command::Quit, false);

    const auto badge = [&](const char* key, Command command, const char* file) {
        auto* item = button(form_frame, key, command);
        if (uses_neon_ui()) {
            item->set_clip_text(true);
            return item;
        }
        item->set_text("");
        item->set_accessibility_name(text(key));
        item->set_tooltip_text(text(key));
        item->set_button_icon(art(file));
        item->set_expand_icon(true);
        item->set_icon_alignment(HORIZONTAL_ALIGNMENT_CENTER);
        item->set_theme_type_variation("MenuBadge");
        if (uses_bureau_ui()) {
            item->add_theme_stylebox_override("normal", bureau_control_style(BureauFinish::Steel));
            item->add_theme_stylebox_override("hover", bureau_control_style(BureauFinish::Steel, BureauControl::Hover));
            item->add_theme_stylebox_override("pressed", bureau_control_style(BureauFinish::Steel, BureauControl::Pressed));
        }
        return item;
    };
    menu_rankings = badge("RANKINGS", Command::Rankings, "trophy.svg");
    menu_statistics = badge("STATISTICS", Command::Statistics, "statistics.svg");
    layout_menu();
}

void GrideliumApp::layout_menu() {
    const auto [scale, left, top] = menu_geometry(get_size());
    form_frame->set_size(get_size());
    if (uses_neon_ui()) {
        const auto p = classic_paper_layout();
        const auto face = ui_theme->get_default_font();
        menu_title->hide();
        greeting->add_theme_font_override("font", face);
        greeting->add_theme_font_size_override("font_size", p.font(27));
        greeting->add_theme_color_override("font_color", Color{"c9b9d7"});
        player_link->add_theme_font_override("font", face);
        player_link->add_theme_font_size_override("font_size", p.font(27));
        for (const auto* color : {"font_color", "font_hover_color", "font_focus_color", "font_pressed_color"}) {
            player_link->add_theme_color_override(color, Color{"a5dfeb"});
        }
        const float greet = face->get_string_size(greeting->get_text(), HORIZONTAL_ALIGNMENT_LEFT, -1, p.font(27)).x;
        const auto base = p.rect(102, 211, 455, 48);
        place_classic_paper_control(greeting, Rect2(base.position, Vector2(greet + 7 * p.scale, base.size.y)));
        place_classic_paper_control(player_link, Rect2(base.position + Vector2(greet + 7 * p.scale, 0),
            Vector2(base.size.x - greet - 7 * p.scale, base.size.y)));
        player_link->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
        for (std::size_t index = 0; index < menu_items.size(); ++index) {
            auto* item = menu_items[index];
            item->set_text_alignment(HORIZONTAL_ALIGNMENT_LEFT);
            item->add_theme_font_size_override("font_size", p.font(31));
            item->add_theme_constant_override("icon_max_width", p.font(29));
            item->add_theme_constant_override("h_separation", p.font(22));
            item->set_custom_minimum_size({0, 0});
            place_classic_paper_control(item, p.rect(109, 303 + 82 * index, 449, index == 0 ? 76 : 66));
        }
        for (auto* item : {menu_rankings, menu_statistics}) {
            const auto text_width = face->get_string_size(item->get_text(), HORIZONTAL_ALIGNMENT_LEFT, -1, p.font(23)).x;
            const float available = 216 * p.scale - 33;
            const int font_size = static_cast<int>(p.font(23) * std::min(1.0f, available / std::max(1.0f, text_width)));
            item->add_theme_font_size_override("font_size", font_size);
            item->set_custom_minimum_size({0, 0});
        }
        place_classic_paper_control(menu_rankings, p.rect(109, 752, 216, 64));
        place_classic_paper_control(menu_statistics, p.rect(342, 752, 216, 64));
        queue_redraw();
        return;
    }
    if (uses_bureau_ui()) {
        const auto p = classic_paper_layout();
        const auto face = bureau_font(true);
        menu_title->add_theme_font_override("font", face);
        menu_title->add_theme_font_size_override("font_size", p.font(96));
        place_classic_paper_control(menu_title, p.rect(832, 179, 612, 116));
        const auto font = p.font(36);
        greeting->add_theme_font_override("font", face);
        player_link->add_theme_font_override("font", face);
        greeting->add_theme_font_size_override("font_size", font);
        player_link->add_theme_font_size_override("font_size", font);
        player_link->add_theme_color_override("font_color", Color{"88e0ec"});
        const float width = face->get_string_size(greeting->get_text(), HORIZONTAL_ALIGNMENT_LEFT, -1, font).x / p.scale;
        place_classic_paper_control(greeting, p.rect(835, 309, width + 6, 52));
        place_classic_paper_control(player_link, p.rect(846 + width, 309, 505 - width, 52));
        player_link->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
        for (std::size_t index = 0; index < menu_items.size(); ++index) {
            auto* button = menu_items[index];
            button->set_custom_minimum_size({0, 0});
            place_classic_paper_control(button, p.rect(145, 264 + 93 * index, 320, 76));
            fit_bureau_button(button, p.font(index == 2 ? 30 : 37));
        }
        place_classic_paper_control(menu_rankings, p.rect(178, 741, 112, 75));
        place_classic_paper_control(menu_statistics, p.rect(321, 741, 112, 75));
        queue_redraw();
        return;
    }
    const auto at = [=](float x, float y) { return Vector2(left + x * scale, top + y * scale); };
    menu_title->add_theme_font_size_override("font_size", std::lround(99 * scale));
    menu_title->set_position(at(104, 45));
    const int greeting_size = std::lround(34 * scale);
    greeting->add_theme_font_size_override("font_size", greeting_size);
    player_link->add_theme_font_size_override("font_size", greeting_size);
    const auto greeting_extent = display_font->get_string_size(
        greeting->get_text(), HORIZONTAL_ALIGNMENT_LEFT, -1, greeting_size);
    player_link->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
    const float name_width = std::min(292 * scale, display_font->get_string_size(
        player_link->get_text(), HORIZONTAL_ALIGNMENT_LEFT, -1, greeting_size).x + 4);
    const float center = at(260, 0).x;
    const float start = center - (greeting_extent.x + name_width + 9 * scale) / 2;
    greeting->set_position({start, at(0, 211).y});
    greeting->set_size(greeting_extent);
    player_link->set_position({start + greeting_extent.x + 9 * scale, at(0, 211).y});
    player_link->set_size({name_width, greeting_extent.y});

    constexpr std::array ys{283, 373, 460, 568, 649};
    for (std::size_t index = 0; index < menu_items.size(); ++index) {
        auto* item = menu_items[index];
        item->add_theme_font_size_override("font_size", std::lround((index == 0 ? 40 : 36) * scale));
        item->set_custom_minimum_size({0, 0});
        item->set_position(at(23, ys[index]));
        item->set_size(Vector2(474, index == 0 ? 78 : 70) * scale);
    }
    menu_rankings->set_custom_minimum_size({0, 0});
    menu_statistics->set_custom_minimum_size({0, 0});
    menu_rankings->set_position(at(106, 746));
    menu_statistics->set_position(at(280, 746));
    menu_rankings->set_size(Vector2(132, 116) * scale);
    menu_statistics->set_size(Vector2(132, 116) * scale);
    queue_redraw();
}

void GrideliumApp::draw_menu() {
    if (uses_neon_ui()) {
        const auto p = classic_paper_layout();
        draw_neon_illustration(p.rect(331, 56, 1383, 922));
        if (neon_wordmark.is_null()) {
            neon_wordmark = art("neon/wordmark.svg");
        }
        if (neon_wordmark.is_valid()) {
            draw_texture_rect(neon_wordmark, p.rect(99, 80, 503, 71), false);
        }
        classic_fitted_text(chapter_name(campaign::Theme::Neon).to_upper(), p.rect(102, 165, 450, 38), p.font(29),
            Color{"c3a0dd"}, ui_theme->get_default_font(), HORIZONTAL_ALIGNMENT_LEFT);
        const auto baseline = p.rect(102, 274, 456, 0);
        draw_line(baseline.position, baseline.get_end(), Color{"674d80"}, std::max(1.0f, p.scale), true);
        return;
    }
    if (uses_bureau_ui()) {
        draw_classic_paper(bureau_art(BureauArt::Setup));
        const auto p = classic_paper_layout();
        const auto plate = p.rect(258, 11, 1156, 68);
        bureau_sprite(BureauArt::Header, plate);
        bureau_header(chapter_name(campaign::Theme::Blueprint), 349, 976);
        if (menu_mark.is_valid()) {
            draw_texture_rect(menu_mark, p.rect(701, 199, 91, 91), false, Color{"bedfe4"});
        }
        bureau_sprite(BureauArt::MenuHero, p.rect(621, 381, 906, 447), Color(0.88f, 0.97f, 1.0f, 0.93f));
        return;
    }
    const auto window = get_size();
    const auto [scale, left, top] = menu_geometry(window);
    if (menu_art.is_valid()) {
        const auto source = menu_art->get_size();
        const float cover = std::max(window.x / source.x, window.y / source.y);
        const auto extent = source * cover;
        // На высоких окнах сохраняем стол под меню и отодвигаем обрезку вправо.
        const Vector2 origin((window.x - extent.x) * 0.18f, (window.y - extent.y) * 0.46f);
        draw_texture_rect(menu_art, Rect2(origin, extent), false);
        if (window.x / std::max(1.0f, window.y) < 1.67f) {
            const float shade = std::clamp((1.67f - window.x / window.y) * 1.6f, 0.0f, 0.4f);
            draw_rect(Rect2({}, window), Color(0.09f, 0.04f, 0.025f, shade));
        }
    }
    if (menu_mark.is_valid()) {
        draw_texture_rect(menu_mark, Rect2(left - 4 * scale, top + 70 * scale, 88 * scale, 88 * scale), false);
    }
    const auto center = Vector2(left + 260 * scale, top + 185 * scale);
    for (int i = 0; i < 2; ++i) {
        const float direction = i == 0 ? -1.0f : 1.0f;
        for (int segment = 0; segment < 8; ++segment) {
            const auto start = center + Vector2(direction * (8 + segment * 29) * scale, 0);
            draw_line(start, start + Vector2(direction * 29 * scale, 0),
                      Color(0.76f, 0.54f, 0.29f, 0.78f - segment * 0.088f), 1.0f, true);
        }
    }
    const float half = 6 * scale;
    draw_colored_polygon(PackedVector2Array({center + Vector2(0, -half), center + Vector2(half, 0),
        center + Vector2(0, half), center - Vector2(half, 0)}), Color{"d6a064"});
}

void GrideliumApp::build_navigation() {
    if (screen == Screen::Menu || screen == Screen::Game || classic_map || classic_preparation || classic_victory ||
        classic_record_book || player_journal ||
        (screen == Screen::Profiles && loaded_profile_id.empty())) {
        return;
    }
    navigation = memnew(Control);
    navigation->set_mouse_filter(MOUSE_FILTER_IGNORE);
    navigation->set_position({22, 18});
    add_child(navigation);
    const auto add = [&](const char* title, Command command, const char* icon, float x) {
        auto* item = button(navigation, title, command);
        item->set_text("");
        item->set_accessibility_name(text(title));
        item->set_tooltip_text(text(title));
        item->set_button_icon(art(icon));
        item->set_icon_alignment(HORIZONTAL_ALIGNMENT_CENTER);
        item->set_expand_icon(true);
        item->set_theme_type_variation("CompactButton");
        item->set_custom_minimum_size({44, 40});
        item->set_position({x, 0});
        item->set_size({44, 40});
    };
    add("BACK", Command::Back, "back.svg", 0);
    add("MENU", Command::Home, "home.svg", 50);
}

void GrideliumApp::go_home() {
    if (screen == Screen::BookEdit || screen == Screen::BookPreview) {
        resolve_book_close([this] { show(Screen::Menu); });
        return;
    }
    if (screen == Screen::Workshop) {
        if (quick_job) quick_job->worker.request_stop();
        quick_update_due.reset();
    }
    if (generation) generation->worker.request_stop();
    if ((tutorial_playing || !playing_mission_id.empty()) && !return_to_campaign_map()) {
        return;
    }
    if (persist()) {
        show(loaded_profile_id.empty() ? Screen::Profiles : Screen::Menu);
    }
}

void GrideliumApp::navigate_back() {
    switch (screen) {
    case Screen::Menu: return;
    case Screen::Game: pause(); return;
    case Screen::Pause: resume(); return;
    case Screen::Victory:
        if (!playing_mission_id.empty()) {
            if (return_to_campaign_map()) show(Screen::Missions);
        } else {
            go_home();
        }
        return;
    case Screen::Mission:
        if (generation) generation->worker.request_stop();
        show(Screen::Missions);
        return;
    case Screen::Missions:
        if (generation && classic_map) generation->worker.request_stop();
        show(Screen::Chapters);
        return;
    case Screen::Rankings:
        if (ranking_from_mission) show(ranking_return);
        else go_home();
        return;
    case Screen::Workshop:
        handle_workshop_command(Command::WorkshopBack);
        return;
    case Screen::BookLibrary:
        if (renaming_book) {
            renaming_book = false;
            show(Screen::BookLibrary);
        } else {
            show(Screen::WorkshopHome);
        }
        return;
    case Screen::BookEdit: close_book_editor(); return;
    case Screen::BookPreview: show(Screen::BookEdit); return;
    case Screen::Profiles:
        if (loaded_profile_id.empty()) return;
        if (profile_name_action) manage_profile(Command::ProfileCancelName);
        else go_home();
        return;
    default: go_home(); return;
    }
}

} // namespace gridelium::presentation
