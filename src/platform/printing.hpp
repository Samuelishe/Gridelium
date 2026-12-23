#pragma once

#include "core/book.hpp"

#include <cstdint>
#include <expected>
#include <filesystem>
#include <system_error>
#include <vector>

namespace gridelium {

struct PrintStroke {
    double x1_mm;
    double y1_mm;
    double x2_mm;
    double y2_mm;
    double width_mm;
};

struct PrintPage {
    double width_mm = 210;
    double height_mm = 297;
    std::vector<PrintStroke> strokes;
    std::vector<book::Ink> drawings;
};

struct PrintDocument {
    std::vector<PrintPage> pages;
};

PrintDocument make_print_document(const Puzzle& puzzle, bool include_answer);
std::expected<void, std::error_code> export_pdf(const PrintDocument& document, const std::filesystem::path& path);
std::expected<bool, std::error_code> print_document(const PrintDocument& document, std::uintptr_t owner_window = 0);

}  // namespace gridelium
