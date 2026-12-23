#include "printing.hpp"

#include "book_output.hpp"

#include <array>
#include <cmath>
#include <optional>
#include <string_view>
#include <utility>

namespace gridelium {
namespace {

constexpr double a4_width_mm = 210.0;
constexpr double a4_height_mm = 297.0;

// Штриховое начертание сохранено для совместимости старого A4 API.
constexpr std::array<std::string_view, 10> digits = {
    "",
    "12 30 39 / 19 59",
    "02 10 50 62 63 08 09 69",
    "01 10 50 61 63 54 34 / 54 65 68 59 19 08",
    "59 50 06 66",
    "60 10 04 44 65 68 59 19 08",
    "50 30 11 04 07 19 59 67 65 54 24 05",
    "00 60 29",
    "10 50 61 63 54 14 03 01 10 / 14 05 08 19 59 68 65 54 14",
    "65 44 14 03 01 10 50 61 65 58 39 19"
};

void draw_digit(PrintPage& page, int digit, double center_x, double center_y, double height) {
    if (digit < 1 || digit > 9) {
        return;
    }
    const auto encoded = digits[static_cast<std::size_t>(digit)];
    const double step = height / 9.0;
    const double origin_x = center_x - 3.0 * step;
    const double origin_y = center_y - 4.5 * step;
    std::optional<std::pair<double, double>> previous;
    for (std::size_t i = 0; i < encoded.size(); ++i) {
        if (encoded[i] == '/') {
            previous.reset();
        }
        if (encoded[i] < '0' || encoded[i] > '9') {
            continue;
        }
        const double x = origin_x + static_cast<double>(encoded[i] - '0') * step;
        const double y = origin_y + static_cast<double>(encoded[++i] - '0') * step;
        if (previous) {
            page.strokes.push_back({previous->first, previous->second, x, y, height * 0.09});
        }
        previous = {x, y};
    }
}

PrintPage draw_page(const Grid& grid, double size_mm, double top_mm) {
    PrintPage page{a4_width_mm, a4_height_mm, {}, {}};
    const double left_mm = (page.width_mm - size_mm) / 2.0;
    const double step_mm = size_mm / 9.0;
    for (int line = 0; line <= 9; ++line) {
        const double x = left_mm + line * step_mm;
        const double y = top_mm + line * step_mm;
        const double width_mm = line % 3 == 0 ? 0.7 : 0.24;
        page.strokes.push_back({x, top_mm, x, top_mm + size_mm, width_mm});
        page.strokes.push_back({left_mm, y, left_mm + size_mm, y, width_mm});
    }
    for (std::size_t cell = 0; cell < grid.size(); ++cell) {
        const double x = left_mm + (static_cast<double>(cell % 9) + 0.5) * step_mm;
        const double y = top_mm + (static_cast<double>(cell / 9) + 0.5) * step_mm;
        draw_digit(page, grid[cell], x, y, step_mm * 0.48);
    }
    return page;
}

book::InkDocument to_ink(const PrintDocument& document) {
    book::InkDocument result;
    if (document.pages.empty() || document.pages.size() > 2) return result;
    for (const auto& page : document.pages) {
        if (page.width_mm != a4_width_mm || page.height_mm != a4_height_mm
            || (page.strokes.empty() && page.drawings.empty())) {
            return {};
        }
        book::InkPage converted{{page.width_mm, page.height_mm}, page.drawings};
        for (const auto& stroke : page.strokes) {
            const auto within = [](double value, double edge) { return value >= 0 && value <= edge; };
            if (!within(stroke.x1_mm, page.width_mm) || !within(stroke.x2_mm, page.width_mm)
                || !within(stroke.y1_mm, page.height_mm) || !within(stroke.y2_mm, page.height_mm)
                || !(stroke.width_mm > 0 && stroke.width_mm <= 5)) return {};
            converted.drawings.emplace_back(book::InkPath{
                {{{{stroke.x1_mm, stroke.y1_mm}, {stroke.x2_mm, stroke.y2_mm}}, false}},
                std::nullopt, 0.0, stroke.width_mm});
        }
        result.pages.push_back(std::move(converted));
    }
    return result;
}

} // namespace

PrintDocument make_print_document(const Puzzle& puzzle, bool include_answer) {
    PrintDocument result;
    if ((puzzle.type != PuzzleType::Thermo && puzzle.format != Format::Classic) || !valid_puzzle(puzzle, false)) {
        return result;
    }
    if (puzzle.type != PuzzleType::Classic) {
        auto model = book::make_book();
        auto style = book::style_for(book::Style::Magazine);
        style.number = false;
        if (!book::add_object(model, model.pages.front().id, {24, 57, 162, 162, 0},
                              book::Sudoku{puzzle, puzzle.generation, style, {}})) {
            return result;
        }
        auto ink = book::draw_document(model, include_answer);
        for (auto& page : ink.pages) {
            result.pages.push_back({page.size.width_mm, page.size.height_mm, {}, std::move(page.drawings)});
        }
        return result;
    }
    result.pages.push_back(draw_page(puzzle.givens, 162.0, 57.0));
    if (include_answer) {
        result.pages.push_back(draw_page(puzzle.solution, 90.0, 57.0));
    }
    return result;
}

std::expected<void, std::error_code> export_pdf(const PrintDocument& document, const std::filesystem::path& path) {
    return book::export_pdf(to_ink(document), path);
}

std::expected<bool, std::error_code> print_document(const PrintDocument& document, std::uintptr_t owner_window) {
    auto result = book::print(to_ink(document), owner_window, {});
    if (!result) return std::unexpected(result.error());
    if (*result == book::PrintResult::WrongPaper)
        return std::unexpected(std::make_error_code(std::errc::invalid_argument));
    return *result == book::PrintResult::Printed;
}

} // namespace gridelium
