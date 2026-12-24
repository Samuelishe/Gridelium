#include "neon_environment.hpp"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/directional_light3d.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/omni_light3d.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/classes/surface_tool.hpp>

#include <algorithm>
#include <array>
#include <optional>
#include <cmath>
#include <numbers>
#include <vector>

using namespace godot;

namespace gridelium::presentation {
namespace {
constexpr float tau = 2 * std::numbers::pi_v<float>;
const Color violet(0.78f, 0.23f, 0.98f, 0.64f);
const Color plum(0.96f, 0.30f, 0.74f, 0.74f);
const Color ice(0.34f, 0.78f, 1.00f, 0.76f);
const Color dark(0.15f, 0.080f, 0.24f, 1);
const Color amber(0.73f, 0.36f, 0.27f, 0.62f);

Vector3 radial(float angle, float radius, float height) {
    return {std::cos(angle) * radius, height, std::sin(angle) * radius};
}

Ref<StandardMaterial3D> enamel(bool transparent, bool emitter) {
    Ref<StandardMaterial3D> result;
    result.instantiate();
    if (emitter) {
        result->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
    } else {
        result->set_roughness(0.37f);
        result->set_metallic(0.27f);
    }
    result->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
    result->set_cull_mode(BaseMaterial3D::CULL_DISABLED);
    if (transparent) {
        result->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
        result->set_render_priority(-4);
    }
    return result;
}

Ref<ShaderMaterial> material_shader(const char* path, bool animated) {
    const Ref<Shader> shader = ResourceLoader::get_singleton()->load(path, "Shader");
    if (shader.is_null()) {
        return {};
    }
    Ref<ShaderMaterial> material;
    material.instantiate();
    material->set_shader(shader);
    if (animated) {
        material->set_shader_parameter("animated", true);
    }
    return material;
}

struct Sculpture {
    Ref<SurfaceTool> solid, glass, light, halo;
    float stage;
    bool miniature;
    bool has_halo;
    std::array<int, 4> vertices{};

    Sculpture(float extent, bool compact, bool glow = false) : stage(extent), miniature(compact), has_halo(glow) {
        for (auto* mesh : {&solid, &glass, &light, &halo}) {
            mesh->instantiate();
            (*mesh)->begin(Mesh::PRIMITIVE_TRIANGLES);
        }
    }

    void triangle(Vector3 a, Vector3 b, Vector3 c, Color color, bool emitter = false,
                  std::optional<Vector3> smooth_center = std::nullopt) {
        const int layer = emitter ? 2 : color.a < 0.99f ? 1 : 0;
        auto& mesh = emitter ? light : layer == 1 ? glass : solid;
        const auto normal = (c - a).cross(b - a).normalized();
        for (const auto point : {a, b, c}) {
            auto finish = color;
            if (emitter) {
                finish.a = 1;
            } else if (miniature && layer == 1) {
                finish.a = std::min(1.0f, color.a + 0.13f);
            }
            mesh->set_color(finish);
            mesh->set_normal(smooth_center ? (point - *smooth_center).normalized() : normal);
            mesh->add_vertex(point * stage);
            ++vertices[layer];
        }
    }

    void face(Vector3 a, Vector3 b, Vector3 c, Vector3 d, Color color, bool emitter = false) {
        triangle(a, b, c, color, emitter);
        triangle(a, c, d, color, emitter);
    }

    void beam(Vector3 a, Vector3 b, float width, Color tint) {
        const auto ray = (b - a).normalized();
        auto side = ray.cross(Vector3(0, 1, 0)).normalized();
        if (side.length_squared() < 0.1f) {
            side = Vector3(1, 0, 0);
        }
        const auto up = side.cross(ray);
        constexpr int samples = 12;
        for (int i = 0; i < samples; ++i) {
            const auto offset = [&](int point) {
                const float angle = tau * point / samples;
                return width * (side * std::cos(angle) + up * std::sin(angle));
            };
            const auto u = offset(i), v = offset(i + 1);
            const auto core = tint.lightened(0.09f + 0.26f * std::max(0.0f, std::sin(tau * i / samples)));
            face(a + u, b + u, b + v, a + v, core, true);
        }
        if (!has_halo || a.distance_to(b) < 0.17f || width < 0.012f) {
            return;
        }
        // Два пересекающихся мягких ореола сохраняют читаемую сердцевину при смене ракурса.
        for (const auto axis : {side, up}) {
            const auto vertex = [&](Vector3 point, float alpha) {
                halo->set_color(Color(tint.r, tint.g, tint.b, alpha));
                halo->set_normal(axis.cross(ray));
                halo->add_vertex(point * stage);
                ++vertices[3];
            };
            for (const auto direction : {-1.0f, 1.0f}) {
                const auto edge = axis * width * direction * 4.6f;
                vertex(a, 0.21f);
                vertex(b, 0.21f);
                vertex(b + edge, 0);
                vertex(a, 0.21f);
                vertex(b + edge, 0);
                vertex(a + edge, 0);
            }
        }
    }

    void block(Vector3 center, Vector3 half, float slope = 0) {
        const float bevel = std::min({0.052f, half.x * 0.16f, half.y * 0.28f, half.z * 0.18f});
        const auto corner = [&](float x, float y, float z, float inset = 0) {
            return center + Vector3(x * (half.x - inset) + (y + 1) * slope / 2,
                y * half.y, z * (half.z - inset));
        };
        const float rim = 1 - bevel / half.y;
        const auto a = corner(-1, 1, -1, bevel), b = corner(1, 1, -1, bevel);
        const auto c = corner(1, 1, 1, bevel), d = corner(-1, 1, 1, bevel);
        const auto ab = corner(-1, rim, -1), bb = corner(1, rim, -1);
        const auto cb = corner(1, rim, 1), db = corner(-1, rim, 1);
        const auto e = corner(-1, -1, -1), f = corner(1, -1, -1);
        const auto g = corner(1, -1, 1), h = corner(-1, -1, 1);
        const Color face_tint{"211731"};
        face(bb, f, g, cb, face_tint);
        face(cb, g, h, db, Color{"211639"});
        face(db, h, e, ab, face_tint);
        face(ab, e, f, bb, face_tint);
        face(a, b, bb, ab, Color{"483167"});
        face(b, c, cb, bb, Color{"553477"});
        face(c, d, db, cb, Color{"5b3775"});
        face(d, a, ab, db, Color{"483167"});

        // Световые вставки окрашивают полосу керамики у кромки.
        const Vector3 normal(0, 1, 0);
        const std::array depth{0.0f, 0.12f, 0.36f, 0.73f, 1.0f};
        const auto top_vertex = [&](float u, float v) {
            const float pink = std::pow(v, 6.0f) * (0.25f + 0.75f * std::sin(u * std::numbers::pi_v<float>));
            const float blue = std::pow(u, 8.0f) * (1.0f - 0.76f * v);
            const auto color = face_tint.lerp(Color{"8d3e9f"}, 0.54f * pink).lerp(Color{"305d85"}, 0.45f * blue);
            solid->set_color(color);
            solid->set_normal(normal);
            solid->add_vertex(a.lerp(b, u).lerp(d.lerp(c, u), v) * stage);
            ++vertices[0];
        };
        for (std::size_t z = 1; z < depth.size(); ++z) {
            for (int x = 0; x < 10; ++x) {
                const float u = x / 10.0f, next = (x + 1) / 10.0f;
                const float v0 = depth[z - 1], v1 = depth[z];
                top_vertex(u, v0);
                top_vertex(next, v0);
                top_vertex(next, v1);
                top_vertex(u, v0);
                top_vertex(next, v1);
                top_vertex(u, v1);
            }
        }
    }

    void vault(Vector3 origin, float angle, Color tint, int order) {
        const Vector3 along = radial(angle, 1, 0);
        const Vector3 across = radial(angle + tau / 4, 1, 0);
        const Vector3 up(0, 1, 0);
        const auto profile = [&](float t) {
            return origin + along * (1.70f * t) +
                up * (0.20f + 0.54f * (1.0f + std::cos(t * tau / 2)) + 0.14f * order);
        };
        const auto normal = [&](float t) {
            return (up + along * (0.54f * (tau / 2) * std::sin(t * tau / 2) / 1.70f)).normalized();
        };

        // Общие кольца сечения дают непрерывную поверхность и общие нормали на стыках.
        constexpr std::array section{Vector2(-0.19f, 0.0f), Vector2(0.19f, 0.0f),
            Vector2(0.23f, -0.04f), Vector2(0.23f, -0.18f), Vector2(0.19f, -0.22f),
            Vector2(-0.19f, -0.22f), Vector2(-0.23f, -0.18f), Vector2(-0.23f, -0.04f)};
        constexpr int samples = 96;
        const auto at = [&](float t, Vector2 profile_point) {
            return profile(t) + across * profile_point.x + normal(t) * profile_point.y;
        };
        const auto vertex = [&](float t, Vector2 profile_point, Vector2 outward, Color tint_value) {
            solid->set_normal(across * outward.x + normal(t) * outward.y);
            solid->set_color(tint_value);
            solid->add_vertex(at(t, profile_point) * stage);
            ++vertices[0];
        };
        const auto body = Color{"291746"}.lerp(tint, 0.10f);
        for (int i = 0; i < samples; ++i) {
            const float a = -1 + 2.0f * i / samples;
            const float b = -1 + 2.0f * (i + 1) / samples;
            for (std::size_t j = 0; j < section.size(); ++j) {
                const auto l = section[j], r = section[(j + 1) % section.size()];
                const auto offset = r - l;
                const auto outside = Vector2(offset.y, -offset.x).normalized();
                vertex(a, l, -outside, body);
                vertex(a, r, -outside, body);
                vertex(b, r, -outside, body);
                vertex(a, l, -outside, body);
                vertex(b, r, -outside, body);
                vertex(b, l, -outside, body);
            }
            for (const float sign : {-1.0f, 1.0f}) {
                const Vector2 lip(sign * 0.232f, -0.056f);
                const Vector2 foot(sign * 0.232f, -0.086f);
                face(at(a, lip), at(b, lip), at(b, foot), at(a, foot), tint, true);
            }
        }
        for (const float sign : {-1.0f, 1.0f}) {
            const auto foot = origin + along * (sign * 1.64f);
            block(foot + Vector3(0, 0.022f, 0), {0.29f, 0.15f, 0.29f}, 0.08f * sign);
            beam(foot - across * 0.24f + up * 0.137f, foot + across * 0.24f + up * 0.137f, 0.020f, tint);
        }
    }

    void portal(Vector3 floor, float scale) {
        const std::array spectrum{Color{"ff32d8"}, Color{"f627e6"}, Color{"e637ed"},
            Color{"c737f4"}, Color{"a04bf8"}, Color{"26e1ff"}};
        const auto at = [&](float x, float y, float z) { return floor + Vector3(x, y, z) * scale; };
        block(at(-0.84f, 0.59f, 0), Vector3(0.18f, 0.59f, 0.49f) * scale, 0.16f * scale);
        block(at(0.66f, 0.59f, 0), Vector3(0.16f, 0.59f, 0.49f) * scale, 0.16f * scale);
        block(at(0.0f, 1.22f, 0), Vector3(0.91f, 0.10f, 0.49f) * scale, 0.16f * scale);
        block(at(-0.04f, 0.64f, -0.24f), Vector3(0.66f, 0.45f, 0.06f) * scale, 0.08f * scale);
        for (int i = 0; i < 5; ++i) {
            const float y = 0.37f + i * 0.165f;
            const float z = 0.30f - i * 0.043f;
            const auto left = at(-0.61f + 0.12f * y, y, z);
            const auto right = at(0.56f + 0.12f * y, y, z);
            beam(left, right, 0.031f * scale, spectrum[i].lerp(Color{"fff3fc"}, 0.21f));
        }
        beam(at(-1.025f, 0.02f, 0.49f), at(-0.865f, 1.16f, 0.49f), 0.021f * scale, spectrum[1]);
        for (float z : {-0.35f, -0.13f, 0.10f, 0.32f}) {
            beam(at(0.83f, 0.03f, z), at(0.985f, 1.15f, z), 0.022f * scale, spectrum[5]);
        }
        block(at(0, -0.125f, 0), Vector3(1.15f, 0.12f, 0.65f) * scale);
        beam(at(-1.13f, -0.08f, 0.65f), at(1.13f, -0.08f, 0.65f), 0.016f * scale, spectrum[1]);

        const Color warm{"ff594d"};
        block(at(-0.56f, 0.16f, 0.54f), Vector3(0.61f, 0.22f, 0.29f) * scale, 0.067f * scale);
        beam(at(-1.14f, 0.16f, 0.86f), at(0.04f, 0.16f, 0.86f), 0.027f * scale, warm);
        beam(at(-1.10f, 0.29f, 0.86f), at(0.06f, 0.29f, 0.86f), 0.027f * scale, warm);
        beam(at(-1.08f, 0.396f, 0.74f), at(0.04f, 0.396f, 0.74f), 0.023f * scale, warm.lightened(0.22f));
        block(at(1.02f, 0.05f, 0.41f), Vector3(0.30f, 0.15f, 0.43f) * scale, -0.07f * scale);
        beam(at(0.65f, -0.05f, 0.85f), at(1.30f, -0.05f, 0.85f), 0.013f * scale, spectrum[5]);
    }

    void arc(Vector3 center, float radius, float width, float start, float span, Color tint, float depth = 0) {
        const int resolution = std::max(4, static_cast<int>(span * 20));
        for (int i = 0; i < resolution; ++i) {
            const float a = start + span * i / resolution;
            const float b = start + span * (i + 1) / resolution;
            const auto p = [&](float angle, float r, float y) { return center + radial(angle, r, y); };
            const auto inner_a = p(a, radius - width, 0), outer_a = p(a, radius, 0);
            const auto inner_b = p(b, radius - width, 0), outer_b = p(b, radius, 0);
            auto body = tint.darkened(0.15f + 0.11f * (1 + std::cos(a)));
            if (depth > 0) {
                body.a = 1;
            }
            face(inner_a, outer_a, outer_b, inner_b, body);
            if (depth > 0) {
                const Vector3 drop(0, -depth, 0);
                face(outer_a, outer_b, outer_b + drop, outer_a + drop, body.darkened(0.32f));
                face(inner_a, inner_b, inner_b + drop, inner_a + drop, body.darkened(0.46f));
                const float band = radius - std::min(0.012f, width * 0.24f);
                face(p(a, band, 0.003f), p(a, radius, 0.003f), p(b, radius, 0.003f), p(b, band, 0.003f),
                    tint.lightened(0.30f), true);
                if (i == 0 && span < tau) {
                    face(inner_a, outer_a, outer_a + drop, inner_a + drop, body.darkened(0.19f));
                }
                if (i == resolution - 1 && span < tau) {
                    face(inner_b, outer_b, outer_b + drop, inner_b + drop, body.darkened(0.19f));
                }
            }
        }
    }

    void crystal(Vector3 foot, float radius, float height, int facets, Color tint, float lean = 0.12f) {
        const auto tip = foot + Vector3(lean, height, -lean * 0.4f);
        for (int i = 0; i < facets; ++i) {
            const auto rim = [&](int k, float y, float scale) {
                return foot + radial(tau * k / facets + 0.3f, radius * scale, y);
            };
            const auto a = rim(i, 0, 0.65f), b = rim(i + 1, 0, 0.65f);
            const auto c = rim(i + 1, height * 0.71f, 1), d = rim(i, height * 0.71f, 1);
            const float shade = 0.19f * (1 + std::sin(i * tau / facets));
            face(a, b, c, d, tint.darkened(shade));
            triangle(d, c, tip, tint.lightened(0.085f).darkened(shade));
            if (i % 2 == 0) {
                beam(a, d, 0.0045f, tint.lightened(0.23f));
                beam(d, tip, 0.0045f, tint.lightened(0.28f));
            }
        }
    }

    void panel(Vector3 center, float angle, float width, float height, Color tint) {
        const auto a = center + radial(angle, width / 2, 0), b = center - radial(angle, width / 2, 0);
        const Vector3 up(0, height, 0);
        face(a, b, b + up, a + up, Color(tint.r, tint.g, tint.b, tint.a * 0.29f));
        beam(a, a + up, 0.006f, tint);
        beam(a + up, b + up, 0.006f, tint);
        beam(b + up, b, 0.006f, tint);
        for (float row : {0.27f, 0.44f, 0.61f}) {
            const auto start = a + up * row;
            const auto end = b + up * (row + 0.13f);
            const auto middle = start.lerp(end, 0.54f) + up * 0.08f;
            beam(start, middle, 0.005f, tint);
            beam(middle, end, 0.005f, tint.darkened(0.25f));
        }
    }

    void wave(Vector3 center, float angle, float span, float amplitude, Color tint) {
        const auto axis = radial(angle, span, 0);
        for (int i = 0; i < 32; ++i) {
            const auto point = [&](int step) {
                const float t = step / 32.0f;
                return center + axis * (t - 0.5f) + Vector3(0, amplitude * std::sin(t * tau * 1.6f), 0);
            };
            const auto a = point(i), b = point(i + 1);
            const auto edge = miniature ? Vector3(0.025f, 0.16f, 0.092f) : Vector3(0, 0.105f, 0.037f);
            face(a, b, b + edge, a + edge, Color(tint.r, tint.g, tint.b, tint.a * (miniature ? 0.85f : 0.43f)));
            beam(a + edge, b + edge, miniature ? 0.029f : 0.013f, tint);
            if (miniature) {
                beam(a, b, 0.017f, tint.darkened(0.15f));
            }
        }
    }

    void sphere(Vector3 center, float radius, Color tint) {
        constexpr int meridians = 24, parallels = 12;
        const auto p = [&](int row, int col) {
            const auto alpha = tau / 2 * row / parallels;
            return center + radial(tau * col / meridians, radius * std::sin(alpha), radius * std::cos(alpha));
        };
        for (int row = 0; row < parallels; ++row) {
            for (int col = 0; col < meridians; ++col) {
                const auto a = p(row, col), b = p(row + 1, col), c = p(row + 1, col + 1), d = p(row, col + 1);
                triangle(a, b, c, tint, false, center);
                triangle(a, c, d, tint, false, center);
            }
        }
    }

    void finish(Node3D& parent) {
        const std::array surfaces{solid, glass, light, halo};
        for (std::size_t i = 0; i < surfaces.size(); ++i) {
            if (vertices[i] == 0) {
                continue;
            }
            const auto& mesh = surfaces[i];
            mesh->index();
            auto* instance = memnew(MeshInstance3D);
            instance->set_mesh(mesh->commit());
            auto material = enamel(i == 1 || i == 3, i >= 2);
            if (i == 3) {
                material->set_blend_mode(BaseMaterial3D::BLEND_MODE_ADD);
                material->set_depth_draw_mode(BaseMaterial3D::DEPTH_DRAW_DISABLED);
                material->set_render_priority(3);
            }
            Ref<Material> finish = material;
            if (i == 0) {
                const auto ceramic = material_shader("res://art/neon/observatory_ceramic.gdshader", false);
                if (ceramic.is_valid()) {
                    finish = ceramic;
                }
            } else if (i == 2 && has_halo) {
                const auto emitter = material_shader("res://art/neon/observatory_light.gdshader", true);
                if (emitter.is_valid()) {
                    finish = emitter;
                }
            }
            instance->set_material_override(finish);
            if (i != 0) {
                instance->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
            }
            parent.add_child(instance);
        }
    }
};

void studio_lights(Node3D& parent, float shadow_distance) {
    struct Light {
        Vector3 rotation;
        Color tint;
        float energy;
    };
    constexpr std::array lights{
        Light{{-51, -41, 0}, {0.94f, 0.82f, 1.00f}, 1.26f},
        Light{{-27, 122, 0}, {0.43f, 0.67f, 1.00f}, 0.98f},
        Light{{-24, -133, 0}, {1.00f, 0.32f, 0.68f}, 1.24f}
    };
    for (const auto& light : lights) {
        auto* node = memnew(DirectionalLight3D);
        node->set_rotation_degrees(light.rotation);
        node->set_color(light.tint);
        node->set_param(Light3D::PARAM_ENERGY, light.energy);
        if (shadow_distance > 0 && &light == &lights.front()) {
            node->set_shadow(true);
            node->set_param(Light3D::PARAM_SHADOW_MAX_DISTANCE, shadow_distance);
            node->set_param(Light3D::PARAM_SHADOW_NORMAL_BIAS, 0.55f);
            node->set_param(Light3D::PARAM_SHADOW_OPACITY, 0.88f);
            node->set_param(Light3D::PARAM_SHADOW_BLUR, 1.8f);
        }
        parent.add_child(node);
    }
}

void point_light(Node3D& parent, Vector3 position, Color tint, float radius, float energy) {
    auto* light = memnew(OmniLight3D);
    light->set_position(position);
    light->set_color(tint);
    light->set_param(Light3D::PARAM_RANGE, radius);
    light->set_param(Light3D::PARAM_ATTENUATION, 0.98f);
    light->set_param(Light3D::PARAM_ENERGY, energy);
    parent.add_child(light);
}

void landmark(Node3D& parent, int mission, float scale, bool glow);
} // namespace

Node3D* build_neon_environment(Node3D& parent, int mission, float extent, bool glow) {
    studio_lights(parent, glow ? extent * 11.0f : 0.0f);
    struct Site {
        float flank, distance, angle, slope, scale;
    };
    constexpr std::array<Site, 22> sites{{
        {1.36f, -1.44f, -0.25f, 0.14f, 0.53f},
        {-1.36f, -1.44f, 0.28f, 0.12f, 0.57f},
        {1.47f, -1.29f, -0.51f, 0.06f, 0.61f},
        {1.40f, -1.53f, 0.17f, 0.16f, 0.65f},
        {-1.35f, -1.17f, -0.27f, 0.22f, 0.56f},
        {1.38f, -1.41f, -0.49f, 0.26f, 0.61f},
        {-1.26f, -1.58f, 0.69f, 0.12f, 0.58f},
        {1.42f, -1.50f, -0.38f, 0.16f, 0.62f},
        {1.46f, -1.21f, 0.29f, 0.13f, 0.56f},
        {-1.43f, -1.30f, 0.57f, 0.19f, 0.61f},
        {1.49f, -1.35f, -0.58f, 0.12f, 0.61f},
        {-1.41f, -1.47f, 0.32f, 0.20f, 0.59f},
        {1.41f, -1.46f, -0.44f, 0.10f, 0.69f},
        {-1.45f, -1.37f, 0.39f, 0.16f, 0.60f},
        {1.40f, -1.49f, 0.45f, 0.22f, 0.64f},
        {-1.37f, -1.33f, 0.52f, 0.17f, 0.58f},
        {1.51f, -1.24f, -0.50f, 0.19f, 0.62f},
        {-1.38f, -1.40f, -0.33f, 0.26f, 0.63f},
        {1.43f, -1.43f, -0.26f, 0.17f, 0.66f},
        {1.40f, -1.35f, 0.43f, 0.22f, 0.59f},
        {-1.44f, -1.43f, 0.40f, 0.28f, 0.64f},
        {-1.28f, -0.81f, 0.30f, 0.25f, 0.55f},
    }};
    const auto& site = sites.at(std::clamp(mission, 0, static_cast<int>(sites.size()) - 1));
    auto* feature = memnew(Node3D);
    parent.add_child(feature);
    feature->set_position(Vector3(site.flank, -1.44f, site.distance) * extent);
    feature->set_rotation(Vector3(0, site.angle, 0));
    landmark(*feature, mission, extent * site.scale, glow);

    // Несущие уровни лежат ниже головоломки. Их контуры продолжают мотив экспоната и не участвуют в hit testing.
    const float side = std::copysign(1.0f, site.flank);
    const Color route = mission == 12 ? plum : mission == 21 ? violet : violet.lerp(plum, 0.38f);
    Sculpture art(extent, false, glow);
    art.block({0, -1.98f, 0.40f}, {4.28f, 0.12f, 3.88f});
    art.block({side * 1.36f, -1.74f, -1.52f}, {1.29f, 0.14f, 0.96f}, site.slope * side);
    art.block({side * 1.97f, -1.88f, -0.29f}, {0.66f, 0.13f, 1.30f}, site.slope * side);
    art.block({-side * 1.62f, -1.82f, 1.12f}, {0.65f, 0.13f, 1.16f}, -site.slope * side);
    // Полка заканчивается на -1.60. Подложка маршрута проходит немного выше её плоскости.
    constexpr float route_height = -1.579f;
    const Vector3 incoming(-side * 2.77f, route_height, -1.79f);
    const Vector3 junction(side * 0.20f, route_height, -1.79f);
    const Vector3 terminal(side * 2.66f, route_height, -0.56f);
    const auto turn = [&](float t) {
        return incoming.lerp(junction, t).lerp(junction.lerp(terminal, t), t);
    };
    for (int i = 0; i < 26; ++i) {
        const auto a = turn(i / 26.0f), b = turn((i + 1) / 26.0f);
        const auto channel = Vector3(0, 0, 0.045f);
        art.face(a - channel, a + channel, b + channel, b - channel, Color{"17092b"});
        const Vector3 line(0, 0, 0.014f);
        const Vector3 lift(0, 0.006f, 0);
        art.face(a - line + lift, a + line + lift, b + line + lift, b - line + lift, route, true);
    }
    for (int lane = 0; lane < 3; ++lane) {
        const float y = -1.81f - lane * 0.045f;
        art.beam({-side * 2.07f, y, 2.24f}, {-side * 1.01f, y, 2.24f}, 0.010f, ice);
    }
    art.finish(parent);

    if (glow) {
        point_light(*feature, Vector3(-0.46f, -0.11f, 0.26f) * extent, Color{"ff42ce"}, extent * 0.83f, 0.91f);
        point_light(*feature, Vector3(0.56f, -0.17f, -0.10f) * extent, Color{"3bd7ff"}, extent * 0.85f, 0.84f);
        point_light(parent, Vector3(-side * 1.45f, -1.47f, 1.16f) * extent, Color{"1c9dea"}, extent * 1.35f, 0.81f);
    }
    if (!glow || (mission != 7 && mission != 13 && mission != 15 && mission != 17 && mission != 21)) {
        return nullptr;
    }
    auto* pulses = memnew(Node3D);
    feature->add_child(pulses);
    Sculpture energy(extent, false, glow);
    for (int i = 0; i < 3; ++i) {
        const auto pos = radial(i * tau / 3, site.scale * 0.83f, site.scale * 0.13f);
        energy.sphere(pos, 0.025f, mission == 21 ? amber : ice);
    }
    energy.finish(*pulses);
    return pulses;
}

namespace {
void landmark(Node3D& parent, int mission, float scale, bool glow) {
    Sculpture art(scale, true, glow);
    const Vector3 base(0, -0.46f, 0);
    const auto orbit = [&](float radius, float y, float width, Color tint, int segments = 1) {
        for (int i = 0; i < segments; ++i) {
            art.arc({0, y, 0}, radius, width, i * tau / segments, tau / segments * (segments == 1 ? 1.0f : 0.88f),
                tint, width * 0.58f);
        }
    };
    const auto prism = [&](Vector3 point, float r, float h, int sides, Color tint) {
        art.crystal(point, r, h, sides, tint);
    };
    switch (mission) {
    case 1:
        for (const float sign : {-1.0f, 1.0f}) {
            art.block({0.79f * sign, 0.15f, 0}, {0.48f, 0.60f, 0.58f}, -0.24f * sign);
            art.block({0.98f * sign, -0.32f, 0.18f}, {0.53f, 0.17f, 0.66f}, -0.05f * sign);
            art.beam({1.26f * sign, -0.40f, 0.59f}, {0.98f * sign, 0.73f, 0.59f}, 0.022f,
                sign < 0 ? plum : ice);
        }
        art.sphere({0, 0.28f, 0.12f}, 0.14f, ice);
        for (int i = 0; i < 18; ++i) {
            const auto bolt = [&](int j) {
                return Vector3(-0.42f + j * 0.048f, 0.28f + std::sin(j * 2.15f) * 0.067f, 0.12f);
            };
            art.beam(bolt(i), bolt(i + 1), 0.024f, violet);
        }
        break;
    case 2:
        for (const int side : {-1, 1}) {
            const auto tint = side < 0 ? ice : plum;
            const Vector3 center(0.66f * side, 0.11f, 0);
            art.block(center - Vector3(0, 0.56f, 0), {0.51f, 0.13f, 0.64f});
            art.sphere(center, 0.41f, tint);
            art.arc(center - Vector3(0, 0.13f, 0), 0.57f, 0.10f, side * 0.30f, 5.62f, tint, 0.13f);
            art.beam(center + Vector3(-0.44f, -0.58f, 0.64f), center + Vector3(0.44f, -0.58f, 0.64f), 0.013f, tint);
        }
        break;
    case 3:
        for (int i = 0; i < 3; ++i) {
            const float z = (i - 1) * 0.55f;
            const float h = 0.38f + 0.075f * i;
            const auto tint = i == 0 ? ice : violet;
            for (const float sign : {-1.0f, 1.0f}) {
                const float x = sign * (0.67f + 0.06f * i);
                art.block({x, h - 0.43f, z}, {0.19f, h, 0.14f}, -0.18f * sign);
                art.beam({x + 0.12f * sign, -0.42f, z + 0.145f},
                    {x - 0.05f * sign, h * 2 - 0.45f, z + 0.145f}, 0.016f, tint);
            }
            art.block({0, h * 2 - 0.39f, z}, {0.66f, 0.10f, 0.15f});
        }
        break;
    case 4:
        for (int i = 0; i < 3; ++i) {
            const float x = (i - 1) * 0.47f;
            const float y = -0.35f + i * 0.28f;
            art.block({x, y, -0.10f}, {0.40f, 0.09f, 0.80f}, 0.15f);
            art.beam({x - 0.33f, y + 0.09f, 0.68f}, {x + 0.35f, y + 0.09f, 0.68f}, 0.017f, violet);
        }
        break;
    case 8:
        for (int i = 0; i < 3; ++i) {
            orbit(1.19f - 0.20f * i, -0.21f + 0.24f * i, 0.11f, i % 2 ? ice : violet);
        }
        break;
    case 5:
        for (int i = 0; i < 3; ++i) {
            const float angle = (i + 0.15f) * tau / 3;
            const auto joint = radial(angle, 0.61f, 0.02f);
            const auto end = radial(angle + 0.23f, 1.15f, 0.42f - i * 0.22f);
            art.beam(base, joint, 0.066f, violet);
            art.beam(joint, end, 0.055f, i % 2 ? ice : plum);
            art.sphere(end, 0.13f, i % 2 ? ice : plum);
        }
        art.sphere(base, 0.19f, violet.lightened(0.25f));
        break;
    case 19:
        for (int i = 0; i < 6; ++i) {
            const float angle = i * tau / 6;
            const auto foot = radial(angle, 1.05f, -0.40f);
            const auto tip = radial(angle + 0.18f, 0.42f, 0.78f);
            const auto center = (foot + tip) * 0.5f;
            const auto tangent = radial(angle + tau / 4, 0.14f, 0);
            art.face(foot - tangent, foot + tangent, tip + tangent * 0.42f, tip - tangent * 0.42f, violet);
            art.beam(foot, center, 0.038f, violet);
            art.beam(center, tip, 0.026f, ice);
        }
        art.sphere({0, 0.68f, 0}, 0.24f, ice);
        break;
    case 6:
        for (const float sign : {-1.0f, 1.0f}) {
            const float x = sign * 0.62f;
            const float level = -0.14f + sign * 0.16f;
            art.block({x, level - 0.16f, 0}, {0.34f, 0.14f, 1.20f}, 0.12f);
            for (const float z : {-0.78f, 0.78f}) {
                art.block({x, -0.39f, z}, {0.22f, 0.17f, 0.17f});
            }
            for (const float edge : {-0.22f, 0.22f}) {
                art.beam({x + edge, level + 0.022f, -1.16f}, {x + edge, level + 0.022f, 1.16f},
                    0.021f, sign < 0 ? plum : ice);
            }
        }
        break;
    case 7:
        for (int i = 0; i < 3; ++i) {
            art.vault({0, -0.39f, (i - 1) * 0.62f}, 0.08f, i == 0 ? ice : plum, -i);
        }
        break;
    case 14:
        art.vault({0, -0.39f, 0.02f}, 0.34f, plum, 2);
        art.vault({0, -0.39f, -0.06f}, 1.93f, ice, -1);
        for (const float side : {-1.0f, 1.0f}) {
            art.block(Vector3(0, -0.53f, -0.06f) + radial(1.93f, side * 1.64f, 0),
                {0.34f, 0.14f, 0.34f}, 0.06f * side);
        }
        art.block({0, -0.42f, 0}, {0.65f, 0.10f, 0.43f}, 0.13f);
        art.beam({-0.62f, -0.42f, 0.43f}, {0.65f, -0.42f, 0.43f}, 0.024f, plum);
        break;
    case 9:
        art.block({0, -0.48f, 0}, {0.83f, 0.14f, 0.63f}, 0.11f);
        prism({0.24f, -0.36f, 0.04f}, 0.70f, 1.36f, 3, violet);
        art.block({-0.94f, -0.26f, 0.61f}, {0.31f, 0.27f, 0.25f}, 0.16f);
        art.beam({-0.71f, 0.09f, 0.54f}, {0.21f, 0.22f, 0.13f}, 0.028f, Color{"d3e7ff"});
        art.beam({0.31f, 0.26f, 0.10f}, {1.37f, 0.05f, -0.42f}, 0.023f, plum);
        art.beam({0.31f, 0.22f, 0.10f}, {1.31f, -0.08f, 0.50f}, 0.020f, ice);
        break;
    case 12:
        art.portal({0, -0.48f, 0}, 1.12f);
        break;
    case 10:
        for (int i = 0; i < 5; ++i) {
            const auto point = radial(i * 2.22f, i == 0 ? 0 : 0.64f + i * 0.085f, -0.43f);
            prism(point, 0.20f + (i == 0 ? 0.20f : 0.043f * (i % 3)), 1.41f - i * 0.18f,
                5, i % 3 ? violet : ice);
        }
        break;
    case 11:
        for (int i = 0; i < 3; ++i) {
            const auto center = Vector3((i - 1) * 0.65f, -0.10f + i * 0.10f, (i - 1) * 0.17f);
            for (int j = 0; j < 28; ++j) {
                const auto rim = [&](int k) {
                    const float t = k * tau / 28;
                    return center + radial(0.2f + 0.53f * i, 0.52f * std::cos(t), 0.45f * std::sin(t));
                };
                art.triangle(center + Vector3(0, 0, 0.24f), rim(j), rim(j+1), ice);
                art.beam(rim(j), rim(j+1), 0.022f, violet);
            }
        }
        break;
    case 13:
        for (int i = 0; i < 3; ++i) {
            const auto point = radial(tau * i / 3, 0.65f, -0.03f + i * 0.10f);
            art.sphere(point, 0.27f, i % 2 ? ice : violet);
            art.arc(point, 0.46f, 0.048f, 0, tau, ice);
        }
        break;
    case 15:
        for (int i = 0; i < 4; ++i) {
            orbit(1.27f - 0.23f * i, -0.32f + 0.25f * i, 0.087f, i % 2 ? ice : violet, i + 1);
            const auto foot = radial(i * 1.51f, 0.86f - i * 0.14f, -0.44f + i * 0.12f);
            art.block(foot, {0.15f, 0.13f + 0.12f * i, 0.18f}, i * 0.028f);
        }
        break;
    case 16:
        prism(Vector3(-0.59f,-0.40f,0.06f), 0.59f, 1.16f, 4, ice);
        prism(Vector3(0.63f,0.81f,-0.06f), 0.59f, -1.15f, 4, plum);
        break;
    case 17:
        for (int i = 0; i < 3; ++i) {
            orbit(1.08f - i * 0.16f, -0.35f + 0.29f * i, 0.15f, i % 2 ? amber : violet, 6);
        }
        art.sphere({0,0.34f,0}, 0.24f, amber);
        break;
    case 18: {
        const auto face = [](float y) { return Vector3(0.19f + 0.12f * y, y, 0.42f); };
        art.block({0.18f, 0.32f, 0}, {0.47f, 0.77f, 0.40f}, 0.23f);
        art.block({-0.57f, -0.20f, 0.20f}, {0.36f, 0.31f, 0.52f}, 0.11f);
        art.block({0.77f, -0.25f, -0.11f}, {0.35f, 0.22f, 0.55f}, 0.07f);
        art.beam(face(-0.39f), face(1.07f), 0.026f, violet);
        art.beam(face(-0.37f) + Vector3(0.09f, 0, 0), face(0.80f) + Vector3(0.09f, 0, 0), 0.016f, ice);
        break;
    }
    case 20:
        for (int i = 0; i < 5; ++i) {
            const auto point = radial(i * 0.98f, 0.70f, -0.35f + 0.24f * i);
            art.block({point.x, (point.y - 0.50f) * 0.5f, point.z}, {0.29f, (point.y + 0.50f) * 0.5f, 0.24f});
            art.arc(point, 0.39f, 0.39f, 0, tau, i % 2 ? ice : violet, 0.075f);
            prism(point, 0.11f, 0.27f, 4, plum);
        }
        break;
    case 21:
        orbit(1.30f, -0.37f, 0.19f, violet, 10);
        orbit(0.98f, -0.02f, 0.11f, ice, 7);
        orbit(0.69f, 0.27f, 0.071f, plum, 5);
        for (int i = 0; i < 6; ++i) {
            const float phase = i * tau / 6;
            const auto foot = radial(phase, 1.07f, -0.43f);
            const auto joint = radial(phase + 0.11f, 0.73f, -0.29f);
            art.beam(foot, joint, 0.028f, i % 2 ? ice : plum);
            art.beam(joint, radial(phase + 0.20f, 0.42f, -0.12f), 0.018f, violet);
        }
        art.sphere({0, -0.04f, 0}, 0.31f, violet);
        prism({0, -0.40f, 0}, 0.23f, 1.27f, 5, plum.lightened(0.22f));
        art.beam({-0.14f, -0.18f, 0.23f}, {0.12f, 0.82f, 0.06f}, 0.024f, Color{"ffc1fa"});
        break;
    default:
        break;
    }
    art.block({0, -0.57f, 0}, {1.62f, 0.10f, 1.24f}, 0.11f);
    art.beam({-1.50f, -0.51f, 1.24f}, {1.72f, -0.51f, 1.24f}, 0.018f, plum);
    art.beam({1.72f, -0.51f, 1.24f}, {1.72f, -0.51f, -1.24f}, 0.017f, ice);
    art.finish(parent);
}
} // namespace

void build_neon_preview(Node3D& parent, int mission, bool glow) {
    studio_lights(parent, glow ? 14.0f : 0.0f);
    landmark(parent, mission, 1.0f, glow);
    if (glow) {
        point_light(parent, {-0.86f, -0.10f, 0.65f}, Color{"ff33cf"}, 2.1f, 2.9f);
        point_light(parent, {1.03f, 0.03f, -0.03f}, Color{"2bd8ff"}, 1.85f, 2.6f);
        if (mission == 12 || mission == 21) {
            point_light(parent, {-0.61f, -0.36f, 1.02f}, Color{"ff6844"}, 0.93f, 2.1f);
        }
    }
    Sculpture stage(1, true, glow);
    stage.block({0, -0.77f, 0.2f}, {4.2f, 0.12f, 3.4f});
    stage.beam({-3.9f, -0.64f, 1.62f}, {3.9f, -0.64f, 1.62f}, 0.013f, plum);
    stage.finish(parent);
}

} // namespace gridelium::presentation
