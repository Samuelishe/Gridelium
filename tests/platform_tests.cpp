#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>

#include "platform/printing.hpp"
#include "platform/storage.hpp"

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

int next_blank(const Puzzle& puzzle, int begin = 0) {
    for (int cell = begin; cell < cell_count; ++cell) {
        if (puzzle.givens[cell] == 0) {
            return cell;
        }
    }
    throw std::runtime_error("Fixture is missing an editable cell");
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

}  // namespace
