#include "app.hpp"

#include <godot_cpp/classes/audio_stream_player.hpp>
#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/check_button.hpp>
#include <godot_cpp/classes/confirmation_dialog.hpp>
#include <godot_cpp/classes/display_server.hpp>
#include <godot_cpp/classes/file_dialog.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/option_button.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/scroll_container.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/classes/text_server.hpp>
#include <godot_cpp/classes/translation_server.hpp>
#include <godot_cpp/classes/v_box_container.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <random>
#include <string_view>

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
    set_theme(ui_theme);
}

void GrideliumApp::_ready() {
    get_tree()->set_auto_accept_quit(false);
    get_window()->connect("close_requested", callable_mp(this, &GrideliumApp::close_requested));
    get_window()->connect("focus_exited", callable_mp(this, &GrideliumApp::pause));
    get_window()->set_min_size(Vector2i(820, 500));
    set_mouse_filter(MOUSE_FILTER_IGNORE);
    bool load_error = false;
    auto root = data_root();
    if (auto* os = OS::get_singleton(); os->has_feature("editor")) {
        const String isolated = os->get_environment("GRIDELIUM_DEV_DATA_DIR");
        if (!isolated.is_empty()) {
            root = native_path(isolated);
        }
    }
    if (root) {
        storage.emplace(*root);
        if (const auto saved_settings = storage->load_settings()) {
            settings = *saved_settings;
        } else {
            load_error = true;
        }
        if (auto saved_session = storage->load_session()) {
            session = std::move(*saved_session);
        } else {
            load_error = true;
        }
    } else {
        load_error = true;
    }
    change_language();
    create_theme();
    audio = memnew(AudioStreamPlayer);
    add_child(audio);
    show(Screen::Menu);
    if (settings.display != DisplayMode::Windowed || settings.width != 1280 || settings.height != 720) {
        apply_display(settings);
    }
    if (load_error) {
        notify_message("DATA_ERROR");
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
    if (generation) {
        collect_generation();
    }
    if (print_requested) {
        print_requested = false;
        print_preview();
    }
    const auto now = now_ms();
    if (display_restore && now >= confirm_until_ms) {
        decline();
    }
    if (message_until_ms > 0 && now >= message_until_ms) {
        if (status) {
            status->set_text("");
        }
        message_key = nullptr;
        message_until_ms = 0;
    }
    if (screen == Screen::Game) {
        if (get_window()->get_mode() == Window::MODE_MINIMIZED) {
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

VBoxContainer* GrideliumApp::new_column(float width, bool centered) {
    auto* scroll = memnew(ScrollContainer);
    scroll->set_horizontal_scroll_mode(ScrollContainer::SCROLL_MODE_DISABLED);
    add_child(scroll);
    form_frame = scroll;
    form_width = width;
    form_centered = centered;
    auto* result = memnew(VBoxContainer);
    result->set_h_size_flags(Control::SIZE_EXPAND_FILL);
    result->add_theme_constant_override("separation", 8);
    scroll->add_child(result);
    layout_changed();
    return result;
}

void GrideliumApp::layout_changed() {
    if (!form_frame) {
        return;
    }
    const auto window = get_size();
    const float width = std::min(form_width, window.x - 96.0f);
    const float left = form_centered ? (window.x - width) * 0.5f : std::max(48.0f, (window.x - 1088.0f) * 0.5f);
    const float top = screen == Screen::Menu ? 270.0f : 112.0f;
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

Button* GrideliumApp::button(VBoxContainer* parent, const char* key, Command command, bool primary) {
    auto* node = memnew(Button);
    node->set_text(text(key));
    node->set_custom_minimum_size(Vector2(0, 43));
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
    node->connect("pressed", callable_mp(this, &GrideliumApp::handle_command).bind(static_cast<int>(command)));
    parent->add_child(node);
    return node;
}

OptionButton* GrideliumApp::options(VBoxContainer* parent, const char* caption) {
    label(parent, text(caption), 15, true);
    auto* node = memnew(OptionButton);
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
    label(parent, text(caption), 14, true);
    auto* node = memnew(LineEdit);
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
    status = nullptr;
    message_key = nullptr;
    message_until_ms = 0;
    press.reset();
    hover_value = 0;
    keyboard_value = 0;
    screen = next;
    switch (screen) {
    case Screen::Menu: {
        column = new_column(345);
        Button* first = nullptr;
        if (session && !session->won()) {
            first = button(column, "CONTINUE", Command::Continue, true);
        }
        auto* play = button(column, "PLAY", Command::Play, first == nullptr);
        button(column, "WORKSHOP", Command::Workshop);
        button(column, "SETTINGS", Command::Settings);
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
        (first ? first : play)->grab_focus();
        break;
    }
    case Screen::Setup:
    case Screen::Workshop:
        setup_form(screen == Screen::Workshop);
        break;
    case Screen::Settings:
        settings_form();
        break;
    case Screen::Pause:
        column = new_column(360, true);
        label(column, text("PAUSED"), 48);
        button(column, "RESUME", Command::Resume, true)->grab_focus();
        button(column, "MENU", Command::Menu);
        break;
    case Screen::Victory: {
        column = new_column(525, true);
        label(column, text("VICTORY"), 43);
        const auto& state = session->state();
        label(column, text("TIME") + "   " + time_text(session->elapsed_ms(now_ms())), 27);
        label(column, text("DIFFICULTY") + "   " + difficulty_name(state.puzzle.difficulty), 20, true);
        label(column, text("ASSISTANCE") + "   " + assistance_name(state.preset), 20, true);
        label(column, text("CHECKS_USED") + "   " + String::num_int64(state.checks_used), 20, true);
        label(column, text("REVEALS_USED") + "   " + String::num_int64(state.reveals_used), 20, true);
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
        status = label(column, "", 16, true);
    }
    queue_redraw();
}

void GrideliumApp::setup_form(bool workshop) {
    column = new_column(420);
    difficulty_option = options(column, "DIFFICULTY");
    for (int index = 0; index < 3; ++index) {
        difficulty_option->add_item(difficulty_name(static_cast<Difficulty>(index)));
    }
    if (workshop) {
        if (print_puzzle) {
            difficulty_option->select(static_cast<int>(print_puzzle->difficulty));
        }
        seed_field = field(column, "SEED", "", 20);
        button(column, print_puzzle ? "REGENERATE" : "GENERATE", Command::Generate, true);
        paper_answer = toggle(column, "INCLUDE_ANSWER", print_answer);
        paper_answer->connect("toggled", callable_mp(this, &GrideliumApp::choose_answer));
        paper_page_option = options(column, "PAGE");
        paper_page_option->connect("item_selected", callable_mp(this, &GrideliumApp::select_print_page));
        export_button = button(column, "EXPORT", Command::Export);
        print_button = button(column, "PRINT", Command::Print);
        update_print_preview();
    } else {
        assistance_option = options(column, "ASSISTANCE");
        for (int index = 0; index <= static_cast<int>(AssistPreset::Custom); ++index) {
            assistance_option->add_item(assistance_name(static_cast<AssistPreset>(index)));
        }
        assistance_option->select(static_cast<int>(AssistPreset::Low));
        assistance_option->connect("item_selected", callable_mp(this, &GrideliumApp::update_preset));
        auto* more = toggle(column, "ADVANCED", false);
        more->connect("toggled", callable_mp(this, &GrideliumApp::refresh_advanced));
        advanced = memnew(VBoxContainer);
        column->add_child(advanced);
        seed_field = field(advanced, "SEED", "", 20);
        block_toggle = toggle(advanced, "BLOCK", true);
        highlight_toggle = toggle(advanced, "HIGHLIGHT", true);
        check_limit = field(advanced, "CHECK_LIMIT", "3", 3);
        reveal_limit = field(advanced, "REVEAL_LIMIT", "1", 3);
        advanced->hide();
        button(column, "START", Command::Generate, true);
        button(column, "RANDOM", Command::Random);
    }
    button(column, "MENU", Command::Menu);
    difficulty_option->grab_focus();
}

void GrideliumApp::settings_form() {
    column = new_column(440);
    display_option = options(column, "WINDOW_MODE");
    for (const auto* key : {"WINDOWED", "FULLSCREEN", "BORDERLESS"}) {
        display_option->add_item(text(key));
    }
    display_option->select(static_cast<int>(settings.display));
    resolution_option = options(column, "RESOLUTION");
    for (std::size_t i = 0; i < window_sizes.size(); ++i) {
        const auto& size = window_sizes[i];
        resolution_option->add_item(String::num_int64(size.x) + String::utf8(" × ") + String::num_int64(size.y));
        if (size.x == settings.width && size.y == settings.height) {
            resolution_option->select(static_cast<int>(i));
        }
    }
    language_option = options(column, "LANGUAGE");
    language_option->add_item(text("LANG_RU"));
    language_option->add_item(text("LANG_EN"));
    language_option->select(settings.russian ? 0 : 1);
    panel_option = options(column, "PANEL_MODE");
    panel_option->add_item(text("PANEL_CLICK"));
    panel_option->add_item(text("PANEL_DRAG"));
    panel_option->select(settings.drag_digits ? 1 : 0);
    sound_option = toggle(column, "SOUND", settings.sound);
    button(column, "SAVE_SETTINGS", Command::SaveSettings, true);
    button(column, "OPEN_DATA", Command::OpenData);
    button(column, "MENU", Command::Menu);
    display_option->grab_focus();
}

void GrideliumApp::refresh_advanced(bool toggled) {
    advanced->set_visible(toggled);
}

void GrideliumApp::update_preset(int index) {
    const auto current = static_cast<AssistPreset>(index);
    if (current == AssistPreset::Custom) {
        advanced->show();
        return;
    }
    const auto policy = preset(current);
    block_toggle->set_pressed_no_signal(policy.block_conflicts);
    highlight_toggle->set_pressed_no_signal(policy.highlight);
    check_limit->set_text(String::num_int64(policy.checks));
    reveal_limit->set_text(String::num_int64(policy.reveals));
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
    switch (static_cast<Command>(raw_command)) {
    case Command::Play: show(Screen::Setup); break;
    case Command::Continue: resume(); break;
    case Command::Workshop: show(Screen::Workshop); break;
    case Command::Settings: show(Screen::Settings); break;
    case Command::About: show(Screen::About); break;
    case Command::Quit: close_requested(); break;
    case Command::Menu:
        if (generation) {
            generation->worker.request_stop();
        }
        show(Screen::Menu);
        persist();
        break;
    case Command::Generate: request_puzzle(false, screen == Screen::Workshop); break;
    case Command::Random: request_puzzle(true, false); break;
    case Command::Resume: resume(); break;
    case Command::SaveSettings: save_preferences(); break;
    case Command::OpenData: {
        std::error_code error;
        if (storage) {
            std::filesystem::create_directories(storage->root(), error);
        }
        if (!storage || error || OS::get_singleton()->shell_open(label_path(storage->root())) != OK) {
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
        if (storage) {
            file_dialog->set_current_dir(label_path(storage->root()));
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
    const auto epoch = static_cast<std::uint64_t>(now_ms());
    std::random_device random_device;
    std::uint64_t seed = (static_cast<std::uint64_t>(random_device()) << 32) ^ random_device() ^ epoch;
    if (!random && !seed_field->get_text().strip_edges().is_empty()) {
        auto seed_value = parse_integer<std::uint64_t>(seed_field->get_text());
        if (!seed_value) {
            notify_message("BAD_PARAMS");
            return;
        }
        seed = *seed_value;
    }
    const auto difficulty = static_cast<Difficulty>(
        random ? seed % static_cast<std::uint64_t>(difficulty_option->get_item_count()) : difficulty_option->get_selected());
    auto initial_preset = workshop ? AssistPreset::None : static_cast<AssistPreset>(assistance_option->get_selected());
    auto policy = preset(initial_preset);
    if (!workshop && (initial_preset == AssistPreset::Custom || (!random && advanced->is_visible()))) {
        const auto checks = parse_integer<int>(check_limit->get_text());
        const auto reveals = parse_integer<int>(reveal_limit->get_text());
        if (!checks || !reveals || *checks < -1 || *reveals < -1) {
            notify_message("BAD_PARAMS");
            return;
        }
        const Assist adjusted{block_toggle->is_pressed(), highlight_toggle->is_pressed(), *checks, *reveals};
        if (adjusted.block_conflicts != policy.block_conflicts || adjusted.highlight != policy.highlight ||
            adjusted.checks != policy.checks || adjusted.reveals != policy.reveals) {
            initial_preset = AssistPreset::Custom;
        }
        policy = adjusted;
    }
    std::promise<std::optional<Puzzle>> response;
    auto future = response.get_future();
    generation.emplace(Generation{
        workshop, policy, initial_preset, std::move(future),
        std::jthread([difficulty, seed, result = std::move(response)](std::stop_token stop) mutable {
            try {
                result.set_value(generate(difficulty, seed, stop));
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
    const bool canceled = generation->worker.get_stop_token().stop_requested();
    const Assist assist = generation->assist;
    const AssistPreset selected_preset = generation->preset;
    generation.reset();
    if (canceled || screen != (workshop ? Screen::Workshop : Screen::Setup)) {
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
    if (!pending_puzzle) {
        return;
    }
    Session next(std::move(*pending_puzzle), pending_assist, pending_preset);
    pending_puzzle.reset();
    const auto now = now_ms();
    if (!storage || !storage->save_session(next.snapshot(now))) {
        notify_message("SAVE_ERROR");
        return;
    }
    pending_finish = false;
    session = std::move(next);
    selected = 0;
    pencil = false;
    effect = Feedback::None;
    effect_until_ms = 0;
    incorrect_until_ms = 0;
    resume();
}

bool GrideliumApp::persist() {
    if (!session || (session->won() && !pending_finish)) {
        return true;
    }
    if (!storage) {
        notify_message("SAVE_ERROR");
        return false;
    }
    const auto snapshot = session->snapshot(now_ms());
    const auto written = session->won() ? storage->finish_session(snapshot) : storage->save_session(snapshot);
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
    if (screen != Screen::Game || !session) {
        return;
    }
    session->pause(now_ms());
    show(Screen::Pause);
    persist();
}

void GrideliumApp::resume() {
    if (!session || session->won() || confirmation) {
        return;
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

void GrideliumApp::open_confirmation(const String& message, bool display) {
    confirmation = memnew(ConfirmationDialog);
    confirmation->set_title(text(display ? "SETTINGS" : close_on_confirm ? "QUIT" : "SETUP_TITLE"));
    confirmation->set_text(message);
    confirmation->set_ok_button_text(text("CONFIRM"));
    confirmation->set_cancel_button_text(text("CANCEL"));
    add_child(confirmation);
    confirmation->connect("confirmed", callable_mp(this, &GrideliumApp::confirm));
    confirmation->connect("canceled", callable_mp(this, &GrideliumApp::decline));
    confirmation->popup_centered();
}

void GrideliumApp::confirm() {
    auto* dialog = confirmation;
    confirmation = nullptr;
    if (dialog) {
        dialog->queue_free();
    }
    if (close_on_confirm) {
        close_on_confirm = false;
        get_tree()->quit();
    } else if (display_restore) {
        display_restore.reset();
        if (!storage || !storage->save_settings(settings)) {
            notify_message("SAVE_ERROR");
        }
    } else {
        start_puzzle();
    }
}

void GrideliumApp::decline() {
    auto* dialog = confirmation;
    confirmation = nullptr;
    if (dialog) {
        dialog->hide();
        dialog->queue_free();
    }
    close_on_confirm = false;
    pending_puzzle.reset();
    if (display_restore) {
        settings = *display_restore;
        display_restore.reset();
        change_language();
        apply_display(settings);
        show(Screen::Settings);
        if (!storage || !storage->save_settings(settings)) {
            notify_message("SAVE_ERROR");
        }
    }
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
    settings.russian = language_option->get_selected() == 0;
    settings.drag_digits = panel_option->get_selected() == 1;
    settings.sound = sound_option->is_pressed();
    auto previous = settings;
    previous.display = old_display;
    previous.width = old_width;
    previous.height = old_height;
    settings.display = static_cast<DisplayMode>(display_option->get_selected());
    const auto size = window_sizes[std::clamp(resolution_option->get_selected(), 0, static_cast<int>(window_sizes.size()) - 1)];
    settings.width = size.x;
    settings.height = size.y;
    const bool changed = old_display != settings.display || old_width != settings.width || old_height != settings.height;
    change_language();
    show(Screen::Settings);
    if (changed) {
        display_restore = previous;
        confirm_until_ms = now_ms() + 12000;
        apply_display(settings);
        open_confirmation(text("KEEP_DISPLAY"), true);
    } else if (!storage || !storage->save_settings(settings)) {
        notify_message("SAVE_ERROR");
    }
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
