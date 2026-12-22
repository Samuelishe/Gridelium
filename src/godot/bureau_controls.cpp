#include "bureau_controls.hpp"

#include <godot_cpp/variant/rid.hpp>

#include <algorithm>

using namespace godot;

namespace gridelium::presentation {
namespace {

Ref<StyleBoxFlat> shape(Color fill, int radius, Color edge = {}, int border = 0) {
    Ref<StyleBoxFlat> style;
    style.instantiate();
    style->set_bg_color(fill);
    style->set_corner_radius_all(radius);
    style->set_border_width_all(border);
    style->set_border_color(edge);
    style->set_anti_aliased(true);
    return style;
}

} // namespace

void BureauButtonStyle::configure(BureauFinish finish, BureauControl state) {
    const bool nickel = finish == BureauFinish::Nickel;
    auto surface = nickel ? Color{"ded4bd"} : Color{"263b4d"};
    auto rim = nickel ? Color{"776e5e"} : Color{"637c8a"};
    auto sheen = nickel ? Color{"fff1d7"} : Color{"9eb1ba"};
    auto groove = nickel ? Color{"958773"} : Color{"0d1823"};
    auto pin = nickel ? Color{"b5a685"} : Color{"92a5ae"};
    pressed_ = state == BureauControl::Pressed;
    switch (state) {
    case BureauControl::Hover:
        surface = surface.lightened(0.09f);
        rim = rim.lightened(0.20f);
        break;
    case BureauControl::Pressed:
        surface = surface.darkened(0.16f);
        sheen = sheen.darkened(0.25f);
        break;
    case BureauControl::Selected:
        surface = surface.lerp(nickel ? Color{"afe1db"} : Color{"357992"}, 0.5f);
        rim = Color{"438e9b"};
        break;
    case BureauControl::Disabled:
        surface = surface.darkened(0.28f).lerp(Color{"444b51"}, 0.18f);
        rim = rim.darkened(0.42f);
        sheen = sheen.darkened(0.40f);
        pin = pin.darkened(0.36f);
        break;
    default: break;
    }
    shadow_ = shape(Color(0.02f, 0.04f, 0.07f, 0.76f), 8);
    frame_ = shape(rim, 7, Color{"172630"}, 1);
    face_ = shape(surface, 5, groove, 1);
    glint_ = shape(sheen, 1);
    shade_ = shape(groove, 1);
    pin_ = shape(pin, 3, groove, 1);
    set_content_margin(SIDE_LEFT, 11);
    set_content_margin(SIDE_RIGHT, 11);
    set_content_margin(SIDE_TOP, 5);
    set_content_margin(SIDE_BOTTOM, 7);
}

void BureauButtonStyle::_draw(const RID& canvas, const Rect2& box) const {
    if (frame_.is_null() || box.size.x < 12 || box.size.y < 12) return;
    const float depth = std::clamp(box.size.y * 0.065f, 2.0f, 5.0f);
    const float sink = pressed_ ? depth * 0.6f : 0.0f;
    const Rect2 body(box.position + Vector2(1, 1 + sink), box.size - Vector2(2, 2 + depth));
    const Rect2 under(body.position + Vector2(0, depth - sink), body.size);
    shadow_->draw(canvas, under);
    frame_->draw(canvas, body);
    face_->draw(canvas, body.grow(-2));
    const float track = body.size.x - 14;
    if (track > 4) {
        glint_->draw(canvas, Rect2(body.position + Vector2(7, 3), Vector2(track, 1)));
        shade_->draw(canvas, Rect2(body.position + Vector2(7, body.size.y - 4), Vector2(track, 1)));
    }
    if (body.size.x >= 52 && body.size.y >= 26) {
        const float top = body.size.y * 0.5f - 2.5f;
        pin_->draw(canvas, Rect2(body.position + Vector2(5, top), Vector2(5, 5)));
        pin_->draw(canvas, Rect2(body.position + Vector2(body.size.x - 10, top), Vector2(5, 5)));
    }
}

} // namespace gridelium::presentation
