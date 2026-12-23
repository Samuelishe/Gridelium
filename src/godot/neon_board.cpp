#include "app.hpp"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/input.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/sphere_mesh.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/classes/sub_viewport.hpp>
#include <godot_cpp/classes/surface_tool.hpp>
#include <godot_cpp/classes/texture_rect.hpp>
#include <godot_cpp/classes/viewport_texture.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

using namespace godot;

namespace gridelium::presentation {
namespace {

constexpr float half_tile = 0.46f;
constexpr float tile_top = 0.12f;
constexpr float pitch = 1.025f;
constexpr float block_gap = 0.24f;
constexpr float tube_height = 0.25f;
constexpr float pi = std::numbers::pi_v<float>;

const std::array tube_colors{Color::hex(0xd849f3ff), Color::hex(0x46d9ffff), Color::hex(0xac73ffff), Color::hex(0xf970cdff)};

Ref<StandardMaterial3D> surface(Color color, bool transparent = false, bool vertex_colors = false) {
    Ref<StandardMaterial3D> material;
    material.instantiate();
    material->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
    material->set_cull_mode(BaseMaterial3D::CULL_DISABLED);
    material->set_albedo(color);
    material->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, vertex_colors);
    if (transparent) {
        material->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
    }
    return material;
}

void face(SurfaceTool& mesh, Vector3 a, Vector3 b, Vector3 c, Color color) {
    for (const auto point : {a, b, c}) {
        mesh.set_color(color);
        mesh.add_vertex(point);
    }
}

void quad(SurfaceTool& mesh, Vector3 a, Vector3 b, Vector3 c, Vector3 d, Color color) {
    face(mesh, a, b, c, color);
    face(mesh, a, c, d, color);
}

Ref<ArrayMesh> tile_mesh() {
    const std::array<Vector2, 8> corners{{{-1, -0.82f}, {-0.82f, -1}, {0.82f, -1}, {1, -0.82f},
        {1, 0.82f}, {0.82f, 1}, {-0.82f, 1}, {-1, 0.82f}}};
    Ref<SurfaceTool> mesh;
    mesh.instantiate();
    mesh->begin(Mesh::PRIMITIVE_TRIANGLES);
    const auto point = [&](int index, float width, float height) {
        const auto p = corners[index % corners.size()] * width;
        return Vector3(p.x, height, p.y);
    };
    for (int i = 0; i < 8; ++i) {
        const auto next = i + 1;
        face(**mesh, Vector3(0, tile_top, 0), point(i, 0.416f, tile_top), point(next, 0.416f, tile_top),
             Color(0.19f, 0.16f, 0.32f, 0.95f));
        quad(**mesh, point(i, 0.416f, tile_top), point(next, 0.416f, tile_top),
             point(next, 0.45f, 0.104f), point(i, 0.45f, 0.104f),
             Color(0.96f, 0.68f, 1.0f, 0.86f));
        quad(**mesh, point(i, 0.45f, 0.104f), point(next, 0.45f, 0.104f),
             point(next, half_tile, 0.068f), point(i, half_tile, 0.068f), Color(0.32f, 0.23f, 0.55f, 0.82f));
        const Color glass = i >= 4 ? Color(0.41f, 0.23f, 0.68f, 0.84f) : Color(0.17f, 0.11f, 0.35f, 0.78f);
        quad(**mesh, point(i, half_tile, 0.068f), point(next, half_tile, 0.068f),
             point(next, half_tile, -0.12f), point(i, half_tile, -0.12f), glass);
        quad(**mesh, point(i, half_tile, -0.12f), point(next, half_tile, -0.12f),
             point(next, 0.43f, -0.16f), point(i, 0.43f, -0.16f), Color(0.80f, 0.41f, 0.94f, 0.64f));
    }
    return mesh->commit();
}

std::vector<Vector3> rounded_path(const Thermometer& path, const std::vector<Vector3>& centers) {
    const Vector3 height(0, tube_height, 0);
    std::vector<Vector3> result{centers[path.front()] + height};
    for (std::size_t i = 1; i + 1 < path.size(); ++i) {
        const auto corner = centers[path[i]] + height;
        const auto a = (centers[path[i - 1]] + height - corner).normalized();
        const auto b = (centers[path[i + 1]] + height - corner).normalized();
        if (a.dot(b) < -0.9f) {
            result.push_back(corner);
            continue;
        }
        const auto start = corner + a * 0.24f;
        const auto end = corner + b * 0.24f;
        for (int step = 0; step <= 5; ++step) {
            const float t = step / 5.0f;
            result.push_back(start.lerp(corner, t).lerp(corner.lerp(end, t), t));
        }
    }
    result.push_back(centers[path.back()] + height);
    return result;
}

Ref<ArrayMesh> tube_mesh(const std::vector<Vector3>& path, float radius, bool glow) {
    Ref<SurfaceTool> mesh;
    mesh.instantiate();
    mesh->begin(Mesh::PRIMITIVE_TRIANGLES);
    constexpr int sides = 10;
    const auto point = [&](std::size_t ring, int side) {
        const auto next = std::min(ring + 1, path.size() - 1);
        const auto previous = ring > 0 ? ring - 1 : ring;
        const auto tangent = (path[next] - path[previous]).normalized();
        const auto across = tangent.cross(Vector3(0, 1, 0));
        const float theta = 2 * pi * side / sides;
        return path[ring] + radius * (across * std::cos(theta) + Vector3(0, std::sin(theta), 0));
    };
    for (std::size_t i = 1; i < path.size(); ++i) {
        for (int k = 0; k < sides; ++k) {
            const float shine = 0.50f + 0.48f * std::abs(std::cos(2 * pi * (k + 0.5f) / sides));
            const Color glass(shine, shine, shine, glow ? 0.74f : 0.39f + 0.36f * shine);
            quad(**mesh, point(i - 1, k), point(i, k), point(i, k + 1), point(i - 1, k + 1), glass);
        }
    }
    return mesh->commit();
}

MeshInstance3D* piece(Node3D& stage, const Ref<Mesh>& mesh, const Ref<Material>& material, Vector3 point = {}) {
    auto* node = memnew(MeshInstance3D);
    node->set_mesh(mesh);
    node->set_material_override(material);
    node->set_position(point);
    stage.add_child(node);
    return node;
}

std::optional<float> hit_tile(Vector3 origin, Vector3 direction) {
    const auto clip = [](float position, float velocity, float low, float high, float& enter, float& exit) {
        if (std::abs(velocity) < 1e-5f) {
            return position >= low && position <= high;
        }
        const float a = (low - position) / velocity;
        const float b = (high - position) / velocity;
        enter = std::max(enter, std::min(a, b));
        exit = std::min(exit, std::max(a, b));
        return exit >= enter;
    };
    float enter = 0;
    float exit = std::numeric_limits<float>::max();
    constexpr float diagonal = half_tile * 1.82f;
    if (clip(origin.y, direction.y, -0.16f, tile_top, enter, exit) &&
        clip(origin.x, direction.x, -half_tile, half_tile, enter, exit) &&
        clip(origin.z, direction.z, -half_tile, half_tile, enter, exit) &&
        clip(origin.x + origin.z, direction.x + direction.z, -diagonal, diagonal, enter, exit) &&
        clip(origin.x - origin.z, direction.x - direction.z, -diagonal, diagonal, enter, exit)) {
        return enter;
    }
    return std::nullopt;
}

String digit_text(int value) { return String::num_int64(value); }

} // namespace

bool GrideliumApp::uses_neon_board() const {
    return board_theme == campaign::Theme::Neon && session.has_value();
}

void GrideliumApp::hide_neon_view() {
    if (neon_board.output) {
        neon_board.output->hide();
        neon_board.viewport->set_update_mode(SubViewport::UPDATE_DISABLED);
    }
    neon_board.panning = false;
}

void GrideliumApp::update_neon_view() {
    auto& view = neon_board;
    if (!uses_neon_board()) {
        hide_neon_view();
        return;
    }
    if (!view.viewport) {
        view.viewport = memnew(SubViewport);
        view.viewport->set_transparent_background(true);
        view.viewport->set_handle_input_locally(false);
        board_clip->add_child(view.viewport);
        view.pieces = memnew(Node3D);
        view.viewport->add_child(view.pieces);
        view.camera = memnew(Camera3D);
        view.viewport->add_child(view.camera);
        view.camera->make_current();
        view.output = memnew(TextureRect);
        view.output->set_texture(view.viewport->get_texture());
        view.output->set_expand_mode(TextureRect::EXPAND_IGNORE_SIZE);
        view.output->set_mouse_filter(MOUSE_FILTER_IGNORE);
        board_clip->add_child(view.output);
        board_clip->move_child(view.output, 0);
    }
    const auto& puzzle = session->state().puzzle;
    if (!view.puzzle || *view.puzzle != puzzle) {
        while (view.pieces->get_child_count() > 0) {
            auto* child = view.pieces->get_child(0);
            view.pieces->remove_child(child);
            child->queue_free();
        }
        view.puzzle = puzzle;
        view.focus = view.goal = {};
        view.frontal = player_preferences_data.controls.frontal;
        view.angle = view.frontal ? 1.0f : 0.0f;
        const int size = side(puzzle.format);
        const int count = cells(puzzle.format);
        const auto axis = [size](int index, int group) {
            return (index - (size - 1) * 0.5f) * pitch + (index / group - (size / group - 1) * 0.5f) * block_gap;
        };
        view.tiles.clear();
        view.centers.resize(count);
        view.lift.assign(count, 0);
        view.cage.assign(count, -1);
        view.sums.assign(count, 0);
        view.tubes.assign(count, -1);
        view.thermometers.clear();
        view.tube_lights.clear();
        const auto tile = tile_mesh();
        const std::array<Color, 7> finishes{Color{"a16cff"}, Color{"cc72ff"}, Color{"7ae5ff"}, Color{"ff839f"},
            Color{"95c9ff"}, Color{"92ffe1"}, Color{"ebb1ff"}};
        for (std::size_t i = 0; i < finishes.size(); ++i) {
            view.surfaces[i] = surface(finishes[i], true, true);
        }
        for (int cell = 0; cell < count; ++cell) {
            view.centers[cell] = {axis(cell % size, block_columns(puzzle.format)), 0,
                                 axis(cell / size, block_rows(puzzle.format))};
            view.tiles.push_back(piece(*view.pieces, tile, view.surfaces[0], view.centers[cell]));
        }
        const auto cap_mesh = [](float radius) {
            Ref<SphereMesh> mesh;
            mesh.instantiate();
            mesh->set_radius(radius);
            mesh->set_height(radius * 2);
            mesh->set_radial_segments(16);
            mesh->set_rings(8);
            return mesh;
        };
        const auto bulb_mesh = cap_mesh(0.225f);
        const auto tip_mesh = cap_mesh(0.117f);
        for (std::size_t i = 0; i < puzzle.thermometers.size(); ++i) {
            const auto& path = puzzle.thermometers[i];
            for (const int cell : path) {
                view.tubes[cell] = static_cast<int>(i);
            }
            const auto points = rounded_path(path, view.centers);
            Color tint = tube_colors[i % tube_colors.size()];
            auto glass = surface(tint, true, true);
            glass->set_render_priority(1);
            auto* tube = piece(*view.pieces, tube_mesh(points, 0.096f, false), glass);
            tint.a = 0.19f;
            auto halo = surface(tint, true, true);
            auto* light = piece(*view.pieces, tube_mesh(points, 0.151f, true), halo);
            view.thermometers.emplace_back(tube, light);
            view.tube_lights.push_back(halo);
            for (const bool bulb : {true, false}) {
                const auto& cap = bulb ? bulb_mesh : tip_mesh;
                tint.a = bulb ? 0.77f : 0.64f;
                auto gem_surface = surface(tint, true);
                gem_surface->set_render_priority(2);
                auto* gem = piece(*view.pieces, cap, gem_surface, bulb ? points.front() : points.back());
                gem->set_scale(Vector3(1, 0.65f, 1));
                tint = tint.lightened(0.45f);
                auto core_surface = surface(tint, true);
                core_surface->set_render_priority(3);
                auto* core = piece(*view.pieces, cap, core_surface,
                                   (bulb ? points.front() : points.back()) + Vector3(0, 0.065f, 0));
                core->set_scale(Vector3(0.62f, 0.46f, 0.62f));
                tint = tube_colors[i % tube_colors.size()];
            }
        }
        for (std::size_t i = 0; i < puzzle.cages.size(); ++i) {
            const auto& cage = puzzle.cages[i];
            for (const int cell : cage.cells) {
                view.cage[cell] = static_cast<int>(i);
            }
            view.sums[*std::ranges::min_element(cage.cells)] = cage.sum;
        }
        if (!puzzle.cages.empty()) {
            Ref<SurfaceTool> outlines;
            outlines.instantiate();
            outlines->begin(Mesh::PRIMITIVE_TRIANGLES);
            for (int id = 0; id < count; ++id) {
                const int x = id % size, y = id / size;
                const std::array neighbours{y > 0 ? id - size : -1, x + 1 < size ? id + 1 : -1,
                    y + 1 < size ? id + size : -1, x > 0 ? id - 1 : -1};
                const Color tint = tube_colors[view.cage[id] % tube_colors.size()].lightened(0.28f);
                for (int edge = 0; edge < 4; ++edge) {
                    const int other = neighbours[edge];
                    const Vector3 along = edge % 2 ? Vector3(0, 0, 1) : Vector3(1, 0, 0);
                    const Vector3 normal = edge % 2 ? Vector3(edge == 1 ? 1 : -1, 0, 0) :
                        Vector3(0, 0, edge == 0 ? -1 : 1);
                    const Vector3 center = view.centers[id] + Vector3(0, tile_top + 0.054f, 0);
                    if (other >= 0 && view.cage[id] == view.cage[other]) {
                        if (edge == 1 || edge == 2) {
                            const auto next = view.centers[other] - view.centers[id];
                            const auto join = center + next * 0.5f;
                            const auto length = next.length() * 0.5f - 0.34f;
                            quad(**outlines, join - normal * length - along * 0.033f,
                                 join + normal * length - along * 0.033f, join + normal * length + along * 0.033f,
                                 join - normal * length + along * 0.033f, tint);
                        }
                        continue;
                    }
                    for (int dash = -1; dash <= 1; ++dash) {
                        const auto middle = center + normal * 0.36f + along * (dash * 0.22f);
                        quad(**outlines, middle - along * 0.071f, middle + along * 0.071f,
                             middle + along * 0.071f + normal * 0.023f,
                             middle - along * 0.071f + normal * 0.023f, tint);
                    }
                }
            }
            piece(*view.pieces, outlines->commit(), surface(Color(1, 1, 1), false, true));
        }
    }
    const Vector2 extent = game_layout().board_view.size;
    view.viewport->set_size(Vector2i(extent.ceil()));
    view.output->set_size(extent);
    view.output->show();
    view.viewport->set_update_mode(SubViewport::UPDATE_ALWAYS);
    tick_neon(0);
}

void GrideliumApp::pan_neon(Vector2 motion) {
    auto& view = neon_board;
    if (!view.camera) {
        return;
    }
    const auto basis = view.camera->get_basis();
    auto right = basis.get_column(0);
    auto down = basis.get_column(2);
    right.y = down.y = 0;
    view.goal += right.normalized() * motion.x + down.normalized() * motion.y;
    const float limit = view.centers.back().x + 0.4f;
    view.goal.x = std::clamp(view.goal.x, -limit, limit);
    view.goal.z = std::clamp(view.goal.z, -limit, limit);
}

void GrideliumApp::tick_neon(double delta) {
    auto& view = neon_board;
    if (!uses_neon_board() || !view.viewport || !view.output->is_visible() || !session || session->paused()) {
        return;
    }
    const auto& controls = player_preferences_data.controls;
    const float dt = std::min(static_cast<float>(delta), 0.05f);
    const auto area = game_layout().board_view;
    if (dt > 0 && !confirmation && !file_dialog && !decimal_input && !view.panning) {
        auto& input = *Input::get_singleton();
        const auto held = [&](Binding binding) {
            const auto key = controls.keys[static_cast<std::size_t>(binding)] & key_code_mask;
            return input.is_physical_key_pressed(static_cast<Key>(key)) ? 1.0f : 0.0f;
        };
        Vector2 direction;
        if (!input.is_key_pressed(KEY_CTRL) && !input.is_key_pressed(KEY_ALT) && !input.is_key_pressed(KEY_SHIFT)) {
            direction = {held(Binding::Right) - held(Binding::Left), held(Binding::Down) - held(Binding::Up)};
        }
        if (controls.edge_pan && area.has_point(pointer) && target_at(pointer).kind == TargetKind::None) {
            const auto local = pointer - area.position;
            constexpr float band = 22;
            const auto edge = [](float position, float extent) {
                return std::clamp((position - extent + band) / band, 0.0f, 1.0f) -
                    std::clamp((band - position) / band, 0.0f, 1.0f);
            };
            direction += Vector2(edge(local.x, area.size.x), edge(local.y, area.size.y));
        }
        if (direction.length_squared() > 0) {
            pan_neon(direction.limit_length(1) * dt * (1.7f + controls.camera_speed * 1.45f));
        }
    }
    const float blend = delta > 0 ? 1 - std::exp(-dt * 10) : 1;
    view.focus = view.focus.lerp(view.goal, blend);
    view.angle = std::lerp(view.angle, view.frontal ? 1.0f : 0.0f, blend);
    const float yaw = std::lerp(0.67f, 0.0f, view.angle);
    const float tilt = std::lerp(0.85f, 1.27f, view.angle);
    const Vector3 offset(std::sin(yaw) * std::cos(tilt), std::sin(tilt), std::cos(yaw) * std::cos(tilt));
    const float aspect = area.size.x / std::max(1.0f, area.size.y);
    const float spread = std::cos(yaw) + std::sin(yaw);
    const float fit = std::max(10.4f * spread * std::sin(tilt) + 0.42f, 10.4f * spread / aspect + 0.42f);
    const float span = board_format() == Format::Classic ? fit : std::min(fit, area.size.y / 39.0f);
    view.camera->set_orthogonal(std::max(4.0f, span), 0.05f, 80);
    view.camera->set_position(view.focus + offset * 27);
    view.camera->look_at(view.focus);
    const int hover = neon_cell_at(pointer);
    const int active = selection_active ? selected : -1;
    const auto now = now_ms();
    const auto& data = session->state();
    const auto under_pointer = target_at(pointer);
    hover_value = eraser_active ? 0 : under_pointer.kind == TargetKind::Digit ?
        under_pointer.digit : value_at(hover, pointer);
    const int matching = data.assist.highlight ? (hover_value ? hover_value : keyboard_value) : 0;
    const int cage = active >= 0 ? view.cage[active] : -1;
    const int tube = active >= 0 ? view.tubes[active] : -1;
    const auto drag = press && press->gesture == Gesture::Drag ? press->target.kind : TargetKind::None;
    for (std::size_t i = 0; i < view.tiles.size(); ++i) {
        const int id = static_cast<int>(i);
        const bool conflict = now < effect_until_ms &&
            ((effect == Feedback::Blocked && std::ranges::find(blockers, id) != blockers.end()) ||
             (id == effect_cell && (effect == Feedback::CheckWrong || effect == Feedback::Blocked || effect == Feedback::Occupied)));
        const bool touched = id == hover;
        const bool chosen = id == active;
        const bool allowed = touched && (drag == TargetKind::None || accepts_drop(drag, hover));
        const int state = conflict ? 3 : chosen ? 2 : allowed ? 1 : cage >= 0 && view.cage[id] == cage ? 6 :
            matching && data.cells[id].value == matching ? 4 : data.cells[id].confirmed ? 5 : 0;
        if (view.tiles[i]->get_material_override() != view.surfaces[state]) {
            view.tiles[i]->set_material_override(view.surfaces[state]);
        }
        const float elevation = chosen && !controls.reduced_effects && view.cage[id] < 0 ? 0.046f : 0.0f;
        const float lift = std::lerp(view.lift[i], elevation, blend);
        if (std::abs(view.lift[i] - lift) > 0.0001f) {
            view.lift[i] = lift;
            view.tiles[i]->set_position(view.centers[i] + Vector3(0, lift, 0));
        }
    }
    for (std::size_t i = 0; i < view.thermometers.size(); ++i) {
        auto* light = view.thermometers[i].second;
        light->set_visible(!controls.reduced_effects && controls.glow > 0);
        Ref<StandardMaterial3D> halo = view.tube_lights[i];
        Color tint = tube_colors[i % tube_colors.size()];
        const bool selected_tube = static_cast<int>(i) == tube;
        Ref<StandardMaterial3D> glass = view.thermometers[i].first->get_material_override();
        glass->set_albedo(selected_tube ? tint.lightened(0.33f) : tint);
        tint.a = controls.glow * (selected_tube ? 0.092f : 0.045f);
        halo->set_albedo(tint);
        light->set_scale(Vector3(1, selected_tube ? 1.10f : 1.0f, 1));
    }
}

int GrideliumApp::neon_cell_at(Vector2 cursor) const {
    const auto& view = neon_board;
    const auto area = game_layout().board_view;
    if (!view.camera || !area.has_point(cursor)) {
        return -1;
    }
    const auto local = cursor - area.position;
    const auto origin = view.camera->project_ray_origin(local);
    const auto ray = view.camera->project_ray_normal(local);
    // Объём выбора повторяет скошенный контур. Его высота постоянна при анимации.
    int closest = -1;
    float distance = std::numeric_limits<float>::max();
    for (std::size_t i = 0; i < view.centers.size(); ++i) {
        if (const auto hit = hit_tile(origin - view.centers[i], ray); hit && *hit < distance) {
            closest = static_cast<int>(i);
            distance = *hit;
        }
    }
    return closest;
}

Rect2 GrideliumApp::neon_glyph_at(int cell, int digit) const {
    const auto& view = neon_board;
    if (cell < 0 || cell >= static_cast<int>(view.centers.size())) {
        return {};
    }
    const auto format = board_format();
    const int columns = block_columns(format), rows = block_rows(format);
    Vector3 point = view.centers[cell] + Vector3(0, tile_top + view.lift[cell], 0);
    const bool cage = view.cage[cell] >= 0;
    if (digit > 0) {
        const float x = ((digit - 1) % columns + 0.5f) / columns - 0.5f;
        const float z = ((digit - 1) / columns + 0.5f) / rows - 0.5f;
        point += Vector3(x * 0.81f, 0, z * (cage ? 0.57f : 0.81f) + (cage ? 0.13f : 0.0f));
    } else if (digit < 0) {
        point += Vector3(-0.20f, 0, -0.21f);
    } else if (cage) {
        point.z += 0.11f;
    }
    const float scale = view.viewport->get_size().y / view.camera->get_size();
    const Vector2 extent = (digit > 0 ? Vector2(side(format) > 9 ? 0.24f : 0.20f, 0.20f) :
        digit < 0 ? Vector2(0.31f, 0.23f) : Vector2(0.67f, cage ? 0.48f : 0.58f)) * scale;
    return Rect2(view.camera->unproject_position(point) - extent * 0.5f, extent);
}

int GrideliumApp::neon_note_at(int cell, Vector2 cursor) const {
    const auto p = cursor - game_layout().board_view.position;
    const auto& entry = session->state().cells[cell];
    int nearest = 0;
    float distance = 1e6f;
    for (int digit = 1; digit <= side(board_format()); ++digit) {
        const auto box = neon_glyph_at(cell, digit);
        const float next = box.get_center().distance_squared_to(p);
        if (next < distance && box.grow(1).has_point(p)) {
            nearest = digit;
            distance = next;
        }
    }
    return nearest && (entry.notes & (1u << nearest)) ? nearest : 0;
}

void GrideliumApp::draw_neon_digits() {
    const auto& view = neon_board;
    if (!view.camera || !view.puzzle) {
        return;
    }
    auto& canvas = *board_canvas;
    const auto& data = session->state();
    const auto type = data.puzzle.type;
    const auto area = game_layout().board_view;
    const int aimed = cell_at(pointer);
    const bool erasing = eraser_active || (press && press->gesture == Gesture::Drag && press->target.kind == TargetKind::Erase);
    const int erase_digit = erasing && aimed >= 0 ? note_at(aimed, pointer) : 0;
    const int matching = data.assist.highlight && !erasing ? (hover_value ? hover_value : keyboard_value) : 0;
    for (int i = 0; i < static_cast<int>(data.cells.size()); ++i) {
        const auto box = neon_glyph_at(i);
        if (!box.grow(40).intersects(Rect2(Vector2{}, area.size))) {
            continue;
        }
        const auto& cell = data.cells[i];
        if (selection_active && selected == i) {
            const auto center = view.centers[i] + Vector3(0, tile_top + view.lift[i] + 0.004f, 0);
            const auto point = [&](float x, float z) {
                return view.camera->unproject_position(center + Vector3(x, 0, z));
            };
            for (const float side : {-1.0f, 1.0f}) {
                for (const float end : {-1.0f, 1.0f}) {
                    canvas.draw_polyline(PackedVector2Array({point(side * 0.24f, end * 0.39f),
                        point(side * 0.39f, end * 0.39f), point(side * 0.39f, end * 0.24f)}),
                        Color{"bdefff"}, 1.6f, true);
                }
            }
        }
        const auto draw_digit = [&](int value, const Rect2& bounds, int size, Color tint) {
            centered_on(canvas, digit_text(value), Rect2(bounds.position + Vector2(1, 1), bounds.size), size, Color{"0c071b"});
            centered_on(canvas, digit_text(value), bounds, size, tint);
        };
        if (view.sums[i]) {
            const auto sum = neon_glyph_at(i, -1);
            draw_digit(view.sums[i], sum, std::max(9, static_cast<int>(sum.size.y * 0.96f)), Color{"f2c6fd"});
        }
        if (cell.value) {
            const auto tint = data.puzzle.givens[i] ? Color{"ffffff"} : cell.confirmed ? Color{"a7ffd9"} : Color{"72edff"};
            draw_digit(cell.value, box, std::max(11, static_cast<int>(box.size.y * (cell.value >= 10 ? 0.93f : 1.05f))), tint);
            if (cell.confirmed) {
                canvas.draw_circle(box.position + Vector2(box.size.x, 0), 2, Color{"cbffec"}, true, -1, true);
            }
        } else {
            for (int digit = 1; digit <= side(data.puzzle.format); ++digit) {
                if ((cell.notes & (1u << digit)) == 0) {
                    continue;
                }
                const auto slot = neon_glyph_at(i, digit);
                if (i == aimed && erase_digit == digit) {
                    canvas.draw_rect(slot, Color{"8b2949"});
                } else if (digit == matching) {
                    canvas.draw_circle(slot.get_center(), std::min(slot.size.x, slot.size.y) * 0.58f,
                        Color{"237380"}, true, -1, true);
                }
                const float scale = digit >= 10 || type == PuzzleType::Killer ? 0.91f : 1.03f;
                draw_digit(digit, slot, std::max(8, static_cast<int>(slot.size.y * scale)), Color{"e2d7fb"});
            }
        }
    }
}

void GrideliumApp::reveal_neon_cell() {
    auto& view = neon_board;
    if (!view.camera || selected < 0 || selected >= static_cast<int>(view.centers.size())) {
        return;
    }
    const auto bounds = Rect2(Vector2(25, 25), game_layout().board_view.size - Vector2(50, 50));
    if (!bounds.has_point(neon_glyph_at(selected).get_center())) {
        view.goal = view.centers[selected];
    }
}

} // namespace gridelium::presentation
