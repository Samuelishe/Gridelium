#pragma once

#include "board_space.hpp"
#include "number_glyphs.hpp"

#include "../core/campaign.hpp"
#include "../platform/books.hpp"
#include "../platform/profiles.hpp"
#include "book_editor.hpp"
#include "bureau_controls.hpp"

#include <godot_cpp/classes/control.hpp>
#include <godot_cpp/classes/font.hpp>
#include <godot_cpp/classes/input_event.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/theme.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/rect2.hpp>

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <future>
#include <map>
#include <optional>
#include <span>
#include <stop_token>
#include <thread>

namespace godot {
class AudioStreamPlayer;
class BaseButton;
class Button;
class Camera3D;
class CheckButton;
class FileDialog;
class InputEventMouseMotion;
class Label;
class LineEdit;
class LinkButton;
class Material;
class MeshInstance3D;
class Node3D;
class OptionButton;
class ScrollContainer;
class StyleBoxTexture;
class SubViewport;
class TextureRect;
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
    friend class BookEditor;
    enum class Screen {
        Menu, Setup, Game, Pause, Victory, Settings, Workshop, Profiles, Statistics,
        CampaignIntro, Chapters, Missions, Mission, Rankings, WorkshopHome, BookLibrary, BookEdit, BookPreview
    };
    enum class Command {
        Play, Continue, Workshop, Settings, Quit, Back, Home,
        Generate, Random, Advanced, Resume, SaveSettings, OpenData, Export, Print,
        Profiles, Statistics, ProfileCreate, ProfileRename, ProfileDelete, ProfileUse,
        ProfileSaveName, ProfileCancelName, CopyCode,
        Campaign, Rankings, CampaignTutorial, CampaignSkip, CampaignMap,
        CampaignStart, CampaignContinue, CampaignMissionRank, CampaignRetrySave, CancelGeneration, CampaignNext, CampaignReplay,
        ClassicMissionLaunch, ClassicMissionSetup, JournalOlder, JournalNewer,
        QuickPrint, WorkshopBack, BookLibrary, BookNew, BookOpen, BookRename, BookRenameSave,
        BookDuplicate, BookDelete, BookQuickEdit, BookQuickCancel
    };
    enum class TargetKind { None, Digit, Check, Reveal, Erase, Number, Pencil, Undo, Redo, Pause, Fit, Back, CellValue, CellNote };
    struct Target {
        TargetKind kind = TargetKind::None;
        int digit = 0;
        godot::Rect2 bounds{};
    };
    enum class Gesture { Click, Drag, Canceled };
    struct Press {
        Target target;
        godot::Vector2 start;
        int cell = -1;
        ActionKind digit_action = ActionKind::Enter;
        std::optional<Action> cell_action;
        bool right = false;
        Gesture gesture = Gesture::Click;
        Target cell_drag{};
    };
    struct GameLayout {
        godot::Rect2 board;
        godot::Rect2 board_view;
        godot::Rect2 rail;
        float rail_scale;
    };
    struct NeonBoard : BoardSpace {
        std::vector<godot::MeshInstance3D*> tiles;
        std::vector<godot::Vector3> centers;
        std::vector<float> lift;
        std::vector<int> cage;
        std::vector<int> sums;
        std::vector<int> tubes;
        std::vector<std::pair<godot::MeshInstance3D*, godot::MeshInstance3D*>> thermometers;
        std::array<godot::Ref<godot::Material>, 7> surfaces;
        std::vector<godot::Ref<godot::Material>> tube_lights;
        std::optional<Puzzle> puzzle;
        int mission = -1;
        godot::Node3D* scenery = nullptr;
        godot::Node3D* pulses = nullptr;
        bool scenery_glow = false;
    };
    struct ClassicLayout {
        godot::Vector2 origin;
        float scale;
        float compactness;
        godot::Rect2 board;
        godot::Rect2 tray;

        [[nodiscard]] godot::Rect2 box(float x, float y, float width, float height) const;
    };
    enum class ClassicArt { Desk, Frame, Ceramic, Tray, Keycap, Pencil, Eraser, Check, Reveal, Watch,
                            Medallion, Back, Pause, Undo, Redo, Count };
    enum class BureauArt { Board, Map, Setup, Victory, Records, Journal, File, Drawing, DraftMark,
                           Bronze, Silver, Gold, Platinum, Pencil, Eraser, Loupe, Caliper, Header, Preset, MenuHero, Count };
    enum class CellEffect { Place, Erase, Reveal, CheckCorrect, CheckWrong, Rebound };
    struct CellFeedback {
        CellEffect effect;
        std::int64_t started_ms;
        int duration_ms;
        Cell erased{};
        int rejected_digit = 0;
    };
    enum class ClassicMapArt { Desk, Case, Available, Locked, Selection, Completed, Lock, Bookmark, Back, Home, Action, Count };
    struct ClassicPaperLayout {
        godot::Vector2 origin;
        float scale;
        godot::Rect2 rect(float x, float y, float width, float height) const;
        int font(float size) const;
    };
    struct ClassicVictoryView {
        std::optional<int> chapter_points;
        int chapter_maximum = 0;
        int best = 0;
        std::optional<campaign::Preset> highest;
        bool new_best = false;
        const campaign::Mission* next = nullptr;
        std::int64_t started_ms = 0;
        godot::Button* back = nullptr;
        godot::Button* home = nullptr;
        godot::Button* next_button = nullptr;
        godot::Button* map = nullptr;
        godot::Button* retry = nullptr;
        godot::Button* replay = nullptr;
    };
    struct ClassicPresetCard {
        godot::Button* button = nullptr;
        bool held = false;
        float hover = 0;
        float press = 0;
    };
    struct ClassicPreparationView {
        godot::SubViewport* neon_preview = nullptr;
        const campaign::Mission* mission = nullptr;
        std::optional<campaign::Record> best;
        std::optional<int> archived_points;
        std::optional<campaign::Preset> saved_preset;
        PuzzleType saved_type = PuzzleType::Classic;
        godot::String saved_time;
        std::array<ClassicPresetCard, campaign::presets.size()> cards;
        godot::Button* back = nullptr;
        godot::Button* home = nullptr;
        godot::Button* start = nullptr;
        godot::Button* resume = nullptr;
        godot::Button* records = nullptr;
    };
    struct ClassicRecordBook {
        godot::Button* back = nullptr;
        godot::Button* home = nullptr;
        std::array<godot::Button*, 3> tabs{};
        std::array<godot::OptionButton*, 3> filters{};
        godot::ScrollContainer* scroll = nullptr;
        std::vector<campaign::RatingRow> rows;
        float row_scale = 0;
    };
    enum class JournalPage { Overview, Campaign, Free };
    struct JournalRow {
        std::array<godot::String, 5> fields;
        std::optional<campaign::Medal> medal;
        godot::String tooltip;
        campaign::Theme theme = campaign::Theme::Classic;
    };
    struct JournalChapter {
        int points = 0;
        int maximum = 0;
        int cleared = 0;
        int missions = 0;
        int archived = 0;
        std::size_t attempts = 0;
        std::array<int, 4> medals{};
        const campaign::Record* best = nullptr;
    };
    struct PlayerJournal {
        JournalPage page = JournalPage::Overview;
        godot::String name;
        bool free_missing = false;
        bool campaign_missing = false;
        ResultStatistics overview;
        ResultStatistics free_summary;
        std::array<int, 4> medals{};
        std::array<int, 3> distribution{};
        campaign::Progress progress;
        std::map<std::pair<std::string, PuzzleType>, std::size_t> mission_attempts;
        std::vector<JournalChapter> chapters;
        std::size_t chapter = 0;
        std::size_t current_chapter = 0;
        std::vector<AttemptResult> free;
        std::vector<ResultsFilter> assistance_filters;
        std::vector<JournalRow> recent;
        std::vector<JournalRow> rows;
        std::array<godot::String, 5> headings;
        godot::String notice;
        int history_page = 0;
        int history_pages = 1;
        godot::Button* back = nullptr;
        godot::Button* home = nullptr;
        godot::Button* previous = nullptr;
        godot::Button* next = nullptr;
        std::array<godot::Button*, 3> tabs{};
        std::array<godot::OptionButton*, 4> filters{};
        godot::ScrollContainer* scroll = nullptr;
        godot::VBoxContainer* list = nullptr;
    };
    struct ClassicMissionTile {
        const campaign::Mission* mission;
        godot::Button* button;
        int row;
        int column;
        int group_size;
        bool available;
        bool active;
        std::optional<int> best;
        std::optional<int> archived_points;
        godot::String requirement;
        float hover = 0;
        float pressed = 0;
    };
    struct ClassicMapView {
        std::vector<ClassicMissionTile> tiles;
        int completed = 0;
        int archived = 0;
        int points = 0;
        int maximum = 0;
        std::size_t selected = 0;
        godot::Button* back = nullptr;
        godot::Button* home = nullptr;
        godot::Button* launch = nullptr;
        godot::Button* setup = nullptr;
        godot::Button* ranking = nullptr;
        godot::Label* requirement = nullptr;
        std::array<godot::SubViewport*, 22> previews{};
        godot::Ref<godot::ImageTexture> neon_routes;
        godot::Rect2 neon_route_layout;
        godot::Vector2i neon_route_origin;
        std::uint32_t neon_route_state = 0;
    };
    struct MissionRequest {
        std::string id;
        campaign::Preset preset;
    };
    struct Generation {
        std::optional<MissionRequest> mission;
        Assist assist;
        AssistPreset preset;
        std::future<std::optional<Puzzle>> result;
        std::jthread worker;
    };
    struct WorkshopProgress {
        std::atomic<std::size_t> done{0};
        std::atomic<std::size_t> total{0};
    };
    struct QuickJob {
        book::QuickOptions options;
        std::shared_ptr<WorkshopProgress> progress;
        std::future<std::optional<book::Book>> result;
        std::jthread worker;
    };

    void show(Screen next);
    void handle_command(int command);
    void close_requested();
    void open_confirmation(const godot::String& message, bool display,
                           const godot::String& title = {}, std::function<void()> on_accept = {},
                           const char* accept_key = "CONFIRM", const char* extra_key = nullptr,
                           std::function<void()> on_extra = {});
    void dismiss_confirmation();
    void handle_confirmation_input(const godot::Ref<godot::InputEvent>& event);
    void update_confirmation_countdown(std::int64_t now);
    void confirm();
    void decline();
    void confirmation_extra_action();
    void request_puzzle(bool random);
    void request_mission(bool continue_existing);
    void generate_puzzle(Difficulty difficulty, std::uint64_t seed, Assist assist, AssistPreset preset,
                         std::optional<MissionRequest> mission = {},
                         std::optional<std::uint64_t> previous_puzzle = {}, Format format = Format::Classic,
                         PuzzleType type = PuzzleType::Classic);
    void free_type_changed(int index);
    godot::String puzzle_type_name(PuzzleType type) const;
    bool activate_chapter_shell(campaign::Theme theme);
    void cancel_generation();
    void collect_generation();
    void menu_form();
    void layout_menu();
    void draw_menu();
    void build_navigation();
    void navigate_back();
    void go_home();
    void select_settings_tab(int index);
    void start_puzzle();
    void start_mission(const MissionRequest& request, Puzzle puzzle);
    void enter_campaign_play(Session next, std::string id, std::string mission_id,
                             std::optional<campaign::Preset> preset_choice = {});
    bool return_to_campaign_map();
    bool begin_tutorial();
    bool finish_tutorial();
    bool persist();
    void pause();
    void present_pause();
    void resume();
    void change_language();
    void profiles_form();
    void statistics_form();
    void load_journal_overview(std::span<const campaign::Record> records);
    void select_journal_tab(int index);
    void select_journal_filter(int index, int filter);
    void turn_journal_history(int step);
    void refresh_journal();
    void layout_player_journal();
    void render_journal_rows();
    void draw_player_journal();
    void manage_profile(Command command);
    bool handle_campaign_command(Command command);
    void campaign_intro();
    void chapters_form();
    void missions_form();
    void mission_form();
    void classic_preparation_form(const campaign::Mission& mission, const CampaignState& data);
    void layout_classic_preparation();
    void draw_classic_preparation();
    void refresh_classic_preparation();
    void animate_classic_preparation(float delta);
    void hold_classic_preset(int index, bool held);
    const godot::Ref<godot::Texture2D>& classic_medal_texture(campaign::Medal medal);
    void rankings_form();
    void campaign_victory();
    bool preview_bureau_victory();
    bool open_inspection(const godot::PackedStringArray& arguments);
    bool inspect_input(const godot::Ref<godot::InputEvent>& event);
    godot::PackedStringArray pending_inspection;
    bool inspection_mode = false;
    bool inspect_progression = false;
    void classic_victory_form();
    void layout_classic_victory();
    void draw_classic_victory();
    void open_next_campaign_mission();
    void classic_record_book_form();
    void layout_classic_record_book();
    void draw_classic_record_book();
    void render_classic_record_rows();
    ClassicPaperLayout classic_paper_layout() const;
    void draw_classic_paper(const godot::Ref<godot::Texture2D>& image);
    godot::Button* classic_paper_button(const char* key, Command command, const char* asset, bool icon, bool light);
    godot::OptionButton* classic_paper_filter(const char* key);
    void place_classic_paper_control(godot::Control* control, const godot::Rect2& bounds);
    void classic_fitted_text(const godot::String& value, const godot::Rect2& box, int size, godot::Color color,
                             const godot::Ref<godot::Font>& face,
                             godot::HorizontalAlignment alignment = godot::HORIZONTAL_ALIGNMENT_CENTER);
    void free_theme_form();
    void campaign_pick_chapter(int index);
    void campaign_pick_mission(int index);
    void campaign_pick_preset(int index);
    void ranking_scope_changed(int index);
    void ranking_chapter_changed(int index);
    void ranking_mission_changed(int index);
    void ranking_preset_changed(int index);
    void refresh_rankings();
    void update_ranking_missions();
    void refresh_free_themes();
    void free_theme_changed(int index);
    void free_theme_visibility_changed(bool show_all);
    campaign::ContentAccess content_access() const;
    campaign::Theme free_board_theme() const;
    godot::String chapter_name(campaign::Theme theme) const;
    godot::String campaign_preset_name(campaign::Preset preset) const;
    godot::String campaign_puzzle_description(Difficulty difficulty) const;
    godot::String mission_name(int number) const;
    godot::String gate_text(const campaign::Gate& gate, const campaign::Progress& progress) const;
    void draw_tutorial_hint();
    bool tutorial_accepts_action(ActionKind kind, int cell, int digit) const;
    void tutorial_action(ActionKind kind, int cell, const ActionResult& outcome);
    void tutorial_highlight();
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
    void move_print_page(int direction);
    void enter_print_page(const godot::String& value);
    void build_print_preview_controls();
    void layout_print_preview();
    [[nodiscard]] godot::Rect2 print_view() const;
    [[nodiscard]] godot::Rect2 print_spread() const;
    [[nodiscard]] bool print_is_spread() const;
    void change_print_zoom(int direction);
    void zoom_print_at(float factor, godot::Vector2 anchor);
    bool handle_preview_input(const godot::Ref<godot::InputEvent>& event);
    bool handle_preview_key(const godot::Ref<godot::InputEventKey>& key);
    void change_print_sides(int index);
    void choose_answer(bool checked);
    void refresh_advanced(bool toggled);
    void update_preset(int index);
    void set_assist_controls(const Assist& policy);
    void update_limit_fields();
    void mark_custom_assist();
    void update_resolution_visibility(int mode);
    void copy_puzzle_code();
    bool handle_workshop_command(Command command);
    void workshop_home();
    void quick_print_form();
    void book_library_form();
    void book_preview_form();
    void request_quick_book(bool replace);
    void queue_quick_book();
    void start_quick_book();
    void collect_quick_book();
    [[nodiscard]] bool quick_book_current() const;
    void select_saved_book(int index);
    void handle_library_action(Command command);
    void open_book(book::Book book, bool dirty);
    bool save_book();
    void preview_book();
    void close_book_editor();
    void resolve_book_close(std::function<void()> leave);
    void choose_book_image();
    void import_book_image(const godot::String& path);
    void open_export_dialog();
    void reset_workshop();
    godot::Ref<godot::ImageTexture> book_page_texture(const book::Book& book, std::size_t page, int width,
                                                     bool answers = false);
    godot::Ref<godot::ImageTexture> ink_page_texture(const book::InkPage& page, int width);
    void notify_message(const char* key);
    void layout_changed();

    godot::String text(const char* key) const;
    godot::String assistance_name(AssistPreset preset) const;
    godot::String difficulty_name(Difficulty difficulty) const;
    godot::String format_name(Format format) const;
    godot::VBoxContainer* new_column(float width, bool fixed_actions = false);
    godot::Label* label(godot::VBoxContainer* parent, const godot::String& name, int size, bool subdued = false);
    godot::Button* button(godot::Control* parent, const char* key, Command command, bool primary = false);
    godot::Button* action_button(godot::Control* parent, const char* key, bool primary);
    godot::OptionButton* options(godot::VBoxContainer* parent, const char* caption, bool inline_label = false);
    godot::CheckButton* toggle(godot::VBoxContainer* parent, const char* key, bool checked);
    godot::LineEdit* field(godot::VBoxContainer* parent, const char* caption, const godot::String& value, int max_size);
    void setup_form();
    void settings_form();
    void controls_form(godot::VBoxContainer* page);
    void begin_binding(int index);
    void refresh_bindings();
    void reset_controls();
    bool capture_binding(const godot::Ref<godot::InputEventKey>& event);
    bool binding_pressed(Binding binding, const godot::Ref<godot::InputEventKey>& event) const;
    Controls pending_controls;
    std::optional<std::size_t> binding_capture;
    std::array<godot::Button*, binding_count> binding_buttons{};
    godot::CheckButton* edge_pan_option = nullptr;
    godot::CheckButton* reduced_effects_option = nullptr;
    godot::OptionButton* camera_view_option = nullptr;
    godot::OptionButton* camera_speed_option = nullptr;
    godot::OptionButton* orbit_speed_option = nullptr;
    godot::OptionButton* zoom_speed_option = nullptr;
    godot::OptionButton* spatial_quality_option = nullptr;
    godot::OptionButton* glow_option = nullptr;
    void create_theme();
    void style_neon_controls();

    void draw_background();
    campaign::Theme ui_theme_context() const;
    bool workshop_screen() const;
    void draw_workshop_chrome();
    void draw_workshop_panel(const godot::Rect2& rect, bool stage);
    void style_workshop_controls();
    std::array<godot::Ref<godot::Texture2D>, 3> workshop_textures;
    void draw_board();
    void draw_grid();
    bool uses_neon_board() const;
    void update_neon_view();
    void hide_neon_view();
    void tick_neon(double delta);
    void draw_neon_digits();
    void draw_neon_panel(const godot::Rect2& bounds, godot::Color fill, godot::Color edge, float cut = 10);
    void draw_neon_background();
    void draw_neon_illustration(const godot::Rect2& bounds, float opacity = 1.0f);
    void draw_neon_workshop_art(const godot::Rect2& bounds, float opacity);
    void draw_neon_pedestal(const godot::Rect2& bounds, float scale, godot::Color tint);
    void draw_neon_form(const char* heading);
    godot::Ref<godot::Texture2D> neon_illustration;
    godot::Ref<godot::Texture2D> neon_workshop_art;
    godot::Ref<godot::Texture2D> neon_wordmark;
    bool uses_neon_ui() const;
    const godot::Ref<godot::Texture2D>& neon_medal(campaign::Medal medal);
    void layout_neon_map();
    void draw_neon_map();
    void prepare_neon_map_preview(int mission);
    godot::SubViewport* make_neon_preview(int mission);
    godot::String neon_mission_name(int mission) const;
    NumberGlyphs number_glyphs;
    godot::Ref<godot::Font> neon_display;
    godot::Ref<godot::Texture2D> neon_map_terraces;
    godot::Ref<godot::Texture2D> neon_spill;
    std::int64_t next_neon_preview_ms = 0;
    void animate_neon_preview(std::int64_t now);
    godot::Ref<godot::Texture2D> neon_action_icon(Command action);
    void draw_neon_tool(TargetKind kind, const godot::Rect2& bounds, const godot::String& title,
        float scale, bool enabled);
    void layout_neon_preparation();
    void draw_neon_preparation();
    void layout_neon_victory();
    void draw_neon_victory();
    std::array<godot::Ref<godot::Texture2D>, 4> neon_medals;
    std::array<godot::Ref<godot::Texture2D>, 7> neon_tools;
    int neon_cell_at(godot::Vector2 cursor) const;
    int neon_note_at(int cell, godot::Vector2 cursor) const;
    godot::Rect2 neon_glyph_at(int cell, int digit = 0) const;
    void reveal_neon_cell();
    NeonBoard neon_board;
    [[nodiscard]] bool uses_classic_presentation() const;
    [[nodiscard]] ClassicLayout classic_layout() const;
    [[nodiscard]] godot::Rect2 classic_target_rect(const ClassicLayout& layout, TargetKind kind, int digit = 0) const;
    void load_classic_art();
    const godot::Ref<godot::Texture2D>& classic_texture(ClassicArt asset) const;
    void draw_classic_desk();
    void draw_classic_board();
    void draw_classic_drag();
    void start_cell_feedback(Action action, Cell before, const ActionResult& result, std::int64_t now);
    void clear_cell_feedback();
    void draw_erase_effect(const Cell& erased, const godot::Rect2& square, float progress, bool classic);
    void draw_rebound(int digit, const godot::Rect2& square, float progress, bool classic);
    void draw_classic_feedback(CellEffect effect, const godot::Rect2& square, float progress);
    void draw_classic_target(const ClassicLayout& layout, TargetKind kind, const char* label_key = nullptr,
                             int digit = 0, int uses_left = 0);
    void draw_classic_tile(const godot::Rect2& bounds, float tint, godot::Color highlight);
    bool uses_bureau_ui() const;
    bool uses_bureau_board() const;
    const godot::Ref<godot::Texture2D>& bureau_art(BureauArt asset);
    godot::Ref<godot::Font> bureau_font(bool bold = false);
    const godot::Ref<godot::StyleBox>& bureau_control_style(BureauFinish finish, BureauControl state = BureauControl::Normal);
    void fit_bureau_button(godot::Button* button, int preferred);
    void bureau_sprite(BureauArt asset, const godot::Rect2& box, godot::Color tint = godot::Color(1, 1, 1));
    void bureau_header(const godot::String& title, float x = 460, float width = 755);
    void bureau_drawing(const godot::Rect2& box, bool light);
    const godot::Ref<godot::Texture2D>& chapter_medal(campaign::Theme theme, campaign::Medal medal);
    GameLayout bureau_game_layout() const;
    godot::Rect2 bureau_target_rect(TargetKind kind, int digit) const;
    void draw_bureau_board();
    void draw_bureau_map();
    void draw_bureau_preparation();
    void draw_bureau_victory();
    void replay_accepted_mission();
    void draw_classic_dividers(float side, float step);
    void classic_pause_form();
    void draw_classic_pause();
    void classic_map_form(const campaign::Chapter& chapter, const CampaignState& data);
    void layout_classic_map();
    void draw_classic_map();
    void animate_classic_map(float delta);
    void select_classic_mission(int index);
    void classic_mission_command(Command command);
    const godot::Ref<godot::Texture2D>& classic_map_texture(ClassicMapArt asset) const;
    void update_grid_view();
    void pan_board(godot::Vector2 by);
    void zoom_board(godot::Vector2 anchor, float factor);
    void show_selected_cell();
    [[nodiscard]] Format board_format() const;
    void draw_workshop();
    void draw_target(const Target& target, const godot::String& title, float scale, bool active = false);
    void draw_text_at(const godot::String& title, godot::Vector2 point, int size, godot::Color color);
    void draw_centered(const godot::String& title, const godot::Rect2& rect, int size, godot::Color color);
    static void centered_on(godot::CanvasItem& canvas, const godot::String& title, const godot::Rect2& rect,
                            int size, godot::Color color, godot::Ref<godot::Font> font = {});
    void fill_panel(const godot::Rect2& rect, godot::Color background, godot::Color rim, int radius = 10);
    GameLayout game_layout() const;
    Target target_at(godot::Vector2 cursor) const;
    godot::Rect2 target_rect(TargetKind kind, int digit = 0) const;
    bool target_enabled(TargetKind kind) const;
    bool accepts_drop(TargetKind kind, int cell) const;
    ActionKind drag_entry(const Press& gesture, bool ctrl) const;
    bool dragging_note() const;
    int cell_at(godot::Vector2 cursor) const;
    int note_at(int cell, godot::Vector2 cursor) const;
    int value_at(int cell, godot::Vector2 cursor) const;
    void handle_mouse(const godot::Ref<godot::InputEventMouseButton>& event);
    void handle_motion(const godot::Ref<godot::InputEventMouseMotion>& event);
    void update_board_press();
    void clear_board_press();
    void handle_key(const godot::Ref<godot::InputEventKey>& event);
    void perform_target(Target target, int cell, ActionKind digit_action = ActionKind::Enter, bool mouse_input = false);
    void dispatch(ActionKind action, int cell = -1, int digit = 0, bool mouse_input = false);
    void dispatch(Action action, bool mouse_input);
    void play_sound(int sound);
    static std::int64_t now_ms();

    Screen screen = Screen::Menu;
    Settings settings;
    bool dev_mode = false;
    std::optional<Settings> display_restore;
    std::int64_t confirm_until_ms = 0;
    std::function<void()> confirmation_accept;
    std::function<void()> confirmation_alternative;
    std::uint64_t confirmation_previous_focus = 0;
    std::optional<Profiles> player_store;
    PlayerPreferences player_preferences_data;
    std::string attempt_id;
    std::string loaded_profile_id;
    std::optional<std::int64_t> completion_time_ms;
    std::optional<Session> session;
    std::optional<ActiveAttempt> suspended_free;
    std::string selected_chapter_id;
    std::string selected_mission_id;
    campaign::Preset selected_campaign_preset = campaign::Preset::Easy;
    std::string playing_mission_id;
    std::optional<campaign::Preset> playing_preset;
    bool tutorial_playing = false;
    int tutorial_stage = 0;
    int tutorial_cell = -1;
    int tutorial_reveal_cell = -1;
    std::optional<campaign::Record> mission_result;
    std::optional<campaign::Record> mission_previous_best;
    int mission_score_gain = 0;
    campaign::Theme board_theme = campaign::Theme::Classic;
    campaign::Theme shell_theme = campaign::Theme::Classic;
    int ranking_scope = 0;
    int ranking_chapter = 0;
    int ranking_mission = 0;
    int ranking_preset = 0;
    bool ranking_from_mission = false;
    campaign::Theme ranking_theme = campaign::Theme::Classic;
    Screen ranking_return = Screen::Mission;
    godot::VBoxContainer* ranking_body = nullptr;
    godot::OptionButton* ranking_mission_option = nullptr;
    godot::Control* ranking_chapter_box = nullptr;
    godot::Control* ranking_mission_box = nullptr;
    godot::Control* ranking_preset_box = nullptr;
    godot::OptionButton* mission_preset_option = nullptr;
    godot::Label* mission_setup_description = nullptr;
    std::vector<std::pair<Profile, campaign::Progress>> ranking_profiles;
    std::vector<std::string> ranking_errors;
    std::vector<campaign::Theme> free_theme_options;
    godot::OptionButton* free_theme_option = nullptr;
    godot::CheckButton* free_theme_visibility = nullptr;
    std::string chosen_profile_id;
    std::optional<Command> profile_name_action;
    godot::OptionButton* profile_option = nullptr;
    godot::LineEdit* profile_name = nullptr;
    bool pending_finish = false;
    bool pause_ui_pending = false;
    bool close_on_confirm = false;
    std::optional<Puzzle> pending_puzzle;
    Assist pending_assist{};
    AssistPreset pending_preset = AssistPreset::None;
    std::optional<Generation> generation;
    BookEditor book_editor{*this};
    std::optional<book::Book> quick_book;
    book::QuickOptions quick_options;
    std::optional<book::QuickOptions> applied_quick_options;
    std::optional<std::int64_t> quick_update_due;
    bool quick_replace = false;
    bool valid_quick_input = false;
    std::optional<QuickJob> quick_job;
    book::InkDocument print_ink;
    godot::Ref<godot::ImageTexture> print_texture;
    int print_texture_width = 0;
    std::size_t print_texture_page = 0;
    godot::Ref<godot::ImageTexture> reverse_texture;
    std::vector<books::SavedBook> book_entries;
    std::string selected_book_id;
    bool renaming_book = false;
    Screen book_exit = Screen::WorkshopHome;
    std::size_t print_page = 0;
    bool print_answer = false;
    bool quick_answers = false;
    bool print_requested = false;
    int print_sides = 0;
    bool workshop_advanced = false;
    godot::String workshop_code;

    godot::Ref<godot::Theme> ui_theme;
    campaign::Theme controls_theme = campaign::Theme::Classic;
    bool controls_in_workshop = false;
    godot::Ref<godot::Font> display_font;
    godot::Ref<godot::Texture2D> menu_art;
    godot::Ref<godot::Texture2D> menu_mark;
    godot::Control* navigation = nullptr;
    godot::Label* menu_title = nullptr;
    godot::Label* greeting = nullptr;
    godot::LinkButton* player_link = nullptr;
    std::vector<godot::Button*> menu_items;
    godot::Button* menu_rankings = nullptr;
    godot::Button* menu_statistics = nullptr;
    std::array<godot::Control*, 6> settings_pages{};
    std::array<godot::Button*, 6> settings_tabs{};
    godot::Button* settings_apply = nullptr;
    int settings_tab = 0;
    godot::VBoxContainer* column = nullptr;
    godot::VBoxContainer* form_actions = nullptr;
    godot::Control* form_frame = nullptr;
    float form_width = 0;
    godot::VBoxContainer* advanced = nullptr;
    godot::CheckButton* advanced_toggle = nullptr;
    godot::OptionButton* difficulty_option = nullptr;
    godot::OptionButton* free_format_option = nullptr;
    godot::OptionButton* free_type_option = nullptr;
    godot::Button* generation_cancel_button = nullptr;
    godot::OptionButton* assistance_option = nullptr;
    godot::LineEdit* seed_field = nullptr;
    godot::LineEdit* check_limit = nullptr;
    godot::LineEdit* reveal_limit = nullptr;
    godot::OptionButton* check_mode_option = nullptr;
    godot::OptionButton* reveal_mode_option = nullptr;
    godot::CheckButton* block_toggle = nullptr;
    godot::CheckButton* highlight_toggle = nullptr;
    godot::CheckButton* paper_answer = nullptr;
    godot::Control* print_preview_controls = nullptr;
    godot::Control* print_clip = nullptr;
    godot::Control* print_footer = nullptr;
    godot::Control* print_canvas = nullptr;
    godot::Button* print_zoom_out = nullptr;
    godot::Button* print_zoom_in = nullptr;
    godot::Button* print_fit = nullptr;
    float print_zoom = 1.0f;
    godot::Vector2 print_pan{};
    bool print_panning = false;
    godot::Button* previous_page_button = nullptr;
    godot::Button* next_page_button = nullptr;
    godot::LineEdit* print_page_field = nullptr;
    godot::Label* print_page_count = nullptr;
    godot::Label* print_side_label = nullptr;
    godot::OptionButton* print_scope_option = nullptr;
    godot::OptionButton* quick_count_option = nullptr;
    godot::OptionButton* quick_type_option = nullptr;
    godot::OptionButton* quick_format_option = nullptr;
    godot::OptionButton* quick_style_option = nullptr;
    godot::OptionButton* quick_orientation_option = nullptr;
    godot::LineEdit* quick_pages_field = nullptr;
    godot::Button* quick_generate_button = nullptr;
    godot::Button* quick_edit_button = nullptr;
    godot::Button* quick_copy_button = nullptr;
    godot::Label* quick_layout_warning = nullptr;
    godot::LineEdit* book_name_field = nullptr;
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
    godot::Button* confirmation_extra = nullptr;
    godot::Label* confirmation_countdown = nullptr;
    std::int64_t confirmation_seconds_shown = -1;
    godot::FileDialog* file_dialog = nullptr;
    godot::AudioStreamPlayer* audio = nullptr;
    godot::Label* status = nullptr;
    const char* message_key = nullptr;
    std::int64_t message_until_ms = 0;
    std::int64_t next_background_save_ms = 0;

    int selected = 0;
    bool selection_active = true;
    bool pencil = false;
    bool eraser_active = false;
    struct DecimalInput {
        ActionKind action;
        int value = 0;
        int length = 0;
    };
    std::optional<DecimalInput> decimal_input;
    godot::Control* board_clip = nullptr;
    godot::Control* board_canvas = nullptr;
    godot::Control* classic_drag_layer = nullptr;
    std::array<std::optional<CellFeedback>, max_side * max_side> cell_feedback;
    std::array<godot::Ref<godot::Texture2D>, static_cast<std::size_t>(ClassicArt::Count)> classic_art;
    std::array<godot::Ref<godot::Texture2D>, static_cast<std::size_t>(BureauArt::Count)> bureau_textures;
    std::array<godot::Ref<godot::StyleBox>, static_cast<std::size_t>(BureauFinish::Count) *
        static_cast<std::size_t>(BureauControl::Count)> bureau_control_styles;
    std::array<godot::Ref<godot::Font>, 2> bureau_fonts;
    godot::Ref<godot::Font> classic_font;
    godot::Ref<godot::Font> classic_bold;
    godot::Ref<godot::Font> classic_italic;
    godot::Ref<godot::Font> classic_numerals;
    godot::Ref<godot::Font> classic_regular_numerals;
    std::optional<ClassicMapView> classic_map;
    std::optional<ClassicPreparationView> classic_preparation;
    std::optional<ClassicVictoryView> classic_victory;
    std::optional<ClassicRecordBook> classic_record_book;
    std::optional<PlayerJournal> player_journal;
    godot::Ref<godot::Texture2D> journal_desk;
    godot::Ref<godot::Texture2D> journal_nameplate;
    godot::Ref<godot::Texture2D> classic_award_case;
    godot::Ref<godot::Texture2D> classic_award_laurel;
    godot::Ref<godot::Texture2D> classic_award_plaque;
    std::array<godot::Ref<godot::Texture2D>, 4> classic_medals;
    godot::Ref<godot::Texture2D> classic_preparation_desk;
    godot::Ref<godot::Texture2D> classic_preset_ceramic;
    godot::Ref<godot::Texture2D> classic_preset_brass;
    godot::Ref<godot::Texture2D> classic_preset_checkmark;
    godot::Ref<godot::Texture2D> classic_mission_chip;
    godot::Ref<godot::Texture2D> classic_preparation_laurel;
    godot::Ref<godot::Texture2D> classic_book_cover;
    godot::Ref<godot::Texture2D> classic_book_laurel;
    std::array<godot::Ref<godot::Texture2D>, static_cast<std::size_t>(ClassicMapArt::Count)> classic_map_art;
    float board_zoom = 1.0f;
    godot::Vector2 board_offset{};
    bool board_panning = false;
    godot::Vector2 pointer{-1, -1};
    std::optional<Press> press;
    int hover_value = 0;
    int keyboard_value = 0;
    int effect_cell = -1;
    Feedback effect = Feedback::None;
    std::vector<int> blockers;
    std::int64_t effect_until_ms = 0;
    std::int64_t refusal_until_ms = 0;
    std::optional<Refusal> refusal;
    godot::String refusal_text() const;
    void draw_refusal(godot::Rect2 bounds, int font_size, godot::Color tint);
    std::int64_t incorrect_until_ms = 0;
};

} // namespace gridelium::presentation
