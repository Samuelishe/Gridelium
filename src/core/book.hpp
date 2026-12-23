#pragma once

#include "game.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace gridelium::book {

using Id = std::uint64_t;

namespace limits {
inline constexpr std::size_t pages = 50;
inline constexpr std::size_t puzzles_per_page = 12;
inline constexpr std::size_t decorations_per_page = 10;
inline constexpr std::size_t image_resources = pages * decorations_per_page;
inline constexpr std::size_t texts_per_page = 24;
inline constexpr std::size_t books_per_profile = 10;
inline constexpr std::size_t history = 32;
inline constexpr std::size_t history_resource_bytes = 96 * 1024 * 1024;
inline constexpr std::size_t text_bytes = 2048;
inline constexpr std::size_t name_bytes = 240;
inline constexpr std::size_t import_bytes = 16 * 1024 * 1024;
inline constexpr std::size_t resource_bytes = 32 * 1024 * 1024;
inline constexpr std::uint32_t image_side = 4096;
inline constexpr std::uint64_t image_pixels = 4'194'304;
inline constexpr double max_extent_mm = 600;
inline constexpr double max_coordinate_mm = 2000;
inline constexpr double min_extent_mm = 2;
inline constexpr double small_cell_mm = 4;
}

enum class Orientation { Portrait, Landscape };
enum class Background { White, Dots, Grid, Border };
enum class Style { Magazine, Minimal, Blueprint, Soft };
enum class Typeface { Sans, Serif, Mono };
enum class Alignment { Left, Center, Right };
enum class Decor { Frame, Star, Moon, Planet, Pumpkin, Ghost, Palm, Circuit };
enum class Layer { Back, Lower, Raise, Front };

struct Point {
    double x = 0;
    double y = 0;
    bool operator==(const Point&) const = default;
};

struct PageSize {
    double width_mm = 210;
    double height_mm = 297;
    bool operator==(const PageSize&) const = default;
};

struct Geometry {
    double x_mm = 0;
    double y_mm = 0;
    double width_mm = 60;
    double height_mm = 60;
    double angle_deg = 0;
    bool operator==(const Geometry&) const = default;
};

struct SudokuStyle {
    double border_mm = 0.65;
    double block_mm = 0.40;
    double line_mm = 0.15;
    double line_gray = 0;
    double fill_gray = 1;
    double alternate_gray = 1;
    double digit_scale = 0.67;
    Typeface typeface = Typeface::Serif;
    bool fill = true;
    bool number = true;
    bool operator==(const SudokuStyle&) const = default;
};

struct Sudoku {
    Puzzle puzzle;
    int generation = generator_version;
    SudokuStyle style;
    std::string caption;
    bool operator==(const Sudoku&) const = default;
};

struct Text {
    std::string text;
    double size_mm = 5;
    double gray = 0;
    Typeface typeface = Typeface::Sans;
    Alignment alignment = Alignment::Left;
    bool operator==(const Text&) const = default;
};

struct Picture {
    Id resource_id = 0;
    double opacity = 1;
    bool operator==(const Picture&) const = default;
};

struct Decoration {
    Decor kind = Decor::Frame;
    double gray = 0.25;
    double stroke_mm = 0.35;
    bool operator==(const Decoration&) const = default;
};

struct ImageResource {
    Id id = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    // Чередующиеся оттенок серого и непрозрачность, оба по одному байту.
    std::vector<std::uint8_t> gray_alpha;
    bool operator==(const ImageResource&) const = default;
};

using ObjectData = std::variant<Sudoku, Text, Picture, Decoration>;

struct Object {
    Id id = 0;
    Geometry geometry;
    ObjectData data;
    bool operator==(const Object&) const = default;
};

struct Page {
    Id id = 0;
    Background background = Background::White;
    double background_strength = 0.25;
    std::vector<Object> objects;
    bool operator==(const Page&) const = default;
};

struct Book {
    // Пустой идентификатор обозначает черновик, ещё не принадлежащий библиотеке.
    std::string id;
    std::string name;
    Orientation orientation = Orientation::Portrait;
    double margin_mm = 10;
    bool include_answers = false;
    Id next_id = 1;
    std::vector<Page> pages;
    std::vector<std::shared_ptr<const ImageResource>> images;
    bool operator==(const Book& other) const;
};

struct QuickOptions {
    std::size_t pages = 1;
    int per_page = 1;
    std::optional<Difficulty> difficulty = Difficulty::Easy;
    Style style = Style::Magazine;
    Orientation orientation = Orientation::Portrait;
    std::uint64_t seed = 0;
    Format format = Format::Classic;
    PuzzleType type = PuzzleType::Classic;
    bool operator==(const QuickOptions&) const = default;
};

struct RegenScope {
    // При отсутствии ID выбирается весь сборник. ID объекта требует ID страницы.
    std::optional<Id> page;
    std::optional<Id> object;
    std::optional<Difficulty> difficulty = std::nullopt;
};

struct InkContour {
    std::vector<Point> points;
    bool closed = false;
};

struct InkPath {
    std::vector<InkContour> contours;
    std::optional<double> fill;
    std::optional<double> stroke;
    double stroke_mm = 0;
};

struct InkText {
    std::string text;
    Point origin;
    double width_mm = 0;
    double size_mm = 5;
    double gray = 0;
    double angle_deg = 0;
    Typeface typeface = Typeface::Sans;
    Alignment alignment = Alignment::Left;
    double height_mm = 0;
    bool center_vertically = false;
};

struct InkImage {
    std::shared_ptr<const ImageResource> resource;
    // По часовой стрелке от левого верхнего угла до поворота.
    std::array<Point, 4> corners;
    double opacity = 1;
};

using Ink = std::variant<InkPath, InkText, InkImage>;

struct InkPage {
    PageSize size;
    std::vector<Ink> drawings;
};

struct InkDocument {
    std::vector<InkPage> pages;
};

struct PuzzleNumber {
    Id page;
    Id object;
    std::size_t number;
    bool operator==(const PuzzleNumber&) const = default;
};

using Progress = std::function<void(std::size_t done, std::size_t total)>;

[[nodiscard]] Book make_book(std::string name = {});
[[nodiscard]] PageSize page_size(Orientation orientation);
[[nodiscard]] SudokuStyle style_for(Style style);
[[nodiscard]] bool valid_name(std::string_view name);
[[nodiscard]] bool valid_image(const ImageResource& image);
[[nodiscard]] bool valid_book(const Book& book, bool verify_uniqueness = true);
[[nodiscard]] Point to_page(const Geometry& geometry, Point local);
[[nodiscard]] Point to_local(const Geometry& geometry, Point page);
[[nodiscard]] std::array<Point, 4> corners(const Geometry& geometry);
[[nodiscard]] bool contains(const Geometry& geometry, Point page);
[[nodiscard]] std::optional<Id> hit_test(const Page& page, Point point);
[[nodiscard]] bool enters_margin(const Geometry& geometry, PageSize size, double margin_mm);
[[nodiscard]] bool small_puzzle(const Object& object);
[[nodiscard]] std::shared_ptr<const ImageResource> find_image(const Book& book, Id id);

[[nodiscard]] std::optional<Id> add_page(Book& book);
[[nodiscard]] std::optional<Id> duplicate_page(Book& book, Id page);
[[nodiscard]] bool erase_page(Book& book, Id page);
[[nodiscard]] bool clear_page(Book& book, Id page);
[[nodiscard]] bool move_page(Book& book, Id page, int direction);
[[nodiscard]] std::optional<Id> add_object(Book& book, Id page, Geometry geometry, ObjectData data);
[[nodiscard]] std::optional<Id> duplicate_object(Book& book, Id page, Id object);
[[nodiscard]] bool erase_object(Book& book, Id page, Id object);
[[nodiscard]] bool reorder_object(Book& book, Id page, Id object, Layer layer);
[[nodiscard]] bool set_geometry(Book& book, Id page, Id object, Geometry proposed);
[[nodiscard]] std::optional<Id> add_image(Book& book, ImageResource image);
void prune_images(Book& book);

[[nodiscard]] std::optional<Book> make_quick(const QuickOptions& options, std::stop_token stop = {},
                                            const Progress& progress = {});
[[nodiscard]] std::optional<Book> update_quick(const QuickOptions& options, const Book& previous, bool reuse,
                                               std::stop_token stop = {}, const Progress& progress = {});
[[nodiscard]] double quick_cell_mm(const QuickOptions& options);
[[nodiscard]] double recommended_cell_mm(Format format);
[[nodiscard]] std::optional<Puzzle> generate_unique(const Book& book, Difficulty difficulty, std::uint64_t seed,
                                                   std::stop_token stop = {}, Format format = Format::Classic,
                                                   PuzzleType type = PuzzleType::Classic);
[[nodiscard]] std::optional<Book> regenerate(const Book& book, const RegenScope& scope, std::uint64_t seed,
                                             std::stop_token stop = {}, const Progress& progress = {});
[[nodiscard]] std::vector<PuzzleNumber> number_puzzles(const Book& book);
[[nodiscard]] InkPage draw_page(const Book& book, std::size_t page_index);
inline constexpr PageSize decoration_sample_size{48, 48};
[[nodiscard]] InkPage draw_decoration_sample(Decor kind);
[[nodiscard]] InkDocument draw_document(const Book& book, bool include_answers);

class BookHistory {
public:
    explicit BookHistory(Book initial = make_book());
    [[nodiscard]] const Book& current() const;
    [[nodiscard]] bool commit(Book next);
    [[nodiscard]] bool can_undo() const;
    [[nodiscard]] bool can_redo() const;
    [[nodiscard]] bool undo();
    [[nodiscard]] bool redo();
    void reset(Book book);
    void set_identity(std::string id, std::string name);

private:
    Book current_;
    std::vector<Book> undo_;
    std::vector<Book> redo_;
};

} // namespace gridelium::book
