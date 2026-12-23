#include "profiles.hpp"

#include "profile_records.hpp"
#include "../core/killer.hpp"

#include <iomanip>
#include <locale>
#include <sstream>
#include <unordered_set>

namespace gridelium {
namespace {

using platform::backup_path;
using platform::corrupted;
using platform::enumeration;
using platform::failure;
using platform::flag;
using platform::latest;
using platform::missing;
using platform::number;
using platform::publish;
using platform::valid_id;

constexpr unsigned campaign_schema = 3;

struct CampaignManifest {
    std::uint64_t revision = 0;
    CampaignState state;
};

struct StoredCampaignAttempt {
    std::uint64_t revision = 0;
    std::string mission;
    campaign::Preset preset;
    Session session;
};

std::filesystem::path profile_directory(const Profiles& profiles, std::string_view id) {
    return profiles.root() / "profiles" / id;
}

std::filesystem::path manifest_path(const std::filesystem::path& directory) {
    return directory / "campaign.gsv";
}

std::filesystem::path attempts_directory(const std::filesystem::path& directory) {
    return directory / "campaign-attempts";
}

std::filesystem::path attempt_path(const std::filesystem::path& directory, std::string_view id) {
    return attempts_directory(directory) / (std::string(id) + ".gsv");
}

bool valid_preferences(const CampaignPreferences& preferences) {
    return preferences.last_preset >= campaign::Preset::Easy && preferences.last_preset <= campaign::Preset::Expert
        && preferences.tutorial >= TutorialStatus::Pending && preferences.tutorial <= TutorialStatus::Completed
        && preferences.free_theme >= campaign::Theme::Classic && preferences.free_theme <= campaign::Theme::Space
        && preferences.shell_theme >= campaign::Theme::Classic && preferences.shell_theme <= campaign::Theme::Space;
}

std::expected<std::string, std::error_code> campaign_payload(std::string_view kind, std::string_view raw) {
    const auto payload = platform::unpack_record(kind, raw);
    if (!payload) {
        return std::unexpected(payload.error());
    }
    return std::string(*payload);
}

std::expected<unsigned, std::error_code> read_schema(std::istream& input, std::uint64_t& revision) {
    unsigned schema = 0;
    if (!number(input, schema) || schema == 0) {
        return failure(corrupted);
    }
    if (schema > campaign_schema) {
        return failure(std::errc::protocol_not_supported);
    }
    if (!number(input, revision) || revision == 0) {
        return failure(corrupted);
    }
    return schema;
}

bool read_campaign_record(std::istream& input, campaign::Record& record, unsigned schema) {
    return (input >> record.attempt_id >> record.mission_id) && valid_id(record.attempt_id)
        && enumeration(input, record.preset, campaign::Preset::Expert)
        && enumeration(input, record.difficulty, Difficulty::Hard)
        && platform::read_assist(input, record.assist)
        && number(input, record.checks_used) && number(input, record.reveals_used)
        && number(input, record.elapsed_ms) && number(input, record.completed_unix_ms)
        && number(input, record.points) && number(input, record.formula_version)
        && number(input, record.seed) && number(input, record.generator_version)
        && (schema == 1 || enumeration(input, record.type, schema >= 3 ? PuzzleType::Thermo : PuzzleType::Killer))
        && campaign::valid_record(record);
}

void write_campaign_record(std::ostream& output, const campaign::Record& record, unsigned schema) {
    output << record.attempt_id << ' ' << record.mission_id << ' '
           << static_cast<int>(record.preset) << ' ' << static_cast<int>(record.difficulty) << ' ';
    platform::write_assist(output, record.assist);
    output << ' ' << record.checks_used << ' ' << record.reveals_used << ' ' << record.elapsed_ms
           << ' ' << record.completed_unix_ms << ' ' << record.points << ' ' << record.formula_version
           << ' ' << record.seed << ' ' << record.generator_version;
    if (schema >= 2) output << ' ' << static_cast<int>(record.type);
    output << '\n';
}

std::expected<CampaignManifest, std::error_code> read_manifest(std::string_view raw) {
    auto payload = campaign_payload("CAMPAIGN", raw);
    if (!payload) {
        return std::unexpected(payload.error());
    }
    const auto max_entries = payload->size() / 32;
    std::istringstream input{std::move(*payload)};
    input.imbue(std::locale::classic());
    CampaignManifest manifest;
    const auto schema = read_schema(input, manifest.revision);
    if (!schema) {
        return std::unexpected(schema.error());
    }
    auto& state = manifest.state;
    auto& preferences = state.preferences;
    std::size_t count = 0;
    if (!enumeration(input, preferences.last_preset, campaign::Preset::Expert)
        || !enumeration(input, preferences.tutorial, TutorialStatus::Completed)
        || !flag(input, preferences.show_all_themes)
        || !enumeration(input, preferences.free_theme, campaign::Theme::Space)
        || (*schema >= 2 && !enumeration(input, preferences.shell_theme, campaign::Theme::Space))
        || !number(input, count) || count > max_entries) {
        return failure(corrupted);
    }
    std::unordered_set<std::string> ids;
    for (std::size_t index = 0; index < count; ++index) {
        std::string mission;
        std::string attempt;
        if (!(input >> mission >> attempt) || !campaign::find_mission(mission)
            || !valid_id(attempt) || !ids.insert(attempt).second
            || !state.active_attempts.emplace(std::move(mission), std::move(attempt)).second) {
            return failure(corrupted);
        }
    }
    if (!number(input, count) || count > max_entries) {
        return failure(corrupted);
    }
    for (std::size_t index = 0; index < count; ++index) {
        std::string mission;
        std::uint64_t signature = 0;
        if (!(input >> mission) || !campaign::find_mission(mission) || !number(input, signature)
            || !state.recent_puzzles.emplace(std::move(mission), signature).second) {
            return failure(corrupted);
        }
    }
    if (!std::ranges::all_of(state.active_attempts, [&](const auto& active) {
            return state.recent_puzzles.contains(active.first);
        }) || !number(input, count) || count > max_entries) {
        return failure(corrupted);
    }
    for (std::size_t index = 0; index < count; ++index) {
        campaign::Record record{};
        if (!read_campaign_record(input, record, *schema) || !ids.insert(record.attempt_id).second) {
            return failure(corrupted);
        }
        state.records.push_back(std::move(record));
    }
    if (!(input >> std::ws).eof()) {
        return failure(corrupted);
    }
    return manifest;
}

std::string write_manifest(const CampaignManifest& manifest) {
    std::ostringstream output;
    output.imbue(std::locale::classic());
    const auto& state = manifest.state;
    const auto& prefs = state.preferences;
    const bool thermo = std::ranges::any_of(state.records, [](const auto& record) { return record.type == PuzzleType::Thermo; });
    const bool typed = std::ranges::any_of(state.records, [](const auto& record) { return record.type == PuzzleType::Killer; });
    const unsigned schema = thermo ? 3 : prefs.shell_theme != campaign::Theme::Classic || typed ? 2 : 1;
    output << schema << '\n' << manifest.revision << '\n'
           << static_cast<int>(prefs.last_preset) << ' ' << static_cast<int>(prefs.tutorial) << ' '
           << prefs.show_all_themes << ' ' << static_cast<int>(prefs.free_theme);
    if (schema >= 2) output << ' ' << static_cast<int>(prefs.shell_theme);
    output << '\n' << state.active_attempts.size() << '\n';
    for (const auto& [mission, attempt] : state.active_attempts) {
        output << mission << ' ' << attempt << '\n';
    }
    output << state.recent_puzzles.size() << '\n';
    for (const auto& [mission, signature] : state.recent_puzzles) {
        output << mission << ' ' << signature << '\n';
    }
    output << state.records.size() << '\n';
    for (const auto& record : state.records) {
        write_campaign_record(output, record, schema);
    }
    return platform::pack_record("CAMPAIGN", output.str());
}

std::expected<StoredCampaignAttempt, std::error_code> read_campaign_attempt(std::string_view raw, const Session* verified) {
    auto payload = campaign_payload("CAMPAIGN-ATTEMPT", raw);
    if (!payload) {
        return std::unexpected(payload.error());
    }
    std::istringstream input{std::move(*payload)};
    input.imbue(std::locale::classic());
    std::uint64_t revision = 0;
    const auto schema = read_schema(input, revision);
    if (!schema) {
        return std::unexpected(schema.error());
    }
    std::string mission;
    campaign::Preset preset;
    std::string encoded;
    if (!(input >> mission) || !campaign::find_mission(mission) || !enumeration(input, preset, campaign::Preset::Expert)
        || !(input >> std::quoted(encoded)) || !(input >> std::ws).eof()) {
        return failure(corrupted);
    }
    auto session = platform::decode_snapshot(encoded, verified);
    if (!session) {
        return std::unexpected(session.error());
    }
    const auto& puzzle = session->state().puzzle;
    if (puzzle.format != Format::Classic || *schema < 1u + static_cast<unsigned>(puzzle.type) ||
        (puzzle.type != PuzzleType::Classic && puzzle.type != campaign::puzzle_type(campaign::find_mission(mission)->rules))) {
        return failure(corrupted);
    }
    return StoredCampaignAttempt{revision, std::move(mission), preset, std::move(*session)};
}

std::string write_campaign_attempt(const StoredCampaignAttempt& attempt) {
    std::ostringstream output;
    output.imbue(std::locale::classic());
    const unsigned schema = 1 + static_cast<unsigned>(attempt.session.state().puzzle.type);
    output << schema << '\n' << attempt.revision << '\n' << attempt.mission << '\n'
           << static_cast<int>(attempt.preset) << '\n'
           << std::quoted(platform::encode_snapshot(attempt.session.state())) << '\n';
    return platform::pack_record("CAMPAIGN-ATTEMPT", output.str());
}

std::expected<CampaignManifest, std::error_code> read_profile_campaign(const Profiles& profiles, std::string_view id) {
    if (std::ranges::find(profiles.profiles(), id, &Profile::id) == profiles.profiles().end()) {
        return failure(missing);
    }
    const auto directory = profile_directory(profiles, id);
    auto manifest = latest(manifest_path(directory), read_manifest);
    if (!manifest && manifest.error() == missing) {
        std::error_code error;
        if (std::filesystem::exists(attempts_directory(directory), error)) {
            return failure(corrupted);
        }
        if (error) {
            return std::unexpected(error);
        }
        return CampaignManifest{};
    }
    return manifest;
}

std::expected<void, std::error_code> save_manifest(const std::filesystem::path& directory,
    const CampaignManifest& prior, CampaignManifest& updated) {
    return publish(manifest_path(directory), prior.revision == 0 ? nullptr : &prior, updated, write_manifest, true);
}

std::expected<StoredCampaignAttempt, std::error_code> load_linked_attempt(const std::filesystem::path& directory,
    const CampaignState& state, std::string_view mission, std::string_view id, const Session* verified = nullptr) {
    const auto active = state.active_attempts.find(mission);
    if (active == state.active_attempts.end() || active->second != id) {
        return failure(missing);
    }
    auto attempt = latest(attempt_path(directory, id), [verified](std::string_view raw) {
        return read_campaign_attempt(raw, verified);
    });
    const auto signature = state.recent_puzzles.find(mission);
    if (attempt && (attempt->mission != mission || signature == state.recent_puzzles.end()
        || campaign_puzzle_signature(attempt->session.state().puzzle) != signature->second)) {
        return failure(corrupted);
    }
    return attempt;
}

bool same_attempt(const SessionSnapshot& saved, const SessionSnapshot& current) {
    return saved.puzzle == current.puzzle && saved.assist == current.assist && saved.preset == current.preset
        && saved.checks_used <= current.checks_used && saved.reveals_used <= current.reveals_used
        && saved.elapsed_ms <= current.elapsed_ms;
}

void remove_regular_file(const std::filesystem::path& path) {
    std::error_code ignored;
    if (std::filesystem::is_regular_file(std::filesystem::symlink_status(path, ignored))) {
        std::filesystem::remove(path, ignored);
    }
}

void remove_attempt_files(const std::filesystem::path& path) {
    remove_regular_file(path);
    remove_regular_file(backup_path(path));
}

bool owned_version(std::string_view name, std::string_view primary) {
    if (!name.starts_with(primary)) {
        return false;
    }
    const auto suffix = name.substr(primary.size());
    return suffix.empty() || suffix == ".bak" || suffix.starts_with(".tmp-") || suffix.starts_with(".bak.tmp-");
}

} // namespace

std::uint64_t campaign_puzzle_signature(const Grid& givens) {
    // Идентификатор видимой сетки для отказа от повтора; решение здесь не хранится.
    std::uint64_t hash = 14695981039346656037ull;
    for (const auto digit : givens) {
        hash = (hash ^ digit) * 1099511628211ull;
    }
    return hash;
}

std::uint64_t campaign_puzzle_signature(const Puzzle& puzzle) {
    auto hash = campaign_puzzle_signature(puzzle.givens);
    if (puzzle.type == PuzzleType::Killer) {
        for (const auto& cage : puzzle.cages) {
            hash = (hash ^ (128 + cage.sum)) * 1099511628211ull;
            for (int cell : cage.cells) hash = (hash ^ cell) * 1099511628211ull;
        }
    }
    if (puzzle.type == PuzzleType::Thermo) {
        const auto add = [&](int value) { hash = (hash ^ value) * 1099511628211ull; };
        add(static_cast<int>(puzzle.type));
        add(side(puzzle.format));
        add(puzzle.generation);
        for (const int digit : puzzle.solution) {
            add(digit);
        }
        for (const auto& path : puzzle.thermometers) {
            add(static_cast<int>(path.size()));
            for (const int cell : path) {
                add(cell);
            }
        }
    }
    return hash;
}

void platform::cleanup_campaign_files(const std::filesystem::path& directory, bool delete_profile) {
    std::error_code error;
    if (!std::filesystem::is_directory(std::filesystem::symlink_status(directory, error))) {
        return;
    }
    std::unordered_set<std::string> active;
    const auto attempts = attempts_directory(directory);
    if (!delete_profile) {
        if (!std::filesystem::is_directory(std::filesystem::symlink_status(attempts, error))) {
            return;
        }
        const auto manifest = latest(manifest_path(directory), read_manifest);
        if (!manifest) {
            return;
        }
        for (const auto& entry : manifest->state.active_attempts) {
            active.emplace(entry.second);
        }
    } else {
        auto item = std::filesystem::directory_iterator(directory, error);
        while (!error && item != std::filesystem::directory_iterator{}) {
            const auto filename = item->path().filename().u8string();
            if (owned_version(std::string(filename.begin(), filename.end()), "campaign.gsv")) {
                remove_regular_file(item->path());
            }
            item.increment(error);
        }
    }
    if (!std::filesystem::is_directory(std::filesystem::symlink_status(attempts, error))) {
        return;
    }
    auto item = std::filesystem::directory_iterator(attempts, error);
    while (!error && item != std::filesystem::directory_iterator{}) {
        const auto filename = item->path().filename().u8string();
        const std::string name(filename.begin(), filename.end());
        const auto id = name.substr(0, 32);
        if (valid_id(id) && owned_version(name, id + ".gsv")) {
            const auto suffix = name.substr(36);
            if (!active.contains(id) || suffix.starts_with(".tmp-") || suffix.starts_with(".bak.tmp-")) {
                remove_regular_file(item->path());
            }
        }
        item.increment(error);
    }
    std::filesystem::remove(attempts, error);
}

std::expected<CampaignState, std::error_code> Profiles::campaign_state() const {
    return campaign_state(active_id());
}

std::expected<CampaignState, std::error_code> Profiles::campaign_state(std::string_view id) const {
    return read_profile_campaign(*this, id).transform([](CampaignManifest manifest) {
        return std::move(manifest.state);
    });
}

std::expected<void, std::error_code> Profiles::save_campaign_preferences(const CampaignPreferences& preferences) {
    if (!valid_preferences(preferences)) {
        return failure(std::errc::invalid_argument);
    }
    auto prior = read_profile_campaign(*this, active_id());
    if (!prior) {
        return std::unexpected(prior.error());
    }
    if (prior->state.preferences == preferences) {
        return {};
    }
    CampaignManifest updated{0, std::move(prior->state)};
    updated.state.preferences = preferences;
    return save_manifest(profile_directory(*this, active_id()), *prior, updated);
}

std::expected<std::optional<CampaignAttempt>, std::error_code> Profiles::campaign_attempt(std::string_view mission) const {
    const auto manifest = read_profile_campaign(*this, active_id());
    if (!manifest) {
        return std::unexpected(manifest.error());
    }
    const auto active = manifest->state.active_attempts.find(mission);
    if (active == manifest->state.active_attempts.end()) {
        return std::optional<CampaignAttempt>{};
    }
    auto attempt = load_linked_attempt(profile_directory(*this, active_id()), manifest->state, mission, active->second);
    if (!attempt) {
        return std::unexpected(attempt.error());
    }
    return std::optional<CampaignAttempt>{CampaignAttempt{active->second, attempt->preset, std::move(attempt->session)}};
}

std::expected<std::string, std::error_code> Profiles::campaign_start(std::string_view mission_id,
    campaign::Preset selected, const SessionSnapshot& snapshot, campaign::ContentAccess access) {
    const auto* mission = campaign::find_mission(mission_id);
    if (!mission || selected < campaign::Preset::Easy || selected > campaign::Preset::Expert) {
        return failure(std::errc::invalid_argument);
    }
    const auto setup = campaign::setup(*mission, selected);
    if (snapshot.puzzle.format != Format::Classic || snapshot.puzzle.type != campaign::puzzle_type(mission->rules) ||
        snapshot.puzzle.difficulty != setup.difficulty
        || snapshot.assist != setup.assist
        || snapshot.preset != setup.assistance
        || snapshot.history.size() > platform::max_session_history) {
        return failure(std::errc::invalid_argument);
    }
    if (snapshot.puzzle.type != PuzzleType::Thermo && classify(snapshot.puzzle) != setup.difficulty) {
        return failure(std::errc::invalid_argument);
    }
    auto restored = Session::restore(snapshot);
    if (!restored) {
        return failure(std::errc::invalid_argument);
    }
    auto prior = read_profile_campaign(*this, active_id());
    if (!prior) {
        return std::unexpected(prior.error());
    }
    if (!campaign::Progress(prior->state.records, access).unlocked(mission_id)) {
        return failure(std::errc::operation_not_permitted);
    }
    const auto signature = campaign_puzzle_signature(snapshot.puzzle);
    const auto previous = prior->state.recent_puzzles.find(mission_id);
    if (previous != prior->state.recent_puzzles.end() && previous->second == signature) {
        return failure(std::errc::file_exists);
    }
    auto id = platform::new_profile_record_id();
    if (!id) {
        return std::unexpected(id.error());
    }
    const auto directory = profile_directory(*this, active_id());
    if (prior->revision == 0) {
        CampaignManifest initial;
        if (const auto written = save_manifest(directory, *prior, initial); !written) {
            return std::unexpected(written.error());
        }
        prior = std::move(initial);
    }
    std::error_code error;
    std::filesystem::create_directories(attempts_directory(directory), error);
    if (error) {
        return std::unexpected(error);
    }
    const auto path = attempt_path(directory, *id);
    if (std::filesystem::exists(path, error)) {
        return failure(std::errc::file_exists);
    }
    if (error) {
        return std::unexpected(error);
    }
    if (std::filesystem::exists(backup_path(path), error)) {
        return failure(std::errc::file_exists);
    }
    if (error) {
        return std::unexpected(error);
    }
    StoredCampaignAttempt attempt{0, std::string(mission_id), selected, std::move(*restored)};
    if (const auto written = publish<StoredCampaignAttempt>(path, nullptr, attempt, write_campaign_attempt, true); !written) {
        return std::unexpected(written.error());
    }
    const auto old = prior->state.active_attempts.find(mission_id);
    const auto abandoned = old != prior->state.active_attempts.end() ? old->second : std::string{};
    CampaignManifest updated{0, std::move(prior->state)};
    updated.state.active_attempts.insert_or_assign(std::string(mission_id), *id);
    updated.state.recent_puzzles.insert_or_assign(std::string(mission_id), signature);
    updated.state.preferences.last_preset = selected;
    if (const auto committed = save_manifest(directory, *prior, updated); !committed) {
        remove_attempt_files(path);
        return std::unexpected(committed.error());
    }
    if (!abandoned.empty()) {
        remove_attempt_files(attempt_path(directory, abandoned));
    }
    return *id;
}

std::expected<void, std::error_code> Profiles::campaign_save(std::string_view mission_id,
    std::string_view id, const SessionSnapshot& snapshot, const Session* verified) {
    if (snapshot.history.size() > platform::max_session_history) {
        return failure(std::errc::invalid_argument);
    }
    const auto manifest = read_profile_campaign(*this, active_id());
    if (!manifest) {
        return std::unexpected(manifest.error());
    }
    const auto directory = profile_directory(*this, active_id());
    auto prior = load_linked_attempt(directory, manifest->state, mission_id, id, verified);
    if (!prior) {
        return std::unexpected(prior.error());
    }
    if (!same_attempt(prior->session.state(), snapshot)) {
        return failure(std::errc::invalid_argument);
    }
    auto restored = Session::restore(snapshot, &prior->session);
    if (!restored) {
        return failure(std::errc::invalid_argument);
    }
    StoredCampaignAttempt updated{0, std::move(prior->mission), prior->preset, std::move(*restored)};
    return publish(attempt_path(directory, id), &*prior, updated, write_campaign_attempt, true);
}

std::expected<campaign::Record, std::error_code> Profiles::campaign_finish(std::string_view mission_id,
    std::string_view id, const SessionSnapshot& snapshot, std::int64_t completed_unix_ms) {
    auto manifest = read_profile_campaign(*this, active_id());
    if (!manifest) {
        return std::unexpected(manifest.error());
    }
    if (const auto old = std::ranges::find(manifest->state.records, id, &campaign::Record::attempt_id);
        old != manifest->state.records.end()) {
        if (old->mission_id == mission_id) {
            return *old;
        }
        return failure(std::errc::invalid_argument);
    }
    const auto directory = profile_directory(*this, active_id());
    const auto attempt = load_linked_attempt(directory, manifest->state, mission_id, id);
    if (!attempt) {
        return std::unexpected(attempt.error());
    }
    if (!same_attempt(attempt->session.state(), snapshot)
        || !std::ranges::equal(snapshot.cells, snapshot.puzzle.solution, {}, &Cell::value)) {
        return failure(std::errc::invalid_argument);
    }
    const auto points = campaign::score(attempt->preset, snapshot.puzzle.difficulty,
                                        snapshot.checks_used, snapshot.reveals_used, snapshot.elapsed_ms);
    campaign::Record record{std::string(id), std::string(mission_id), attempt->preset, snapshot.puzzle.difficulty,
        snapshot.assist, snapshot.checks_used, snapshot.reveals_used, snapshot.elapsed_ms, completed_unix_ms,
        points, campaign::score_version, snapshot.puzzle.seed, snapshot.puzzle.generation, snapshot.puzzle.type};
    if (!campaign::valid_record(record)) {
        return failure(std::errc::invalid_argument);
    }
    CampaignManifest updated{0, std::move(manifest->state)};
    updated.state.active_attempts.erase(std::string(mission_id));
    updated.state.records.push_back(record);
    if (const auto committed = save_manifest(directory, *manifest, updated); !committed) {
        return std::unexpected(committed.error());
    }
    remove_attempt_files(attempt_path(directory, id));
    return record;
}

} // namespace gridelium
