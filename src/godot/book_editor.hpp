#pragma once

#include "core/book.hpp"

#include <godot_cpp/classes/input_event.hpp>
#include <godot_cpp/classes/ref.hpp>
#include <godot_cpp/variant/rect2.hpp>
#include <godot_cpp/variant/string.hpp>

#include <atomic>
#include <cstdint>
#include <functional>
#include <future>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <thread>
#include <vector>

namespace godot {
class Button;
class Control;
class ImageTexture;
class Label;
class LineEdit;
class OptionButton;
class TextEdit;
class VBoxContainer;
}

namespace gridelium::presentation {

class GrideliumApp;

class BookEditor {
public:
    explicit BookEditor(GrideliumApp& app);
    ~BookEditor();
    void open(book::Book document, bool dirty);
    void enter();
    void leave();
    void layout();
    void draw();
    void draw_chrome();
    bool input(const godot::Ref<godot::InputEvent>& event);
    void process();
    void cancel_pointer();
    const book::Book& current() const;
    bool dirty() const;
    void mark_saved(std::string id, std::string name);
    void set_answers(bool include);
    void flush_controls();
    void import_image(book::ImageResource image);
    std::uint64_t get_instance_id() const;

private:
    enum class Action {
        Leave, Save, Preview, Undo, Redo, ZoomOut, ZoomIn, Fit, AddPage, CopyPage, DeletePage, PreviousPage,
        NextPage, ClearPage, Sudoku, Text, Decoration, Import, Duplicate, Erase, Bottom, Lower, Raise, Top,
        RegenObject, RegenPage, RegenBook, Cancel, ApplyText
    };
    enum class Field {
        X, Y, Width, Height, Angle, Margin, BackgroundStrength, Caption, Line, Block, Border, DigitScale,
        LineGray, FillGray, AlternateGray, TextSize, TextGray, Opacity, DecorGray, DecorStroke, Fill, Number
    };
    enum class Choice { Orientation, Background, Style, Typeface, Alignment, DecorKind, NewDifficulty, NewType, NewFormat, SudokuDifficulty };
    enum class DragMode { Move, Resize, Rotate, Pan };
    struct Drag {
        DragMode mode;
        godot::Vector2 mouse;
        godot::Vector2 pan;
        book::Geometry initial;
        book::Geometry candidate;
        std::size_t corner = 2;
    };
    struct JobState {
        std::atomic_size_t done{0};
        std::atomic_size_t total{0};
    };
    struct Job {
        std::shared_ptr<JobState> progress;
        std::future<std::optional<book::Book>> result;
        std::jthread worker;
    };

    void redraw_canvas();
    void command(int command);
    void choose(int index, int choice);
    void change_field(const godot::String& value, int kind);
    void leave_field(int kind);
    void toggle_field(bool value, int kind);
    void select_page(int index);
    void select_layer(int index);
    void populate_pages();
    void populate_properties();
    void invalidate(bool panels);
    void ensure_selection();
    void zoom_at(double multiplier, godot::Vector2 point);
    void begin_drag(godot::Vector2 point, bool pan_view);
    void update_drag(godot::Vector2 point);
    void finish_drag();
    void regenerate(book::RegenScope scope);
    void start_sudoku();
    void schedule_generation(std::function<std::optional<book::Book>(std::stop_token, const book::Progress&)> task);
    void update_toolbar();
    void apply_text();
    bool commit(book::Book candidate, bool panels = true);
    void apply_layer(book::Layer layer);
    const book::Page* page() const;
    const book::Object* object() const;
    std::size_t page_index() const;
    book::Point from_canvas(godot::Vector2 point) const;
    godot::Vector2 to_canvas(book::Point point) const;
    godot::Rect2 paper_rect() const;
    double canvas_scale() const;
    godot::String object_caption(const book::Object& object) const;
    godot::Button* button(godot::Control* parent, const char* key, Action action, const char* icon = nullptr);
    void numeric(godot::VBoxContainer* parent, const char* key, Field field, double value);
    void labelled_choice(godot::VBoxContainer* parent, const char* key, Choice choice,
                         std::initializer_list<const char*> keys, int selected_index);

    GrideliumApp& app;
    book::BookHistory history;
    std::optional<book::Book> saved;
    book::Id active_page = 0;
    book::Id selection = 0;
    Difficulty new_difficulty = Difficulty::Easy;
    PuzzleType new_type = PuzzleType::Classic;
    Format new_format = Format::Classic;
    std::optional<Drag> drag;
    bool space_pan = false;
    bool middle_drag = false;
    std::optional<Job> job;
    double zoom = 1;
    godot::Vector2 pan;
    godot::Control* root = nullptr;
    godot::Control* canvas_clip = nullptr;
    godot::Control* canvas = nullptr;
    godot::Control* panel_left = nullptr;
    godot::Control* panel_right = nullptr;
    godot::Control* top = nullptr;
    godot::VBoxContainer* thumbnails = nullptr;
    godot::VBoxContainer* properties = nullptr;
    godot::Label* status = nullptr;
    godot::Label* scale_label = nullptr;
    godot::Label* name_label = nullptr;
    godot::Button* save_button = nullptr;
    godot::Button* preview_button = nullptr;
    godot::Button* undo_button = nullptr;
    godot::Button* redo_button = nullptr;
    godot::Button* cancel_button = nullptr;
    godot::TextEdit* text_edit = nullptr;
    godot::OptionButton* layer_picker = nullptr;
    std::map<Field, godot::LineEdit*> numeric_fields;
    godot::Ref<godot::ImageTexture> texture;
    std::vector<godot::Button*> thumbnail_buttons;
    std::map<book::Id, godot::Ref<godot::ImageTexture>> thumbnail_cache;
    std::vector<std::size_t> thumbnail_order;
    std::size_t next_thumbnail = 0;
    bool refresh_texture = true;
    bool refresh_panels = false;
    bool refresh_pages = false;
};

} // namespace gridelium::presentation
