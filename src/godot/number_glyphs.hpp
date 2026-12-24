#pragma once

#include "../core/campaign.hpp"

#include <godot_cpp/classes/canvas_item.hpp>
#include <godot_cpp/classes/image_texture.hpp>

#include <array>

namespace gridelium::presentation {

// Художественные экранные глифы. Печатный контур использует собственные шрифты.
class NumberGlyphs {
public:
    enum class Role { Value, Small, Key, Station, Display };

    void draw(godot::CanvasItem& canvas, campaign::Theme theme, int value, const godot::Rect2& box,
        godot::Color color, Role role = Role::Value, int places = 1);

private:
    struct Glyph {
        godot::Ref<godot::ImageTexture> texture;
        godot::Vector2 ink_size;
    };
    static Glyph rasterize(int set, int digit, bool station);

    using Alphabet = std::array<Glyph, 10>;
    std::array<Alphabet, 3> alphabets_;
    std::array<Alphabet, 3> station_alphabets_;
};

} // namespace gridelium::presentation
