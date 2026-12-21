#include "printing.hpp"

#include "file_io.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <locale>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#endif

namespace gridelium {
namespace {

constexpr double points_per_mm = 72.0 / 25.4;
constexpr double a4_width_mm = 210.0;
constexpr double a4_height_mm = 297.0;

// У каждой цифры собственный штриховой контур на сетке 7×10.
// Один и тот же контур используется в предпросмотре, PDF и GDI.
constexpr std::array<std::string_view, 10> digits = {
    "",
    "12 30 39 / 19 59",
    "02 10 50 62 63 08 09 69",
    "01 10 50 61 63 54 34 / 54 65 68 59 19 08",
    "59 50 06 66",
    "60 10 04 44 65 68 59 19 08",
    "50 30 11 04 07 19 59 67 65 54 24 05",
    "00 60 29",
    "10 50 61 63 54 14 03 01 10 / 14 05 08 19 59 68 65 54 14",
    "65 44 14 03 01 10 50 61 65 58 39 19"
};

void draw_digit(PrintPage& page, int digit, double center_x, double center_y, double height) {
    if (digit < 1 || digit > 9) {
        return;
    }
    const auto encoded = digits[static_cast<std::size_t>(digit)];
    const double step = height / 9.0;
    const double origin_x = center_x - 3.0 * step;
    const double origin_y = center_y - 4.5 * step;
    std::optional<std::pair<double, double>> previous;
    for (std::size_t i = 0; i < encoded.size(); ++i) {
        if (encoded[i] == '/') {
            previous.reset();
        }
        if (encoded[i] < '0' || encoded[i] > '9') {
            continue;
        }
        const double x = origin_x + static_cast<double>(encoded[i] - '0') * step;
        const double y = origin_y + static_cast<double>(encoded[++i] - '0') * step;
        if (previous) {
            page.strokes.push_back({previous->first, previous->second, x, y, height * 0.09});
        }
        previous = {x, y};
    }
}

PrintPage draw_page(const Grid& grid, double size_mm, double top_mm) {
    PrintPage page{a4_width_mm, a4_height_mm, {}};
    const double left_mm = (page.width_mm - size_mm) / 2.0;
    const double step_mm = size_mm / 9.0;
    for (int line = 0; line <= 9; ++line) {
        const double x = left_mm + line * step_mm;
        const double y = top_mm + line * step_mm;
        const double width_mm = line % 3 == 0 ? 0.7 : 0.24;
        page.strokes.push_back({x, top_mm, x, top_mm + size_mm, width_mm});
        page.strokes.push_back({left_mm, y, left_mm + size_mm, y, width_mm});
    }
    for (std::size_t cell = 0; cell < grid.size(); ++cell) {
        const double x = left_mm + (static_cast<double>(cell % 9) + 0.5) * step_mm;
        const double y = top_mm + (static_cast<double>(cell / 9) + 0.5) * step_mm;
        draw_digit(page, grid[cell], x, y, step_mm * 0.48);
    }
    return page;
}

bool valid_document(const PrintDocument& document) {
    if (document.pages.empty() || document.pages.size() > 2) {
        return false;
    }
    for (const auto& page : document.pages) {
        if (page.width_mm != a4_width_mm || page.height_mm != a4_height_mm || page.strokes.empty()) {
            return false;
        }
        const auto in_bounds = [](double position, double edge) {
            return position >= 0.0 && position <= edge;
        };
        for (const auto& stroke : page.strokes) {
            if (!in_bounds(stroke.x1_mm, page.width_mm) || !in_bounds(stroke.x2_mm, page.width_mm)
                || !in_bounds(stroke.y1_mm, page.height_mm) || !in_bounds(stroke.y2_mm, page.height_mm)
                || !(stroke.width_mm > 0.0 && stroke.width_mm <= 5.0)) {
                return false;
            }
        }
    }
    return true;
}

std::string pdf_stream(const PrintPage& page) {
    const auto points_from_bottom = [&](double y_mm) {
        return (page.height_mm - y_mm) * points_per_mm;
    };
    std::ostringstream output;
    output.imbue(std::locale::classic());
    output << std::fixed << std::setprecision(3) << "0 G\n1 J\n";
    for (const auto& stroke : page.strokes) {
        output << stroke.width_mm * points_per_mm << " w "
               << stroke.x1_mm * points_per_mm << ' ' << points_from_bottom(stroke.y1_mm) << " m "
               << stroke.x2_mm * points_per_mm << ' ' << points_from_bottom(stroke.y2_mm) << " l S\n";
    }
    return output.str();
}

#ifdef _WIN32
std::error_code windows_error(DWORD code = GetLastError()) {
    return code ? std::error_code(static_cast<int>(code), std::system_category())
                : std::make_error_code(std::errc::io_error);
}

struct PrinterDialog {
    PRINTDLGW dialog{};
    ~PrinterDialog()
    {
        if (dialog.hDC) {
            DeleteDC(dialog.hDC);
        }
        if (dialog.hDevMode) {
            GlobalFree(dialog.hDevMode);
        }
        if (dialog.hDevNames) {
            GlobalFree(dialog.hDevNames);
        }
    }
};

struct PrintJob {
    HDC dc;
    bool committed = false;
    ~PrintJob()
    {
        if (!committed) {
            AbortDoc(dc);
        }
    }
};

struct PenCloser {
    void operator()(HPEN pen) const { DeleteObject(pen); }
};

UINT_PTR CALLBACK activate_print_dialog(HWND dialog, UINT message, WPARAM, LPARAM) {
    if (message == WM_INITDIALOG) {
        SetForegroundWindow(dialog);
    }
    return 0;
}

bool set_a4_portrait(PRINTDLGW& dialog) {
    if (dialog.hDevMode) {
        const auto mode = static_cast<DEVMODEW*>(GlobalLock(dialog.hDevMode));
        if (mode) {
            mode->dmFields &= ~(DM_PAPERLENGTH | DM_PAPERWIDTH);
            mode->dmFields |= DM_PAPERSIZE | DM_ORIENTATION;
            mode->dmPaperSize = DMPAPER_A4;
            mode->dmOrientation = DMORIENT_PORTRAIT;
            const auto configured = ResetDCW(dialog.hDC, mode);
            GlobalUnlock(dialog.hDevMode);
            if (configured) {
                dialog.hDC = configured;
            }
        }
    }

    const int dpi_x = GetDeviceCaps(dialog.hDC, LOGPIXELSX);
    const int dpi_y = GetDeviceCaps(dialog.hDC, LOGPIXELSY);
    if (dpi_x <= 0 || dpi_y <= 0) {
        return false;
    }
    const double paper_width_mm = GetDeviceCaps(dialog.hDC, PHYSICALWIDTH) * 25.4 / dpi_x;
    const double paper_height_mm = GetDeviceCaps(dialog.hDC, PHYSICALHEIGHT) * 25.4 / dpi_y;
    // Никакого тихого масштабирования на Letter и другие форматы.
    return std::abs(paper_width_mm - a4_width_mm) < 3.0
        && std::abs(paper_height_mm - a4_height_mm) < 3.0;
}

bool render_page(HDC dc, const PrintPage& page) {
    const double scale_x = GetDeviceCaps(dc, LOGPIXELSX) / 25.4;
    const double scale_y = GetDeviceCaps(dc, LOGPIXELSY) / 25.4;
    const int offset_x = GetDeviceCaps(dc, PHYSICALOFFSETX);
    const int offset_y = GetDeviceCaps(dc, PHYSICALOFFSETY);
    const int right_edge = GetDeviceCaps(dc, HORZRES);
    const int bottom_edge = GetDeviceCaps(dc, VERTRES);
    const LOGBRUSH black{BS_SOLID, RGB(0, 0, 0), 0};
    const auto device_x = [&](double millimeters) {
        return static_cast<LONG>(std::lround(millimeters * scale_x)) - offset_x;
    };
    const auto device_y = [&](double millimeters) {
        return static_cast<LONG>(std::lround(millimeters * scale_y)) - offset_y;
    };
    for (const auto& stroke : page.strokes) {
        const POINT points[] = {
            {device_x(stroke.x1_mm), device_y(stroke.y1_mm)},
            {device_x(stroke.x2_mm), device_y(stroke.y2_mm)}
        };
        for (const auto point : points) {
            if (point.x < 0 || point.x >= right_edge || point.y < 0 || point.y >= bottom_edge) {
                SetLastError(ERROR_INVALID_FORM_SIZE);
                return false;
            }
        }
        const auto pixels = static_cast<DWORD>(std::max(1L, std::lround(stroke.width_mm * scale_x)));
        const std::unique_ptr<std::remove_pointer_t<HPEN>, PenCloser> pen(
            ExtCreatePen(PS_GEOMETRIC | PS_SOLID | PS_ENDCAP_ROUND, pixels, &black, 0, nullptr));
        if (!pen) {
            return false;
        }
        const auto old_pen = SelectObject(dc, pen.get());
        if (!old_pen || old_pen == HGDI_ERROR) {
            return false;
        }
        const bool drawn = Polyline(dc, points, 2) != 0;
        SelectObject(dc, old_pen);
        if (!drawn) {
            return false;
        }
    }
    return true;
}
#endif

}  // namespace

PrintDocument make_print_document(const Puzzle& puzzle, bool include_answer) {
    PrintDocument result;
    if (!valid_solution(puzzle.solution)) {
        return result;
    }
    for (std::size_t cell = 0; cell < puzzle.givens.size(); ++cell) {
        if (puzzle.givens[cell] != 0 && puzzle.givens[cell] != puzzle.solution[cell]) {
            return result;
        }
    }
    result.pages.push_back(draw_page(puzzle.givens, 162.0, 57.0));
    if (include_answer) {
        result.pages.push_back(draw_page(puzzle.solution, 90.0, 57.0));
    }
    return result;
}

std::expected<void, std::error_code> export_pdf(const PrintDocument& document, const std::filesystem::path& path) {
    if (!valid_document(document) || path.empty()) {
        return std::unexpected(std::make_error_code(std::errc::invalid_argument));
    }
    std::ostringstream output;
    output.imbue(std::locale::classic());
    output << "%PDF-1.4\n%\xe2\xe3\xcf\xd3\n";
    std::vector<std::streamoff> offsets{0};
    const auto begin_object = [&]() {
        const auto index = offsets.size();
        offsets.push_back(output.tellp());
        output << index << " 0 obj\n";
    };

    begin_object();
    output << "<< /Type /Catalog /Pages 2 0 R >>\nendobj\n";
    begin_object();
    output << "<< /Type /Pages /Count " << document.pages.size() << " /Kids [";
    for (std::size_t index = 0; index < document.pages.size(); ++index) {
        output << 3 + 2 * index << " 0 R ";
    }
    output << "] >>\nendobj\n";

    for (const auto& page : document.pages) {
        const auto content = pdf_stream(page);
        begin_object();
        output << "<< /Type /Page /Parent 2 0 R /Resources << >> /MediaBox [0 0 "
               << std::fixed << std::setprecision(3) << page.width_mm * points_per_mm << ' '
               << page.height_mm * points_per_mm << "] /Contents " << offsets.size()
               << " 0 R >>\nendobj\n";
        begin_object();
        output << "<< /Length " << content.size() << " >>\nstream\n" << content << "endstream\nendobj\n";
    }

    const std::streamoff xref = output.tellp();
    output << "xref\n0 " << offsets.size() << "\n0000000000 65535 f \n";
    for (std::size_t index = 1; index < offsets.size(); ++index) {
        output << std::setw(10) << std::setfill('0') << offsets[index] << " 00000 n \n";
    }
    output << "trailer\n<< /Size " << offsets.size() << " /Root 1 0 R >>\nstartxref\n" << xref << "\n%%EOF\n";
    return platform::atomic_write(path, output.str());
}

std::expected<bool, std::error_code> print_document(const PrintDocument& document, std::uintptr_t owner_window) {
    if (!valid_document(document)) {
        return std::unexpected(std::make_error_code(std::errc::invalid_argument));
    }
#ifdef _WIN32
    PrinterDialog resources;
    auto& dialog = resources.dialog;
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = reinterpret_cast<HWND>(owner_window);
    dialog.Flags = PD_RETURNDC | PD_USEDEVMODECOPIESANDCOLLATE | PD_NOSELECTION | PD_NOPAGENUMS
                 | PD_DISABLEPRINTTOFILE | PD_ENABLEPRINTHOOK;
    dialog.lpfnPrintHook = activate_print_dialog;
    dialog.nMinPage = 1;
    dialog.nMaxPage = static_cast<WORD>(document.pages.size());
    dialog.nCopies = 1;
    if (!PrintDlgW(&dialog)) {
        const auto error = CommDlgExtendedError();
        if (error) {
            return std::unexpected(windows_error(error));
        }
        return false;
    }
    if (!dialog.hDC || !set_a4_portrait(dialog)) {
        return std::unexpected(windows_error(ERROR_INVALID_FORM_SIZE));
    }
    const DOCINFOW description{sizeof(DOCINFOW), L"Gridelium - Sudoku", nullptr, nullptr, 0};
    if (StartDocW(dialog.hDC, &description) <= 0) {
        return std::unexpected(windows_error());
    }
    PrintJob job{dialog.hDC};
    for (const auto& page : document.pages) {
        if (StartPage(dialog.hDC) <= 0 || !render_page(dialog.hDC, page) || EndPage(dialog.hDC) <= 0) {
            return std::unexpected(windows_error());
        }
    }
    if (EndDoc(dialog.hDC) <= 0) {
        return std::unexpected(windows_error());
    }
    job.committed = true;
    return true;
#else
    (void)owner_window;
    return std::unexpected(std::make_error_code(std::errc::operation_not_supported));
#endif
}

}  // namespace gridelium
