#include "app.hpp"
#include "platform/books.hpp"

#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <array>
#include <fstream>
#include <locale>
#include <sstream>
#include <utility>

using namespace godot;

namespace gridelium::presentation {
namespace {
bool write_inspection(const Profiles& store, std::string_view line) {
    std::ofstream output(store.root() / "inspect-state.log", std::ios::app);
    output << line << '\n';
    output.close();
    return static_cast<bool>(output);
}

bool solve_fixture(Session& session, std::int64_t elapsed_ms) {
    const auto& puzzle = session.state().puzzle;
    session.resume(0);
    for (int cell = 0; cell < cells(puzzle.format); ++cell) {
        if (!puzzle.givens[cell]) {
            session.apply({ActionKind::Enter, cell, puzzle.solution[cell]}, elapsed_ms);
        }
    }
    return session.won();
}

std::optional<Puzzle> fixture_puzzle(const campaign::Mission& mission, campaign::Preset preset) {
    const auto type = campaign::puzzle_type(mission.rules);
    const auto difficulty = campaign::setup(mission, preset).difficulty;
    for (int i = 0; i < 8; ++i) {
        const auto seed = static_cast<std::uint64_t>(18460 + 17 * mission.number + i);
        if (auto puzzle = generate(type, Format::Classic, difficulty, seed)) {
            return puzzle;
        }
    }
    return std::nullopt;
}
} // namespace

bool GrideliumApp::open_inspection(const PackedStringArray& arguments) {
    const auto option = [&](const String& key, const String& fallback) {
        const auto prefix = key + String("=");
        for (const auto& value : arguments) {
            if (value.begins_with(prefix)) {
                return value.substr(prefix.length());
            }
        }
        return fallback;
    };
    const auto destination = option("--inspect-screen", "");
    if (destination.is_empty() || !player_store) {
        return false;
    }
    const auto theme_id = option("--inspect-theme", "neon").utf8();
    const auto* chapter = campaign::find_chapter(theme_id.get_data());
    const int mission_number = static_cast<int>(option("--inspect-mission", "7").to_int());
    const auto lang = option("--inspect-lang", "ru");
    const int choice = static_cast<int>(option("--inspect-preset", "0").to_int());
    const auto camera = option("--inspect-camera", "default");
    const auto fixture = option("--inspect-fixture", "empty");
    if (!chapter || choice < 0 || choice >= static_cast<int>(campaign::presets.size()) ||
        (lang != "ru" && lang != "en") || (fixture != "empty" && fixture != "populated" && !(fixture == "locked" && destination == "map"))) {
        return false;
    }
    const campaign::Mission* mission = nullptr;
    for (const auto& group : chapter->groups) {
        const auto found = std::ranges::find(group.missions, mission_number, &campaign::Mission::number);
        if (found != group.missions.end()) {
            mission = &*found;
            break;
        }
    }
    if (!mission) {
        return false;
    }

    const bool populated = fixture == "populated";
    auto preferences = player_preferences_data;
    preferences.russian = lang == "ru";
    preferences.controls.frontal = camera == "frontal";
    preferences.controls.edge_pan = false;
    preferences.controls.reduced_effects = arguments.has("--inspect-reduced-effects");
    preferences.sound = false;
    preferences.type = campaign::puzzle_type(mission->rules);
    if (!player_store->save_player_preferences(preferences)) {
        return false;
    }
    auto state = player_store->campaign_state();
    if (!state) {
        return false;
    }
    const auto preset = campaign::presets[choice];
    state->preferences.tutorial = TutorialStatus::Skipped;
    state->preferences.shell_theme = state->preferences.free_theme = chapter->theme;
    state->preferences.last_preset = preset;
    if (!player_store->save_campaign_preferences(state->preferences)) {
        return false;
    }
    apply_profile(preferences, std::nullopt);
    selected_chapter_id = chapter->id;
    selected_mission_id = mission->id;
    selected_campaign_preset = preset;
    if (populated && !player_store->create("Ada")) {
        return false;
    }

    const auto record_fixture = [&](const campaign::Mission& item, campaign::Preset level, int index) {
        const auto setup = campaign::setup(item, level);
        auto puzzle = fixture_puzzle(item, level);
        if (!puzzle) {
            return false;
        }
        Session solved(std::move(*puzzle), setup.assist, setup.assistance);
        const auto id = player_store->campaign_start(item.id, level, solved.snapshot(0), content_access());
        constexpr std::int64_t start = 1760000000000;
        if (!id || !solve_fixture(solved, 75000 + 26000 * index)) {
            return false;
        }
        auto record = player_store->campaign_finish(item.id, *id, solved.state(), start + index * 86400000LL);
        if (!record) {
            return false;
        }
        if (destination == "victory" && item.id == mission->id) {
            mission_result = *record;
        }
        return true;
    };
    if (populated && (destination == "map" || destination == "journal" || destination == "records" ||
                      destination == "prepare" || destination == "victory")) {
        int index = 0;
        for (const auto& group : chapter->groups) {
            for (const auto& item : group.missions) {
                if (item.id != mission->id && index < 5) {
                    if (!record_fixture(item, campaign::presets[index % campaign::presets.size()], index)) {
                        return false;
                    }
                    ++index;
                }
            }
        }
        if (destination == "map" || destination == "prepare") {
            auto puzzle = fixture_puzzle(*mission, preset);
            const auto setup = campaign::setup(*mission, preset);
            if (!puzzle || !player_store->campaign_start(mission->id, preset,
                Session(std::move(*puzzle), setup.assist, setup.assistance).snapshot(0), content_access())) {
                return false;
            }
        }
    }

    inspection_mode = true;
    inspect_progression = fixture == "locked";
    if (destination == "board" || destination == "pause") {
        auto puzzle = fixture_puzzle(*mission, preset);
        if (!puzzle) {
            return false;
        }
        start_mission({mission->id, preset}, std::move(*puzzle));
        if (!session || screen != Screen::Game) {
            return false;
        }
        if (camera == "zoom" && uses_neon_board()) {
            neon_board.zoom_at(game_layout().board_view.get_center(), 0.68f, neon_board.centers);
        } else if (camera == "orbit" && uses_neon_board()) {
            const auto point = game_layout().board_view.get_center();
            neon_board.begin(BoardSpace::Gesture::OrbitPending, point);
            neon_board.move(point + Vector2(96, -22), 0.0048f, neon_board.centers);
            neon_board.cancel_gesture();
        }
        if (destination == "pause") {
            pause();
            present_pause();
        }
    } else if (destination == "victory") {
        if (!record_fixture(*mission, preset, 9)) {
            return false;
        }
        playing_mission_id = mission->id;
        playing_preset = preset;
        show(Screen::Victory);
    } else if (destination == "editor" || destination == "preview" || (destination == "library" && populated)) {
        auto puzzle = fixture_puzzle(*mission, preset);
        if (!puzzle) {
            return false;
        }
        auto sample = book::make_book("Optical studies");
        const auto version = puzzle->generation;
        if (!book::add_object(sample, sample.pages.front().id, {22, 54, 165, 165},
            book::Sudoku{std::move(*puzzle), version, {}, {}})) {
            return false;
        }
        if (destination == "library") {
            if (!books::Library(*player_store).save(sample)) {
                return false;
            }
            show(Screen::BookLibrary);
        } else {
            book_exit = Screen::WorkshopHome;
            open_book(std::move(sample), false);
            if (destination == "preview") {
                show(Screen::BookPreview);
            }
        }
    } else {
        constexpr std::array screens{
            std::pair{"menu", Screen::Menu}, std::pair{"chapters", Screen::Chapters},
            std::pair{"map", Screen::Missions}, std::pair{"prepare", Screen::Mission},
            std::pair{"settings", Screen::Settings}, std::pair{"controls", Screen::Settings},
            std::pair{"journal", Screen::Statistics}, std::pair{"records", Screen::Rankings},
            std::pair{"profiles", Screen::Profiles}, std::pair{"free", Screen::Setup},
            std::pair{"workshop", Screen::WorkshopHome}, std::pair{"quick-print", Screen::Workshop},
            std::pair{"library", Screen::BookLibrary}
        };
        const auto item = std::ranges::find_if(screens, [&](const auto& entry) { return destination == entry.first; });
        if (item == screens.end()) {
            return false;
        }
        if (destination == "records") {
            ranking_theme = chapter->theme;
            ranking_scope = 1;
            ranking_chapter = static_cast<int>(chapter->theme);
        }
        if (destination == "controls") {
            settings_tab = 2;
        }
        if (destination == "quick-print") {
            quick_options.type = campaign::puzzle_type(mission->rules);
            quick_options.seed = 18460;
        }
        show(item->second);
    }
    const auto name = destination.utf8();
    return write_inspection(*player_store, std::string("GRIDELIUM_INSPECT_READY ") + name.get_data());
}

bool GrideliumApp::inspect_input(const Ref<InputEvent>& event) {
    if (!inspection_mode) {
        return false;
    }
    const Ref<InputEventKey> key = event;
    if (!key.is_valid() || !key->is_pressed() || key->is_echo() || key->get_physical_keycode() != KEY_F10) {
        return false;
    }
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << "{\"screen\":" << static_cast<int>(screen);
    if (screen == Screen::Workshop) {
        out << ",\"quick_ready\":" << (quick_book_current() ? "true" : "false");
    }
    SubViewport* exhibit = nullptr;
    if (classic_map && uses_neon_ui()) {
        const auto& map = *classic_map;
        exhibit = map.previews[map.tiles[map.selected].mission->number];
    } else if (classic_preparation && uses_neon_ui()) {
        exhibit = classic_preparation->neon_preview;
    }
    if (exhibit) {
        out << ",\"exhibit_draw_calls\":" << exhibit->get_render_info(Viewport::RENDER_INFO_TYPE_VISIBLE,
            Viewport::RENDER_INFO_DRAW_CALLS_IN_FRAME);
    }
    if (const auto* mission = campaign::find_mission(selected_mission_id)) {
        out << ",\"mission\":" << mission->number;
    }
    if (session) {
        const auto& data = session->state();
        out << ",\"history\":" << data.history.size() << ",\"cursor\":" << data.cursor;
    }
    if (screen == Screen::Game && session) {
        if (press && press->gesture == Gesture::Drag) {
            out << ",\"drop_allowed\":" << (accepts_drop(press->target.kind, cell_at(pointer)) ? "true" : "false");
        }
        if (refusal && now_ms() < refusal_until_ms) {
            constexpr std::array kinds{"Row", "Column", "Block", "ThermoOrder", "ThermoLow", "ThermoHigh",
                "ThermoSpace", "CageRepeat", "CageSum", "Fixed", "Occupied"};
            out << ",\"refusal\":\"" << kinds.at(static_cast<std::size_t>(refusal->kind)) << '"';
        }
    }
    if (screen == Screen::Game && uses_neon_board() && neon_board.visible()) {
        const auto& view = neon_board;
        const auto area = game_layout().board_view;
        const auto eye = view.camera->get_position();
        const auto basis = view.camera->get_basis().get_column(2);
        const auto vector = [&](Vector3 value) { out << '[' << value.x << ',' << value.y << ',' << value.z << ']'; };
        out << ",\"draw_calls\":" << view.viewport->get_render_info(Viewport::RENDER_INFO_TYPE_VISIBLE,
            Viewport::RENDER_INFO_DRAW_CALLS_IN_FRAME);
        out << ",\"span\":" << view.camera->get_size() << ",\"eye\":";
        vector(eye);
        out << ",\"axis\":";
        vector(basis);
        out << ",\"area\":[" << area.position.x << ',' << area.position.y << ',' << area.size.x << ',' << area.size.y << ']';
        out << ",\"tiles\":[";
        const auto& data = session->state();
        for (std::size_t cell = 0; cell < view.centers.size(); ++cell) {
            if (cell) {
                out << ',';
            }
            const auto p = neon_glyph_at(static_cast<int>(cell)).get_center() + area.position;
            const auto first_note = neon_glyph_at(static_cast<int>(cell), 1).get_center() + area.position;
            out << '[' << p.x << ',' << p.y << ',' << static_cast<int>(data.cells[cell].value)
                << ',' << static_cast<int>(data.puzzle.givens[cell]) << ',' << data.cells[cell].confirmed
                << ',' << data.cells[cell].notes << ',' << first_note.x << ',' << first_note.y << ']';
        }
        out << ']';
    }
    out << '}';
    if (!player_store || !write_inspection(*player_store, "GRIDELIUM_INSPECT_STATE " + out.str())) {
        UtilityFunctions::push_error("Could not write the isolated inspection snapshot.");
    }
    get_viewport()->set_input_as_handled();
    return true;
}

} // namespace gridelium::presentation
