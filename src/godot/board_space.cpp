#include "board_space.hpp"

#include <godot_cpp/classes/viewport_texture.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

using namespace godot;

namespace gridelium::presentation {
namespace {
constexpr float pi = std::numbers::pi_v<float>;
constexpr float default_yaw = 0.10f;
constexpr float default_tilt = 1.25f;

Vector3 at_plane(const Camera3D& camera, Vector2 point) {
    const auto origin = camera.project_ray_origin(point);
    const auto ray = camera.project_ray_normal(point);
    return origin - ray * (origin.y / ray.y);
}
} // namespace

void BoardSpace::attach(Control& clip) {
    if (viewport) {
        return;
    }
    viewport = memnew(SubViewport);
    viewport->set_transparent_background(true);
    viewport->set_use_own_world_3d(true);
    viewport->set_disable_input(true);
    clip.add_child(viewport);
    pieces = memnew(Node3D);
    viewport->add_child(pieces);
    camera = memnew(Camera3D);
    viewport->add_child(camera);
    camera->make_current();
    output = memnew(TextureRect);
    output->set_texture(viewport->get_texture());
    output->set_expand_mode(TextureRect::EXPAND_IGNORE_SIZE);
    output->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
    clip.add_child(output);
    clip.move_child(output, 0);
}

void BoardSpace::show(Rect2 bounds, int quality) {
    if (area != bounds) {
        zoom_anchor.reset();
        target_zoom = zoom;
    }
    area = bounds;
    viewport->set_size(Vector2i(bounds.size.ceil()));
    output->set_size(bounds.size);
    viewport->set_msaa_3d(static_cast<Viewport::MSAA>(quality));
    viewport->set_update_mode(SubViewport::UPDATE_WHEN_VISIBLE);
    output->show();
}

void BoardSpace::hide() {
    cancel_gesture();
    zoom_anchor.reset();
    target_zoom = zoom;
    if (output) {
        output->hide();
        viewport->set_update_mode(SubViewport::UPDATE_DISABLED);
    }
}

void BoardSpace::reset(bool frontal, float extent, bool fit) {
    goal = focus = {};
    target_zoom = zoom = 1;
    zoom_anchor.reset();
    cancel_gesture();
    half_extent = extent;
    fit_all = fit;
    default_frontal = frontal;
    yaw = frontal ? 0.0f : default_yaw;
    tilt = frontal ? 1.44f : default_tilt;
}

void BoardSpace::cancel_gesture() {
    gesture = Gesture::None;
}

void BoardSpace::center() {
    goal = {};
    target_zoom = zoom;
    zoom_anchor.reset();
}

void BoardSpace::begin(Gesture kind, Vector2 pointer) {
    gesture = kind;
    drag_origin = drag_last = pointer;
}

void BoardSpace::move(Vector2 pointer, float sensitivity, std::span<const Vector3> centers) {
    if (gesture == Gesture::OrbitPending) {
        if (pointer.distance_squared_to(drag_origin) < 36) {
            return;
        }
        gesture = Gesture::Orbit;
    }
    const auto delta = pointer - drag_last;
    drag_last = pointer;
    if (gesture == Gesture::Pan) {
        pan(-delta, true);
    } else if (gesture == Gesture::Orbit) {
        yaw = std::remainder(yaw - delta.x * sensitivity, 2 * pi);
        tilt = std::clamp(tilt + delta.y * sensitivity, 0.75f, 1.54f);
    }
    update(0, centers);
}

Vector3 BoardSpace::plane_shift(Vector2 pixels) const {
    const Vector2 middle = Vector2(viewport->get_size()) * 0.5f;
    return at_plane(*camera, middle + pixels) - at_plane(*camera, middle);
}

void BoardSpace::pan(Vector2 pixels, bool immediate) {
    const auto motion = plane_shift(pixels);
    goal += motion;
    if (immediate) {
        focus += motion;
    }
}

void BoardSpace::zoom_at(Vector2 pointer, float steps, std::span<const Vector3> centers) {
    target_zoom = std::clamp(target_zoom * std::exp(steps), 0.66f, 3.5f);
    zoom_anchor = pointer - area.position;
    update(1.0f / 60, centers);
}

void BoardSpace::apply_camera() {
    const float aspect = area.size.x / std::max(1.0f, area.size.y);
    const float spread = default_frontal ? 1.0f : (std::cos(default_yaw) + std::sin(default_yaw));
    const float height = default_frontal ? 1.0f : std::sin(default_tilt);
    const float diameter = 2 * half_extent * spread;
    const float fit = std::max(diameter * height, diameter / aspect) * 1.065f;
    const float span = fit_all ? fit : std::min(fit, area.size.y / 36.0f);
    camera->set_orthogonal(std::max(2.0f, span) / zoom, 0.05f, 150);
    const Vector3 offset(std::sin(yaw) * std::cos(tilt), std::sin(tilt), std::cos(yaw) * std::cos(tilt));
    camera->set_position(focus + offset * (35 + half_extent));
    camera->look_at(focus);
}

void BoardSpace::update(float dt, std::span<const Vector3> centers) {
    const auto blend = dt > 0 ? 1 - std::exp(-dt * 17) : 1.0f;
    focus = focus.lerp(goal, blend);
    apply_camera();
    if (zoom_anchor) {
        const Vector3 previous = at_plane(*camera, *zoom_anchor);
        zoom = std::lerp(zoom, target_zoom, blend);
        apply_camera();
        const auto shift = previous - at_plane(*camera, *zoom_anchor);
        goal += shift;
        focus += shift;
        apply_camera();
        if (std::abs(zoom - target_zoom) < 0.001f) {
            zoom_anchor.reset();
        }
    }
    // Внутри отступа должна остаться реальная клетка, в том числе возле диагональных углов.
    const Vector2 extent(viewport->get_size());
    const float margin = std::clamp(pixels_per_unit() * 1.6f, 24.0f, std::max(24.0f, 0.24f * std::min(extent.x, extent.y)));
    const Vector2 near(margin, margin);
    const Vector2 far = extent - near;
    auto constrain = [&]() {
        float nearest = std::numeric_limits<float>::max();
        Vector2 shift;
        for (const auto center : centers) {
            const auto point = project(center + Vector3(0, tile_top, 0));
            const auto correction = point - point.clamp(near, far);
            const auto distance = correction.length_squared();
            if (distance < nearest) {
                nearest = distance;
                shift = correction;
                if (nearest == 0) {
                    return Vector3{};
                }
            }
        }
        return plane_shift(shift);
    };
    const auto current = focus + constrain();
    focus = goal;
    apply_camera();
    goal += constrain();
    focus = current;
    apply_camera();
}

bool BoardSpace::contains(Vector2 position) const {
    return visible() && area.has_point(position);
}

bool BoardSpace::visible() const {
    return output && output->is_visible_in_tree();
}

float BoardSpace::pixels_per_unit() const {
    return viewport->get_size().y / camera->get_size();
}

Vector2 BoardSpace::project(Vector3 point) const {
    return camera->unproject_position(point);
}

Vector3 BoardSpace::rim(int index, int layer) {
    constexpr int per_corner = rim_points / 4;
    index %= rim_points;
    const int corner = index / per_corner;
    const auto base = corner * pi / 2;
    const auto angle = base + (index % per_corner) * (pi / 2) / (per_corner - 1);
    const auto width = widths[layer];
    const auto radius = 0.102f - (widths[2] - width);
    const auto center = widths[2] - 0.102f;
    return {std::copysign(center, std::cos(base + pi / 4)) + radius * std::cos(angle),
            heights[layer],
            std::copysign(center, std::sin(base + pi / 4)) + radius * std::sin(angle)};
}

Rect2 BoardSpace::overlay(Vector3 center, Vector2 size) const {
    const auto extent = size * pixels_per_unit();
    return {project(center) - extent / 2, extent};
}

int BoardSpace::pick(Vector2 pointer, std::span<const Vector3> centers, std::span<const float> lift) const {
    if (!contains(pointer)) {
        return -1;
    }
    const auto ray = camera->project_ray_normal(pointer - area.position);
    const auto origin = camera->project_ray_origin(pointer - area.position);
    const auto plane = at_plane(*camera, pointer - area.position);
    int hit = -1;
    float nearest = std::numeric_limits<float>::max();
    for (std::size_t i = 0; i < centers.size(); ++i) {
        if (std::abs(plane.x - centers[i].x) > 0.8f || std::abs(plane.z - centers[i].z) > 0.8f) {
            continue;
        }
        const Vector3 start = origin - centers[i] - Vector3(0, lift[i], 0);
        float enter = (tile_top - start.y) / ray.y;
        float exit = (heights.back() - start.y) / ray.y;
        for (int layer = 1; layer < static_cast<int>(heights.size()) && exit >= enter; ++layer) {
            for (int edge = 0; edge < rim_points && exit >= enter; ++edge) {
                const auto a = rim(edge, layer - 1);
                const auto b = rim(edge + 1, layer - 1);
                const auto c = rim(edge, layer);
                const auto normal = (b - a).cross(c - a);
                const float distance = normal.dot(start - a);
                const float speed = normal.dot(ray);
                if (std::abs(speed) < 1e-7f) {
                    if (distance > 0) {
                        exit = -1;
                    }
                } else if (speed < 0) {
                    enter = std::max(enter, -distance / speed);
                } else {
                    exit = std::min(exit, -distance / speed);
                }
            }
        }
        if (exit >= enter && enter < nearest) {
            nearest = enter;
            hit = static_cast<int>(i);
        }
    }
    return hit;
}

} // namespace gridelium::presentation
