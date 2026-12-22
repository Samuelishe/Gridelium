#include "app.hpp"

#include "../platform/book_output.hpp"

#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/check_button.hpp>
#include <godot_cpp/classes/display_server.hpp>
#include <godot_cpp/classes/file_dialog.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/option_button.hpp>
#include <godot_cpp/classes/v_box_container.hpp>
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
constexpr std::array style_keys{"WORK_STYLE_MAGAZINE", "WORK_STYLE_MINIMAL", "WORK_STYLE_BLUEPRINT", "WORK_STYLE_SOFT"};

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

bool GrideliumApp::handle_workshop_command(Command command) {
    switch (command) {
    case Command::Workshop: show(Screen::WorkshopHome); break;
    case Command::QuickPrint:
        print_answer = quick_answers;
        show(Screen::Workshop);
        break;
    case Command::WorkshopBack:
        if (quick_job) quick_job->worker.request_stop();
        show(Screen::WorkshopHome);
        break;
    case Command::Generate:
        if (screen != Screen::Workshop) return false;
        request_quick_book();
        break;
    case Command::BookQuickCancel:
        if (quick_job) quick_job->worker.request_stop();
        break;
    case Command::BookQuickEdit:
        if (!quick_job && quick_book) {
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
    case Command::BookPreviewBack: show(Screen::BookEdit); break;
    case Command::Export: open_export_dialog(); break;
    case Command::Print: print_requested = true; break;
    default: return false;
    }
    return true;
}

void GrideliumApp::workshop_home() {
    column = new_column(540, false, true);
    button(column, "WORK_QUICK", Command::QuickPrint, true)->grab_focus();
    button(column, "WORK_EDITOR", Command::BookNew);
    button(column, "WORK_LIBRARY", Command::BookLibrary);
    button(form_actions, "MENU", Command::Menu);
}

void GrideliumApp::quick_print_form() {
    column = new_column(420, false, true);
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
    difficulty_option = options(column, "DIFFICULTY");
    for (int index = 0; index < 3; ++index) difficulty_option->add_item(difficulty_name(static_cast<Difficulty>(index)));
    difficulty_option->add_item(text("WORK_MIXED"));
    difficulty_option->select(quick_options.difficulty ? static_cast<int>(*quick_options.difficulty) : 3);
    quick_style_option = options(column, "WORK_STYLE");
    for (const auto* key : style_keys) quick_style_option->add_item(text(key));
    quick_style_option->select(static_cast<int>(quick_options.style));

    auto* preview_controls = memnew(HBoxContainer);
    preview_controls->add_theme_constant_override("separation", 10);
    column->add_child(preview_controls);
    auto* page_controls = memnew(VBoxContainer);
    page_controls->set_h_size_flags(SIZE_EXPAND_FILL);
    preview_controls->add_child(page_controls);
    paper_page_option = options(page_controls, "PAGE");
    paper_page_option->set_clip_text(true);
    paper_page_option->connect("item_selected", callable_mp(this, &GrideliumApp::select_print_page));
    auto* answer_controls = memnew(VBoxContainer);
    answer_controls->set_h_size_flags(SIZE_EXPAND_FILL);
    answer_controls->set_alignment(BoxContainer::ALIGNMENT_END);
    preview_controls->add_child(answer_controls);
    paper_answer = toggle(answer_controls, "INCLUDE_ANSWER", print_answer);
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
    seed_field = field(advanced, "PUZZLE_CODE", workshop_code, 20);
    seed_field->set_placeholder("91823");
    label(advanced, text("CODE_HELP"), 14, true);
    refresh_advanced(workshop_advanced);
    advanced_toggle->connect("toggled", callable_mp(this, &GrideliumApp::refresh_advanced));

    if (quick_book && quick_options.pages == 1 && quick_options.per_page == 1) {
        button(column, "COPY_CODE", Command::CopyCode);
    }
    auto* first_actions = memnew(HBoxContainer);
    first_actions->add_theme_constant_override("separation", 8);
    form_actions->add_child(first_actions);
    button(first_actions, quick_job ? "WORK_CANCEL_GENERATION" : quick_book ? "REGENERATE" : "GENERATE",
           quick_job ? Command::BookQuickCancel : Command::Generate, true);
    if (quick_book) button(first_actions, "WORK_OPEN_EDITOR", Command::BookQuickEdit)->set_disabled(quick_job.has_value());

    auto* output = memnew(HBoxContainer);
    output->add_theme_constant_override("separation", 8);
    form_actions->add_child(output);
    export_button = button(output, "EXPORT", Command::Export);
    print_button = button(output, "PRINT", Command::Print);
    button(form_actions, "WORK_BACK", Command::WorkshopBack);
    update_print_preview();
}

void GrideliumApp::request_quick_book() {
    if (quick_job) return;
    const auto count = unsigned_number(quick_pages_field->get_text());
    if (!count || *count == 0 || *count > book::limits::pages) {
        notify_message("WORK_BAD_PAGES");
        return;
    }
    workshop_code = seed_field->get_text().strip_edges();
    const auto seed = workshop_code.is_empty() ? std::optional{workshop_seed()} : unsigned_number(workshop_code);
    if (!seed) {
        notify_message("BAD_CODE");
        return;
    }
    const auto difficulty = difficulty_option->get_selected();
    quick_options = {static_cast<std::size_t>(*count), puzzle_counts.at(quick_count_option->get_selected()),
        difficulty < 3 ? std::optional{static_cast<Difficulty>(difficulty)} : std::nullopt,
        static_cast<book::Style>(quick_style_option->get_selected()),
        static_cast<book::Orientation>(quick_orientation_option->get_selected()), *seed};

    auto progress = std::make_shared<WorkshopProgress>();
    std::promise<std::optional<book::Book>> response;
    auto future = response.get_future();
    quick_job.emplace(QuickJob{progress, std::move(future),
        std::jthread([options = quick_options, progress, output = std::move(response)](std::stop_token stop) mutable {
            try {
                output.set_value(book::make_quick(options, stop, [&](std::size_t done, std::size_t total) {
                    progress->done.store(done, std::memory_order_relaxed);
                    progress->total.store(total, std::memory_order_relaxed);
                }));
            } catch (...) {
                output.set_value(std::nullopt);
            }
        })});
    show(Screen::Workshop);
}

void GrideliumApp::collect_quick_book() {
    if (quick_job->result.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        if (screen == Screen::Workshop && status) {
            const auto done = quick_job->progress->done.load(std::memory_order_relaxed);
            const auto total = quick_job->progress->total.load(std::memory_order_relaxed);
            status->set_text(text("GENERATING") + "  " + String::num_int64(done) + " / " + String::num_int64(total));
        }
        return;
    }
    const bool canceled = quick_job->worker.get_stop_token().stop_requested();
    auto result = quick_job->result.get();
    quick_job.reset();
    if (screen != Screen::Workshop) return;
    if (result && !canceled) {
        result->name = utf8(text("WORK_UNTITLED"));
        result->include_answers = print_answer;
        quick_book = std::move(result);
        print_page = 0;
    }
    show(Screen::Workshop);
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
    column = new_column(620, false, true);
    button(form_actions, "WORK_BACK", Command::WorkshopBack);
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
    column = new_column(420, false, true);
    label(column, String::utf8(book_editor.current().name.c_str()), 24);
    paper_answer = toggle(column, "INCLUDE_ANSWER", print_answer);
    paper_answer->connect("toggled", callable_mp(this, &GrideliumApp::choose_answer));
    paper_page_option = options(column, "PAGE");
    paper_page_option->connect("item_selected", callable_mp(this, &GrideliumApp::select_print_page));
    auto* output = memnew(HBoxContainer);
    output->add_theme_constant_override("separation", 8);
    form_actions->add_child(output);
    export_button = button(output, "EXPORT", Command::Export, true);
    print_button = button(output, "PRINT", Command::Print);
    button(form_actions, "WORK_RETURN_EDITOR", Command::BookPreviewBack);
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
        queue_redraw();
    }
}

void GrideliumApp::update_print_preview() {
    const auto* model = screen == Screen::BookPreview ? &book_editor.current() : quick_book ? &*quick_book : nullptr;
    print_ink = model ? book::draw_document(*model, print_answer) : book::InkDocument{};
    print_texture.unref();
    paper_page_option->clear();
    if (!model) paper_page_option->add_item(text("PUZZLE_PAGE"));
    for (std::size_t index = 0; index < print_ink.pages.size(); ++index) {
        const bool answer = index >= model->pages.size();
        if (model->pages.size() == 1 && (!answer || print_ink.pages.size() == 2)) {
            paper_page_option->add_item(text(answer ? "ANSWER_PAGE" : "PUZZLE_PAGE"));
        } else {
            const auto number = answer ? index - model->pages.size() + 1 : index + 1;
            paper_page_option->add_item(text(answer ? "WORK_ANSWER_NUMBER" : "WORK_PAGE_NUMBER")
                .replace("{number}", String::num_int64(number)));
        }
    }
    print_page = std::min(print_page, print_ink.pages.empty() ? std::size_t{0} : print_ink.pages.size() - 1);
    paper_page_option->select(static_cast<int>(print_page));
    paper_page_option->set_disabled(print_ink.pages.size() < 2);
    export_button->set_disabled(print_ink.pages.empty() || quick_job.has_value());
    print_button->set_disabled(print_ink.pages.empty() || quick_job.has_value());
    queue_redraw();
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
    if (quick_job || print_ink.pages.empty() || file_dialog || (screen != Screen::Workshop && screen != Screen::BookPreview)) return;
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
    if (path.is_empty()) return;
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
    if (quick_job || file_dialog || print_ink.pages.empty() || (screen != Screen::Workshop && screen != Screen::BookPreview)) return;
    const auto owner = DisplayServer::get_singleton()->window_get_native_handle(DisplayServer::WINDOW_HANDLE, get_window()->get_window_id());
    const auto wide = text("WORK_PRINT_CROP").utf16();
    const std::wstring message(wide.get_data(), wide.get_data() + wide.length());
    const auto printed = book::print(print_ink, static_cast<std::uintptr_t>(owner), message);
    if (!printed) notify_message("PRINT_ERROR");
    else if (*printed == book::PrintResult::WrongPaper) notify_message("WORK_PRINT_PAPER");
    else if (*printed == book::PrintResult::Printed) notify_message("PRINT_OK");
}

void GrideliumApp::reset_workshop() {
    if (quick_job) quick_job->worker.request_stop();
    quick_book.reset();
    quick_options = {};
    print_ink.pages.clear();
    print_texture.unref();
    print_page = 0;
    print_answer = false;
    quick_answers = false;
    workshop_advanced = false;
    workshop_code = String{};
    book_entries.clear();
    selected_book_id.clear();
    renaming_book = false;
}

} // namespace gridelium::presentation
