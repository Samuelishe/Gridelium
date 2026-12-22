#pragma once

#include <godot_cpp/classes/style_box.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>

namespace gridelium::presentation {

enum class BureauFinish { Steel, Nickel, Count };
enum class BureauControl { Normal, Hover, Pressed, Selected, Disabled, Count };

class BureauButtonStyle final : public godot::StyleBox {
    GDCLASS(BureauButtonStyle, godot::StyleBox)

public:
    void configure(BureauFinish finish, BureauControl state);
    void _draw(const godot::RID& canvas, const godot::Rect2& box) const override;

protected:
    static void _bind_methods() {}

private:
    godot::Ref<godot::StyleBoxFlat> shadow_;
    godot::Ref<godot::StyleBoxFlat> frame_;
    godot::Ref<godot::StyleBoxFlat> face_;
    godot::Ref<godot::StyleBoxFlat> glint_;
    godot::Ref<godot::StyleBoxFlat> shade_;
    godot::Ref<godot::StyleBoxFlat> pin_;
    bool pressed_ = false;
};

} // namespace gridelium::presentation
