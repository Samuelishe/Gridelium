#include "book.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <numbers>
#include <ranges>
#include <set>
#include <unordered_set>
#include <utility>

namespace gridelium::book {
namespace {

struct GridOrder {
    bool operator()(const Grid& left, const Grid& right) const {
        if (left.size() != right.size()) {
            return left.size() < right.size();
        }
        const auto diff = std::ranges::mismatch(left, right);
        return diff.in1 != left.end() && *diff.in1 < *diff.in2;
    }
};

using PuzzleKeys = std::set<Grid, GridOrder>;

Grid puzzle_key(const Puzzle& puzzle) {
    auto key = puzzle.givens;
    if (puzzle.type == PuzzleType::Thermo) {
        key.push_back(255);
        key.push_back(static_cast<std::uint8_t>(side(puzzle.format)));
        for (const auto& path : puzzle.thermometers) {
            key.push_back(static_cast<std::uint8_t>(path.size()));
            for (const int cell : path) {
                key.push_back(static_cast<std::uint8_t>(cell));
            }
        }
    }
    if (puzzle.type == PuzzleType::Killer) {
        // Номер первой клетки и сумма кодируют область независимо от порядка клеток.
        key.resize(3 * cell_count);
        for (const auto& cage : puzzle.cages) {
            if (cage.cells.empty()) {
                continue;
            }
            const int anchor = *std::ranges::min_element(cage.cells);
            for (const int cell : cage.cells) {
                if (cell >= 0 && cell < cell_count) {
                    key[cell_count + cell] = static_cast<std::uint8_t>(anchor);
                    key[2 * cell_count + cell] = static_cast<std::uint8_t>(cage.sum);
                }
            }
        }
    }
    return key;
}
constexpr double tolerance = 1e-8;

template<class Enum>
bool is_value(Enum value, Enum last) {
    return value >= Enum{} && value <= last;
}

bool in_range(double value, double minimum, double maximum) {
    return std::isfinite(value) && value >= minimum && value <= maximum;
}

bool gray(double value) {
    return in_range(value, 0, 1);
}

bool valid_utf8(std::string_view text, bool multiline) {
    for (std::size_t i = 0; i < text.size();) {
        const auto head = static_cast<unsigned char>(text[i++]);
        if (head < 0x80) {
            if ((head < 32 && !(multiline && (head == '\n' || head == '\r' || head == '\t'))) || head == 0x7f) {
                return false;
            }
            continue;
        }
        const auto trail = head < 0xe0 ? 1u : head < 0xf0 ? 2u : 3u;
        if (head < 0xc2 || head > 0xf4 || i + trail > text.size()) {
            return false;
        }
        auto value = static_cast<unsigned>(head & (0x7f >> (trail + 1)));
        for (unsigned j = 0; j < trail; ++j) {
            const auto byte = static_cast<unsigned char>(text[i++]);
            if ((byte & 0xc0) != 0x80) {
                return false;
            }
            value = (value << 6) | (byte & 0x3f);
        }
        constexpr std::array<unsigned, 4> minimum{0, 0x80, 0x800, 0x10000};
        if (value < minimum[trail] || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)) {
            return false;
        }
    }
    return true;
}

bool valid_book_id(std::string_view id) {
    return id.empty() || (id.size() == 32 && std::ranges::all_of(id, [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    }));
}

bool valid_geometry(const Geometry& geometry) {
    constexpr auto limit = limits::max_coordinate_mm;
    return in_range(geometry.x_mm, -limit, limit) && in_range(geometry.y_mm, -limit, limit)
        && in_range(geometry.width_mm, limits::min_extent_mm, limits::max_extent_mm)
        && in_range(geometry.height_mm, limits::min_extent_mm, limits::max_extent_mm)
        && in_range(geometry.angle_deg, -180, 180);
}

bool valid_sudoku(const Sudoku& sudoku, bool verify_uniqueness) {
    const auto& puzzle = sudoku.puzzle;
    const auto& style = sudoku.style;
    if (sudoku.generation != puzzle.generation
        || !valid_puzzle(puzzle, verify_uniqueness)
        || !in_range(style.border_mm, 0.03, 5) || !in_range(style.block_mm, 0.03, 5)
        || !in_range(style.line_mm, 0.03, 5) || !gray(style.line_gray) || !gray(style.fill_gray)
        || !gray(style.alternate_gray) || !in_range(style.digit_scale, 0.15, 1.10)
        || !is_value(style.typeface, Typeface::Mono) || sudoku.caption.size() > limits::text_bytes
        || !valid_utf8(sudoku.caption, false)) {
        return false;
    }
    return true;
}

bool ratio_matches(const Geometry& geometry, double ratio) {
    return std::abs(geometry.width_mm - geometry.height_mm * ratio) <= tolerance * geometry.width_mm;
}

bool valid_object(const Book& book, const Object& object, bool verify_uniqueness) {
    if (!valid_geometry(object.geometry)) {
        return false;
    }
    const auto& data = object.data;
    if (const auto* sudoku = std::get_if<Sudoku>(&data)) {
        return ratio_matches(object.geometry, 1) && valid_sudoku(*sudoku, verify_uniqueness);
    }
    if (const auto* text = std::get_if<Text>(&data)) {
        return text->text.size() <= limits::text_bytes && valid_utf8(text->text, true)
            && in_range(text->size_mm, 1, 60) && gray(text->gray)
            && is_value(text->typeface, Typeface::Mono) && is_value(text->alignment, Alignment::Right);
    }
    if (const auto* picture = std::get_if<Picture>(&data)) {
        const auto resource = find_image(book, picture->resource_id);
        return resource && gray(picture->opacity) && ratio_matches(object.geometry,
            static_cast<double>(resource->width) / resource->height);
    }
    const auto& decoration = std::get<Decoration>(data);
    return is_value(decoration.kind, Decor::Circuit) && gray(decoration.gray)
        && in_range(decoration.stroke_mm, 0.03, 5);
}

auto find_page(Book& book, Id page) {
    return std::ranges::find(book.pages, page, &Page::id);
}

auto find_object(Page& page, Id object) {
    return std::ranges::find(page.objects, object, &Object::id);
}

bool can_allocate(const Book& book, std::size_t count = 1) {
    return book.next_id != 0 && count <= std::numeric_limits<Id>::max() - book.next_id;
}

std::size_t group(const ObjectData& object) {
    return object.index() > 2 ? 2 : object.index();
}

bool fits(const Page& page, const ObjectData& next) {
    constexpr std::array max_objects{limits::puzzles_per_page, limits::texts_per_page, limits::decorations_per_page};
    const auto family = group(next);
    return std::ranges::count_if(page.objects, [family](const auto& object) {
        return group(object.data) == family;
    }) < static_cast<std::ptrdiff_t>(max_objects[family]);
}

void preserve_ratio(const Book& book, const ObjectData& data, Geometry& geometry, bool use_height) {
    double ratio = 1;
    if (const auto* picture = std::get_if<Picture>(&data)) {
        const auto image = find_image(book, picture->resource_id);
        if (!image) {
            return;
        }
        ratio = static_cast<double>(image->width) / image->height;
    } else if (!std::holds_alternative<Sudoku>(data)) {
        return;
    }
    if (use_height) {
        geometry.width_mm = geometry.height_mm * ratio;
    } else {
        geometry.height_mm = geometry.width_mm / ratio;
    }
}

Geometry normalized(const Book& book, const ObjectData& data, Geometry geometry, bool use_height = false) {
    geometry.angle_deg = std::isfinite(geometry.angle_deg) ? std::remainder(geometry.angle_deg, 360.0) : geometry.angle_deg;
    preserve_ratio(book, data, geometry, use_height);
    return geometry;
}

PuzzleKeys present_puzzles(const Book& book) {
    PuzzleKeys present;
    for (const auto& page : book.pages) {
        for (const auto& object : page.objects) {
            if (const auto* sudoku = std::get_if<Sudoku>(&object.data)) {
                present.insert(puzzle_key(sudoku->puzzle));
            }
        }
    }
    return present;
}

std::optional<Puzzle> next_puzzle(PuzzleKeys& present, PuzzleType type, Format format, Difficulty difficulty,
                                  std::uint64_t& seed, std::stop_token stop) {
    constexpr int attempts = 32;
    for (int trial = 0; trial < attempts && !stop.stop_requested(); ++trial) {
        auto puzzle = generate(type, format, difficulty, seed++, stop);
        if (puzzle && !stop.stop_requested() && present.insert(puzzle_key(*puzzle)).second) {
            return puzzle;
        }
    }
    return {};
}

Geometry template_geometry(Orientation orientation, int per_page, int index) {
    if (per_page == 1) {
        return orientation == Orientation::Portrait ? Geometry{24, 57, 162, 162, 0}
            : Geometry{67.5, 21, 162, 162, 0};
    }
    const auto landscape = orientation == Orientation::Landscape;
    const int columns = per_page == 2 ? (landscape ? 2 : 1) : per_page == 6 && landscape ? 3 : 2;
    const int rows = per_page / columns;
    const auto size = page_size(orientation);
    constexpr double margin = 10;
    constexpr double gutter = 8;
    const auto column_width = (size.width_mm - 2 * margin - (columns - 1) * gutter) / columns;
    const auto row_height = (size.height_mm - 2 * margin - (rows - 1) * gutter) / rows;
    const auto side = std::min(column_width, row_height - 6);
    return {margin + (index % columns) * (column_width + gutter) + (column_width - side) / 2,
            margin + (index / columns) * (row_height + gutter) + (row_height - side - 6) / 2,
            side, side, 0};
}

bool same_images(const Book& left, const Book& right) {
    return std::ranges::equal(left.images, right.images, [](const auto& lhs, const auto& rhs) {
        return lhs == rhs || (lhs && rhs && *lhs == *rhs);
    });
}

std::size_t history_resources(const Book& current, const std::vector<Book>& undo, const std::vector<Book>& redo) {
    std::unordered_set<const ImageResource*> seen;
    std::size_t total = 0;
    const auto append = [&](const Book& book) {
        for (const auto& image : book.images) {
            if (seen.insert(image.get()).second) {
                total += image->gray_alpha.size();
            }
        }
    };
    append(current);
    std::ranges::for_each(undo, append);
    std::ranges::for_each(redo, append);
    return total;
}

} // namespace

bool Book::operator==(const Book& other) const {
    return id == other.id && name == other.name && orientation == other.orientation
        && margin_mm == other.margin_mm && include_answers == other.include_answers
        && next_id == other.next_id && pages == other.pages && same_images(*this, other);
}

Book make_book(std::string name) {
    Book book;
    book.name = std::move(name);
    book.pages.push_back(Page{book.next_id++, Background::White, 0.25, {}});
    return book;
}

PageSize page_size(Orientation orientation) {
    return orientation == Orientation::Landscape ? PageSize{297, 210} : PageSize{210, 297};
}

SudokuStyle style_for(Style style) {
    switch (style) {
    case Style::Magazine: return {};
    case Style::Minimal: return {0.43, 0.31, 0.11, 0.19, 1, 1, 0.59, Typeface::Sans, false, true};
    case Style::Blueprint: return {0.76, 0.52, 0.18, 0.17, 1, 0.94, 0.62, Typeface::Mono, true, true};
    case Style::Soft: return {0.54, 0.33, 0.13, 0.31, 1, 0.91, 0.70, Typeface::Sans, true, true};
    }
    return {};
}

bool valid_name(std::string_view name) {
    return !name.empty() && name.size() <= limits::name_bytes && valid_utf8(name, false)
        && std::ranges::any_of(name, [](char character) { return character != ' '; });
}

bool valid_image(const ImageResource& image) {
    const auto pixels = static_cast<std::uint64_t>(image.width) * image.height;
    return image.width != 0 && image.height != 0 && image.width <= limits::image_side
        && image.height <= limits::image_side && pixels <= limits::image_pixels && image.gray_alpha.size() == 2 * pixels;
}

bool valid_book(const Book& book, bool verify_uniqueness) {
    if (!valid_book_id(book.id) || (!book.id.empty() ? !valid_name(book.name) : (!book.name.empty() && !valid_name(book.name)))
        || !is_value(book.orientation, Orientation::Landscape) || !in_range(book.margin_mm, 0, 50)
        || book.next_id == 0 || book.pages.empty() || book.pages.size() > limits::pages
        || book.images.size() > limits::image_resources) {
        return false;
    }
    std::unordered_set<Id> ids;
    const auto record_id = [&](Id id) { return id > 0 && id < book.next_id && ids.insert(id).second; };
    std::size_t resource_bytes = 0;
    for (const auto& image : book.images) {
        if (!image || !valid_image(*image) || !record_id(image->id)
            || image->gray_alpha.size() > limits::resource_bytes - resource_bytes) {
            return false;
        }
        resource_bytes += image->gray_alpha.size();
    }
    PuzzleKeys verified;
    for (const auto& page : book.pages) {
        if (!record_id(page.id) || !is_value(page.background, Background::Border) || !gray(page.background_strength)) {
            return false;
        }
        constexpr std::array quota{limits::puzzles_per_page, limits::texts_per_page, limits::decorations_per_page};
        std::array<std::size_t, quota.size()> count{};
        for (const auto& object : page.objects) {
            const auto family = group(object.data);
            const auto* sudoku = std::get_if<Sudoku>(&object.data);
            if (!record_id(object.id) || ++count[family] > quota[family]
                || !valid_object(book, object, verify_uniqueness && sudoku && verified.insert(puzzle_key(sudoku->puzzle)).second)) {
                return false;
            }
        }
    }
    return true;
}

Point to_page(const Geometry& geometry, Point local) {
    const auto radians = geometry.angle_deg * std::numbers::pi / 180;
    const auto a = local.x - geometry.width_mm / 2;
    const auto b = local.y - geometry.height_mm / 2;
    return {geometry.x_mm + geometry.width_mm / 2 + a * std::cos(radians) - b * std::sin(radians),
            geometry.y_mm + geometry.height_mm / 2 + a * std::sin(radians) + b * std::cos(radians)};
}

Point to_local(const Geometry& geometry, Point page) {
    const auto radians = geometry.angle_deg * std::numbers::pi / 180;
    const auto a = page.x - geometry.x_mm - geometry.width_mm / 2;
    const auto b = page.y - geometry.y_mm - geometry.height_mm / 2;
    return {geometry.width_mm / 2 + a * std::cos(radians) + b * std::sin(radians),
            geometry.height_mm / 2 - a * std::sin(radians) + b * std::cos(radians)};
}

std::array<Point, 4> corners(const Geometry& geometry) {
    return {to_page(geometry, {0, 0}), to_page(geometry, {geometry.width_mm, 0}),
            to_page(geometry, {geometry.width_mm, geometry.height_mm}), to_page(geometry, {0, geometry.height_mm})};
}

bool contains(const Geometry& geometry, Point page) {
    const auto local = to_local(geometry, page);
    return local.x >= -tolerance && local.y >= -tolerance && local.x <= geometry.width_mm + tolerance
        && local.y <= geometry.height_mm + tolerance;
}

std::optional<Id> hit_test(const Page& page, Point point) {
    for (const auto& object : page.objects | std::views::reverse) {
        if (contains(object.geometry, point)) {
            return object.id;
        }
    }
    return {};
}

bool enters_margin(const Geometry& geometry, PageSize size, double margin_mm) {
    return std::ranges::any_of(corners(geometry), [&](Point point) {
        return point.x < margin_mm || point.x > size.width_mm - margin_mm
            || point.y < margin_mm || point.y > size.height_mm - margin_mm;
    });
}

bool small_puzzle(const Object& object) {
    const auto* sudoku = std::get_if<Sudoku>(&object.data);
    return sudoku && object.geometry.width_mm / side(sudoku->puzzle.format) < recommended_cell_mm(sudoku->puzzle.format);
}

std::shared_ptr<const ImageResource> find_image(const Book& book, Id id) {
    const auto image = std::ranges::find_if(book.images, [id](const auto& item) { return item && item->id == id; });
    return image == book.images.end() ? nullptr : *image;
}

std::optional<Id> add_page(Book& book) {
    if (book.pages.size() >= limits::pages || !can_allocate(book)) {
        return {};
    }
    const auto id = book.next_id++;
    book.pages.push_back(Page{id, Background::White, 0.25, {}});
    return id;
}

std::optional<Id> duplicate_page(Book& book, Id id) {
    const auto page = find_page(book, id);
    if (page == book.pages.end() || book.pages.size() >= limits::pages || !can_allocate(book, 1 + page->objects.size())) {
        return {};
    }
    auto copy = *page;
    const auto new_id = book.next_id++;
    copy.id = new_id;
    for (auto& object : copy.objects) {
        object.id = book.next_id++;
    }
    book.pages.insert(std::next(page), std::move(copy));
    return new_id;
}

bool erase_page(Book& book, Id id) {
    const auto page = find_page(book, id);
    if (page == book.pages.end() || book.pages.size() == 1) {
        return false;
    }
    book.pages.erase(page);
    prune_images(book);
    return true;
}

bool clear_page(Book& book, Id id) {
    const auto page = find_page(book, id);
    if (page == book.pages.end() || (page->objects.empty() && page->background == Background::White)) {
        return false;
    }
    page->objects.clear();
    page->background = Background::White;
    prune_images(book);
    return true;
}

bool move_page(Book& book, Id id, int direction) {
    const auto page = find_page(book, id);
    if (page == book.pages.end() || direction == 0 || (direction < 0 && page == book.pages.begin())
        || (direction > 0 && std::next(page) == book.pages.end())) {
        return false;
    }
    std::iter_swap(page, page + (direction < 0 ? -1 : 1));
    return true;
}

std::optional<Id> add_object(Book& book, Id id, Geometry geometry, ObjectData data) {
    const auto page = find_page(book, id);
    if (page == book.pages.end() || !fits(*page, data) || !can_allocate(book) || !valid_geometry(geometry)) {
        return {};
    }
    Object object{book.next_id, normalized(book, data, geometry), std::move(data)};
    if (!valid_object(book, object, true)) {
        return {};
    }
    const auto result = book.next_id++;
    page->objects.push_back(std::move(object));
    return result;
}

std::optional<Id> duplicate_object(Book& book, Id page_id, Id id) {
    const auto page = find_page(book, page_id);
    if (page == book.pages.end()) {
        return {};
    }
    const auto object = find_object(*page, id);
    if (object == page->objects.end()) {
        return {};
    }
    auto geometry = object->geometry;
    geometry.x_mm = std::min(limits::max_coordinate_mm, geometry.x_mm + 4);
    geometry.y_mm = std::min(limits::max_coordinate_mm, geometry.y_mm + 4);
    return add_object(book, page_id, geometry, object->data);
}

bool erase_object(Book& book, Id page_id, Id id) {
    const auto page = find_page(book, page_id);
    if (page == book.pages.end()) {
        return false;
    }
    const auto object = find_object(*page, id);
    if (object == page->objects.end()) {
        return false;
    }
    page->objects.erase(object);
    prune_images(book);
    return true;
}

bool reorder_object(Book& book, Id page_id, Id id, Layer layer) {
    const auto page = find_page(book, page_id);
    if (page == book.pages.end() || !is_value(layer, Layer::Front)) {
        return false;
    }
    auto& objects = page->objects;
    const auto object = find_object(*page, id);
    if (object == objects.end()) {
        return false;
    }
    if (layer == Layer::Back || layer == Layer::Lower) {
        if (object == objects.begin()) {
            return false;
        }
        std::rotate(layer == Layer::Back ? objects.begin() : std::prev(object), object, std::next(object));
    } else {
        if (std::next(object) == objects.end()) {
            return false;
        }
        std::rotate(object, std::next(object), layer == Layer::Front ? objects.end() : object + 2);
    }
    return true;
}

bool set_geometry(Book& book, Id page_id, Id id, Geometry geometry) {
    const auto page = find_page(book, page_id);
    if (page == book.pages.end() || !std::isfinite(geometry.angle_deg)) {
        return false;
    }
    geometry.angle_deg = std::remainder(geometry.angle_deg, 360.0);
    if (!valid_geometry(geometry)) {
        return false;
    }
    const auto object = find_object(*page, id);
    if (object == page->objects.end()) {
        return false;
    }
    const auto use_height = geometry.width_mm == object->geometry.width_mm && geometry.height_mm != object->geometry.height_mm;
    geometry = normalized(book, object->data, geometry, use_height);
    if (!valid_geometry(geometry) || object->geometry == geometry) {
        return false;
    }
    object->geometry = geometry;
    return true;
}

std::optional<Id> add_image(Book& book, ImageResource image) {
    if (!can_allocate(book) || !valid_image(image) || book.images.size() >= limits::image_resources) {
        return {};
    }
    std::size_t bytes = image.gray_alpha.size();
    for (const auto& existing : book.images) {
        bytes += existing->gray_alpha.size();
        if (bytes > limits::resource_bytes) {
            return {};
        }
    }
    const auto id = book.next_id++;
    image.id = id;
    book.images.push_back(std::make_shared<const ImageResource>(std::move(image)));
    return id;
}

void prune_images(Book& book) {
    std::unordered_set<Id> used;
    for (const auto& page : book.pages) {
        for (const auto& object : page.objects) {
            if (const auto* picture = std::get_if<Picture>(&object.data)) {
                used.insert(picture->resource_id);
            }
        }
    }
    std::erase_if(book.images, [&](const auto& image) { return !used.contains(image->id); });
}

std::optional<Puzzle> generate_unique(const Book& book, Difficulty difficulty, std::uint64_t seed,
                                       std::stop_token stop, Format format, PuzzleType type) {
    auto present = present_puzzles(book);
    return next_puzzle(present, type, format, difficulty, seed, stop);
}

std::optional<Book> make_quick(const QuickOptions& options, std::stop_token stop, const Progress& progress) {
    return update_quick(options, make_book(), false, stop, progress);
}

double quick_cell_mm(const QuickOptions& options) {
    return template_geometry(options.orientation, options.per_page, 0).width_mm / side(options.format);
}

double recommended_cell_mm(Format format) {
    return format == Format::Classic ? limits::small_cell_mm : format == Format::Large ? 5 : 6;
}

std::optional<Book> update_quick(const QuickOptions& options, const Book& previous, bool reuse,
                                 std::stop_token stop, const Progress& progress) {
    constexpr std::array layouts{1, 2, 4, 6};
    if (options.pages == 0 || options.pages > limits::pages || std::ranges::find(layouts, options.per_page) == layouts.end()
        || !supports_format(options.type, options.format)
        || !is_value(options.style, Style::Soft)
        || !is_value(options.orientation, Orientation::Landscape)
        || (options.difficulty && !is_value(*options.difficulty, Difficulty::Hard))) {
        return {};
    }
    constexpr std::array mixed{Difficulty::Easy, Difficulty::Medium, Difficulty::Hard};
    Book result = make_book();
    result.orientation = options.orientation;
    auto present = present_puzzles(previous);
    std::vector<const Sudoku*> preserved;
    if (reuse) {
        for (const auto& page : previous.pages) {
            for (const auto& object : page.objects) {
                if (const auto* sudoku = std::get_if<Sudoku>(&object.data)) {
                    const auto difficulty = options.difficulty.value_or(mixed[preserved.size() % mixed.size()]);
                    if (sudoku->puzzle.type != options.type || sudoku->puzzle.format != options.format
                        || sudoku->puzzle.difficulty != difficulty) {
                        return {};
                    }
                    preserved.push_back(sudoku);
                }
            }
        }
    }
    auto seed = options.seed;
    std::size_t done = 0;
    const auto total = options.pages * static_cast<std::size_t>(options.per_page);
    if (progress) {
        progress(done, total);
    }
    for (std::size_t index = 0; index < options.pages; ++index) {
        if (index > 0 && !add_page(result)) {
            return {};
        }
        const auto id = result.pages.back().id;
        for (int placement = 0; placement < options.per_page; ++placement) {
            if (stop.stop_requested()) {
                return {};
            }
            std::optional<Puzzle> puzzle;
            if (done < preserved.size()) {
                puzzle = preserved[done]->puzzle;
                seed = puzzle->seed + 1;
            } else {
                puzzle = next_puzzle(present, options.type, options.format, options.difficulty.value_or(mixed[done % mixed.size()]),
                                     seed, stop);
            }
            if (!puzzle) {
                return {};
            }
            const auto generation = puzzle->generation;
            if (!add_object(result, id, template_geometry(options.orientation, options.per_page, placement),
                                          Sudoku{std::move(*puzzle), generation, style_for(options.style), {}})) {
                return {};
            }
            ++done;
            if (progress) {
                progress(done, total);
            }
        }
    }
    return stop.stop_requested() ? std::nullopt : std::optional{std::move(result)};
}

std::optional<Book> regenerate(const Book& book, const RegenScope& scope, std::uint64_t seed,
                               std::stop_token stop, const Progress& progress) {
    if ((scope.object && !scope.page) || (scope.difficulty && (!scope.object || !is_value(*scope.difficulty, Difficulty::Hard)))
        || stop.stop_requested()) {
        return {};
    }
    Book updated = book;
    std::vector<Sudoku*> tasks;
    for (auto& page : updated.pages) {
        if (scope.page && page.id != *scope.page) {
            continue;
        }
        for (auto& object : page.objects) {
            if (!scope.object || object.id == *scope.object) {
                if (auto* sudoku = std::get_if<Sudoku>(&object.data)) {
                    tasks.push_back(sudoku);
                }
            }
        }
    }
    if (tasks.empty()) {
        return {};
    }
    // Оставляем в наборе и предыдущие задачи: повтор операции не возвращает старую раскладку.
    auto present = present_puzzles(book);
    if (progress) {
        progress(0, tasks.size());
    }
    for (std::size_t index = 0; index < tasks.size(); ++index) {
        auto& sudoku = *tasks[index];
        const auto difficulty = scope.difficulty.value_or(sudoku.puzzle.difficulty);
        auto puzzle = next_puzzle(present, sudoku.puzzle.type, sudoku.puzzle.format, difficulty, seed, stop);
        if (!puzzle) {
            return {};
        }
        sudoku.puzzle = std::move(*puzzle);
        sudoku.generation = sudoku.puzzle.generation;
        if (progress) {
            progress(index + 1, tasks.size());
        }
    }
    return stop.stop_requested() ? std::nullopt : std::optional{std::move(updated)};
}

BookHistory::BookHistory(Book initial) : current_(std::move(initial)) {}

const Book& BookHistory::current() const { return current_; }

bool BookHistory::commit(Book next) {
    next.next_id = std::max(next.next_id, current_.next_id);
    if (!valid_book(next, false) || next == current_) {
        return false;
    }
    undo_.push_back(std::move(current_));
    current_ = std::move(next);
    redo_.clear();
    while (undo_.size() > limits::history || history_resources(current_, undo_, redo_) > limits::history_resource_bytes) {
        undo_.erase(undo_.begin());
    }
    return true;
}

bool BookHistory::can_undo() const { return !undo_.empty(); }
bool BookHistory::can_redo() const { return !redo_.empty(); }

bool BookHistory::undo() {
    if (!can_undo()) {
        return false;
    }
    undo_.back().next_id = current_.next_id;
    redo_.push_back(std::move(current_));
    current_ = std::move(undo_.back());
    undo_.pop_back();
    return true;
}

bool BookHistory::redo() {
    if (!can_redo()) {
        return false;
    }
    redo_.back().next_id = current_.next_id;
    undo_.push_back(std::move(current_));
    current_ = std::move(redo_.back());
    redo_.pop_back();
    return true;
}

void BookHistory::reset(Book book) {
    current_ = std::move(book);
    undo_.clear();
    redo_.clear();
}

void BookHistory::set_identity(std::string id, std::string name) {
    const auto set = [&](Book& book) {
        book.id = id;
        book.name = name;
    };
    set(current_);
    std::ranges::for_each(undo_, set);
    std::ranges::for_each(redo_, set);
}

} // namespace gridelium::book
