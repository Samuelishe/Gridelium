#include <doctest/doctest.h>

#include "core/book.hpp"
#include "platform/books.hpp"
#include "platform/file_io.hpp"
#include "platform/profiles.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

namespace {

using namespace gridelium;

class BookScratchDirectory {
public:
    BookScratchDirectory() {
        static unsigned serial = 0;
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        root = std::filesystem::temp_directory_path()
            / ("Gridelium-books-" + std::to_string(stamp) + "-" + std::to_string(++serial));
        if (!std::filesystem::create_directory(root)) {
            throw std::runtime_error("Scratch path already exists");
        }
    }

    ~BookScratchDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(root, ignored);
    }

    BookScratchDirectory(const BookScratchDirectory&) = delete;
    BookScratchDirectory& operator=(const BookScratchDirectory&) = delete;

    std::filesystem::path root;
};

std::string read_bytes(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), {}};
}

void write_bytes(const std::filesystem::path& path, std::string_view bytes) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    output.close();
    REQUIRE(output.good());
}

std::filesystem::path book_path(const Profiles& profiles, std::string_view id) {
    return profiles.root() / "profiles" / profiles.active_id() / "books" / (std::string(id) + ".gsv");
}

std::filesystem::path sidecar(const std::filesystem::path& path, const char* suffix) {
    auto result = path;
    return result += suffix;
}

book::Book complex_book() {
    auto document = book::make_book("Сборник «Зима» / Winter");
    document.orientation = book::Orientation::Landscape;
    document.margin_mm = 12.5;
    document.include_answers = true;
    const auto page = document.pages.front().id;
    document.pages.front().background = book::Background::Dots;
    document.pages.front().background_strength = 0.4;
    const auto fixture = generate(Difficulty::Medium, 481);
    REQUIRE(fixture);
    auto style = book::style_for(book::Style::Soft);
    style.border_mm = 0.9;
    style.typeface = book::Typeface::Mono;
    REQUIRE(book::add_object(document, page, {-6.5, 32.125, 90, 90, 7.25},
        book::Sudoku{*fixture, generator_version, style, "Задача № 1"}));
    REQUIRE(book::add_object(document, page, {40, 38, 160, 41, -12.25},
        book::Text{"Первая строка\nEnglish \"quote\" \\ path", 6.25, 0.3,
            book::Typeface::Serif, book::Alignment::Center}));
    REQUIRE(book::add_object(document, page, {105, 87, 40, 28, -24.25},
        book::Decoration{book::Decor::Star, 0.21, 0.4}));
    const auto image = book::add_image(document, book::ImageResource{0, 2, 1, {0, 255, 192, 4}});
    REQUIRE(image);
    const auto second = book::add_page(document);
    REQUIRE(second);
    REQUIRE(book::add_object(document, *second, {4, 81, 80, 40, 10}, book::Picture{*image, 0.35}));
    return document;
}

TEST_CASE("R4 library round-trips ordered physical objects, exact puzzles and embedded image bytes") {
    const BookScratchDirectory scratch;
    auto document = complex_book();
    const auto image = document.images.front();
    const auto source = scratch.root / "fixture.gray-alpha";
    write_bytes(source, std::string_view(reinterpret_cast<const char*>(image->gray_alpha.data()),
                                         image->gray_alpha.size()));
    std::string player;
    {
        auto store = Profiles::open(scratch.root);
        REQUIRE(store);
        const auto created = store->create("Читатель");
        REQUIRE(created);
        player = created->id;
        const books::Library library(*store);
        const auto saved = library.save(document);
        REQUIRE(saved);
        document.id = *saved;
        CHECK(read_bytes(book_path(*store, document.id)).starts_with("GRIDELIUM BOOK 1 "));
    }
    REQUIRE(std::filesystem::remove(source));
    const auto reopened = Profiles::open(scratch.root);
    REQUIRE(reopened);
    CHECK(reopened->active_id() == player);
    const books::Library library(*reopened);
    const auto listed = library.list();
    REQUIRE(listed);
    REQUIRE(listed->size() == 1);
    CHECK(listed->front().id == document.id);
    CHECK(listed->front().name == document.name);
    CHECK_FALSE(listed->front().damaged);
    const auto loaded = library.load(document.id);
    REQUIRE(loaded);
    CHECK(*loaded == document);
    REQUIRE(loaded->images.size() == 1);
    CHECK(loaded->images.front()->gray_alpha == image->gray_alpha);
}

TEST_CASE("R5 mixed-format books retain exact generators and reopen with their legacy content") {
    const BookScratchDirectory scratch;
    auto store = Profiles::open(scratch.root);
    REQUIRE(store);
    REQUIRE(store->create("R5 print fixture"));
    const books::Library library(*store);
    auto mixed = complex_book();
    const auto legacy = library.save(mixed);
    REQUIRE(legacy);
    mixed.id = *legacy;
    const auto file = book_path(*store, *legacy);
    CHECK(read_bytes(file).starts_with("GRIDELIUM BOOK 1 "));
    REQUIRE(library.load(*legacy));
    for (const auto format : {Format::Large, Format::ExtraLarge}) {
        const auto puzzle = generate(format, Difficulty::Easy, 34828);
        REQUIRE(puzzle);
        const auto page = book::add_page(mixed);
        REQUIRE(page);
        REQUIRE(book::add_object(mixed, *page, {14, 22, 94, 94, -8},
            book::Sudoku{*puzzle, puzzle->generation, book::style_for(book::Style::Blueprint), "R5"}));
    }
    REQUIRE(library.save(mixed));
    const auto loaded = library.load(*legacy);
    REQUIRE(loaded);
    CHECK(*loaded == mixed);
    CHECK(library.list().value().size() == 1);
}

TEST_CASE("R4 library recovers last valid copy and refuses a schema it cannot open") {
    const BookScratchDirectory scratch;
    auto store = Profiles::open(scratch.root);
    REQUIRE(store);
    REQUIRE(store->create("Профиль"));
    const books::Library library(*store);
    auto old = book::make_book("Первый вариант");
    const auto id = library.save(old);
    REQUIRE(id);
    old.id = *id;
    auto next = old;
    next.name = "Второй вариант";
    REQUIRE(library.save(next));
    const auto path = book_path(*store, *id);
    const auto backup = sidecar(path, ".bak");
    const auto old_record = read_bytes(backup);
    REQUIRE_FALSE(old_record.empty());
    write_bytes(path, "повреждённая запись");
    CHECK(library.load(*id).value() == old);
    CHECK(library.list().value().front().name == old.name);
    REQUIRE(library.save(next));
    CHECK(library.load(*id).value() == next);
    CHECK(read_bytes(backup) == old_record);

    const auto future = platform::pack_record("BOOK", "77\n");
    write_bytes(path, future);
    CHECK(library.list().value().front().damaged);
    const auto unavailable = library.load(*id);
    REQUIRE_FALSE(unavailable);
    CHECK(unavailable.error() == std::errc::protocol_not_supported);
    CHECK_FALSE(library.save(old));
    CHECK(read_bytes(path) == future);
    CHECK(read_bytes(backup) == old_record);
}

TEST_CASE("R4 interrupted book save retains the previous document") {
    const BookScratchDirectory scratch;
    auto store = Profiles::open(scratch.root);
    REQUIRE(store);
    REQUIRE(store->create("Игрок"));
    const books::Library library(*store);
    auto old = book::make_book("До изменения");
    const auto id = library.save(old);
    REQUIRE(id);
    old.id = *id;
    const auto path = book_path(*store, *id);
    const auto backup = sidecar(path, ".bak");
    const auto previous = read_bytes(path);
    REQUIRE(std::filesystem::remove(backup));
    REQUIRE(std::filesystem::create_directory(backup));
    const auto abandoned = sidecar(path, ".tmp-111-1");
    write_bytes(abandoned, "неполная запись");

    auto next = old;
    next.name = "После изменения";
    CHECK_FALSE(library.save(next));
    CHECK(library.load(*id).value() == old);
    CHECK(read_bytes(path) == previous);
    REQUIRE(library.list().value().size() == 1);
    CHECK_FALSE(std::filesystem::exists(abandoned));
    REQUIRE(std::filesystem::remove(backup));
    REQUIRE(library.save(next));
    CHECK(library.load(*id).value() == next);
}

TEST_CASE("R4 books belong to one profile and deletion is idempotent across interrupted cleanup") {
    const BookScratchDirectory scratch;
    auto store = Profiles::open(scratch.root);
    REQUIRE(store);
    const auto first = store->create("Первый");
    REQUIRE(first);
    const auto second = store->create("Второй");
    REQUIRE(second);
    const books::Library a(*store);
    const auto id = a.save(book::make_book("Сборник игрока A"));
    REQUIRE(id);
    REQUIRE(a.rename(*id, "Новое имя"));
    const auto duplicate = a.duplicate(*id);
    REQUIRE(duplicate);
    CHECK(*duplicate != *id);
    CHECK(a.load(*duplicate).value().name == "Новое имя (2)");

    const auto duplicate_path = book_path(*store, *duplicate);
    REQUIRE(platform::atomic_write(sidecar(duplicate_path, ".deleted"),
        platform::pack_record("BOOK-DELETE", *duplicate)));
    CHECK_FALSE(a.load(*duplicate));
    REQUIRE(a.list().value().size() == 1);
    CHECK_FALSE(std::filesystem::exists(duplicate_path));
    CHECK_FALSE(std::filesystem::exists(sidecar(duplicate_path, ".bak")));
    CHECK_FALSE(std::filesystem::exists(sidecar(duplicate_path, ".deleted")));
    auto first_book_path = book_path(*store, *id);
    const auto extra = first_book_path.parent_path() / "external.txt";
    write_bytes(extra, "внешний файл");

    REQUIRE(store->activate(second->id));
    const books::Library b(*store);
    CHECK_FALSE(a.list());
    CHECK(b.list().value().empty());
    CHECK_FALSE(b.load(*id));
    const auto other = b.save(book::make_book("Сборник игрока B"));
    REQUIRE(other);
    const auto temporary = b.duplicate(*other, "Копия экземпляра B");
    REQUIRE(temporary);
    REQUIRE(b.erase(*temporary));
    CHECK_FALSE(b.load(*temporary));

    REQUIRE(store->erase(first->id));
    CHECK_FALSE(std::filesystem::exists(first_book_path));
    CHECK_FALSE(std::filesystem::exists(sidecar(first_book_path, ".bak")));
    CHECK(std::filesystem::exists(extra));
    CHECK(b.list().value().size() == 1);
    CHECK(b.load(*other).value().name == "Сборник игрока B");
}

TEST_CASE("R4 library limits names and book count without replacing existing books") {
    const BookScratchDirectory scratch;
    auto store = Profiles::open(scratch.root);
    REQUIRE(store);
    REQUIRE(store->create("Игрок"));
    const books::Library library(*store);
    CHECK_FALSE(library.save(book::make_book()));
    CHECK_FALSE(library.save(book::make_book(std::string(book::limits::name_bytes + 1, 'x'))));
    for (std::size_t index = 0; index < book::limits::books_per_profile; ++index) {
        REQUIRE(library.save(book::make_book("Сборник № " + std::to_string(index))));
    }
    const auto rejected = library.save(book::make_book("Лишний экземпляр"));
    REQUIRE_FALSE(rejected);
    CHECK(rejected.error() == std::errc::no_space_on_device);
    CHECK(library.list().value().size() == book::limits::books_per_profile);
}

TEST_CASE("R4 library rejects malformed geometry, object identities and image resources") {
    const BookScratchDirectory scratch;
    auto store = Profiles::open(scratch.root);
    REQUIRE(store);
    REQUIRE(store->create("Игрок"));
    const books::Library library(*store);
    const auto good = complex_book();
    auto invalid = good;
    invalid.pages.front().objects.front().geometry.angle_deg = std::numeric_limits<double>::quiet_NaN();
    CHECK_FALSE(library.save(invalid));
    invalid = good;
    invalid.pages.front().objects.front().geometry.y_mm = std::numeric_limits<double>::infinity();
    CHECK_FALSE(library.save(invalid));
    invalid = good;
    invalid.pages.front().objects.front().geometry.width_mm = -10;
    CHECK_FALSE(library.save(invalid));
    invalid = good;
    invalid.pages.front().objects.back().id = invalid.pages.front().objects.front().id;
    CHECK_FALSE(library.save(invalid));
    invalid = good;
    invalid.images.front() = std::make_shared<const book::ImageResource>(
        book::ImageResource{invalid.images.front()->id, 65536, 65536, {1, 2}});
    CHECK_FALSE(library.save(invalid));
    invalid = good;
    invalid.id = "../other-player";
    CHECK_FALSE(library.save(invalid));
    CHECK_FALSE(library.load("../other-player"));
    CHECK_FALSE(library.erase("../other-player"));
    CHECK(library.list().value().empty());
}

TEST_CASE("R4 library rejects oversized resource declarations on disk without changing either copy") {
    const BookScratchDirectory scratch;
    auto store = Profiles::open(scratch.root);
    REQUIRE(store);
    REQUIRE(store->create("Игрок"));
    const books::Library library(*store);
    auto document = book::make_book("Сборник");
    const auto id = library.save(document);
    REQUIRE(id);
    document.id = *id;
    const auto path = book_path(*store, *id);
    const auto backup = sidecar(path, ".bak");
    const auto body = "1\n9\n" + *id + "\n\"Сборник\"\n0 10 0 3 1\n1 0 0.25 0\n1\n2 4294967295 4294967295 4\n";
    const auto corrupt = platform::pack_record("BOOK", body);
    write_bytes(path, corrupt);
    write_bytes(backup, corrupt);
    const auto inaccessible = library.load(*id);
    REQUIRE_FALSE(inaccessible);
    CHECK(inaccessible.error() == std::errc::illegal_byte_sequence);
    CHECK_FALSE(library.save(document));
    CHECK(read_bytes(path) == corrupt);
    CHECK(read_bytes(backup) == corrupt);
}

} // namespace
