#include "app.hpp"

#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/input_event_mouse_motion.hpp>

#include "../platform/book_output.hpp"

#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/check_button.hpp>
#include <godot_cpp/classes/display_server.hpp>
#include <godot_cpp/classes/file_dialog.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/option_button.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/classes/theme.hpp>
#include <godot_cpp/classes/theme_db.hpp>
#include <godot_cpp/classes/v_box_container.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/window.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <string>
#include <utility>

using namespace godot;

namespace gridelium::presentation {
namespace {

constexpr std::array puzzle_counts{1, 2, 4, 6};
constexpr std::array formats{Format::Classic, Format::Large, Format::ExtraLarge};
constexpr std::array style_keys{"WORK_STYLE_MAGAZINE", "WORK_STYLE_MINIMAL", "WORK_STYLE_BLUEPRINT", "WORK_STYLE_SOFT"};

String format_label(Format format) {
    const auto size = String::num_int64(side(format));
    return size + String::utf8(" × ") + size;
}

std::string utf8(const String& value) {
    const auto bytes = value.utf8();
    return std::string(bytes.get_data(), static_cast<std::size_t>(bytes.length()));
}

std::filesystem::path native_path(const String& value) {
    const auto bytes = utf8(value);
    return std::filesystem::path(std::u8string(bytes.begin(), bytes.end()));
}

String display_path(const std::filesystem::path& path) {
    const auto value = path.u8string();
    return String::utf8(reinterpret_cast<const char*>(value.data()), static_cast<std::int64_t>(value.size()));
}

std::optional<std::uint64_t> unsigned_number(const String& value) {
    const auto source = utf8(value.strip_edges());
    std::uint64_t number = 0;
    const auto parsed = std::from_chars(source.data(), source.data() + source.size(), number);
    if (parsed.ec != std::errc{} || parsed.ptr != source.data() + source.size()) return std::nullopt;
    return number;
}

std::uint64_t workshop_seed() {
    return static_cast<std::uint64_t>(std::chrono::system_clock::now().time_since_epoch().count())
        ^ static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
}

} // namespace

bool GrideliumApp::workshop_screen() const {
    return screen == Screen::WorkshopHome || screen == Screen::Workshop || screen == Screen::BookEdit
        || screen == Screen::BookPreview || screen == Screen::BookLibrary;
}

void GrideliumApp::draw_workshop_panel(const Rect2& rect, bool stage) {
    if (rect.size.x <= 0 || rect.size.y <= 0) {
        return;
    }
    if (uses_neon_ui()) {
        draw_neon_panel(rect, stage ? Color{"0c091a"} : Color{"170e27"}, Color{"8549aa"}, 9);
        return;
    }
    const bool bureau = uses_bureau_ui();
    const auto dark = bureau ? Color{"0c2437"} : Color{"44231a"};
    const auto rim = bureau ? Color{"8096a5"} : Color{"bd8c4b"};
    const auto fill = stage ? dark : bureau ? Color{"0b1c28"} : Color{"eddbb6"};
    draw_rect(Rect2(rect.position + Vector2(3, 4), rect.size), Color(0, 0, 0, 0.53f));
    draw_rect(rect, fill);
    if (stage) {
        const auto& texture = workshop_textures[bureau ? 1 : 2];
        if (texture.is_valid()) {
            const auto size = texture->get_size();
            const auto clip = rect.size / std::max(rect.size.x / size.x, rect.size.y / size.y);
            draw_texture_rect_region(texture, rect, Rect2((size - clip) * 0.5f, clip), Color(1, 1, 1, 0.72f));
        }
    }
    draw_rect(rect, rim, false, 2);
    draw_rect(rect.grow(-4), rim.darkened(0.25f), false, 1);
    for (const auto& offset : {Vector2(6, 6), Vector2(rect.size.x - 6, 6),
                               Vector2(6, rect.size.y - 6), rect.size - Vector2(6, 6)}) {
        draw_circle(rect.position + offset, 2.5f, rim);
        if (bureau && stage) {
            const auto center = rect.position + offset;
            draw_line(center - Vector2(4, 0), center + Vector2(4, 0), rim.lightened(0.25f), 1);
            draw_line(center - Vector2(0, 4), center + Vector2(0, 4), rim.lightened(0.25f), 1);
        }
    }
}

void GrideliumApp::draw_workshop_chrome() {
    if (uses_neon_ui()) {
        draw_neon_background();
        const auto width = get_size().x;
        const Rect2 header(12, 9, width - 24, 58);
        draw_neon_panel(header, Color{"170e27"}, Color{"8749aa"});
        if (screen == Screen::BookEdit) {
            book_editor.draw_chrome();
            return;
        }
        const char* title = screen == Screen::Workshop ? "WORK_QUICK" : screen == Screen::BookPreview ? "WORK_PREVIEW"
            : screen == Screen::BookLibrary ? "WORK_LIBRARY" : "WORKSHOP";
        classic_fitted_text(text(title), Rect2(132, 9, width - 156, 58), 29, Color{"fbf0ff"},
            ui_theme->get_default_font(), HORIZONTAL_ALIGNMENT_LEFT);
        if (form_frame) {
            if (screen != Screen::WorkshopHome) {
                draw_workshop_panel(form_frame->get_rect().grow(8), false);
            }
            if (screen == Screen::WorkshopHome || screen == Screen::BookLibrary) {
                const auto form = form_frame->get_rect();
                const float left = form.get_end().x + 20;
                if (width - left > 180) {
                    draw_neon_workshop_art(Rect2(left, 80, width - left - 12, get_size().y - 102), 0.95f);
                }
            }
        }
        if (print_preview_controls) {
            draw_workshop_panel(print_preview_controls->get_rect().grow(6), true);
        }
        return;
    }
    constexpr std::array paths{"walnut.png", "drafting_table.png", "leather.png"};
    for (std::size_t index = 0; index < paths.size(); ++index) {
        if (workshop_textures[index].is_null()) {
            workshop_textures[index] = ResourceLoader::get_singleton()->load(
                String("res://art/workshop/") + paths[index], "Texture2D");
        }
    }
    const bool bureau = uses_bureau_ui();
    const auto size = get_size();
    const auto& background = workshop_textures[bureau ? 1 : 0];
    draw_rect(Rect2({}, size), bureau ? Color{"0a1722"} : Color{"2e180e"});
    if (background.is_valid()) {
        const auto native = background->get_size();
        const auto extent = native * std::max(size.x / native.x, size.y / native.y);
        draw_texture_rect(background, Rect2((size - extent) * 0.5f, extent), false);
    }

    const Rect2 header(12, 9, size.x - 24, 58);
    const auto metal = bureau ? Color{"8197a6"} : Color{"bc8b48"};
    draw_rect(header, bureau ? Color{"102432"} : Color{"311b12"});
    draw_rect(header, metal, false, 2);
    if (screen == Screen::BookEdit) {
        book_editor.draw_chrome();
        return;
    }
    const char* title = screen == Screen::Workshop ? "WORK_QUICK" : screen == Screen::BookPreview ? "WORK_PREVIEW"
        : screen == Screen::BookLibrary ? "WORK_LIBRARY" : "WORKSHOP";
    const auto face = bureau ? bureau_font(true) : ui_theme->get_default_font();
    classic_fitted_text(bureau ? text(title).to_upper() : text(title), Rect2(132, 9, size.x - 156, 58),
                        32, Color{"fff0d4"}, face, HORIZONTAL_ALIGNMENT_LEFT);
    if (form_frame) {
        draw_workshop_panel(form_frame->get_rect().grow(9), false);
    }
    if (print_preview_controls) {
        draw_workshop_panel(print_preview_controls->get_rect().grow(6), true);
    }
}

bool GrideliumApp::handle_workshop_command(Command command) {
    switch (command) {
    case Command::Workshop: show(Screen::WorkshopHome); break;
    case Command::QuickPrint:
        print_answer = quick_answers;
        show(Screen::Workshop);
        break;
    case Command::WorkshopBack:
        if (quick_job) quick_job->worker.request_stop();
        quick_update_due.reset();
        show(Screen::WorkshopHome);
        break;
    case Command::Generate:
        if (screen != Screen::Workshop) return false;
        request_quick_book(true);
        break;
    case Command::BookQuickCancel:
        if (quick_job) quick_job->worker.request_stop();
        quick_update_due.reset();
        update_print_preview();
        break;
    case Command::BookQuickEdit:
        if (quick_book_current()) {
            book_exit = Screen::Workshop;
            open_book(*quick_book, true);
        }
        break;
    case Command::BookLibrary:
        selected_book_id.clear();
        renaming_book = false;
        show(Screen::BookLibrary);
        break;
    case Command::BookNew:
        book_exit = screen == Screen::BookLibrary ? Screen::BookLibrary : Screen::WorkshopHome;
        open_book(book::make_book(utf8(text("WORK_UNTITLED"))), false);
        break;
    case Command::BookOpen:
    case Command::BookRename:
    case Command::BookRenameSave:
    case Command::BookDuplicate:
    case Command::BookDelete:
        handle_library_action(command);
        break;
    case Command::Export: open_export_dialog(); break;
    case Command::Print: print_requested = true; break;
    default: return false;
    }
    return true;
}

void GrideliumApp::workshop_home() {
    column = new_column(540, true);
    auto* quick = button(column, "WORK_QUICK", Command::QuickPrint, true);
    auto* editor = button(column, "WORK_EDITOR", Command::BookNew);
    auto* library = button(column, "WORK_LIBRARY", Command::BookLibrary);
    if (uses_neon_ui()) {
        for (const auto& [item, command] : {std::pair{quick, Command::QuickPrint}, {editor, Command::BookNew},
                                           {library, Command::BookLibrary}}) {
            item->set_button_icon(neon_action_icon(command));
            item->set_expand_icon(true);
            item->set_icon_alignment(HORIZONTAL_ALIGNMENT_LEFT);
            item->set_text_alignment(HORIZONTAL_ALIGNMENT_LEFT);
            item->set_custom_minimum_size({0, 65});
            item->add_theme_font_size_override("font_size", 24);
            item->add_theme_constant_override("icon_max_width", 26);
            item->add_theme_constant_override("h_separation", 19);
        }
        quick->grab_focus(true);
    } else {
        quick->grab_focus();
    }
}

void GrideliumApp::quick_print_form() {
    column = new_column(420, true);
    print_answer = quick_answers;
    auto* first_row = memnew(HBoxContainer);
    first_row->add_theme_constant_override("separation", 8);
    column->add_child(first_row);
    auto* pages = memnew(VBoxContainer);
    pages->set_h_size_flags(SIZE_EXPAND_FILL);
    first_row->add_child(pages);
    auto* counts = memnew(VBoxContainer);
    counts->set_h_size_flags(SIZE_EXPAND_FILL);
    first_row->add_child(counts);
    quick_pages_field = field(pages, "WORK_PAGE_COUNT", String::num_int64(quick_options.pages), 2);
    quick_count_option = options(counts, "WORK_PUZZLES_COUNT");
    for (const auto count : puzzle_counts) quick_count_option->add_item(String::num_int64(count));
    quick_count_option->select(std::ranges::find(puzzle_counts, quick_options.per_page) - puzzle_counts.begin());
    quick_type_option = options(column, "PUZZLE_TYPE", true);
    quick_type_option->add_item(puzzle_type_name(PuzzleType::Classic));
    quick_type_option->add_item(puzzle_type_name(PuzzleType::Killer));
    quick_type_option->add_item(puzzle_type_name(PuzzleType::Thermo));
    quick_type_option->select(static_cast<int>(quick_options.type));
    difficulty_option = options(column, "DIFFICULTY", true);
    for (int index = 0; index < 3; ++index) difficulty_option->add_item(difficulty_name(static_cast<Difficulty>(index)));
    difficulty_option->add_item(text("WORK_MIXED"));
    difficulty_option->select(quick_options.difficulty ? static_cast<int>(*quick_options.difficulty) : 3);
    quick_style_option = options(column, "WORK_STYLE", true);
    for (const auto* key : style_keys) quick_style_option->add_item(text(key));
    quick_style_option->select(static_cast<int>(quick_options.style));

    quick_format_option = options(column, "PUZZLE_FORMAT", true);
    for (const auto format : formats) quick_format_option->add_item(format_label(format));
    quick_format_option->select(std::ranges::find(formats, quick_options.format) - formats.begin());
    quick_layout_warning = label(column, "", 14, true);
    paper_answer = toggle(column, "INCLUDE_ANSWER", print_answer);
    paper_answer->set_text(text("WORK_INCLUDE_ANSWERS"));
    paper_answer->set_accessibility_name(text("INCLUDE_ANSWER"));
    paper_answer->set_tooltip_text(text("INCLUDE_ANSWER"));
    paper_answer->set_clip_text(true);
    paper_answer->connect("toggled", callable_mp(this, &GrideliumApp::choose_answer));

    advanced_toggle = toggle(column, "ADVANCED", workshop_advanced);
    advanced = memnew(VBoxContainer);
    advanced->add_theme_constant_override("separation", 8);
    column->add_child(advanced);
    quick_orientation_option = options(advanced, "WORK_ORIENTATION");
    quick_orientation_option->add_item(text("WORK_PORTRAIT"));
    quick_orientation_option->add_item(text("WORK_LANDSCAPE"));
    quick_orientation_option->select(static_cast<int>(quick_options.orientation));
    seed_field = field(advanced, "PUZZLE_CODE", workshop_code, 40);
    seed_field->set_placeholder("91823");
    label(advanced, text("CODE_HELP"), 14, true);
    refresh_advanced(workshop_advanced);
    advanced_toggle->connect("toggled", callable_mp(this, &GrideliumApp::refresh_advanced));

    quick_copy_button = button(advanced, "COPY_CODE", Command::CopyCode);
    auto* first_actions = memnew(HBoxContainer);
    first_actions->add_theme_constant_override("separation", 8);
    form_actions->add_child(first_actions);
    quick_generate_button = action_button(first_actions, "GENERATE", true);
    quick_generate_button->connect("pressed", callable_mp(this, &GrideliumApp::request_quick_book).bind(true));
    quick_edit_button = button(first_actions, "WORK_OPEN_EDITOR", Command::BookQuickEdit);

    auto* output = memnew(HBoxContainer);
    output->add_theme_constant_override("separation", 8);
    form_actions->add_child(output);
    export_button = button(output, "EXPORT", Command::Export);
    print_button = button(output, "PRINT", Command::Print);
    build_print_preview_controls();
    const auto changed = callable_mp(this, &GrideliumApp::queue_quick_book).unbind(1);
    quick_pages_field->connect("text_changed", changed);
    seed_field->connect("text_changed", changed);
    for (auto* choice : {quick_count_option, quick_type_option, difficulty_option, quick_style_option, quick_format_option, quick_orientation_option}) {
        choice->connect("item_selected", changed);
    }
    queue_quick_book();
}

void GrideliumApp::queue_quick_book() { request_quick_book(false); }

bool GrideliumApp::quick_book_current() const {
    return valid_quick_input && quick_book && applied_quick_options == quick_options && !quick_job && !quick_update_due;
}

void GrideliumApp::request_quick_book(bool replace) {
    if (replace && quick_job && !quick_job->worker.get_stop_token().stop_requested()) {
        quick_job->worker.request_stop();
        quick_update_due.reset();
        update_print_preview();
        return;
    }
    const auto count = unsigned_number(quick_pages_field->get_text());
    const auto input_code = seed_field->get_text().strip_edges();
    auto seed = unsigned_number(input_code);
    auto difficulty = difficulty_option->get_selected();
    auto format_index = quick_format_option->get_selected();
    auto type = static_cast<PuzzleType>(quick_type_option->get_selected());
    if (const auto encoded = parse_puzzle_code(utf8(input_code))) {
        const auto encoded_format = static_cast<int>(std::ranges::find(formats, encoded->format) - formats.begin());
        const auto encoded_difficulty = static_cast<int>(encoded->difficulty);
        if (input_code != workshop_code || (format_index == encoded_format && difficulty == encoded_difficulty && type == encoded->type)) {
            seed = encoded->seed;
            format_index = encoded_format;
            difficulty = encoded_difficulty;
            type = encoded->type;
            quick_type_option->select(static_cast<int>(type));
            difficulty_option->select(difficulty);
        } else {
            seed_field->set_text("");
        }
    }
    if (type == PuzzleType::Killer) {
        format_index = 0;
    }
    quick_format_option->select(format_index);
    quick_format_option->set_disabled(type == PuzzleType::Killer);
    workshop_code = seed_field->get_text().strip_edges();
    if (workshop_code.is_empty()) {
        seed = replace || quick_options.seed == 0 ? workshop_seed() : quick_options.seed;
    }
    const bool good_count = count && *count > 0 && *count <= book::limits::pages;
    valid_quick_input = good_count && seed.has_value();
    if (!valid_quick_input) {
        if (quick_job) quick_job->worker.request_stop();
        quick_update_due.reset();
        update_print_preview();
        quick_layout_warning->set_text(text(good_count ? "BAD_CODE" : "WORK_BAD_PAGES"));
        quick_layout_warning->show();
        return;
    }
    quick_options = {static_cast<std::size_t>(*count), puzzle_counts.at(quick_count_option->get_selected()),
        difficulty < 3 ? std::optional{static_cast<Difficulty>(difficulty)} : std::nullopt,
        static_cast<book::Style>(quick_style_option->get_selected()),
        static_cast<book::Orientation>(quick_orientation_option->get_selected()), *seed, formats.at(format_index), type};
    if (quick_job && quick_job->options != quick_options) {
        quick_job->worker.request_stop();
    }
    if (replace || applied_quick_options != quick_options) {
        quick_replace = replace;
        if (!quick_job || quick_job->options != quick_options || quick_job->worker.get_stop_token().stop_requested()) {
            quick_update_due = now_ms() + (replace ? 0 : 250);
        }
    } else {
        quick_update_due.reset();
    }
    update_print_preview();
}

void GrideliumApp::start_quick_book() {
    quick_update_due.reset();
    const bool same_tasks = applied_quick_options && applied_quick_options->format == quick_options.format
        && applied_quick_options->type == quick_options.type
        && applied_quick_options->difficulty == quick_options.difficulty && applied_quick_options->seed == quick_options.seed;
    const bool reuse = same_tasks && !quick_replace;
    auto previous = quick_book && (reuse || quick_replace) ? *quick_book : book::make_book();
    auto progress = std::make_shared<WorkshopProgress>();
    std::promise<std::optional<book::Book>> response;
    auto future = response.get_future();
    quick_job.emplace(QuickJob{quick_options, progress, std::move(future),
        std::jthread([options = quick_options, previous = std::move(previous), reuse, progress,
                      output = std::move(response)](std::stop_token stop) mutable {
            try {
                output.set_value(book::update_quick(options, previous, reuse, stop, [&](std::size_t done, std::size_t total) {
                    progress->done.store(done, std::memory_order_relaxed);
                    progress->total.store(total, std::memory_order_relaxed);
                }));
            } catch (...) {
                output.set_value(std::nullopt);
            }
        })});
    update_print_preview();
}

void GrideliumApp::collect_quick_book() {
    if (!quick_job) {
        if (quick_update_due && now_ms() >= *quick_update_due) {
            start_quick_book();
        }
        return;
    }
    if (quick_job->result.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        if (screen == Screen::Workshop && status) {
            const auto done = quick_job->progress->done.load(std::memory_order_relaxed);
            const auto total = quick_job->progress->total.load(std::memory_order_relaxed);
            status->set_text(text("GENERATING") + "  " + String::num_int64(done) + " / " + String::num_int64(total));
        }
        return;
    }
    const bool canceled = quick_job->worker.get_stop_token().stop_requested();
    const auto options = quick_job->options;
    auto result = quick_job->result.get();
    quick_job.reset();
    if (screen != Screen::Workshop) return;
    if (result && !canceled && options == quick_options) {
        result->name = utf8(text("WORK_UNTITLED"));
        result->include_answers = print_answer;
        quick_book = std::move(result);
        applied_quick_options = options;
    }
    if (status) status->set_text("");
    update_print_preview();
    if (!result && !canceled) notify_message("GENERATION_FAILED");
}

void GrideliumApp::open_book(book::Book book, bool dirty) {
    if (book.id.empty() && player_store) {
        if (const auto existing = books::Library(*player_store).list()) {
            const auto base = book.name;
            for (std::size_t suffix = 2; std::ranges::contains(*existing, book.name, &books::SavedBook::name); ++suffix) {
                book.name = base + " (" + std::to_string(suffix) + ")";
            }
        }
    }
    book_editor.open(std::move(book), dirty);
    show(Screen::BookEdit);
}

void GrideliumApp::book_library_form() {
    column = new_column(620, true);
    if (!player_store) {
        label(column, text("DATA_ERROR"), 18, true);
        return;
    }
    auto result = books::Library(*player_store).list();
    if (!result) {
        label(column, text("WORK_LIBRARY_ERROR"), 18, true);
        return;
    }
    book_entries = std::move(*result);
    const auto selected_entry = std::ranges::find(book_entries, selected_book_id, &books::SavedBook::id);
    if (selected_entry == book_entries.end()) selected_book_id = book_entries.empty() ? std::string{} : book_entries.front().id;
    if (renaming_book && !selected_book_id.empty()) {
        const auto item = std::ranges::find(book_entries, selected_book_id, &books::SavedBook::id);
        book_name_field = field(column, "WORK_BOOK_NAME", String::utf8(item->name.c_str()), 120);
        button(column, "WORK_SAVE_NAME", Command::BookRenameSave, true);
        book_name_field->grab_focus();
        return;
    }
    if (book_entries.empty()) {
        label(column, text("WORK_NO_BOOKS"), 19, true);
    } else {
        auto* book_option = options(column, "WORK_SAVED_BOOK");
        for (std::size_t index = 0; index < book_entries.size(); ++index) {
            const auto& entry = book_entries[index];
            auto name = String::utf8(entry.name.c_str());
            if (entry.damaged) name = text("WORK_DAMAGED") + String("  /  ") + name;
            book_option->add_item(name);
            if (entry.id == selected_book_id) book_option->select(static_cast<int>(index));
        }
        book_option->connect("item_selected", callable_mp(this, &GrideliumApp::select_saved_book));
        button(column, "WORK_BK_OPEN", Command::BookOpen, true);
        button(column, "WORK_BK_RENAME", Command::BookRename);
        button(column, "WORK_BK_DUPLICATE", Command::BookDuplicate);
        button(column, "WORK_BK_DELETE", Command::BookDelete);
    }
    button(column, "WORK_BK_NEW", Command::BookNew, book_entries.empty());
}

void GrideliumApp::select_saved_book(int index) {
    if (index >= 0 && static_cast<std::size_t>(index) < book_entries.size()) {
        selected_book_id = book_entries[static_cast<std::size_t>(index)].id;
    }
}

void GrideliumApp::handle_library_action(Command command) {
    if (!player_store || selected_book_id.empty() || screen != Screen::BookLibrary) return;
    auto library = books::Library(*player_store);
    const auto selected_entry = std::ranges::find(book_entries, selected_book_id, &books::SavedBook::id);
    if (selected_entry == book_entries.end()) return;
    switch (command) {
    case Command::BookOpen:
        if (auto result = library.load(selected_book_id)) {
            book_exit = Screen::BookLibrary;
            open_book(std::move(*result), false);
        } else notify_message("WORK_LIBRARY_ERROR");
        break;
    case Command::BookRename:
        if (selected_entry->damaged) {
            notify_message("WORK_LIBRARY_ERROR");
        } else {
            renaming_book = true;
            show(Screen::BookLibrary);
        }
        break;
    case Command::BookRenameSave:
        if (auto result = library.rename(selected_book_id, utf8(book_name_field->get_text().strip_edges())); !result) {
            notify_message("WORK_BAD_NAME");
        } else {
            renaming_book = false;
            show(Screen::BookLibrary);
        }
        break;
    case Command::BookDuplicate:
        if (auto result = library.duplicate(selected_book_id)) {
            selected_book_id = *result;
            show(Screen::BookLibrary);
        } else notify_message(result.error() == std::errc::no_space_on_device ? "WORK_BOOK_LIMIT" : "WORK_LIBRARY_ERROR");
        break;
    case Command::BookDelete: {
        const auto name = String::utf8(selected_entry->name.c_str());
        open_confirmation(text("WORK_DELETE_PROMPT").replace("{name}", name), false, text("WORK_LIBRARY"),
            [this, id = selected_book_id] {
                if (books::Library(*player_store).erase(id)) show(Screen::BookLibrary);
                else notify_message("WORK_LIBRARY_ERROR");
            });
        break;
    }
    default: break;
    }
}

bool GrideliumApp::save_book() {
    book_editor.flush_controls();
    if (!player_store) {
        notify_message("SAVE_ERROR");
        return false;
    }
    const auto& model = book_editor.current();
    auto saved = books::Library(*player_store).save(model);
    if (!saved) {
        notify_message(saved.error() == std::errc::no_space_on_device ? "WORK_BOOK_LIMIT" : "SAVE_ERROR");
        return false;
    }
    book_editor.mark_saved(*saved, model.name);
    notify_message("WORK_BOOK_SAVED");
    return true;
}

void GrideliumApp::resolve_book_close(std::function<void()> leave) {
    book_editor.flush_controls();
    if (!book_editor.dirty()) {
        leave();
        return;
    }
    open_confirmation(text("WORK_UNSAVED"), false, text("WORK_EDITOR"),
        [this, leave] { if (save_book()) leave(); }, "BK_SAVE", "WORK_DISCARD", leave);
}

void GrideliumApp::close_book_editor() {
    resolve_book_close([this] { show(book_exit); });
}

void GrideliumApp::preview_book() {
    print_answer = book_editor.current().include_answers;
    print_page = 0;
    show(Screen::BookPreview);
}

void GrideliumApp::book_preview_form() {
    column = new_column(420, true);
    label(column, String::utf8(book_editor.current().name.c_str()), 24);
    paper_answer = toggle(column, "INCLUDE_ANSWER", print_answer);
    paper_answer->connect("toggled", callable_mp(this, &GrideliumApp::choose_answer));
    auto* output = memnew(HBoxContainer);
    output->add_theme_constant_override("separation", 8);
    form_actions->add_child(output);
    export_button = button(output, "EXPORT", Command::Export, true);
    print_button = button(output, "PRINT", Command::Print);
    build_print_preview_controls();
    update_print_preview();
}

void GrideliumApp::choose_answer(bool checked) {
    print_answer = checked;
    if (screen == Screen::BookPreview) book_editor.set_answers(checked);
    else {
        quick_answers = checked;
        if (quick_book) quick_book->include_answers = checked;
    }
    print_page = 0;
    update_print_preview();
}

void GrideliumApp::select_print_page(int page) {
    if (page >= 0 && static_cast<std::size_t>(page) < print_ink.pages.size()) {
        print_page = static_cast<std::size_t>(page);
        reverse_texture.unref();
        print_page_field->set_text(String::num_int64(page + 1));
        previous_page_button->set_disabled(page == 0);
        next_page_button->set_disabled(print_page + 1 >= print_ink.pages.size());
        const auto model_pages = screen == Screen::Workshop ? quick_book->pages.size() : book_editor.current().pages.size();
        const bool answer = print_page >= model_pages;
        auto caption = text(answer ? "WORK_ANSWER_NUMBER" : "WORK_PAGE_NUMBER")
            .replace("{number}", String::num_int64(answer ? print_page - model_pages + 1 : print_page + 1));
        if (print_sides != 0) {
            caption += String::utf8(" · ") + text(print_page % 2 == 0 ? "WORK_FRONT" : "WORK_REVERSE");
        }
        print_side_label->set_text(caption);
        layout_print_preview();
    }
}

void GrideliumApp::move_print_page(int direction) {
    select_print_page(static_cast<int>(print_page) + direction);
}

void GrideliumApp::enter_print_page(const String& value) {
    const auto input = unsigned_number(value);
    if (input && *input >= 1 && *input <= print_ink.pages.size()) {
        select_print_page(static_cast<int>(*input - 1));
    } else {
        print_page_field->set_text(String::num_int64(print_page + 1));
    }
}

bool GrideliumApp::handle_preview_key(const Ref<InputEventKey>& key) {
    if ((screen != Screen::Workshop && screen != Screen::BookPreview) || print_ink.pages.empty()
        || !key->is_pressed() || key->is_ctrl_pressed() || key->is_alt_pressed()) {
        return false;
    }
    const auto* focus = get_viewport()->gui_get_focus_owner();
    if (focus && (focus == print_page_field || (focus != previous_page_button && focus != next_page_button
                                              && focus != print_preview_controls))) {
        return false;
    }
    switch (key->get_keycode()) {
    case KEY_LEFT: case KEY_PAGEUP: move_print_page(-1); return true;
    case KEY_RIGHT: case KEY_PAGEDOWN: move_print_page(1); return true;
    case KEY_HOME: select_print_page(0); return true;
    case KEY_END: select_print_page(static_cast<int>(print_ink.pages.size() - 1)); return true;
    default: return false;
    }
}

void GrideliumApp::change_print_sides(int index) {
    print_sides = index;
    reverse_texture.unref();
    select_print_page(static_cast<int>(print_page));
}

void GrideliumApp::build_print_preview_controls() {
    auto* sides = options(column, "WORK_SIDES", true);
    for (const auto* key : {"WORK_SIMPLEX", "WORK_LONG_EDGE", "WORK_SHORT_EDGE"}) {
        sides->add_item(text(key));
    }
    sides->select(print_sides);
    sides->connect("item_selected", callable_mp(this, &GrideliumApp::change_print_sides));
    print_scope_option = options(column, "WORK_PRINT_SCOPE", true);
    for (const auto* key : {"WORK_AS_PREVIEW", "WORK_TASKS_ONLY", "WORK_ANSWERS_ONLY"}) {
        print_scope_option->add_item(text(key));
    }
    print_scope_option->select(0);

    print_preview_controls = memnew(Control);
    print_preview_controls->set_focus_mode(FOCUS_CLICK);
    print_preview_controls->set_mouse_filter(MOUSE_FILTER_PASS);
    add_child(print_preview_controls);
    print_zoom = 1.0f;
    print_pan = {};
    print_clip = memnew(Control);
    print_clip->set_clip_contents(true);
    print_clip->set_mouse_filter(MOUSE_FILTER_PASS);
    print_clip->set_tooltip_text(text("PREVIEW_PAN_HINT"));
    print_preview_controls->add_child(print_clip);
    print_canvas = memnew(Control);
    print_canvas->set_mouse_filter(MOUSE_FILTER_IGNORE);
    print_clip->add_child(print_canvas);
    print_canvas->connect("draw", callable_mp(this, &GrideliumApp::draw_workshop));
    auto* footer = memnew(HBoxContainer);
    print_footer = footer;
    footer->add_theme_constant_override("separation", 6);
    print_preview_controls->add_child(footer);
    const auto zoom_action = [&](const char* key, const String& title, int direction) {
        auto* item = action_button(footer, key, false);
        item->set_text(title);
        item->set_accessibility_name(text(key));
        item->set_tooltip_text(text(key));
        item->set_theme_type_variation("CompactButton");
        item->add_theme_font_size_override("font_size", 15);
        item->set_custom_minimum_size({32, 32});
        item->connect("pressed", callable_mp(this, &GrideliumApp::change_print_zoom).bind(direction));
        return item;
    };
    print_zoom_out = zoom_action("BK_ZOOM_OUT", String::utf8("−"), -1);
    print_zoom_in = zoom_action("BK_ZOOM_IN", "+", 1);
    print_fit = zoom_action("BK_FIT", text("BK_FIT"), 0);
    previous_page_button = action_button(print_preview_controls, "WORK_PREVIOUS_PAGE", false);
    next_page_button = action_button(print_preview_controls, "WORK_NEXT_PAGE", false);
    previous_page_button->set_text(String::utf8("‹"));
    next_page_button->set_text(String::utf8("›"));
    for (const auto& [node, title] : {std::pair{previous_page_button, "WORK_PREVIOUS_PAGE"},
                                     std::pair{next_page_button, "WORK_NEXT_PAGE"}}) {
        node->set_accessibility_name(text(title));
        node->set_tooltip_text(text(title));
        node->set_theme_type_variation("CompactButton");
        node->set_custom_minimum_size({36, 43});
    }
    previous_page_button->connect("pressed", callable_mp(this, &GrideliumApp::move_print_page).bind(-1));
    next_page_button->connect("pressed", callable_mp(this, &GrideliumApp::move_print_page).bind(1));
    print_page_field = memnew(LineEdit);
    print_page_field->set_max_length(3);
    print_page_field->set_accessibility_name(text("PAGE"));
    print_page_field->set_tooltip_text(text("WORK_GO_TO_PAGE"));
    print_page_field->connect("text_submitted", callable_mp(this, &GrideliumApp::enter_print_page));
    print_page_field->add_theme_constant_override("minimum_character_width", 2);
    print_page_field->set_custom_minimum_size({57, 34});
    footer->add_child(print_page_field);
    footer->move_child(print_page_field, 0);
    print_page_count = memnew(Label);
    print_page_count->add_theme_color_override("font_color", Color{"fff0d4"});
    print_page_count->set_custom_minimum_size({45, 0});
    footer->add_child(print_page_count);
    footer->move_child(print_page_count, 1);
    print_side_label = memnew(Label);
    print_side_label->add_theme_color_override("font_color", Color{"fff0d4"});
    print_side_label->add_theme_font_size_override("font_size", 18);
    print_side_label->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_CENTER);
    print_preview_controls->add_child(print_side_label);
    form_frame->connect("resized", callable_mp(this, &GrideliumApp::layout_print_preview));
    layout_print_preview();
}

void GrideliumApp::layout_print_preview() {
    if (!form_frame || !print_preview_controls) {
        return;
    }
    const auto window = get_size();
    const auto form = form_frame->get_rect();
    const float gap = std::clamp(window.x * 0.024f, 12.0f, 34.0f);
    const float left = form.get_end().x + gap;
    const float top = form.position.y;
    const auto extent = Vector2(std::max(1.0f, window.x - left - gap),
                                std::max(1.0f, window.y - top - 20));
    print_preview_controls->set_position({left, top});
    print_preview_controls->set_size(extent);
    const auto view = print_view();
    print_clip->set_position(view.position);
    print_clip->set_size(view.size);
    print_clip->set_default_cursor_shape(print_panning ? CURSOR_DRAG : print_zoom > 1.0f ? CURSOR_CAN_DROP : CURSOR_ARROW);

    const auto visible = print_spread().intersection(view);
    constexpr float arrow_width = 36;
    const float arrow_y = visible.get_center().y - 22;
    previous_page_button->set_position({std::max(0.0f, visible.position.x - arrow_width - 8), arrow_y});
    next_page_button->set_position({std::min(extent.x - arrow_width, visible.get_end().x + 8), arrow_y});
    previous_page_button->set_size({arrow_width, 43});
    next_page_button->set_size({arrow_width, 43});

    const auto footer_size = print_footer->get_combined_minimum_size();
    print_footer->set_position({std::round((extent.x - footer_size.x) * 0.5f), extent.y - footer_size.y});
    print_footer->set_size(footer_size);
    print_zoom_out->set_disabled(print_zoom <= 1.0f);
    print_zoom_in->set_disabled(print_zoom >= 3.0f);
    print_fit->set_disabled(print_zoom <= 1.0f);
    print_side_label->set_position({0, 0});
    print_side_label->set_size({extent.x, 24});
    print_canvas->queue_redraw();
    queue_redraw();
}

void GrideliumApp::update_print_preview() {
    const bool current = quick_book_current();
    const auto* model = screen == Screen::BookPreview ? &book_editor.current() : current ? &*quick_book : nullptr;
    print_ink = model ? book::draw_document(*model, print_answer) : book::InkDocument{};
    print_texture.unref();
    reverse_texture.unref();
    const bool ready = !print_ink.pages.empty();
    for (auto* control : std::array<Control*, 8>{previous_page_button, next_page_button, print_page_field,
                                                 print_page_count, print_side_label, print_zoom_out, print_zoom_in, print_fit}) {
        control->set_visible(ready);
    }
    if (ready) {
        print_page_count->set_text("/ " + String::num_int64(print_ink.pages.size()));
        select_print_page(static_cast<int>(std::min(print_page, print_ink.pages.size() - 1)));
    }
    export_button->set_disabled(!ready);
    print_button->set_disabled(!ready);
    if (screen == Screen::Workshop) {
        const bool generating = quick_job && !quick_job->worker.get_stop_token().stop_requested();
        quick_generate_button->set_text(text(generating ? "WORK_CANCEL_GENERATION" : quick_book ? "REGENERATE" : "GENERATE"));
        quick_generate_button->set_disabled(!valid_quick_input && !generating);
        quick_edit_button->set_disabled(!current);
        quick_copy_button->set_visible(current && quick_options.pages == 1 && quick_options.per_page == 1);
        const auto cell = book::quick_cell_mm(quick_options);
        const bool small = cell < book::recommended_cell_mm(quick_options.format);
        quick_layout_warning->set_visible(small);
        if (small) {
            quick_layout_warning->set_text(text("WORK_SMALL_LAYOUT")
                .replace("{size}", String::num(cell, 1)));
        }
    }
    layout_print_preview();
}

Rect2 GrideliumApp::print_view() const {
    const auto extent = print_preview_controls->get_size();
    return {{44, 28}, {std::max(1.0f, extent.x - 88), std::max(1.0f, extent.y - 74)}};
}

bool GrideliumApp::print_is_spread() const {
    return !print_ink.pages.empty() && print_sides != 0 && print_view().size.x >= 470;
}

Rect2 GrideliumApp::print_spread() const {
    const auto view = print_view();
    const bool spread = print_is_spread();
    const auto paper = print_ink.pages.empty() ? Vector2(210, 297)
        : Vector2(print_ink.pages[print_page].size.width_mm, print_ink.pages[print_page].size.height_mm);
    constexpr float gutter = 14;
    const float page_width = spread ? (view.size.x - gutter) * 0.5f : view.size.x;
    const auto size = (paper * std::min(page_width / paper.x, view.size.y / paper.y) * print_zoom).round();
    const Vector2 spread_size(spread ? size.x * 2 + gutter : size.x, size.y);
    const auto excess = (spread_size - view.size).max(Vector2{}) * 0.5f;
    const auto pan = print_pan.clamp(-excess, excess);
    return {(view.get_center() - spread_size * 0.5f + pan).round(), spread_size};
}

void GrideliumApp::change_print_zoom(int direction) {
    if (!print_preview_controls || print_ink.pages.empty()) return;
    if (direction == 0) {
        print_zoom = 1.0f;
        print_pan = {};
        layout_print_preview();
    } else {
        zoom_print_at(direction > 0 ? 1.25f : 0.8f, print_view().get_center());
    }
}

void GrideliumApp::zoom_print_at(float factor, Vector2 anchor) {
    const auto previous = print_spread();
    if (previous.size.x < 1 || previous.size.y < 1) return;
    const auto relative = (anchor - previous.position) / previous.size;
    print_zoom = std::clamp(print_zoom * factor, 1.0f, 3.0f);
    print_pan = {};
    const auto centered = print_spread();
    print_pan = anchor - (centered.position + centered.size * relative);
    const auto actual = print_spread();
    print_pan = actual.get_center() - print_view().get_center();
    layout_print_preview();
}

bool GrideliumApp::handle_preview_input(const Ref<InputEvent>& event) {
    if (!print_clip || print_ink.pages.empty()) return false;
    if (const Ref<InputEventKey> key = event; key.is_valid()) {
        if (print_panning && key->is_pressed() && key->get_keycode() == KEY_ESCAPE) {
            print_panning = false;
            layout_print_preview();
            return true;
        }
        return handle_preview_key(key);
    }
    if (const Ref<InputEventMouseButton> mouse = event; mouse.is_valid()) {
        const bool inside = print_clip->get_global_rect().has_point(mouse->get_position());
        const auto button = mouse->get_button_index();
        if (inside && mouse->is_pressed() && !print_panning &&
            (button == MOUSE_BUTTON_WHEEL_UP || button == MOUSE_BUTTON_WHEEL_DOWN)) {
            zoom_print_at(button == MOUSE_BUTTON_WHEEL_UP ? 1.25f : 0.8f,
                          mouse->get_position() - print_preview_controls->get_position());
            return true;
        }
        if (button == MOUSE_BUTTON_LEFT && (print_panning || (inside && mouse->is_pressed()))) {
            if (mouse->is_pressed()) print_preview_controls->grab_focus();
            print_panning = mouse->is_pressed() && print_zoom > 1.0f;
            layout_print_preview();
            return true;
        }
    }
    if (const Ref<InputEventMouseMotion> motion = event; motion.is_valid() && print_panning) {
        print_pan += motion->get_relative();
        print_pan = print_spread().get_center() - print_view().get_center();
        layout_print_preview();
        return true;
    }
    return false;
}

void GrideliumApp::draw_workshop() {
    if (!print_canvas) return;
    const auto count = print_ink.pages.size();
    const bool spread = print_is_spread();
    const auto first = spread ? print_page - print_page % 2 : print_page;
    const auto model = print_spread();
    constexpr float gutter = 14;
    Vector2 size = model.size;
    if (spread) size.x = (size.x - gutter) * 0.5f;
    if (size.x < 1 || size.y < 1) return;
    auto position = model.position - print_view().position;
    auto& canvas = *print_canvas;
    const int texture_width = size.x;
    if (count > 0 && (print_texture.is_null() || print_texture_page != first || print_texture_width != texture_width)) {
        print_texture = ink_page_texture(print_ink.pages[first], texture_width);
        print_texture_page = first;
        print_texture_width = texture_width;
        reverse_texture.unref();
    }
    for (std::size_t index = 0; index < (spread ? 2U : 1U); ++index) {
        const Rect2 page(position, size);
        canvas.draw_rect(Rect2(position + Vector2(6, 7), size), Color(0.0, 0.0, 0.0, 0.29f));
        canvas.draw_rect(page, Color{"ffffff"});
        if (first + index >= count) {
            canvas.draw_multiline_string(ThemeDB::get_singleton()->get_fallback_font(),
                Vector2(position.x + 8, page.get_center().y),
                text(count == 0 ? "PREVIEW_EMPTY" : "WORK_BLANK_REVERSE"),
                HORIZONTAL_ALIGNMENT_CENTER, std::max(1.0f, size.x - 16), 14, -1, Color{"4a5c5b"});
        } else if (index == 0 && print_texture.is_valid()) {
            canvas.draw_texture_rect(print_texture, page, false);
        } else if (index == 1) {
            if (reverse_texture.is_null()) {
                reverse_texture = ink_page_texture(print_ink.pages[first + 1], texture_width);
            }
            if (reverse_texture.is_valid()) {
                canvas.draw_texture_rect(reverse_texture, page, false);
            }
        }
        if (spread && first + index == print_page) {
            canvas.draw_rect(page, uses_neon_ui() ? Color{"8657a9"} :
                uses_bureau_ui() ? Color{"95c2dc"} : Color{"d5a66c"}, false, 2);
        }
        position.x += size.x + gutter;
    }
}

Ref<ImageTexture> GrideliumApp::ink_page_texture(const book::InkPage& page, int width) {
    const auto raster = book::rasterize(page, std::clamp(width, 1, 2048));
    if (!raster) return {};
    PackedByteArray pixels;
    pixels.resize(static_cast<std::int64_t>(raster->rgba.size()));
    std::ranges::copy(raster->rgba, pixels.ptrw());
    const auto image = Image::create_from_data(raster->width, raster->height, false, Image::FORMAT_RGBA8, pixels);
    return image.is_valid() ? ImageTexture::create_from_image(image) : Ref<ImageTexture>{};
}

Ref<ImageTexture> GrideliumApp::book_page_texture(const book::Book& model, std::size_t page, int width, bool answers) {
    if (page < model.pages.size()) return ink_page_texture(book::draw_page(model, page), width);
    if (!answers) return {};
    const auto rendered = book::draw_document(model, true);
    return page < rendered.pages.size() ? ink_page_texture(rendered.pages[page], width) : Ref<ImageTexture>{};
}

void GrideliumApp::open_export_dialog() {
    if (print_ink.pages.empty() || file_dialog || (screen != Screen::Workshop && screen != Screen::BookPreview)) return;
    file_dialog = memnew(FileDialog);
    file_dialog->set_title(text("EXPORT"));
    file_dialog->set_file_mode(FileDialog::FILE_MODE_SAVE_FILE);
    file_dialog->set_access(FileDialog::ACCESS_FILESYSTEM);
    file_dialog->set_use_native_dialog(true);
    file_dialog->add_filter("*.pdf", "PDF");
    if (player_store) file_dialog->set_current_dir(display_path(player_store->root()));
    file_dialog->set_current_file("Gridelium.pdf");
    add_child(file_dialog);
    file_dialog->connect("file_selected", callable_mp(this, &GrideliumApp::export_selected));
    file_dialog->connect("canceled", callable_mp(this, &GrideliumApp::export_selected).bind(String{}));
    file_dialog->popup_centered_ratio(0.70);
}

void GrideliumApp::export_selected(const String& path) {
    if (file_dialog) {
        file_dialog->queue_free();
        file_dialog = nullptr;
    }
    if (path.is_empty() || print_ink.pages.empty() || (screen != Screen::Workshop && screen != Screen::BookPreview)) return;
    auto destination = native_path(path);
    if (destination.extension() != ".pdf" && destination.extension() != ".PDF") destination += ".pdf";
    notify_message(book::export_pdf(print_ink, destination) ? "PDF_SAVED" : "PDF_ERROR");
}

void GrideliumApp::choose_book_image() {
    if (screen != Screen::BookEdit || file_dialog || confirmation) return;
    file_dialog = memnew(FileDialog);
    file_dialog->set_title(text("WORK_IMAGE_DIALOG"));
    file_dialog->set_file_mode(FileDialog::FILE_MODE_OPEN_FILE);
    file_dialog->set_access(FileDialog::ACCESS_FILESYSTEM);
    file_dialog->set_use_native_dialog(true);
    file_dialog->add_filter("*.png,*.jpg,*.jpeg", text("WORK_IMAGE_FILES"));
    if (player_store) file_dialog->set_current_dir(display_path(player_store->root()));
    add_child(file_dialog);
    file_dialog->connect("file_selected", callable_mp(this, &GrideliumApp::import_book_image));
    file_dialog->connect("canceled", callable_mp(this, &GrideliumApp::import_book_image).bind(String{}));
    file_dialog->popup_centered_ratio(0.70);
}

void GrideliumApp::import_book_image(const String& path) {
    if (file_dialog) {
        file_dialog->queue_free();
        file_dialog = nullptr;
    }
    if (path.is_empty() || screen != Screen::BookEdit) return;
    auto image = book::import_image(native_path(path));
    if (image) book_editor.import_image(std::move(*image));
    else notify_message(image.error() == std::errc::file_too_large ? "WORK_IMAGE_SIZE" : "WORK_IMAGE_ERROR");
}

void GrideliumApp::print_preview() {
    if (file_dialog || print_ink.pages.empty() || (screen != Screen::Workshop && screen != Screen::BookPreview)) return;
    std::optional<book::InkDocument> selected;
    const auto scope = print_scope_option->get_selected();
    if (scope != 0) {
        const auto& model = screen == Screen::Workshop ? *quick_book : book_editor.current();
        selected = book::draw_document(model, scope == 2);
        if (scope == 2) {
            selected->pages.erase(selected->pages.begin(), selected->pages.begin() + model.pages.size());
        }
        if (selected->pages.empty()) {
            notify_message("BK_NO_PUZZLES");
            return;
        }
    }
    const auto owner = DisplayServer::get_singleton()->window_get_native_handle(DisplayServer::WINDOW_HANDLE, get_window()->get_window_id());
    const auto wide = [](const String& value) {
        const auto utf16 = value.utf16();
        return std::wstring(utf16.get_data(), utf16.get_data() + utf16.length());
    };
    constexpr std::array sides{book::Sides::One, book::Sides::LongEdge, book::Sides::ShortEdge};
    const auto printed = book::print(selected ? *selected : print_ink, static_cast<std::uintptr_t>(owner),
        wide(text("WORK_PRINT_CROP")), sides[print_sides], wide(text("WORK_PRINT_JOB")));
    if (!printed) notify_message("PRINT_ERROR");
    else if (*printed == book::PrintResult::WrongPaper) notify_message("WORK_PRINT_PAPER");
    else if (*printed == book::PrintResult::UnsupportedDuplex) notify_message("WORK_DUPLEX_UNSUPPORTED");
    else if (*printed == book::PrintResult::Printed) notify_message("PRINT_OK");
}

void GrideliumApp::reset_workshop() {
    if (quick_job) quick_job->worker.request_stop();
    quick_book.reset();
    quick_options = {};
    applied_quick_options.reset();
    quick_update_due.reset();
    valid_quick_input = false;
    print_ink.pages.clear();
    print_texture.unref();
    reverse_texture.unref();
    print_page = 0;
    print_answer = false;
    quick_answers = false;
    print_sides = 0;
    workshop_advanced = false;
    workshop_code = String{};
    book_entries.clear();
    selected_book_id.clear();
    renaming_book = false;
}

} // namespace gridelium::presentation
