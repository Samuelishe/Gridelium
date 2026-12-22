#pragma once

#include "core/book.hpp"

#include <cstdint>
#include <expected>
#include <filesystem>
#include <string_view>
#include <system_error>
#include <vector>

namespace gridelium::book {

struct PageBitmap {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgba;
};

enum class PrintResult { Printed, Canceled, WrongPaper };

std::expected<PageBitmap, std::error_code> rasterize(const InkPage& page, int width);
std::expected<ImageResource, std::error_code> import_image(const std::filesystem::path& path);
std::expected<void, std::error_code> export_pdf(const InkDocument& document, const std::filesystem::path& path);
std::expected<PrintResult, std::error_code> print(const InkDocument& document, std::uintptr_t owner,
                                                std::wstring_view crop_confirmation);

} // namespace gridelium::book
