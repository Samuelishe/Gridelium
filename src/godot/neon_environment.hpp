#pragma once

#include <godot_cpp/classes/node3d.hpp>

namespace gridelium::presentation {

// Возвращает необязательные световые импульсы внутри созданной композиции.
godot::Node3D* build_neon_environment(godot::Node3D& parent, int mission, float extent, bool glow);
void build_neon_preview(godot::Node3D& parent, int mission, bool glow);

} // namespace gridelium::presentation
