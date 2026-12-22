#include "book.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <numbers>
#include <utility>

namespace gridelium::book {
namespace {

InkContour line(Point first, Point last) {
    return {{first, last}, false};
}

InkContour polygon(std::initializer_list<Point> points) {
    return {std::vector<Point>(points), true};
}

InkContour rectangle(double x, double y, double width, double height) {
    return polygon({{x, y}, {x + width, y}, {x + width, y + height}, {x, y + height}});
}

InkContour ellipse(Point center, double rx, double ry, int sides = 30) {
    InkContour result{{}, true};
    result.points.reserve(static_cast<std::size_t>(sides));
    for (int index = 0; index < sides; ++index) {
        const auto angle = 2 * std::numbers::pi * index / sides;
        result.points.push_back({center.x + rx * std::cos(angle), center.y + ry * std::sin(angle)});
    }
    return result;
}

InkContour open(std::initializer_list<Point> points) {
    return {std::vector<Point>(points), false};
}

void add_path(InkPage& page, const Geometry& geometry, std::vector<InkContour> contours,
              std::optional<double> fill, std::optional<double> stroke, double stroke_mm, bool scale = false) {
    for (auto& contour : contours) {
        for (auto& point : contour.points) {
            if (scale) {
                point.x *= geometry.width_mm;
                point.y *= geometry.height_mm;
            }
            point = to_page(geometry, point);
        }
    }
    page.drawings.emplace_back(InkPath{std::move(contours), fill, stroke, stroke_mm});
}

void add_text(InkPage& page, const Geometry& geometry, Point origin, double width_mm, double height_mm,
              const Text& text) {
    if (text.text.empty()) {
        return;
    }
    page.drawings.emplace_back(InkText{text.text, to_page(geometry, origin), width_mm, text.size_mm,
                                       text.gray, geometry.angle_deg, text.typeface, text.alignment, height_mm});
}

void page_background(InkPage& page, Background background, double strength) {
    if (background == Background::White || strength == 0) {
        return;
    }
    const auto [width, height] = page.size;
    std::vector<InkContour> marks;
    constexpr double edge = 8;
    const double ink = 1 - strength * 0.65;
    if (background == Background::Border) {
        marks = {rectangle(5, 5, width - 10, height - 10), rectangle(7, 7, width - 14, height - 14)};
        for (const auto [x, y] : std::array{Point{edge, edge}, Point{width - edge, edge},
                                             Point{width - edge, height - edge}, Point{edge, height - edge}}) {
            marks.push_back(polygon({{x, y - 2}, {x + 2, y}, {x, y + 2}, {x - 2, y}}));
        }
    } else if (background == Background::Grid) {
        for (double x = edge; x < width - edge; x += 8) {
            marks.push_back(line({x, edge}, {x, height - edge}));
        }
        for (double y = edge; y < height - edge; y += 8) {
            marks.push_back(line({edge, y}, {width - edge, y}));
        }
    } else {
        for (double y = edge; y < height - edge; y += 7) {
            for (double x = edge; x < width - edge; x += 7) {
                marks.push_back(ellipse({x, y}, 0.22, 0.22, 8));
            }
        }
        page.drawings.emplace_back(InkPath{std::move(marks), ink, std::nullopt, 0});
        return;
    }
    page.drawings.emplace_back(InkPath{std::move(marks), std::nullopt, ink, 0.15});
}

void draw_sudoku(InkPage& page, const Geometry& geometry, const SudokuStyle& style, const Grid& cells,
                 std::string caption, std::size_t number) {
    const auto side = geometry.width_mm;
    const auto step = side / 9;
    if (style.fill) {
        add_path(page, geometry, {rectangle(0, 0, side, side)}, style.fill_gray, std::nullopt, 0);
        if (style.alternate_gray != style.fill_gray) {
            std::vector<InkContour> blocks;
            for (int row = 0; row < 3; ++row) {
                for (int column = 0; column < 3; ++column) {
                    if ((row + column) % 2 != 0) {
                        blocks.push_back(rectangle(column * 3 * step, row * 3 * step, step * 3, step * 3));
                    }
                }
            }
            add_path(page, geometry, std::move(blocks), style.alternate_gray, std::nullopt, 0);
        }
    }
    std::vector<InkContour> inner;
    std::vector<InkContour> divisions;
    for (int offset = 1; offset < 9; ++offset) {
        const auto axis = offset * step;
        auto& target = offset % 3 == 0 ? divisions : inner;
        target.push_back(line({0, axis}, {side, axis}));
        target.push_back(line({axis, 0}, {axis, side}));
    }
    add_path(page, geometry, std::move(inner), std::nullopt, style.line_gray, style.line_mm);
    add_path(page, geometry, std::move(divisions), std::nullopt, style.line_gray, style.block_mm);
    add_path(page, geometry, {rectangle(0, 0, side, side)}, std::nullopt, style.line_gray, style.border_mm);

    for (std::size_t cell = 0; cell < cells.size(); ++cell) {
        if (cells[cell] > 0) {
            const auto x = static_cast<double>(cell % 9) * step;
            const auto y = static_cast<double>(cell / 9) * step;
            const auto text_size = step * style.digit_scale;
            add_text(page, geometry, {x, y + (step - text_size) / 2}, step, text_size * 1.12,
                     Text{std::to_string(cells[cell]), text_size, 0, style.typeface, Alignment::Center});
        }
    }
    if (style.number) {
        const auto prefix = std::to_string(number);
        caption = caption.empty() ? prefix : prefix + "  " + caption;
    }
    add_text(page, geometry, {0, side + 1.2}, side, 4.3,
             Text{std::move(caption), 3.1, style.line_gray, Typeface::Sans, Alignment::Center});
}

std::vector<InkContour> decorative_contours(Decor kind) {
    switch (kind) {
    case Decor::Frame:
        return {rectangle(0.03, 0.03, 0.94, 0.94), rectangle(0.08, 0.08, 0.84, 0.84)};
    case Decor::Star: {
        constexpr int tips = 10;
        InkContour star{{}, true};
        for (int index = 0; index < tips; ++index) {
            const auto radian = 2 * std::numbers::pi * index / tips - std::numbers::pi / 2;
            const auto radius = index % 2 == 0 ? 0.48 : 0.21;
            star.points.push_back({0.5 + radius * std::cos(radian), 0.5 + radius * std::sin(radian)});
        }
        return {std::move(star)};
    }
    case Decor::Moon:
        return {polygon({{0.76, 0.09}, {0.56, 0.16}, {0.43, 0.32}, {0.41, 0.52}, {0.48, 0.69},
                    {0.64, 0.82}, {0.83, 0.85}, {0.69, 0.94}, {0.46, 0.95}, {0.25, 0.86},
                    {0.11, 0.68}, {0.07, 0.47}, {0.13, 0.27}, {0.29, 0.11}, {0.51, 0.05}})};
    case Decor::Planet:
        return {ellipse({0.5, 0.47}, 0.34, 0.34), open({{0.18, 0.52}, {0.05, 0.63}, {0.03, 0.71},
                    {0.16, 0.75}, {0.41, 0.71}, {0.69, 0.59}, {0.93, 0.42}, {0.98, 0.32}, {0.84, 0.29}})};
    case Decor::Pumpkin:
        return {ellipse({0.5, 0.55}, 0.47, 0.35), ellipse({0.5, 0.55}, 0.25, 0.35),
                open({{0.48, 0.20}, {0.46, 0.10}, {0.56, 0.05}, {0.60, 0.11}, {0.56, 0.20}})};
    case Decor::Ghost:
        return {polygon({{0.08, 0.88}, {0.12, 0.30}, {0.20, 0.16}, {0.34, 0.08}, {0.50, 0.05},
                    {0.66, 0.08}, {0.80, 0.16}, {0.88, 0.30}, {0.92, 0.88}, {0.73, 0.73},
                    {0.58, 0.92}, {0.45, 0.73}, {0.30, 0.92}, {0.20, 0.75}}),
                ellipse({0.37, 0.39}, 0.04, 0.06), ellipse({0.63, 0.39}, 0.04, 0.06)};
    case Decor::Palm:
        return {open({{0.33, 0.95}, {0.46, 0.74}, {0.54, 0.50}, {0.54, 0.27}, {0.45, 0.14}}),
                open({{0.44, 0.95}, {0.53, 0.74}, {0.60, 0.49}, {0.59, 0.26}, {0.50, 0.17}}),
                open({{0.55, 0.26}, {0.37, 0.09}, {0.16, 0.12}, {0.06, 0.25}, {0.27, 0.18}, {0.55, 0.26},
                      {0.72, 0.08}, {0.89, 0.10}, {0.97, 0.19}, {0.77, 0.19}, {0.55, 0.26},
                      {0.81, 0.25}, {0.94, 0.39}, {0.76, 0.33}, {0.55, 0.26}, {0.37, 0.30}, {0.21, 0.44}})};
    case Decor::Circuit:
        return {open({{0.04, 0.14}, {0.42, 0.14}, {0.62, 0.35}, {0.89, 0.35}}),
                open({{0.04, 0.48}, {0.35, 0.48}, {0.58, 0.70}, {0.89, 0.70}}),
                open({{0.04, 0.81}, {0.34, 0.81}, {0.46, 0.93}, {0.89, 0.93}}),
                ellipse({0.92, 0.35}, 0.04, 0.04), ellipse({0.92, 0.70}, 0.04, 0.04),
                ellipse({0.92, 0.93}, 0.04, 0.04)};
    }
    return {};
}

std::size_t puzzle_count(const Page& page) {
    return static_cast<std::size_t>(std::ranges::count_if(page.objects, [](const auto& object) {
        return std::holds_alternative<Sudoku>(object.data);
    }));
}

InkPage render_page(const Book& book, const Page& source, std::size_t& current) {
    InkPage page{page_size(book.orientation), {}};
    page_background(page, source.background, source.background_strength);
    for (const auto& object : source.objects) {
        const auto& geometry = object.geometry;
        if (const auto* sudoku = std::get_if<Sudoku>(&object.data)) {
            draw_sudoku(page, geometry, sudoku->style, sudoku->puzzle.givens, sudoku->caption, ++current);
        } else if (const auto* text = std::get_if<Text>(&object.data)) {
            add_text(page, geometry, {0, 0}, geometry.width_mm, geometry.height_mm, *text);
        } else if (const auto* picture = std::get_if<Picture>(&object.data)) {
            if (auto image = find_image(book, picture->resource_id)) {
                page.drawings.emplace_back(InkImage{std::move(image), corners(geometry), picture->opacity});
            }
        } else if (const auto* ornament = std::get_if<Decoration>(&object.data)) {
            add_path(page, geometry, decorative_contours(ornament->kind), std::nullopt, ornament->gray,
                     ornament->stroke_mm, true);
        }
    }
    return page;
}

void add_answers(InkDocument& document, const Book& book) {
    std::vector<const Sudoku*> puzzles;
    for (const auto& page : book.pages) {
        for (const auto& object : page.objects) {
            if (const auto* sudoku = std::get_if<Sudoku>(&object.data)) {
                puzzles.push_back(sudoku);
            }
        }
    }
    const auto size = page_size(book.orientation);
    auto style = style_for(Style::Magazine);
    style.border_mm = 0.42;
    style.block_mm = 0.28;
    style.line_mm = 0.13;
    style.fill = false;
    if (puzzles.size() == 1) {
        InkPage answer{size, {}};
        draw_sudoku(answer, {(size.width_mm - 90) / 2, 57, 90, 90, 0}, style, puzzles.front()->puzzle.solution, {}, 1);
        document.pages.push_back(std::move(answer));
        return;
    }

    const auto margin = std::max(book.margin_mm, 8.0);
    constexpr double gutter = 5;
    constexpr double readable_side_mm = 42;
    const auto columns = std::clamp(static_cast<int>((size.width_mm - 2 * margin + gutter) / (readable_side_mm + gutter)),
                                    1, book.orientation == Orientation::Portrait ? 3 : 4);
    const auto rows = std::clamp(static_cast<int>((size.height_mm - 2 * margin + gutter) / (readable_side_mm + gutter + 6)),
                                 1, book.orientation == Orientation::Portrait ? 4 : 3);
    const auto per_sheet = static_cast<std::size_t>(columns * rows);
    const auto width = (size.width_mm - 2 * margin - (columns - 1) * gutter) / columns;
    const auto height = (size.height_mm - 2 * margin - (rows - 1) * gutter) / rows;
    const auto side = std::min(width, height - 6);
    for (std::size_t start = 0; start < puzzles.size(); start += per_sheet) {
        InkPage answer{size, {}};
        const auto last = std::min(start + per_sheet, puzzles.size());
        for (std::size_t item = start; item < last; ++item) {
            const auto placement = item - start;
            const auto x = margin + (placement % columns) * (width + gutter) + (width - side) / 2;
            const auto y = margin + (placement / columns) * (height + gutter) + (height - side - 6) / 2;
            draw_sudoku(answer, {x, y, side, side, 0}, style, puzzles[item]->puzzle.solution, {}, item + 1);
        }
        document.pages.push_back(std::move(answer));
    }
}

} // namespace

std::vector<PuzzleNumber> number_puzzles(const Book& book) {
    std::vector<PuzzleNumber> result;
    for (const auto& page : book.pages) {
        for (const auto& object : page.objects) {
            if (std::holds_alternative<Sudoku>(object.data)) {
                result.push_back({page.id, object.id, result.size() + 1});
            }
        }
    }
    return result;
}

InkPage draw_page(const Book& book, std::size_t page_index) {
    if (page_index >= book.pages.size()) {
        return {page_size(book.orientation), {}};
    }
    std::size_t current = 0;
    for (std::size_t prev = 0; prev < page_index; ++prev) {
        current += puzzle_count(book.pages[prev]);
    }
    return render_page(book, book.pages[page_index], current);
}

InkDocument draw_document(const Book& book, bool include_answers) {
    InkDocument result;
    if (!valid_book(book, false)) {
        return result;
    }
    result.pages.reserve(book.pages.size());
    std::size_t current = 0;
    for (const auto& page : book.pages) {
        result.pages.push_back(render_page(book, page, current));
    }
    if (include_answers) {
        add_answers(result, book);
    }
    return result;
}

} // namespace gridelium::book
