#include "books.hpp"
#include "thermo_storage.hpp"

#include "../core/killer.hpp"

#include "profile_records.hpp"
#include "profiles.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <set>
#include <sstream>
#include <type_traits>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#endif

namespace gridelium::books {
namespace {

using platform::backup_path;
using platform::corrupted;
using platform::enumeration;
using platform::failure;
using platform::flag;
using platform::missing;
using platform::number;
using platform::valid_id;

constexpr unsigned format_version = 4;
constexpr auto max_objects = book::limits::puzzles_per_page + book::limits::decorations_per_page
    + book::limits::texts_per_page;
constexpr auto max_metadata_bytes = 2048 + book::limits::image_resources * 128 + book::limits::pages *
    (128 + max_objects * 768 + book::limits::puzzles_per_page * 1024 + 2 * book::limits::text_bytes * (book::limits::puzzles_per_page + book::limits::texts_per_page));
constexpr std::uintmax_t max_record_bytes = book::limits::resource_bytes + max_metadata_bytes;

struct Metadata {
    unsigned schema = 0;
    std::uint64_t revision = 0;
    std::string id;
    std::string name;
};

struct Record {
    std::uint64_t revision = 0;
    book::Book document;
};

// Записи, перенаправляющие операцию за пределы каталога профиля, не принадлежат библиотеке.
std::filesystem::file_status owned_status(const std::filesystem::path& path, std::error_code& error) {
    const auto status = std::filesystem::symlink_status(path, error);
#ifdef _WIN32
    if (!error && std::filesystem::exists(status)) {
        const auto flags = GetFileAttributesW(path.c_str());
        if (flags == INVALID_FILE_ATTRIBUTES) {
            error = std::error_code(static_cast<int>(GetLastError()), std::system_category());
        } else if ((flags & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
            error = std::make_error_code(std::errc::operation_not_permitted);
        }
    }
#endif
    return status;
}

bool owned_regular(const std::filesystem::path& path) {
    std::error_code error;
    return std::filesystem::is_regular_file(owned_status(path, error)) && !error;
}

std::filesystem::path file(const std::filesystem::path& directory, std::string_view id) {
    return directory / (std::string(id) + ".gsv");
}

std::filesystem::path removal_file(std::filesystem::path path) {
    return path += ".deleted";
}

std::string filename(const std::filesystem::path& path) {
    const auto result = path.filename().u8string();
    return {result.begin(), result.end()};
}

bool owned_file_name(std::string_view name, bool allow_temporary) {
    if (name.size() < 36 || !valid_id(name.substr(0, 32)) || name.substr(32, 4) != ".gsv") {
        return false;
    }
    auto suffix = name.substr(36);
    if (suffix.empty() || suffix == ".bak" || suffix == ".deleted") {
        return true;
    }
    if (allow_temporary) {
        if (suffix.starts_with(".bak")) {
            suffix.remove_prefix(4);
        } else if (suffix.starts_with(".deleted")) {
            suffix.remove_prefix(8);
        }
        if (suffix.starts_with(".tmp-")) {
            suffix.remove_prefix(5);
            return !suffix.empty() && std::ranges::all_of(suffix, [](char c) {
                return (c >= '0' && c <= '9') || c == '-';
            });
        }
    }
    return false;
}

bool remove_owned(const std::filesystem::path& path);

std::expected<std::set<std::string>, std::error_code> list_ids(const std::filesystem::path& directory) {
    std::set<std::string> result;
    std::error_code error;
    auto entry = std::filesystem::directory_iterator(directory, error);
    if (error == missing) {
        return result;
    }
    while (!error && entry != std::filesystem::directory_iterator{}) {
        const auto name = filename(entry->path());
        if (owned_file_name(name, false)) {
            result.insert(name.substr(0, 32));
        } else if (owned_file_name(name, true)) {
            // Блокировка каталога исключает запись другого экземпляра.
            (void)remove_owned(entry->path());
        }
        entry.increment(error);
    }
    if (error) {
        return std::unexpected(error);
    }
    return result;
}

bool marked_removed(const std::filesystem::path& path, std::string_view id) {
    const auto marker = removal_file(path);
    if (!owned_regular(marker)) {
        return false;
    }
    const auto payload = platform::read_record(marker, 128);
    if (!payload) {
        return false;
    }
    const auto parsed = platform::unpack_record("BOOK-DELETE", *payload);
    return parsed && *parsed == id;
}

bool remove_owned(const std::filesystem::path& path) {
    std::error_code error;
    const auto status = owned_status(path, error);
    if (error == missing || (!error && !std::filesystem::exists(status))) {
        return true;
    }
    if (error || !std::filesystem::is_regular_file(status)) {
        return false;
    }
    return std::filesystem::remove(path, error) && !error;
}

std::expected<void, std::error_code> writable_copy(const std::filesystem::path& path) {
    std::error_code error;
    const auto status = owned_status(path, error);
    if (error && error != missing) {
        return std::unexpected(error);
    }
    if (std::filesystem::exists(status) && !std::filesystem::is_regular_file(status)) {
        return failure(std::errc::operation_not_permitted);
    }
    return {};
}

void remove_book_copies(const std::filesystem::path& path) {
    const bool removed_backup = remove_owned(backup_path(path));
    const bool removed_primary = remove_owned(path);
    if (removed_primary && removed_backup) {
        (void)remove_owned(removal_file(path));
    }
}

std::expected<Metadata, std::error_code> read_metadata(std::istream& input, std::string_view id) {
    unsigned schema = 0;
    if (!number(input, schema)) {
        return failure(corrupted);
    }
    if (schema == 0 || schema > format_version) {
        return failure(std::errc::protocol_not_supported);
    }
    Metadata meta;
    meta.schema = schema;
    if (!number(input, meta.revision) || meta.revision == 0 || !(input >> meta.id)
        || meta.id != id || !(input >> std::quoted(meta.name)) || !book::valid_name(meta.name)) {
        return failure(corrupted);
    }
    return meta;
}

std::expected<std::ifstream, std::error_code> open_owned(const std::filesystem::path& path) {
    std::error_code error;
    const auto status = owned_status(path, error);
    if (error) {
        return std::unexpected(error);
    }
    if (!std::filesystem::exists(status)) {
        return failure(missing);
    }
    if (!std::filesystem::is_regular_file(status)) {
        return failure(std::errc::operation_not_permitted);
    }
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        return failure(std::errc::io_error);
    }
    return input;
}

std::expected<Metadata, std::error_code> inspect_header(const std::filesystem::path& path, std::string_view id) {
    auto stream = open_owned(path);
    if (!stream) {
        return std::unexpected(stream.error());
    }
    // Листинг читает только ограниченный заголовок. Полная проверка нужна при открытии.
    std::array<char, 1024> prefix{};
    stream->read(prefix.data(), static_cast<std::streamsize>(prefix.size()));
    const std::string_view text(prefix.data(), static_cast<std::size_t>(stream->gcount()));
    const auto boundary = text.find('\n');
    if (boundary == std::string_view::npos || boundary > 64) {
        return failure(corrupted);
    }
    std::istringstream envelope{std::string(text.substr(0, boundary))};
    std::string signature;
    std::string type;
    unsigned schema = 0;
    std::uint32_t checksum = 0;
    if (!(envelope >> signature >> type) || signature != "GRIDELIUM" || type != "BOOK"
        || !number(envelope, schema) || !number(envelope, checksum)) {
        return failure(corrupted);
    }
    if (schema != 1) {
        return failure(std::errc::protocol_not_supported);
    }
    std::istringstream metadata{std::string(text.substr(boundary + 1))};
    metadata.imbue(std::locale::classic());
    return read_metadata(metadata, id);
}

bool read_grid(std::istream& input, Grid& grid, Format format) {
    std::string digits;
    if (!(input >> digits) || digits.size() != static_cast<std::size_t>(cells(format))) {
        return false;
    }
    grid.resize(digits.size());
    constexpr std::string_view alphabet = "0123456789abcdefg";
    for (std::size_t index = 0; index < digits.size(); ++index) {
        const auto digit = alphabet.find(digits[index]);
        if (digit > static_cast<std::size_t>(side(format))) {
            return false;
        }
        grid[index] = static_cast<std::uint8_t>(digit);
    }
    return true;
}

void write_grid(std::ostream& output, const Grid& grid) {
    constexpr std::string_view alphabet = "0123456789abcdefg";
    for (const auto digit : grid) {
        output << alphabet[digit];
    }
}

bool read_style(std::istream& input, book::SudokuStyle& style) {
    return number(input, style.border_mm) && number(input, style.block_mm) && number(input, style.line_mm)
        && number(input, style.line_gray) && number(input, style.fill_gray) && number(input, style.alternate_gray)
        && number(input, style.digit_scale) && enumeration(input, style.typeface, book::Typeface::Mono)
        && flag(input, style.fill) && flag(input, style.number);
}

bool read_object(std::istream& input, book::Object& object, unsigned schema) {
    auto& geometry = object.geometry;
    unsigned type = 0;
    if (!number(input, object.id) || !number(input, geometry.x_mm) || !number(input, geometry.y_mm)
        || !number(input, geometry.width_mm) || !number(input, geometry.height_mm)
        || !number(input, geometry.angle_deg) || !number(input, type)) {
        return false;
    }
    switch (type) {
    case 0: {
        book::Sudoku sudoku;
        auto& puzzle = sudoku.puzzle;
        int format = side(Format::Classic);
        if (schema >= 2 && (!number(input, format) || !valid_format(static_cast<Format>(format)))) {
            return false;
        }
        puzzle.format = static_cast<Format>(format);
        if (!enumeration(input, puzzle.difficulty, Difficulty::Hard) || !number(input, puzzle.seed)
            || !number(input, sudoku.generation) || !read_grid(input, puzzle.givens, puzzle.format)
            || !read_grid(input, puzzle.solution, puzzle.format) || !read_style(input, sudoku.style)
            || !(input >> std::quoted(sudoku.caption))) {
            return false;
        }
        if (schema >= 3) {
            std::size_t cages = 0;
            if (!enumeration(input, puzzle.type, schema >= 4 ? PuzzleType::Thermo : PuzzleType::Killer) || !number(input, cages)
                || cages > cell_count || (puzzle.type != PuzzleType::Killer && cages != 0)
                || !supports_format(puzzle.type, puzzle.format)) {
                return false;
            }
            for (std::size_t index = 0; index < cages; ++index) {
                Cage cage;
                std::size_t count = 0;
                if (!number(input, cage.sum) || !number(input, count) || count == 0 || count > max_cage_size) {
                    return false;
                }
                cage.cells.resize(count);
                for (auto& cell : cage.cells) {
                    if (!number(input, cell) || cell < 0 || cell >= cell_count) {
                        return false;
                    }
                }
                puzzle.cages.push_back(std::move(cage));
            }
            if (puzzle.type == PuzzleType::Thermo && !platform::read_thermometers(input, puzzle)) {
                return false;
            }
        }
        puzzle.generation = sudoku.generation;
        object.data = std::move(sudoku);
        return true;
    }
    case 1: {
        book::Text text;
        if (!number(input, text.size_mm) || !number(input, text.gray)
            || !enumeration(input, text.typeface, book::Typeface::Mono)
            || !enumeration(input, text.alignment, book::Alignment::Right) || !(input >> std::quoted(text.text))) {
            return false;
        }
        object.data = std::move(text);
        return true;
    }
    case 2: {
        book::Picture image;
        if (!number(input, image.resource_id) || !number(input, image.opacity)) {
            return false;
        }
        object.data = image;
        return true;
    }
    case 3: {
        book::Decoration deco;
        if (!enumeration(input, deco.kind, book::Decor::Circuit)
            || !number(input, deco.gray) || !number(input, deco.stroke_mm)) {
            return false;
        }
        object.data = deco;
        return true;
    }
    default:
        return false;
    }
}

void write_object(std::ostream& output, const book::Object& object, unsigned schema) {
    const auto& geometry = object.geometry;
    output << object.id << ' ' << geometry.x_mm << ' ' << geometry.y_mm << ' ' << geometry.width_mm << ' '
           << geometry.height_mm << ' ' << geometry.angle_deg << ' ';
    std::visit([&output, schema](const auto& data) {
        using T = std::decay_t<decltype(data)>;
        if constexpr (std::is_same_v<T, book::Sudoku>) {
            const auto& puzzle = data.puzzle;
            output << "0 ";
            if (schema >= 2) {
                output << side(puzzle.format) << ' ';
            }
            output << static_cast<int>(puzzle.difficulty) << ' ' << puzzle.seed << ' ' << data.generation << ' ';
            write_grid(output, puzzle.givens);
            output << ' ';
            write_grid(output, puzzle.solution);
            const auto& style = data.style;
            output << ' ' << style.border_mm << ' ' << style.block_mm << ' ' << style.line_mm << ' '
                   << style.line_gray << ' ' << style.fill_gray << ' ' << style.alternate_gray << ' '
                   << style.digit_scale << ' ' << static_cast<int>(style.typeface) << ' '
                   << style.fill << ' ' << style.number << ' ' << std::quoted(data.caption);
            if (schema >= 3) {
                output << ' ' << static_cast<int>(puzzle.type) << ' ' << puzzle.cages.size();
                for (const auto& cage : puzzle.cages) {
                    output << ' ' << cage.sum << ' ' << cage.cells.size();
                    for (const int cell : cage.cells) {
                        output << ' ' << cell;
                    }
                }
                if (puzzle.type == PuzzleType::Thermo) {
                    output << ' ';
                    platform::write_thermometers(output, puzzle);
                }
            }
        } else if constexpr (std::is_same_v<T, book::Text>) {
            output << "1 " << data.size_mm << ' ' << data.gray << ' ' << static_cast<int>(data.typeface) << ' '
                   << static_cast<int>(data.alignment) << ' ' << std::quoted(data.text);
        } else if constexpr (std::is_same_v<T, book::Picture>) {
            output << "2 " << data.resource_id << ' ' << data.opacity;
        } else {
            output << "3 " << static_cast<int>(data.kind) << ' ' << data.gray << ' ' << data.stroke_mm;
        }
    }, object.data);
    output << '\n';
}

bool read_pages(std::istream& input, book::Book& document, std::size_t size, unsigned schema) {
    document.pages.reserve(size);
    for (std::size_t i = 0; i < size; ++i) {
        book::Page page;
        std::size_t count = 0;
        if (!number(input, page.id) || !enumeration(input, page.background, book::Background::Border)
            || !number(input, page.background_strength) || !number(input, count) || count > max_objects) {
            return false;
        }
        page.objects.resize(count);
        for (auto& object : page.objects) {
            if (!read_object(input, object, schema)) {
                return false;
            }
        }
        document.pages.push_back(std::move(page));
    }
    return true;
}

bool read_images(std::istream& input, book::Book& document) {
    std::size_t size = 0;
    if (!number(input, size) || size > book::limits::image_resources) {
        return false;
    }
    document.images.reserve(size);
    std::size_t remaining = book::limits::resource_bytes;
    for (std::size_t i = 0; i < size; ++i) {
        auto image = std::make_shared<book::ImageResource>();
        std::size_t bytes = 0;
        if (!number(input, image->id) || !number(input, image->width) || !number(input, image->height)
            || !number(input, bytes) || bytes > remaining || input.get() != '\n') {
            return false;
        }
        const auto pixels = static_cast<std::uint64_t>(image->width) * image->height;
        if (pixels == 0 || pixels > book::limits::image_pixels || image->width > book::limits::image_side
            || image->height > book::limits::image_side || bytes != 2 * pixels) {
            return false;
        }
        image->gray_alpha.resize(bytes);
        if (!input.read(reinterpret_cast<char*>(image->gray_alpha.data()), static_cast<std::streamsize>(bytes))
            || input.get() != '\n' || !book::valid_image(*image)) {
            return false;
        }
        remaining -= bytes;
        document.images.push_back(std::move(image));
    }
    return true;
}

std::expected<Record, std::error_code> parse_record(std::string_view record, std::string_view id) {
    const auto payload = platform::unpack_record("BOOK", record);
    if (!payload) {
        return std::unexpected(payload.error());
    }
    std::istringstream input{std::string(*payload), std::ios::binary};
    input.imbue(std::locale::classic());
    auto meta = read_metadata(input, id);
    if (!meta) {
        return std::unexpected(meta.error());
    }
    book::Book doc;
    doc.id = std::move(meta->id);
    doc.name = std::move(meta->name);
    std::size_t pages = 0;
    if (!enumeration(input, doc.orientation, book::Orientation::Landscape) || !number(input, doc.margin_mm)
        || !flag(input, doc.include_answers) || !number(input, doc.next_id) || !number(input, pages)
        || pages == 0 || pages > book::limits::pages || !read_pages(input, doc, pages, meta->schema) || !read_images(input, doc)
        || !(input >> std::ws).eof() || !book::valid_book(doc)) {
        return failure(corrupted);
    }
    return Record{meta->revision, std::move(doc)};
}

std::string serialize(const Record& record) {
    std::ostringstream output;
    output.imbue(std::locale::classic());
    output << std::setprecision(std::numeric_limits<double>::max_digits10);
    const auto& doc = record.document;
    unsigned schema = 1;
    for (const auto& page : doc.pages) {
        for (const auto& object : page.objects) {
            if (const auto* sudoku = std::get_if<book::Sudoku>(&object.data)) {
                if (sudoku->puzzle.type == PuzzleType::Thermo) {
                    schema = 4;
                } else if (sudoku->puzzle.type == PuzzleType::Killer) {
                    schema = std::max(schema, 3u);
                } else if (sudoku->puzzle.format != Format::Classic) {
                    schema = std::max(schema, 2U);
                }
            }
        }
    }
    output << schema << '\n' << record.revision << '\n' << doc.id << '\n' << std::quoted(doc.name) << '\n'
           << static_cast<int>(doc.orientation) << ' ' << doc.margin_mm << ' ' << doc.include_answers
           << ' ' << doc.next_id << ' ' << doc.pages.size() << '\n';
    for (const auto& page : doc.pages) {
        output << page.id << ' ' << static_cast<int>(page.background) << ' ' << page.background_strength
               << ' ' << page.objects.size() << '\n';
        for (const auto& object : page.objects) {
            write_object(output, object, schema);
        }
    }
    output << doc.images.size() << '\n';
    for (const auto& image : doc.images) {
        output << image->id << ' ' << image->width << ' ' << image->height << ' ' << image->gray_alpha.size() << '\n';
        output.write(reinterpret_cast<const char*>(image->gray_alpha.data()),
                     static_cast<std::streamsize>(image->gray_alpha.size()));
        output << '\n';
    }
    return platform::pack_record("BOOK", std::move(output).str());
}

std::expected<Record, std::error_code> read_copy(const std::filesystem::path& path, std::string_view id) {
    auto stream = open_owned(path);
    if (!stream) {
        return std::unexpected(stream.error());
    }
    stream->close();
    return platform::read_record(path, max_record_bytes).and_then([id](const std::string& data) {
        return parse_record(data, id);
    });
}

std::expected<Record, std::error_code> read_book(const std::filesystem::path& path, std::string_view id) {
    if (marked_removed(path, id)) {
        return failure(missing);
    }
    auto primary = read_copy(path, id);
    if (!primary && primary.error() == std::errc::protocol_not_supported) {
        return primary;
    }
    auto backup = read_copy(backup_path(path), id);
    return platform::newest(std::move(primary), std::move(backup));
}

} // namespace

Library::Library(const Profiles& profiles) : profiles_(profiles), owner_id_(profiles.active_id()) {}

std::expected<std::filesystem::path, std::error_code> Library::directory(bool create) const {
    if (!valid_id(owner_id_) || owner_id_ != profiles_.active_id()) {
        return failure(std::errc::operation_not_permitted);
    }
    const auto owner = profiles_.root() / "profiles" / owner_id_;
    std::error_code error;
    for (const auto& parent : {owner.parent_path(), owner}) {
        const auto status = owned_status(parent, error);
        if (error) {
            return std::unexpected(error);
        }
        if (!std::filesystem::is_directory(status)) {
            return failure(std::errc::not_a_directory);
        }
    }
    const auto path = owner / "books";
    const auto status = owned_status(path, error);
    if (error == missing || (!error && !std::filesystem::exists(status))) {
        if (create) {
            std::filesystem::create_directory(path, error);
            if (error) {
                return std::unexpected(error);
            }
        }
    } else if (error) {
        return std::unexpected(error);
    } else if (!std::filesystem::is_directory(status)) {
        return failure(std::errc::not_a_directory);
    }
    return path;
}

std::expected<std::vector<SavedBook>, std::error_code> Library::list() const {
    auto path = directory(false);
    if (!path) {
        return std::unexpected(path.error());
    }
    const auto ids = list_ids(*path);
    if (!ids) {
        return std::unexpected(ids.error());
    }
    std::vector<SavedBook> result;
    for (const auto& id : *ids) {
        const auto source = file(*path, id);
        if (marked_removed(source, id)) {
            remove_book_copies(source);
            continue;
        }
        auto header = platform::newest(inspect_header(source, id), inspect_header(backup_path(source), id));
        result.push_back({id, header ? std::move(header->name) : id, !header});
    }
    std::ranges::sort(result, {}, &SavedBook::name);
    return result;
}

std::expected<book::Book, std::error_code> Library::load(std::string_view id) const {
    if (!valid_id(id)) {
        return failure(std::errc::invalid_argument);
    }
    auto path = directory(false);
    if (!path) {
        return std::unexpected(path.error());
    }
    return read_book(file(*path, id), id).transform([](Record record) { return std::move(record.document); });
}

std::expected<std::string, std::error_code> Library::save(const book::Book& document) const {
    if (!book::valid_name(document.name) || (!document.id.empty() && !valid_id(document.id))
        || !book::valid_book(document)) {
        return failure(std::errc::invalid_argument);
    }
    auto path = directory(document.id.empty());
    if (!path) {
        return std::unexpected(path.error());
    }
    Record updated{0, document};
    if (updated.document.id.empty()) {
        const auto visible = list();
        if (!visible) {
            return std::unexpected(visible.error());
        }
        if (visible->size() >= book::limits::books_per_profile) {
            return failure(std::errc::no_space_on_device);
        }
        auto id = platform::new_profile_record_id();
        if (!id) {
            return std::unexpected(id.error());
        }
        updated.document.id = std::move(*id);
        const auto target = file(*path, updated.document.id);
        for (const auto& copy : {target, backup_path(target), removal_file(target)}) {
            std::error_code error;
            if (std::filesystem::exists(owned_status(copy, error))) {
                return failure(std::errc::file_exists);
            }
            if (error && error != missing) {
                return std::unexpected(error);
            }
        }
        if (const auto result = platform::publish<Record>(target, nullptr, updated, serialize, true); !result) {
            return std::unexpected(result.error());
        }
    } else {
        const auto target = file(*path, updated.document.id);
        for (const auto& copy : {target, backup_path(target)}) {
            if (const auto writable = writable_copy(copy); !writable) {
                return std::unexpected(writable.error());
            }
        }
        auto old = read_book(target, updated.document.id);
        if (!old) {
            return std::unexpected(old.error());
        }
        if (const auto result = platform::publish(target, &*old, updated, serialize, false); !result) {
            return std::unexpected(result.error());
        }
    }
    return updated.document.id;
}

std::expected<void, std::error_code> Library::rename(std::string_view id, std::string_view name) const {
    auto document = load(id);
    if (!document) {
        return std::unexpected(document.error());
    }
    document->name = std::string(name);
    const auto saved = save(*document);
    if (!saved) {
        return std::unexpected(saved.error());
    }
    return {};
}

std::expected<std::string, std::error_code> Library::duplicate(std::string_view id, std::string_view name) const {
    auto document = load(id);
    if (!document) {
        return std::unexpected(document.error());
    }
    document->id.clear();
    if (!name.empty()) {
        document->name = name;
    } else if (auto copy_name = document->name + " (2)"; book::valid_name(copy_name)) {
        document->name = std::move(copy_name);
    }
    return save(*document);
}

std::expected<void, std::error_code> Library::erase(std::string_view id) const {
    if (!valid_id(id)) {
        return failure(std::errc::invalid_argument);
    }
    auto path = directory(false);
    if (!path) {
        return std::unexpected(path.error());
    }
    const auto target = file(*path, id);
    if (marked_removed(target, id)) {
        remove_book_copies(target);
        return {};
    }
    if (!owned_regular(target) && !owned_regular(backup_path(target))) {
        return failure(missing);
    }
    const auto marker = removal_file(target);
    std::error_code error;
    if (std::filesystem::exists(owned_status(marker, error))) {
        return failure(std::errc::file_exists);
    }
    if (error && error != missing) {
        return std::unexpected(error);
    }
    if (const auto removed = platform::atomic_write(marker, platform::pack_record("BOOK-DELETE", std::string(id))); !removed) {
        return removed;
    }
    remove_book_copies(target);
    return {};
}

void cleanup_profile(const std::filesystem::path& directory) {
    std::error_code error;
    const auto path = directory / "books";
    for (const auto& parent : {directory.parent_path(), directory, path}) {
        if (!std::filesystem::is_directory(owned_status(parent, error)) || error) {
            return;
        }
    }
    auto entry = std::filesystem::directory_iterator(path, error);
    while (!error && entry != std::filesystem::directory_iterator{}) {
        if (owned_file_name(filename(entry->path()), true)) {
            (void)remove_owned(entry->path());
        }
        entry.increment(error);
    }
    std::filesystem::remove(path, error);
}

} // namespace gridelium::books

void gridelium::platform::cleanup_book_files(const std::filesystem::path& directory) {
    books::cleanup_profile(directory);
}
