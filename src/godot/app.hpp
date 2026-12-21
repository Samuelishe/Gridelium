#pragma once

#include "../core/game.hpp"
#include "../platform/printing.hpp"
#include "../platform/profiles.hpp"

#include <godot_cpp/classes/control.hpp>
#include <godot_cpp/classes/input_event.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/theme.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/rect2.hpp>

#include <cstdint>
#include <functional>
#include <future>
#include <optional>
#include <stop_token>
#include <thread>

namespace godot {
class AudioStreamPlayer;
class BaseButton;
class Button;
class CheckButton;
class FileDialog;
class InputEventMouseMotion;
class Label;
class LineEdit;
class OptionButton;
class VBoxContainer;
}

namespace gridelium::presentation {

class GrideliumApp final : public godot::Control {
    GDCLASS(GrideliumApp, godot::Control)

public:
    void _ready() override;
    void _process(double delta) override;
    void _draw() override;
    void _input(const godot::Ref<godot::InputEvent>& event) override;

protected:
    static void _bind_methods();
    void _notification(int what);

private:
    enum class Screen { Menu, Setup, Game, Pause, Victory, Settings, Workshop, About, Profiles, Statistics };
    enum class Command {
        Play, Continue, Workshop, Settings, About, Quit, Menu, BackToSetup,
        Generate, Random, Advanced, Resume, SaveSettings, OpenData, Export, Print,
        Profiles, Statistics, ProfileCreate, ProfileRename, ProfileDelete, ProfileUse,
        ProfileSaveName, ProfileCancelName, CopyCode
    };
    enum class TargetKind { None, Digit, Check, Reveal, Erase, Number, Pencil, Undo, Redo, Pause };
    struct Target {
        TargetKind kind = TargetKind::None;
        int digit = 0;
        godot::Rect2 bounds{};
    };
    struct Press {
        Target target;
        godot::Vector2 start;
        bool note = false;
        bool right = false;
        bool dragging = false;
    };
    struct GameLayout {
        godot::Rect2 board;
        godot::Rect2 rail;
        float rail_scale;
    };
    struct Generation {
        bool workshop;
        Assist assist;
        AssistPreset preset;
        std::future<std::optional<Puzzle>> result;
        std::jthread worker;
    };

    void show(Screen next);
    void handle_command(int command);
    void close_requested();
    void open_confirmation(const godot::String& message, bool display,
                           const godot::String& title = {}, std::function<void()> on_accept = {});
    void dismiss_confirmation();
    void handle_confirmation_input(const godot::Ref<godot::InputEvent>& event);
    void update_confirmation_countdown(std::int64_t now);
    void confirm();
    void decline();
    void request_puzzle(bool random, bool workshop);
    void collect_generation();
    void start_puzzle();
    bool persist();
    void pause();
    void present_pause();
    void resume();
    void change_language();
    void profiles_form();
    void statistics_form();
    void select_statistics_filter(int index, bool assistance);
    void refresh_statistics();
    void manage_profile(Command command);
    void submit_profile_name(const godot::String& value);
    void select_profile(const std::string& id, bool discard_unsaved = false);
    void apply_profile(PlayerPreferences preferences, std::optional<ActiveAttempt> loaded);
    bool save_display_settings();
    void apply_display(const Settings& candidate);
    void save_preferences();
    void export_selected(const godot::String& path);
    void update_print_preview();
    void print_preview();
    void select_print_page(int page);
    void choose_answer(bool checked);
    void refresh_advanced(bool toggled);
    void update_preset(int index);
    void set_assist_controls(const Assist& policy);
    void update_limit_fields();
    void mark_custom_assist();
    void update_resolution_visibility(int mode);
    void copy_puzzle_code();
    void notify_message(const char* key);
    void layout_changed();

    godot::String text(const char* key) const;
    godot::String assistance_name(AssistPreset preset) const;
    godot::String difficulty_name(Difficulty difficulty) const;
    godot::VBoxContainer* new_column(float width, bool centered = false, bool fixed_actions = false);
    godot::Label* label(godot::VBoxContainer* parent, const godot::String& name, int size, bool subdued = false);
    godot::Button* button(godot::Control* parent, const char* key, Command command, bool primary = false);
    godot::Button* action_button(godot::Control* parent, const char* key, bool primary);
    godot::OptionButton* options(godot::VBoxContainer* parent, const char* caption);
    godot::CheckButton* toggle(godot::VBoxContainer* parent, const char* key, bool checked);
    godot::LineEdit* field(godot::VBoxContainer* parent, const char* caption, const godot::String& value, int max_size);
    void setup_form(bool workshop);
    void settings_form();
    void create_theme();

    void draw_background();
    void draw_cover();
    void draw_board();
    void draw_workshop();
    void draw_target(const Target& target, const godot::String& title, float scale, bool active = false);
    void draw_text_at(const godot::String& title, godot::Vector2 point, int size, godot::Color color);
    void draw_centered(const godot::String& title, const godot::Rect2& rect, int size, godot::Color color);
    void fill_panel(const godot::Rect2& rect, godot::Color background, godot::Color rim, int radius = 10);
    GameLayout game_layout() const;
    Target target_at(godot::Vector2 cursor) const;
    godot::Rect2 target_rect(TargetKind kind, int digit = 0) const;
    bool target_enabled(TargetKind kind) const;
    bool accepts_drop(Target target, int cell, bool note) const;
    int cell_at(godot::Vector2 cursor) const;
    int note_at(int cell, godot::Vector2 cursor) const;
    int value_at(int cell, godot::Vector2 cursor) const;
    void handle_mouse(const godot::Ref<godot::InputEventMouseButton>& event);
    void handle_motion(const godot::Ref<godot::InputEventMouseMotion>& event);
    void handle_key(const godot::Ref<godot::InputEventKey>& event);
    void perform_target(Target target, int cell, bool note);
    void dispatch(ActionKind action, int cell = -1, int digit = 0);
    void play_sound(int sound);
    static std::int64_t now_ms();

    Screen screen = Screen::Menu;
    Settings settings;
    std::optional<Settings> display_restore;
    std::int64_t confirm_until_ms = 0;
    std::function<void()> confirmation_accept;
    std::uint64_t confirmation_previous_focus = 0;
    std::optional<Profiles> player_store;
    PlayerPreferences player_preferences_data;
    std::string attempt_id;
    std::string loaded_profile_id;
    std::optional<std::int64_t> completion_time_ms;
    std::optional<Session> session;
    std::string chosen_profile_id;
    std::optional<Command> profile_name_action;
    godot::OptionButton* profile_option = nullptr;
    godot::LineEdit* profile_name = nullptr;
    godot::VBoxContainer* statistics_body = nullptr;
    std::vector<AttemptResult> player_results;
    std::vector<ResultsFilter> assistance_filters;
    int difficulty_filter = 0;
    int assistance_filter = 0;
    bool pending_finish = false;
    bool pause_ui_pending = false;
    bool close_on_confirm = false;
    std::optional<Puzzle> pending_puzzle;
    Assist pending_assist{};
    AssistPreset pending_preset = AssistPreset::None;
    std::optional<Generation> generation;
    std::optional<Puzzle> print_puzzle;
    PrintDocument document;
    std::size_t print_page = 0;
    bool print_answer = false;
    bool print_requested = false;
    bool workshop_advanced = false;
    godot::String workshop_code;

    godot::Ref<godot::Theme> ui_theme;
    godot::VBoxContainer* column = nullptr;
    godot::VBoxContainer* form_actions = nullptr;
    godot::Control* form_frame = nullptr;
    float form_width = 0;
    bool form_centered = false;
    godot::VBoxContainer* advanced = nullptr;
    godot::CheckButton* advanced_toggle = nullptr;
    godot::OptionButton* difficulty_option = nullptr;
    godot::OptionButton* assistance_option = nullptr;
    godot::LineEdit* seed_field = nullptr;
    godot::LineEdit* check_limit = nullptr;
    godot::LineEdit* reveal_limit = nullptr;
    godot::OptionButton* check_mode_option = nullptr;
    godot::OptionButton* reveal_mode_option = nullptr;
    godot::CheckButton* block_toggle = nullptr;
    godot::CheckButton* highlight_toggle = nullptr;
    godot::CheckButton* paper_answer = nullptr;
    godot::OptionButton* paper_page_option = nullptr;
    godot::Button* export_button = nullptr;
    godot::Button* print_button = nullptr;
    godot::OptionButton* language_option = nullptr;
    godot::OptionButton* panel_option = nullptr;
    godot::OptionButton* display_option = nullptr;
    godot::OptionButton* resolution_option = nullptr;
    godot::VBoxContainer* resolution_fields = nullptr;
    godot::CheckButton* sound_option = nullptr;
    godot::Control* confirmation = nullptr;
    godot::Button* confirmation_confirm = nullptr;
    godot::Button* confirmation_cancel = nullptr;
    godot::Label* confirmation_countdown = nullptr;
    std::int64_t confirmation_seconds_shown = -1;
    godot::FileDialog* file_dialog = nullptr;
    godot::AudioStreamPlayer* audio = nullptr;
    godot::Label* status = nullptr;
    const char* message_key = nullptr;
    std::int64_t message_until_ms = 0;
    std::int64_t next_background_save_ms = 0;

    int selected = 0;
    bool pencil = false;
    godot::Vector2 pointer{-1, -1};
    std::optional<Press> press;
    int hover_value = 0;
    int keyboard_value = 0;
    int effect_cell = -1;
    Feedback effect = Feedback::None;
    std::vector<int> blockers;
    std::int64_t effect_until_ms = 0;
    std::int64_t incorrect_until_ms = 0;
};

} // namespace gridelium::presentation
