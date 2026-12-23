#pragma once

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/sub_viewport.hpp>
#include <godot_cpp/classes/texture_rect.hpp>

#include <array>
#include <optional>
#include <span>

namespace gridelium::presentation {

struct BoardSpace {
    enum class Gesture { None, OrbitPending, Orbit, Pan };

    void attach(godot::Control& clip);
    void show(godot::Rect2 bounds, int quality);
    void hide();
    void reset(bool frontal, float half_extent, bool fit_all);
    void cancel_gesture();
    void center();
    void begin(Gesture kind, godot::Vector2 pointer);
    void move(godot::Vector2 pointer, float sensitivity, std::span<const godot::Vector3> centers);
    void pan(godot::Vector2 pixels, bool immediate);
    void zoom_at(godot::Vector2 pointer, float steps, std::span<const godot::Vector3> centers);
    void update(float dt, std::span<const godot::Vector3> centers);
    [[nodiscard]] bool contains(godot::Vector2 position) const;
    [[nodiscard]] bool visible() const;
    [[nodiscard]] float pixels_per_unit() const;
    [[nodiscard]] godot::Vector2 project(godot::Vector3 point) const;
    [[nodiscard]] godot::Rect2 overlay(godot::Vector3 center, godot::Vector2 size) const;
    [[nodiscard]] int pick(godot::Vector2 pointer, std::span<const godot::Vector3> centers,
                           std::span<const float> lift) const;

    // Профиль используется и мешем, и пересечением луча с видимым объёмом.
    static constexpr int rim_points = 24;
    static constexpr std::array widths{0.416f, 0.448f, 0.46f, 0.46f, 0.435f};
    static constexpr std::array heights{0.12f, 0.106f, 0.075f, -0.105f, -0.148f};
    [[nodiscard]] static godot::Vector3 rim(int index, int layer);
    static constexpr float tile_top = heights.front();

    godot::SubViewport* viewport = nullptr;
    godot::TextureRect* output = nullptr;
    godot::Node3D* pieces = nullptr;
    godot::Camera3D* camera = nullptr;
    godot::Vector3 goal{};
    Gesture gesture = Gesture::None;

private:
    [[nodiscard]] godot::Vector3 plane_shift(godot::Vector2 pixels) const;
    void apply_camera();
    godot::Rect2 area{};
    godot::Vector3 focus{};
    godot::Vector2 drag_origin{}, drag_last{};
    float yaw = 0.62f;
    float tilt = 0.96f;
    float half_extent = 5;
    float zoom = 1;
    float target_zoom = 1;
    bool default_frontal = false;
    bool fit_all = true;
    std::optional<godot::Vector2> zoom_anchor;
};

} // namespace gridelium::presentation
