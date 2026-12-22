#include "app.hpp"

#include <godot_cpp/classes/audio_stream_player.hpp>
#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/center_container.hpp>
#include <godot_cpp/classes/check_button.hpp>
#include <godot_cpp/classes/color_rect.hpp>
#include <godot_cpp/classes/display_server.hpp>
#include <godot_cpp/classes/file_dialog.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/option_button.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/panel_container.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/scroll_container.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/classes/text_server.hpp>
#include <godot_cpp/classes/translation_server.hpp>
#include <godot_cpp/classes/v_box_container.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <exception>
#include <iterator>
#include <random>
#include <string>
#include <string_view>
#include <utility>

using namespace godot;

namespace gridelium::presentation {
namespace {

const Color paper = Color::hex(0xefe8d8ff);
const Color quiet = Color::hex(0xa6b9b6ff);
const Color teal = Color::hex(0x96d2b7ff);
const Color ink = Color::hex(0x142a28ff);
const Color border = Color::hex(0x416064ff);

const std::array<Vector2i, 6> window_sizes{{
    {960, 540}, {1024, 576}, {1280, 720}, {1440, 900}, {1600, 900}, {1920, 1080}
}};

Ref<StyleBoxFlat> style(Color base, Color line, int width = 1) {
    Ref<StyleBoxFlat> box;
    box.instantiate();
    box->set_bg_color(base);
    box->set_border_color(line);
    box->set_border_width_all(width);
    box->set_corner_radius_all(8);
    box->set_content_margin(SIDE_LEFT, 15);
    box->set_content_margin(SIDE_RIGHT, 15);
    box->set_content_margin(SIDE_TOP, 7);
    box->set_content_margin(SIDE_BOTTOM, 7);
    return box;
}

Ref<StyleBoxFlat> scroll_style(Color color) {
    Ref<StyleBoxFlat> box;
    box.instantiate();
    box->set_bg_color(color);
    box->set_corner_radius_all(5);
    box->set_content_margin(SIDE_LEFT, 5);
    box->set_content_margin(SIDE_RIGHT, 5);
    return box;
}

template<typename Integer>
std::optional<Integer> parse_integer(const String& value) {
    const CharString bytes = value.strip_edges().utf8();
    std::string_view source(bytes.get_data(), static_cast<std::size_t>(bytes.length()));
    Integer number{};
    auto [end, error] = std::from_chars(source.data(), source.data() + source.size(), number);
    if (error != std::errc{} || end != source.data() + source.size()) {
        return std::nullopt;
    }
    return number;
}

std::filesystem::path native_path(const String& path) {
    const CharString bytes = path.utf8();
    return std::filesystem::path(std::u8string(bytes.get_data(), bytes.get_data() + bytes.length()));
}

String label_path(const std::filesystem::path& path) {
    const auto bytes = path.u8string();
    return String::utf8(reinterpret_cast<const char*>(bytes.data()), static_cast<std::int64_t>(bytes.size()));
}

String time_text(std::int64_t duration_ms) {
    const auto seconds = duration_ms / 1000;
    const String minutes = String::num_int64(seconds / 60).pad_zeros(2);
    return minutes + String(":") + String::num_int64(seconds % 60).pad_zeros(2);
}

std::uint64_t random_seed(std::int64_t now) {
    const auto clock_seed = static_cast<std::uint64_t>(std::chrono::system_clock::now().time_since_epoch().count())
        ^ static_cast<std::uint64_t>(now);
    try {
        std::random_device device;
        return (static_cast<std::uint64_t>(device()) << 32) ^ device() ^ clock_seed;
    } catch (const std::exception&) {
        return clock_seed;
    }
}

} // namespace

void GrideliumApp::_bind_methods() {}

std::int64_t GrideliumApp::now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

String GrideliumApp::text(const char* key) const {
    return TranslationServer::get_singleton()->translate(StringName(key));
}

String GrideliumApp::assistance_name(AssistPreset selected_preset) const {
    constexpr std::array keys{"NONE", "LOW", "NORMAL", "HIGH", "CUSTOM"};
    const auto id = static_cast<std::size_t>(selected_preset);
    return id < keys.size() ? text(keys[id]) : String{};
}

String GrideliumApp::difficulty_name(Difficulty difficulty) const {
    constexpr std::array keys{"EASY", "MEDIUM", "HARD", "VERY_HARD"};
    const auto id = static_cast<std::size_t>(difficulty);
    return id < keys.size() ? text(keys[id]) : String{};
}

void GrideliumApp::create_theme() {
    ui_theme.instantiate();
    ui_theme->set_default_font_size(20);
    for (const auto& control : {StringName("Button"), StringName("OptionButton"), StringName("CheckButton")}) {
        ui_theme->set_stylebox("normal", control, style(Color{"183137"}, border));
        ui_theme->set_stylebox("hover", control, style(Color{"284b4d"}, teal));
        ui_theme->set_stylebox("pressed", control, style(Color{"294e49"}, teal));
        ui_theme->set_stylebox("disabled", control, style(Color{"11262a"}, Color{"2c4547"}));
        ui_theme->set_stylebox("focus", control, style(Color(0, 0, 0, 0), teal, 2));
        ui_theme->set_color("font_color", control, paper);
        ui_theme->set_color("font_hover_color", control, paper);
        ui_theme->set_color("font_pressed_color", control, paper);
        ui_theme->set_color("font_disabled_color", control, quiet.darkened(0.3f));
    }
    ui_theme->set_stylebox("normal", "LineEdit", style(Color{"102327"}, border));
    ui_theme->set_stylebox("focus", "LineEdit", style(Color(0, 0, 0, 0), teal, 2));
    ui_theme->set_color("font_color", "LineEdit", paper);
    ui_theme->set_color("caret_color", "LineEdit", teal);
    ui_theme->set_stylebox("panel", "PopupMenu", style(Color{"172c31"}, border));
    ui_theme->set_stylebox("hover", "PopupMenu", style(Color{"315752"}, teal));
    ui_theme->set_color("font_color", "PopupMenu", paper);
    ui_theme->set_color("font_hover_color", "PopupMenu", paper);
    ui_theme->set_constant("v_separation", "PopupMenu", 9);
    ui_theme->set_stylebox("scroll", "VScrollBar", scroll_style(Color{"142b30"}));
    ui_theme->set_stylebox("grabber", "VScrollBar", scroll_style(Color{"5d8782"}));
    ui_theme->set_stylebox("grabber_highlight", "VScrollBar", scroll_style(Color{"7fae9f"}));
    ui_theme->set_stylebox("grabber_pressed", "VScrollBar", scroll_style(teal));
    ui_theme->set_constant("scrollbar_h_separation", "ScrollContainer", 10);
    set_theme(ui_theme);
}

void GrideliumApp::_ready() {
    get_tree()->set_auto_accept_quit(false);
    get_window()->connect("close_requested", callable_mp(this, &GrideliumApp::close_requested));
    get_window()->connect("focus_exited", callable_mp(this, &GrideliumApp::pause));
    get_window()->set_min_size(Vector2i(820, 500));
    set_mouse_filter(MOUSE_FILTER_IGNORE);
    const char* load_error = nullptr;
    auto root = data_root();
    auto* os = OS::get_singleton();
    const bool isolate_requested = os->get_cmdline_user_args().has("--isolated-data");
    if (os->has_feature("editor") || isolate_requested) {
        const String isolated = os->get_environment("GRIDELIUM_DEV_DATA_DIR");
        if (!isolated.is_empty()) {
            auto path = native_path(isolated);
            if (path.is_absolute()) {
                root = std::move(path);
            } else {
                root = std::unexpected(std::make_error_code(std::errc::invalid_argument));
            }
        } else if (isolate_requested) {
            root = std::unexpected(std::make_error_code(std::errc::invalid_argument));
        }
    }
    if (!root) {
        load_error = "DATA_ERROR";
    } else if (auto opened = Profiles::open(*root)) {
        player_store.emplace(std::move(*opened));
        const auto display = player_store->global_preferences();
        settings.display = display.display;
        settings.width = display.width;
        settings.height = display.height;
        if (!player_store->active_id().empty()) {
            const auto preferences = player_store->player_preferences();
            auto attempt = player_store->load_attempt();
            if (preferences && attempt) {
                apply_profile(*preferences, std::move(*attempt));
            } else {
                load_error = "DATA_ERROR";
            }
        }
    } else {
        load_error = opened.error() == std::errc::device_or_resource_busy ? "PROFILE_BUSY" : "DATA_ERROR";
    }
    change_language();
    create_theme();
    audio = memnew(AudioStreamPlayer);
    add_child(audio);
    show(player_store && !player_store->active_id().empty() && !load_error ? Screen::Menu : Screen::Profiles);
    if (settings.display != DisplayMode::Windowed || settings.width != 1280 || settings.height != 720) {
        apply_display(settings);
    }
    if (load_error) {
        notify_message(load_error);
    }
}

void GrideliumApp::_notification(int what) {
    if (what == NOTIFICATION_RESIZED && form_frame) {
        layout_changed();
    }
    if (what == NOTIFICATION_APPLICATION_FOCUS_OUT) {
        pause();
    }
}

void GrideliumApp::_process(double) {
    if (pause_ui_pending) {
        present_pause();
    }
    if (generation) {
        collect_generation();
    }
    if (print_requested) {
        print_requested = false;
        print_preview();
    }
    const auto now = now_ms();
    if (display_restore) {
        if (now >= confirm_until_ms) {
            decline();
        } else {
            update_confirmation_countdown(now);
        }
    }
    if (message_until_ms > 0 && now >= message_until_ms) {
        if (status) {
            status->set_text("");
        }
        message_key = nullptr;
        message_until_ms = 0;
    }
    if (screen == Screen::Game) {
        if (get_window()->get_mode() == Window::MODE_MINIMIZED || !get_window()->has_focus()) {
            pause();
            return;
        }
        if (now >= next_background_save_ms) {
            persist();
            next_background_save_ms = now + 15000;
        }
        queue_redraw();
    }
}

VBoxContainer* GrideliumApp::new_column(float width, bool centered, bool fixed_actions) {
    auto* frame = memnew(VBoxContainer);
    frame->add_theme_constant_override("separation", 10);
    frame->set_mouse_filter(MOUSE_FILTER_IGNORE);
    add_child(frame);

    auto* scroll = memnew(ScrollContainer);
    scroll->set_horizontal_scroll_mode(ScrollContainer::SCROLL_MODE_DISABLED);
    scroll->set_vertical_scroll_mode(ScrollContainer::SCROLL_MODE_RESERVE);
    scroll->set_follow_focus(true);
    scroll->set_v_size_flags(Control::SIZE_EXPAND_FILL);
    frame->add_child(scroll);
    form_frame = frame;
    form_width = width;
    form_centered = centered;
    auto* result = memnew(VBoxContainer);
    result->set_h_size_flags(Control::SIZE_EXPAND_FILL);
    result->add_theme_constant_override("separation", 8);
    scroll->add_child(result);
    form_actions = nullptr;
    if (fixed_actions) {
        form_actions = memnew(VBoxContainer);
        form_actions->add_theme_constant_override("separation", 8);
        frame->add_child(form_actions);
    }
    layout_changed();
    return result;
}

void GrideliumApp::layout_changed() {
    if (!form_frame) {
        return;
    }
    const auto window = get_size();
    const float available = screen == Screen::Workshop ? window.x * 0.46f : window.x - 96.0f;
    const float width = std::min(form_width, available);
    const float left = form_centered ? (window.x - width) * 0.5f : std::max(48.0f, (window.x - 1088.0f) * 0.5f);
    const float menu_scale = std::clamp(window.y / 720.0f, 0.70f, 1.0f);
    const float top = screen == Screen::Menu ? 270.0f * menu_scale : 112.0f;
    form_frame->set_position(Vector2(left, top));
    form_frame->set_size(Vector2(width, std::max(100.0f, window.y - top - 40.0f)));
    queue_redraw();
}

Label* GrideliumApp::label(VBoxContainer* parent, const String& title, int size, bool subdued) {
    auto* node = memnew(Label);
    node->set_text(title);
    node->add_theme_font_size_override("font_size", size);
    node->add_theme_color_override("font_color", subdued ? quiet : paper);
    node->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
    parent->add_child(node);
    return node;
}

Button* GrideliumApp::action_button(Control* parent, const char* key, bool primary) {
    auto* node = memnew(Button);
    node->set_text(text(key));
    node->set_custom_minimum_size(Vector2(0, 43));
    node->set_h_size_flags(Control::SIZE_EXPAND_FILL);
    node->set_default_cursor_shape(Control::CURSOR_POINTING_HAND);
    if (primary) {
        node->add_theme_stylebox_override("normal", style(teal, teal));
        node->add_theme_stylebox_override("hover", style(Color{"bce9cb"}, Color{"bce9cb"}));
        node->add_theme_stylebox_override("pressed", style(Color{"7bbb9d"}, Color{"7bbb9d"}));
        node->add_theme_color_override("font_color", ink);
        node->add_theme_color_override("font_hover_color", ink);
        node->add_theme_color_override("font_pressed_color", ink);
        node->add_theme_color_override("font_focus_color", ink);
    }
    parent->add_child(node);
    return node;
}

Button* GrideliumApp::button(Control* parent, const char* key, Command command, bool primary) {
    auto* node = action_button(parent, key, primary);
    node->connect("pressed", callable_mp(this, &GrideliumApp::handle_command).bind(static_cast<int>(command)));
    return node;
}

OptionButton* GrideliumApp::options(VBoxContainer* parent, const char* caption) {
    const auto title = text(caption);
    label(parent, title, 15, true);
    auto* node = memnew(OptionButton);
    node->set_accessibility_name(title);
    node->set_custom_minimum_size(Vector2(0, 40));
    node->set_default_cursor_shape(Control::CURSOR_POINTING_HAND);
    parent->add_child(node);
    return node;
}

CheckButton* GrideliumApp::toggle(VBoxContainer* parent, const char* key, bool checked) {
    auto* node = memnew(CheckButton);
    node->set_text(text(key));
    node->set_pressed_no_signal(checked);
    node->set_custom_minimum_size(Vector2(0, 36));
    node->set_default_cursor_shape(Control::CURSOR_POINTING_HAND);
    parent->add_child(node);
    return node;
}

LineEdit* GrideliumApp::field(VBoxContainer* parent, const char* caption, const String& value, int max_size) {
    const auto title = text(caption);
    label(parent, title, 14, true);
    auto* node = memnew(LineEdit);
    node->set_accessibility_name(title);
    node->set_max_length(max_size);
    node->set_text(value);
    node->set_custom_minimum_size(Vector2(0, 37));
    parent->add_child(node);
    return node;
}

void GrideliumApp::show(Screen next) {
    if (form_frame) {
        remove_child(form_frame);
        form_frame->queue_free();
        form_frame = nullptr;
    }
    column = nullptr;
    form_actions = nullptr;
    status = nullptr;
    message_key = nullptr;
    message_until_ms = 0;
    press.reset();
    hover_value = 0;
    keyboard_value = 0;
    screen = next;
    switch (screen) {
    case Screen::Menu: {
        column = new_column(400);
        auto* players = button(column, "PROFILES", Command::Profiles);
        if (player_store) {
            const auto& all = player_store->profiles();
            const auto active = std::find_if(all.begin(), all.end(), [this](const auto& player) {
                return player.id == player_store->active_id();
            });
            if (active != all.end()) {
                players->set_text(text("PROFILE_ACTIVE") + String("  /  ") + String::utf8(active->name.c_str()));
                players->set_clip_text(true);
            }
        }
        Button* first = nullptr;
        if (session && !session->won() && playing_mission_id.empty() && !tutorial_playing) {
            first = button(column, "CONTINUE", Command::Continue, true);
        }
        auto* campaign = button(column, "CAMPAIGN", Command::Campaign, first == nullptr);
        auto* modes = memnew(HBoxContainer);
        modes->add_theme_constant_override("separation", 8);
        column->add_child(modes);
        button(modes, "PLAY", Command::Play);
        button(modes, "RANKINGS", Command::Rankings);
        button(column, "WORKSHOP", Command::Workshop);
        auto* player_actions = memnew(HBoxContainer);
        player_actions->add_theme_constant_override("separation", 8);
        column->add_child(player_actions);
        button(player_actions, "STATISTICS", Command::Statistics);
        button(player_actions, "SETTINGS", Command::Settings);
        auto* links = memnew(HBoxContainer);
        links->add_theme_constant_override("separation", 8);
        column->add_child(links);
        for (const auto& pair : {std::pair{"ABOUT", Command::About}, std::pair{"QUIT", Command::Quit}}) {
            auto* item = memnew(Button);
            item->set_text(text(pair.first));
            item->set_h_size_flags(Control::SIZE_EXPAND_FILL);
            item->set_custom_minimum_size(Vector2(0, 42));
            item->connect("pressed", callable_mp(this, &GrideliumApp::handle_command).bind(static_cast<int>(pair.second)));
            links->add_child(item);
        }
        (first ? first : campaign)->grab_focus();
        break;
    }
    case Screen::Setup:
    case Screen::Workshop:
        setup_form(screen == Screen::Workshop);
        break;
    case Screen::Settings:
        settings_form();
        break;
    case Screen::Profiles:
        profiles_form();
        break;
    case Screen::Statistics:
        statistics_form();
        break;
    case Screen::CampaignIntro: campaign_intro(); break;
    case Screen::Chapters: chapters_form(); break;
    case Screen::Missions: missions_form(); break;
    case Screen::Mission: mission_form(); break;
    case Screen::Rankings: rankings_form(); break;
    case Screen::Pause:
        column = new_column(360, true);
        label(column, text("PAUSED"), 48);
        button(column, "RESUME", Command::Resume, true)->grab_focus();
        if (!tutorial_playing) {
            button(column, "COPY_CODE", Command::CopyCode);
        }
        if (tutorial_playing || !playing_mission_id.empty()) {
            button(column, "CAMPAIGN_MAP", Command::CampaignMap);
        } else {
            button(column, "MENU", Command::Menu);
        }
        break;
    case Screen::Victory: {
        if (!playing_mission_id.empty()) {
            campaign_victory();
            break;
        }
        column = new_column(525, true);
        label(column, text("VICTORY"), 43);
        const auto& state = session->state();
        label(column, text("TIME") + "   " + time_text(session->elapsed_ms(now_ms())), 27);
        label(column, text("DIFFICULTY") + "   " + difficulty_name(state.puzzle.difficulty), 20, true);
        label(column, text("ASSISTANCE") + "   " + assistance_name(state.preset), 20, true);
        label(column, text("CHECKS_USED") + "   " + String::num_int64(state.checks_used), 20, true);
        label(column, text("REVEALS_USED") + "   " + String::num_int64(state.reveals_used), 20, true);
        button(column, "COPY_CODE", Command::CopyCode);
        button(column, "PLAY", Command::Play, true)->grab_focus();
        button(column, "MENU", Command::Menu);
        break;
    }
    case Screen::About:
        column = new_column(440);
        label(column, text("TECH_BUILD"), 24);
        label(column, text("LICENSE"), 18, true);
        button(column, "MENU", Command::Menu, true)->grab_focus();
        break;
    case Screen::Game:
        next_background_save_ms = now_ms() + 15000;
        break;
    }
    if (column) {
        status = label(form_actions ? form_actions : column, "", 16, true);
    }
    queue_redraw();
}

void GrideliumApp::setup_form(bool workshop) {
    column = new_column(420, false, true);
    difficulty_option = options(column, "DIFFICULTY");
    for (int index = 0; index < 3; ++index) {
        difficulty_option->add_item(difficulty_name(static_cast<Difficulty>(index)));
    }
    if (workshop) {
        if (print_puzzle) {
            difficulty_option->select(static_cast<int>(print_puzzle->difficulty));
        }
        paper_answer = toggle(column, "INCLUDE_ANSWER", print_answer);
        paper_answer->connect("toggled", callable_mp(this, &GrideliumApp::choose_answer));
        paper_page_option = options(column, "PAGE");
        paper_page_option->connect("item_selected", callable_mp(this, &GrideliumApp::select_print_page));
        advanced_toggle = toggle(column, "ADVANCED", workshop_advanced);
        advanced = memnew(VBoxContainer);
        advanced->add_theme_constant_override("separation", 8);
        column->add_child(advanced);
        seed_field = field(advanced, "PUZZLE_CODE", workshop_code, 20);
        seed_field->set_placeholder("91823");
        label(advanced, text("CODE_HELP"), 14, true);
        refresh_advanced(workshop_advanced);
        advanced_toggle->connect("toggled", callable_mp(this, &GrideliumApp::refresh_advanced));
        if (print_puzzle) {
            const auto code = std::to_string(print_puzzle->seed);
            label(column, text("CURRENT_CODE") + "  " + String::utf8(code.c_str()), 16, true);
            button(column, "COPY_CODE", Command::CopyCode);
        }
        button(form_actions, print_puzzle ? "REGENERATE" : "GENERATE", Command::Generate, true);
        auto* output = memnew(HBoxContainer);
        output->add_theme_constant_override("separation", 8);
        form_actions->add_child(output);
        export_button = button(output, "EXPORT", Command::Export);
        print_button = button(output, "PRINT", Command::Print);
        update_print_preview();
    } else {
        difficulty_option->select(static_cast<int>(player_preferences_data.difficulty));
        assistance_option = options(column, "ASSISTANCE");
        for (int index = 0; index <= static_cast<int>(AssistPreset::Custom); ++index) {
            assistance_option->add_item(assistance_name(static_cast<AssistPreset>(index)));
        }
        const auto selected_preset = player_preferences_data.preset;
        assistance_option->select(static_cast<int>(selected_preset));
        advanced_toggle = toggle(column, "ADVANCED", selected_preset == AssistPreset::Custom);
        advanced = memnew(VBoxContainer);
        advanced->add_theme_constant_override("separation", 8);
        column->add_child(advanced);
        seed_field = field(advanced, "PUZZLE_CODE", "", 20);
        seed_field->set_placeholder("91823");
        label(advanced, text("CODE_HELP"), 14, true);
        block_toggle = toggle(advanced, "BLOCK", false);
        highlight_toggle = toggle(advanced, "HIGHLIGHT", false);
        check_mode_option = options(advanced, "CHECKS");
        reveal_mode_option = options(advanced, "REVEALS");
        for (const auto* key : {"TOOL_OFF", "TOOL_LIMITED", "TOOL_UNLIMITED"}) {
            check_mode_option->add_item(text(key));
            reveal_mode_option->add_item(text(key));
        }
        check_limit = field(advanced, "CHECK_COUNT", "1", 3);
        reveal_limit = field(advanced, "REVEAL_COUNT", "1", 3);
        set_assist_controls(selected_preset == AssistPreset::Custom ? player_preferences_data.assist : preset(selected_preset));
        refresh_advanced(advanced_toggle->is_pressed());
        assistance_option->connect("item_selected", callable_mp(this, &GrideliumApp::update_preset));
        advanced_toggle->connect("toggled", callable_mp(this, &GrideliumApp::refresh_advanced));
        const auto mark_custom = callable_mp(this, &GrideliumApp::mark_custom_assist).unbind(1);
        block_toggle->connect("toggled", mark_custom);
        highlight_toggle->connect("toggled", mark_custom);
        check_mode_option->connect("item_selected", mark_custom);
        reveal_mode_option->connect("item_selected", mark_custom);
        check_limit->connect("text_changed", mark_custom);
        reveal_limit->connect("text_changed", mark_custom);
        free_theme_form();
        auto* starts = memnew(HBoxContainer);
        starts->add_theme_constant_override("separation", 8);
        form_actions->add_child(starts);
        button(starts, "START", Command::Generate, true);
        button(starts, "RANDOM", Command::Random);
    }
    button(form_actions, "MENU", Command::Menu);
    difficulty_option->grab_focus();
}

void GrideliumApp::settings_form() {
    column = new_column(440, false, true);
    display_option = options(column, "WINDOW_MODE");
    for (const auto* key : {"WINDOWED", "FULLSCREEN", "BORDERLESS"}) {
        display_option->add_item(text(key));
    }
    display_option->select(static_cast<int>(settings.display));
    resolution_fields = memnew(VBoxContainer);
    resolution_fields->add_theme_constant_override("separation", 8);
    column->add_child(resolution_fields);
    resolution_option = options(resolution_fields, "RESOLUTION");
    for (std::size_t i = 0; i < window_sizes.size(); ++i) {
        const auto& size = window_sizes[i];
        resolution_option->add_item(String::num_int64(size.x) + String::utf8(" × ") + String::num_int64(size.y));
        if (size.x == settings.width && size.y == settings.height) {
            resolution_option->select(static_cast<int>(i));
        }
    }
    update_resolution_visibility(display_option->get_selected());
    display_option->connect("item_selected", callable_mp(this, &GrideliumApp::update_resolution_visibility));
    language_option = options(column, "LANGUAGE");
    language_option->add_item(text("LANG_RU"));
    language_option->add_item(text("LANG_EN"));
    language_option->select(settings.russian ? 0 : 1);
    panel_option = options(column, "PANEL_MODE");
    panel_option->add_item(text("PANEL_CLICK"));
    panel_option->add_item(text("PANEL_DRAG"));
    panel_option->select(settings.drag_digits ? 1 : 0);
    sound_option = toggle(column, "SOUND", settings.sound);
    button(column, "OPEN_DATA", Command::OpenData);
    auto* actions = memnew(HBoxContainer);
    actions->add_theme_constant_override("separation", 8);
    form_actions->add_child(actions);
    button(actions, "MENU", Command::Menu);
    button(actions, "SAVE_SETTINGS", Command::SaveSettings, true);
    display_option->grab_focus();
}

void GrideliumApp::update_resolution_visibility(int mode) {
    resolution_fields->set_visible(mode == static_cast<int>(DisplayMode::Windowed));
}

void GrideliumApp::refresh_advanced(bool toggled) {
    advanced->set_visible(toggled);
    if (screen == Screen::Workshop) {
        workshop_advanced = toggled;
    }
}

void GrideliumApp::update_preset(int index) {
    const auto current = static_cast<AssistPreset>(index);
    if (current == AssistPreset::Custom) {
        advanced_toggle->set_pressed_no_signal(true);
        refresh_advanced(true);
        return;
    }
    set_assist_controls(preset(current));
}

void GrideliumApp::set_assist_controls(const Assist& policy) {
    block_toggle->set_pressed_no_signal(policy.block_conflicts);
    highlight_toggle->set_pressed_no_signal(policy.highlight);
    check_mode_option->select(policy.checks < 0 ? 2 : policy.checks == 0 ? 0 : 1);
    reveal_mode_option->select(policy.reveals < 0 ? 2 : policy.reveals == 0 ? 0 : 1);
    check_limit->set_text(String::num_int64(policy.checks > 0 ? policy.checks : 3));
    reveal_limit->set_text(String::num_int64(policy.reveals > 0 ? policy.reveals : 1));
    update_limit_fields();
}

void GrideliumApp::update_limit_fields() {
    check_limit->set_editable(check_mode_option->get_selected() == 1);
    reveal_limit->set_editable(reveal_mode_option->get_selected() == 1);
}

void GrideliumApp::mark_custom_assist() {
    assistance_option->select(static_cast<int>(AssistPreset::Custom));
    update_limit_fields();
}

void GrideliumApp::notify_message(const char* key) {
    message_key = key;
    message_until_ms = now_ms() + 6500;
    if (status) {
        status->set_text(text(key));
    } else {
        UtilityFunctions::printerr("[Gridelium] ", text(key));
    }
}

void GrideliumApp::handle_command(int raw_command) {
    if (confirmation || file_dialog) {
        return;
    }
    const auto command = static_cast<Command>(raw_command);
    if (handle_campaign_command(command)) {
        return;
    }
    switch (command) {
    case Command::Play: show(Screen::Setup); break;
    case Command::Continue: resume(); break;
    case Command::Workshop: show(Screen::Workshop); break;
    case Command::Settings: show(Screen::Settings); break;
    case Command::About: show(Screen::About); break;
    case Command::Profiles:
        profile_name_action.reset();
        chosen_profile_id.clear();
        show(Screen::Profiles);
        break;
    case Command::Statistics:
        difficulty_filter = 0;
        assistance_filter = 0;
        show(Screen::Statistics);
        break;
    case Command::ProfileCreate:
    case Command::ProfileRename:
    case Command::ProfileDelete:
    case Command::ProfileUse:
    case Command::ProfileSaveName:
    case Command::ProfileCancelName:
        manage_profile(static_cast<Command>(raw_command));
        break;
    case Command::CopyCode:
        copy_puzzle_code();
        break;
    case Command::Quit: close_requested(); break;
    case Command::Menu:
        if (generation) {
            generation->worker.request_stop();
        }
        if ((tutorial_playing || !playing_mission_id.empty()) && !return_to_campaign_map()) {
            break;
        }
        show(player_store && !player_store->active_id().empty() ? Screen::Menu : Screen::Profiles);
        persist();
        break;
    case Command::Generate: request_puzzle(false, screen == Screen::Workshop); break;
    case Command::Random: request_puzzle(true, false); break;
    case Command::Resume: resume(); break;
    case Command::SaveSettings: save_preferences(); break;
    case Command::OpenData: {
        std::error_code error;
        if (player_store) {
            std::filesystem::create_directories(player_store->root(), error);
        }
        if (!player_store || error || OS::get_singleton()->shell_open(label_path(player_store->root())) != OK) {
            notify_message("DATA_ERROR");
        }
        break;
    }
    case Command::Export:
        if (generation || document.pages.empty() || file_dialog) {
            break;
        }
        file_dialog = memnew(FileDialog);
        file_dialog->set_title(text("EXPORT"));
        file_dialog->set_file_mode(FileDialog::FILE_MODE_SAVE_FILE);
        file_dialog->set_access(FileDialog::ACCESS_FILESYSTEM);
        file_dialog->set_use_native_dialog(true);
        file_dialog->add_filter("*.pdf", "PDF");
        if (player_store) {
            file_dialog->set_current_dir(label_path(player_store->root()));
        }
        file_dialog->set_current_file("Gridelium.pdf");
        add_child(file_dialog);
        file_dialog->connect("file_selected", callable_mp(this, &GrideliumApp::export_selected));
        file_dialog->connect("canceled", callable_mp(this, &GrideliumApp::export_selected).bind(String{}));
        file_dialog->popup_centered_ratio(0.70);
        break;
    case Command::Print:
        print_requested = true;
        break;
    default: break;
    }
}

void GrideliumApp::request_puzzle(bool random, bool workshop) {
    if (generation || confirmation) {
        return;
    }
    std::uint64_t seed = random_seed(now_ms());
    const String requested_code = seed_field->get_text().strip_edges();
    if (workshop) {
        workshop_code = requested_code;
    }
    if (!random && !requested_code.is_empty()) {
        auto seed_value = parse_integer<std::uint64_t>(requested_code);
        if (!seed_value) {
            notify_message("BAD_CODE");
            return;
        }
        seed = *seed_value;
    }
    const auto difficulty = static_cast<Difficulty>(
        random ? seed % static_cast<std::uint64_t>(difficulty_option->get_item_count()) : difficulty_option->get_selected());
    auto initial_preset = workshop ? AssistPreset::None : static_cast<AssistPreset>(assistance_option->get_selected());
    auto policy = preset(initial_preset);
    if (!workshop && initial_preset == AssistPreset::Custom) {
        const auto limit = [](const OptionButton* mode, const LineEdit* count) -> std::optional<int> {
            if (mode->get_selected() == 0) {
                return 0;
            }
            if (mode->get_selected() == 2) {
                return -1;
            }
            const auto value = parse_integer<int>(count->get_text());
            return value && *value >= 0 && *value <= 999 ? value : std::nullopt;
        };
        const auto checks = limit(check_mode_option, check_limit);
        const auto reveals = limit(reveal_mode_option, reveal_limit);
        if (!checks || !reveals) {
            notify_message("BAD_LIMIT");
            return;
        }
        policy = Assist{block_toggle->is_pressed(), highlight_toggle->is_pressed(), *checks, *reveals};
    }
    generate_puzzle(difficulty, seed, policy, initial_preset, workshop);
}

void GrideliumApp::generate_puzzle(Difficulty difficulty, std::uint64_t seed, Assist assist, AssistPreset preset_choice,
                                  bool workshop, std::optional<MissionRequest> mission,
                                  std::optional<std::uint64_t> previous_puzzle) {
    const bool is_mission = mission.has_value();
    std::promise<std::optional<Puzzle>> response;
    auto future = response.get_future();
    generation.emplace(Generation{
        workshop, std::move(mission), assist, preset_choice, std::move(future),
        std::jthread([difficulty, seed, previous_puzzle, is_mission, result = std::move(response)](std::stop_token stop) mutable {
            try {
                const int tries = is_mission ? 8 : 1;
                for (int trial = 0; trial < tries && !stop.stop_requested(); ++trial) {
                    auto puzzle = generate(difficulty, seed + static_cast<std::uint64_t>(trial), stop);
                    if (puzzle && (!previous_puzzle || campaign_puzzle_signature(puzzle->givens) != *previous_puzzle)) {
                        result.set_value(std::move(puzzle));
                        return;
                    }
                }
                result.set_value(std::nullopt);
            } catch (...) {
                result.set_value(std::nullopt);
            }
        })
    });
    if (workshop) {
        export_button->set_disabled(true);
        print_button->set_disabled(true);
    }
    status->set_text(text("GENERATING"));
    message_until_ms = 0;
}

void GrideliumApp::collect_generation() {
    if (generation->result.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        return;
    }
    auto puzzle = generation->result.get();
    const bool workshop = generation->workshop;
    auto mission = std::move(generation->mission);
    const bool canceled = generation->worker.get_stop_token().stop_requested();
    const Assist assist = generation->assist;
    const AssistPreset selected_preset = generation->preset;
    generation.reset();
    const auto expected_screen = mission ? Screen::Mission : workshop ? Screen::Workshop : Screen::Setup;
    if (canceled || screen != expected_screen || (mission && mission->id != selected_mission_id)) {
        if (screen == Screen::Workshop) {
            update_print_preview();
        }
        return;
    }
    if (!puzzle) {
        if (workshop) {
            update_print_preview();
        }
        notify_message("GENERATION_FAILED");
        return;
    }
    if (workshop) {
        print_puzzle = std::move(*puzzle);
        print_page = 0;
        show(Screen::Workshop);
        return;
    }
    if (mission) {
        auto previous = player_store->campaign_attempt(mission->id);
        if (!previous) {
            notify_message("DATA_ERROR");
        } else if (*previous) {
            status->set_text("");
            open_confirmation(text("REPLACE"), false, {},
                [this, request = std::move(*mission), replacement = std::move(*puzzle)]() mutable {
                    start_mission(request, std::move(replacement));
                });
        } else {
            start_mission(*mission, std::move(*puzzle));
        }
        return;
    }
    pending_puzzle = std::move(puzzle);
    pending_assist = assist;
    pending_preset = selected_preset;
    if (session && !session->won()) {
        status->set_text("");
        open_confirmation(text("REPLACE"), false);
    } else {
        start_puzzle();
    }
}

void GrideliumApp::start_puzzle() {
    if (!pending_puzzle || (pending_finish && !persist())) {
        return;
    }
    Session next(std::move(*pending_puzzle), pending_assist, pending_preset);
    pending_puzzle.reset();
    const auto now = now_ms();
    if (!player_store) {
        notify_message("SAVE_ERROR");
        return;
    }
    auto started = player_store->start_attempt(next.snapshot(now));
    if (!started) {
        notify_message("SAVE_ERROR");
        return;
    }
    attempt_id = std::move(*started);
    completion_time_ms.reset();
    pending_finish = false;
    player_preferences_data.difficulty = next.state().puzzle.difficulty;
    player_preferences_data.preset = pending_preset;
    player_preferences_data.assist = pending_assist;
    session = std::move(next);
    selected = 0;
    pencil = false;
    effect = Feedback::None;
    effect_until_ms = 0;
    incorrect_until_ms = 0;
    resume();
    if (!player_store->save_player_preferences(player_preferences_data)) {
        notify_message("SAVE_ERROR");
    }
}

void GrideliumApp::request_mission(bool continue_existing) {
    if (generation || !player_store || !persist()) {
        return;
    }
    const auto* mission = campaign::find_mission(selected_mission_id);
    auto state = player_store->campaign_state();
    if (!state || !mission) {
        notify_message("DATA_ERROR");
        return;
    }
    if (!campaign::Progress(state->records).unlocked(mission->id)) {
        return;
    }
    if (continue_existing) {
        auto existing = player_store->campaign_attempt(mission->id);
        if (!existing || !*existing) {
            notify_message("DATA_ERROR");
            return;
        }
        enter_campaign_play(std::move((*existing)->session), std::move((*existing)->id), mission->id, (*existing)->preset);
        return;
    }
    const auto setup = campaign::setup(mission->tier, selected_campaign_preset);
    const auto previous = state->recent_puzzles.find(mission->id);
    const auto signature = previous == state->recent_puzzles.end()
        ? std::nullopt : std::optional{previous->second};
    generate_puzzle(setup.difficulty, random_seed(now_ms()), setup.assist, setup.assistance, false,
                    MissionRequest{mission->id, selected_campaign_preset}, signature);
}

void GrideliumApp::start_mission(const MissionRequest& request, Puzzle puzzle) {
    const auto* mission = campaign::find_mission(request.id);
    if (!mission || !player_store) {
        return;
    }
    const auto setup = campaign::setup(mission->tier, request.preset);
    Session next(std::move(puzzle), setup.assist, setup.assistance);
    auto id = player_store->campaign_start(request.id, request.preset, next.snapshot(now_ms()));
    if (!id) {
        notify_message("SAVE_ERROR");
        return;
    }
    enter_campaign_play(std::move(next), std::move(*id), request.id, request.preset);
}

void GrideliumApp::enter_campaign_play(Session next, std::string id, std::string mission_id,
                                      std::optional<campaign::Preset> preset_choice) {
    if (session && !session->won()) {
        suspended_free.emplace(ActiveAttempt{std::move(attempt_id), std::move(*session)});
    }
    playing_mission_id = std::move(mission_id);
    playing_preset = preset_choice;
    tutorial_playing = playing_mission_id.empty();
    session.emplace(std::move(next));
    attempt_id = std::move(id);
    pending_finish = false;
    completion_time_ms.reset();
    mission_result.reset();
    mission_previous_best.reset();
    mission_score_gain = 0;
    selected = tutorial_playing ? tutorial_cell : 0;
    pencil = false;
    effect = Feedback::None;
    effect_until_ms = 0;
    incorrect_until_ms = 0;
    resume();
}

bool GrideliumApp::return_to_campaign_map() {
    if (!tutorial_playing && playing_mission_id.empty()) {
        if (generation) {
            generation->worker.request_stop();
        }
        return true;
    }
    if (!persist()) {
        return false;
    }
    if (suspended_free) {
        session.emplace(std::move(suspended_free->session));
        attempt_id = std::move(suspended_free->id);
        suspended_free.reset();
    } else {
        session.reset();
        attempt_id.clear();
    }
    playing_mission_id.clear();
    playing_preset.reset();
    tutorial_playing = false;
    pending_finish = false;
    completion_time_ms.reset();
    return true;
}

bool GrideliumApp::begin_tutorial() {
    if (generation || !player_store || !persist()) {
        return false;
    }
    auto puzzle = generate(Difficulty::Easy, 91823);
    if (!puzzle) {
        notify_message("GENERATION_FAILED");
        return false;
    }
    const auto empty = std::ranges::find(puzzle->givens, 0);
    const auto end = puzzle->givens.end();
    const auto second_empty = empty == end ? end : std::find(std::next(empty), end, 0);
    if (second_empty == end) {
        notify_message("GENERATION_FAILED");
        return false;
    }
    tutorial_stage = 0;
    tutorial_cell = static_cast<int>(empty - puzzle->givens.begin());
    tutorial_reveal_cell = static_cast<int>(second_empty - puzzle->givens.begin());
    enter_campaign_play(Session(std::move(*puzzle), preset(AssistPreset::High), AssistPreset::High), {}, {});
    return true;
}

bool GrideliumApp::finish_tutorial() {
    auto state = player_store->campaign_state();
    if (!state) {
        notify_message("DATA_ERROR");
        return false;
    }
    state->preferences.tutorial = TutorialStatus::Completed;
    if (!player_store->save_campaign_preferences(state->preferences)) {
        notify_message("SAVE_ERROR");
        return false;
    }
    return_to_campaign_map();
    show(Screen::Chapters);
    return true;
}

bool GrideliumApp::persist() {
    if (tutorial_playing || !session || (session->won() && !pending_finish)) {
        return true;
    }
    if (!player_store || attempt_id.empty()) {
        notify_message("SAVE_ERROR");
        return false;
    }
    const auto snapshot = session->snapshot(now_ms());
    if (session->won() && !completion_time_ms) {
        completion_time_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
    }
    if (!playing_mission_id.empty()) {
        if (!session->won()) {
            if (auto saved = player_store->campaign_save(playing_mission_id, attempt_id, snapshot); !saved) {
                UtilityFunctions::print("[Gridelium] campaign_save ", saved.error().category().name(), " ", saved.error().value());
                notify_message("SAVE_ERROR");
                return false;
            }
            return true;
        }
        auto previous = player_store->campaign_state();
        if (!previous) {
            notify_message("DATA_ERROR");
            return false;
        }
        std::erase_if(previous->records, [this](const auto& result) { return result.attempt_id == attempt_id; });
        const campaign::Progress progress(previous->records);
        const auto* best = progress.best(playing_mission_id);
        auto completed = player_store->campaign_finish(playing_mission_id, attempt_id, snapshot, *completion_time_ms);
        if (!completed) {
            UtilityFunctions::print("[Gridelium] campaign_finish ", completed.error().category().name(), " ", completed.error().value());
            notify_message("SAVE_ERROR");
            return false;
        }
        mission_previous_best = best ? std::optional{*best} : std::nullopt;
        mission_score_gain = std::max(0, completed->points - (best ? best->points : 0));
        mission_result = std::move(*completed);
        pending_finish = false;
        return true;
    }
    const auto written = session->won()
        ? player_store->finish_attempt(attempt_id, snapshot, *completion_time_ms)
        : player_store->save_attempt(attempt_id, snapshot);
    if (!written) {
        notify_message("SAVE_ERROR");
        return false;
    }
    if (session->won()) {
        pending_finish = false;
    }
    return true;
}

void GrideliumApp::pause() {
    if (screen != Screen::Game || !session || pause_ui_pending) {
        return;
    }
    session->pause(now_ms());
    pause_ui_pending = true;
    press.reset();
    queue_redraw();
    // Сигналы окна могут прийти во время обработки событий или перестройки узлов.
    callable_mp(this, &GrideliumApp::present_pause).call_deferred();
}

void GrideliumApp::present_pause() {
    if (!std::exchange(pause_ui_pending, false) || screen != Screen::Game || !session || session->won()) {
        return;
    }
    show(Screen::Pause);
    persist();
}

void GrideliumApp::resume() {
    if (!session || session->won() || confirmation || !get_window()->has_focus() ||
        get_window()->get_mode() == Window::MODE_MINIMIZED) {
        return;
    }
    if (!playing_mission_id.empty()) {
        board_theme = campaign::chapter_for(playing_mission_id)->theme;
    } else {
        board_theme = tutorial_playing ? campaign::Theme::Classic : free_board_theme();
    }
    session->resume(now_ms());
    show(Screen::Game);
}

void GrideliumApp::close_requested() {
    if (confirmation || file_dialog) {
        return;
    }
    if (generation) {
        generation->worker.request_stop();
    }
    if (session && !session->won()) {
        session->pause(now_ms());
        if (screen == Screen::Game) {
            show(Screen::Pause);
        }
    }
    if (persist()) {
        get_tree()->quit();
    } else {
        close_on_confirm = true;
        open_confirmation(text("QUIT_WITHOUT_SAVE"), false);
    }
}

void GrideliumApp::open_confirmation(const String& message, bool display, const String& title,
                                     std::function<void()> on_accept) {
    if (confirmation) {
        return;
    }
    if (const auto* focus = get_viewport()->gui_get_focus_owner()) {
        confirmation_previous_focus = focus->get_instance_id();
    }
    if (form_frame) {
        form_frame->set_focus_behavior_recursive(FOCUS_BEHAVIOR_DISABLED);
        form_frame->set_mouse_behavior_recursive(MOUSE_BEHAVIOR_DISABLED);
    }
    confirmation_accept = std::move(on_accept);

    auto* shade = memnew(ColorRect);
    shade->set_color(Color(0.02f, 0.06f, 0.07f, 0.82f));
    shade->set_mouse_filter(MOUSE_FILTER_STOP);
    shade->set_force_pass_scroll_events(false);
    add_child(shade);
    shade->set_anchors_and_offsets_preset(PRESET_FULL_RECT);
    confirmation = shade;

    auto* center = memnew(CenterContainer);
    center->set_mouse_filter(MOUSE_FILTER_IGNORE);
    shade->add_child(center);
    center->set_anchors_and_offsets_preset(PRESET_FULL_RECT);
    auto* card = memnew(PanelContainer);
    card->set_custom_minimum_size(Vector2(424, 0));
    const auto card_style = style(Color{"183137"}, Color{"6a938b"});
    card_style->set_corner_radius_all(12);
    card_style->set_content_margin(SIDE_LEFT, 24);
    card_style->set_content_margin(SIDE_RIGHT, 24);
    card_style->set_content_margin(SIDE_TOP, 18);
    card_style->set_content_margin(SIDE_BOTTOM, 20);
    card->add_theme_stylebox_override("panel", card_style);
    center->add_child(card);

    auto* body = memnew(VBoxContainer);
    body->add_theme_constant_override("separation", 12);
    card->add_child(body);
    const String fallback = text(display ? "SETTINGS" : close_on_confirm ? "QUIT" : "SETUP_TITLE");
    label(body, title.is_empty() ? fallback : title, 25);
    label(body, message, 18);
    if (display) {
        confirmation_countdown = label(body, "", 15, true);
        update_confirmation_countdown(now_ms());
    }
    auto* actions = memnew(HBoxContainer);
    actions->add_theme_constant_override("separation", 10);
    body->add_child(actions);
    confirmation_cancel = action_button(actions, "CANCEL", false);
    confirmation_confirm = action_button(actions, "CONFIRM", true);
    confirmation_cancel->connect("pressed", callable_mp(this, &GrideliumApp::decline));
    confirmation_confirm->connect("pressed", callable_mp(this, &GrideliumApp::confirm));
    confirmation_cancel->grab_focus();
}

void GrideliumApp::dismiss_confirmation() {
    if (confirmation) {
        confirmation->hide();
        confirmation->queue_free();
    }
    confirmation = nullptr;
    confirmation_cancel = nullptr;
    confirmation_confirm = nullptr;
    confirmation_countdown = nullptr;
    confirmation_seconds_shown = -1;
    confirmation_accept = {};
    if (form_frame) {
        form_frame->set_focus_behavior_recursive(FOCUS_BEHAVIOR_INHERITED);
        form_frame->set_mouse_behavior_recursive(MOUSE_BEHAVIOR_INHERITED);
    }
    const auto previous = std::exchange(confirmation_previous_focus, 0);
    if (previous != 0) {
        auto* focus = Object::cast_to<Control>(ObjectDB::get_instance(previous));
        if (focus && focus->is_visible_in_tree()) {
            focus->grab_focus();
        }
    }
}

void GrideliumApp::handle_confirmation_input(const Ref<InputEvent>& event) {
    const Ref<InputEventKey> key = event;
    if (!key.is_valid() || !key->is_pressed() || key->is_echo()) {
        return;
    }
    const auto code = key->get_keycode();
    if (code == KEY_ESCAPE) {
        get_viewport()->set_input_as_handled();
        decline();
    } else if (code == KEY_TAB || code == KEY_LEFT || code == KEY_RIGHT) {
        get_viewport()->set_input_as_handled();
        auto* next = confirmation_cancel->has_focus() ? confirmation_confirm : confirmation_cancel;
        next->grab_focus();
    } else if (code == KEY_ENTER || code == KEY_KP_ENTER) {
        get_viewport()->set_input_as_handled();
        if (confirmation_confirm->has_focus()) {
            confirm();
        } else {
            decline();
        }
    }
}

void GrideliumApp::update_confirmation_countdown(std::int64_t now) {
    if (!confirmation_countdown) {
        return;
    }
    const auto seconds = std::max<std::int64_t>(0, (confirm_until_ms - now + 999) / 1000);
    if (seconds != confirmation_seconds_shown) {
        confirmation_seconds_shown = seconds;
        confirmation_countdown->set_text(text("DISPLAY_REVERT_IN") + " " +
            String::num_int64(seconds) + " " + text("SECONDS_SHORT"));
    }
}

void GrideliumApp::confirm() {
    if (!confirmation) {
        return;
    }
    const auto on_accept = std::move(confirmation_accept);
    dismiss_confirmation();
    if (on_accept) {
        on_accept();
    } else if (close_on_confirm) {
        close_on_confirm = false;
        get_tree()->quit();
    } else if (display_restore) {
        if (save_display_settings()) {
            display_restore.reset();
        } else {
            settings = *display_restore;
            display_restore.reset();
            apply_display(settings);
            show(Screen::Settings);
            notify_message("SAVE_ERROR");
        }
    } else {
        start_puzzle();
    }
}

void GrideliumApp::decline() {
    dismiss_confirmation();
    close_on_confirm = false;
    pending_puzzle.reset();
    if (display_restore) {
        settings = *display_restore;
        display_restore.reset();
        change_language();
        apply_display(settings);
        show(Screen::Settings);
    }
}

void GrideliumApp::copy_puzzle_code() {
    const Puzzle* puzzle = nullptr;
    if (screen == Screen::Workshop && print_puzzle) {
        puzzle = &*print_puzzle;
    } else if (session) {
        puzzle = &session->state().puzzle;
    }
    if (!puzzle) {
        return;
    }
    const auto code = std::to_string(puzzle->seed);
    DisplayServer::get_singleton()->clipboard_set(String::utf8(code.c_str()));
    notify_message("CODE_COPIED");
}

void GrideliumApp::change_language() {
    TranslationServer::get_singleton()->set_locale(settings.russian ? "ru" : "en");
}

void GrideliumApp::apply_display(const Settings& candidate) {
    auto* window = get_window();
    if (candidate.display == DisplayMode::Fullscreen) {
        window->set_mode(Window::MODE_EXCLUSIVE_FULLSCREEN);
    } else if (candidate.display == DisplayMode::Borderless) {
        window->set_mode(Window::MODE_FULLSCREEN);
    } else {
        window->set_mode(Window::MODE_WINDOWED);
        const auto area = DisplayServer::get_singleton()->screen_get_usable_rect(window->get_current_screen());
        const Vector2i bounded{
            std::min(candidate.width, std::max(820, area.size.x - 20)),
            std::min(candidate.height, std::max(500, area.size.y - 56))
        };
        window->set_size(bounded);
        window->set_position(area.position + (area.size - bounded) / 2);
    }
}

void GrideliumApp::save_preferences() {
    const auto old_display = settings.display;
    const auto old_width = settings.width;
    const auto old_height = settings.height;
    auto personal = player_preferences_data;
    personal.russian = language_option->get_selected() == 0;
    personal.drag_digits = panel_option->get_selected() == 1;
    personal.sound = sound_option->is_pressed();
    if (!player_store || !player_store->save_player_preferences(personal)) {
        notify_message("SAVE_ERROR");
        return;
    }
    player_preferences_data = personal;
    settings.russian = personal.russian;
    settings.drag_digits = personal.drag_digits;
    settings.sound = personal.sound;
    auto previous = settings;
    previous.display = old_display;
    previous.width = old_width;
    previous.height = old_height;
    settings.display = static_cast<DisplayMode>(display_option->get_selected());
    if (settings.display == DisplayMode::Windowed) {
        const auto size = window_sizes[std::clamp(resolution_option->get_selected(), 0, static_cast<int>(window_sizes.size()) - 1)];
        settings.width = size.x;
        settings.height = size.y;
    }
    const bool changed = old_display != settings.display || old_width != settings.width || old_height != settings.height;
    change_language();
    show(Screen::Settings);
    if (changed) {
        display_restore = previous;
        confirm_until_ms = now_ms() + 12000;
        apply_display(settings);
        open_confirmation(text("KEEP_DISPLAY"), true);
    }
}

bool GrideliumApp::save_display_settings() {
    return player_store && player_store->save_global_preferences(
        GlobalPreferences{settings.display, settings.width, settings.height}).has_value();
}

void GrideliumApp::choose_answer(bool checked) {
    print_answer = checked;
    print_page = 0;
    update_print_preview();
}

void GrideliumApp::select_print_page(int page) {
    print_page = static_cast<std::size_t>(page);
    queue_redraw();
}

void GrideliumApp::update_print_preview() {
    document = print_puzzle ? make_print_document(*print_puzzle, print_answer) : PrintDocument{};
    paper_page_option->clear();
    paper_page_option->add_item(text("PUZZLE_PAGE"));
    if (document.pages.size() > 1) {
        paper_page_option->add_item(text("ANSWER_PAGE"));
    }
    print_page = std::min(print_page, document.pages.empty() ? std::size_t{0} : document.pages.size() - 1);
    paper_page_option->select(static_cast<int>(print_page));
    paper_page_option->set_disabled(document.pages.size() < 2);
    export_button->set_disabled(document.pages.empty());
    print_button->set_disabled(document.pages.empty());
    queue_redraw();
}

void GrideliumApp::export_selected(const String& path) {
    if (file_dialog) {
        file_dialog->queue_free();
        file_dialog = nullptr;
    }
    if (!path.is_empty()) {
        auto destination = native_path(path);
        if (destination.extension() != ".pdf" && destination.extension() != ".PDF") {
            destination += ".pdf";
        }
        notify_message(export_pdf(document, destination) ? "PDF_SAVED" : "PDF_ERROR");
    }
}

void GrideliumApp::print_preview() {
    if (screen != Screen::Workshop || generation || file_dialog || document.pages.empty()) {
        return;
    }
    auto* display = DisplayServer::get_singleton();
    const auto owner = display->window_get_native_handle(DisplayServer::WINDOW_HANDLE, get_window()->get_window_id());
    const auto printed = print_document(document, static_cast<std::uintptr_t>(owner));
    if (!printed) {
        UtilityFunctions::printerr("[Gridelium] Windows print error: ", printed.error().value());
        notify_message("PRINT_ERROR");
    } else if (*printed) {
        notify_message("PRINT_OK");
    }
}

} // namespace gridelium::presentation
