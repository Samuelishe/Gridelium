#include "neon_environment.hpp"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/classes/surface_tool.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

using namespace godot;

namespace gridelium::presentation {
namespace {
constexpr float tau = 2 * std::numbers::pi_v<float>;
const Color violet(0.48f, 0.24f, 0.66f, 0.48f);
const Color plum(0.61f, 0.30f, 0.59f, 0.48f);
const Color ice(0.32f, 0.49f, 0.72f, 0.49f);
const Color dark(0.15f, 0.080f, 0.24f, 1);
const Color amber(0.73f, 0.36f, 0.27f, 0.62f);

Vector3 radial(float angle, float radius, float height) {
    return {std::cos(angle) * radius, height, std::sin(angle) * radius};
}

Ref<StandardMaterial3D> enamel(bool transparent) {
    Ref<StandardMaterial3D> result;
    result.instantiate();
    result->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
    result->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
    result->set_cull_mode(BaseMaterial3D::CULL_DISABLED);
    if (transparent) {
        result->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
        result->set_render_priority(-4);
    }
    return result;
}

struct Sculpture {
    Ref<SurfaceTool> solid, glass;
    float stage;
    bool miniature;
    int vertices[2]{};

    Sculpture(float extent, bool compact) : stage(extent), miniature(compact) {
        for (auto* mesh : {&solid, &glass}) {
            mesh->instantiate();
            (*mesh)->begin(Mesh::PRIMITIVE_TRIANGLES);
        }
    }

    void triangle(Vector3 a, Vector3 b, Vector3 c, Color color) {
        const bool transparent = color.a < 0.99f;
        auto& mesh = transparent ? glass : solid;
        const auto tint = miniature ? color.lightened(0.13f) : color;
        for (const auto point : {a, b, c}) {
            mesh->set_color(tint);
            mesh->add_vertex(point * stage);
            ++vertices[transparent];
        }
    }

    void face(Vector3 a, Vector3 b, Vector3 c, Vector3 d, Color color) {
        triangle(a, b, c, color);
        triangle(a, c, d, color);
    }

    void beam(Vector3 a, Vector3 b, float width, Color tint) {
        const auto ray = (b - a).normalized();
        auto side = ray.cross(Vector3(0, 1, 0)).normalized();
        if (side.length_squared() < 0.1f) {
            side = Vector3(1, 0, 0);
        }
        const auto up = side.cross(ray);
        for (int i = 0; i < 6; ++i) {
            const auto offset = [&](int point) {
                const float angle = tau * point / 6;
                return width * (side * std::cos(angle) + up * std::sin(angle));
            };
            const auto u = offset(i), v = offset(i + 1);
            face(a + u, b + u, b + v, a + v, tint.darkened(0.095f * i));
        }
    }

    void arc(Vector3 center, float radius, float width, float start, float span, Color tint, float depth = 0) {
        const int resolution = std::max(4, static_cast<int>(span * 14));
        for (int i = 0; i < resolution; ++i) {
            const float a = start + span * i / resolution;
            const float b = start + span * (i + 1) / resolution;
            const auto p = [&](float angle, float r, float y) { return center + radial(angle, r, y); };
            const auto inner_a = p(a, radius - width, 0), outer_a = p(a, radius, 0);
            const auto inner_b = p(b, radius - width, 0), outer_b = p(b, radius, 0);
            face(inner_a, outer_a, outer_b, inner_b, tint.darkened(0.10f * (1 + std::cos(a))));
            if (depth > 0) {
                const Vector3 drop(0, -depth, 0);
                face(outer_a, outer_b, outer_b + drop, outer_a + drop, tint.darkened(0.31f));
                face(inner_a, inner_b, inner_b + drop, inner_a + drop, tint.darkened(0.46f));
                beam(outer_a, outer_b, 0.005f, tint.lightened(0.27f));
                if (i == 0 || i == resolution - 1) {
                    face(inner_a, outer_a, outer_a + drop, inner_a + drop, tint.darkened(0.19f));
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
            const Vector3 edge(0, 0.095f, 0);
            face(a, b, b + edge, a + edge, Color(tint.r, tint.g, tint.b, tint.a * 0.38f));
            beam(a + edge, b + edge, 0.0065f, tint);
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
                face(p(row, col), p(row + 1, col), p(row + 1, col + 1), p(row, col + 1),
                    tint.darkened(0.22f * (1 + std::sin(col * tau / meridians) * std::sin(row * tau / parallels))));
            }
        }
    }

    void finish(Node3D& parent) {
        for (int i = 0; i < 2; ++i) {
            if (vertices[i] == 0) {
                continue;
            }
            auto& mesh = i == 0 ? solid : glass;
            mesh->index();
            auto* instance = memnew(MeshInstance3D);
            instance->set_mesh(mesh->commit());
            instance->set_material_override(enamel(i != 0));
            instance->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
            parent.add_child(instance);
        }
    }
};
} // namespace

Node3D* build_neon_environment(Node3D& parent, int mission, float extent, bool miniature) {
    Sculpture art(extent, miniature);
    const auto anchor = [&](float angle, float radius = 1.57f, float height = -0.80f) {
        return miniature ? radial(angle, radius * 0.74f, height + 0.35f) : radial(angle, radius, height);
    };
    const auto ring = [&](float radius, float height, float width, Color tint) {
        art.arc({0, height, 0}, radius, width, 0, tau, tint);
    };
    switch (mission) {
    case 1: // Искра
        for (float angle : {0.20f, 2.27f, 4.89f}) {
            const auto base = anchor(angle);
            auto a = base - Vector3(0.22f, 0, 0);
            for (int i = 0; i < 8; ++i) {
                const auto b = base + Vector3(-0.18f + i * 0.055f, 0.04f * std::sin(i * 2.4f), 0.025f * (i % 2));
                art.beam(a, b, 0.009f, violet.lightened(0.28f));
                a = b;
            }
            art.crystal(base - Vector3(0.29f, 0.04f, 0), 0.09f, 0.15f, 5, violet);
            art.crystal(a, 0.055f, 0.10f, 4, ice);
        }
        break;
    case 2: // Полярность
        for (int i = 0; i < 2; ++i) {
            const auto p = anchor(0.45f + i * tau / 2, 1.72f);
            art.sphere(p, 0.25f, i == 0 ? ice : plum);
            art.arc(p, 0.46f, 0.035f, 0.5f + i * 2, 4.7f, violet);
        }
        break;
    case 3: // Шлюз
        for (int i = 0; i < 4; ++i) {
            art.panel(anchor(0.3f + i * tau / 4), 0.8f + i * tau / 4, 0.60f, 0.53f, violet);
        }
        break;
    case 4: // Контур
        for (int i = 0; i < 6; ++i) {
            const auto a = anchor(i * tau / 6, 1.67f, -0.45f);
            const auto b = anchor((i + 0.65f) * tau / 6, 1.54f, -0.55f);
            art.beam(a, a.lerp(b, 0.44f) + Vector3(0, -0.10f, 0), 0.012f, violet);
            art.beam(a.lerp(b, 0.44f) + Vector3(0, -0.10f, 0), b, 0.012f, ice);
        }
        break;
    case 5: // Развилка
        for (float angle : {0.5f, 3.65f}) {
            const auto source = anchor(angle, 1.49f);
            const auto relay = anchor(angle, 1.72f, -0.59f);
            art.beam(source, relay, 0.037f, violet);
            for (float branch : {-0.23f, 0.11f, 0.36f}) {
                const auto end = anchor(angle + branch, 2, -0.58f - branch);
                art.beam(relay, end, 0.022f, ice);
                art.sphere(end, 0.055f, ice);
            }
        }
        break;
    case 6: // Транзит
        for (float sign : {-1.0f, 1.0f}) {
            for (int i = 0; i < 3; ++i) {
                const float x = sign * (1.34f + 0.14f * i);
                art.beam({x, -0.38f - 0.10f * i, -1.24f}, {x, -0.38f - 0.10f * i, 1.26f},
                    i == 1 ? 0.025f : 0.012f, i == 1 ? ice : violet);
            }
        }
        break;
    case 7: // Импульс
        for (int i = 0; i < 3; ++i) {
            ring(1.46f + i * 0.23f, -0.77f - 0.15f * i, 0.018f + i * 0.012f, violet.darkened(i * 0.08f));
        }
        for (float angle : {0.16f, 1.64f, 3.19f, 4.76f}) {
            art.panel(anchor(angle, 1.68f), angle + 1.57f, 0.34f, 0.56f, plum);
        }
        break;
    case 8: // Замкнутый контур
        for (int i = 0; i < 8; ++i) {
            const auto a = anchor(i * tau / 8, 1.56f, -0.49f);
            const auto b = anchor((i + 1) * tau / 8, 1.56f, -0.49f);
            art.beam(a, b, 0.034f, violet);
            art.sphere(a, 0.06f, violet);
        }
        ring(1.87f, -0.83f, 0.025f, plum);
        break;
    case 9: // Призма
        art.crystal(anchor(0.82f, 1.57f, -1.02f), 0.48f, 0.79f, 3, violet, 0.08f);
        art.crystal(anchor(3.4f), 0.23f, 0.45f, 3, ice);
        art.crystal(anchor(5.1f), 0.15f, 0.28f, 3, plum);
        break;
    case 10: // Кристаллический сад
        for (int i = 0; i < 4; ++i) {
            const auto base = anchor(0.23f + i * tau / 4, 1.69f, -0.90f);
            art.arc(base, 0.36f, 0.36f, 0, tau, dark, 0.065f);
            art.crystal(base, 0.115f, 0.64f, 5, violet);
            art.crystal(base + Vector3(-0.19f, 0, 0.13f), 0.065f, 0.33f, 5, plum, -0.06f);
            art.crystal(base + Vector3(0.15f, 0, -0.13f), 0.078f, 0.41f, 5, ice, 0.05f);
        }
        break;
    case 11: // Рефракция
        for (int i = 0; i < 4; ++i) {
            const auto center = anchor(i * tau / 4 + 0.5f, 1.64f);
            for (int j = 0; j < 24; ++j) {
                const auto point = [&](int k) {
                    const float angle = k * tau / 24;
                    return center + radial(i * 0.5f, std::cos(angle) * 0.31f, std::sin(angle) * 0.20f);
                };
                art.triangle(center + Vector3(0, 0.02f, 0.09f), point(j), point(j + 1), ice.darkened(0.25f));
                art.beam(point(j), point(j + 1), 0.012f, violet);
            }
        }
        break;
    case 12: // Спектр
        for (int i = 0; i < 7; ++i) {
            const Color tint = i % 3 == 0 ? ice : i % 3 == 1 ? plum : violet;
            art.crystal(anchor(0.16f + i * tau / 7, 1.66f, -0.68f), 0.12f + 0.02f * (i % 4),
                0.27f + 0.05f * (i % 3), 3 + i % 4, tint);
        }
        break;
    case 13: // Синхронизация
        for (int i = 0; i < 4; ++i) {
            const auto p = anchor(i * tau / 4, 1.63f, -0.58f);
            art.sphere(p, 0.13f, violet);
            art.arc(p + Vector3(0, -0.09f, 0), 0.24f, 0.024f, 0, tau, ice);
        }
        break;
    case 14: // Интерференция
        for (float sign : {-1.0f, 1.0f}) {
            const Vector3 a(sign * 1.49f, -0.55f, 0);
            art.wave(a, 1.35f, 2.0f, 0.13f, violet);
            art.wave(a, 1.79f, 2.1f, 0.16f, ice);
            art.wave(a + Vector3(0, -0.13f, 0), 1.58f, 1.8f, 0.11f, plum);
        }
        break;
    case 15: // Резонатор
        for (int i = 0; i < 5; ++i) {
            ring(1.22f + i * 0.19f, -0.65f - i * 0.13f, 0.029f, i % 2 ? violet : ice.darkened(0.28f));
        }
        break;
    case 16: // Инверсия
        for (int i = 0; i < 2; ++i) {
            const auto p = anchor(0.57f + i * tau / 2, 1.61f, i == 0 ? -0.90f : -0.28f);
            art.crystal(p, 0.31f, i == 0 ? 0.66f : -0.66f, 4, i == 0 ? ice : violet, 0);
            art.arc(p, 0.40f, 0.056f, i * tau / 2, 3.9f, dark, 0.06f);
        }
        break;
    case 17: // Перегрузка
        for (int i = 0; i < 12; ++i) {
            const float angle = i * tau / 12;
            art.arc({0, -0.61f - (i % 3) * 0.18f, 0}, 1.67f, 0.13f, angle, 0.43f, dark, 0.09f);
            art.beam(anchor(angle, 1.56f, -0.57f), anchor(angle + 0.21f, 1.74f, -0.46f), 0.027f,
                i % 3 ? violet : amber);
        }
        break;
    case 18: // Монолит
        for (float angle : {0.73f, 2.8f, 4.79f}) {
            const auto base = anchor(angle, 1.73f, -1.23f);
            art.crystal(base, 0.40f, 1.02f, 4, dark, 0);
            art.beam(base + Vector3(0.17f, 0.12f, 0.18f), base + Vector3(0.24f, 0.73f, 0.22f), 0.015f, violet);
        }
        break;
    case 19: // Конвергенция
        for (int i = 0; i < 6; ++i) {
            const float angle = i * tau / 6;
            const auto a = anchor(angle, 1.92f, -0.33f);
            const auto b = anchor(angle + 0.20f, 1.50f, -0.65f);
            const auto c = anchor(angle + 0.28f, 0.72f, -1.06f);
            art.beam(a, b, 0.055f, violet);
            art.beam(b, c, 0.027f, violet.darkened(0.26f));
            art.sphere(b, 0.075f, ice);
        }
        break;
    case 20: // Каскад
        for (int i = 0; i < 9; ++i) {
            const auto p = anchor(0.42f + i * tau / 10, 1.67f, -0.40f - 0.11f * i);
            art.arc(p, 0.23f + (i % 3) * 0.04f, 0.24f, 0, tau, dark.lightened(0.04f * (i % 3)), 0.077f);
            art.crystal(p, 0.085f, 0.16f, 4, violet);
        }
        break;
    case 21: // Ядро
        for (int ring_index = 0; ring_index < 3; ++ring_index) {
            const float height = -0.62f - ring_index * 0.31f;
            for (int i = 0; i < 12; ++i) {
                art.arc({0, height, 0}, 1.79f - ring_index * 0.22f, 0.155f, (i + 0.20f * ring_index) * tau / 12,
                    0.48f, dark.lightened(i % 3 == 0 ? 0.07f : 0.015f), 0.12f);
            }
        }
        art.sphere({0.22f, -1.20f, 0.19f}, 0.54f, Color(0.30f, 0.12f, 0.45f, 0.32f));
        art.sphere({0.22f, -1.20f, 0.19f}, 0.25f, violet);
        art.crystal({0.22f, -1.59f, 0.19f}, 0.18f, 0.69f, 5, amber);
        ring(0.77f, -1.18f, 0.030f, amber.darkened(0.32f));
        break;
    default:
        art.arc({0, -0.81f, 0}, 1.60f, 0.022f, 0.4f, 2.25f, violet);
        art.arc({0, -0.95f, 0}, 1.80f, 0.017f, 3.1f, 1.96f, violet);
        break;
    }
    art.finish(parent);
    if (miniature || (mission != 7 && mission != 13 && mission != 15 && mission != 17 && mission != 21)) {
        return nullptr;
    }
    auto* pulses = memnew(Node3D);
    parent.add_child(pulses);
    Sculpture lights(extent, false);
    constexpr int count = 4;
    for (int i = 0; i < count; ++i) {
        lights.sphere(radial(i * tau / count, 1.67f, -0.79f), 0.032f, mission == 21 ? amber : violet.lightened(0.29f));
    }
    lights.finish(*pulses);
    return pulses;
}

} // namespace gridelium::presentation
