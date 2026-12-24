#include "number_glyphs.hpp"

#include <godot_cpp/classes/image.hpp>

#include <algorithm>

using namespace godot;

namespace gridelium::presentation {
namespace {

// Пропорции наборов согласованы по высоте. Просветы 6, 8 и 9 рассчитаны на кандидаты.
constexpr std::array<const char*, 10> neon{
    "M17 5H47L56 14V66L47 75H17L8 66V14ZM22 17L20 20V60L22 63H42L44 60V20L42 17Z",
    "M15 13L34 5H45V75H32V20L15 27Z",
    "M10 5H47L56 14V33L47 43L23 50L20 53V63H56V75H8V50L17 40L41 33L44 30V20L41 17H10Z",
    "M9 5H46L55 14V31L48 38L56 46V66L47 75H9V63H41L44 60V48L40 45H21V33H39L43 29V20L40 17H9Z",
    "M36 5H50V46H58V58H50V75H37V58H6V46ZM37 24L21 46H37Z",
    "M11 5H55V17H23V32H46L56 42V65L46 75H9V63H41L44 60V47L41 44H11Z",
    "M18 5H53V17H23L20 20V33H46L56 43V65L46 75H18L8 65V15ZM20 45V60L23 63H41L44 60V48L41 45Z",
    "M7 5H57V17L30 75H16L43 17H7Z",
    "M17 5H47L55 13V30L48 38L57 46V66L48 75H16L7 66V46L16 38L9 30V13ZM23 17L21 19V28L24 32H40L43 28V19L41 17ZM23 44L19 48V60L22 63H42L45 60V48L41 44Z",
    "M18 5H46L56 15V65L46 75H11V63H41L44 60V47H18L8 37V15ZM23 17L20 20V32L23 35H44V20L41 17Z"
};

constexpr std::array<const char*, 10> bureau{
    "M21 9H43L51 17V63L43 71H21L13 63V17Z M16 63L49 17",
    "M18 21L32 9V71 M16 71H49",
    "M13 20L21 9H43L51 17V31L13 63V71H51",
    "M13 9H44L51 17V31L43 39L51 47V63L43 71H13 M43 39H26",
    "M43 71V9L12 51H53",
    "M51 9H14V37H43L51 45V63L43 71H13",
    "M51 9H25L13 21V63L21 71H43L51 63V46L43 38H13",
    "M12 9H52L23 71",
    "M22 9H42L50 17V30L42 38H22L14 30V17Z M22 38L13 47V63L21 71H43L51 63V47L42 38",
    "M51 42H21L13 34V17L21 9H43L51 17V59L39 71H13"
};

constexpr std::array<const char*, 10> classic{
    "M32 5C47 5 55 19 55 39C55 61 47 75 31 75C16 75 8 61 8 41C8 19 17 5 32 5ZM32 9C23 9 20 20 20 40C20 61 23 71 31 71C40 71 43 60 43 39C43 20 40 9 32 9Z",
    "M13 17C24 14 31 10 37 5H41V62C41 69 44 70 52 71V75H14V71C25 70 30 69 30 62V20L14 22Z",
    "M9 23C11 12 18 5 32 5C45 5 54 12 54 24C54 39 35 47 20 65H41C48 65 50 62 53 56L57 57L54 75H7V71C18 54 42 40 42 24C42 14 37 10 30 10C23 10 19 14 17 22C16 27 10 28 9 23Z",
    "M10 20C12 10 20 5 32 5C45 5 52 11 52 20C52 28 47 34 38 37C49 39 55 46 55 55C55 67 44 75 29 75C17 75 9 70 8 64C7 58 14 55 17 60C19 67 22 71 29 71C38 71 43 65 43 55C43 45 36 41 26 41H22V37H25C35 36 41 30 41 21C41 13 37 9 31 9C24 9 21 13 19 20C18 25 11 25 10 20Z",
    "M38 5H45V51H57V57H45V64C45 69 47 70 53 71V75H25V71C32 70 34 69 34 64V57H5V52ZM34 18L12 51H34Z",
    "M16 5H43C48 5 50 5 52 3L55 4L51 16H20L17 34C36 26 55 33 55 53C55 66 45 75 30 75C17 75 8 69 8 63C8 57 16 55 18 62C20 68 24 71 30 71C39 71 43 64 43 54C43 42 37 37 26 37C21 37 16 38 11 41Z",
    "M52 8C31 12 21 25 20 40C24 36 29 33 36 33C48 33 56 41 56 53C56 66 46 75 32 75C16 75 8 65 8 47C8 24 24 9 51 4ZM20 45C19 59 23 71 32 71C39 71 44 64 44 54C44 44 40 39 33 39C28 39 24 41 20 45Z",
    "M10 4H14C15 6 17 7 22 7H56V11C45 28 33 55 30 75H17C22 54 35 32 46 17H22C15 17 12 20 10 26L6 25Z",
    "M32 5C45 5 53 12 53 21C53 28 48 34 40 38C51 44 56 50 56 57C56 68 46 75 31 75C17 75 8 69 8 59C8 50 14 44 24 40C15 35 11 29 11 22C11 12 20 5 32 5ZM31 9C24 9 21 14 21 20C21 27 25 31 36 36C42 31 43 27 43 21C43 13 39 9 31 9ZM28 42C21 47 18 52 18 58C18 66 23 71 31 71C40 71 45 66 45 59C45 52 39 47 28 42Z",
    "M12 71C32 68 42 56 44 41C39 45 34 47 28 47C16 47 8 40 8 27C8 14 18 5 32 5C48 5 56 16 56 33C56 56 41 71 13 75ZM44 35C45 19 41 9 32 9C24 9 20 16 20 26C20 36 24 41 31 41C36 41 40 39 44 35Z"
};

int family(campaign::Theme theme) {
    switch (theme) {
    case campaign::Theme::Classic: return 0;
    case campaign::Theme::Blueprint: return 1;
    default: return 2;
    }
}

// Запас сохраняет фильтрованную границу даже у самых мелких кандидатов.
constexpr int alpha_margin_px = 56;

} // namespace

NumberGlyphs::Glyph NumberGlyphs::rasterize(int set, int digit, bool station) {
    const auto& paths = set == 0 ? classic : set == 1 ? bureau : neon;
    const String paint = set == 1 ? "fill='none' stroke='white' stroke-width='8' stroke-linejoin='round'" :
        "fill='white' fill-rule='evenodd'";
    const String transform = station ? " transform='matrix(1.16 0 -0.20 1 8 0)'" : "";
    Ref<Image> image;
    image.instantiate();
    if (image->load_svg_from_string("<svg xmlns='http://www.w3.org/2000/svg' width='320' height='320' "
            "viewBox='-8 0 80 80'><path " + paint + transform + " d='" + paths[digit] + "'/></svg>") != OK) {
        return {};
    }

    const Rect2i ink = image->get_used_rect();
    if (!ink.has_area()) {
        return {};
    }
    image->convert(Image::FORMAT_RGBA8);
    const PackedByteArray source = image->get_data();
    const int source_width = image->get_width();
    const Vector2i size = ink.grow(alpha_margin_px).size;
    PackedByteArray coverage;
    coverage.resize(size.x * size.y * 2);
    auto* pixels = coverage.ptrw();
    const Rect2i local_ink({}, ink.size);
    for (int y = 0; y < size.y; ++y) {
        for (int x = 0; x < size.x; ++x) {
            const Vector2i local{x - alpha_margin_px, y - alpha_margin_px};
            const auto offset = (y * size.x + x) * 2;
            // Цвет белый и на прозрачном поле. Mipmaps усредняют только покрытие.
            pixels[offset] = 255;
            const Vector2i sample = ink.position + local;
            pixels[offset + 1] = local_ink.has_point(local) ?
                source[(sample.y * source_width + sample.x) * 4 + 3] : 0;
        }
    }
    auto mask = Image::create_from_data(size.x, size.y, false, Image::FORMAT_LA8, coverage);
    if (mask.is_null() || mask->generate_mipmaps() != OK) {
        return {};
    }
    return {ImageTexture::create_from_image(mask), Vector2(ink.size)};
}

void NumberGlyphs::draw(CanvasItem& canvas, campaign::Theme theme, int value, const Rect2& box,
                        Color color, Role role, int places) {
    if (value < 0 || !box.has_area()) {
        return;
    }
    const int set = family(theme);
    const auto digits = String::num_int64(value).pad_zeros(places);
    auto& alphabet = role == Role::Station ? station_alphabets_[set] : alphabets_[set];
    const float spacing = role == Role::Station || role == Role::Small ? 0.17f : 0.14f;
    const float height_ratio = role == Role::Small ? 0.70f : role == Role::Display ? 0.77f : 0.57f;
    float width = spacing * (digits.length() - 1);
    for (int i = 0; i < digits.length(); ++i) {
        const int digit = digits[i] - '0';
        auto& glyph = alphabet[digit];
        if (glyph.texture.is_null()) {
            glyph = rasterize(set, digit, role == Role::Station);
        }
        if (glyph.texture.is_null()) {
            return;
        }
        width += glyph.ink_size.x / glyph.ink_size.y;
    }
    const float height = std::min(box.size.y * height_ratio, box.size.x * 0.88f / width);
    auto position = box.get_center() - Vector2(width * height, height) * 0.5f;
    for (int i = 0; i < digits.length(); ++i) {
        const auto& glyph = alphabet[digits[i] - '0'];
        const float scale = height / glyph.ink_size.y;
        const float advance = glyph.ink_size.x * scale;
        const Rect2 ink(position, Vector2(advance, height));
        canvas.draw_texture_rect(glyph.texture, ink.grow(alpha_margin_px * scale), false, color);
        position.x += advance + height * spacing;
    }
}

} // namespace gridelium::presentation
