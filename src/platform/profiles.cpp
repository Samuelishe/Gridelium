#include "profiles.hpp"

#include "profile_records.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <iomanip>
#include <iterator>
#include <limits>
#include <locale>
#include <random>
#include <ranges>
#include <sstream>
#include <unordered_set>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#include <objbase.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace gridelium {

bool valid_binding(const Controls& controls, std::size_t index, std::uint32_t chord) {
    constexpr std::uint32_t shift = 1u << 25;
    const auto key = chord & key_code_mask;
    const bool supported = (key >= 'A' && key <= 'Z') || (key >= 4194332 && key <= 4194343)
        || key == 4194312 || key == 4194317;
    if (index >= binding_count || !supported || (chord & ~(key_code_mask | key_control | shift))
        || chord == (key_control | shift | 'Z') || chord == 'F' || chord == 'H' ||
        (chord == 'E' && index != static_cast<std::size_t>(Binding::Erase))) {
        return false;
    }
    if (index >= static_cast<std::size_t>(Binding::Up) && index <= static_cast<std::size_t>(Binding::Right)
        && chord != key) {
        return false;
    }
    for (std::size_t other = 0; other < binding_count; ++other) {
        if (other != index && controls.keys[other] == chord) {
            return false;
        }
    }
    return true;
}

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
using platform::read_assist;
using platform::valid_assist;
using platform::valid_id;
using platform::write_assist;
constexpr std::string_view imported_profile_id = "00000000000000000000000000000001";
constexpr std::string_view imported_attempt_id = "00000000000000000000000000000002";
constexpr std::string_view imported_result_id = "00000000000000000000000000000003";

std::expected<std::string, std::error_code> generate_record_id() {
    std::array<unsigned char, 16> bytes{};
#ifdef _WIN32
    GUID guid{};
    if (FAILED(CoCreateGuid(&guid))) {
        return failure(std::errc::io_error);
    }
    static_assert(sizeof(guid) == bytes.size());
    const auto* first = reinterpret_cast<const unsigned char*>(&guid);
    std::copy_n(first, bytes.size(), bytes.begin());
#else
    std::random_device random;
    for (auto& value : bytes) {
        value = static_cast<unsigned char>(random());
    }
#endif
    constexpr std::string_view hex = "0123456789abcdef";
    std::string output;
    output.reserve(32);
    for (const unsigned char byte : bytes) {
        output += hex[byte >> 4];
        output += hex[byte & 15];
    }
    return output;
}

bool whitespace(char32_t value) {
    return value == 0x20 || (value >= 0x09 && value <= 0x0d) || value == 0x85
        || value == 0xa0 || value == 0x1680 || (value >= 0x2000 && value <= 0x200a)
        || value == 0x2028 || value == 0x2029 || value == 0x202f || value == 0x205f || value == 0x3000;
}

std::optional<std::string> profile_name(std::string_view text) {
    if (text.size() > 4096) {
        return std::nullopt;
    }
    std::size_t first = text.size();
    std::size_t last = 0;
    std::size_t characters = 0;
    std::size_t non_trailing_characters = 0;
    for (std::size_t index = 0; index < text.size();) {
        const std::size_t begin = index;
        const auto lead = static_cast<unsigned char>(text[index++]);
        unsigned continuation = 0;
        char32_t value = lead;
        char32_t min_value = 0;
        if (lead >= 0xc2 && lead <= 0xdf) {
            continuation = 1;
            value = lead & 0x1f;
            min_value = 0x80;
        } else if (lead >= 0xe0 && lead <= 0xef) {
            continuation = 2;
            value = lead & 0x0f;
            min_value = 0x800;
        } else if (lead >= 0xf0 && lead <= 0xf4) {
            continuation = 3;
            value = lead & 0x07;
            min_value = 0x10000;
        } else if (lead >= 0x80) {
            return std::nullopt;
        }
        for (unsigned offset = 0; offset < continuation; ++offset) {
            if (index == text.size()) {
                return std::nullopt;
            }
            const auto part = static_cast<unsigned char>(text[index++]);
            if ((part & 0xc0) != 0x80) {
                return std::nullopt;
            }
            value = (value << 6) | (part & 0x3f);
        }
        if (value < min_value || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)
            || value < 0x20 || (value >= 0x7f && value <= 0x9f) || value == 0x2028 || value == 0x2029) {
            return std::nullopt;
        }
        if (!whitespace(value)) {
            first = std::min(first, begin);
            last = index;
        }
        if (first != text.size()) {
            ++characters;
            if (last == index) {
                non_trailing_characters = characters;
            }
        }
    }
    if (last == 0 || non_trailing_characters > 40) {
        return std::nullopt;
    }
    return std::string(text.substr(first, last - first));
}

bool same_name(std::string_view first, std::string_view second) {
#ifdef _WIN32
    const auto to_wide = [](std::string_view value) {
        const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
                                               static_cast<int>(value.size()), nullptr, 0);
        std::wstring result(static_cast<std::size_t>(length), L'\0');
        if (length > 0) {
            MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()),
                                result.data(), length);
        }
        return result;
    };
    const auto a = to_wide(first);
    const auto b = to_wide(second);
    return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(),
                                static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
#else
    const auto fold_ascii = [](unsigned char c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; };
    return std::ranges::equal(first, second, {}, fold_ascii, fold_ascii);
#endif
}

bool valid_global(const GlobalPreferences& value) {
    return value.display >= DisplayMode::Windowed && value.display <= DisplayMode::Borderless
        && value.width >= 640 && value.width <= 16384 && value.height >= 480 && value.height <= 16384;
}

bool valid_difficulty(Difficulty value) {
    return value >= Difficulty::Easy && value <= Difficulty::Hard;
}

bool valid_preset(AssistPreset value) {
    return value >= AssistPreset::None && value <= AssistPreset::Custom;
}

bool valid_player(const PlayerPreferences& value) {
    return valid_assist(value.assist) && valid_difficulty(value.difficulty) && valid_preset(value.preset)
        && supports_format(value.type, value.format) && value.controls.camera_speed >= 1 && value.controls.camera_speed <= 5
        && value.controls.glow >= 0 && value.controls.glow <= 4
        && value.controls.orbit_speed >= 1 && value.controls.orbit_speed <= 5
        && value.controls.zoom_speed >= 1 && value.controls.zoom_speed <= 5
        && value.controls.spatial_quality >= 0 && value.controls.spatial_quality <= 2
        && std::ranges::all_of(std::views::iota(std::size_t{0}, binding_count), [&](std::size_t index) {
            return valid_binding(value.controls, index, value.controls.keys[index]);
        });
}

bool read_controls(std::istream& input, Controls& controls, int schema) {
    if (!flag(input, controls.edge_pan) || !flag(input, controls.frontal) || !flag(input, controls.reduced_effects)
        || !number(input, controls.camera_speed) || !number(input, controls.glow)) {
        return false;
    }
    for (auto& key : controls.keys) {
        if (!number(input, key)) {
            return false;
        }
    }
    if (schema == 4) {
        auto& center = controls.keys[static_cast<std::size_t>(Binding::Center)];
        auto& view = controls.keys[static_cast<std::size_t>(Binding::View)];
        if (view == 'V' && center == 4194317) {
            const auto reset = default_bindings[static_cast<std::size_t>(Binding::View)];
            center = 'V';
            view = std::ranges::find(controls.keys, reset) == controls.keys.end() ? reset : 4194317;
        }
        return true;
    }
    return number(input, controls.orbit_speed) && number(input, controls.zoom_speed)
        && number(input, controls.spatial_quality);
}

bool read_preferences(std::istream& input, PlayerPreferences& prefs) {
    return flag(input, prefs.russian) && flag(input, prefs.sound) && flag(input, prefs.drag_digits)
        && enumeration(input, prefs.difficulty, Difficulty::Hard)
        && enumeration(input, prefs.preset, AssistPreset::Custom) && read_assist(input, prefs.assist);
}

void write_preferences(std::ostream& output, const PlayerPreferences& prefs) {
    output << prefs.russian << ' ' << prefs.sound << ' ' << prefs.drag_digits << ' '
           << static_cast<int>(prefs.difficulty) << ' ' << static_cast<int>(prefs.preset) << ' ';
    write_assist(output, prefs.assist);
    output << '\n';
}

bool read_result(std::istream& input, AttemptResult& result, int schema) {
    bool dated = false;
    if (!(input >> result.attempt_id) || !valid_id(result.attempt_id)
        || !enumeration(input, result.type, schema >= 4 ? PuzzleType::Thermo :
            schema == 3 ? PuzzleType::Killer : PuzzleType::Classic) || !number(input, result.size)
        || !supports_format(result.type, static_cast<Format>(result.size)) || (schema == 1 && result.size != 9)
        || !enumeration(input, result.difficulty, Difficulty::Hard)
        || !enumeration(input, result.preset, AssistPreset::Custom) || !read_assist(input, result.assist)
        || !number(input, result.checks_used) || result.checks_used < 0
        || !number(input, result.reveals_used) || result.reveals_used < 0
        || (result.assist.checks != -1 && result.checks_used > result.assist.checks)
        || (result.assist.reveals != -1 && result.reveals_used > result.assist.reveals)
        || !number(input, result.elapsed_ms) || result.elapsed_ms < 0 || !flag(input, dated)) {
        return false;
    }
    if (dated) {
        std::int64_t elapsed = 0;
        if (!number(input, elapsed) || elapsed < 0) {
            return false;
        }
        result.completed_unix_ms = elapsed;
    }
    return true;
}

void write_result(std::ostream& output, const AttemptResult& result) {
    output << result.attempt_id << ' ' << static_cast<int>(result.type) << ' ' << result.size << ' '
           << static_cast<int>(result.difficulty) << ' ' << static_cast<int>(result.preset) << ' ';
    write_assist(output, result.assist);
    output << ' ' << result.checks_used << ' ' << result.reveals_used << ' ' << result.elapsed_ms << ' '
           << result.completed_unix_ms.has_value();
    if (result.completed_unix_ms) {
        output << ' ' << *result.completed_unix_ms;
    }
    output << '\n';
}

struct Registry {
    std::uint64_t revision = 0;
    GlobalPreferences preferences;
    std::string active;
    std::vector<Profile> entries;
    std::vector<std::string> deleted;
};

struct PlayerRecord {
    std::uint64_t revision = 0;
    PlayerPreferences preferences;
    std::optional<ActiveAttempt> attempt;
    std::vector<AttemptResult> results;
};

auto find_profile(const Registry& registry, std::string_view id) {
    return std::ranges::find(registry.entries, id, &Profile::id);
}

bool known_profile(const Registry& registry, std::string_view id) {
    return find_profile(registry, id) != registry.entries.end();
}

std::expected<Registry, std::error_code> read_registry(std::string_view raw) {
    const auto payload = platform::unpack_record("PROFILES", raw);
    if (!payload) {
        return std::unexpected(payload.error());
    }
    std::istringstream input{std::string(*payload)};
    input.imbue(std::locale::classic());
    Registry registry;
    std::size_t count = 0;
    if (!number(input, registry.revision) || registry.revision == 0
        || !enumeration(input, registry.preferences.display, DisplayMode::Borderless)
        || !number(input, registry.preferences.width) || !number(input, registry.preferences.height)
        || !valid_global(registry.preferences) || !(input >> registry.active)
        || !number(input, count) || count > payload->size() / 32) {
        return failure(corrupted);
    }
    if (registry.active == "-") {
        registry.active.clear();
    }
    std::unordered_set<std::string> ids;
    for (std::size_t index = 0; index < count; ++index) {
        Profile profile;
        if (!(input >> profile.id >> std::quoted(profile.name)) || !valid_id(profile.id)
            || profile_name(profile.name) != profile.name || !ids.insert(profile.id).second
            || std::ranges::any_of(registry.entries, [&](const Profile& other) {
                   return same_name(profile.name, other.name);
               })) {
            return failure(corrupted);
        }
        registry.entries.push_back(std::move(profile));
    }
    if ((!registry.active.empty() && !known_profile(registry, registry.active))
        || !number(input, count) || count > payload->size() / 32) {
        return failure(corrupted);
    }
    for (std::size_t index = 0; index < count; ++index) {
        std::string id;
        if (!(input >> id) || !valid_id(id) || !ids.insert(id).second) {
            return failure(corrupted);
        }
        registry.deleted.push_back(std::move(id));
    }
    if (!(input >> std::ws).eof()) {
        return failure(corrupted);
    }
    return registry;
}

std::string write_registry(const Registry& registry) {
    std::ostringstream output;
    output.imbue(std::locale::classic());
    output << registry.revision << '\n' << static_cast<int>(registry.preferences.display) << ' '
           << registry.preferences.width << ' ' << registry.preferences.height << '\n'
           << (registry.active.empty() ? "-" : registry.active) << '\n' << registry.entries.size() << '\n';
    for (const auto& profile : registry.entries) {
        output << profile.id << ' ' << std::quoted(profile.name) << '\n';
    }
    output << registry.deleted.size() << '\n';
    for (const auto& id : registry.deleted) {
        output << id << '\n';
    }
    return platform::pack_record("PROFILES", output.str());
}

std::expected<PlayerRecord, std::error_code> read_player_with_puzzle(std::string_view raw, const Session* verified) {
    int schema = 0;
    const auto payload = platform::unpack_record("PLAYER", raw, &schema, 5);
    if (!payload) {
        return std::unexpected(payload.error());
    }
    std::istringstream input{std::string(*payload)};
    input.imbue(std::locale::classic());
    PlayerRecord player;
    bool active = false;
    int format = side(Format::Classic);
    if (!number(input, player.revision) || player.revision == 0 || !read_preferences(input, player.preferences)
        || (schema >= 2 && !number(input, format))
        || (schema >= 3 && !enumeration(input, player.preferences.type, schema >= 4 ? PuzzleType::Thermo : PuzzleType::Killer))
        || (schema >= 4 && !read_controls(input, player.preferences.controls, schema))
        || !flag(input, active)) {
        return failure(corrupted);
    }
    player.preferences.format = static_cast<Format>(format);
    std::unordered_set<std::string> ids;
    if (active) {
        std::string id;
        std::string encoded;
        if (!(input >> id >> std::quoted(encoded)) || !valid_id(id)) {
            return failure(corrupted);
        }
        auto session = platform::decode_snapshot(encoded, verified);
        if (!session) {
            return std::unexpected(session.error());
        }
        if ((schema == 1 && session->state().puzzle.format != Format::Classic) ||
            (schema < 3 && session->state().puzzle.type != PuzzleType::Classic) ||
            (schema < 4 && session->state().puzzle.type == PuzzleType::Thermo)) {
            return failure(corrupted);
        }
        // В старой записи мог сохраниться прежний тип рядом с новым большим форматом.
        const auto& puzzle = session->state().puzzle;
        if (player.preferences.type == PuzzleType::Killer && player.preferences.format != Format::Classic
            && puzzle.type == PuzzleType::Classic && puzzle.format == player.preferences.format) {
            player.preferences.type = puzzle.type;
        }
        ids.insert(id);
        player.attempt.emplace(ActiveAttempt{std::move(id), std::move(*session)});
    }
    std::size_t count = 0;
    if (!valid_player(player.preferences) || !number(input, count) || count > payload->size() / 32) {
        return failure(corrupted);
    }
    for (std::size_t index = 0; index < count; ++index) {
        AttemptResult item{};
        if (!read_result(input, item, schema) || !ids.insert(item.attempt_id).second) {
            return failure(corrupted);
        }
        player.results.push_back(std::move(item));
    }
    if (!(input >> std::ws).eof()) {
        return failure(corrupted);
    }
    return player;
}

std::string write_player(const PlayerRecord& player) {
    const auto& spatial = player.preferences.controls;
    const Controls defaults;
    const bool spatial_options = spatial.orbit_speed != defaults.orbit_speed || spatial.zoom_speed != defaults.zoom_speed
        || spatial.spatial_quality != defaults.spatial_quality
        || (spatial.keys[static_cast<std::size_t>(Binding::Center)] == 4194317
            && spatial.keys[static_cast<std::size_t>(Binding::View)] == 'V');
    const bool modern = spatial_options || player.preferences.controls != Controls{} || player.preferences.type == PuzzleType::Thermo
        || (player.attempt && player.attempt->session.state().puzzle.type == PuzzleType::Thermo)
        || std::ranges::any_of(player.results, [](const auto& item) { return item.type == PuzzleType::Thermo; });
    const bool typed = modern || player.preferences.type == PuzzleType::Killer
        || (player.attempt && player.attempt->session.state().puzzle.type == PuzzleType::Killer)
        || std::ranges::any_of(player.results, [](const auto& item) { return item.type == PuzzleType::Killer; });
    const bool extended = typed || player.preferences.format != Format::Classic
        || (player.attempt && player.attempt->session.state().puzzle.format != Format::Classic)
        || std::ranges::any_of(player.results, [](const auto& item) { return item.size != side(Format::Classic); });
    std::ostringstream output;
    output.imbue(std::locale::classic());
    output << player.revision << '\n';
    write_preferences(output, player.preferences);
    if (extended) {
        output << side(player.preferences.format) << '\n';
    }
    if (typed) {
        output << static_cast<int>(player.preferences.type) << '\n';
    }
    if (modern) {
        const auto& controls = player.preferences.controls;
        output << controls.edge_pan << ' ' << controls.frontal << ' ' << controls.reduced_effects << ' '
               << controls.camera_speed << ' ' << controls.glow;
        for (const auto key : controls.keys) {
            output << ' ' << key;
        }
        if (spatial_options) {
            output << ' ' << controls.orbit_speed << ' ' << controls.zoom_speed << ' ' << controls.spatial_quality;
        }
        output << '\n';
    }
    output << player.attempt.has_value() << '\n';
    if (player.attempt) {
        output << player.attempt->id << ' '
               << std::quoted(platform::encode_snapshot(player.attempt->session.state())) << '\n';
    }
    output << player.results.size() << '\n';
    for (const auto& item : player.results) {
        write_result(output, item);
    }
    return platform::pack_record("PLAYER", output.str(), spatial_options ? 5 : modern ? 4 : typed ? 3 : extended ? 2 : 1);
}

std::filesystem::path player_file(const std::filesystem::path& root, std::string_view id) {
    return root / "profiles" / id / "player.gsv";
}

std::expected<PlayerRecord, std::error_code> read_player(std::string_view raw) {
    return read_player_with_puzzle(raw, nullptr);
}

std::expected<PlayerRecord, std::error_code> find_player(const std::filesystem::path& root, const Registry& registry,
                                                        std::string_view id, const Session* verified = nullptr) {
    if (!known_profile(registry, id)) {
        return failure(missing);
    }
    return latest(player_file(root, id), [verified](std::string_view raw) { return read_player_with_puzzle(raw, verified); });
}

void clear_deleted(const std::filesystem::path& root, const Registry& registry) {
    for (const auto& id : registry.deleted) {
        if (id == imported_profile_id) {
            // Эти четыре файла были источником данных именно удалённого игрока.
            for (const auto* name : {"play.gsv", "play.gsv.bak", "settings.gsv", "settings.gsv.bak"}) {
                const auto legacy = root / name;
                std::error_code ignored;
                if (std::filesystem::is_regular_file(std::filesystem::symlink_status(legacy, ignored))) {
                    std::filesystem::remove(legacy, ignored);
                }
            }
        }
        const auto directory = player_file(root, id).parent_path();
        // Папка принадлежит реестру и построена только из проверенного ID.
        // Стороннее содержимое, если оно было добавлено вручную, не удаляем.
        std::error_code error;
        const auto attributes = std::filesystem::symlink_status(directory, error);
        if (error || !std::filesystem::is_directory(attributes)) {
            continue;
        }
        platform::cleanup_campaign_files(directory, true);
        platform::cleanup_book_files(directory);
        auto item = std::filesystem::directory_iterator(directory, error);
        while (!error && item != std::filesystem::directory_iterator{}) {
            const auto name = item->path().filename().u8string();
            if (name == u8"player.gsv" || name == u8"player.gsv.bak" || name.starts_with(u8"player.gsv.tmp-")
                || name.starts_with(u8"player.gsv.bak.tmp-")) {
                std::error_code ignored;
                std::filesystem::remove(item->path(), ignored);
            }
            item.increment(error);
        }
        std::filesystem::remove(directory, error);
    }
}

bool recover_legacy_profiles(const std::filesystem::path& root, Registry& registry) {
    std::vector<Profile> recovered;
    std::error_code error;
    auto item = std::filesystem::directory_iterator(root / "profiles", error);
    while (!error && item != std::filesystem::directory_iterator{}) {
        const auto filename = item->path().filename().u8string();
        std::string id(filename.begin(), filename.end());
        std::error_code status_error;
        if (valid_id(id) && !known_profile(registry, id)
            && std::ranges::find(registry.deleted, id) == registry.deleted.end()
            && std::filesystem::is_directory(item->symlink_status(status_error))) {
            const auto player = latest(player_file(root, id), read_player);
            // Версия 1 могла остаться после незавершённого создания. Только
            // дальнейшая запись доказывает, что профиль был доступен игроку.
            if (player && player->revision > 1) {
                const auto prefix = player->preferences.russian ? "Восстановлен " : "Recovered ";
                recovered.push_back({std::move(id), prefix + std::string(filename.begin(), filename.begin() + 8)});
            }
        }
        item.increment(error);
    }
    std::ranges::sort(recovered, {}, &Profile::id);
    if (recovered.size() == 1 && registry.active.empty()) {
        registry.active = recovered.front().id;
    }
    for (auto& profile : recovered) {
        const auto base = profile.name;
        for (std::size_t suffix = 2; std::ranges::any_of(registry.entries, [&](const Profile& current) {
                 return same_name(profile.name, current.name);
             }); ++suffix) {
            profile.name = base + " (" + std::to_string(suffix) + ")";
        }
        registry.entries.push_back(std::move(profile));
    }
    return !recovered.empty();
}

void assign_last_game(PlayerPreferences& preferences, const SessionSnapshot& snapshot) {
    preferences.format = snapshot.puzzle.format;
    preferences.type = snapshot.puzzle.type;
    preferences.difficulty = snapshot.puzzle.difficulty;
    preferences.preset = snapshot.preset;
    preferences.assist = snapshot.assist;
}

std::expected<void, std::error_code> make_directory(const std::filesystem::path& directory) {
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    return error ? std::expected<void, std::error_code>(std::unexpected(error))
                 : std::expected<void, std::error_code>{};
}

std::expected<Registry, std::error_code> initialize(const std::filesystem::path& root) {
    auto legacy = platform::load_legacy(root);
    if (!legacy) {
        return std::unexpected(legacy.error());
    }
    Registry registry;
    const bool importing = legacy->settings || legacy->session || legacy->result;
    std::error_code error;
    const auto profiles_directory = root / "profiles";
    if (std::filesystem::exists(profiles_directory, error)) {
        for (auto item = std::filesystem::directory_iterator(profiles_directory, error);
             !error && item != std::filesystem::directory_iterator{}; item.increment(error)) {
            const auto filename = item->path().filename().u8string();
            const std::string id(filename.begin(), filename.end());
            if (valid_id(id) && (!importing || id != imported_profile_id)) {
                return failure(corrupted);
            }
        }
    }
    if (error) {
        return std::unexpected(error);
    }
    if (importing) {
        PlayerRecord player;
        if (const auto& saved = legacy->settings) {
            registry.preferences = {saved->display, saved->width, saved->height};
            player.preferences.russian = saved->russian;
            player.preferences.sound = saved->sound;
            player.preferences.drag_digits = saved->drag_digits;
        }
        if (legacy->session) {
            assign_last_game(player.preferences, legacy->session->state());
            player.attempt.emplace(ActiveAttempt{std::string(imported_attempt_id), std::move(*legacy->session)});
        }
        if (const auto& summary = legacy->result) {
            if (!player.attempt) {
                player.preferences.difficulty = summary->difficulty;
                player.preferences.preset = summary->preset;
                player.preferences.assist = summary->assist;
            }
            player.results.push_back(AttemptResult{std::string(imported_result_id), summary->difficulty,
                summary->preset, summary->assist, summary->checks_used, summary->reveals_used, summary->elapsed_ms,
                std::nullopt});
        }
        registry.active = imported_profile_id;
        registry.entries.push_back({registry.active, player.preferences.russian ? "Игрок" : "Player"});
        const auto path = player_file(root, imported_profile_id);
        if (const auto created = make_directory(path.parent_path()); !created) {
            return std::unexpected(created.error());
        }
        const auto previous = latest(path, read_player);
        if (previous) {
            const auto same_attempt = (!previous->attempt && !player.attempt)
                || (previous->attempt && player.attempt && previous->attempt->id == player.attempt->id
                    && previous->attempt->session.state() == player.attempt->session.state());
            if (previous->revision != 1 || previous->preferences != player.preferences
                || !same_attempt || previous->results != player.results) {
                return failure(corrupted);
            }
            for (const auto* name : {"campaign.gsv", "campaign.gsv.bak", "campaign-attempts"}) {
                if (std::filesystem::exists(path.parent_path() / name, error)) {
                    return failure(corrupted);
                }
                if (error) {
                    return std::unexpected(error);
                }
            }
        } else if (previous.error() != missing) {
            return std::unexpected(previous.error());
        }
        if (const auto written = publish<PlayerRecord>(path, nullptr, player, write_player, true); !written) {
            return std::unexpected(written.error());
        }
    }
    // До публикации каталога файлы R1 остаются авторитетными для переноса.
    if (const auto written = publish<Registry>(root / "profiles.gsv", nullptr, registry, write_registry, true);
        !written) {
        return std::unexpected(written.error());
    }
    return registry;
}

std::int64_t saturating_add(std::int64_t current, std::int64_t next) {
    return current + std::min(next, std::numeric_limits<std::int64_t>::max() - current);
}

}  // namespace

std::expected<std::string, std::error_code> platform::new_profile_record_id() {
    return generate_record_id();
}

struct Profiles::State {
    std::filesystem::path root;
    Registry registry;
#ifdef _WIN32
    HANDLE lock = INVALID_HANDLE_VALUE;
    ~State() {
        if (lock != INVALID_HANDLE_VALUE) {
            CloseHandle(lock);
        }
    }
#else
    int lock = -1;
    ~State() {
        if (lock != -1) {
            close(lock);
        }
    }
#endif

    std::expected<void, std::error_code> commit(Registry update) {
        auto result = publish(root / "profiles.gsv", &registry, update, write_registry, true);
        if (result) {
            registry = std::move(update);
        }
        return result;
    }
};

Profiles::Profiles(std::unique_ptr<State> state) : state_(std::move(state)) {}
Profiles::~Profiles() = default;
Profiles::Profiles(Profiles&&) noexcept = default;
Profiles& Profiles::operator=(Profiles&&) noexcept = default;

std::expected<Profiles, std::error_code> Profiles::open(std::filesystem::path root) {
    if (auto created = make_directory(root); !created) {
        return std::unexpected(created.error());
    }
    auto state = std::make_unique<State>();
    state->root = std::move(root);
    const auto lock_path = state->root / ".storage.lock";
#ifdef _WIN32
    state->lock = CreateFileW(lock_path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                             OPEN_ALWAYS, FILE_ATTRIBUTE_HIDDEN, nullptr);
    if (state->lock == INVALID_HANDLE_VALUE) {
        const auto code = GetLastError();
        if (code == ERROR_SHARING_VIOLATION || code == ERROR_LOCK_VIOLATION) {
            return failure(std::errc::device_or_resource_busy);
        }
        return std::unexpected(std::error_code(static_cast<int>(code), std::system_category()));
    }
#else
    state->lock = ::open(lock_path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (state->lock == -1 || flock(state->lock, LOCK_EX | LOCK_NB) == -1) {
        const int code = errno;
        if (code == EWOULDBLOCK) {
            return failure(std::errc::device_or_resource_busy);
        }
        return std::unexpected(std::error_code(code, std::generic_category()));
    }
#endif
    const auto path = state->root / "profiles.gsv";
    const auto backup = backup_path(path);
    auto primary_record = platform::read_record(path).and_then(read_registry);
    auto backup_record = platform::read_record(backup).and_then(read_registry);
    const auto primary_revision = primary_record ? primary_record->revision : 0;
    const auto backup_revision = backup_record ? backup_record->revision : 0;
    auto registry = platform::newest(std::move(primary_record), std::move(backup_record));
    if (!registry && registry.error() == missing) {
        registry = initialize(state->root);
    }
    if (!registry) {
        return std::unexpected(registry.error());
    }
    state->registry = std::move(*registry);
    auto repaired = state->registry;
    if (recover_legacy_profiles(state->root, repaired)) {
        if (const auto result = state->commit(std::move(repaired)); !result) {
            return std::unexpected(result.error());
        }
    } else if (const auto revision = state->registry.revision;
               (primary_revision != 0 || backup_revision != 0)
               && (primary_revision != revision || backup_revision != revision)) {
        // Чтение с одной копии допускается, даже если ОС ещё не даёт починить вторую.
        const auto record = write_registry(state->registry);
        if (backup_revision != revision) {
            (void)platform::atomic_write(backup, record);
        }
        if (primary_revision != revision) {
            (void)platform::atomic_write(path, record);
        }
    }
    clear_deleted(state->root, state->registry);
    for (const auto& profile : state->registry.entries) {
        platform::cleanup_campaign_files(player_file(state->root, profile.id).parent_path(), false);
    }
    return Profiles(std::move(state));
}

const std::filesystem::path& Profiles::root() const { return state_->root; }
const std::vector<Profile>& Profiles::profiles() const { return state_->registry.entries; }
const std::string& Profiles::active_id() const { return state_->registry.active; }
const GlobalPreferences& Profiles::global_preferences() const { return state_->registry.preferences; }

std::expected<void, std::error_code> Profiles::save_global_preferences(const GlobalPreferences& preferences) {
    if (!valid_global(preferences)) {
        return failure(std::errc::invalid_argument);
    }
    auto changed = state_->registry;
    changed.preferences = preferences;
    return state_->commit(std::move(changed));
}

std::expected<Profile, std::error_code> Profiles::create(std::string_view name) {
    const auto trimmed = profile_name(name);
    if (!trimmed) {
        return failure(std::errc::invalid_argument);
    }
    if (std::ranges::any_of(profiles(), [&](const Profile& profile) { return same_name(profile.name, *trimmed); })) {
        return failure(std::errc::file_exists);
    }
    auto id = platform::new_profile_record_id();
    if (!id) {
        return std::unexpected(id.error());
    }
    const Profile profile{std::move(*id), *trimmed};
    const auto path = player_file(root(), profile.id);
    std::error_code error;
    if (!std::filesystem::create_directories(path.parent_path(), error)) {
        return error ? std::unexpected(error) : failure(std::errc::file_exists);
    }
    PlayerRecord player;
    if (const auto written = publish<PlayerRecord>(path, nullptr, player, write_player, true); !written) {
        return std::unexpected(written.error());
    }
    auto changed = state_->registry;
    changed.entries.push_back(profile);
    if (changed.active.empty()) {
        changed.active = profile.id;
    }
    if (const auto written = state_->commit(std::move(changed)); !written) {
        return std::unexpected(written.error());
    }
    return profile;
}

std::expected<void, std::error_code> Profiles::rename(std::string_view id, std::string_view name) {
    const auto trimmed = profile_name(name);
    if (!trimmed) {
        return failure(std::errc::invalid_argument);
    }
    if (std::ranges::any_of(profiles(), [&](const Profile& other) {
            return other.id != id && same_name(other.name, *trimmed);
        })) {
        return failure(std::errc::file_exists);
    }
    auto changed = state_->registry;
    const auto profile = std::ranges::find(changed.entries, id, &Profile::id);
    if (profile == changed.entries.end()) {
        return failure(missing);
    }
    profile->name = *trimmed;
    return state_->commit(std::move(changed));
}

std::expected<void, std::error_code> Profiles::activate(std::string_view id) {
    const auto found = find_player(root(), state_->registry, id);
    if (!found) {
        return std::unexpected(found.error());
    }
    if (id == active_id()) {
        return {};
    }
    auto changed = state_->registry;
    changed.active = id;
    return state_->commit(std::move(changed));
}

std::expected<void, std::error_code> Profiles::erase(std::string_view id) {
    auto changed = state_->registry;
    const auto target = std::ranges::find(changed.entries, id, &Profile::id);
    if (target == changed.entries.end()) {
        return failure(missing);
    }
    changed.deleted.emplace_back(id);
    changed.entries.erase(target);
    if (changed.active == id) {
        changed.active.clear();
    }
    auto result = state_->commit(std::move(changed));
    if (result) {
        clear_deleted(root(), state_->registry);
    }
    return result;
}

std::expected<PlayerPreferences, std::error_code> Profiles::player_preferences() const {
    return player_preferences(active_id());
}

std::expected<PlayerPreferences, std::error_code> Profiles::player_preferences(std::string_view id) const {
    return find_player(root(), state_->registry, id).transform([](const PlayerRecord& player) {
        return player.preferences;
    });
}

std::expected<void, std::error_code> Profiles::save_player_preferences(const PlayerPreferences& preferences) {
    if (!valid_player(preferences)) {
        return failure(std::errc::invalid_argument);
    }
    const auto previous = find_player(root(), state_->registry, active_id());
    if (!previous) {
        return std::unexpected(previous.error());
    }
    auto updated = *previous;
    updated.preferences = preferences;
    return publish(player_file(root(), active_id()), &*previous, updated, write_player, false);
}

std::expected<std::optional<ActiveAttempt>, std::error_code> Profiles::load_attempt() const {
    return load_attempt(active_id());
}

std::expected<std::optional<ActiveAttempt>, std::error_code> Profiles::load_attempt(std::string_view id) const {
    auto player = find_player(root(), state_->registry, id);
    if (!player) {
        return std::unexpected(player.error());
    }
    return std::move(player->attempt);
}

std::expected<std::string, std::error_code> Profiles::start_attempt(const SessionSnapshot& snapshot) {
    const auto restored = Session::restore(snapshot);
    if (!restored || snapshot.history.size() > platform::max_session_history) {
        return failure(std::errc::invalid_argument);
    }
    const auto previous = find_player(root(), state_->registry, active_id());
    if (!previous) {
        return std::unexpected(previous.error());
    }
    const auto id = platform::new_profile_record_id();
    if (!id) {
        return std::unexpected(id.error());
    }
    auto updated = *previous;
    updated.attempt.emplace(ActiveAttempt{*id, *restored});
    assign_last_game(updated.preferences, snapshot);
    if (const auto result = publish(player_file(root(), active_id()), &*previous, updated, write_player, false);
        !result) {
        return std::unexpected(result.error());
    }
    return *id;
}

std::expected<void, std::error_code> Profiles::save_attempt(std::string_view id, const SessionSnapshot& snapshot,
                                                           const Session* verified) {
    if (snapshot.history.size() > platform::max_session_history) {
        return failure(std::errc::invalid_argument);
    }
    const auto previous = find_player(root(), state_->registry, active_id(), verified);
    if (!previous) {
        return std::unexpected(previous.error());
    }
    if (!previous->attempt || previous->attempt->id != id
        || previous->attempt->session.state().puzzle != snapshot.puzzle
        || previous->attempt->session.state().assist != snapshot.assist
        || previous->attempt->session.state().preset != snapshot.preset) {
        return failure(std::errc::invalid_argument);
    }
    auto restored = Session::restore(snapshot, &previous->attempt->session);
    if (!restored) {
        return failure(std::errc::invalid_argument);
    }
    auto updated = *previous;
    updated.attempt->session = std::move(*restored);
    return publish(player_file(root(), active_id()), &*previous, updated, write_player, false);
}

std::expected<void, std::error_code> Profiles::finish_attempt(std::string_view id, const SessionSnapshot& snapshot,
                                                            std::int64_t completed_unix_ms) {
    const auto previous = find_player(root(), state_->registry, active_id());
    if (!previous) {
        return std::unexpected(previous.error());
    }
    if (std::ranges::find(previous->results, id, &AttemptResult::attempt_id) != previous->results.end()) {
        return {};
    }
    if (!previous->attempt || previous->attempt->id != id || completed_unix_ms < 0
        || previous->attempt->session.state().puzzle != snapshot.puzzle
        || previous->attempt->session.state().assist != snapshot.assist
        || previous->attempt->session.state().preset != snapshot.preset || snapshot.elapsed_ms < 0
        || snapshot.checks_used < 0 || snapshot.reveals_used < 0
        || (snapshot.assist.checks != -1 && snapshot.checks_used > snapshot.assist.checks)
        || (snapshot.assist.reveals != -1 && snapshot.reveals_used > snapshot.assist.reveals)
        || !std::ranges::equal(snapshot.cells, snapshot.puzzle.solution, {}, &Cell::value)) {
        return failure(std::errc::invalid_argument);
    }
    auto updated = *previous;
    updated.attempt.reset();
    updated.results.push_back(AttemptResult{std::string(id), snapshot.puzzle.difficulty, snapshot.preset,
        snapshot.assist, snapshot.checks_used, snapshot.reveals_used, snapshot.elapsed_ms, completed_unix_ms,
        snapshot.puzzle.type, side(snapshot.puzzle.format)});
    return publish(player_file(root(), active_id()), &*previous, updated, write_player, true);
}

std::expected<std::vector<AttemptResult>, std::error_code> Profiles::history() const {
    auto player = find_player(root(), state_->registry, active_id());
    if (!player) {
        return std::unexpected(player.error());
    }
    std::ranges::reverse(player->results);
    return std::move(player->results);
}

std::vector<AttemptResult> filter_results(const std::vector<AttemptResult>& results, const ResultsFilter& filter) {
    std::vector<AttemptResult> filtered;
    std::ranges::copy_if(results, std::back_inserter(filtered), [&](const AttemptResult& item) {
        return (!filter.difficulty || item.difficulty == filter.difficulty)
            && (!filter.preset || item.preset == filter.preset)
            && (!filter.assist || item.assist == filter.assist)
            && (!filter.format || item.size == side(*filter.format))
            && (!filter.type || item.type == filter.type);
    });
    return filtered;
}

ResultStatistics summarize_results(const std::vector<AttemptResult>& results) {
    ResultStatistics summary;
    summary.solved = results.size();
    if (results.empty()) {
        return summary;
    }
    const auto& first = results.front();
    bool comparable = true;
    bool same_format = true;
    auto fastest = first.elapsed_ms;
    long double exact_time = 0;
    for (const auto& result : results) {
        same_format = same_format && result.type == first.type && result.size == first.size;
        comparable = comparable && result.difficulty == first.difficulty && result.assist == first.assist;
        fastest = std::min(fastest, result.elapsed_ms);
        summary.total_elapsed_ms = saturating_add(summary.total_elapsed_ms, result.elapsed_ms);
        summary.checks_used = saturating_add(summary.checks_used, result.checks_used);
        summary.reveals_used = saturating_add(summary.reveals_used, result.reveals_used);
        exact_time += result.elapsed_ms;
    }
    if (same_format) {
        const auto average = exact_time / results.size();
        const auto maximum = std::numeric_limits<std::int64_t>::max();
        summary.average_elapsed_ms = average >= static_cast<long double>(maximum)
            ? maximum : static_cast<std::int64_t>(average);
    }
    if (same_format && comparable) {
        summary.best_elapsed_ms = fastest;
    }
    return summary;
}

}  // namespace gridelium
