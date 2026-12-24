#include "app.hpp"
#include "neon_environment.hpp"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/input.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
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

constexpr float tile_top = BoardSpace::tile_top;
constexpr float pitch = 1.025f;
constexpr float block_gap = 0.24f;
constexpr float tube_height = 0.25f;
constexpr float pi = std::numbers::pi_v<float>;

const std::array tube_colors{Color::hex(0xf57df6ff), Color::hex(0x69e1ffff),
    Color::hex(0xb69affff), Color::hex(0xfeb38bff), Color::hex(0x9ce9c7ff)};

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
    Ref<SurfaceTool> mesh;
    mesh.instantiate();
    mesh->begin(Mesh::PRIMITIVE_TRIANGLES);
    const std::array finishes{Color{"221630"}, Color{"ef9cff"}, Color{"8e4f99"},
        Color{"3d294d"}, Color{"322442"}};
    for (int i = 0; i < BoardSpace::rim_points; ++i) {
        const auto a = BoardSpace::rim(i, 0);
        const auto b = BoardSpace::rim(i + 1, 0);
        for (const auto point : {Vector3(0, tile_top, 0), a, b}) {
            const float reflection = 0.08f * std::max(0.0f, -point.x - point.z);
            mesh->set_color(finishes[0].lightened(reflection));
            mesh->add_vertex(point);
        }
        for (int layer = 1; layer < static_cast<int>(finishes.size()); ++layer) {
            const auto tint = finishes[layer].darkened(0.13f * (1 + std::sin(i * 2 * pi / BoardSpace::rim_points)));
            quad(**mesh, BoardSpace::rim(i, layer - 1), BoardSpace::rim(i + 1, layer - 1),
                BoardSpace::rim(i + 1, layer), BoardSpace::rim(i, layer), tint);
        }
    }
    mesh->index();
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
        for (int step = 0; step <= 12; ++step) {
            const float t = step / 12.0f;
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
    constexpr int sides = 32;
    const auto point = [&](std::size_t ring, int side) {
        const auto next = std::min(ring + 1, path.size() - 1);
        const auto previous = ring > 0 ? ring - 1 : ring;
        const auto tangent = (path[next] - path[previous]).normalized();
        const auto across = tangent.cross(Vector3(0, 1, 0));
        const float theta = 2 * pi * side / sides;
        return path[ring] + radius * (across * std::cos(theta) + Vector3(0, std::sin(theta), 0));
    };
    const auto vertex = [&](std::size_t ring, int side) {
        const float angle = 2 * pi * (side % sides) / sides;
        const float reflection = std::max(0.0f, std::sin(angle) * 0.63f + std::cos(angle) * 0.77f);
        const float shade = 0.45f + 0.40f * reflection + 0.15f * std::pow(reflection, 7.0f);
        mesh->set_color(Color(shade, shade, shade, glow ? 0.56f : 0.40f + 0.37f * reflection));
        mesh->add_vertex(point(ring, side % sides));
    };
    for (std::size_t i = 1; i < path.size(); ++i) {
        for (int k = 0; k < sides; ++k) {
            vertex(i - 1, k);
            vertex(i, k);
            vertex(i, k + 1);
            vertex(i - 1, k);
            vertex(i, k + 1);
            vertex(i - 1, k + 1);
        }
    }
    mesh->index();
    return mesh->commit();
}

Ref<ArrayMesh> globe_mesh() {
    Ref<SurfaceTool> mesh;
    mesh.instantiate();
    mesh->begin(Mesh::PRIMITIVE_TRIANGLES);
    constexpr int meridians = 40;
    constexpr int parallels = 24;
    const Vector3 reflection = Vector3(-0.42f, 0.81f, -0.38f).normalized();
    const auto vertex = [&](int i, int j) {
        const float polar = pi * i / parallels;
        const float azimuth = 2 * pi * (j % meridians) / meridians;
        const Vector3 normal(std::sin(polar) * std::cos(azimuth), std::cos(polar),
            std::sin(polar) * std::sin(azimuth));
        const float light = std::max(0.0f, normal.dot(reflection));
        const float shade = 0.45f + 0.34f * light + 0.21f * std::pow(light, 10.0f);
        mesh->set_color(Color(shade, shade, shade, 0.62f + 0.34f * light));
        mesh->add_vertex(normal);
    };
    for (int i = 0; i < parallels; ++i) {
        for (int j = 0; j < meridians; ++j) {
            vertex(i, j);
            vertex(i + 1, j);
            vertex(i + 1, j + 1);
            vertex(i, j);
            vertex(i + 1, j + 1);
            vertex(i, j + 1);
        }
    }
    mesh->index();
    return mesh->commit();
}

MeshInstance3D* piece(Node3D& stage, const Ref<Mesh>& mesh, const Ref<Material>& material, Vector3 point = {}) {
    auto* node = memnew(MeshInstance3D);
    node->set_mesh(mesh);
    node->set_material_override(material);
    node->set_position(point);
    node->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
    stage.add_child(node);
    return node;
}


} // namespace

bool GrideliumApp::uses_neon_board() const {
    return board_theme == campaign::Theme::Neon && session.has_value();
}

void GrideliumApp::hide_neon_view() {
    neon_board.hide();
}

void GrideliumApp::update_neon_view() {
    auto& view = neon_board;
    if (!uses_neon_board() || screen != Screen::Game) {
        hide_neon_view();
        return;
    }
    view.attach(*board_clip);
    const auto& puzzle = session->state().puzzle;
    if (!view.puzzle || *view.puzzle != puzzle) {
        while (view.pieces->get_child_count() > 0) {
            auto* child = view.pieces->get_child(0);
            view.pieces->remove_child(child);
            child->queue_free();
        }
        view.puzzle = puzzle;
        view.mission = -1;
        view.scenery = view.pulses = nullptr;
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
        const std::array<Color, 7> finishes{Color{"db77ff"}, Color{"f995ff"}, Color{"8befff"}, Color{"ff839f"},
            Color{"95c9ff"}, Color{"92ffe1"}, Color{"ebb1ff"}};
        for (std::size_t i = 0; i < finishes.size(); ++i) {
            view.surfaces[i] = surface(finishes[i], false, true);
        }
        for (int cell = 0; cell < count; ++cell) {
            view.centers[cell] = {axis(cell % size, block_columns(puzzle.format)), 0,
                                 axis(cell / size, block_rows(puzzle.format))};
            view.tiles.push_back(piece(*view.pieces, tile, view.surfaces[0], view.centers[cell]));
        }
        view.reset(player_preferences_data.controls.frontal, view.centers.back().x + 0.46f,
            puzzle.format == Format::Classic);
        const auto cap_mesh = globe_mesh();
        std::array<Ref<StandardMaterial3D>, tube_colors.size()> cap_glass;
        std::array<Ref<StandardMaterial3D>, tube_colors.size()> cap_core;
        for (std::size_t i = 0; i < tube_colors.size(); ++i) {
            cap_glass[i] = surface(tube_colors[i], true, true);
            cap_glass[i]->set_cull_mode(BaseMaterial3D::CULL_BACK);
            cap_glass[i]->set_render_priority(2);
            cap_core[i] = surface(tube_colors[i].lightened(0.25f), false, true);
            cap_core[i]->set_cull_mode(BaseMaterial3D::CULL_BACK);
        }
        for (std::size_t i = 0; i < puzzle.thermometers.size(); ++i) {
            const auto& path = puzzle.thermometers[i];
            for (const int cell : path) {
                view.tubes[cell] = static_cast<int>(i);
            }
            const auto points = rounded_path(path, view.centers);
            Color tint = tube_colors[i % tube_colors.size()];
            auto glass = surface(tint, true, true);
            glass->set_cull_mode(BaseMaterial3D::CULL_FRONT);
            glass->set_render_priority(1);
            auto* tube = piece(*view.pieces, tube_mesh(points, 0.096f, false), glass);
            tint.a = 0.19f;
            auto halo = surface(tint, true, true);
            halo->set_cull_mode(BaseMaterial3D::CULL_FRONT);
            auto* light = piece(*view.pieces, tube_mesh(points, 0.137f, true), halo);
            auto core = surface(tint.darkened(0.32f), false, true);
            core->set_cull_mode(BaseMaterial3D::CULL_FRONT);
            piece(*view.pieces, tube_mesh(points, 0.057f, false), core);
            view.thermometers.emplace_back(tube, light);
            view.tube_lights.push_back(halo);
            for (const bool bulb : {true, false}) {
                const auto index = i % tube_colors.size();
                const auto center = bulb ? points.front() : points.back();
                const float radius = bulb ? 0.217f : 0.106f;
                auto* gem = piece(*view.pieces, cap_mesh, cap_glass[index], center);
                gem->set_scale(Vector3(1, 0.73f, 1) * radius);
                auto* core = piece(*view.pieces, cap_mesh, cap_core[index], center + Vector3(0, 0.022f, 0));
                core->set_scale(Vector3(0.55f, 0.53f, 0.55f) * radius);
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
    const auto* mission = campaign::find_mission(playing_mission_id);
    const int number = mission && playing_mission_id.starts_with("neon-") ? mission->number : 0;
    const auto& controls = player_preferences_data.controls;
    const bool glow = !controls.reduced_effects && controls.glow > 0;
    if (view.mission != number || view.scenery_glow != glow) {
        if (view.scenery) {
            view.pieces->remove_child(view.scenery);
            view.scenery->queue_free();
        }
        view.mission = number;
        view.scenery_glow = glow;
        view.scenery = memnew(Node3D);
        view.pieces->add_child(view.scenery);
        view.pulses = build_neon_environment(*view.scenery, number, view.centers.back().x + 0.46f, glow);
    }
    view.show(game_layout().board_view, controls.spatial_quality);
    tick_neon(0);
}

void GrideliumApp::tick_neon(double delta) {
    auto& view = neon_board;
    if (!uses_neon_board() || !view.visible() || !session || session->paused()) {
        return;
    }
    const auto& controls = player_preferences_data.controls;
    const float dt = std::min(static_cast<float>(delta), 0.05f);
    const auto area = game_layout().board_view;
    if (dt > 0 && !confirmation && !file_dialog && !decimal_input && view.gesture == BoardSpace::Gesture::None) {
        auto& input = *Input::get_singleton();
        const auto held = [&](Binding binding) {
            const auto key = controls.keys[static_cast<std::size_t>(binding)] & key_code_mask;
            return input.is_physical_key_pressed(static_cast<Key>(key)) ? 1.0f : 0.0f;
        };
        Vector2 direction;
        if (!input.is_key_pressed(KEY_CTRL) && !input.is_key_pressed(KEY_ALT) && !input.is_key_pressed(KEY_SHIFT)) {
            direction = {held(Binding::Right) - held(Binding::Left), held(Binding::Down) - held(Binding::Up)};
        }
        if (controls.edge_pan && view.contains(pointer) && target_at(pointer).kind == TargetKind::None) {
            const auto local = pointer - area.position;
            constexpr float band = 22;
            const auto edge = [](float position, float extent) {
                return std::clamp((position - extent + band) / band, 0.0f, 1.0f) -
                    std::clamp((band - position) / band, 0.0f, 1.0f);
            };
            direction += Vector2(edge(local.x, area.size.x), edge(local.y, area.size.y));
        }
        if (direction.length_squared() > 0) {
            view.pan(direction.limit_length(1) * dt * std::min(area.size.x, area.size.y)
                * (0.19f + controls.camera_speed * 0.085f), false);
        }
    }
    const float blend = delta > 0 ? 1 - std::exp(-dt * 10) : 1;
    view.update(dt, view.centers);
    if (view.pulses) {
        const bool dynamic = !controls.reduced_effects && controls.glow > 0;
        view.pulses->set_visible(dynamic);
        if (dynamic && dt > 0) {
            const float seconds = static_cast<float>(session->elapsed_ms(now_ms()) % 120000) / 1000.0f;
            if (view.mission == 7 || view.mission == 15 || view.mission == 17) {
                view.pulses->set_rotation({0, seconds * (2 * pi / 120), 0});
            } else {
                view.pulses->set_scale(Vector3(1, 1, 1) * (1 + 0.035f * std::sin(seconds * (2 * pi / 6))));
            }
        }
    }
    const int hover = neon_cell_at(pointer);
    const int active = selection_active ? selected : -1;
    const auto now = now_ms();
    const auto& data = session->state();
    const auto under_pointer = target_at(pointer);
    hover_value = eraser_active ? 0 : under_pointer.kind == TargetKind::Digit ?
        under_pointer.digit : value_at(hover, pointer);
    const int matching = data.assist.highlight ? (hover_value ? hover_value : keyboard_value) : 0;
    const bool rejected = now < effect_until_ms && effect == Feedback::Blocked && refusal;
    const bool cage_conflict = rejected && (refusal->kind == RefusalKind::CageRepeat || refusal->kind == RefusalKind::CageSum);
    const int cage = cage_conflict ? refusal->constraint : active >= 0 ? view.cage[active] : -1;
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
        const int state = conflict || (cage_conflict && view.cage[id] == cage) ? 3 : chosen ? 2 : allowed ? 1 : cage >= 0 && view.cage[id] == cage ? 6 :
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
        const bool tube_conflict = rejected && refusal->kind >= RefusalKind::ThermoOrder
            && refusal->kind <= RefusalKind::ThermoSpace && static_cast<int>(i) == refusal->constraint;
        const bool selected_tube = static_cast<int>(i) == tube;
        Ref<StandardMaterial3D> glass = view.thermometers[i].first->get_material_override();
        const auto next = tube_conflict ? Color{"ff859b"} : selected_tube ? tint.lightened(0.33f) : tint;
        if (glass->get_albedo() != next) {
            glass->set_albedo(next);
        }
        tint.a = controls.glow * (selected_tube ? 0.092f : 0.045f);
        if (halo->get_albedo() != tint) {
            halo->set_albedo(tint);
        }
    }
}

int GrideliumApp::neon_cell_at(Vector2 cursor) const {
    return neon_board.pick(cursor, neon_board.centers, neon_board.lift);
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
    if (digit > 0) {
        const auto center = view.project(point);
        const float x_step = center.distance_to(view.project(point + Vector3(0.81f / columns, 0, 0)));
        const float z_step = center.distance_to(view.project(point + Vector3(0, 0, (cage ? 0.57f : 0.81f) / rows)));
        const float step = std::min(x_step, z_step);
        const Vector2 extent(step * 0.95f, step * 0.91f);
        return {center - extent / 2, extent};
    }
    return view.overlay(point, digit < 0 ? Vector2(0.31f, 0.23f) : Vector2(0.67f, cage ? 0.48f : 0.58f));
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
    const auto area = game_layout().board_view;
    const auto size = area.size;
    constexpr float feather = 27.0f;
    const Color fog{"110a1e"};
    const Color clear(fog.r, fog.g, fog.b, 0);
    const auto edge = [&](Vector2 a, Vector2 b, Vector2 inward) {
        canvas.draw_polygon(PackedVector2Array({a, b, b + inward, a + inward}),
            PackedColorArray({fog, fog, clear, clear}));
    };
    edge({}, {size.x, 0}, {0, feather});
    edge({0, size.y}, size, {0, -feather});
    edge({}, {0, size.y}, {feather, 0});
    edge({size.x, 0}, size, {-feather, 0});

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
                return view.project(center + Vector3(x, 0, z));
            };
            for (const float side : {-1.0f, 1.0f}) {
                for (const float end : {-1.0f, 1.0f}) {
                    canvas.draw_polyline(PackedVector2Array({point(side * 0.24f, end * 0.39f),
                        point(side * 0.39f, end * 0.39f), point(side * 0.39f, end * 0.24f)}),
                        Color{"bdefff"}, 1.6f, true);
                }
            }
        }
        if (now_ms() < effect_until_ms && (effect == Feedback::Blocked || effect == Feedback::Occupied) &&
            (i == effect_cell || std::ranges::find(blockers, i) != blockers.end())) {
            const auto mark = box.get_center() + Vector2(0, box.size.y * 0.47f);
            const float radius = std::clamp(box.size.y * 0.19f, 2.0f, 9.0f);
            canvas.draw_line(mark - Vector2(radius, 0), mark + Vector2(radius, 0), Color{"ffbaca"}, 2, true);
        }
        const auto draw_digit = [&](int value, const Rect2& bounds, Color tint, NumberGlyphs::Role role) {
            number_glyphs.draw(canvas, campaign::Theme::Neon, value,
                Rect2(bounds.position + Vector2(1, 1), bounds.size), Color{"10071d"}, role);
            number_glyphs.draw(canvas, campaign::Theme::Neon, value, bounds, tint, role);
        };
        if (view.sums[i]) {
            const auto sum = neon_glyph_at(i, -1);
            draw_digit(view.sums[i], sum, Color{"f2c6fd"}, NumberGlyphs::Role::Small);
        }
        if (cell.value) {
            const bool wrong = effect == Feedback::CheckWrong && i == effect_cell && now_ms() < effect_until_ms;
            const auto tint = data.puzzle.givens[i] ? Color{"fff5ff"} : cell.confirmed ? Color{"a7ffd9"} :
                wrong ? Color{"ffb7ca"} : Color{"83eeff"};
            draw_digit(cell.value, box, tint, NumberGlyphs::Role::Display);
            const auto marker = box.get_center() + Vector2(box.size.x * 0.41f, -box.size.y * 0.30f);
            const float tick = std::clamp(box.size.y * 0.15f, 2.0f, 7.0f);
            if (cell.confirmed) {
                canvas.draw_polyline(PackedVector2Array({marker + Vector2(-tick, 0), marker + Vector2(0, tick * 0.55f),
                    marker + Vector2(tick, -tick * 0.65f)}), Color{"cbffec"}, 1.6f, true);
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
                draw_digit(digit, slot, Color{"e2d7fb"}, NumberGlyphs::Role::Small);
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
