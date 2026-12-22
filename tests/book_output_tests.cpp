#include <doctest/doctest.h>

#include "platform/book_output.hpp"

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
