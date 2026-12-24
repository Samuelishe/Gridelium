#include "app.hpp"

#include <godot_cpp/classes/audio_stream_player.hpp>
#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/center_container.hpp>
#include <godot_cpp/classes/check_button.hpp>
#include <godot_cpp/classes/color_rect.hpp>
#include <godot_cpp/classes/display_server.hpp>
#include <godot_cpp/classes/file_dialog.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/input.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/system_font.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/option_button.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/panel_container.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/scroll_container.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/classes/text_server.hpp>
#include <godot_cpp/classes/translation.hpp>
#include <godot_cpp/classes/translation_server.hpp>
#include <godot_cpp/classes/v_box_container.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <exception>
#include <iterator>
#include <random>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

using namespace godot;

namespace gridelium::presentation {
namespace {

const Color paper = Color::hex(0xf2e2c9ff);
const Color quiet = Color::hex(0xc8ad94ff);
const Color brass = Color::hex(0xe4b778ff);
const Color ink = Color::hex(0x2b170dff);
const Color border = Color::hex(0x775134ff);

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
    const auto context = ui_theme_context();
    const bool workshop = workshop_screen();
    if (ui_theme.is_valid() && controls_theme == context && controls_in_workshop == workshop) {
        return;
    }
    controls_theme = context;
    controls_in_workshop = workshop;
    ui_theme.instantiate();
    ui_theme->set_default_font_size(20);
    for (const auto& control : {StringName("Button"), StringName("OptionButton"), StringName("CheckButton")}) {
        ui_theme->set_stylebox("normal", control, style(Color{"332219"}, border));
        ui_theme->set_stylebox("hover", control, style(Color{"493121"}, brass));
        ui_theme->set_stylebox("pressed", control, style(Color{"281912"}, brass));
        ui_theme->set_stylebox("disabled", control, style(Color{"221814"}, Color{"503a2c"}));
        auto keyboard = style(Color(0, 0, 0, 0), Color{"ffe4b0"}, 2);
        keyboard->set_expand_margin_all(-2);
        ui_theme->set_stylebox("focus", control, keyboard);
        ui_theme->set_color("font_color", control, paper);
        ui_theme->set_color("font_hover_color", control, paper);
        ui_theme->set_color("font_pressed_color", control, paper);
        ui_theme->set_color("font_disabled_color", control, quiet.darkened(0.3f));
    }
    ui_theme->set_stylebox("normal", "LineEdit", style(Color{"211510"}, border));
    ui_theme->set_stylebox("focus", "LineEdit", style(Color(0, 0, 0, 0), brass, 2));
    ui_theme->set_color("font_color", "LineEdit", paper);
    ui_theme->set_color("caret_color", "LineEdit", brass);
    ui_theme->set_stylebox("panel", "PopupMenu", style(Color{"2c1e17"}, border));
    ui_theme->set_stylebox("hover", "PopupMenu", style(Color{"63432b"}, brass));
    ui_theme->set_color("font_color", "PopupMenu", paper);
    ui_theme->set_color("font_hover_color", "PopupMenu", paper);
    ui_theme->set_constant("v_separation", "PopupMenu", 9);
    ui_theme->set_stylebox("scroll", "VScrollBar", scroll_style(Color{"251914"}));
    ui_theme->set_stylebox("grabber", "VScrollBar", scroll_style(Color{"8c6245"}));
    ui_theme->set_stylebox("grabber_highlight", "VScrollBar", scroll_style(Color{"b28056"}));
    ui_theme->set_stylebox("grabber_pressed", "VScrollBar", scroll_style(brass));
    ui_theme->set_constant("scrollbar_h_separation", "ScrollContainer", 10);
    for (const auto* type : {"TooltipPanel", "PanelContainer", "PopupPanel"}) {
        ui_theme->set_stylebox("panel", type, style(Color{"302118"}, border));
    }
    ui_theme->set_color("font_color", "TooltipLabel", paper);
    ui_theme->set_stylebox("normal", "TextEdit", style(Color{"211510"}, border));
    ui_theme->set_stylebox("focus", "TextEdit", ui_theme->get_stylebox("focus", "LineEdit"));
    ui_theme->set_color("font_color", "TextEdit", paper);
    ui_theme->set_color("font_placeholder_color", "LineEdit", quiet);
    ui_theme->set_color("selection_color", "LineEdit", Color{"78502a"});
    ui_theme->set_color("selection_color", "TextEdit", Color{"78502a"});

    const auto bare = style(Color(0, 0, 0, 0), Color(0, 0, 0, 0), 0);
    const auto row_hover = style(Color(0.95f, 0.73f, 0.48f, 0.085f), Color(0, 0, 0, 0), 0);
    const auto row_press = style(Color(0.50f, 0.26f, 0.13f, 0.19f), Color(0, 0, 0, 0), 0);
    for (const auto* state : {"normal", "pressed", "disabled"}) {
        ui_theme->set_stylebox(state, "CheckButton", bare);
    }
    for (const auto* state : {"hover", "hover_pressed"}) {
        ui_theme->set_stylebox(state, "CheckButton", row_hover);
    }
    for (const auto* id : {"checked", "unchecked", "checked_disabled", "unchecked_disabled"}) {
        const auto path = String("res://art/switch_") + String(id) + String(".svg");
        const Ref<Texture2D> icon = ResourceLoader::get_singleton()->load(path, "Texture2D");
        ui_theme->set_icon(id, "CheckButton", icon);
    }
    ui_theme->set_type_variation("MenuBadge", "Button");
    ui_theme->set_stylebox("normal", "MenuBadge", bare);
    ui_theme->set_stylebox("hover", "MenuBadge", row_hover);
    ui_theme->set_stylebox("pressed", "MenuBadge", row_press);
    ui_theme->set_stylebox("focus", "LinkButton", ui_theme->get_stylebox("focus", "Button"));
    ui_theme->set_type_variation("CompactButton", "Button");
    const std::array<std::tuple<const char*, Color, Color>, 4> compact_states{{
        {"normal", Color{"332219"}, border}, {"hover", Color{"493121"}, brass},
        {"pressed", Color{"281912"}, border}, {"disabled", Color{"221814"}, Color{"503a2c"}}
    }};
    for (const auto& [state, fill, rim] : compact_states) {
        auto compact = style(fill, rim);
        compact->set_content_margin(SIDE_LEFT, 6);
        compact->set_content_margin(SIDE_RIGHT, 6);
        compact->set_content_margin(SIDE_TOP, 4);
        compact->set_content_margin(SIDE_BOTTOM, 4);
        ui_theme->set_stylebox(state, "CompactButton", compact);
    }
    auto tab_selected = style(Color{"493220"}, Color{"956647"});
    tab_selected->set_border_width(SIDE_BOTTOM, 3);
    tab_selected->set_border_color(brass);
    ui_theme->set_type_variation("ActiveTab", "Button");
    ui_theme->set_stylebox("normal", "ActiveTab", tab_selected);
    ui_theme->set_stylebox("hover", "ActiveTab", tab_selected);
    if (context != campaign::Theme::Classic) {
        const bool bureau = context == campaign::Theme::Blueprint;
        const auto base = bureau ? Color{"15283e"} : context == campaign::Theme::Neon ? Color{"341a42"} : Color{"202142"};
        const auto edge = bureau ? Color{"739ab4"} : context == campaign::Theme::Neon ? Color{"dc86c8"} : Color{"9e9cd5"};
        if (bureau) {
            ui_theme->set_default_font(bureau_font());
        }
        for (const auto* control : {"Button", "CompactButton", "OptionButton"}) {
            if (bureau) {
                ui_theme->set_stylebox("normal", control, bureau_control_style(BureauFinish::Steel));
                ui_theme->set_stylebox("hover", control, bureau_control_style(BureauFinish::Steel, BureauControl::Hover));
                ui_theme->set_stylebox("pressed", control, bureau_control_style(BureauFinish::Steel, BureauControl::Pressed));
                ui_theme->set_stylebox("disabled", control, bureau_control_style(BureauFinish::Steel, BureauControl::Disabled));
            } else {
                ui_theme->set_stylebox("normal", control, style(base, edge));
                ui_theme->set_stylebox("hover", control, style(base.lightened(0.13f), edge.lightened(0.16f)));
                ui_theme->set_stylebox("pressed", control, style(base.darkened(0.28f), edge));
                ui_theme->set_stylebox("disabled", control, style(base.darkened(0.32f), edge.darkened(0.35f)));
            }
        }
        for (const auto* control : {"PanelContainer", "PopupPanel", "TooltipPanel"}) {
            ui_theme->set_stylebox("panel", control, style(base.darkened(0.25f), edge));
        }
        for (const auto* control : {"LineEdit", "TextEdit"}) {
            ui_theme->set_stylebox("normal", control, style(base.darkened(0.29f), edge));
            ui_theme->set_stylebox("focus", control, style(Color(0, 0, 0, 0), edge.lightened(0.25f), 2));
            ui_theme->set_color("selection_color", control, base.lightened(0.22f));
        }
        ui_theme->set_stylebox("panel", "PopupMenu", style(base, edge));
        ui_theme->set_stylebox("hover", "PopupMenu", style(base.lightened(0.16f), edge));
        if (bureau) {
            ui_theme->set_stylebox("normal", "ActiveTab", bureau_control_style(BureauFinish::Steel, BureauControl::Selected));
        } else {
            ui_theme->set_stylebox("normal", "ActiveTab", style(base.lightened(0.15f), edge.lightened(0.28f), 2));
        }
        ui_theme->set_stylebox("hover", "ActiveTab", ui_theme->get_stylebox("normal", "ActiveTab"));
        ui_theme->set_stylebox("scroll", "VScrollBar", scroll_style(base.darkened(0.31f)));
        ui_theme->set_stylebox("grabber", "VScrollBar", scroll_style(edge));
    }
    if (context == campaign::Theme::Neon) {
        style_neon_controls();
    } else if (workshop) {
        style_workshop_controls();
    }
    set_theme(ui_theme);
}

void GrideliumApp::style_workshop_controls() {
    const bool bureau = uses_bureau_ui();
    const Color face = bureau ? Color{"213c4c"} : Color{"f4e5c6"};
    const Color edge = bureau ? Color{"748a99"} : Color{"92704a"};
    const Color glyph = bureau ? Color{"fff4db"} : Color{"382416"};
    const Color inactive = bureau ? Color{"a0afba"} : Color{"71573c"};
    const Color field_face = bureau ? Color{"102433"} : Color{"fff3da"};
    Ref<SystemFont> serif;
    if (!bureau) {
        serif.instantiate();
        serif->set_font_names(PackedStringArray({"Georgia", "Cambria", "Times New Roman"}));
        ui_theme->set_default_font(serif);
    }
    ui_theme->set_default_font_size(16);
    const auto focus = style(Color(0, 0, 0, 0), bureau ? Color{"9adcf8"} : Color{"7d4a19"}, 2);
    focus->set_expand_margin_all(-2);
    for (const auto* control : {"Button", "CompactButton", "OptionButton", "LineEdit", "TextEdit", "PopupMenu"}) {
        const bool entry = StringName(control) == StringName("LineEdit") || StringName(control) == StringName("TextEdit");
        const Color surface = entry ? field_face : face;
        const auto border_box = [&](Color fill, Color rim) {
            auto box = style(fill, rim);
            box->set_corner_radius_all(bureau ? 5 : 7);
            box->set_content_margin(SIDE_LEFT, 8);
            box->set_content_margin(SIDE_RIGHT, 8);
            box->set_content_margin(SIDE_TOP, 4);
            box->set_content_margin(SIDE_BOTTOM, 4);
            return box;
        };
        const auto normal = border_box(surface, edge);
        const auto hover = border_box(surface.lightened(0.13f), edge.lightened(0.14f));
        const auto pressed = border_box(surface.darkened(0.10f), edge);
        const auto disabled = border_box(surface.lerp(edge, 0.25f), edge.darkened(0.12f));
        ui_theme->set_stylebox("normal", control, normal);
        ui_theme->set_stylebox("panel", control, normal);
        ui_theme->set_stylebox("hover", control, hover);
        ui_theme->set_stylebox("pressed", control, pressed);
        ui_theme->set_stylebox("hover_pressed", control, pressed);
        ui_theme->set_stylebox("disabled", control, disabled);
        ui_theme->set_stylebox("read_only", control, disabled);
        ui_theme->set_stylebox("focus", control, focus);
        for (const auto* state : {"font_color", "font_hover_color", "font_pressed_color", "font_focus_color",
                                  "font_hover_pressed_color", "caret_color"}) {
            ui_theme->set_color(state, control, glyph);
        }
        for (const auto* state : {"font_disabled_color", "font_uneditable_color", "font_placeholder_color"}) {
            ui_theme->set_color(state, control, inactive);
        }
        if (entry) {
            ui_theme->set_color("selection_color", control, bureau ? Color{"32566a"} : Color{"d0ae76"});
            ui_theme->set_color("font_selected_color", control, glyph);
        }
    }
    ui_theme->set_constant("modulate_arrow", "OptionButton", 1);
    ui_theme->set_color("font_color", "Label", glyph);
    ui_theme->set_color("font_color", "TooltipLabel", glyph);
    ui_theme->set_stylebox("panel", "TooltipPanel", style(face, edge));
    ui_theme->set_stylebox("focus", "CheckButton", focus);
    ui_theme->set_constant("h_separation", "CheckButton", 5);
    for (const auto* state : {"font_color", "font_hover_color", "font_pressed_color", "font_hover_pressed_color", "font_focus_color"}) {
        ui_theme->set_color(state, "CheckButton", glyph);
    }
    ui_theme->set_color("font_disabled_color", "CheckButton", inactive);
    ui_theme->set_stylebox("hover", "CheckButton", style(Color(edge.r, edge.g, edge.b, 0.13f), Color(0, 0, 0, 0), 0));
    ui_theme->set_stylebox("hover_pressed", "CheckButton", ui_theme->get_stylebox("hover", "CheckButton"));
    const Color track = bureau ? Color{"0d1e2b"} : Color{"b8a182"};
    const Color on = bureau ? Color{"38748a"} : Color{"416144"};
    for (int index = 0; index < 4; ++index) {
        const bool checked = index % 2 == 0;
        const bool disabled = index >= 2;
        const auto image = Image::create_empty(38, 22, false, Image::FORMAT_RGBA8);
        image->fill(Color(0, 0, 0, 0));
        const Color knob = disabled ? inactive : Color{"fff1cf"};
        for (int y = 1; y < 21; ++y) {
            for (int x = 1; x < 37; ++x) {
                const float ty = y - 10.5f;
                const float tx = x - std::clamp(x, 11, 26);
                const float radius = std::sqrt(tx * tx + ty * ty);
                const float kx = x - (checked ? 26.0f : 11.0f);
                if (radius <= 9.5f) {
                    const Color fill = radius >= 8.5f ? edge : checked && !disabled ? on : track;
                    image->set_pixel(x, y, kx * kx + ty * ty < 45.0f ? knob : fill);
                }
            }
        }
        constexpr std::array states{"checked", "unchecked", "checked_disabled", "unchecked_disabled"};
        ui_theme->set_icon(states[index], "CheckButton", ImageTexture::create_from_image(image));
    }
    for (const auto* control : {"VScrollBar", "HScrollBar"}) {
        ui_theme->set_stylebox("scroll", control, scroll_style(track));
        ui_theme->set_stylebox("grabber", control, scroll_style(edge));
        ui_theme->set_stylebox("grabber_highlight", control, scroll_style(edge.lightened(0.18f)));
        ui_theme->set_stylebox("grabber_pressed", control, scroll_style(edge.lightened(0.32f)));
    }
    ui_theme->set_type_variation("WorkshopPrimary", "Button");
    const Color accent = bureau ? Color{"e9d9b8"} : Color{"29432f"};
    for (const auto& [state, tint] : std::array<std::pair<const char*, Color>, 3>{
             std::pair{"normal", accent}, {"hover", accent.lightened(0.13f)}, {"pressed", accent.darkened(0.12f)}}) {
        ui_theme->set_stylebox(state, "WorkshopPrimary", style(tint, edge, 2));
    }
    const Color accent_text = bureau ? Color{"11283b"} : Color{"fff0ce"};
    for (const auto* state : {"font_color", "font_hover_color", "font_pressed_color", "font_focus_color"}) {
        ui_theme->set_color(state, "WorkshopPrimary", accent_text);
    }
}

void GrideliumApp::_ready() {
    set_texture_filter(TEXTURE_FILTER_LINEAR_WITH_MIPMAPS);
    // CSV импортируется редактором. Переводы нужны при запуске сцены, после импорта.
    for (const char* path : {"res://i18n/strings.en.translation", "res://i18n/strings.ru.translation"}) {
        const Ref<Translation> translation = ResourceLoader::get_singleton()->load(path, "Translation");
        if (translation.is_valid()) {
            TranslationServer::get_singleton()->add_translation(translation);
        }
    }
    get_tree()->set_auto_accept_quit(false);
    get_window()->connect("close_requested", callable_mp(this, &GrideliumApp::close_requested));
    get_window()->connect("focus_exited", callable_mp(this, &GrideliumApp::pause));
    get_window()->set_min_size(Vector2i(820, 500));
    set_mouse_filter(MOUSE_FILTER_IGNORE);
    const char* load_error = nullptr;
    auto root = data_root();
    auto* os = OS::get_singleton();
    const auto arguments = os->get_cmdline_user_args();
    dev_mode = arguments.has("--dev");
    const bool isolate_requested = arguments.has("--isolated-data");
    if (dev_mode) {
        get_window()->set_title("Gridelium [DEV]");
        if (root && !isolate_requested) {
            root->replace_filename("GrideliumDev");
        }
    }
    if ((!dev_mode && os->has_feature("editor")) || isolate_requested) {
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
    std::error_code inspect_error;
    const bool inspect_fresh = root && isolate_requested &&
        !std::filesystem::exists(*root / "profiles.gsv", inspect_error) && !inspect_error;
    if (!root) {
        load_error = "DATA_ERROR";
    } else if (auto opened = Profiles::open(*root)) {
        player_store.emplace(std::move(*opened));
        if (dev_mode && player_store->profiles().empty() && !player_store->create("DEV")) {
            load_error = "SAVE_ERROR";
        }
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
    for (const auto& [shape, path] : {std::pair{Input::CURSOR_CAN_DROP, "res://art/hand_open.svg"},
                                     {Input::CURSOR_DRAG, "res://art/hand_closed.svg"}}) {
        const Ref<Texture2D> cursor = ResourceLoader::get_singleton()->load(path, "Texture2D");
        if (cursor.is_valid()) Input::get_singleton()->set_custom_mouse_cursor(cursor, shape, {13, 12});
    }
    audio = memnew(AudioStreamPlayer);
    add_child(audio);
    bool inspected = false;
    if (inspect_fresh && !load_error && dev_mode) {
        if (arguments.has("--inspect-borderless")) {
            auto* window = get_window();
            window->set_mode(Window::MODE_WINDOWED);
            window->set_flag(Window::FLAG_BORDERLESS, true);
            window->set_position({0, 0});
            window->set_size({1920, 1080});
        }
        // Нативное окно может получить фокус позже _ready().
        if (arguments.has("--inspect-screen=board") || arguments.has("--inspect-screen=pause")) {
            pending_inspection = arguments;
        } else {
            inspected = open_inspection(arguments);
        }
    }
    if (!inspected && (!dev_mode || !isolate_requested || !arguments.has("--preview-bureau-victory") ||
        load_error || !preview_bureau_victory())) {
        show(player_store && !player_store->active_id().empty() && !load_error ? Screen::Menu : Screen::Profiles);
    }
    if (settings.display != DisplayMode::Windowed || settings.width != 1280 || settings.height != 720) {
        apply_display(settings);
    }
    if (load_error) {
        notify_message(load_error);
    }
}

void GrideliumApp::_notification(int what) {
    if (what == NOTIFICATION_RESIZED) {
        if (screen == Screen::BookEdit) book_editor.layout();
        else if (screen == Screen::Game) update_grid_view();
        else if (form_frame) layout_changed();
    }
    if (what == NOTIFICATION_WM_WINDOW_FOCUS_OUT) {
        neon_board.cancel_gesture();
        board_panning = false;
    }
    if (what == NOTIFICATION_EXIT_TREE || what == NOTIFICATION_WM_WINDOW_FOCUS_OUT ||
        (what == NOTIFICATION_WM_MOUSE_EXIT && press)) {
        clear_board_press();
    }
    if (what == NOTIFICATION_APPLICATION_FOCUS_OUT) {
        if (screen == Screen::BookEdit) book_editor.cancel_pointer();
        if (print_panning) {
            print_panning = false;
            layout_print_preview();
        }
        pause();
    }
}

void GrideliumApp::_process(double delta) {
    if (!pending_inspection.is_empty() && get_window()->has_focus()) {
        auto arguments = std::exchange(pending_inspection, {});
        open_inspection(arguments);
    }
    if (pause_ui_pending) {
        present_pause();
    }
    if (generation) {
        collect_generation();
    }
    if (quick_job || screen == Screen::Workshop) collect_quick_book();
    if (screen == Screen::BookEdit) book_editor.process();
    if (classic_map) animate_classic_map(static_cast<float>(delta));
    if (classic_preparation) animate_classic_preparation(static_cast<float>(delta));
    if (print_requested) {
        print_requested = false;
        print_preview();
    }
    const auto now = now_ms();
    if (uses_neon_ui() && (classic_map || classic_preparation)) {
        animate_neon_preview(now);
    }
    if (classic_victory && classic_victory->started_ms) {
        if (now >= classic_victory->started_ms + 620) classic_victory->started_ms = 0;
        queue_redraw();
    }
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
        if (uses_neon_board()) {
            tick_neon(delta);
        }
        board_canvas->queue_redraw();
        if (classic_drag_layer && classic_drag_layer->is_visible()) {
            classic_drag_layer->queue_redraw();
        }
    }
}

VBoxContainer* GrideliumApp::new_column(float width, bool fixed_actions) {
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
    auto* result = memnew(VBoxContainer);
    result->set_h_size_flags(Control::SIZE_EXPAND_FILL);
    result->add_theme_constant_override("separation", workshop_screen() ? 4 : 8);
    scroll->add_child(result);
    form_actions = nullptr;
    if (fixed_actions) {
        form_actions = memnew(VBoxContainer);
        form_actions->add_theme_constant_override("separation", 8);
        frame->add_child(form_actions);
    }
    result->connect("minimum_size_changed", callable_mp(this, &GrideliumApp::layout_changed), CONNECT_DEFERRED);
    return result;
}

void GrideliumApp::layout_changed() {
    if (!form_frame) {
        return;
    }
    if (screen == Screen::Menu) {
        layout_menu();
        return;
    }
    if (classic_map) {
        layout_classic_map();
        return;
    }
    if (classic_preparation) {
        layout_classic_preparation();
        return;
    }
    if (classic_victory) {
        layout_classic_victory();
        return;
    }
    if (classic_record_book) {
        layout_classic_record_book();
        return;
    }
    if (player_journal) {
        layout_player_journal();
        return;
    }
    if (screen == Screen::BookEdit || !column) {
        return;
    }
    const auto window = get_size();
    const bool paper = screen == Screen::Workshop || screen == Screen::BookPreview;
    const float scale = std::clamp(window.y / 720.0f, 0.92f, 1.22f);
    const float width = paper ? std::clamp(window.x * 0.33f, 336.0f, 500.0f)
        : std::min(form_width * scale, window.x - 100.0f);
    const bool neon_side = uses_neon_ui() && !paper && screen != Screen::Settings && screen != Screen::Pause && width < window.x * 0.72f;
    const float left = paper ? 25.0f : neon_side ? std::max(34.0f, window.x * 0.12f) :
        std::max(24.0f, (window.x - width) * 0.5f);
    const float header = paper ? 84.0f : 110.0f;
    const float available_height = std::max(100.0f, window.y - header - 25.0f);
    const float actions = form_actions ? form_actions->get_combined_minimum_size().y + 10.0f : 0.0f;
    const float content = std::max(column->get_combined_minimum_size().y + actions + 12.0f,
        screen == Screen::Settings ? 360.0f * scale : 96.0f);
    const float height = paper ? available_height : std::min(available_height, std::max(96.0f, content));
    const bool centered_pause = screen == Screen::Pause && (uses_classic_presentation() || uses_neon_ui());
    const float top = centered_pause ? (window.y - height) * 0.5f :
        paper ? header : header + std::max(0.0f, (available_height - height) * 0.35f);
    form_frame->set_position({std::round(left), std::round(top)});
    form_frame->set_size({width, height});
    if (paper && print_preview_controls) layout_print_preview();
    queue_redraw();
}

Label* GrideliumApp::label(VBoxContainer* parent, const String& title, int size, bool subdued) {
    auto* node = memnew(Label);
    node->set_text(title);
    node->add_theme_font_size_override("font_size", size);
    if (uses_neon_ui()) {
        node->add_theme_color_override("font_color", subdued ? Color{"d8bde9"} : Color{"fbf0ff"});
    } else if (!workshop_screen()) {
        node->add_theme_color_override("font_color", subdued ? quiet : paper);
    }
    node->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
    parent->add_child(node);
    return node;
}

Button* GrideliumApp::action_button(Control* parent, const char* key, bool primary) {
    auto* node = memnew(Button);
    node->set_text(text(key));
    node->set_custom_minimum_size(Vector2(0, workshop_screen() ? 36 : 43));
    node->set_h_size_flags(Control::SIZE_EXPAND_FILL);
    node->set_default_cursor_shape(Control::CURSOR_POINTING_HAND);
    if (primary && uses_neon_ui()) {
        node->set_theme_type_variation("NeonPrimary");
    } else if (primary && workshop_screen()) {
        node->set_theme_type_variation("WorkshopPrimary");
    } else if (primary) {
        const bool bureau = uses_bureau_ui();
        if (bureau) {
            node->add_theme_stylebox_override("normal", bureau_control_style(BureauFinish::Nickel));
            node->add_theme_stylebox_override("hover", bureau_control_style(BureauFinish::Nickel, BureauControl::Hover));
            node->add_theme_stylebox_override("pressed", bureau_control_style(BureauFinish::Nickel, BureauControl::Pressed));
        } else {
            node->add_theme_stylebox_override("normal", style(brass, brass));
            node->add_theme_stylebox_override("hover", style(Color{"f8d69a"}, Color{"f8d69a"}));
            node->add_theme_stylebox_override("pressed", style(Color{"c18d52"}, Color{"c18d52"}));
        }
        const auto color = bureau ? Color{"14273a"} : ink;
        node->add_theme_color_override("font_color", color);
        node->add_theme_color_override("font_hover_color", color);
        node->add_theme_color_override("font_pressed_color", color);
        node->add_theme_color_override("font_focus_color", color);
    }
    parent->add_child(node);
    return node;
}

Button* GrideliumApp::button(Control* parent, const char* key, Command command, bool primary) {
    auto* node = action_button(parent, key, primary);
    node->connect("pressed", callable_mp(this, &GrideliumApp::handle_command).bind(static_cast<int>(command)));
    return node;
}

OptionButton* GrideliumApp::options(VBoxContainer* parent, const char* caption, bool inline_label) {
    const auto title = text(caption);
    Control* target = parent;
    if (inline_label) {
        auto* row = memnew(HBoxContainer);
        row->add_theme_constant_override("separation", 8);
        parent->add_child(row);
        auto* name = memnew(Label);
        name->set_text(title);
        name->set_custom_minimum_size({110, 0});
        name->add_theme_font_size_override("font_size", 14);
        name->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
        row->add_child(name);
        target = row;
    } else {
        label(parent, title, 15, true);
    }
    auto* node = memnew(OptionButton);
    node->set_accessibility_name(title);
    node->set_fit_to_longest_item(false);
    node->set_clip_text(true);
    node->set_custom_minimum_size(Vector2(0, workshop_screen() ? 32 : 40));
    node->set_h_size_flags(Control::SIZE_EXPAND_FILL);
    node->set_default_cursor_shape(Control::CURSOR_POINTING_HAND);
    target->add_child(node);
    return node;
}

CheckButton* GrideliumApp::toggle(VBoxContainer* parent, const char* key, bool checked) {
    auto* node = memnew(CheckButton);
    node->set_text(text(key));
    node->set_pressed_no_signal(checked);
    node->set_custom_minimum_size(Vector2(0, workshop_screen() ? 27 : 36));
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
    node->set_custom_minimum_size(Vector2(0, workshop_screen() ? 31 : 37));
    parent->add_child(node);
    return node;
}

void GrideliumApp::show(Screen next) {
    classic_map.reset();
    classic_preparation.reset();
    classic_victory.reset();
    classic_record_book.reset();
    player_journal.reset();
    if (navigation) {
        remove_child(navigation);
        navigation->queue_free();
        navigation = nullptr;
    }
    if (screen == Screen::BookEdit) book_editor.leave();
    if (form_frame) {
        remove_child(form_frame);
        form_frame->queue_free();
        form_frame = nullptr;
    }
    if (print_preview_controls) {
        remove_child(print_preview_controls);
        print_preview_controls->queue_free();
        print_preview_controls = nullptr;
        print_clip = nullptr;
        print_canvas = nullptr;
        print_panning = false;
    }
    column = nullptr;
    form_actions = nullptr;
    status = nullptr;
    mission_preset_option = nullptr;
    mission_setup_description = nullptr;
    generation_cancel_button = nullptr;
    message_key = nullptr;
    message_until_ms = 0;
    clear_board_press();
    clear_cell_feedback();
    refusal.reset();
    refusal_until_ms = 0;
    eraser_active = false;
    decimal_input.reset();
    board_panning = false;
    neon_board.cancel_gesture();
    binding_capture.reset();
    hover_value = 0;
    keyboard_value = 0;
    screen = next;
    create_theme();
    if (board_clip) {
        board_clip->set_visible(screen == Screen::Game);
    }
    if (screen != Screen::Game) {
        hide_neon_view();
    }
    switch (screen) {
    case Screen::Menu: menu_form(); break;
    case Screen::Setup: setup_form(); break;
    case Screen::WorkshopHome: workshop_home(); break;
    case Screen::Workshop: quick_print_form(); break;
    case Screen::BookLibrary: book_library_form(); break;
    case Screen::BookEdit: book_editor.enter(); break;
    case Screen::BookPreview: book_preview_form(); break;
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
    case Screen::Pause: {
        if (uses_classic_presentation()) {
            classic_pause_form();
            break;
        }
        column = new_column(uses_neon_ui() ? 448 : 360);
        auto* pause_title = label(column, text("PAUSED"), 48);
        auto* resume_button = button(column, "RESUME", Command::Resume, true);
        resume_button->grab_focus(uses_neon_ui());
        if (uses_neon_ui()) {
            pause_title->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_CENTER);
            resume_button->set_custom_minimum_size({0, 54});
        }
        if (!tutorial_playing) {
            auto* copy = button(column, "COPY_CODE", Command::CopyCode);
            if (uses_neon_ui()) {
                copy->set_custom_minimum_size({0, 47});
            }
        }
        if (tutorial_playing || !playing_mission_id.empty()) {
            auto* leave = button(column, "LEAVE_ATTEMPT", Command::CampaignMap);
            if (uses_neon_ui()) {
                leave->set_custom_minimum_size({0, 47});
            } else {
                leave->set_h_size_flags(Control::SIZE_SHRINK_BEGIN);
            }
        }
        break;
    }
    case Screen::Victory: {
        if (!playing_mission_id.empty()) {
            campaign_victory();
            break;
        }
        column = new_column(525);
        label(column, text("VICTORY"), 43);
        const auto& state = session->state();
        label(column, text("TIME") + "   " + time_text(session->elapsed_ms(now_ms())), 27);
        label(column, text("PUZZLE_FORMAT") + "   " + format_name(state.puzzle.format), 20, true);
        label(column, text("DIFFICULTY") + "   " + difficulty_name(state.puzzle.difficulty), 20, true);
        label(column, text("ASSISTANCE") + "   " + assistance_name(state.preset), 20, true);
        label(column, text("CHECKS_USED") + "   " + String::num_int64(state.checks_used), 20, true);
        label(column, text("REVEALS_USED") + "   " + String::num_int64(state.reveals_used), 20, true);
        button(column, "COPY_CODE", Command::CopyCode);
        button(column, "PLAY", Command::Play, true)->grab_focus();
        break;
    }
    case Screen::Game:
        if (uses_classic_presentation() || uses_bureau_board()) {
            load_classic_art();
        }
        update_grid_view();
        next_background_save_ms = now_ms() + 15000;
        break;
    }
    if (column) {
        status = label(form_actions ? form_actions : column, "", 16, true);
        layout_changed();
    }
    build_navigation();
    queue_redraw();
}

void GrideliumApp::setup_form() {
    column = new_column(420, true);
    free_type_option = options(column, "PUZZLE_TYPE");
    free_type_option->add_item(puzzle_type_name(PuzzleType::Classic));
    free_type_option->add_item(puzzle_type_name(PuzzleType::Killer));
    free_type_option->add_item(puzzle_type_name(PuzzleType::Thermo));
    free_type_option->select(static_cast<int>(player_preferences_data.type));
    free_type_option->connect("item_selected", callable_mp(this, &GrideliumApp::free_type_changed));
    difficulty_option = options(column, "DIFFICULTY");
    for (int index = 0; index < 3; ++index) {
        difficulty_option->add_item(difficulty_name(static_cast<Difficulty>(index)));
    }
    difficulty_option->select(static_cast<int>(player_preferences_data.difficulty));
    free_format_option = options(column, "PUZZLE_FORMAT");
    free_type_changed(free_type_option->get_selected());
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
    seed_field = field(advanced, "PUZZLE_CODE", "", 32);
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
    generation_cancel_button = button(form_actions, "CANCEL_GENERATION", Command::CancelGeneration);
    generation_cancel_button->hide();
    if (session && !session->won()) {
        button(form_actions, "CONTINUE", Command::Continue, true)->grab_focus();
    } else {
        difficulty_option->grab_focus();
    }
}

void GrideliumApp::free_type_changed(int index) {
    auto format = free_format_option->get_item_count() ? static_cast<Format>(free_format_option->get_selected_id()) :
        player_preferences_data.format;
    free_format_option->clear();
    free_format_option->add_item(format_name(Format::Classic), side(Format::Classic));
    if (index != static_cast<int>(PuzzleType::Killer)) {
        for (const auto size : {Format::Large, Format::ExtraLarge}) {
            free_format_option->add_item(format_name(size), side(size));
        }
    } else {
        format = Format::Classic;
    }
    free_format_option->select(free_format_option->get_item_index(side(format)));
}

String GrideliumApp::puzzle_type_name(PuzzleType type) const {
    constexpr std::array keys{"CLASSIC_SUDOKU", "KILLER_SUDOKU", "THERMO_SUDOKU"};
    return text(keys.at(static_cast<std::size_t>(type)));
}

void GrideliumApp::settings_form() {
    column = new_column(uses_neon_ui() ? 855 : 760, true);
    auto* tabs = memnew(HBoxContainer);
    tabs->add_theme_constant_override("separation", 6);
    column->add_child(tabs);
    constexpr std::array names{"TAB_DISPLAY", "TAB_INTERFACE", "TAB_CONTROLS", "TAB_SOUND", "TAB_DATA", "ABOUT"};
    for (std::size_t index = 0; index < names.size(); ++index) {
        auto* tab = action_button(tabs, names[index], false);
        tab->add_theme_font_size_override("font_size", 16);
        tab->connect("pressed", callable_mp(this, &GrideliumApp::select_settings_tab).bind(static_cast<int>(index)));
        settings_tabs[index] = tab;
        auto* page = memnew(VBoxContainer);
        page->add_theme_constant_override("separation", 9);
        column->add_child(page);
        settings_pages[index] = page;
    }
    const auto page = [this](int index) { return static_cast<VBoxContainer*>(settings_pages[index]); };
    display_option = options(page(0), "WINDOW_MODE");
    for (const auto* key : {"WINDOWED", "FULLSCREEN", "BORDERLESS"}) {
        display_option->add_item(text(key));
    }
    display_option->select(static_cast<int>(settings.display));
    resolution_fields = memnew(VBoxContainer);
    resolution_fields->add_theme_constant_override("separation", 8);
    page(0)->add_child(resolution_fields);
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
    language_option = options(page(1), "LANGUAGE");
    language_option->add_item(text("LANG_RU"));
    language_option->add_item(text("LANG_EN"));
    language_option->select(settings.russian ? 0 : 1);
    panel_option = options(page(2), "PANEL_MODE");
    panel_option->add_item(text("PANEL_CLICK"));
    panel_option->add_item(text("PANEL_DRAG"));
    panel_option->select(settings.drag_digits ? 1 : 0);
    controls_form(page(2));
    sound_option = toggle(page(3), "SOUND", settings.sound);
    button(page(4), "OPEN_DATA", Command::OpenData);
    label(page(5), text("GAME_TITLE"), 30);
    label(page(5), text("TECH_BUILD"), 20);
    label(page(5), text("LICENSE"), 17, true);
    auto* actions = memnew(HBoxContainer);
    actions->set_alignment(BoxContainer::ALIGNMENT_END);
    form_actions->add_child(actions);
    settings_apply = button(actions, "SAVE_SETTINGS", Command::SaveSettings, true);
    settings_apply->set_h_size_flags(Control::SIZE_SHRINK_END);
    select_settings_tab(settings_tab);
    settings_tabs[settings_tab]->grab_focus();
}

void GrideliumApp::select_settings_tab(int index) {
    binding_capture.reset();
    refresh_bindings();
    settings_tab = index;
    for (std::size_t item = 0; item < settings_tabs.size(); ++item) {
        const bool current = static_cast<int>(item) == index;
        settings_pages[item]->set_visible(current);
        settings_tabs[item]->set_theme_type_variation(current ? "ActiveTab" : "Button");
    }
    settings_apply->set_visible(index < 4);
    layout_changed();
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
    if (handle_campaign_command(command) || handle_workshop_command(command)) {
        return;
    }
    switch (command) {
    case Command::Play: show(Screen::Setup); break;
    case Command::Continue: resume(); break;
    case Command::Settings:
        settings_tab = 0;
        show(Screen::Settings);
        break;
    case Command::Back: navigate_back(); break;
    case Command::JournalOlder: turn_journal_history(1); break;
    case Command::JournalNewer: turn_journal_history(-1); break;
    case Command::Home: go_home(); break;
    case Command::Profiles:
        profile_name_action.reset();
        chosen_profile_id.clear();
        show(Screen::Profiles);
        break;
    case Command::Statistics:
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
    case Command::Generate: request_puzzle(false); break;
    case Command::Random: request_puzzle(true); break;
    case Command::CancelGeneration: cancel_generation(); break;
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
    default: break;
    }
}

void GrideliumApp::request_puzzle(bool random) {
    if (generation || confirmation) {
        return;
    }
    std::uint64_t seed = random_seed(now_ms());
    auto format = static_cast<Format>(free_format_option->get_selected_id());
    auto type = static_cast<PuzzleType>(free_type_option->get_selected());
    auto difficulty = static_cast<Difficulty>(
        random ? seed % static_cast<std::uint64_t>(difficulty_option->get_item_count()) : difficulty_option->get_selected());
    const String requested_code = seed_field->get_text().strip_edges();
    if (!random && !requested_code.is_empty()) {
        if (const auto seed_value = parse_integer<std::uint64_t>(requested_code)) {
            seed = *seed_value;
        } else if (const auto code = parse_puzzle_code(requested_code.utf8().get_data())) {
            format = code->format;
            type = code->type;
            difficulty = code->difficulty;
            seed = code->seed;
            free_type_option->select(static_cast<int>(type));
            free_type_changed(static_cast<int>(type));
            free_format_option->select(free_format_option->get_item_index(side(format)));
            difficulty_option->select(static_cast<int>(difficulty));
        } else {
            notify_message("BAD_CODE");
            return;
        }
    }
    const auto initial_preset = static_cast<AssistPreset>(assistance_option->get_selected());
    auto policy = preset(initial_preset);
    if (initial_preset == AssistPreset::Custom) {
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
    generate_puzzle(difficulty, seed, policy, initial_preset, {}, {}, format, type);
}

void GrideliumApp::generate_puzzle(Difficulty difficulty, std::uint64_t seed, Assist assist, AssistPreset preset_choice,
                                  std::optional<MissionRequest> mission,
                                  std::optional<std::uint64_t> previous_puzzle, Format format, PuzzleType type) {
    const bool is_mission = mission.has_value();
    const auto* neon = mission && type == PuzzleType::Thermo && mission->id.starts_with("neon-")
        ? campaign::find_mission(mission->id) : nullptr;
    const int profile = neon ? neon->number : 0;
    std::promise<std::optional<Puzzle>> response;
    auto future = response.get_future();
    generation.emplace(Generation{
        std::move(mission), assist, preset_choice, std::move(future),
        std::jthread([format, difficulty, seed, previous_puzzle, is_mission, type, profile,
                result = std::move(response)](std::stop_token stop) mutable {
            try {
                const int tries = is_mission ? 8 : 1;
                for (int trial = 0; trial < tries && !stop.stop_requested(); ++trial) {
                    auto puzzle = generate(type, format, difficulty, seed + static_cast<std::uint64_t>(trial), stop);
                    if (puzzle && (!previous_puzzle || campaign_puzzle_signature(*puzzle) != *previous_puzzle)) {
                        if (profile && trial + 1 < tries && !stop.stop_requested()) {
                            // Обычная задача готова. Дополнительный seed использует остаток лимита и до 180 мс.
                            std::stop_source budget;
                            const std::stop_callback canceled(stop, [&budget] { budget.request_stop(); });
                            std::jthread timer([&budget](std::stop_token done) {
                                std::condition_variable_any clock;
                                std::mutex mutex;
                                std::unique_lock lock(mutex);
                                clock.wait_for(lock, done, std::chrono::milliseconds(180), [] { return false; });
                                if (!done.stop_requested()) {
                                    budget.request_stop();
                                }
                            });
                            auto alternate = generate(type, format, difficulty,
                                seed + static_cast<std::uint64_t>(trial + 1), budget.get_token());
                            timer.request_stop();
                            if (alternate && (!previous_puzzle || campaign_puzzle_signature(*alternate) != *previous_puzzle)
                                && campaign::neon_topology_fit(profile, *alternate) > campaign::neon_topology_fit(profile, *puzzle)) {
                                puzzle = std::move(alternate);
                            }
                        }
                        result.set_value(stop.stop_requested() ? std::nullopt : std::move(puzzle));
                        return;
                    }
                }
                result.set_value(std::nullopt);
            } catch (...) {
                result.set_value(std::nullopt);
            }
        })
    });
    status->set_text(text("GENERATING"));
    if (generation_cancel_button) {
        generation_cancel_button->show();
    }
    message_until_ms = 0;
}

void GrideliumApp::cancel_generation() {
    if (generation) {
        generation->worker.request_stop();
    }
}

void GrideliumApp::collect_generation() {
    if (generation->result.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        return;
    }
    auto puzzle = generation->result.get();
    auto mission = std::move(generation->mission);
    const bool canceled = generation->worker.get_stop_token().stop_requested();
    const Assist assist = generation->assist;
    const AssistPreset selected_preset = generation->preset;
    generation.reset();
    if (generation_cancel_button) {
        generation_cancel_button->hide();
    }
    const bool wrong_screen = mission ? screen != Screen::Mission && !classic_map : screen != Screen::Setup;
    if (wrong_screen || (mission && mission->id != selected_mission_id)) {
        return;
    }
    if (canceled) {
        status->set_text("");
        return;
    }
    if (!puzzle) {
        notify_message("GENERATION_FAILED");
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
    player_preferences_data.format = next.state().puzzle.format;
    player_preferences_data.type = next.state().puzzle.type;
    player_preferences_data.preset = pending_preset;
    player_preferences_data.assist = pending_assist;
    session = std::move(next);
    board_zoom = 1.0f;
    board_offset = {};
    selected = 0;
    selection_active = true;
    pencil = false;
    effect = Feedback::None;
    effect_until_ms = 0;
    incorrect_until_ms = 0;
    resume();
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
    if (!campaign::Progress(state->records, content_access()).unlocked(mission->id)) {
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
    const auto setup = campaign::setup(*mission, selected_campaign_preset);
    const auto previous = state->recent_puzzles.find(mission->id);
    const auto signature = previous == state->recent_puzzles.end()
        ? std::nullopt : std::optional{previous->second};
    generate_puzzle(setup.difficulty, random_seed(now_ms()), setup.assist, setup.assistance,
                    MissionRequest{mission->id, selected_campaign_preset}, signature, Format::Classic,
                    campaign::puzzle_type(mission->rules));
}

void GrideliumApp::start_mission(const MissionRequest& request, Puzzle puzzle) {
    const auto* mission = campaign::find_mission(request.id);
    if (!mission || !player_store) {
        return;
    }
    const auto setup = campaign::setup(*mission, request.preset);
    Session next(std::move(puzzle), setup.assist, setup.assistance);
    auto id = player_store->campaign_start(request.id, request.preset, next.snapshot(now_ms()), content_access());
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
    selection_active = true;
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
            if (auto saved = player_store->campaign_save(playing_mission_id, attempt_id, snapshot, &*session); !saved) {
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
        const auto* comparable = progress.best(playing_mission_id, {}, snapshot.puzzle.type);
        auto completed = player_store->campaign_finish(playing_mission_id, attempt_id, snapshot, *completion_time_ms);
        if (!completed) {
            UtilityFunctions::print("[Gridelium] campaign_finish ", completed.error().category().name(), " ", completed.error().value());
            notify_message("SAVE_ERROR");
            return false;
        }
        mission_previous_best = comparable ? std::optional{*comparable} : std::nullopt;
        mission_score_gain = std::max(0, completed->points - (best ? best->points : 0));
        mission_result = std::move(*completed);
        pending_finish = false;
        return true;
    }
    const auto written = session->won()
        ? player_store->finish_attempt(attempt_id, snapshot, *completion_time_ms)
        : player_store->save_attempt(attempt_id, snapshot, &*session);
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
    neon_board.hide();
    pause_ui_pending = true;
    clear_board_press();
    clear_cell_feedback();
    decimal_input.reset();
    board_panning = false;
    if (board_clip) {
        board_clip->hide();
    }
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
    if (screen == Screen::BookEdit) book_editor.flush_controls();
    if ((screen == Screen::BookEdit || screen == Screen::BookPreview) && book_editor.dirty()) {
        resolve_book_close([this] { show(Screen::WorkshopHome); close_requested(); });
        return;
    }
    if (quick_job) quick_job->worker.request_stop();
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
                                     std::function<void()> on_accept, const char* accept_key, const char* extra_key,
                                     std::function<void()> on_extra) {
    if (confirmation) {
        return;
    }
    clear_board_press();
    if (const auto* focus = get_viewport()->gui_get_focus_owner()) {
        confirmation_previous_focus = focus->get_instance_id();
    }
    if (form_frame) {
        form_frame->set_focus_behavior_recursive(FOCUS_BEHAVIOR_DISABLED);
        form_frame->set_mouse_behavior_recursive(MOUSE_BEHAVIOR_DISABLED);
    }
    confirmation_accept = std::move(on_accept);
    confirmation_alternative = std::move(on_extra);

    if (navigation) {
        navigation->set_focus_behavior_recursive(FOCUS_BEHAVIOR_DISABLED);
        navigation->set_mouse_behavior_recursive(MOUSE_BEHAVIOR_DISABLED);
    }
    auto* shade = memnew(ColorRect);
    const bool bureau = uses_bureau_ui();
    const bool neon = uses_neon_ui();
    shade->set_color(neon ? Color(0.031f, 0.018f, 0.066f, 0.86f) :
        bureau ? Color(0.025f, 0.06f, 0.10f, 0.84f) : Color(0.07f, 0.035f, 0.024f, 0.84f));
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
    const auto card_style = neon ? style(Color{"1f1335"}, Color{"b462e9"}) :
        bureau ? style(Color{"172b3d"}, Color{"7896ae"}) : style(Color{"332219"}, Color{"96704e"});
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
    if (extra_key) {
        confirmation_extra = action_button(actions, extra_key, false);
        confirmation_extra->connect("pressed", callable_mp(this, &GrideliumApp::confirmation_extra_action));
    }
    confirmation_confirm = action_button(actions, accept_key, true);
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
    confirmation_extra = nullptr;
    confirmation_alternative = {};
    confirmation_countdown = nullptr;
    confirmation_seconds_shown = -1;
    confirmation_accept = {};
    if (navigation) {
        navigation->set_focus_behavior_recursive(FOCUS_BEHAVIOR_INHERITED);
        navigation->set_mouse_behavior_recursive(MOUSE_BEHAVIOR_INHERITED);
    }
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
        std::array<Button*, 3> controls{confirmation_cancel, confirmation_confirm, confirmation_extra};
        if (confirmation_extra) std::swap(controls[1], controls[2]);
        const int count = confirmation_extra ? 3 : 2;
        int current = 0;
        while (current + 1 < count && !controls[current]->has_focus()) ++current;
        const int direction = code == KEY_LEFT || (code == KEY_TAB && key->is_shift_pressed()) ? -1 : 1;
        controls[(current + direction + count) % count]->grab_focus();
    } else if (code == KEY_ENTER || code == KEY_KP_ENTER) {
        get_viewport()->set_input_as_handled();
        if (confirmation_confirm->has_focus()) {
            confirm();
        } else if (confirmation_extra && confirmation_extra->has_focus()) {
            confirmation_extra_action();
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

void GrideliumApp::confirmation_extra_action() {
    const auto action = std::move(confirmation_alternative);
    dismiss_confirmation();
    if (action) action();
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
    if (screen == Screen::Workshop) {
        if (quick_book_current() && !quick_book->pages[0].objects.empty()) {
            if (const auto* sudoku = std::get_if<book::Sudoku>(&quick_book->pages[0].objects[0].data)) {
                puzzle = &sudoku->puzzle;
            }
        }
    } else if (session) {
        puzzle = &session->state().puzzle;
    }
    if (!puzzle) {
        return;
    }
    const auto code = puzzle_code(*puzzle);
    DisplayServer::get_singleton()->clipboard_set(String::utf8(code.c_str()));
    notify_message("CODE_COPIED");
}

String GrideliumApp::format_name(Format format) const {
    const auto size = String::num_int64(side(format));
    return size + String::utf8("×") + size;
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
    personal.controls = pending_controls;
    personal.controls.edge_pan = edge_pan_option->is_pressed();
    personal.controls.reduced_effects = reduced_effects_option->is_pressed();
    personal.controls.frontal = camera_view_option->get_selected() == 1;
    personal.controls.camera_speed = camera_speed_option->get_selected() + 1;
    personal.controls.orbit_speed = orbit_speed_option->get_selected() + 1;
    personal.controls.zoom_speed = zoom_speed_option->get_selected() + 1;
    personal.controls.spatial_quality = spatial_quality_option->get_selected();
    personal.controls.glow = glow_option->get_selected();
    if (!player_store || !player_store->save_player_preferences(personal)) {
        notify_message("SAVE_ERROR");
        return;
    }
    player_preferences_data = personal;
    if (uses_neon_ui()) {
        ui_theme.unref();
    }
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

} // namespace gridelium::presentation
