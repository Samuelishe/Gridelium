#pragma once

#include "core/book.hpp"

#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <string_view>
#include <system_error>
#include <vector>

namespace gridelium::book {

struct PageBitmap {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgba;
};

enum class PrintResult { Printed, Canceled, WrongPaper, UnsupportedDuplex };
enum class Sides { Driver, One, LongEdge, ShortEdge };

struct PrintPlan {
    std::size_t first;
    std::size_t page_count;
    std::size_t copies;
    bool duplex;

    [[nodiscard]] std::size_t sheets() const;
    [[nodiscard]] bool pad_between_copies() const;
};

// Диапазон здесь имеет ту же нумерацию, что и системный диалог.
[[nodiscard]] std::optional<PrintPlan> plan_print(std::size_t document_pages, std::size_t from,
                                               std::size_t to, std::size_t copies, bool duplex);

std::expected<PageBitmap, std::error_code> rasterize(const InkPage& page, int width);
std::expected<ImageResource, std::error_code> import_image(const std::filesystem::path& path);
std::expected<void, std::error_code> export_pdf(const InkDocument& document, const std::filesystem::path& path);
std::expected<PrintResult, std::error_code> print(const InkDocument& document, std::uintptr_t owner,
                                                std::wstring_view crop_confirmation,
                                                Sides sides = Sides::Driver,
                                                std::wstring_view job_confirmation = {});

} // namespace gridelium::book
