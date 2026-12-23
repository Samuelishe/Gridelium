#include "book_editor.hpp"

#include "app.hpp"

#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/check_button.hpp>
#include <godot_cpp/classes/color_rect.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/input_event_mouse_motion.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/option_button.hpp>
#include <godot_cpp/classes/scroll_container.hpp>
#include <godot_cpp/classes/style_box.hpp>
#include <godot_cpp/classes/text_edit.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/v_box_container.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <numbers>
#include <random>
#include <utility>

using namespace godot;

namespace gridelium::presentation {
namespace {

const Color panel = Color::hex(0x4d3526ff);
const Color guide = Color::hex(0xb28159ff);
const Color handle = Color::hex(0xf0bd86ff);
constexpr float rotate_offset = 22;
constexpr std::array puzzle_formats{Format::Classic, Format::Large, Format::ExtraLarge};
constexpr std::array decor_names{"BK_DECOR_FRAME", "BK_DECOR_STAR", "BK_DECOR_MOON", "BK_DECOR_PLANET",
                                  "BK_DECOR_PUMPKIN", "BK_DECOR_GHOST", "BK_DECOR_PALM", "BK_DECOR_CIRCUIT"};

String from_utf8(const std::string& source) {
    return String::utf8(source.c_str());
}

std::string to_utf8(const String& source) {
    const auto utf8 = source.utf8();
    return {utf8.get_data(), static_cast<std::size_t>(utf8.length())};
}

void remove_children(Node* parent) {
    while (parent->get_child_count() > 0) {
        auto* node = parent->get_child(0);
        parent->remove_child(node);
        node->queue_free();
    }
}

HBoxContainer* row(Control* parent, int spacing = 6) {
    auto* result = memnew(HBoxContainer);
    result->add_theme_constant_override("separation", spacing);
    parent->add_child(result);
    return result;
}

VBoxContainer* stack(Control* parent) {
    auto* result = memnew(VBoxContainer);
    result->add_theme_constant_override("separation", 5);
    parent->add_child(result);
    return result;
}

VBoxContainer* scroll_stack(Control* parent) {
    auto* scroll = memnew(ScrollContainer);
    scroll->set_horizontal_scroll_mode(ScrollContainer::SCROLL_MODE_DISABLED);
    scroll->set_vertical_scroll_mode(ScrollContainer::SCROLL_MODE_RESERVE);
    scroll->set_follow_focus(true);
    scroll->set_v_size_flags(Control::SIZE_EXPAND_FILL);
    parent->add_child(scroll);
    auto* result = stack(scroll);
    result->set_h_size_flags(Control::SIZE_EXPAND_FILL);
    return result;
}

book::Page* page_by_id(book::Book& document, book::Id id) {
    const auto found = std::ranges::find(document.pages, id, &book::Page::id);
    return found == document.pages.end() ? nullptr : &*found;
}

book::Object* object_by_id(book::Book& document, book::Id page, book::Id object) {
    auto* current = page_by_id(document, page);
    if (!current) {
        return nullptr;
    }
    const auto found = std::ranges::find(current->objects, object, &book::Object::id);
    return found == current->objects.end() ? nullptr : &*found;
}

std::uint64_t document_seed() {
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    try {
        std::random_device device;
        return (static_cast<std::uint64_t>(device()) << 32) ^ device() ^ static_cast<std::uint64_t>(now);
    } catch (const std::exception&) {
        return static_cast<std::uint64_t>(now);
    }
}

} // namespace

BookEditor::BookEditor(GrideliumApp& app) : app(app) {}
BookEditor::~BookEditor() = default;

std::uint64_t BookEditor::get_instance_id() const { return app.get_instance_id(); }

const book::Book& BookEditor::current() const { return history.current(); }

bool BookEditor::dirty() const {
    if (!saved) {
        return true;
    }
    if (saved->next_id == current().next_id) {
        return current() != *saved;
    }
    auto baseline = *saved;
    baseline.next_id = current().next_id;
    return current() != baseline;
}

void BookEditor::open(book::Book document, bool unsaved) {
    if (job) {
        job->worker.request_stop();
        job.reset();
    }
    history.reset(std::move(document));
    saved.reset();
    if (!unsaved) {
        saved = current();
    }
    active_page = current().pages.front().id;
    selection = 0;
    zoom = 1;
    pan = {};
    thumbnail_cache.clear();
    invalidate(true);
}

void BookEditor::mark_saved(std::string id, std::string name) {
    history.set_identity(std::move(id), std::move(name));
    saved = current();
    update_toolbar();
}

Button* BookEditor::button(Control* parent, const char* key, Action action, const char* icon) {
    auto* item = app.action_button(parent, key, action == Action::Save);
    item->set_custom_minimum_size(Vector2(icon ? 31 : 0, 31));
    item->add_theme_font_size_override("font_size", 15);
    item->set_clip_text(true);
    item->set_accessibility_name(app.text(key));
    if (icon) {
        item->set_text(String::utf8(icon));
        item->set_tooltip_text(app.text(key));
        for (const auto* state : {"normal", "hover", "pressed", "focus", "disabled"}) {
            const auto original = item->get_theme_stylebox(state);
            if (original.is_null()) {
                continue;
            }
            const Ref<StyleBox> compact = original->duplicate();
            compact->set_content_margin(SIDE_LEFT, 5);
            compact->set_content_margin(SIDE_RIGHT, 5);
            compact->set_content_margin(SIDE_TOP, 4);
            compact->set_content_margin(SIDE_BOTTOM, 4);
            item->add_theme_stylebox_override(state, compact);
        }
    }
    item->connect("pressed", callable_mp(this, &BookEditor::command).bind(static_cast<int>(action)));
    return item;
}

void BookEditor::enter() {
    root = memnew(Control);
    root->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
    app.add_child(root);
    app.form_frame = root;

    canvas_clip = memnew(Control);
    canvas_clip->set_clip_contents(true);
    canvas_clip->set_mouse_filter(Control::MOUSE_FILTER_PASS);
    canvas_clip->set_focus_mode(Control::FOCUS_CLICK);
    canvas_clip->set_tooltip_text(app.text("EDITOR_PAN_HINT"));
    root->add_child(canvas_clip);
    canvas = memnew(Control);
    canvas->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
    canvas_clip->add_child(canvas);
    canvas->connect("draw", callable_mp(this, &BookEditor::redraw_canvas));

    auto* left = stack(root);
    panel_left = left;
    app.label(left, app.text("BK_PAGES"), 16);
    auto* page_tools = row(left, 3);
    button(page_tools, "BK_ADD_PAGE", Action::AddPage, "+");
    button(page_tools, "BK_DUP_PAGE", Action::CopyPage, "2×");
    button(page_tools, "BK_DELETE_PAGE", Action::DeletePage, "−");
    auto* ordering = row(left, 3);
    button(ordering, "BK_PAGE_UP", Action::PreviousPage, "↑");
    button(ordering, "BK_PAGE_DOWN", Action::NextPage, "↓");
    button(ordering, "BK_CLEAR_PAGE", Action::ClearPage, "×");
    thumbnails = scroll_stack(left);

    auto* right = stack(root);
    panel_right = right;
    auto* first_tools = row(right);
    const auto object_button = [this](Control* target, const char* key, const char* caption, Action action) {
        auto* item = button(target, key, action);
        item->set_text(app.text(caption));
        item->set_tooltip_text(app.text(key));
    };
    object_button(first_tools, "BK_ADD_SUDOKU", "BK_SUDOKU", Action::Sudoku);
    object_button(first_tools, "BK_ADD_TEXT", "BK_TEXT", Action::Text);
    auto* second_tools = row(right);
    object_button(second_tools, "BK_ADD_DECOR", "BK_DECOR", Action::Decoration);
    object_button(second_tools, "BK_ADD_IMAGE", "BK_IMAGE", Action::Import);
    properties = scroll_stack(right);

    auto* toolbar = row(root, 6);
    top = toolbar;
    save_button = button(toolbar, "BK_SAVE", Action::Save);
    save_button->set_text(app.text("BK_SAVE_SHORT"));
    save_button->set_accessibility_name(app.text("BK_SAVE"));
    preview_button = button(toolbar, "BK_PREVIEW", Action::Preview);
    undo_button = button(toolbar, "UNDO", Action::Undo, "↶");
    redo_button = button(toolbar, "REDO", Action::Redo, "↷");
    auto* zoom_out = button(toolbar, "BK_ZOOM_OUT", Action::ZoomOut, "−");
    scale_label = memnew(Label);
    scale_label->set_custom_minimum_size(Vector2(50, 0));
    scale_label->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_CENTER);
    scale_label->add_theme_font_size_override("font_size", 14);
    scale_label->add_theme_color_override("font_color", Color{"fff0d4"});
    toolbar->add_child(scale_label);
    auto* zoom_in = button(toolbar, "BK_ZOOM_IN", Action::ZoomIn, "+");
    auto* fit = button(toolbar, "BK_FIT", Action::Fit);
    cancel_button = button(toolbar, "CANCEL", Action::Cancel);
    for (const auto& [item, width] : std::array<std::pair<Button*, float>, 8>{
             std::pair{save_button, 120.0f}, {preview_button, 145}, {undo_button, 38}, {redo_button, 38},
             {zoom_out, 38}, {zoom_in, 38}, {fit, 106}, {cancel_button, 90}}) {
        item->set_h_size_flags(Control::SIZE_FILL);
        item->set_custom_minimum_size({width, 34});
    }
    name_label = memnew(Label);
    name_label->set_h_size_flags(Control::SIZE_EXPAND_FILL);
    name_label->set_clip_text(true);
    name_label->add_theme_font_size_override("font_size", 16);
    name_label->add_theme_color_override("font_color", Color{"fff0d4"});
    toolbar->add_child(name_label);

    status = memnew(Label);
    status->add_theme_font_size_override("font_size", 14);
    status->add_theme_color_override("font_color", Color{"fff0d4"});
    status->set_clip_text(true);
    root->add_child(status);
    app.status = status;

    layout();
    populate_pages();
    populate_properties();
    update_toolbar();
    refresh_texture = true;
    refresh_panels = false;
    refresh_pages = false;
}

void BookEditor::leave() {
    if (!root) {
        return;
    }
    space_pan = false;
    if (job) {
        job->worker.request_stop();
    }
    drag.reset();
    text_edit = nullptr;
    layer_picker = nullptr;
    numeric_fields.clear();
    if (app.form_frame == root) {
        app.form_frame = nullptr;
    }
    app.remove_child(root);
    root->queue_free();
    root = nullptr;
    canvas_clip = nullptr;
    canvas = nullptr;
    if (app.status == status) {
        app.status = nullptr;
    }
    status = nullptr;
    texture.unref();
    thumbnail_buttons.clear();
}

void BookEditor::layout() {
    if (!root) {
        return;
    }
    const auto window = app.get_size();
    const Vector2 gap{24, 16};
    const float side_left = std::clamp(window.x * 0.13f, 122.0f, 184.0f);
    const float side_right = std::clamp(window.x * 0.29f, 234.0f, 315.0f);
    const float body_top = 84;
    const float body_height = std::max(180.0f, window.y - body_top - 34);
    root->set_size(window);
    top->set_position({126, 18});
    top->set_size({window.x - 126 - gap.x, 40});
    panel_left->set_position({gap.x, body_top});
    panel_left->set_size({side_left, body_height});
    panel_right->set_position({window.x - side_right - gap.x, body_top});
    panel_right->set_size({side_right, body_height});
    canvas_clip->set_position({side_left + 2 * gap.x, body_top});
    canvas_clip->set_size({std::max(100.0f, window.x - side_left - side_right - 4 * gap.x), body_height});
    canvas->set_size(canvas_clip->get_size());
    status->set_position({gap.x, window.y - 29});
    status->set_size({window.x - 2 * gap.x, 22});
    refresh_texture = true;
    update_toolbar();
    draw();
}

void BookEditor::draw() {
    if (canvas) {
        canvas->queue_redraw();
    }
}

void BookEditor::draw_chrome() {
    if (root) {
        app.draw_workshop_panel(panel_left->get_rect().grow(8), false);
        app.draw_workshop_panel(panel_right->get_rect().grow(8), false);
        app.draw_workshop_panel(canvas_clip->get_rect().grow(8), true);
    }
}

void BookEditor::update_toolbar() {
    if (!root) {
        return;
    }
    const bool busy = job.has_value();
    save_button->set_disabled(busy);
    preview_button->set_disabled(busy);
    undo_button->set_disabled(busy || !history.can_undo());
    redo_button->set_disabled(busy || !history.can_redo());
    cancel_button->set_visible(busy);
    const auto percent = 100.0 * zoom;
    scale_label->set_text(String::num_int64(static_cast<std::int64_t>(std::lround(percent))) + "%");
    const auto title = current().name.empty() ? app.text("BK_UNTITLED") : from_utf8(current().name);
    name_label->set_text(dirty() ? title + String("  *") : title);
}

const book::Page* BookEditor::page() const {
    const auto found = std::ranges::find(current().pages, active_page, &book::Page::id);
    return found == current().pages.end() ? nullptr : &*found;
}

const book::Object* BookEditor::object() const {
    const auto* active = page();
    if (!active) {
        return nullptr;
    }
    const auto found = std::ranges::find(active->objects, selection, &book::Object::id);
    return found == active->objects.end() ? nullptr : &*found;
}

std::size_t BookEditor::page_index() const {
    const auto found = std::ranges::find(current().pages, active_page, &book::Page::id);
    return found == current().pages.end() ? 0 : static_cast<std::size_t>(found - current().pages.begin());
}

void BookEditor::ensure_selection() {
    if (!page()) {
        active_page = current().pages.front().id;
    }
    if (!object()) {
        selection = 0;
    }
}

void BookEditor::populate_pages() {
    auto* scroll = Object::cast_to<ScrollContainer>(thumbnails->get_parent());
    const auto previous_scroll = scroll->get_v_scroll();
    remove_children(thumbnails);
    thumbnail_buttons.clear();
    thumbnail_order.clear();
    next_thumbnail = 0;
    std::erase_if(thumbnail_cache, [this](const auto& cached) {
        return std::ranges::find(current().pages, cached.first, &book::Page::id) == current().pages.end();
    });
    thumbnail_order.push_back(page_index());
    for (std::size_t index = 0; index < current().pages.size(); ++index) {
        const auto id = current().pages[index].id;
        if (id != active_page) {
            thumbnail_order.push_back(index);
        }
        const auto name = app.text("BK_PAGE_N").replace("{n}", String::num_int64(index + 1));
        auto* preview = app.action_button(thumbnails, "BK_PAGE_N", id == active_page);
        preview->set_text(String::num_int64(index + 1));
        preview->set_accessibility_name(name);
        preview->set_tooltip_text(name);
        preview->set_custom_minimum_size(Vector2(0, 76));
        preview->set_expand_icon(true);
        preview->set_icon_alignment(HORIZONTAL_ALIGNMENT_LEFT);
        preview->set_clip_text(true);
        if (const auto cached = thumbnail_cache.find(id); cached != thumbnail_cache.end()) {
            preview->set_button_icon(cached->second);
        }
        preview->connect("pressed", callable_mp(this, &BookEditor::select_page).bind(static_cast<int>(index)));
        thumbnail_buttons.push_back(preview);
    }
    scroll->set_deferred("scroll_vertical", previous_scroll);
}

void BookEditor::numeric(VBoxContainer* parent, const char* key, Field kind, double value) {
    auto* line = row(parent);
    auto* caption = memnew(Label);
    caption->set_text(app.text(key));
    caption->add_theme_font_size_override("font_size", 14);
    caption->set_clip_text(true);
    caption->set_h_size_flags(Control::SIZE_EXPAND_FILL);
    caption->set_v_size_flags(Control::SIZE_FILL);
    caption->set_vertical_alignment(VERTICAL_ALIGNMENT_CENTER);
    line->add_child(caption);
    auto* field = memnew(LineEdit);
    field->set_accessibility_name(app.text(key));
    field->set_text(String::num(value, 3));
    field->set_custom_minimum_size(Vector2(94, 30));
    field->set_max_length(16);
    field->set_select_all_on_focus(true);
    field->add_theme_font_size_override("font_size", 15);
    field->add_theme_constant_override("minimum_character_width", 1);
    line->add_child(field);
    numeric_fields.emplace(kind, field);
    const auto index = static_cast<int>(kind);
    field->connect("text_submitted", callable_mp(this, &BookEditor::change_field).bind(index));
    field->connect("focus_exited", callable_mp(this, &BookEditor::leave_field).bind(index));
}

void BookEditor::labelled_choice(VBoxContainer* parent, const char* key, Choice choice,
                                 std::initializer_list<const char*> keys, int selected_index) {
    auto* control = app.options(parent, key);
    control->set_clip_text(true);
    control->set_fit_to_longest_item(false);
    control->add_theme_font_size_override("font_size", 15);
    control->set_custom_minimum_size({0, 33});
    for (const auto* item : keys) {
        control->add_item(app.text(item));
    }
    control->select(selected_index);
    control->set_disabled(choice == Choice::SudokuDifficulty && job.has_value());
    control->connect("item_selected", callable_mp(this, &BookEditor::choose).bind(static_cast<int>(choice)));
}

String BookEditor::object_caption(const book::Object& item) const {
    if (const auto sudoku = std::get_if<book::Sudoku>(&item.data)) {
        const auto numbers = book::number_puzzles(current());
        const auto number = std::ranges::find(numbers, item.id, &book::PuzzleNumber::object);
        const auto suffix = number == numbers.end() ? String{} : String(" ") + String::num_int64(number->number);
        return app.text("BK_SUDOKU") + suffix;
    }
    if (const auto note = std::get_if<book::Text>(&item.data)) {
        const auto first_line = from_utf8(note->text).get_slice("\n", 0).strip_edges().left(28);
        return first_line.is_empty() ? app.text("BK_TEXT") : app.text("BK_TEXT") + String::utf8(" · ") + first_line;
    }
    return app.text(std::holds_alternative<book::Picture>(item.data) ? "BK_IMAGE" : "BK_DECOR");
}

void BookEditor::populate_properties() {
    auto* scroll = Object::cast_to<ScrollContainer>(properties->get_parent());
    const auto previous_scroll = scroll->get_v_scroll();
    text_edit = nullptr;
    layer_picker = nullptr;
    numeric_fields.clear();
    remove_children(properties);
    scroll->set_deferred("scroll_vertical", previous_scroll);
    const auto* active = page();
    if (!active) {
        return;
    }
    const auto* selected = object();
    auto* layers = app.options(properties, "BK_LAYERS");
    layer_picker = layers;
    layers->set_clip_text(true);
    layers->set_fit_to_longest_item(false);
    layers->add_theme_font_size_override("font_size", 15);
    layers->add_item(app.text("BK_NO_OBJECT"));
    int index = 1;
    for (auto item = active->objects.rbegin(); item != active->objects.rend(); ++item, ++index) {
        layers->add_item(object_caption(*item));
        if (item->id == selection) {
            layers->select(index);
        }
    }
    layers->connect("item_selected", callable_mp(this, &BookEditor::select_layer));
    if (!selected) {
        labelled_choice(properties, "PUZZLE_TYPE", Choice::NewType, {"CLASSIC_SUDOKU", "KILLER_SUDOKU", "THERMO_SUDOKU"},
                        static_cast<int>(new_type));
        labelled_choice(properties, "DIFFICULTY", Choice::NewDifficulty, {"EASY", "MEDIUM", "HARD"},
                        static_cast<int>(new_difficulty));
        auto* puzzle_format = app.options(properties, "PUZZLE_FORMAT");
        for (const auto format : puzzle_formats) {
            const auto dimension = String::num_int64(side(format));
            puzzle_format->add_item(dimension + String::utf8(" × ") + dimension);
        }
        const bool killer = new_type == PuzzleType::Killer;
        puzzle_format->select(killer ? 0 : std::ranges::find(puzzle_formats, new_format) - puzzle_formats.begin());
        puzzle_format->set_disabled(killer);
        puzzle_format->connect("item_selected", callable_mp(this, &BookEditor::choose).bind(static_cast<int>(Choice::NewFormat)));
        labelled_choice(properties, "BK_ORIENTATION", Choice::Orientation, {"BK_PORTRAIT", "BK_LANDSCAPE"},
                        static_cast<int>(current().orientation));
        numeric(properties, "BK_MARGIN", Field::Margin, current().margin_mm);
        labelled_choice(properties, "BK_BACKGROUND", Choice::Background,
                        {"BK_BG_WHITE", "BK_BG_DOTS", "BK_BG_GRID", "BK_BG_BORDER"}, static_cast<int>(active->background));
        numeric(properties, "BK_BG_STRENGTH", Field::BackgroundStrength, active->background_strength * 100);
        button(properties, "BK_REGEN_PAGE", Action::RegenPage);
        button(properties, "BK_REGEN_BOOK", Action::RegenBook);
        return;
    }
    auto* layer_tools = row(properties, 3);
    button(layer_tools, "BK_SEND_BACK", Action::Bottom, "⇊");
    button(layer_tools, "BK_LOWER", Action::Lower, "↓");
    button(layer_tools, "BK_RAISE", Action::Raise, "↑");
    button(layer_tools, "BK_SEND_FRONT", Action::Top, "⇈");
    auto* object_tools = row(properties, 3);
    button(object_tools, "BK_DUP_OBJECT", Action::Duplicate)->set_text(app.text("BK_COPY_LABEL"));
    auto* erase = button(object_tools, "BK_REMOVE_OBJECT", Action::Erase);
    erase->set_text(app.text("BK_DELETE_SHORT"));
    const auto& geometry = selected->geometry;
    numeric(properties, "BK_X", Field::X, geometry.x_mm);
    numeric(properties, "BK_Y", Field::Y, geometry.y_mm);
    numeric(properties, "BK_WIDTH", Field::Width, geometry.width_mm);
    numeric(properties, "BK_HEIGHT", Field::Height, geometry.height_mm);
    numeric(properties, "BK_ANGLE", Field::Angle, geometry.angle_deg);

    const auto size = book::page_size(current().orientation);
    if (book::enters_margin(geometry, size, current().margin_mm)) {
        app.label(properties, app.text("BK_WARN_MARGIN"), 14, true);
    }
    if (book::small_puzzle(*selected)) {
        app.label(properties, app.text("BK_WARN_SMALL"), 14, true);
    }

    if (const auto* value = std::get_if<book::Sudoku>(&selected->data)) {
        app.label(properties, app.puzzle_type_name(value->puzzle.type), 16);
        labelled_choice(properties, "DIFFICULTY", Choice::SudokuDifficulty, {"EASY", "MEDIUM", "HARD"},
                        static_cast<int>(value->puzzle.difficulty));
        labelled_choice(properties, "BK_STYLE", Choice::Style,
                        {"BK_STYLE_KEEP", "BK_STYLE_MAGAZINE", "BK_STYLE_MINIMAL", "BK_STYLE_BLUEPRINT", "BK_STYLE_SOFT"}, 0);
        auto* caption = app.field(properties, "BK_CAPTION", from_utf8(value->caption), 170);
        caption->add_theme_font_size_override("font_size", 15);
        numeric_fields.emplace(Field::Caption, caption);
        caption->connect("text_submitted", callable_mp(this, &BookEditor::change_field).bind(static_cast<int>(Field::Caption)));
        caption->connect("focus_exited", callable_mp(this, &BookEditor::leave_field).bind(static_cast<int>(Field::Caption)));
        labelled_choice(properties, "BK_FONT", Choice::Typeface, {"BK_FONT_SANS", "BK_FONT_SERIF", "BK_FONT_MONO"},
                        static_cast<int>(value->style.typeface));
        numeric(properties, "BK_STROKE_BORDER", Field::Border, value->style.border_mm);
        numeric(properties, "BK_STROKE_BLOCK", Field::Block, value->style.block_mm);
        numeric(properties, "BK_STROKE_LINE", Field::Line, value->style.line_mm);
        numeric(properties, "BK_DIGIT_SIZE", Field::DigitScale, value->style.digit_scale * 100);
        numeric(properties, "BK_LINE_GRAY", Field::LineGray, value->style.line_gray * 100);
        numeric(properties, "BK_FILL_GRAY", Field::FillGray, value->style.fill_gray * 100);
        numeric(properties, "BK_ALT_GRAY", Field::AlternateGray, value->style.alternate_gray * 100);
        const auto style_toggle = [this](const char* key, Field field, bool enabled) {
            auto* toggle = app.toggle(properties, key, enabled);
            toggle->add_theme_font_size_override("font_size", 15);
            toggle->set_clip_text(true);
            toggle->connect("toggled", callable_mp(this, &BookEditor::toggle_field).bind(static_cast<int>(field)));
        };
        style_toggle("BK_FILL", Field::Fill, value->style.fill);
        style_toggle("BK_NUMBER", Field::Number, value->style.number);
        button(properties, "BK_REGEN_SELECTED", Action::RegenObject);
    } else if (const auto* value = std::get_if<book::Text>(&selected->data)) {
        app.label(properties, app.text("BK_TEXT_VALUE"), 14, true);
        text_edit = memnew(TextEdit);
        text_edit->set_accessibility_name(app.text("BK_TEXT_VALUE"));
        text_edit->set_custom_minimum_size({0, 92});
        text_edit->add_theme_font_size_override("font_size", 15);
        text_edit->set_line_wrapping_mode(TextEdit::LINE_WRAPPING_BOUNDARY);
        text_edit->set_text(from_utf8(value->text));
        text_edit->connect("focus_exited", callable_mp(this, &BookEditor::apply_text));
        properties->add_child(text_edit);
        button(properties, "BK_APPLY_TEXT", Action::ApplyText);
        numeric(properties, "BK_TEXT_SIZE", Field::TextSize, value->size_mm);
        numeric(properties, "BK_TEXT_GRAY", Field::TextGray, value->gray * 100);
        labelled_choice(properties, "BK_FONT", Choice::Typeface, {"BK_FONT_SANS", "BK_FONT_SERIF", "BK_FONT_MONO"},
                        static_cast<int>(value->typeface));
        labelled_choice(properties, "BK_ALIGNMENT", Choice::Alignment, {"BK_ALIGN_LEFT", "BK_ALIGN_CENTER", "BK_ALIGN_RIGHT"},
                        static_cast<int>(value->alignment));
    } else if (const auto* value = std::get_if<book::Picture>(&selected->data)) {
        numeric(properties, "BK_OPACITY", Field::Opacity, value->opacity * 100);
    } else if (const auto* value = std::get_if<book::Decoration>(&selected->data)) {
        auto* catalog = app.options(properties, "BK_DECOR_KIND");
        catalog->set_clip_text(true);
        catalog->set_fit_to_longest_item(false);
        for (std::size_t index = 0; index < decor_names.size(); ++index) {
            const auto sample = book::draw_decoration_sample(static_cast<book::Decor>(index));
            catalog->add_icon_item(app.ink_page_texture(sample, 44), app.text(decor_names[index]));
        }
        catalog->select(static_cast<int>(value->kind));
        catalog->connect("item_selected", callable_mp(this, &BookEditor::choose).bind(static_cast<int>(Choice::DecorKind)));
        numeric(properties, "BK_DECOR_GRAY", Field::DecorGray, value->gray * 100);
        numeric(properties, "BK_STROKE_LINE", Field::DecorStroke, value->stroke_mm);
    }
    button(properties, "BK_REGEN_PAGE", Action::RegenPage);
    button(properties, "BK_REGEN_BOOK", Action::RegenBook);
}

void BookEditor::invalidate(bool panels) {
    refresh_texture = true;
    refresh_panels = refresh_panels || panels;
    refresh_pages = true;
    draw();
    update_toolbar();
}

bool BookEditor::commit(book::Book candidate, bool panels) {
    if (history.commit(std::move(candidate))) {
        ensure_selection();
        invalidate(panels);
        return true;
    }
    return false;
}

void BookEditor::set_answers(bool include) {
    auto candidate = current();
    candidate.include_answers = include;
    commit(std::move(candidate));
}

void BookEditor::select_page(int index) {
    if (job || index < 0 || static_cast<std::size_t>(index) >= current().pages.size()) {
        return;
    }
    apply_text();
    active_page = current().pages[static_cast<std::size_t>(index)].id;
    selection = 0;
    drag.reset();
    pan = {};
    invalidate(true);
}

void BookEditor::select_layer(int index) {
    if (job || !page() || index < 0 || static_cast<std::size_t>(index) > page()->objects.size()) {
        return;
    }
    apply_text();
    selection = index == 0 ? 0 : page()->objects[page()->objects.size() - static_cast<std::size_t>(index)].id;
    refresh_panels = true;
    draw();
}

void BookEditor::leave_field(int kind) {
    const auto found = numeric_fields.find(static_cast<Field>(kind));
    if (found != numeric_fields.end()) {
        change_field(found->second->get_text(), kind);
    }
}

void BookEditor::change_field(const String& text, int kind) {
    if (!root || job) {
        return;
    }
    const auto field = static_cast<Field>(kind);
    const auto value = text.strip_edges().replace(",", ".");
    if (field != Field::Caption && !value.is_valid_float()) {
        app.notify_message("BK_VALUE_ERROR");
        return;
    }
    const double number = field == Field::Caption ? 0 : value.to_float();
    auto candidate = current();
    const auto old_page = page();
    auto* selected = object_by_id(candidate, active_page, selection);
    bool accepted = true;
    if (field == Field::Margin) {
        candidate.margin_mm = number;
    } else if (field == Field::BackgroundStrength && old_page) {
        page_by_id(candidate, active_page)->background_strength = number / 100;
    } else if (!selected) {
        return;
    } else if (field >= Field::X && field <= Field::Angle) {
        auto updated = selected->geometry;
        switch (field) {
        case Field::X: updated.x_mm = number; break;
        case Field::Y: updated.y_mm = number; break;
        case Field::Width: updated.width_mm = number; break;
        case Field::Height: updated.height_mm = number; break;
        case Field::Angle: updated.angle_deg = number; break;
        default: break;
        }
        accepted = updated == selected->geometry || book::set_geometry(candidate, active_page, selection, updated);
    } else if (auto* sudoku = std::get_if<book::Sudoku>(&selected->data)) {
        auto& style = sudoku->style;
        switch (field) {
        case Field::Caption: sudoku->caption = to_utf8(text); break;
        case Field::Border: style.border_mm = number; break;
        case Field::Block: style.block_mm = number; break;
        case Field::Line: style.line_mm = number; break;
        case Field::DigitScale: style.digit_scale = number / 100; break;
        case Field::LineGray: style.line_gray = number / 100; break;
        case Field::FillGray: style.fill_gray = number / 100; break;
        case Field::AlternateGray: style.alternate_gray = number / 100; break;
        default: break;
        }
    } else if (auto* note = std::get_if<book::Text>(&selected->data)) {
        if (field == Field::TextSize) {
            note->size_mm = number;
        } else if (field == Field::TextGray) {
            note->gray = number / 100;
        }
    } else if (auto* image = std::get_if<book::Picture>(&selected->data)) {
        if (field == Field::Opacity) {
            image->opacity = number / 100;
        }
    } else if (auto* decoration = std::get_if<book::Decoration>(&selected->data)) {
        if (field == Field::DecorGray) {
            decoration->gray = number / 100;
        } else if (field == Field::DecorStroke) {
            decoration->stroke_mm = number;
        }
    }
    if (!accepted || !book::valid_book(candidate, false)) {
        app.notify_message("BK_VALUE_ERROR");
        refresh_panels = true;
        return;
    }
    commit(std::move(candidate));
}

void BookEditor::toggle_field(bool enabled, int kind) {
    if (!root || job) {
        return;
    }
    auto candidate = current();
    if (auto* selected = object_by_id(candidate, active_page, selection)) {
        if (auto* sudoku = std::get_if<book::Sudoku>(&selected->data)) {
            if (kind == static_cast<int>(Field::Fill)) {
                sudoku->style.fill = enabled;
            } else if (kind == static_cast<int>(Field::Number)) {
                sudoku->style.number = enabled;
            }
            commit(std::move(candidate));
        }
    }
}

void BookEditor::choose(int index, int kind) {
    if (!root || job || index < 0) {
        return;
    }
    const auto choice = static_cast<Choice>(kind);
    auto candidate = current();
    auto* selected = object_by_id(candidate, active_page, selection);
    switch (choice) {
    case Choice::Orientation:
        candidate.orientation = static_cast<book::Orientation>(index);
        pan = {};
        break;
    case Choice::Background:
        if (auto* active = page_by_id(candidate, active_page)) {
            active->background = static_cast<book::Background>(index);
        }
        break;
    case Choice::NewDifficulty:
        new_difficulty = static_cast<Difficulty>(index);
        return;
    case Choice::SudokuDifficulty:
        if (const auto* sudoku = selected ? std::get_if<book::Sudoku>(&selected->data) : nullptr) {
            const auto difficulty = static_cast<Difficulty>(index);
            if (difficulty != sudoku->puzzle.difficulty) {
                regenerate({active_page, selection, difficulty});
                refresh_panels = true;
            }
        }
        return;
    case Choice::NewType:
        new_type = static_cast<PuzzleType>(index);
        refresh_panels = true;
        return;
    case Choice::NewFormat:
        new_format = puzzle_formats.at(index);
        return;
    case Choice::Style:
        if (index > 0 && selected) {
            if (auto* sudoku = std::get_if<book::Sudoku>(&selected->data)) {
                sudoku->style = book::style_for(static_cast<book::Style>(index - 1));
            }
        }
        break;
    case Choice::Typeface:
        if (selected) {
            if (auto* sudoku = std::get_if<book::Sudoku>(&selected->data)) {
                sudoku->style.typeface = static_cast<book::Typeface>(index);
            } else if (auto* note = std::get_if<book::Text>(&selected->data)) {
                note->typeface = static_cast<book::Typeface>(index);
            }
        }
        break;
    case Choice::Alignment:
        if (selected) {
            if (auto* note = std::get_if<book::Text>(&selected->data)) {
                note->alignment = static_cast<book::Alignment>(index);
            }
        }
        break;
    case Choice::DecorKind:
        if (selected) {
            if (auto* decor = std::get_if<book::Decoration>(&selected->data)) {
                decor->kind = static_cast<book::Decor>(index);
            }
        }
        break;
    default: break;
    }
    commit(std::move(candidate));
}

void BookEditor::apply_text() {
    if (!root || !text_edit || job) {
        return;
    }
    auto candidate = current();
    if (auto* selected = object_by_id(candidate, active_page, selection)) {
        if (auto* note = std::get_if<book::Text>(&selected->data)) {
            const auto value = to_utf8(text_edit->get_text());
            if (value.size() > book::limits::text_bytes) {
                app.notify_message("BK_VALUE_ERROR");
                return;
            }
            if (note->text != value) {
                note->text = value;
                if (commit(std::move(candidate), false) && layer_picker && object()) {
                    const auto& objects = page()->objects;
                    const auto active = std::ranges::find(objects.rbegin(), objects.rend(), selection, &book::Object::id);
                    const auto index = static_cast<int>(active - objects.rbegin()) + 1;
                    layer_picker->set_item_text(index, object_caption(*object()));
                }
            }
        }
    }
}

void BookEditor::flush_controls() {
    if (!root || job) {
        return;
    }
    apply_text();
    auto* focus = app.get_viewport()->gui_get_focus_owner();
    for (const auto& [kind, field] : numeric_fields) {
        if (field == focus) {
            change_field(field->get_text(), static_cast<int>(kind));
            break;
        }
    }
}

void BookEditor::apply_layer(book::Layer layer) {
    auto candidate = current();
    if (book::reorder_object(candidate, active_page, selection, layer)) {
        commit(std::move(candidate));
    }
}

void BookEditor::command(int value) {
    if (!root) {
        return;
    }
    const auto action = static_cast<Action>(value);
    if (job && action != Action::Cancel && action != Action::Leave) {
        return;
    }
    if (action != Action::Cancel) {
        flush_controls();
    }
    switch (action) {
    case Action::Leave:
        if (job) {
            job->worker.request_stop();
        }
        app.close_book_editor();
        return;
    case Action::Save: app.save_book(); return;
    case Action::Preview: app.preview_book(); return;
    case Action::Cancel:
        if (job) {
            job->worker.request_stop();
        }
        return;
    case Action::ApplyText: return;
    case Action::Undo:
        if (history.undo()) {
            ensure_selection();
            invalidate(true);
        }
        return;
    case Action::Redo:
        if (history.redo()) {
            ensure_selection();
            invalidate(true);
        }
        return;
    case Action::ZoomOut: zoom_at(1 / 1.25, canvas->get_size() * 0.5f); return;
    case Action::ZoomIn: zoom_at(1.25, canvas->get_size() * 0.5f); return;
    case Action::Fit:
        zoom = 1;
        pan = {};
        refresh_texture = true;
        draw();
        update_toolbar();
        return;
    case Action::Sudoku: start_sudoku(); return;
    case Action::Import: app.choose_book_image(); return;
    case Action::Bottom: apply_layer(book::Layer::Back); return;
    case Action::Lower: apply_layer(book::Layer::Lower); return;
    case Action::Raise: apply_layer(book::Layer::Raise); return;
    case Action::Top: apply_layer(book::Layer::Front); return;
    case Action::RegenObject: regenerate({active_page, selection}); return;
    case Action::RegenPage: regenerate({active_page, std::nullopt}); return;
    case Action::RegenBook: regenerate({}); return;
    default: break;
    }

    auto candidate = current();
    const auto page_before = active_page;
    const auto selection_before = selection;
    bool edited = false;
    switch (action) {
    case Action::AddPage:
    case Action::CopyPage: {
        const auto id = action == Action::AddPage ? book::add_page(candidate) : book::duplicate_page(candidate, active_page);
        if (id) {
            active_page = *id;
            selection = 0;
            edited = true;
        } else {
            app.notify_message("BK_LIMIT");
        }
        break;
    }
    case Action::DeletePage:
        edited = book::erase_page(candidate, active_page);
        if (!edited && current().pages.size() == 1) {
            app.notify_message("BK_LAST_PAGE");
        } else if (edited) {
            active_page = candidate.pages[std::min(page_index(), candidate.pages.size() - 1)].id;
            selection = 0;
        }
        break;
    case Action::PreviousPage: edited = book::move_page(candidate, active_page, -1); break;
    case Action::NextPage: edited = book::move_page(candidate, active_page, 1); break;
    case Action::ClearPage:
        edited = book::clear_page(candidate, active_page);
        if (edited) {
            selection = 0;
        }
        break;
    case Action::Duplicate:
        if (auto id = book::duplicate_object(candidate, active_page, selection)) {
            selection = *id;
            edited = true;
        } else if (selection) {
            app.notify_message("BK_LIMIT");
        }
        break;
    case Action::Erase: edited = book::erase_object(candidate, active_page, selection); break;
    case Action::Text:
    case Action::Decoration: {
        const auto center = from_canvas(canvas->get_size() * 0.5f);
        const bool new_text = action == Action::Text;
        const book::Geometry geometry = new_text ? book::Geometry{center.x - 40, center.y - 13, 80, 26, 0}
                                                  : book::Geometry{center.x - 24, center.y - 20, 48, 40, 0};
        auto data = new_text ? book::ObjectData{book::Text{to_utf8(app.text("BK_TEXT_DEFAULT"))}}
                             : book::ObjectData{book::Decoration{book::Decor::Star}};
        if (auto id = book::add_object(candidate, active_page, geometry, std::move(data))) {
            selection = *id;
            edited = true;
        } else {
            app.notify_message("BK_LIMIT");
        }
        break;
    }
    default: break;
    }
    if (edited && !commit(std::move(candidate))) {
        active_page = page_before;
        selection = selection_before;
        app.notify_message("BK_VALUE_ERROR");
    }
}

void BookEditor::import_image(book::ImageResource image) {
    if (!root || !page() || job) {
        return;
    }
    if (!book::valid_image(image)) {
        app.notify_message("BK_IMAGE_ERROR");
        return;
    }
    const auto center = from_canvas(canvas->get_size() * 0.5f);
    const auto ratio = static_cast<double>(image.height) / image.width;
    const auto min_width = std::max(book::limits::min_extent_mm, book::limits::min_extent_mm / ratio);
    const auto max_width = std::min(book::limits::max_extent_mm, book::limits::max_extent_mm / ratio);
    if (min_width > max_width) {
        app.notify_message("BK_IMAGE_ERROR");
        return;
    }
    const auto width = std::clamp(74.0 / std::max(1.0, ratio), min_width, max_width);
    const auto height = width * ratio;
    auto candidate = current();
    if (const auto resource = book::add_image(candidate, std::move(image))) {
        const book::Geometry geometry{center.x - width / 2, center.y - height / 2, width, height, 0};
        if (const auto id = book::add_object(candidate, active_page, geometry, book::Picture{*resource})) {
            selection = *id;
            if (commit(std::move(candidate))) {
                return;
            }
        }
    }
    app.notify_message("BK_LIMIT");
}

double BookEditor::canvas_scale() const {
    if (!canvas) {
        return 1;
    }
    const auto size = book::page_size(current().orientation);
    const auto view = canvas->get_size();
    const auto fitted = std::min(std::max(40.0f, view.x - 38) / size.width_mm,
                                 std::max(40.0f, view.y - 38) / size.height_mm);
    return fitted * zoom;
}

Rect2 BookEditor::paper_rect() const {
    const auto size = book::page_size(current().orientation);
    const auto scale = canvas_scale();
    const Vector2 extent(static_cast<float>(size.width_mm * scale), static_cast<float>(size.height_mm * scale));
    return {(canvas->get_size() - extent) * 0.5f + pan, extent};
}

book::Point BookEditor::from_canvas(Vector2 point) const {
    const auto offset = point - paper_rect().position;
    const auto scale = canvas_scale();
    return {offset.x / scale, offset.y / scale};
}

Vector2 BookEditor::to_canvas(book::Point point) const {
    const auto scale = canvas_scale();
    return paper_rect().position + Vector2(static_cast<float>(point.x * scale), static_cast<float>(point.y * scale));
}

void BookEditor::zoom_at(double multiplier, Vector2 point) {
    const auto anchor = from_canvas(point);
    zoom = std::clamp(zoom * multiplier, 0.5, 5.0);
    pan += point - to_canvas(anchor);
    refresh_texture = true;
    update_toolbar();
    draw();
}

void BookEditor::redraw_canvas() {
    if (!canvas) {
        return;
    }
    const auto paper = paper_rect();
    canvas->draw_rect(Rect2(paper.position + Vector2(3, 4), paper.size), Color{"140d08"});
    if (texture.is_valid()) {
        texture->draw_rect(canvas->get_canvas_item(), paper, false);
    } else {
        canvas->draw_rect(paper, Color(1, 1, 1));
    }
    const bool bureau = app.uses_bureau_ui();
    const bool neon = app.uses_neon_ui();
    canvas->draw_rect(paper, neon ? Color{"854bad"} : panel, false, 1);
    const Color ruler = neon ? Color{"277f98"} : bureau ? Color{"54849b"} : guide;
    const Color grip = neon ? Color{"45e1f3"} : bureau ? Color{"6bd7ed"} : handle;
    const auto margin = current().margin_mm * canvas_scale();
    const auto inner = paper.grow(-static_cast<float>(margin));
    if (margin > 0 && inner.size.x > 2 && inner.size.y > 2) {
        canvas->draw_rect(inner, Color(ruler.r, ruler.g, ruler.b, 0.56f), false, 1);
    }
    const auto* selected = object();
    if (!selected) {
        return;
    }
    const auto geometry = drag && drag->mode != DragMode::Pan ? drag->candidate : selected->geometry;
    const auto outline = book::corners(geometry);
    std::array<Vector2, 4> points;
    std::ranges::transform(outline, points.begin(), [this](book::Point point) { return to_canvas(point); });
    for (std::size_t index = 0; index < points.size(); ++index) {
        canvas->draw_line(points[index], points[(index + 1) % points.size()], ruler, 2, true);
    }
    const auto top_center = (points[0] + points[1]) * 0.5f;
    const auto outward = (points[0] - points[3]).normalized();
    const auto rotation = top_center + outward * rotate_offset;
    canvas->draw_line(top_center, rotation, ruler, 2, true);
    canvas->draw_circle(rotation, 6, grip, true, -1, true);
    for (const auto& point : points) {
        canvas->draw_rect({point - Vector2(5, 5), {10, 10}}, grip);
    }
}

void BookEditor::begin_drag(Vector2 point, bool pan_view) {
    if (pan_view) {
        drag = Drag{DragMode::Pan, point, pan, {}, {}};
        return;
    }
    if (job || !page()) {
        return;
    }
    if (auto* focus = app.get_viewport()->gui_get_focus_owner()) {
        focus->release_focus();
    }
    if (const auto* selected = object()) {
        const auto geometry = selected->geometry;
        const auto outline = book::corners(geometry);
        const auto top = (to_canvas(outline[0]) + to_canvas(outline[1])) * 0.5f;
        const auto outward = (to_canvas(outline[0]) - to_canvas(outline[3])).normalized();
        if (point.distance_to(top + outward * rotate_offset) <= 12) {
            drag = Drag{DragMode::Rotate, point, pan, geometry, geometry};
            return;
        }
        for (std::size_t index = 0; index < outline.size(); ++index) {
            if (point.distance_to(to_canvas(outline[index])) <= 10) {
                drag = Drag{DragMode::Resize, point, pan, geometry, geometry, index};
                return;
            }
        }
    }
    const auto selected = paper_rect().has_point(point) ? book::hit_test(*page(), from_canvas(point)) : std::nullopt;
    selection = selected.value_or(0);
    if (const auto* item = object()) {
        drag = Drag{DragMode::Move, point, pan, item->geometry, item->geometry};
    }
    refresh_panels = true;
    draw();
}

void BookEditor::update_drag(Vector2 point) {
    auto& manipulation = *drag;
    if (manipulation.mode == DragMode::Pan) {
        pan = manipulation.pan + point - manipulation.mouse;
        draw();
        return;
    }
    const auto& first = manipulation.initial;
    const auto now = from_canvas(point);
    const auto start = from_canvas(manipulation.mouse);
    auto next = first;
    if (manipulation.mode == DragMode::Move) {
        next.x_mm = std::clamp(first.x_mm + now.x - start.x, -book::limits::max_coordinate_mm, book::limits::max_coordinate_mm);
        next.y_mm = std::clamp(first.y_mm + now.y - start.y, -book::limits::max_coordinate_mm, book::limits::max_coordinate_mm);
    } else if (manipulation.mode == DragMode::Rotate) {
        const auto center = book::to_page(first, {first.width_mm / 2, first.height_mm / 2});
        const auto initial_angle = std::atan2(start.y - center.y, start.x - center.x);
        const auto next_angle = std::atan2(now.y - center.y, now.x - center.x);
        next.angle_deg = std::remainder(first.angle_deg + (next_angle - initial_angle) * 180 / std::numbers::pi, 360);
    } else if (const auto* item = object()) {
        const bool right = manipulation.corner == 1 || manipulation.corner == 2;
        const bool bottom = manipulation.corner == 2 || manipulation.corner == 3;
        const auto fixed = book::to_page(first, {right ? 0 : first.width_mm, bottom ? 0 : first.height_mm});
        const auto local_mouse = book::to_local(first, now);
        const auto local_start = book::to_local(first, start);
        next.width_mm += (right ? 1 : -1) * (local_mouse.x - local_start.x);
        next.height_mm += (bottom ? 1 : -1) * (local_mouse.y - local_start.y);
        if (std::holds_alternative<book::Sudoku>(item->data) || std::holds_alternative<book::Picture>(item->data)) {
            const auto ratio = first.height_mm / first.width_mm;
            const auto projected = (next.width_mm + ratio * next.height_mm) / (1 + ratio * ratio);
            next.width_mm = std::clamp(projected, std::max(book::limits::min_extent_mm, book::limits::min_extent_mm / ratio),
                                      std::min(book::limits::max_extent_mm, book::limits::max_extent_mm / ratio));
            next.height_mm = next.width_mm * ratio;
        } else {
            next.width_mm = std::clamp(next.width_mm, book::limits::min_extent_mm, book::limits::max_extent_mm);
            next.height_mm = std::clamp(next.height_mm, book::limits::min_extent_mm, book::limits::max_extent_mm);
        }
        const auto moved_anchor = book::to_page(next, {right ? 0 : next.width_mm, bottom ? 0 : next.height_mm});
        next.x_mm += fixed.x - moved_anchor.x;
        next.y_mm += fixed.y - moved_anchor.y;
    }
    if (next != manipulation.candidate) {
        manipulation.candidate = next;
        refresh_texture = true;
        draw();
    }
}

void BookEditor::finish_drag() {
    const auto finish = std::exchange(drag, std::nullopt);
    if (!finish || finish->mode == DragMode::Pan) {
        return;
    }
    if (finish->initial != finish->candidate) {
        auto candidate = current();
        if (book::set_geometry(candidate, active_page, selection, finish->candidate)) {
            commit(std::move(candidate));
        }
    }
    refresh_texture = true;
    draw();
}

void BookEditor::cancel_pointer() {
    space_pan = false;
    if (drag) {
        if (drag->mode == DragMode::Pan) pan = drag->pan;
        drag.reset();
        refresh_texture = true;
        draw();
    }
    if (canvas_clip) canvas_clip->set_default_cursor_shape(Control::CURSOR_ARROW);
}

bool BookEditor::input(const Ref<InputEvent>& event) {
    if (!root || !canvas_clip) {
        return false;
    }
    const auto area = canvas_clip->get_global_rect();
    if (const Ref<InputEventMouseButton> mouse = event; mouse.is_valid()) {
        const bool is_inside = area.has_point(mouse->get_position());
        const auto local = mouse->get_position() - area.position;
        const auto button = mouse->get_button_index();
        if (mouse->is_pressed() && is_inside && (button == MOUSE_BUTTON_WHEEL_UP || button == MOUSE_BUTTON_WHEEL_DOWN)) {
            if (!drag) {
                zoom_at(button == MOUSE_BUTTON_WHEEL_UP ? 1.2 : 1 / 1.2, local);
            }
            return true;
        }
        if (button == MOUSE_BUTTON_LEFT || button == MOUSE_BUTTON_MIDDLE) {
            if (mouse->is_pressed() && is_inside && !drag) {
                canvas_clip->grab_focus();
                middle_drag = button == MOUSE_BUTTON_MIDDLE;
                begin_drag(local, middle_drag || space_pan);
                if (drag && drag->mode == DragMode::Pan) canvas_clip->set_default_cursor_shape(Control::CURSOR_DRAG);
                return true;
            }
            if (!mouse->is_pressed() && drag && ((button == MOUSE_BUTTON_MIDDLE) == middle_drag)) {
                update_drag(local);
                finish_drag();
                canvas_clip->set_default_cursor_shape(space_pan ? Control::CURSOR_CAN_DROP : Control::CURSOR_ARROW);
                return true;
            }
        }
    }
    if (const Ref<InputEventMouseMotion> motion = event; motion.is_valid() && drag) {
        update_drag(motion->get_position() - area.position);
        return true;
    }
    const Ref<InputEventKey> key = event;
    if (!key.is_valid()) {
        return false;
    }
    const auto code = key->get_physical_keycode() == KEY_NONE ? key->get_keycode() : key->get_physical_keycode();
    if (code == KEY_ESCAPE && key->is_pressed() && drag) {
        cancel_pointer();
        return true;
    }
    if (code == KEY_SPACE && !key->is_pressed() && space_pan) {
        space_pan = false;
        if (!drag) canvas_clip->set_default_cursor_shape(Control::CURSOR_ARROW);
        return true;
    }
    if (!key->is_pressed()) return false;
    auto* focused = app.get_viewport()->gui_get_focus_owner();
    if (Object::cast_to<LineEdit>(focused) || Object::cast_to<TextEdit>(focused)) {
        return false;
    }
    if (code == KEY_SPACE && !key->is_ctrl_pressed() && !key->is_alt_pressed()) {
        if (focused != canvas_clip && !area.has_point(app.get_global_mouse_position())) return false;
        space_pan = true;
        if (!drag) canvas_clip->set_default_cursor_shape(Control::CURSOR_CAN_DROP);
        return true;
    }
    if (!key->is_echo()) {
        for (const auto& [binding, action] : {std::pair{Binding::SaveBook, Action::Save}, {Binding::Undo, Action::Undo},
                {Binding::Redo, Action::Redo}, {Binding::Duplicate, Action::Duplicate}}) {
            if (app.binding_pressed(binding, key)) {
                command(static_cast<int>(action));
                return true;
            }
        }
    }
    if (!job && !drag && object()) {
        if (app.binding_pressed(Binding::Erase, key) && !key->is_echo()) {
            command(static_cast<int>(Action::Erase));
            return true;
        }
        const double step = key->is_ctrl_pressed() ? 0.1 : key->is_shift_pressed() ? 5.0 : 0.5;
        auto next = object()->geometry;
        switch (code) {
        case KEY_LEFT: next.x_mm -= step; break;
        case KEY_RIGHT: next.x_mm += step; break;
        case KEY_UP: next.y_mm -= step; break;
        case KEY_DOWN: next.y_mm += step; break;
        default: return false;
        }
        auto candidate = current();
        if (book::set_geometry(candidate, active_page, selection, next)) {
            commit(std::move(candidate));
        }
        return true;
    }
    return false;
}

void BookEditor::schedule_generation(std::function<std::optional<book::Book>(std::stop_token, const book::Progress&)> task) {
    if (job) {
        return;
    }
    auto state = std::make_shared<JobState>();
    std::promise<std::optional<book::Book>> response;
    auto future = response.get_future();
    job.emplace(Job{state, std::move(future),
        std::jthread([state, task = std::move(task), response = std::move(response)](std::stop_token stop) mutable {
            try {
                const book::Progress progress = [state](std::size_t done, std::size_t total) {
                    state->total.store(total, std::memory_order_relaxed);
                    state->done.store(done, std::memory_order_release);
                };
                response.set_value(task(stop, progress));
            } catch (...) {
                response.set_value(std::nullopt);
            }
        })});
    update_toolbar();
}

void BookEditor::regenerate(book::RegenScope scope) {
    const auto numbers = book::number_puzzles(current());
    const auto count = std::ranges::count_if(numbers, [&](const book::PuzzleNumber& item) {
        return (!scope.page || item.page == *scope.page) && (!scope.object || item.object == *scope.object);
    });
    if (count == 0) {
        app.notify_message("BK_NO_PUZZLES");
        return;
    }
    schedule_generation([source = current(), scope, seed = document_seed()](std::stop_token stop, const book::Progress& progress) {
        return book::regenerate(source, scope, seed, stop, progress);
    });
}

void BookEditor::start_sudoku() {
    const auto* active = page();
    if (!active) {
        return;
    }
    const auto count = std::ranges::count_if(active->objects, [](const auto& item) {
        return std::holds_alternative<book::Sudoku>(item.data);
    });
    if (static_cast<std::size_t>(count) >= book::limits::puzzles_per_page) {
        app.notify_message("BK_LIMIT");
        return;
    }
    const auto center = from_canvas(canvas->get_size() * 0.5f);
    const auto offset = 5.0 * (count % 5);
    const auto format = new_type == PuzzleType::Killer ? Format::Classic : new_format;
    const auto width = std::max(68.0, side(format) * book::recommended_cell_mm(format));
    const book::Geometry geometry{center.x - width / 2 + offset, center.y - width / 2 + offset, width, width, 0};
    schedule_generation([copy = current(), geometry, page_id = active_page, difficulty = new_difficulty,
                         format, type = new_type, seed = document_seed()]
        (std::stop_token stop, const book::Progress& progress) mutable -> std::optional<book::Book> {
            progress(0, 1);
            auto puzzle = book::generate_unique(copy, difficulty, seed, stop, format, type);
            if (!puzzle || stop.stop_requested()) {
                return std::nullopt;
            }
            const auto generation = puzzle->generation;
            if (!book::add_object(copy, page_id, geometry, book::Sudoku{std::move(*puzzle), generation,
                                  book::style_for(book::Style::Magazine), {}})) {
                return std::nullopt;
            }
            progress(1, 1);
            return std::move(copy);
        });
}

void BookEditor::process() {
    if (!root || !canvas) {
        return;
    }
    if (drag && !app.get_window()->has_focus()) {
        drag.reset();
        refresh_texture = true;
    }
    if (job) {
        if (job->result.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready) {
            auto prepared = job->result.get();
            const bool canceled = job->worker.get_stop_token().stop_requested();
            job.reset();
            refresh_panels = true;
            if (prepared && !canceled) {
                if (const auto* after = page_by_id(*prepared, active_page);
                    after && after->objects.size() > page()->objects.size()) {
                    selection = after->objects.back().id;
                }
                commit(std::move(*prepared));
                status->set_text("");
            } else {
                app.notify_message(canceled ? "BK_GENERATION_CANCELED" : "GENERATION_FAILED");
            }
            update_toolbar();
        } else {
            const auto done = job->progress->done.load(std::memory_order_acquire);
            const auto total = job->progress->total.load(std::memory_order_relaxed);
            const auto note = total == 0 ? app.text("GENERATING") :
                app.text("BK_GENERATION_PROGRESS").replace("{done}", String::num_int64(done))
                    .replace("{total}", String::num_int64(total));
            status->set_text(note);
        }
    }
    if (refresh_panels && !drag) {
        refresh_panels = false;
        populate_properties();
    }
    if (refresh_pages && !drag) {
        refresh_pages = false;
        populate_pages();
    }
    if (refresh_texture) {
        refresh_texture = false;
        const auto maximum = drag ? 1024 : 2048;
        const auto width = std::clamp(static_cast<int>(std::lround(paper_rect().size.x)), 140, maximum);
        if (drag && drag->mode != DragMode::Pan && drag->candidate != drag->initial) {
            auto preview = current();
            if (book::set_geometry(preview, active_page, selection, drag->candidate)) {
                texture = app.book_page_texture(preview, page_index(), width);
            }
        } else {
            texture = app.book_page_texture(current(), page_index(), width);
        }
        draw();
    }
    if (!drag && next_thumbnail < thumbnail_order.size()) {
        const auto index = thumbnail_order[next_thumbnail];
        const auto thumb = app.book_page_texture(current(), index, 82);
        thumbnail_buttons[index]->set_button_icon(thumb);
        thumbnail_cache.insert_or_assign(current().pages[index].id, thumb);
        ++next_thumbnail;
    }
}

} // namespace gridelium::presentation
