#include <doctest/doctest.h>

#include "platform/book_output.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>

using namespace gridelium;

namespace {

class Scratch {
public:
    Scratch() : path(std::filesystem::temp_directory_path() / ("gridelium-r4-output-" + std::to_string(std::random_device{}()))) {
        REQUIRE(std::filesystem::create_directory(path));
    }
    ~Scratch() { std::error_code ignored; std::filesystem::remove_all(path, ignored); }
    std::filesystem::path path;
};

std::string read(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), {}};
}

} // namespace

TEST_CASE("R4 PDF keeps physical landscape, vector text and raster resource separate") {
    const Scratch scratch;
    book::QuickOptions options{2, 4, Difficulty::Easy, book::Style::Magazine, book::Orientation::Landscape, 391322};
    auto model = book::make_quick(options);
    REQUIRE(model);
    auto image = book::ImageResource{0, 2, 1, {40, 255, 130, 96}};
    const auto resource = book::add_image(*model, std::move(image));
    REQUIRE(resource);
    const auto page = model->pages.front().id;
    REQUIRE(book::add_object(*model, page, {22, 26, 48, 24, -20}, book::Picture{*resource, 0.68}));
    REQUIRE(book::add_object(*model, page, {22, 16, 62, 16, 0}, book::Text{"Сборник\nSudoku", 5, 0}));
    const auto document = book::draw_document(*model, true);
    REQUIRE(document.pages.size() > model->pages.size());
#ifdef _WIN32
    const auto target = scratch.path / std::filesystem::path(u8"альбом.pdf");
    REQUIRE(book::export_pdf(document, target));
    const auto pdf = read(target);
    CHECK(pdf.find("/MediaBox [0 0 841.890 595.276]") != std::string::npos);
    CHECK(pdf.find("/Subtype /Image") != std::string::npos);
    CHECK(pdf.find("/SMask") != std::string::npos);
    CHECK(pdf.find("/ActualText <FEFF04210431043e0440043d0438043a000a005300750064006f006b0075>") != std::string::npos);
    CHECK(pdf.find(" c ") != std::string::npos);
    CHECK_FALSE(book::export_pdf({}, target));
    CHECK(read(target) == pdf);
    auto raster = book::rasterize(document.pages.front(), 594);
    REQUIRE(raster);
    CHECK(raster->height == 420);
    CHECK(raster->rgba.size() == 594 * 420 * 4);
    CHECK_FALSE(book::rasterize(document.pages.front(), 4096));
#endif
}

TEST_CASE("R4 image import rejects invalid files and returns independent grayscale pixels") {
#ifdef _WIN32
    const Scratch scratch;
    const auto image_path = scratch.path / "test.png";
    // RGBA 1×1: непрозрачный красный образец.
    constexpr unsigned char png[] = {
        137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,1,0,0,0,1,8,6,0,0,0,31,21,196,137,
        0,0,0,13,73,68,65,84,120,156,99,248,207,192,240,31,0,5,0,1,255,137,153,61,29,0,0,0,0,73,69,78,68,174,66,96,130
    };
    std::ofstream(image_path, std::ios::binary).write(reinterpret_cast<const char*>(png), sizeof(png));
    auto image = book::import_image(image_path);
    REQUIRE(image);
    CHECK(image->width == 1);
    CHECK(image->height == 1);
    CHECK(image->gray_alpha == std::vector<std::uint8_t>{77, 255});
    std::filesystem::remove(image_path);
    CHECK_FALSE(book::import_image(image_path));
    std::ofstream(image_path, std::ios::binary) << "PNG";
    CHECK_FALSE(book::import_image(image_path));
    CHECK(image->gray_alpha.size() == 2);
#endif
}

TEST_CASE("R5 selected range has correct sheet count and duplex copy boundary") {
    const auto one_sheet = book::plan_print(2, 1, 2, 1, true);
    REQUIRE(one_sheet);
    CHECK(one_sheet->sheets() == 1);
    CHECK_FALSE(one_sheet->pad_between_copies());
    const auto odd = book::plan_print(8, 3, 5, 2, true);
    REQUIRE(odd);
    CHECK(odd->first == 2);
    CHECK(odd->page_count == 3);
    CHECK(odd->sheets() == 4);
    CHECK(odd->pad_between_copies());
    const auto single = book::plan_print(8, 2, 4, 2, false);
    REQUIRE(single);
    CHECK(single->sheets() == 6);
    CHECK_FALSE(single->pad_between_copies());
    CHECK_FALSE(book::plan_print(8, 0, 3, 1, false));
    CHECK_FALSE(book::plan_print(8, 5, 4, 1, false));
    CHECK_FALSE(book::plan_print(8, 1, 9, 1, false));
    CHECK_FALSE(book::plan_print(8, 1, 8, 0, false));
}

TEST_CASE("R5 large-format multi-page PDF and grayscale decoration thumbnails") {
#ifdef _WIN32
    const Scratch scratch;
    for (const auto format : {Format::Large, Format::ExtraLarge}) {
        const auto model = book::make_quick({2, 2, Difficulty::Easy, book::Style::Magazine,
                                            book::Orientation::Portrait, 16541, format});
        REQUIRE(model);
        const auto document = book::draw_document(*model, true);
        REQUIRE(document.pages.size() > 2);
        const auto path = scratch.path / (std::to_string(side(format)) + ".pdf");
        REQUIRE(book::export_pdf(document, path));
        const auto pdf = read(path);
        CHECK(pdf.find("/Count " + std::to_string(document.pages.size())) != std::string::npos);
        CHECK(pdf.find("/ActualText <FEFF00310030>") != std::string::npos);
        CHECK(pdf.find("/ActualText <FEFF00310031>") != std::string::npos);
    }
    for (int index = 0; index <= static_cast<int>(book::Decor::Circuit); ++index) {
        const auto icon = book::rasterize(book::draw_decoration_sample(static_cast<book::Decor>(index)), 44);
        REQUIRE(icon);
        CHECK(icon->height == 44);
        CHECK(icon->width == 44);
        CHECK(std::ranges::any_of(icon->rgba, [](auto value) { return value < 128; }));
    }
#endif
}

#ifdef _WIN32
TEST_CASE("print glyph outlines are centered in their physical boxes") {
    const Scratch scratch;
    book::InkPage page{{210, 297}, {}};
    page.drawings.emplace_back(book::InkText{"1", {14, 8}, 48, 16, 0, 0,
        book::Typeface::Serif, book::Alignment::Center, 30, true});
    page.drawings.emplace_back(book::InkText{"16", {76, 57}, 52, 16, 0, 0,
        book::Typeface::Sans, book::Alignment::Center, 34, true});
    const auto image = book::rasterize(page, 840);
    REQUIRE(image);
    const auto check_center = [&](int left, int top, int width, int height) {
        int min_x = left + width, max_x = left, min_y = top + height, max_y = top;
        for (int y = top; y < top + height; ++y) {
            for (int x = left; x < left + width; ++x) {
                const auto pixel = (y * image->width + x) * 4;
                if (image->rgba[pixel] < 100) {
                    min_x = std::min(min_x, x);
                    max_x = std::max(max_x, x);
                    min_y = std::min(min_y, y);
                    max_y = std::max(max_y, y);
                }
            }
        }
        REQUIRE(max_x > min_x);
        REQUIRE(max_y > min_y);
        CHECK(std::abs((min_x + max_x + 1) / 2.0 - (left + width / 2.0)) <= 2.0);
        CHECK(std::abs((min_y + max_y + 1) / 2.0 - (top + height / 2.0)) <= 2.0);
    };
    check_center(56, 32, 192, 120);
    check_center(304, 228, 208, 136);
    const auto target = scratch.path / "centered.pdf";
    REQUIRE(book::export_pdf({{page}}, target));
    const auto pdf = read(target);
    CHECK(pdf.find("/ActualText <FEFF0031>") != std::string::npos);
    CHECK(pdf.find("/ActualText <FEFF00310036>") != std::string::npos);
    CHECK(pdf.find("/Subtype /Image") == std::string::npos);
}
#endif
