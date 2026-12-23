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
              const Text& text, bool center_vertically = false) {
    if (text.text.empty()) {
        return;
    }
    page.drawings.emplace_back(InkText{text.text, to_page(geometry, origin), width_mm, text.size_mm,
                                       text.gray, geometry.angle_deg, text.typeface, text.alignment, height_mm, center_vertically});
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

void draw_cages(InkPage& page, const Geometry& geometry, const Puzzle& puzzle, double step) {
    constexpr int dimension = 9;
    std::array<int, cell_count> owners;
    owners.fill(-1);
    for (std::size_t index = 0; index < puzzle.cages.size(); ++index) {
        for (const int cell : puzzle.cages[index].cells) {
            owners[cell] = static_cast<int>(index);
        }
    }

    const double inset = step * 0.13;
    std::vector<InkContour> dashes;
    for (int cell = 0; cell < cell_count; ++cell) {
        const int row = cell / dimension;
        const int column = cell % dimension;
        const auto same = [&](int x, int y) {
            return x >= 0 && x < dimension && y >= 0 && y < dimension
                && owners[y * dimension + x] == owners[cell];
        };
        const double x = column * step;
        const double y = row * step;
        const auto edge = [&](double start, double end, double fixed, bool vertical) {
            const int count = std::max(1, static_cast<int>(std::round((end - start) / (step * 0.21))));
            const double period = (end - start) / count;
            for (int index = 0; index < count; ++index) {
                const double a = start + period * (index + 0.15);
                const double b = start + period * (index + 0.85);
                dashes.push_back(vertical ? line({fixed, a}, {fixed, b}) : line({a, fixed}, {b, fixed}));
            }
        };
        for (const int direction : {-1, 1}) {
            if (!same(column, row + direction)) {
                const auto extension = [&](int dx) {
                    if (!same(column + dx, row)) {
                        return -inset;
                    }
                    return same(column + dx, row + direction) ? inset : 0.0;
                };
                edge(x - extension(-1), x + step + extension(1),
                     y + (direction < 0 ? inset : step - inset), false);
            }
            if (!same(column + direction, row)) {
                const auto extension = [&](int dy) {
                    if (!same(column, row + dy)) {
                        return -inset;
                    }
                    return same(column + direction, row + dy) ? inset : 0.0;
                };
                edge(y - extension(-1), y + step + extension(1),
                     x + (direction < 0 ? inset : step - inset), true);
            }
        }
    }
    add_path(page, geometry, std::move(dashes), std::nullopt, 0.26, std::min(0.20, step * 0.035));

    for (const auto& cage : puzzle.cages) {
        const int anchor = *std::ranges::min_element(cage.cells);
        const double x = (anchor % dimension + 0.19) * step;
        const double y = (anchor / dimension + 0.19) * step;
        add_text(page, geometry, {x, y}, step * 0.57, step * 0.23,
                 Text{std::to_string(cage.sum), step * 0.25, 0, Typeface::Sans, Alignment::Left});
    }
}

void draw_sudoku(InkPage& page, const Geometry& geometry, const SudokuStyle& style, const Puzzle& puzzle, const Grid& cells,
                 std::string caption, std::size_t number) {
    const auto format = puzzle.format;
    const bool killer = puzzle.type == PuzzleType::Killer;
    const auto side = geometry.width_mm;
    const int dimension = gridelium::side(format);
    const int rows = block_rows(format);
    const int columns = block_columns(format);
    const auto step = side / dimension;
    if (style.fill) {
        add_path(page, geometry, {rectangle(0, 0, side, side)}, style.fill_gray, std::nullopt, 0);
        if (style.alternate_gray != style.fill_gray) {
            std::vector<InkContour> blocks;
            for (int row = 0; row < dimension; row += rows) {
                for (int column = 0; column < dimension; column += columns) {
                    if ((row / rows + column / columns) % 2 != 0) {
                        blocks.push_back(rectangle(column * step, row * step, step * columns, step * rows));
                    }
                }
            }
            add_path(page, geometry, std::move(blocks), style.alternate_gray, std::nullopt, 0);
        }
    }
    if (puzzle.type == PuzzleType::Thermo) {
        std::vector<InkContour> joins;
        std::vector<InkContour> tubes;
        for (const auto& path : puzzle.thermometers) {
            InkContour tube;
            for (const int cell : path) {
                const Point center{(cell % dimension + 0.5) * step, (cell / dimension + 0.5) * step};
                tube.points.push_back(center);
                joins.push_back(ellipse(center, step * 0.094, step * 0.094, 18));
            }
            joins.push_back(ellipse(tube.points.front(), step * 0.26, step * 0.26));
            tubes.push_back(std::move(tube));
        }
        add_path(page, geometry, std::move(tubes), std::nullopt, 0.78, step * 0.188);
        // Контуры добавляются по одному, чтобы пересечения заливок не образовывали отверстия.
        for (auto& join : joins) {
            add_path(page, geometry, {std::move(join)}, 0.78, std::nullopt, 0);
        }
    }
    std::vector<InkContour> inner;
    std::vector<InkContour> divisions;
    for (int offset = 1; offset < dimension; ++offset) {
        const auto axis = offset * step;
        (offset % rows == 0 ? divisions : inner).push_back(line({0, axis}, {side, axis}));
        (offset % columns == 0 ? divisions : inner).push_back(line({axis, 0}, {axis, side}));
    }
    const double inner_width = killer ? std::min(style.line_mm, step * 0.045) : style.line_mm;
    const double block_width = killer ? std::clamp(style.block_mm, inner_width * 1.65, step * 0.11) : style.block_mm;
    const double border_width = killer ? std::clamp(style.border_mm, block_width, step * 0.16) : style.border_mm;
    const double gray = killer ? std::min(style.line_gray, 0.55) : style.line_gray;
    add_path(page, geometry, std::move(inner), std::nullopt, gray, inner_width);
    add_path(page, geometry, std::move(divisions), std::nullopt, gray, block_width);
    add_path(page, geometry, {rectangle(0, 0, side, side)}, std::nullopt, gray, border_width);
    if (killer) {
        draw_cages(page, geometry, puzzle, step);
    }

    for (std::size_t cell = 0; cell < cells.size(); ++cell) {
        if (cells[cell] > 0) {
            const auto x = static_cast<double>(cell % dimension) * step;
            const auto y = static_cast<double>(cell / dimension) * step;
            const double max_scale = killer ? 0.45 : cells[cell] < 10 ? 1.10 : 0.65;
            const double text_size = step * std::min(style.digit_scale, max_scale);
            const Point origin = killer ? Point{x + step * 0.14, y + step * 0.43} : Point{x, y};
            const auto width = killer ? step * 0.72 : step;
            const auto height = killer ? step * 0.42 : step;
            add_text(page, geometry, origin, width, height,
                     Text{std::to_string(cells[cell]), text_size, 0, style.typeface, Alignment::Center}, true);
        }
    }
    if (style.number) {
        const auto prefix = std::to_string(number);
        caption = caption.empty() ? prefix : prefix + "  " + caption;
    }
    add_text(page, geometry, {0, side + 1.2}, side, 4.3,
             Text{std::move(caption), 3.1, style.line_gray, Typeface::Sans, Alignment::Center});
}

// Короткие отрезки аппроксимируют авторские кривые Безье одинаково во всех выходных форматах.
InkContour curve(std::initializer_list<Point> controls, bool closed = false) {
    auto point = controls.begin();
    InkContour contour{{*point}, closed};
    while (controls.end() - point >= 4) {
        const auto a = point[0], b = point[1], c = point[2], d = point[3];
        for (int step = 1; step <= 10; ++step) {
            const double t = step / 10.0;
            const double u = 1 - t;
            contour.points.push_back({
                a.x*u*u*u + 3*b.x*u*u*t + 3*c.x*u*t*t + d.x*t*t*t,
                a.y*u*u*u + 3*b.y*u*u*t + 3*c.y*u*t*t + d.y*t*t*t
            });
        }
        point += 3;
    }
    return contour;
}

InkContour tilted(InkContour contour, Point center, double radians) {
    for (auto& point : contour.points) {
        const double x = point.x;
        const double y = point.y;
        point = {center.x + x * std::cos(radians) - y * std::sin(radians),
                 center.y + x * std::sin(radians) + y * std::cos(radians)};
    }
    return contour;
}

InkContour spark(Point center, double size) {
    return tilted(polygon({{0, -size}, {size/5, -size/5}, {size, 0}, {size/5, size/5},
                           {0, size}, {-size/5, size/5}, {-size, 0}, {-size/5, -size/5}}), center, 0);
}

InkContour arc(Point center, double radius, double start_degrees, double end_degrees) {
    InkContour result{{}, false};
    const auto segments = static_cast<int>(std::ceil((end_degrees - start_degrees) / 5));
    for (int index = 0; index <= segments; ++index) {
        const auto angle = (start_degrees + (end_degrees - start_degrees) * index / segments) * std::numbers::pi / 180;
        result.points.push_back({center.x + radius * std::cos(angle), center.y + radius * std::sin(angle)});
    }
    return result;
}

std::vector<InkContour> decorative_contours(Decor kind) {
    switch (kind) {
    case Decor::Frame: {
        // Гравированный угол повторяется зеркально на рамке.
        const auto stem = curve({{.05,.29},{.16,.27},{.25,.15},{.18,.11},
                                 {.12,.07},{.09,.16},{.14,.16},{.17,.16},{.17,.13},{.15,.13}});
        const auto leaf = curve({{.08,.22},{.08,.12},{.20,.05},{.30,.06},{.25,.11},{.17,.15},{.08,.22}}, true);
        std::vector<InkContour> result{
            polygon({{.34,.06},{.66,.06},{.94,.34},{.94,.66},{.66,.94},{.34,.94},{.06,.66},{.06,.34}}),
            rectangle(.12,.12,.76,.76)
        };
        for (int index = 0; index < 4; ++index) {
            const auto angle = index * std::numbers::pi / 2;
            for (auto detail : {stem, leaf}) {
                for (auto& point : detail.points) {
                    point.x -= .5;
                    point.y -= .5;
                }
                result.push_back(tilted(std::move(detail), {.5,.5}, angle));
            }
        }
        return result;
    }
    case Decor::Star: {
        std::vector<InkContour> result{ellipse({.5,.5},.38,.38,64), ellipse({.5,.5},.31,.31,56),
            spark({.5,.5},.43), spark({.5,.5},.29), ellipse({.5,.5},.07,.07)};
        for (int index = 0; index < 4; ++index) {
            result.push_back(tilted(line({.13,.13},{.265,.265}), {.5,.5}, index * std::numbers::pi / 2));
        }
        return result;
    }
    case Decor::Moon:
        return {curve({{.68,.09},{.42,.08},{.17,.15},{.12,.42},
                       {.06,.66},{.26,.9},{.49,.91},{.63,.92},{.77,.84},{.83,.76},
                       {.61,.85},{.42,.67},{.4,.49},{.37,.33},{.49,.15},{.68,.09}}, true),
                curve({{.22,.4},{.14,.62},{.34,.86},{.56,.84}}),
                ellipse({.29,.52},.053,.038), ellipse({.37,.67},.039,.025),
                ellipse({.32,.31},.025,.032), spark({.69,.42},.13), spark({.84,.25},.056),
                spark({.87,.58},.044)};
    case Decor::Planet:
        // Передний край кольца закрывает два участка контура планеты.
        return {arc({.51,.45},.31,3,125), arc({.51,.45},.31,138,351),
                curve({{.201,.47},{.08,.57},{.018,.68},{.12,.713},
                       {.30,.78},{.79,.53},{.93,.37},{1.00,.28},{.9,.256},{.773,.286}}),
                curve({{.204,.50},{.108,.592},{.065,.661},{.137,.669},
                       {.31,.697},{.71,.498},{.88,.35},{.924,.308},{.869,.300},{.791,.32}}),
                curve({{.229,.357},{.34,.36},{.55,.26},{.67,.187}}),
                curve({{.202,.443},{.35,.43},{.58,.317},{.725,.227}}),
                curve({{.431,.749},{.534,.753},{.701,.672},{.799,.561}}),
                spark({.18,.155},.056), spark({.83,.79},.085), spark({.59,.86},.042)};
    case Decor::Pumpkin:
        return {curve({{.49,.30},{.28,.16},{.07,.34},{.078,.54},
                       {.09,.77},{.25,.92},{.47,.838},{.678,.95},{.9,.75},{.922,.55},
                       {.95,.34},{.72,.16},{.49,.30}}, true),
                curve({{.36,.267},{.19,.33},{.21,.76},{.39,.855}}),
                curve({{.45,.285},{.343,.44},{.346,.74},{.46,.835}}),
                curve({{.57,.282},{.68,.46},{.64,.74},{.52,.847}}),
                curve({{.68,.263},{.83,.37},{.815,.739},{.642,.87}}),
                curve({{.44,.273},{.45,.158},{.47,.095},{.55,.08},
                       {.579,.1},{.59,.123},{.566,.152},{.515,.178},{.512,.227},{.52,.279}}),
                curve({{.50,.172},{.40,.154},{.347,.206},{.266,.155},
                       {.215,.104},{.334,.087},{.339,.127}})};
    case Decor::Ghost:
        return {curve({{.13,.82},{.23,.66},{.182,.4},{.24,.247},
                       {.315,.04},{.629,.04},{.729,.213},{.817,.333},{.757,.549},{.86,.643},
                       {.903,.694},{.936,.722},{.938,.788},{.855,.832},{.814,.757},{.758,.774},
                       {.70,.79},{.696,.9},{.593,.876},{.527,.859},{.522,.781},{.467,.795},
                       {.412,.809},{.393,.905},{.315,.879},{.263,.861},{.219,.782},{.13,.82}}, true),
                curve({{.308,.278},{.257,.441},{.311,.593},{.208,.766}}),
                curve({{.728,.495},{.727,.623},{.766,.704},{.82,.744}}),
                tilted(ellipse({0,0},.026,.053),{.44,.402},-.15),
                tilted(ellipse({0,0},.025,.058),{.61,.395},-.25),
                ellipse({.557,.568},.029,.044), spark({.86,.302},.083), spark({.14,.175},.045)};
    case Decor::Palm: {
        std::vector<InkContour> result{curve({{.48,.93},{.53,.70},{.543,.5},{.462,.40},
            {.583,.48},{.626,.67},{.575,.934}}, true), line({.34,.93},{.72,.93})};
        for (const double angle : {-1.15, -.58, 0.0, .58, 1.15}) {
            auto frond = curve({{0,0},{-.060,-.085},{-.096,-.29},{-.023,-.385},
                {.058,-.311},{.065,-.132},{0,0}}, true);
            result.push_back(tilted(std::move(frond), {.48,.42}, angle));
            result.push_back(tilted(curve({{0,0},{.019,-.14},{-.012,-.30},{-.023,-.385}}), {.48,.42}, angle));
            for (const double y : {-.30,-.24,-.18}) {
                result.push_back(tilted(open({{-.039,y-.017},{-.006,y+.014},{.022,y-.011}}), {.48,.42}, angle));
            }
        }
        for (const double y : {.55,.63,.71,.79,.87}) {
            result.push_back(line({.541 - (y-.7)*(y-.7),y},{.586,y+.022}));
        }
        return result;
    }
    case Decor::Circuit: {
        std::vector<InkContour> result{
            polygon({{.32,.28},{.65,.28},{.72,.35},{.72,.65},{.65,.72},{.35,.72},{.28,.65},{.28,.35}}),
            rectangle(.37,.37,.26,.26), rectangle(.42,.42,.16,.16)
        };
        for (int index = 0; index < 4; ++index) {
            const auto angle = index * std::numbers::pi / 2;
            for (const auto& track : {open({{-.14,-.22},{-.14,-.31},{-.29,-.31},{-.36,-.38}}),
                                       open({{-.044,-.22},{-.044,-.35},{-.09,-.40}}),
                                       open({{.058,-.22},{.058,-.32},{.15,-.32},{.21,-.39}}),
                                       open({{.14,-.22},{.14,-.26},{.30,-.26},{.35,-.31}})}) {
                result.push_back(tilted(track,{.5,.5},angle));
                result.push_back(tilted(ellipse(track.points.back(),.019,.019,16),{.5,.5},angle));
            }
        }
        return result;
    }
    }
    return {};
}

void draw_decoration(InkPage& page, const Geometry& geometry, const Decoration& decoration) {
    add_path(page, geometry, decorative_contours(decoration.kind), std::nullopt, decoration.gray,
             decoration.stroke_mm, true);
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
            draw_sudoku(page, geometry, sudoku->style, sudoku->puzzle, sudoku->puzzle.givens,
                        sudoku->caption, ++current);
        } else if (const auto* text = std::get_if<Text>(&object.data)) {
            add_text(page, geometry, {0, 0}, geometry.width_mm, geometry.height_mm, *text);
        } else if (const auto* picture = std::get_if<Picture>(&object.data)) {
            if (auto image = find_image(book, picture->resource_id)) {
                page.drawings.emplace_back(InkImage{std::move(image), corners(geometry), picture->opacity});
            }
        } else if (const auto* ornament = std::get_if<Decoration>(&object.data)) {
            draw_decoration(page, geometry, *ornament);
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
        const auto& puzzle = puzzles.front()->puzzle;
        draw_sudoku(answer, {(size.width_mm - 90) / 2, 57, 90, 90, 0}, style, puzzle, puzzle.solution, {}, 1);
        document.pages.push_back(std::move(answer));
        return;
    }

    const auto margin = std::max(book.margin_mm, 8.0);
    constexpr double gutter = 5;
    const auto largest = std::ranges::max_element(puzzles, {}, [](const Sudoku* sudoku) {
        return side(sudoku->puzzle.format);
    });
    if (largest == puzzles.end()) {
        return;
    }
    const double readable_side_mm = std::max(42.0, side((*largest)->puzzle.format) * limits::small_cell_mm);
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
            const auto& puzzle = puzzles[item]->puzzle;
            draw_sudoku(answer, {x, y, side, side, 0}, style, puzzle, puzzle.solution, {}, item + 1);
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

InkPage draw_decoration_sample(Decor kind) {
    InkPage page{decoration_sample_size, {}};
    draw_decoration(page, {3, 3, 42, 42, 0}, {kind, 0.18, 0.62});
    return page;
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
