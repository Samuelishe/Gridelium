#include "book_output.hpp"

#include "file_io.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <locale>
#include <map>
#include <memory>
#include <numbers>
#include <sstream>
#include <span>
#include <string>
#include <type_traits>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#include <commdlg.h>
#include <propidl.h>
#include <gdiplus.h>
#include <wincodec.h>
#include <winspool.h>
#endif

namespace gridelium::book {
namespace {

constexpr double points_per_mm = 72.0 / 25.4;

std::unexpected<std::error_code> fail(std::errc reason) {
    return std::unexpected(std::make_error_code(reason));
}

bool valid_page_size(PageSize size) {
    return size == PageSize{210, 297} || size == PageSize{297, 210};
}

bool valid_document(const InkDocument& doc) {
    return !doc.pages.empty() && doc.pages.size() <= limits::pages * (limits::puzzles_per_page + 1)
        && std::ranges::all_of(doc.pages, [](const auto& page) { return valid_page_size(page.size); });
}

struct CurvePoint {
    enum class Kind { Move, Line, Cubic };
    Point position;
    Kind kind;
    bool close;
};

std::array<Point, 4> text_bounds(const InkText& text) {
    const double angle = text.angle_deg * std::numbers::pi_v<double> / 180;
    const double cosine = std::cos(angle);
    const double sine = std::sin(angle);
    const Point x{text.width_mm * cosine, text.width_mm * sine};
    const Point y{-text.height_mm * sine, text.height_mm * cosine};
    const auto origin = text.origin;
    return {origin, Point{origin.x + x.x, origin.y + x.y}, Point{origin.x + x.x + y.x, origin.y + x.y + y.y},
            Point{origin.x + y.x, origin.y + y.y}};
}

#ifdef _WIN32
using namespace Gdiplus;

class GraphicsRuntime {
public:
    GraphicsRuntime() {
        GdiplusStartupInput options;
        if (GdiplusStartup(&token_, &options, nullptr) != Ok) {
            token_ = 0;
        }
    }
    ~GraphicsRuntime() { if (token_) GdiplusShutdown(token_); }
    bool available() const { return token_ != 0; }
private:
    ULONG_PTR token_ = 0;
};

std::error_code windows_error(DWORD code = GetLastError()) {
    return code ? std::error_code(static_cast<int>(code), std::system_category())
                : std::make_error_code(std::errc::io_error);
}

std::wstring wide_text(std::string_view text) {
    if (text.empty()) return {};
    const auto count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (count <= 0) return {};
    std::wstring result(static_cast<std::size_t>(count), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), result.data(), count);
    return result;
}

const wchar_t* family_name(Typeface typeface) {
    switch (typeface) {
    case Typeface::Serif: return L"Times New Roman";
    case Typeface::Mono: return L"Consolas";
    default: return L"Arial";
    }
}

std::unique_ptr<GraphicsPath> shape_text(const InkText& text) {
    const auto wide = wide_text(text.text);
    auto result = std::make_unique<GraphicsPath>(FillModeWinding);
    if (wide.empty()) return result;
    FontFamily requested(family_name(text.typeface));
    FontFamily fallback(L"Tahoma");
    const auto* family = requested.IsAvailable() ? &requested : &fallback;
    if (!family->IsAvailable()) return {};
    // MinGW кэширует GenericTypographic за пределами одного сеанса GDI+.
    const StringFormat format(StringFormatFlagsNoWrap | StringFormatFlagsNoClip | StringFormatFlagsNoFitBlackBox);
    constexpr REAL reference_em = 128;
    const auto scale = static_cast<REAL>(text.size_mm) / reference_em;
    std::size_t start = 0;
    REAL y = 0;
    do {
        auto end = wide.find(L'\n', start);
        if (end == std::wstring::npos) end = wide.size();
        auto count = end - start;
        if (count > 0 && wide[start + count - 1] == L'\r') --count;
        if (count > 0) {
            GraphicsPath line(FillModeWinding);
            const auto shaped = line.AddString(wide.data() + start, static_cast<int>(count), family, FontStyleRegular,
                                               reference_em, PointF{}, &format);
            if (shaped != Ok) return {};
            if (line.GetPointCount() > 0) {
                RectF bounds;
                if (line.GetBounds(&bounds) != Ok) return {};
                const auto width = static_cast<REAL>(text.width_mm);
                const auto height = static_cast<REAL>(text.height_mm);
                REAL glyph_scale = scale;
                REAL vertical = y;
                if (text.center_vertically && bounds.Width > 0 && bounds.Height > 0 && width > 0 && height > 0) {
                    glyph_scale = std::min({scale, width / bounds.Width, height / bounds.Height});
                    vertical = (height - bounds.Height * glyph_scale) / 2;
                }
                const auto gap = width - bounds.Width * glyph_scale;
                const REAL aligned = text.alignment == Alignment::Right ? gap : text.alignment == Alignment::Center ? gap / 2 : 0;
                Matrix placement(glyph_scale, 0, 0, glyph_scale,
                                 aligned - bounds.X * glyph_scale, vertical - bounds.Y * glyph_scale);
                if (line.Transform(&placement) != Ok || result->AddPath(&line, FALSE) != Ok) return {};
            }
        }
        y += static_cast<REAL>(text.size_mm * 1.21);
        start = end + 1;
    } while (start <= wide.size());
    Matrix placement;
    placement.Rotate(static_cast<REAL>(text.angle_deg), MatrixOrderAppend);
    placement.Translate(static_cast<REAL>(text.origin.x), static_cast<REAL>(text.origin.y), MatrixOrderAppend);
    if (result->Transform(&placement) != Ok) return {};
    return result;
}

std::optional<std::vector<CurvePoint>> text_curves(const InkText& text) {
    const auto path = shape_text(text);
    if (!path) return std::nullopt;
    std::vector<CurvePoint> result;
    const auto count = path->GetPointCount();
    if (!count) return result;
    std::vector<PointF> points(static_cast<std::size_t>(count));
    std::vector<BYTE> types(points.size());
    if (path->GetPathPoints(points.data(), count) != Ok || path->GetPathTypes(types.data(), count) != Ok) return std::nullopt;
    result.reserve(points.size());
    for (std::size_t index = 0; index < points.size(); ++index) {
        const auto type = types[index] & PathPointTypePathTypeMask;
        const auto kind = type == PathPointTypeStart ? CurvePoint::Kind::Move
            : type == PathPointTypeBezier ? CurvePoint::Kind::Cubic : CurvePoint::Kind::Line;
        result.push_back({{points[index].X, points[index].Y}, kind, (types[index] & PathPointTypeCloseSubpath) != 0});
    }
    return result;
}

Color gray_color(double gray, double opacity = 1) {
    const auto channel = static_cast<BYTE>(std::lround(std::clamp(gray, 0.0, 1.0) * 255));
    return Color(static_cast<BYTE>(std::lround(std::clamp(opacity, 0.0, 1.0) * 255)), channel, channel, channel);
}

PointF native_point(Point point) {
    return {static_cast<REAL>(point.x), static_cast<REAL>(point.y)};
}

bool paint(Graphics& graphics, const InkPath& ink) {
    GraphicsPath path(FillModeWinding);
    for (const auto& contour : ink.contours) {
        if (contour.points.size() < 2) continue;
        std::vector<PointF> points;
        points.reserve(contour.points.size());
        for (const auto point : contour.points) points.push_back(native_point(point));
        path.StartFigure();
        if (path.AddLines(points.data(), static_cast<int>(points.size())) != Ok) return false;
        if (contour.closed) path.CloseFigure();
    }
    if (ink.fill) {
        const SolidBrush brush(gray_color(*ink.fill));
        if (graphics.FillPath(&brush, &path) != Ok) return false;
    }
    if (ink.stroke) {
        Pen pen(gray_color(*ink.stroke), static_cast<REAL>(ink.stroke_mm));
        pen.SetLineJoin(LineJoinRound);
        pen.SetStartCap(LineCapRound);
        pen.SetEndCap(LineCapRound);
        if (graphics.DrawPath(&pen, &path) != Ok) return false;
    }
    return true;
}

bool paint(Graphics& graphics, const InkText& text) {
    const auto path = shape_text(text);
    const SolidBrush brush(gray_color(text.gray));
    if (!path || path->GetPointCount() == 0) return path != nullptr;
    if (text.height_mm <= 0 || text.width_mm <= 0) return graphics.FillPath(&brush, path.get()) == Ok;
    const auto corners = text_bounds(text);
    const PointF points[] = {native_point(corners[0]), native_point(corners[1]), native_point(corners[2]), native_point(corners[3])};
    const auto previous = graphics.Save();
    GraphicsPath clip;
    const bool drawn = clip.AddPolygon(points, 4) == Ok && graphics.SetClip(&clip, CombineModeIntersect) == Ok
        && graphics.FillPath(&brush, path.get()) == Ok;
    graphics.Restore(previous);
    return drawn;
}

bool paint(Graphics& graphics, const InkImage& image) {
    if (!image.resource || !valid_image(*image.resource)) return false;
    const auto& source = *image.resource;
    std::vector<BYTE> pixels(source.gray_alpha.size() * 2);
    for (std::size_t pixel = 0; pixel < source.gray_alpha.size() / 2; ++pixel) {
        const auto value = source.gray_alpha[2 * pixel];
        std::fill_n(pixels.data() + 4 * pixel, 3, value);
        pixels[4 * pixel + 3] = static_cast<BYTE>(std::lround(source.gray_alpha[2 * pixel + 1] * image.opacity));
    }
    Bitmap bitmap(source.width, source.height, source.width * 4, PixelFormat32bppARGB, pixels.data());
    const PointF points[] = {native_point(image.corners[0]), native_point(image.corners[1]), native_point(image.corners[3])};
    return bitmap.GetLastStatus() == Ok && graphics.DrawImage(&bitmap, points, 3) == Ok;
}

bool paint_page(Graphics& graphics, const InkPage& page) {
    graphics.SetSmoothingMode(SmoothingModeAntiAlias);
    graphics.SetInterpolationMode(InterpolationModeHighQualityBicubic);
    graphics.SetClip(RectF(0, 0, static_cast<REAL>(page.size.width_mm), static_cast<REAL>(page.size.height_mm)));
    for (const auto& ink : page.drawings) {
        if (!std::visit([&](const auto& item) { return paint(graphics, item); }, ink)) return false;
    }
    return true;
}

struct ComApartment {
    HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ~ComApartment() { if (SUCCEEDED(result)) CoUninitialize(); }
    bool available() const { return SUCCEEDED(result) || result == RPC_E_CHANGED_MODE; }
};

struct ComRelease {
    void operator()(IUnknown* value) const { if (value) value->Release(); }
};

struct PrinterDialog {
    PRINTDLGW value{};
    ~PrinterDialog() {
        if (value.hDC) DeleteDC(value.hDC);
        if (value.hDevMode) GlobalFree(value.hDevMode);
        if (value.hDevNames) GlobalFree(value.hDevNames);
    }
};

struct PrintJob {
    HDC dc;
    bool committed = false;
    ~PrintJob() { if (!committed) AbortDoc(dc); }
};

UINT_PTR CALLBACK activate_print_dialog(HWND dialog, UINT message, WPARAM, LPARAM) {
    if (message == WM_INITDIALOG) SetForegroundWindow(dialog);
    return 0;
}

struct PrintableArea {
    double scale_x;
    double scale_y;
    int offset_x;
    int offset_y;
    int pixels_x;
    int pixels_y;
};

struct LockedGlobal {
    HGLOBAL handle;
    void* data = GlobalLock(handle);
    ~LockedGlobal() { if (data) GlobalUnlock(handle); }
};

struct PrinterHandle {
    HANDLE value = nullptr;
    ~PrinterHandle() { if (value) ClosePrinter(value); }
};

std::expected<bool, PrintResult> configure_printer(PRINTDLGW& dialog, PageSize size, Sides sides) {
    const LockedGlobal mode_lock{dialog.hDevMode};
    const LockedGlobal names_lock{dialog.hDevNames};
    auto* mode = static_cast<DEVMODEW*>(mode_lock.data);
    const auto* names = static_cast<const DEVNAMES*>(names_lock.data);
    if (!mode || !names) {
        return std::unexpected(PrintResult::WrongPaper);
    }
    const auto* base = reinterpret_cast<const wchar_t*>(names);
    const auto* device = base + names->wDeviceOffset;
    const auto* port = base + names->wOutputOffset;
    auto printer_name = std::wstring(device);
    PrinterHandle printer;
    if (!OpenPrinterW(printer_name.data(), &printer.value, nullptr)) {
        return std::unexpected(PrintResult::WrongPaper);
    }
    const bool request_duplex = sides == Sides::LongEdge || sides == Sides::ShortEdge;
    if (request_duplex && DeviceCapabilitiesW(device, port, DC_DUPLEX, nullptr, mode) != 1) {
        return std::unexpected(PrintResult::UnsupportedDuplex);
    }
    mode->dmFields &= ~(DM_PAPERLENGTH | DM_PAPERWIDTH);
    mode->dmFields |= DM_PAPERSIZE | DM_ORIENTATION;
    mode->dmPaperSize = DMPAPER_A4;
    mode->dmOrientation = size.width_mm > size.height_mm ? DMORIENT_LANDSCAPE : DMORIENT_PORTRAIT;
    if (mode->dmFields & DM_COPIES) {
        mode->dmCopies = 1;
    }
    if (mode->dmFields & DM_COLLATE) {
        mode->dmCollate = DMCOLLATE_FALSE;
    }
    if (request_duplex) {
        mode->dmFields |= DM_DUPLEX;
        mode->dmDuplex = sides == Sides::LongEdge ? DMDUP_VERTICAL : DMDUP_HORIZONTAL;
    } else if (sides == Sides::One && (mode->dmFields & DM_DUPLEX)) {
        mode->dmDuplex = DMDUP_SIMPLEX;
    }
    const auto expected_duplex = mode->dmDuplex;
    if (DocumentPropertiesW(dialog.hwndOwner, printer.value, printer_name.data(), mode, mode,
                            DM_IN_BUFFER | DM_OUT_BUFFER) != IDOK) {
        return std::unexpected(PrintResult::WrongPaper);
    }
    const auto duplex = (mode->dmFields & DM_DUPLEX) && mode->dmDuplex != DMDUP_SIMPLEX;
    if ((request_duplex && (!duplex || mode->dmDuplex != expected_duplex)) || (sides == Sides::One && duplex)) {
        return std::unexpected(PrintResult::UnsupportedDuplex);
    }
    dialog.hDC = CreateDCW(L"WINSPOOL", device, nullptr, mode);
    if (!dialog.hDC || ((mode->dmFields & DM_COPIES) && mode->dmCopies > 1)) {
        return std::unexpected(PrintResult::WrongPaper);
    }
    return duplex;
}

std::optional<PrintableArea> printable_area(HDC dc, PageSize size) {
    const double sx = GetDeviceCaps(dc, LOGPIXELSX) / 25.4;
    const double sy = GetDeviceCaps(dc, LOGPIXELSY) / 25.4;
    if (sx <= 0 || sy <= 0 || std::abs(GetDeviceCaps(dc, PHYSICALWIDTH) / sx - size.width_mm) > 2
        || std::abs(GetDeviceCaps(dc, PHYSICALHEIGHT) / sy - size.height_mm) > 2) return std::nullopt;
    return PrintableArea{sx, sy, GetDeviceCaps(dc, PHYSICALOFFSETX), GetDeviceCaps(dc, PHYSICALOFFSETY),
                         GetDeviceCaps(dc, HORZRES), GetDeviceCaps(dc, VERTRES)};
}

bool crops_ink(const InkPage& page, const PrintableArea& area) {
    const auto outside = [&](Point point, double radius = 0) {
        return (point.x - radius) * area.scale_x < area.offset_x || (point.y - radius) * area.scale_y < area.offset_y
            || (point.x + radius) * area.scale_x > area.offset_x + area.pixels_x
            || (point.y + radius) * area.scale_y > area.offset_y + area.pixels_y;
    };
    for (const auto& ink : page.drawings) {
        if (const auto* path = std::get_if<InkPath>(&ink)) {
            if ((!path->stroke || *path->stroke >= 1) && (!path->fill || *path->fill >= 1)) continue;
            for (const auto& contour : path->contours) {
                for (auto point : contour.points) if (outside(point, path->stroke ? path->stroke_mm / 2 : 0)) return true;
            }
        } else if (const auto* image = std::get_if<InkImage>(&ink)) {
            for (auto point : image->corners) if (outside(point)) return true;
        } else if (auto path = shape_text(std::get<InkText>(ink)); path && path->GetPointCount() > 0) {
            RectF rect;
            if (path->GetBounds(&rect) == Ok && (outside({rect.X, rect.Y}) || outside({rect.GetRight(), rect.GetBottom()}))) return true;
        }
    }
    return false;
}
#else
std::optional<std::vector<CurvePoint>> text_curves(const InkText&) { return std::nullopt; }
#endif

std::ostringstream numbers() {
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::fixed << std::setprecision(3);
    return stream;
}

std::string stream_object(std::string dictionary, const std::string& bytes) {
    return "<< " + dictionary + " /Length " + std::to_string(bytes.size()) + " >>\nstream\n" + bytes + "\nendstream";
}

void pdf_point(std::ostringstream& out, Point point) {
    out << point.x << ' ' << point.y << ' ';
}

void pdf_path(std::ostringstream& out, const InkPath& path) {
    if (path.fill) out << *path.fill << " g\n";
    if (path.stroke) out << *path.stroke << " G " << path.stroke_mm << " w\n";
    for (const auto& contour : path.contours) {
        if (contour.points.size() < 2) continue;
        pdf_point(out, contour.points.front());
        out << "m ";
        for (std::size_t i = 1; i < contour.points.size(); ++i) {
            pdf_point(out, contour.points[i]);
            out << "l ";
        }
        if (contour.closed) out << "h ";
    }
    out << (path.fill && path.stroke ? "B\n" : path.fill ? "f\n" : path.stroke ? "S\n" : "n\n");
}

bool pdf_text(std::ostringstream& out, const InkText& text) {
    auto points = text_curves(text);
    if (!points) return false;
    if (points->empty()) return true;
    const bool clipped = text.height_mm > 0 && text.width_mm > 0;
    if (clipped) {
        const auto corners = text_bounds(text);
        out << "q ";
        pdf_point(out, corners[0]);
        out << "m ";
        for (std::size_t index = 1; index < corners.size(); ++index) {
            pdf_point(out, corners[index]);
            out << "l ";
        }
        out << "h W n\n";
    }
    out << text.gray << " g\n";
#ifdef _WIN32
    out << "/Span << /ActualText <FEFF" << std::hex << std::setfill('0');
    for (const auto unit : wide_text(text.text)) out << std::setw(4) << static_cast<std::uint16_t>(unit);
    out << std::dec << std::setfill(' ') << "> >> BDC\n";
#endif
    int curve_points = 0;
    for (const auto& point : *points) {
        pdf_point(out, point.position);
        if (point.kind == CurvePoint::Kind::Move) out << "m ";
        else if (point.kind == CurvePoint::Kind::Line) out << "l ";
        else if (++curve_points == 3) {
            out << "c ";
            curve_points = 0;
        }
        if (point.close) out << "h ";
    }
    out << "f\n";
#ifdef _WIN32
    out << "EMC\n";
#endif
    if (clipped) out << "Q\n";
    return true;
}

std::size_t pdf_image(std::vector<std::string>& objects, const ImageResource& image) {
    std::string bytes;
    std::string alpha;
    bytes.reserve(image.gray_alpha.size() / 2);
    alpha.reserve(image.gray_alpha.size() / 2);
    bool translucent = false;
    for (std::size_t pair = 0; pair < image.gray_alpha.size(); pair += 2) {
        bytes.push_back(static_cast<char>(image.gray_alpha[pair]));
        alpha.push_back(static_cast<char>(image.gray_alpha[pair + 1]));
        translucent |= image.gray_alpha[pair + 1] != 255;
    }
    const auto spec = "/Type /XObject /Subtype /Image /ColorSpace /DeviceGray /BitsPerComponent 8 /Width "
        + std::to_string(image.width) + " /Height " + std::to_string(image.height);
    std::string mask;
    if (translucent) {
        mask = " /SMask " + std::to_string(objects.size()) + " 0 R";
        objects.push_back(stream_object(spec, alpha));
    }
    const auto ref = objects.size();
    objects.push_back(stream_object(spec + " /Interpolate true" + mask, bytes));
    return ref;
}

} // namespace

std::expected<void, std::error_code> export_pdf(const InkDocument& document, const std::filesystem::path& path) {
    if (path.empty() || !valid_document(document)) return fail(std::errc::invalid_argument);
#ifdef _WIN32
    const GraphicsRuntime runtime;
    if (!runtime.available()) return fail(std::errc::operation_not_supported);
#endif
    std::vector<std::string> objects{"", "<< /Type /Catalog /Pages 2 0 R >>", ""};
    std::vector<std::size_t> pages;
    std::map<const ImageResource*, std::size_t> image_refs;
    std::map<int, std::size_t> opacity_refs;
    for (const auto& page : document.pages) {
        auto content = numbers();
        auto resources = numbers();
        std::map<std::size_t, std::size_t> page_images;
        std::map<int, std::size_t> page_opacity;
        const double height = page.size.height_mm * points_per_mm;
        const double width = page.size.width_mm * points_per_mm;
        content << "q\n0 0 " << width << ' ' << height << " re W n\n" << std::setprecision(9)
                << points_per_mm << " 0 0 " << -points_per_mm << " 0 " << height << " cm\n" << std::setprecision(3)
                << "1 J 1 j\n";
        for (const auto& ink : page.drawings) {
            if (const auto* shape = std::get_if<InkPath>(&ink)) {
                pdf_path(content, *shape);
            } else if (const auto* text = std::get_if<InkText>(&ink)) {
                if (!pdf_text(content, *text)) return fail(std::errc::io_error);
            } else {
                const auto& image = std::get<InkImage>(ink);
                if (!image.resource || !valid_image(*image.resource)) return fail(std::errc::invalid_argument);
                const auto [image_ref, added] = image_refs.try_emplace(image.resource.get(), 0);
                if (added) image_ref->second = pdf_image(objects, *image.resource);
                const auto ref = image_ref->second;
                page_images.try_emplace(ref, ref);
                const auto opacity = static_cast<int>(std::lround(image.opacity * 1000));
                const auto [opacity_ref, new_opacity] = opacity_refs.try_emplace(opacity, 0);
                if (new_opacity) {
                    auto dict = numbers();
                    dict << "<< /Type /ExtGState /ca " << opacity / 1000.0 << " >>";
                    opacity_ref->second = objects.size();
                    objects.push_back(dict.str());
                }
                page_opacity.try_emplace(opacity, opacity_ref->second);
                const auto& [tl, tr, br, bl] = image.corners;
                (void)br;
                content << "q /G" << opacity << " gs ";
                pdf_point(content, {tr.x - tl.x, tr.y - tl.y});
                pdf_point(content, {tl.x - bl.x, tl.y - bl.y});
                pdf_point(content, bl);
                content << "cm /I" << ref << " Do Q\n";
            }
        }
        content << "Q\n";
        resources << "<< /XObject << ";
        for (const auto& [name, ref] : page_images) resources << "/I" << name << ' ' << ref << " 0 R ";
        resources << ">> /ExtGState << ";
        for (const auto& [name, ref] : page_opacity) resources << "/G" << name << ' ' << ref << " 0 R ";
        resources << ">> >>";
        const auto contents = objects.size();
        objects.push_back(stream_object({}, content.str()));
        auto page_object = numbers();
        page_object << "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 " << width << ' ' << height
                    << "] /Resources " << resources.str() << " /Contents " << contents << " 0 R >>";
        pages.push_back(objects.size());
        objects.push_back(page_object.str());
    }
    auto index = numbers();
    index << "<< /Type /Pages /Count " << pages.size() << " /Kids [";
    for (auto page : pages) index << page << " 0 R ";
    index << "] >>";
    objects[2] = index.str();
    auto out = numbers();
    out << "%PDF-1.4\n%\xe2\xe3\xcf\xd3\n";
    std::vector<std::streamoff> offsets{0};
    for (std::size_t id = 1; id < objects.size(); ++id) {
        offsets.push_back(out.tellp());
        out << id << " 0 obj\n" << objects[id] << "\nendobj\n";
    }
    const auto xref = out.tellp();
    out << "xref\n0 " << offsets.size() << "\n0000000000 65535 f \n";
    for (std::size_t id = 1; id < offsets.size(); ++id) out << std::setw(10) << std::setfill('0') << offsets[id] << " 00000 n \n";
    out << "trailer\n<< /Size " << offsets.size() << " /Root 1 0 R >>\nstartxref\n" << xref << "\n%%EOF\n";
    return platform::atomic_write(path, out.str());
}

std::expected<PageBitmap, std::error_code> rasterize(const InkPage& page, int width) {
    if ((!valid_page_size(page.size) && page.size != decoration_sample_size) || width < 1 || width > 2048) {
        return fail(std::errc::invalid_argument);
    }
#ifdef _WIN32
    const GraphicsRuntime runtime;
    if (!runtime.available()) return fail(std::errc::operation_not_supported);
    const int height = static_cast<int>(std::lround(width * page.size.height_mm / page.size.width_mm));
    PageBitmap buffer{width, height, std::vector<std::uint8_t>(static_cast<std::size_t>(width) * height * 4)};
    {
        Bitmap bitmap(width, height, width * 4, PixelFormat32bppARGB, buffer.rgba.data());
        Graphics graphics(&bitmap);
        if (bitmap.GetLastStatus() != Ok || graphics.Clear(Color(255, 255, 255)) != Ok) return fail(std::errc::io_error);
        graphics.SetPageUnit(UnitPixel);
        graphics.ScaleTransform(static_cast<REAL>(width / page.size.width_mm), static_cast<REAL>(height / page.size.height_mm));
        if (!paint_page(graphics, page)) return fail(std::errc::io_error);
        graphics.Flush(FlushIntentionSync);
    }
    for (std::size_t pixel = 0; pixel < buffer.rgba.size(); pixel += 4) std::swap(buffer.rgba[pixel], buffer.rgba[pixel + 2]);
    return buffer;
#else
    return fail(std::errc::operation_not_supported);
#endif
}

std::expected<ImageResource, std::error_code> import_image(const std::filesystem::path& path) {
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error)) return fail(std::errc::invalid_argument);
    const auto size = std::filesystem::file_size(path, error);
    if (error) return std::unexpected(error);
    if (size == 0 || size > limits::import_bytes) return fail(std::errc::file_too_large);
#ifdef _WIN32
    ComApartment apartment;
    if (!apartment.available()) return fail(std::errc::operation_not_supported);
    IWICImagingFactory* raw_factory = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_IWICImagingFactory,
                                reinterpret_cast<void**>(&raw_factory)))) return fail(std::errc::operation_not_supported);
    const std::unique_ptr<IWICImagingFactory, ComRelease> factory(raw_factory);
    IWICBitmapDecoder* raw_decoder = nullptr;
    if (FAILED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand,
                                                  &raw_decoder))) return fail(std::errc::illegal_byte_sequence);
    const std::unique_ptr<IWICBitmapDecoder, ComRelease> decoder(raw_decoder);
    GUID container{};
    if (FAILED(decoder->GetContainerFormat(&container)) || (container != GUID_ContainerFormatPng
        && container != GUID_ContainerFormatJpeg)) return fail(std::errc::invalid_argument);
    IWICBitmapFrameDecode* raw_frame = nullptr;
    if (FAILED(decoder->GetFrame(0, &raw_frame))) return fail(std::errc::illegal_byte_sequence);
    const std::unique_ptr<IWICBitmapFrameDecode, ComRelease> frame(raw_frame);
    UINT width = 0;
    UINT height = 0;
    if (FAILED(frame->GetSize(&width, &height)) || width == 0 || height == 0) return fail(std::errc::illegal_byte_sequence);
    const auto pixels = static_cast<std::uint64_t>(width) * height;
    if (width > limits::image_side || height > limits::image_side || pixels > limits::image_pixels) return fail(std::errc::file_too_large);
    IWICFormatConverter* raw_converter = nullptr;
    if (FAILED(factory->CreateFormatConverter(&raw_converter))) return fail(std::errc::io_error);
    const std::unique_ptr<IWICFormatConverter, ComRelease> converter(raw_converter);
    if (FAILED(converter->Initialize(frame.get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone,
                                      nullptr, 0, WICBitmapPaletteTypeCustom))) return fail(std::errc::illegal_byte_sequence);
    std::vector<unsigned char> bgra(static_cast<std::size_t>(pixels) * 4);
    if (FAILED(converter->CopyPixels(nullptr, width * 4, static_cast<UINT>(bgra.size()), bgra.data())))
        return fail(std::errc::illegal_byte_sequence);
    ImageResource resource{0, width, height, std::vector<std::uint8_t>(static_cast<std::size_t>(pixels) * 2)};
    for (std::size_t pixel = 0; pixel < pixels; ++pixel) {
        const auto i = pixel * 4;
        resource.gray_alpha[pixel * 2] = static_cast<std::uint8_t>((29 * bgra[i] + 150 * bgra[i + 1] + 77 * bgra[i + 2] + 128) / 256);
        resource.gray_alpha[pixel * 2 + 1] = bgra[i + 3];
    }
    return resource;
#else
    return fail(std::errc::operation_not_supported);
#endif
}

std::size_t PrintPlan::sheets() const {
    return copies * (duplex ? (page_count + 1) / 2 : page_count);
}

bool PrintPlan::pad_between_copies() const {
    return duplex && page_count % 2 != 0;
}

std::optional<PrintPlan> plan_print(std::size_t document_pages, std::size_t from, std::size_t to,
                                   std::size_t copies, bool duplex) {
    if (from == 0 || to < from || to > document_pages || copies == 0 || copies > 9999) {
        return {};
    }
    return PrintPlan{from - 1, to - from + 1, copies, duplex};
}

std::expected<PrintResult, std::error_code> print(const InkDocument& document, std::uintptr_t owner,
                                                std::wstring_view crop_confirmation, Sides sides,
                                                std::wstring_view job_confirmation) {
    if (!valid_document(document)) return fail(std::errc::invalid_argument);
#ifdef _WIN32
    const GraphicsRuntime runtime;
    if (!runtime.available()) return fail(std::errc::operation_not_supported);
    PrinterDialog resources;
    auto& dialog = resources.value;
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = reinterpret_cast<HWND>(owner);
    dialog.Flags = PD_NOSELECTION | PD_DISABLEPRINTTOFILE | PD_ENABLEPRINTHOOK | PD_COLLATE;
    dialog.lpfnPrintHook = activate_print_dialog;
    dialog.nMinPage = 1;
    dialog.nMaxPage = static_cast<WORD>(document.pages.size());
    dialog.nFromPage = dialog.nMinPage;
    dialog.nToPage = dialog.nMaxPage;
    dialog.nCopies = 1;
    if (!PrintDlgW(&dialog)) {
        if (const auto error = CommDlgExtendedError()) return std::unexpected(windows_error(error));
        return PrintResult::Canceled;
    }
    const auto duplex = configure_printer(dialog, document.pages.front().size, sides);
    if (!duplex) return duplex.error();
    const bool ranged = dialog.Flags & PD_PAGENUMS;
    const auto plan = plan_print(document.pages.size(), ranged ? dialog.nFromPage : dialog.nMinPage,
                                 ranged ? dialog.nToPage : dialog.nMaxPage, dialog.nCopies, *duplex);
    if (!plan) return fail(std::errc::invalid_argument);
    const auto area = printable_area(dialog.hDC, document.pages.front().size);
    if (!area) return PrintResult::WrongPaper;
    const auto pages = std::span(document.pages).subspan(plan->first, plan->page_count);
    if (std::ranges::any_of(pages, [&](const auto& page) { return crops_ink(page, *area); })) {
        if (crop_confirmation.empty() || MessageBoxW(dialog.hwndOwner, std::wstring(crop_confirmation).c_str(), L"Gridelium",
                                                      MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) != IDOK)
            return PrintResult::Canceled;
    }
    if (!job_confirmation.empty()) {
        std::wstring message{job_confirmation};
        const auto replace = [&](std::wstring_view token, std::size_t value) {
            const auto position = message.find(token);
            if (position != std::wstring::npos) {
                message.replace(position, token.size(), std::to_wstring(value));
            }
        };
        replace(L"{pages}", plan->page_count);
        replace(L"{copies}", plan->copies);
        replace(L"{sheets}", plan->sheets());
        if (MessageBoxW(dialog.hwndOwner, message.c_str(), L"Gridelium", MB_OKCANCEL | MB_DEFBUTTON2) != IDOK) {
            return PrintResult::Canceled;
        }
    }
    const DOCINFOW info{sizeof(DOCINFOW), L"Gridelium", nullptr, nullptr, 0};
    if (StartDocW(dialog.hDC, &info) <= 0) return std::unexpected(windows_error());
    PrintJob job{dialog.hDC};
    for (std::size_t copy = 0; copy < plan->copies; ++copy) {
        for (const auto& page : pages) {
            if (StartPage(dialog.hDC) <= 0) return std::unexpected(windows_error());
            {
                Graphics graphics(dialog.hDC);
                const Matrix transform(static_cast<REAL>(area->scale_x), 0, 0, static_cast<REAL>(area->scale_y),
                                       static_cast<REAL>(-area->offset_x), static_cast<REAL>(-area->offset_y));
                graphics.SetPageUnit(UnitPixel);
                if (graphics.SetTransform(&transform) != Ok || !paint_page(graphics, page)) return fail(std::errc::io_error);
                graphics.Flush(FlushIntentionSync);
            }
            if (EndPage(dialog.hDC) <= 0) return std::unexpected(windows_error());
        }
        if (copy + 1 < plan->copies && plan->pad_between_copies()
            && (StartPage(dialog.hDC) <= 0 || EndPage(dialog.hDC) <= 0)) {
            return std::unexpected(windows_error());
        }
    }
    if (EndDoc(dialog.hDC) <= 0) return std::unexpected(windows_error());
    job.committed = true;
    return PrintResult::Printed;
#else
    (void)owner;
    (void)crop_confirmation;
    (void)sides;
    (void)job_confirmation;
    return fail(std::errc::operation_not_supported);
#endif
}

} // namespace gridelium::book
