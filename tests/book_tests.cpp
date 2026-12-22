#include <doctest/doctest.h>

#include "core/book.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <utility>

namespace {

using namespace gridelium;
using namespace gridelium::book;

std::map<Id, Puzzle> puzzles(const Book& book) {
    std::map<Id, Puzzle> result;
    for (const auto& page : book.pages) {
        for (const auto& object : page.objects) {
            if (const auto* sudoku = std::get_if<Sudoku>(&object.data)) {
                result.emplace(object.id, sudoku->puzzle);
            }
        }
    }
    return result;
}

const InkText& number_at(const InkPage& page, std::size_t index) {
    const auto* text = std::get_if<InkText>(&page.drawings.at(index));
    REQUIRE(text);
    return *text;
}

TEST_CASE("R4 A4 orientation, page order and duplication preserve layouts with new IDs") {
    auto document = make_book("Книжка");
    const auto page = document.pages.front().id;
    const auto dimensions = page_size(document.orientation);
    CHECK(dimensions.width_mm == 210);
    CHECK(dimensions.height_mm == 297);
    CHECK_FALSE(erase_page(document, page));

    document.pages.front().background = Background::Dots;
    const auto item = add_object(document, page, {2, 3, 80, 20, 0}, Text{"Судоку\nGridelium"});
    REQUIRE(item);
    const auto second = add_page(document);
    REQUIRE(second);
    const auto copy = duplicate_page(document, page);
    REQUIRE(copy);
    REQUIRE(document.pages.size() == 3);
    CHECK(document.pages[0].id == page);
    CHECK(document.pages[1].id == *copy);
    CHECK(document.pages[2].id == *second);
    CHECK(document.pages[1].background == Background::Dots);
    REQUIRE(document.pages[1].objects.size() == 1);
    CHECK(document.pages[1].objects.front().id != *item);
    CHECK(document.pages[1].objects.front().geometry == document.pages[0].objects.front().geometry);
    CHECK(document.pages[1].objects.front().data == document.pages[0].objects.front().data);
    CHECK(move_page(document, *second, -1));
    CHECK(document.pages[1].id == *second);
    CHECK_FALSE(move_page(document, page, -1));
    CHECK(move_page(document, page, 1));
    CHECK(document.pages.front().id == *second);
    CHECK(clear_page(document, *copy));
    CHECK(document.pages.back().background == Background::White);
    CHECK(document.pages.back().objects.empty());
    CHECK(erase_page(document, *copy));
    document.orientation = Orientation::Landscape;
    const auto rendered = draw_document(document, false);
    REQUIRE(rendered.pages.size() == 2);
    CHECK(rendered.pages[0].size.width_mm == 297);
    CHECK(rendered.pages[0].size.height_mm == 210);
    CHECK(valid_book(document));
}

TEST_CASE("R4 rotation, hit testing and layer changes use one physical transform") {
    auto document = make_book();
    const auto page = document.pages.front().id;
    const Geometry angled{25, 33, 60, 28, 47};
    const auto side = to_page(angled, {51, 15});
    auto local = to_local(angled, side);
    CHECK(local.x == doctest::Approx(51));
    CHECK(local.y == doctest::Approx(15));
    REQUIRE(contains(angled, side));
    CHECK_FALSE(contains(angled, to_page(angled, {61, 15})));
    const auto base = add_object(document, page, angled, Decoration{Decor::Frame});
    const auto front = add_object(document, page, angled, Text{"Верхний слой"});
    REQUIRE(base);
    REQUIRE(front);
    CHECK(hit_test(document.pages.front(), side) == front);
    CHECK(reorder_object(document, page, *front, Layer::Back));
    CHECK(hit_test(document.pages.front(), side) == base);
    CHECK(reorder_object(document, page, *front, Layer::Raise));
    CHECK(hit_test(document.pages.front(), side) == front);
    CHECK_FALSE(reorder_object(document, page, *front, Layer::Front));
    const auto enlarged = Geometry{-65, 37, 80, 41, -81};
    CHECK(set_geometry(document, page, *front, enlarged));
    CHECK(hit_test(document.pages.front(), side) == base);
    CHECK(enters_margin(enlarged, page_size(document.orientation), document.margin_mm));
    CHECK_FALSE(draw_document(document, false).pages.empty());
}

TEST_CASE("R4 image ownership, opacity and object bounds survive history transactions") {
    BookHistory history(make_book("Сборник"));
    auto document = history.current();
    const auto page = document.pages.front().id;
    const auto image = add_image(document, ImageResource{0, 2, 1, {14, 255, 235, 70}});
    REQUIRE(image);
    const auto item = add_object(document, page, {15, 20, 40, 20, 16}, Picture{*image, 0.5});
    REQUIRE(item);
    REQUIRE(history.commit(std::move(document)));

    auto moved = history.current();
    REQUIRE(set_geometry(moved, page, *item, {21, 35, 40, 33, 45}));
    CHECK(moved.pages.front().objects.front().geometry.width_mm == 66);
    REQUIRE(history.commit(std::move(moved)));
    const auto art = draw_page(history.current(), 0);
    REQUIRE(art.drawings.size() == 1);
    const auto& drawing = std::get<InkImage>(art.drawings.front());
    CHECK(drawing.opacity == 0.5);
    CHECK(drawing.corners == corners(history.current().pages.front().objects.front().geometry));
    CHECK(drawing.resource->gray_alpha == std::vector<std::uint8_t>{14, 255, 235, 70});

    auto deleted = history.current();
    REQUIRE(erase_object(deleted, page, *item));
    CHECK(deleted.images.empty());
    REQUIRE(history.commit(std::move(deleted)));
    history.set_identity("012345678901234567890123456789ab", "Печатный сборник");
    CHECK(history.undo());
    CHECK(history.current().pages.front().objects.front().id == *item);
    CHECK(history.current().id == "012345678901234567890123456789ab");
    CHECK(history.current().name == "Печатный сборник");
    CHECK(history.current().images.front() == drawing.resource);
    CHECK(history.redo());
    CHECK(history.current().images.empty());
    CHECK(history.undo());
    CHECK(history.undo());
    auto branch = history.current();
    const auto copy = duplicate_object(branch, page, *item);
    REQUIRE(copy);
    CHECK(*copy > *item);
    REQUIRE(history.commit(std::move(branch)));
    CHECK_FALSE(history.can_redo());
    CHECK(valid_book(history.current()));
}

TEST_CASE("R4 quick templates generate unique feasible colored layouts in both orientations") {
    for (const Orientation orientation : {Orientation::Portrait, Orientation::Landscape}) {
        for (const int placements : {1, 2, 4, 6}) {
            INFO("orientation=" << static_cast<int>(orientation) << ", placements=" << placements);
            auto document = make_quick({2, placements, std::nullopt, Style::Blueprint, orientation, 721});
            REQUIRE(document);
            REQUIRE(document->pages.size() == 2);
            const auto size = page_size(orientation);
            std::set<std::string> seen;
            for (const auto& page : document->pages) {
                REQUIRE(page.objects.size() == static_cast<std::size_t>(placements));
                for (const auto& object : page.objects) {
                    const auto& board = std::get<Sudoku>(object.data);
                    CHECK(board.style == style_for(Style::Blueprint));
                    CHECK(object.geometry.width_mm == object.geometry.height_mm);
                    CHECK_FALSE(enters_margin(object.geometry, size, document->margin_mm));
                    CHECK(seen.emplace(board.puzzle.givens.begin(), board.puzzle.givens.end()).second);
                    CHECK(board.puzzle.difficulty == classify(board.puzzle.givens));
                    CHECK(count_solutions(board.puzzle.givens) == 1);
                }
            }
            CHECK_FALSE(document->include_answers);
        }
    }
    const auto one = make_quick({1, 1, Difficulty::Easy, Style::Magazine, Orientation::Portrait, 91823});
    REQUIRE(one);
    CHECK(one->pages.front().objects.front().geometry == Geometry{24, 57, 162, 162, 0});
    CHECK(std::get<Sudoku>(one->pages.front().objects.front().data).puzzle.seed == 91823);
    CHECK_FALSE(make_quick({1, 3, Difficulty::Easy, Style::Magazine, Orientation::Portrait, 1}));
}

TEST_CASE("R4 regeneration changes only tasks in the selected scope and can abort atomically") {
    auto source = make_quick({2, 2, std::nullopt, Style::Soft, Orientation::Landscape, 98});
    REQUIRE(source);
    source->pages[0].background = Background::Border;
    const auto page_id = source->pages[0].id;
    const auto object_id = source->pages[0].objects.front().id;
    REQUIRE(set_geometry(*source, page_id, object_id, {12, 30, 105, 88, 73}));
    auto& styled = std::get<Sudoku>(source->pages[0].objects.front().data);
    styled.caption = "Первый";
    styled.style.line_gray = 0.4;
    REQUIRE(add_object(*source, page_id, {13, 17, 80, 12, 10}, Text{"Название"}));
    REQUIRE(add_object(*source, page_id, {-10, 60, 42, 42, -20}, Decoration{Decor::Palm}));
    const auto before = puzzles(*source);
    auto selected = regenerate(*source, {page_id, object_id}, 91);
    REQUIRE(selected);
    auto only_page = regenerate(*source, {page_id, {}}, 92);
    REQUIRE(only_page);
    auto all = regenerate(*source, {}, 93);
    REQUIRE(all);
    for (auto result : {&*selected, &*only_page, &*all}) {
        const auto after = puzzles(*result);
        REQUIRE(after.size() == before.size());
        std::set<std::string> unique;
        for (const auto& [id, puzzle] : after) {
            const bool requested = id == object_id || result == &*all
                || (result == &*only_page && id == source->pages[0].objects[1].id);
            CHECK((puzzle == before.at(id)) == !requested);
            if (requested) {
                CHECK(puzzle.givens != before.at(id).givens);
            }
            CHECK(unique.emplace(puzzle.givens.begin(), puzzle.givens.end()).second);
            CHECK(puzzle.difficulty == before.at(id).difficulty);
        }
        // Проекции задач сравниваются отдельно от общей редактируемой вёрстки.
        for (auto& page : result->pages) {
            for (auto& object : page.objects) {
                if (auto* sudoku = std::get_if<Sudoku>(&object.data)) {
                    sudoku->puzzle = before.at(object.id);
                }
            }
        }
        CHECK(*source == *result);
    }

    const auto untouched = *source;
    std::stop_source cancel;
    std::vector<std::size_t> callbacks;
    const auto aborted = regenerate(*source, {}, 99, cancel.get_token(), [&](std::size_t done, std::size_t total) {
        CHECK(total == before.size());
        callbacks.push_back(done);
        if (done == 1) {
            cancel.request_stop();
        }
    });
    CHECK_FALSE(aborted);
    CHECK(callbacks == std::vector<std::size_t>{0, 1});
    CHECK(*source == untouched);
    CHECK_FALSE(regenerate(*source, {{}, object_id}, 99));

    const auto& original = before.at(object_id);
    const auto generated = generate_unique(*source, original.difficulty, original.seed);
    REQUIRE(generated);
    CHECK(generated->givens != original.givens);
}

TEST_CASE("R4 answer pages use solved grids and object order independent of window or renderer") {
    auto document = make_quick({3, 6, Difficulty::Easy, Style::Minimal, Orientation::Portrait, 192});
    REQUIRE(document);
    const auto swapped = document->pages.back().id;
    REQUIRE(move_page(*document, swapped, -1));
    const auto source = puzzles(*document);
    const auto numbers = number_puzzles(*document);
    REQUIRE(numbers.size() == source.size());
    CHECK(draw_document(*document, false).pages.size() == 3);
    auto with_answers = draw_document(*document, true);
    REQUIRE(with_answers.pages.size() == 5);
    CHECK(numbers[6].page == swapped);
    constexpr std::size_t paths_per_answer = 3;
    constexpr std::size_t commands_per_answer = 81 + paths_per_answer + 1;
    for (std::size_t index = 0; index < numbers.size(); ++index) {
        const auto& entry = numbers[index];
        CHECK(entry.number == index + 1);
        const auto& output = with_answers.pages[3 + index / 12];
        const auto start = (index % 12) * commands_per_answer + paths_per_answer;
        CHECK(number_at(output, start + 81).text == std::to_string(entry.number));
        const auto& solution = source.at(entry.object).solution;
        for (std::size_t cell = 0; cell < solution.size(); ++cell) {
            CHECK(number_at(output, start + cell).text == std::to_string(solution[cell]));
        }
    }
    auto generated = regenerate(*document, {}, 182);
    REQUIRE(generated);
    CHECK(number_puzzles(*generated) == numbers);
    const auto new_solutions = puzzles(*generated);
    with_answers = draw_document(*generated, true);
    REQUIRE(with_answers.pages.size() == 5);
    const auto& first = new_solutions.at(numbers.front().object).solution;
    for (std::size_t cell = 0; cell < first.size(); ++cell) {
        CHECK(number_at(with_answers.pages[3], paths_per_answer + cell).text == std::to_string(first[cell]));
    }
    // При широких полях добавляются листы, а клетки ответов остаются читаемыми.
    generated->margin_mm = 50;
    CHECK(draw_document(*generated, true).pages.size() > with_answers.pages.size());
}

TEST_CASE("R4 bounds reject invalid data and cap editable resources") {
    auto document = make_book();
    const auto page_id = document.pages.front().id;
    CHECK_FALSE(add_object(document, page_id, {0, 0, -50, 20, 0}, Text{"Текст"}));
    CHECK_FALSE(add_object(document, page_id, {0, 0, 60, 60, 0}, Text{"\xc0\xaf"}));
    CHECK_FALSE(add_image(document, ImageResource{0, 4096, 4096, {}}));
    CHECK_FALSE(add_image(document, ImageResource{0, 2, 2, {1, 2}}));
    const auto text = add_object(document, page_id, {1, 4, 40, 21, 0}, Text{"Текст\nUnicode ½"});
    REQUIRE(text);
    CHECK_FALSE(set_geometry(document, page_id, *text, {0, 0, 21, std::numeric_limits<double>::quiet_NaN(), 0}));
    CHECK_FALSE(set_geometry(document, page_id, *text, {0, 0, 21, 21, std::numeric_limits<double>::infinity()}));

    const auto duplicate = duplicate_object(document, page_id, *text);
    REQUIRE(duplicate);
    {
        auto damaged = document;
        damaged.pages.front().objects.back().id = *text;
        CHECK_FALSE(valid_book(damaged));
        damaged = document;
        damaged.pages.front().id = 0;
        CHECK_FALSE(valid_book(damaged));
        damaged = document;
        damaged.id = "../profile";
        CHECK_FALSE(valid_book(damaged));
    }
    for (std::size_t i = 0; i < limits::decorations_per_page; ++i) {
        REQUIRE(add_object(document, page_id, {}, Decoration{Decor::Star}));
    }
    CHECK_FALSE(add_object(document, page_id, {}, Decoration{Decor::Moon}));
    for (std::size_t index = 1; index < limits::pages; ++index) {
        REQUIRE(add_page(document));
    }
    CHECK_FALSE(add_page(document));
    CHECK_FALSE(duplicate_page(document, page_id));
    CHECK(valid_book(document));

    auto puzzles_only = make_quick({1, 1, Difficulty::Easy, Style::Magazine, Orientation::Portrait, 2});
    REQUIRE(puzzles_only);
    const auto puzzle_page = puzzles_only->pages.front().id;
    const auto puzzle_object = puzzles_only->pages.front().objects.front();
    for (std::size_t i = 1; i < limits::puzzles_per_page; ++i) {
        REQUIRE(duplicate_object(*puzzles_only, puzzle_page, puzzle_object.id));
    }
    CHECK_FALSE(duplicate_object(*puzzles_only, puzzle_page, puzzle_object.id));
    CHECK(set_geometry(*puzzles_only, puzzle_page, puzzle_object.id, {-3, 2, 24, 30, 30}));
    CHECK(small_puzzle(puzzles_only->pages.front().objects.front()));
    CHECK(puzzles_only->pages.front().objects.front().geometry.height_mm == 24);
    CHECK(valid_book(*puzzles_only));

    // Сами ресурсы объявлены чёрно-белыми байтами, поэтому границы доступны без декодера.
    auto assets = make_book();
    constexpr std::uint32_t image_width = 2048;
    constexpr std::uint32_t image_height = 2048;
    constexpr std::size_t bytes = static_cast<std::size_t>(image_width) * image_height * 2;
    const auto large = [] { return ImageResource{0, image_width, image_height, std::vector<std::uint8_t>(bytes)}; };
    for (std::size_t index = 0; index < limits::resource_bytes / bytes; ++index) {
        REQUIRE(add_image(assets, large()));
    }
    CHECK_FALSE(add_image(assets, large()));
}

TEST_CASE("R5 quick layout preserves puzzle sequence through restyling, reflow and growth") {
    QuickOptions options{1, 2, Difficulty::Easy, Style::Magazine, Orientation::Portrait, 33221, Format::Large};
    const auto first = make_quick(options);
    REQUIRE(first);
    const auto task = [](const Book& book, std::size_t page, std::size_t slot) -> const Puzzle& {
        return std::get<Sudoku>(book.pages.at(page).objects.at(slot).data).puzzle;
    };
    options.style = Style::Blueprint;
    options.orientation = Orientation::Landscape;
    options.pages = 2;
    options.per_page = 1;
    const auto reflowed = update_quick(options, *first, true);
    REQUIRE(reflowed);
    CHECK(task(*reflowed, 0, 0) == task(*first, 0, 0));
    CHECK(task(*reflowed, 1, 0) == task(*first, 0, 1));
    CHECK(reflowed->orientation == Orientation::Landscape);
    CHECK(std::get<Sudoku>(reflowed->pages[0].objects[0].data).style == style_for(Style::Blueprint));
    options.pages = 3;
    const auto extended = update_quick(options, *reflowed, true);
    REQUIRE(extended);
    CHECK(task(*extended, 1, 0) == task(*first, 0, 1));
    CHECK(task(*extended, 2, 0) != task(*extended, 1, 0));
    const auto replaced = update_quick(options, *extended, false);
    REQUIRE(replaced);
    CHECK(task(*replaced, 0, 0) != task(*extended, 0, 0));
    options.format = Format::ExtraLarge;
    options.per_page = 6;
    CHECK(quick_cell_mm(options) < recommended_cell_mm(options.format));
}

TEST_CASE("R5 print ink uses rectangular blocks and decimal solutions") {
    for (const auto format : {Format::Large, Format::ExtraLarge}) {
        CAPTURE(side(format));
        const auto book = make_quick({2, 1, Difficulty::Easy, Style::Minimal, Orientation::Portrait, 88123, format});
        REQUIRE(book);
        const auto& puzzle = std::get<Sudoku>(book->pages[0].objects[0].data).puzzle;
        const auto output = draw_document(*book, true);
        REQUIRE(output.pages.size() == 3);
        const auto& grid = std::get<InkPath>(output.pages[2].drawings[1]);
        const auto rows = side(format) / block_rows(format) - 1;
        const auto columns = side(format) / block_columns(format) - 1;
        REQUIRE(grid.contours.size() == static_cast<std::size_t>(rows + columns));
        CHECK(std::ranges::count_if(grid.contours, [](const auto& contour) {
            return contour.points[0].y == contour.points[1].y;
        }) == rows);
        for (std::size_t cell = 0; cell < puzzle.solution.size(); ++cell) {
            CHECK(number_at(output.pages[2], 3 + cell).text == std::to_string(puzzle.solution[cell]));
        }
        CHECK(number_at(output.pages[2], 3 + puzzle.solution.size()).text == "1");
    }
}

} // namespace
