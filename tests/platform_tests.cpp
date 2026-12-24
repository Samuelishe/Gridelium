#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "platform/file_io.hpp"
#include "platform/printing.hpp"
#include "platform/profiles.hpp"
#include "platform/storage.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>

namespace {

using namespace gridelium;

class ScratchDirectory {
public:
    ScratchDirectory() {
        static unsigned serial = 0;
        const auto clock = std::chrono::steady_clock::now().time_since_epoch().count();
        path = std::filesystem::temp_directory_path()
             / ("Gridelium-test-" + std::to_string(clock) + "-" + std::to_string(++serial));
        if (!std::filesystem::create_directory(path)) {
            throw std::runtime_error("Scratch path already exists");
        }
    }
    ~ScratchDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }

    ScratchDirectory(const ScratchDirectory&) = delete;
    ScratchDirectory& operator=(const ScratchDirectory&) = delete;

    std::filesystem::path path;
};

std::string read(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), {}};
}

void overwrite(const std::filesystem::path& path, std::string_view text) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output << text;
    output.close();
    REQUIRE(output.good());
}

Puzzle sample_puzzle(std::uint64_t seed = 6718) {
    const auto generated = generate(Difficulty::Easy, seed);
    REQUIRE(generated.has_value());
    return generated.value();
}

TEST_CASE("Killer snapshot keeps cages and action history alongside classic snapshots") {
    const ScratchDirectory scratch;
    const Storage storage(scratch.path);
    auto puzzle = sample_puzzle();
    const Session classic(puzzle, {}, AssistPreset::None);
    REQUIRE(storage.save_session(classic.state()));
    CHECK(storage.load_session().value()->state() == classic.state());

    puzzle.type = PuzzleType::Killer;
    puzzle.givens.assign(cell_count, 0);
    for (int cell = 0; cell < cell_count; ++cell) {
        puzzle.cages.push_back({puzzle.solution[cell], {cell}});
    }
    Session killer(std::move(puzzle), {}, AssistPreset::None);
    killer.resume(0);
    CHECK(killer.apply({ActionKind::AddNote, 0, 3}, 0).changed);
    CHECK(killer.apply({ActionKind::Enter, 1, 7}, 0).changed);
    CHECK(killer.apply({ActionKind::Undo}, 0).changed);
    REQUIRE(storage.save_session(killer.state()));
    CHECK(storage.load_session().value()->state() == killer.state());
}

int next_blank(const Puzzle& puzzle, int begin = 0) {
    for (int cell = begin; cell < cell_count; ++cell) {
        if (puzzle.givens[cell] == 0) {
            return cell;
        }
    }
    throw std::runtime_error("Fixture is missing an editable cell");
}

TEST_CASE("A saved copy from a locked cell restores as a one-cell edit") {
    const ScratchDirectory scratch;
    const Storage storage(scratch.path);
    auto puzzle = sample_puzzle();
    const int confirmed = next_blank(puzzle);
    const int target = next_blank(puzzle, confirmed + 1);
    const auto value = puzzle.solution[confirmed];
    Session game(std::move(puzzle), {false, true, 0, 1}, AssistPreset::Custom);
    game.resume(0);
    REQUIRE(game.apply({ActionKind::Reveal, confirmed}, 1).changed);
    REQUIRE(game.apply({ActionKind::TransferValue, target, value, confirmed, true}, 2).changed);
    REQUIRE(game.apply({ActionKind::Undo}, 3).changed);
    const auto snapshot = game.snapshot(4);
    REQUIRE(storage.save_session(snapshot));
    auto restored = storage.load_session();
    REQUIRE(restored.has_value());
    REQUIRE(restored->has_value());
    auto& loaded = **restored;
    CHECK(loaded.state() == snapshot);
    loaded.resume(5);
    REQUIRE(loaded.apply({ActionKind::Redo}, 6).changed);
    CHECK(loaded.state().cells[confirmed] == Cell{value, 0, true});
    CHECK(loaded.state().cells[target] == Cell{value, 0, false});
    REQUIRE(loaded.apply({ActionKind::Undo}, 7).changed);
    CHECK(loaded.state().cells[confirmed] == Cell{value, 0, true});
    CHECK(loaded.state().cells[target].value == 0);
}

TEST_CASE("Settings round-trip and a damaged primary falls back to its valid backup") {
    const ScratchDirectory scratch;
    const Storage storage(scratch.path);
    REQUIRE(storage.load_settings().value() == Settings{});

    const Settings first{false, true, false, DisplayMode::Borderless, 1600, 900};
    const Settings second{true, false, true, DisplayMode::Fullscreen, 1920, 1080};
    REQUIRE(storage.save_settings(first).has_value());
    REQUIRE(storage.save_settings(second).has_value());
    CHECK(storage.load_settings().value() == second);

    const auto settings_path = scratch.path / "settings.gsv";
    auto damaged = read(settings_path);
    REQUIRE_FALSE(damaged.empty());
    damaged[damaged.size() - 2] = '1';
    overwrite(settings_path, damaged);
    CHECK(storage.load_settings().value() == first);
    overwrite(scratch.path / "settings.gsv.bak", "invalid record");
    REQUIRE_FALSE(storage.load_settings().has_value());
    CHECK(storage.load_settings().error() == std::errc::illegal_byte_sequence);
}

TEST_CASE("An interrupted or rejected replacement leaves the previous playable session") {
    const ScratchDirectory scratch;
    const Storage storage(scratch.path);
    REQUIRE_FALSE(storage.load_session().value().has_value());

    Session first(sample_puzzle(), preset(AssistPreset::Low), AssistPreset::Low);
    Session second(sample_puzzle(9934), preset(AssistPreset::Medium), AssistPreset::Medium);
    REQUIRE(storage.save_session(first.state()).has_value());

    auto invalid = second.state();
    invalid.cursor = 17;
    CHECK_FALSE(storage.save_session(invalid).has_value());
    REQUIRE(storage.load_session().value()->state() == first.state());

    const auto backup = scratch.path / "play.gsv.bak";
    REQUIRE(std::filesystem::create_directory(backup));
    CHECK_FALSE(storage.save_session(second.state()).has_value());
    REQUIRE(storage.load_session().value()->state() == first.state());
    REQUIRE(std::filesystem::remove(backup));
    REQUIRE(storage.save_session(second.state()).has_value());
    REQUIRE(storage.load_session().value()->state() == second.state());

    overwrite(scratch.path / "play.gsv", "incomplete update");
    REQUIRE(storage.load_session().value()->state() == first.state());
}

TEST_CASE("Resume restores notes, immutable confirmation, helper use, time and redo cursor") {
    const ScratchDirectory scratch;
    const Storage storage(scratch.path);
    const auto puzzle = sample_puzzle();
    Session session(puzzle, preset(AssistPreset::Medium), AssistPreset::Medium);
    const int first = next_blank(puzzle);
    const int second = next_blank(puzzle, first + 1);
    const int third = next_blank(puzzle, second + 1);

    session.resume(100);
    REQUIRE(session.apply({ActionKind::AddNote, first, 6}, 110).changed);
    REQUIRE(session.apply({ActionKind::Enter, first, puzzle.solution[first]}, 120).changed);
    REQUIRE(session.apply({ActionKind::Reveal, second}, 130).changed);
    REQUIRE(session.apply({ActionKind::AddNote, third, 8}, 140).changed);
    REQUIRE(session.apply({ActionKind::Undo}, 150).changed);
    const auto saved = session.snapshot(285);
    REQUIRE(storage.save_session(saved).has_value());

    auto restored = storage.load_session().value();
    REQUIRE(restored.has_value());
    CHECK(restored->paused());
    CHECK(restored->state() == saved);
    CHECK(restored->elapsed_ms(1000) == 185);
    CHECK(restored->can_redo());
    CHECK(restored->state().cells[second].confirmed);
    CHECK(restored->state().reveals_used == 1);
    restored->resume(500);
    CHECK(restored->apply({ActionKind::Redo}, 501).changed);
    CHECK(restored->apply({ActionKind::Erase, first}, 502).changed);
    CHECK(restored->state().cells[first].notes == (1 << 6));
}

TEST_CASE("Completion retains only compact result files and cannot restore a completed grid") {
    const ScratchDirectory scratch;
    const Storage storage(scratch.path);
    const auto puzzle = sample_puzzle();
    Session session(puzzle, preset(AssistPreset::High), AssistPreset::High);
    REQUIRE(storage.save_session(session.state()).has_value());
    session.resume(100);
    for (int cell = 0; cell < cell_count; ++cell) {
        if (puzzle.givens[cell] == 0) {
            REQUIRE(session.apply({ActionKind::Enter, cell, puzzle.solution[cell]}, 300).changed);
        }
    }
    REQUIRE(session.won());
    REQUIRE(storage.finish_session(session.snapshot(800)).has_value());
    CHECK_FALSE(storage.load_session().value().has_value());
    CHECK(read(scratch.path / "play.gsv").size() < 128);
    CHECK(read(scratch.path / "play.gsv.bak").size() < 128);
    overwrite(scratch.path / "play.gsv", "damaged completed state");
    CHECK_FALSE(storage.load_session().value().has_value());
}

TEST_CASE("The known Windows path and storage I/O errors are distinct") {
    const ScratchDirectory scratch;
    const auto file = scratch.path / "regular-file";
    overwrite(file, "not a directory");
    const Storage broken(file);
    CHECK_FALSE(broken.save_settings(Settings{}).has_value());
    CHECK_FALSE(broken.load_settings().has_value());
#ifdef _WIN32
    const auto actual = data_root();
    REQUIRE(actual.has_value());
    CHECK(actual->filename() == "Gridelium");
    if (const wchar_t* local = _wgetenv(L"LOCALAPPDATA")) {
        CHECK(std::filesystem::equivalent(actual->parent_path(), local));
    }
#endif
}

TEST_CASE("A4 layout and vector PDF use the current puzzle and matching optional answer") {
    const ScratchDirectory scratch;
    auto puzzle = sample_puzzle();
    const auto puzzle_only = make_print_document(puzzle, false);
    const auto with_answer = make_print_document(puzzle, true);
    REQUIRE(puzzle_only.pages.size() == 1);
    REQUIRE(with_answer.pages.size() == 2);
    const auto& first = with_answer.pages.front();
    const auto& last = with_answer.pages.back();
    CHECK(first.width_mm == 210);
    CHECK(first.height_mm == 297);
    CHECK(last.width_mm == 210);
    CHECK(last.height_mm == 297);
    CHECK(first.strokes.at(0).width_mm > first.strokes.at(2).width_mm);
    CHECK(first.strokes.at(0).y2_mm - first.strokes.at(0).y1_mm == 162);
    CHECK(last.strokes.at(0).y2_mm - last.strokes.at(0).y1_mm == 90);
    CHECK(first.strokes.size() == puzzle_only.pages.front().strokes.size());

    puzzle.givens = puzzle.solution;
    const auto solution_full_size = make_print_document(puzzle, false);
    const auto& full = solution_full_size.pages.front();
    REQUIRE(full.strokes.size() == last.strokes.size());
    for (std::size_t i = 20; i < last.strokes.size(); ++i) {
        const auto& normal = full.strokes[i];
        const auto& small = last.strokes[i];
        CHECK(small.x1_mm == doctest::Approx((normal.x1_mm - 24.0) * 90.0 / 162.0 + 60.0));
        CHECK(small.y1_mm == doctest::Approx((normal.y1_mm - 57.0) * 90.0 / 162.0 + 57.0));
    }

    const auto file = scratch.path / std::filesystem::path(u8"лист.pdf");
    REQUIRE(export_pdf(with_answer, file).has_value());
    const auto pdf = read(file);
    CHECK(pdf.starts_with("%PDF-1.4"));
    CHECK(pdf.ends_with("%%EOF\n"));
    CHECK(pdf.find("/Count 2") != std::string::npos);
    CHECK(pdf.find("/MediaBox [0 0 595.276 841.890]") != std::string::npos);
    CHECK(pdf.find("/Subtype /Image") == std::string::npos);
    CHECK(pdf.find(" m ") != std::string::npos);
    const auto xref_position = pdf.rfind("startxref\n") + sizeof("startxref\n") - 1;
    CHECK(pdf.substr(std::stoul(pdf.substr(xref_position)), 4) == "xref");
    CHECK_FALSE(export_pdf({}, file).has_value());
    CHECK(read(file) == pdf);
}

SessionSnapshot complete_game(Session& session, std::int64_t begin, std::int64_t end) {
    session.resume(begin);
    for (int cell = 0; cell < cell_count; ++cell) {
        const auto& puzzle = session.state().puzzle;
        if (puzzle.givens[cell] == 0 && session.state().cells[cell].value != puzzle.solution[cell]) {
            REQUIRE(session.apply({ActionKind::Enter, cell, puzzle.solution[cell]}, end).changed);
        }
    }
    REQUIRE(session.won());
    return session.snapshot(end);
}

TEST_CASE("R2 catalog uses stable IDs, Unicode names and isolated preferences and sessions") {
    const ScratchDirectory scratch;
    std::string old_id;
    std::string attempt_id;
    const GlobalPreferences display{DisplayMode::Fullscreen, 1600, 900};
    Session first(sample_puzzle(200), preset(AssistPreset::None), AssistPreset::None);
    Session second(sample_puzzle(201), preset(AssistPreset::High), AssistPreset::High);
    {
        auto profiles = Profiles::open(scratch.path).value();
        CHECK(profiles.profiles().empty());
        CHECK(profiles.active_id().empty());
        CHECK(profiles.global_preferences() == GlobalPreferences{});
        CHECK(profiles.create("   ").error() == std::errc::invalid_argument);
        CHECK(profiles.create("A\nB").error() == std::errc::invalid_argument);
        CHECK(profiles.create(std::string(41, 'a')).error() == std::errc::invalid_argument);
        CHECK(profiles.create("\xC0\xAF").error() == std::errc::invalid_argument);

        const auto alice = profiles.create("  Алёна　").value();
        CHECK(alice.name == "Алёна");
        old_id = alice.id;
        CHECK(alice.id.size() == 32);
        CHECK(profiles.active_id() == alice.id);
#ifdef _WIN32
        CHECK(profiles.create("АЛЁНА").error() == std::errc::file_exists);
#endif
        const auto bob = profiles.create("仁 👋").value();
        REQUIRE(bob.id != alice.id);
        CHECK(profiles.active_id() == alice.id);
        CHECK(profiles.rename(alice.id, bob.name).error() == std::errc::file_exists);
        REQUIRE(profiles.rename(alice.id, "Алёна В.").has_value());
        CHECK(profiles.profiles().front() == Profile{alice.id, "Алёна В."});
        CHECK_FALSE(profiles.activate("../settings.gsv").has_value());
        CHECK(profiles.active_id() == alice.id);

        PlayerPreferences prefs;
        prefs.russian = false;
        prefs.sound = false;
        prefs.drag_digits = true;
        REQUIRE(profiles.save_global_preferences(display).has_value());
        REQUIRE(profiles.save_player_preferences(prefs).has_value());
        attempt_id = profiles.start_attempt(first.state()).value();
        CHECK(profiles.player_preferences().value().assist == first.state().assist);

        CHECK(profiles.player_preferences(bob.id).value() == PlayerPreferences{});
        CHECK_FALSE(profiles.load_attempt(bob.id).value().has_value());
        REQUIRE(profiles.activate(bob.id).has_value());
        const auto bob_attempt = profiles.start_attempt(second.state()).value();
        REQUIRE(bob_attempt != attempt_id);
        CHECK(profiles.load_attempt().value()->session.state() == second.state());
        CHECK(profiles.load_attempt(alice.id).value()->session.state() == first.state());
        CHECK(profiles.global_preferences() == display);
        CHECK_FALSE(profiles.save_attempt(attempt_id, first.state()).has_value());
        REQUIRE(profiles.activate(alice.id).has_value());
    }
    auto reopened = Profiles::open(scratch.path).value();
    CHECK(reopened.active_id() == old_id);
    CHECK(reopened.load_attempt().value()->id == attempt_id);
    CHECK(reopened.load_attempt().value()->session.state() == first.state());
    CHECK(reopened.player_preferences().value().drag_digits);
    CHECK_FALSE(reopened.player_preferences().value().russian);
    CHECK_FALSE(reopened.player_preferences().value().sound);
    CHECK(reopened.global_preferences() == display);
}

TEST_CASE("R2 writer lock prevents a second handle and releases independently per data root") {
    const ScratchDirectory first;
    const ScratchDirectory second;
    {
        auto holder = Profiles::open(first.path);
        REQUIRE(holder.has_value());
        auto denied = Profiles::open(first.path);
        REQUIRE_FALSE(denied.has_value());
        CHECK(denied.error() == std::errc::device_or_resource_busy);
        auto other = Profiles::open(second.path);
        CHECK(other.has_value());
#ifdef _WIN32
        CHECK_FALSE(Storage(first.path).save_settings(Settings{}).has_value());
#endif
    }
    CHECK(Profiles::open(first.path).has_value());
}

TEST_CASE("R2 preserves the active player on a failed switch and rejects newer records") {
    const ScratchDirectory scratch;
    auto profiles = Profiles::open(scratch.path).value();
    const auto first = profiles.create("First").value();
    const auto second = profiles.create("Second").value();
    const auto target = scratch.path / "profiles" / second.id / "player.gsv";
    overwrite(target, platform::pack_record("PLAYER", "Future payload", 6));
    REQUIRE_FALSE(profiles.activate(second.id).has_value());
    CHECK(profiles.activate(second.id).error() == std::errc::protocol_not_supported);
    CHECK(profiles.active_id() == first.id);
    CHECK(profiles.player_preferences().value() == PlayerPreferences{});
}

TEST_CASE("R2 migration imports R1 preferences, exactly one prior result and exact paused state") {
    const ScratchDirectory scratch;
    const Storage legacy(scratch.path);
    const Settings old{false, true, false, DisplayMode::Borderless, 1600, 900};
    REQUIRE(legacy.save_settings(old).has_value());

    const auto low = preset(AssistPreset::Low);
    Session previous(sample_puzzle(300), low, AssistPreset::Low);
    const auto previous_finish = complete_game(previous, 100, 5340);
    REQUIRE(legacy.finish_session(previous_finish).has_value());

    const Assist custom{false, true, 8, 4};
    const auto puzzle = sample_puzzle(301);
    Session current(puzzle, custom, AssistPreset::Custom);
    const auto a = next_blank(puzzle);
    const auto b = next_blank(puzzle, a + 1);
    current.resume(100);
    REQUIRE(current.apply({ActionKind::AddNote, a, 6}, 200).changed);
    REQUIRE(current.apply({ActionKind::Enter, a, puzzle.solution[a]}, 300).changed);
    REQUIRE(current.apply({ActionKind::Reveal, b}, 400).changed);
    REQUIRE(current.apply({ActionKind::Undo}, 500).changed);
    const auto snapshot = current.snapshot(9436);
    REQUIRE(legacy.save_session(snapshot).has_value());
    const auto old_settings = read(scratch.path / "settings.gsv");
    const auto old_record = read(scratch.path / "play.gsv");

    std::string profile_id;
    std::string legacy_attempt_id;
    std::vector<AttemptResult> history;
    {
        auto profiles = Profiles::open(scratch.path).value();
        REQUIRE(profiles.profiles().size() == 1);
        CHECK(profiles.profiles().front().name == "Player");
        CHECK(profiles.global_preferences() == GlobalPreferences{old.display, old.width, old.height});
        CHECK(profiles.player_preferences().value()
            == PlayerPreferences{old.russian, old.sound, old.drag_digits, puzzle.difficulty, AssistPreset::Custom, custom});
        profile_id = profiles.active_id();
        const auto attempt = profiles.load_attempt().value();
        REQUIRE(attempt.has_value());
        legacy_attempt_id = attempt->id;
        CHECK(attempt->session.paused());
        CHECK(attempt->session.state() == snapshot);
        CHECK(attempt->session.can_redo());
        history = profiles.history().value();
        REQUIRE(history.size() == 1);
        CHECK(history.front().elapsed_ms == 5240);
        CHECK(history.front().assist == low);
        CHECK_FALSE(history.front().completed_unix_ms.has_value());
        CHECK(history.front().attempt_id != legacy_attempt_id);
    }
    // Моделируем прерывание до публикации каталога при уже записанном профиле.
    REQUIRE(std::filesystem::remove(scratch.path / "profiles.gsv"));
    REQUIRE(std::filesystem::remove(scratch.path / "profiles.gsv.bak"));
    auto profiles = Profiles::open(scratch.path).value();
    CHECK(profiles.profiles().size() == 1);
    CHECK(profiles.active_id() == profile_id);
    CHECK(profiles.load_attempt().value()->id == legacy_attempt_id);
    CHECK(profiles.load_attempt().value()->session.state() == snapshot);
    CHECK(profiles.history().value() == history);
    CHECK(read(scratch.path / "settings.gsv") == old_settings);
    CHECK(read(scratch.path / "play.gsv") == old_record);
    REQUIRE(profiles.erase(profile_id).has_value());
    for (const auto* name : {"settings.gsv", "settings.gsv.bak", "play.gsv", "play.gsv.bak"}) {
        CHECK_FALSE(std::filesystem::exists(scratch.path / name));
    }
}

TEST_CASE("R2 victory is an idempotent transaction even if the primary update is interrupted") {
    const ScratchDirectory scratch;
    const Assist assist{true, true, 3, 2};
    Session first(sample_puzzle(400), assist, AssistPreset::Custom);
    const auto low = preset(AssistPreset::Low);
    Session second(sample_puzzle(401), low, AssistPreset::Low);
    std::string first_id;
    std::filesystem::path primary;
    SessionSnapshot victory;
    {
        auto profiles = Profiles::open(scratch.path).value();
        const auto profile = profiles.create("First").value();
        first_id = profiles.start_attempt(first.state()).value();
        victory = complete_game(first, 100, 1560);
        CHECK_FALSE(profiles.finish_attempt("wrong", victory, 1234).has_value());
        REQUIRE(profiles.load_attempt().value()->id == first_id);

        primary = scratch.path / "profiles" / profile.id / "player.gsv";
        auto backup = primary;
        backup += ".bak";
        overwrite(backup, read(primary));
        REQUIRE(std::filesystem::remove(primary));
        REQUIRE(std::filesystem::create_directory(primary));
        REQUIRE(profiles.finish_attempt(first_id, victory, 1234).has_value());
        CHECK_FALSE(profiles.load_attempt().value().has_value());
        CHECK(profiles.history().value().size() == 1);
        CHECK(read(backup).size() < 250);
    }
    auto profiles = Profiles::open(scratch.path).value();
    CHECK_FALSE(profiles.load_attempt().value().has_value());
    REQUIRE(std::filesystem::remove(primary));
    const auto next_id = profiles.start_attempt(second.state()).value();
    CHECK(next_id != first_id);
    REQUIRE(profiles.finish_attempt(first_id, victory, 4567).has_value());
    CHECK(profiles.load_attempt().value()->id == next_id);
    const auto history = profiles.history().value();
    REQUIRE(history.size() == 1);
    CHECK(history.front().attempt_id == first_id);
    CHECK(history.front().completed_unix_ms == 1234);
    CHECK(history.front().elapsed_ms == 1460);
    CHECK(history.front().size == 9);
    CHECK(history.front().type == PuzzleType::Classic);
}

TEST_CASE("R2 deletion removes only selected data and a damaged registry cannot resurrect it") {
    const ScratchDirectory scratch;
    std::string surviving_id;
    std::string removed_id;
    const auto low = preset(AssistPreset::Low);
    Session first(sample_puzzle(500), low, AssistPreset::Low);
    Session second(sample_puzzle(501), low, AssistPreset::Low);
    {
        auto profiles = Profiles::open(scratch.path).value();
        removed_id = profiles.create("Remove").value().id;
        const auto first_id = profiles.start_attempt(first.state()).value();
        REQUIRE(profiles.finish_attempt(first_id, complete_game(first, 100, 200), 999).has_value());
        surviving_id = profiles.create("Keep").value().id;
        REQUIRE(profiles.activate(surviving_id).has_value());
        REQUIRE(profiles.start_attempt(second.state()).has_value());
        REQUIRE(profiles.erase(removed_id).has_value());
        CHECK(profiles.active_id() == surviving_id);
        CHECK_FALSE(profiles.load_attempt(removed_id).has_value());
        CHECK(profiles.load_attempt().value()->session.state() == second.state());
    }
    CHECK_FALSE(std::filesystem::exists(scratch.path / "profiles" / removed_id));
    overwrite(scratch.path / "profiles.gsv", "damaged registry");
    auto profiles = Profiles::open(scratch.path).value();
    REQUIRE(profiles.profiles().size() == 1);
    CHECK(profiles.active_id() == surviving_id);
    CHECK(profiles.load_attempt().value()->session.state() == second.state());
    REQUIRE(profiles.erase(surviving_id).has_value());
    CHECK(profiles.active_id().empty());
    CHECK(profiles.profiles().empty());
}

TEST_CASE("A successful first profile publication survives corruption of either catalog copy") {
    for (const auto name : {"profiles.gsv", "profiles.gsv.bak"}) {
        const ScratchDirectory scratch;
        std::string id;
        {
            auto profiles = Profiles::open(scratch.path).value();
            id = profiles.create("First player").value().id;
            const auto low = preset(AssistPreset::Low);
            Session playing(sample_puzzle(502), low, AssistPreset::Low);
            const auto attempt = profiles.start_attempt(playing.state()).value();
            REQUIRE(profiles.finish_attempt(attempt, complete_game(playing, 0, 1000), 2000));
        }
        overwrite(scratch.path / name, "damaged catalog");
        auto profiles = Profiles::open(scratch.path).value();
        REQUIRE(profiles.profiles() == std::vector<Profile>{{id, "First player"}});
        CHECK(profiles.active_id() == id);
        REQUIRE(profiles.history().value().size() == 1);
        CHECK(read(scratch.path / "profiles.gsv") == read(scratch.path / "profiles.gsv.bak"));
    }
}

TEST_CASE("A missing catalog never initializes over existing independent player data") {
    const ScratchDirectory scratch;
    std::string id;
    {
        auto profiles = Profiles::open(scratch.path).value();
        id = profiles.create("Keep").value().id;
    }
    const auto path = scratch.path / "profiles" / id / "player.gsv";
    const auto data = read(path);
    REQUIRE(std::filesystem::remove(scratch.path / "profiles.gsv"));
    REQUIRE(std::filesystem::remove(scratch.path / "profiles.gsv.bak"));
    const auto attempt = Profiles::open(scratch.path);
    REQUIRE_FALSE(attempt.has_value());
    CHECK(attempt.error() == std::errc::illegal_byte_sequence);
    CHECK(read(path) == data);
    CHECK_FALSE(std::filesystem::exists(scratch.path / "profiles.gsv"));
}

TEST_CASE("Catalog recovery preserves structural changes and relinks only evidenced legacy profiles") {
    const ScratchDirectory scratch;
    const auto catalog = scratch.path / "profiles.gsv";
    const auto backup = scratch.path / "profiles.gsv.bak";
    std::string survived;
    std::string deleted;
    std::string unconfirmed;
    std::string orphan;
    std::string catalog_before_orphan;
    {
        auto profiles = Profiles::open(scratch.path).value();
        survived = profiles.create("First").value().id;
        deleted = profiles.create("Deleted").value().id;
        Session legacy(sample_puzzle(777), preset(AssistPreset::Low), AssistPreset::Low);
        REQUIRE(profiles.activate(deleted));
        REQUIRE(profiles.start_attempt(legacy.state()));
        const auto file = scratch.path / "profiles" / deleted / "player.gsv";
        const auto deleted_player_file = read(file);
        REQUIRE(profiles.erase(deleted));
        std::filesystem::create_directories(file.parent_path());
        overwrite(file, deleted_player_file);

        REQUIRE(profiles.rename(survived, "Renamed"));
        REQUIRE(profiles.activate(survived));
        REQUIRE(profiles.save_global_preferences({DisplayMode::Borderless, 1600, 900}));
        catalog_before_orphan = read(catalog);
        unconfirmed = profiles.create("Unconfirmed").value().id;
        orphan = profiles.create("Lost legacy name").value().id;
        REQUIRE(profiles.activate(orphan));
        REQUIRE(profiles.start_attempt(legacy.state()));
    }
    overwrite(backup, catalog_before_orphan);
    overwrite(catalog, "damaged R2 primary");
    auto profiles = Profiles::open(scratch.path).value();
    REQUIRE(profiles.profiles().size() == 2);
    CHECK(profiles.profiles().front() == Profile{survived, "Renamed"});
    CHECK(profiles.profiles().back().id == orphan);
    CHECK(profiles.active_id() == survived);
    CHECK(profiles.global_preferences() == GlobalPreferences{DisplayMode::Borderless, 1600, 900});
    REQUIRE(profiles.load_attempt(orphan).value().has_value());
    CHECK_FALSE(profiles.load_attempt(deleted));
    CHECK_FALSE(profiles.load_attempt(unconfirmed));
}

const campaign::Mission& initial_mission(std::size_t index = 0) {
    return campaign::chapters().front().groups.front().missions.at(index);
}

Session campaign_game(const campaign::Mission& mission, campaign::Preset selected, std::uint64_t seed) {
    const auto setup = campaign::setup(mission, selected);
    const auto type = mission.rules == campaign::Ruleset::Killer9x9 ? PuzzleType::Killer : PuzzleType::Classic;
    const auto puzzle = generate(type, Format::Classic, setup.difficulty, seed);
    REQUIRE(puzzle.has_value());
    return Session(*puzzle, setup.assist, setup.assistance);
}

TEST_CASE("R3 preserves R2 profile records and restores separate sessions with their exact history") {
    const ScratchDirectory scratch;
    const auto& mission1 = initial_mission();
    const auto& mission2 = initial_mission(1);
    const auto selected = campaign::Preset::Medium;
    const Assist low = preset(AssistPreset::Low);
    Session free_play(sample_puzzle(441), low, AssistPreset::Low);
    auto first = campaign_game(mission1, selected, 442);
    auto second = campaign_game(mission2, selected, 443);
    std::string alice;
    std::string bob;
    std::string first_id;
    std::string free_record;
    SessionSnapshot old_free_state;
    SessionSnapshot edited_campaign;
    {
        auto profiles = Profiles::open(scratch.path).value();
        alice = profiles.create("Alice").value().id;
        bob = profiles.create("Bob").value().id;
        REQUIRE(profiles.activate(alice));
        auto free_id = profiles.start_attempt(free_play.state()).value();
        REQUIRE(profiles.finish_attempt(free_id, complete_game(free_play, 100, 200), 500));
        Session new_free(sample_puzzle(444), low, AssistPreset::Low);
        REQUIRE(profiles.start_attempt(new_free.state()));
        old_free_state = new_free.state();
        free_record = read(scratch.path / "profiles" / alice / "player.gsv");
    }
    {
        auto profiles = Profiles::open(scratch.path).value();
        CHECK(profiles.active_id() == alice);
        CHECK(profiles.campaign_state().value().records.empty());
        CHECK(profiles.campaign_state().value().preferences == CampaignPreferences{});
        CHECK(profiles.history().value().size() == 1);
        CHECK(profiles.load_attempt().value()->session.state() == old_free_state);

        first_id = profiles.campaign_start(mission1.id, selected, first.state()).value();
        CHECK(profiles.campaign_start(mission1.id, selected, first.state()).error() == std::errc::file_exists);
        REQUIRE(profiles.campaign_start(mission2.id, selected, second.state()));
        auto preferences = profiles.campaign_state().value().preferences;
        CHECK(preferences.last_preset == selected);
        preferences.tutorial = TutorialStatus::Skipped;
        preferences.free_theme = campaign::Theme::Neon;
        preferences.show_all_themes = true;
        REQUIRE(profiles.save_campaign_preferences(preferences));
        REQUIRE(profiles.campaign_state().value().active_attempts.size() == 2);

        const auto manifest = scratch.path / "profiles" / alice / "campaign.gsv";
        const auto before_edit = read(manifest);
        first.resume(1000);
        const auto cell = next_blank(first.state().puzzle);
        const auto next = next_blank(first.state().puzzle, cell + 1);
        REQUIRE(first.apply({ActionKind::Enter, cell, first.state().puzzle.solution[cell]}, 1100).changed);
        REQUIRE(first.apply({ActionKind::Check, cell}, 1200).changed);
        REQUIRE(first.apply({ActionKind::AddNote, next, 5}, 1300).changed);
        REQUIRE(first.apply({ActionKind::Undo}, 1400).changed);
        edited_campaign = first.snapshot(1500);
        REQUIRE(profiles.campaign_save(mission1.id, first_id, edited_campaign));
        CHECK(read(manifest) == before_edit);
        CHECK(read(scratch.path / "profiles" / alice / "player.gsv") == free_record);
        REQUIRE(profiles.activate(bob));
        CHECK(profiles.campaign_state().value().active_attempts.empty());
        CHECK(profiles.campaign_state().value().preferences == CampaignPreferences{});
        REQUIRE(profiles.campaign_start(mission1.id, selected, second.state()));
        CHECK(profiles.campaign_attempt(mission1.id).value()->session.state() == second.state());
    }
    auto profiles = Profiles::open(scratch.path).value();
    CHECK(profiles.active_id() == bob);
    REQUIRE(profiles.activate(alice));
    const auto loaded = profiles.campaign_attempt(mission1.id).value();
    REQUIRE(loaded.has_value());
    CHECK(loaded->id == first_id);
    CHECK(loaded->preset == selected);
    CHECK(loaded->session.state() == edited_campaign);
    CHECK(loaded->session.can_redo());
    CHECK(profiles.campaign_attempt(mission2.id).value()->session.state() == second.state());
    CHECK(profiles.campaign_state().value().preferences == CampaignPreferences{
        selected, TutorialStatus::Skipped, true, campaign::Theme::Neon});
    CHECK(profiles.load_attempt().value()->session.state() == old_free_state);
    REQUIRE(profiles.erase(bob));
    CHECK_FALSE(profiles.campaign_state(bob));
    CHECK_FALSE(std::filesystem::exists(scratch.path / "profiles" / bob));
    CHECK(profiles.campaign_attempt(mission1.id).value()->session.state() == edited_campaign);
}

TEST_CASE("R3 interrupted manifest publication is atomic for replacement and victory") {
    const ScratchDirectory scratch;
    const auto& mission = initial_mission();
    const auto& other = initial_mission(1);
    const auto selected = campaign::Preset::Hard;
    auto first = campaign_game(mission, selected, 545);
    auto second = campaign_game(mission, selected, 546);
    auto next = campaign_game(other, selected, 547);
    std::string profile;
    std::string completed_id;
    std::filesystem::path manifest;
    SessionSnapshot won;
    campaign::Record result{};
    {
        auto profiles = Profiles::open(scratch.path).value();
        profile = profiles.create("Isolation").value().id;
        completed_id = profiles.campaign_start(mission.id, selected, first.state()).value();
        REQUIRE(profiles.campaign_start(other.id, selected, next.state()));
        const auto directory = scratch.path / "profiles" / profile;
        manifest = directory / "campaign.gsv";
        const auto backup = directory / "campaign.gsv.bak";
        const auto previous = read(backup);
        REQUIRE(std::filesystem::remove(backup));
        REQUIRE(std::filesystem::create_directory(backup));
        CHECK_FALSE(profiles.campaign_start(mission.id, selected, second.state()));
        CHECK(profiles.campaign_attempt(mission.id).value()->id == completed_id);

        won = complete_game(first, 100, 2000);
        CHECK_FALSE(profiles.campaign_finish(mission.id, completed_id, won, 3000));
        CHECK(profiles.campaign_state().value().records.empty());
        CHECK(profiles.campaign_attempt(mission.id).value()->id == completed_id);
        REQUIRE(std::filesystem::remove(backup));
        overwrite(backup, previous);
        REQUIRE(std::filesystem::remove(manifest));
        REQUIRE(std::filesystem::create_directory(manifest));
        result = profiles.campaign_finish(mission.id, completed_id, won, 4000).value();
        CHECK(result.completed_unix_ms == 4000);
        CHECK(result.elapsed_ms == 1900);
        CHECK(result.points == 930);
        CHECK(result.formula_version == campaign::score_version);
        const auto snapshot = directory / "campaign-attempts" / (completed_id + ".gsv");
        CHECK_FALSE(std::filesystem::exists(snapshot));
        CHECK_FALSE(std::filesystem::exists(snapshot.string() + ".bak"));
        CHECK_FALSE(profiles.campaign_attempt(mission.id).value().has_value());
        CHECK(profiles.campaign_attempt(other.id).value()->session.state() == next.state());
    }
    auto profiles = Profiles::open(scratch.path).value();
    CHECK_FALSE(profiles.campaign_attempt(mission.id).value().has_value());
    REQUIRE(std::filesystem::remove(manifest));
    REQUIRE(profiles.campaign_start(mission.id, selected, second.state()));
    CHECK(profiles.campaign_finish(mission.id, completed_id, won, 5000).value() == result);
    CHECK(profiles.campaign_state().value().records == std::vector<campaign::Record>{result});
    CHECK(campaign::Progress(profiles.campaign_state().value().records).total() == result.points);
}

TEST_CASE("R3 campaign format survives a damaged copy and preserves a newly earned theme") {
    const ScratchDirectory scratch;
    std::string player;
    const auto& classic = campaign::chapters().front();
    const auto& blueprint = campaign::chapters().at(1);
    const auto selected = campaign::Preset::Hard;
    unsigned seed = 1500;
    {
        auto profiles = Profiles::open(scratch.path).value();
        player = profiles.create("Explorer").value().id;
        const auto& locked = blueprint.groups.front().missions.front();
        auto playing = campaign_game(locked, selected, seed++);
        CHECK(profiles.campaign_start(locked.id, selected, playing.state()).error() == std::errc::operation_not_permitted);

        for (const auto& group : classic.groups) {
            for (const auto& mission : group.missions) {
                auto session = campaign_game(mission, selected, seed++);
                const auto id = profiles.campaign_start(mission.id, selected, session.state()).value();
                REQUIRE(profiles.campaign_finish(mission.id, id, complete_game(session, 0, 3000), 4000));
            }
            if (campaign::Progress(profiles.campaign_state().value().records).unlocked(blueprint)) {
                break;
            }
        }
        const auto progress = campaign::Progress(profiles.campaign_state().value().records);
        CHECK(progress.unlocked(blueprint));
        CHECK_FALSE(progress.theme_unlocked(blueprint.theme));
        const auto id = profiles.campaign_start(locked.id, selected, playing.state()).value();
        REQUIRE(profiles.campaign_finish(locked.id, id, complete_game(playing, 0, 3000), 5000));
        auto preferences = profiles.campaign_state().value().preferences;
        preferences.free_theme = blueprint.theme;
        preferences.shell_theme = blueprint.theme;
        REQUIRE(profiles.save_campaign_preferences(preferences));
    }
    const auto manifest = scratch.path / "profiles" / player / "campaign.gsv";
    overwrite(manifest, "damaged campaign copy");
    auto profiles = Profiles::open(scratch.path).value();
    const auto restored = profiles.campaign_state().value();
    CHECK(campaign::Progress(restored.records).theme_unlocked(blueprint.theme));
    CHECK(restored.preferences.free_theme == blueprint.theme);
    CHECK(restored.preferences.shell_theme == blueprint.theme);
    CHECK(restored.active_attempts.empty());
    CHECK(profiles.history().value().empty());
    overwrite(manifest, platform::pack_record("CAMPAIGN", "4\n1\n"));
    const auto future = profiles.campaign_state();
    REQUIRE_FALSE(future.has_value());
    CHECK(future.error() == std::errc::protocol_not_supported);
    CHECK_FALSE(profiles.save_campaign_preferences(CampaignPreferences{}));
}

TEST_CASE("R2 aggregates preserve exact assistance and compare best times only within matched groups") {
    const Assist low = preset(AssistPreset::Low);
    const Assist different{false, true, 3, 1};
    const std::vector<AttemptResult> results{
        {"three", Difficulty::Easy, AssistPreset::Custom, different, 2, 0, 500, 3000},
        {"two", Difficulty::Easy, AssistPreset::Low, low, 1, 1, 1200, 2000},
        {"one", Difficulty::Easy, AssistPreset::Custom, low, 0, 0, 800, 1000},
        {"old", Difficulty::Hard, AssistPreset::Low, low, 0, 0, 1900, std::nullopt}
    };
    const auto all = summarize_results(results);
    CHECK(all.solved == 4);
    CHECK(all.total_elapsed_ms == 4400);
    CHECK(all.average_elapsed_ms == 1100);
    CHECK(all.checks_used == 3);
    CHECK(all.reveals_used == 1);
    CHECK_FALSE(all.best_elapsed_ms.has_value());

    const auto exact = filter_results(results, {Difficulty::Easy, std::nullopt, low});
    REQUIRE(exact.size() == 2);
    CHECK(exact.front().attempt_id == "two");
    CHECK(summarize_results(exact).best_elapsed_ms == 800);
    CHECK(summarize_results(exact).average_elapsed_ms == 1000);
    const auto same_preset = filter_results(results, {std::nullopt, AssistPreset::Low, std::nullopt});
    CHECK_FALSE(summarize_results(same_preset).best_elapsed_ms.has_value());
    CHECK_FALSE(summarize_results({}).average_elapsed_ms.has_value());
}

TEST_CASE("R5 profiles preserve large sessions, high notes, redo and format-specific times") {
    const ScratchDirectory scratch;
    auto opened = Profiles::open(scratch.path);
    REQUIRE(opened);
    auto profiles = std::move(*opened);
    const auto player = profiles.create("Solver");
    REQUIRE(player);
    REQUIRE(profiles.activate(player->id));

    for (const auto format : {Format::Classic, Format::Large, Format::ExtraLarge}) {
        const auto puzzle = generate(format, Difficulty::Easy, 6718);
        REQUIRE(puzzle);
        Session session(*puzzle, preset(AssistPreset::High), AssistPreset::High);
        const auto editable = std::ranges::find_if(puzzle->givens, [](auto value) { return value == 0; });
        const int index = static_cast<int>(editable - puzzle->givens.begin());
        REQUIRE(editable != puzzle->givens.end());
        const auto id = profiles.start_attempt(session.state());
        REQUIRE(id);
        session.resume(100);
        REQUIRE(session.apply({ActionKind::AddNote, index, side(format)}, 120).changed);
        REQUIRE(session.apply({ActionKind::Enter, index, puzzle->solution[index]}, 130).changed);
        REQUIRE(session.apply({ActionKind::Undo}, 140).changed);
        const auto snapshot = session.snapshot(150);
        REQUIRE(profiles.save_attempt(*id, snapshot));
        const auto loaded = profiles.load_attempt();
        REQUIRE(loaded);
        REQUIRE(*loaded);
        CHECK((*loaded)->id == *id);
        CHECK((*loaded)->session.state() == snapshot);
        CHECK((*loaded)->session.can_redo());
        CHECK(profiles.player_preferences()->format == format);

        for (int cell = 0; cell < cells(format); ++cell) {
            if (puzzle->givens[cell] == 0) {
                REQUIRE(session.apply({ActionKind::Reveal, cell}, 200 + side(format)).changed);
            }
        }
        REQUIRE(session.won());
        REQUIRE(profiles.finish_attempt(*id, session.state(), 3000));
        CHECK_FALSE(profiles.load_attempt().value());
    }
    const auto history = profiles.history();
    REQUIRE(history);
    REQUIRE(history->size() == 3);
    CHECK_FALSE(summarize_results(*history).average_elapsed_ms);
    CHECK_FALSE(summarize_results(*history).best_elapsed_ms);
    ResultsFilter filter;
    filter.format = Format::ExtraLarge;
    const auto matched = filter_results(*history, filter);
    REQUIRE(matched.size() == 1);
    CHECK(matched.front().size == 16);
    CHECK(summarize_results(matched).average_elapsed_ms == 116);
    CHECK(summarize_results(matched).best_elapsed_ms == 116);
    const auto other = profiles.create("Another player");
    REQUIRE(other);
    REQUIRE(profiles.activate(other->id));
    CHECK(profiles.history()->empty());
    CHECK(profiles.player_preferences()->format == Format::Classic);
    CHECK_FALSE(profiles.load_attempt()->has_value());
}

}  // namespace
