#include "storage.hpp"
#include "thermo_storage.hpp"

#include "file_io.hpp"
#include "../core/killer.hpp"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <fstream>
#include <limits>
#include <locale>
#include <memory>
#include <sstream>
#include <string>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#endif

namespace gridelium {
namespace {

constexpr auto corrupted = std::errc::illegal_byte_sequence;
constexpr auto missing = std::errc::no_such_file_or_directory;
constexpr std::uintmax_t max_record_bytes = 8 * 1024 * 1024;

std::unexpected<std::error_code> failure(std::errc code) {
    return std::unexpected(std::make_error_code(code));
}

#ifdef _WIN32
struct HandleCloser {
    void operator()(void* handle) const { CloseHandle(handle); }
};
using Handle = std::unique_ptr<void, HandleCloser>;

std::error_code win_error(DWORD code = GetLastError()) {
    return code ? std::error_code(static_cast<int>(code), std::system_category())
                : std::make_error_code(std::errc::io_error);
}

// Раздельные загрузка предыдущего состояния и запись резерва защищены от
// одновременных вызовов другого экземпляра программы.
std::expected<Handle, std::error_code> lock_storage(const std::filesystem::path& root) {
    const auto file = root / L".storage.lock";
    const auto lock = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                                  OPEN_ALWAYS, FILE_ATTRIBUTE_HIDDEN, nullptr);
    if (lock == INVALID_HANDLE_VALUE) {
        return std::unexpected(win_error());
    }
    return Handle(lock);
}
#endif

std::expected<std::string, std::error_code> read_file(const std::filesystem::path& name,
                                                     std::uintmax_t size_limit = max_record_bytes) {
    std::error_code error;
    const auto size = std::filesystem::file_size(name, error);
    if (error) {
        return std::unexpected(error);
    }
    if (size > size_limit || size > static_cast<std::uintmax_t>(std::numeric_limits<std::streamsize>::max())
        || size > std::string{}.max_size()) {
        return failure(std::errc::file_too_large);
    }
    std::ifstream input(name, std::ios::binary);
    if (!input) {
        return failure(std::errc::io_error);
    }
    std::string contents(static_cast<std::size_t>(size), '\0');
    input.read(contents.data(), static_cast<std::streamsize>(contents.size()));
    if (!input || input.peek() != std::char_traits<char>::eof()) {
        return failure(std::errc::io_error);
    }
    return contents;
}

std::expected<void, std::error_code> validate_storage_root(const std::filesystem::path& root) {
    std::error_code error;
    const auto status = std::filesystem::status(root, error);
    if (error && error != missing) {
        return std::unexpected(error);
    }
    if (std::filesystem::exists(status) && !std::filesystem::is_directory(status)) {
        return failure(std::errc::not_a_directory);
    }
    return {};
}

std::filesystem::path backup_path(std::filesystem::path path) {
    path += ".bak";
    return path;
}

template<class Number>
bool read_number(std::istream& input, Number& value) {
    std::string token;
    if (!(input >> token)) {
        return false;
    }
    const auto [end, code] = std::from_chars(token.data(), token.data() + token.size(), value);
    return code == std::errc{} && end == token.data() + token.size();
}

bool read_bool(std::istream& input, bool& value) {
    int parsed = 0;
    if (!read_number(input, parsed) || (parsed != 0 && parsed != 1)) {
        return false;
    }
    value = parsed != 0;
    return true;
}

template<class Enum>
bool read_enum(std::istream& input, Enum& value, Enum upper_bound) {
    int parsed = 0;
    if (!read_number(input, parsed) || parsed < 0 || parsed > static_cast<int>(upper_bound)) {
        return false;
    }
    value = static_cast<Enum>(parsed);
    return true;
}

std::uint32_t checksum(std::string_view text) {
    // Контроль случайного повреждения, в том числе замены одного допустимого
    // числа другим. Это не механизм доверия к пользовательскому файлу.
    std::uint32_t result = 2166136261u;
    for (const unsigned char byte : text) {
        result = (result ^ byte) * 16777619u;
    }
    return result;
}

std::string encode(std::string_view kind, std::string payload, int version = 1) {
    return "GRIDELIUM " + std::string(kind) + " " + std::to_string(version) + " "
        + std::to_string(checksum(payload)) + "\n" + payload;
}

std::expected<std::string_view, std::error_code> decode(std::string_view kind, std::string_view record,
                                                       int* read_version = nullptr, int max_version = 1) {
    const auto boundary = record.find('\n');
    if (boundary == std::string_view::npos || boundary > 64) {
        return failure(corrupted);
    }
    const auto payload = record.substr(boundary + 1);
    std::istringstream header{std::string(record.substr(0, boundary))};
    header.imbue(std::locale::classic());
    std::string signature;
    std::string file_kind;
    int version = 0;
    std::uint32_t expected_checksum = 0;
    if (!(header >> signature >> file_kind) || signature != "GRIDELIUM" || file_kind != kind
        || !read_number(header, version)) {
        return failure(corrupted);
    }
    if (version < 1 || version > max_version) {
        return failure(std::errc::protocol_not_supported);
    }
    if (!read_number(header, expected_checksum) || expected_checksum != checksum(payload)) {
        return failure(corrupted);
    }
    if (read_version) {
        *read_version = version;
    }
    return payload;
}

bool complete(std::istream& input) {
    return (input >> std::ws).eof();
}

bool valid_settings(const Settings& settings) {
    return settings.display >= DisplayMode::Windowed && settings.display <= DisplayMode::Borderless
        && settings.width >= 640 && settings.width <= 16384
        && settings.height >= 480 && settings.height <= 16384;
}

std::expected<Settings, std::error_code> parse_settings(std::string_view record) {
    const auto payload = decode("SETTINGS", record);
    if (!payload) {
        return std::unexpected(payload.error());
    }
    std::istringstream input{std::string(*payload)};
    input.imbue(std::locale::classic());
    Settings settings;
    if (!read_bool(input, settings.russian) || !read_bool(input, settings.drag_digits)
        || !read_bool(input, settings.sound) || !read_enum(input, settings.display, DisplayMode::Borderless)
        || !read_number(input, settings.width) || !read_number(input, settings.height)
        || !valid_settings(settings) || !complete(input)) {
        return failure(corrupted);
    }
    return settings;
}

bool read_cell(std::istream& input, Cell& cell, int side_length) {
    int value = 0;
    const auto notes_mask = (std::uint32_t{1} << (side_length + 1)) - 2;
    if (!read_number(input, value) || value < 0 || value > side_length
        || !read_number(input, cell.notes) || (cell.notes & ~notes_mask) != 0
        || !read_bool(input, cell.confirmed)) {
        return false;
    }
    cell.value = static_cast<std::uint8_t>(value);
    return true;
}

void write_cell(std::ostream& output, const Cell& cell) {
    output << static_cast<int>(cell.value) << ' ' << cell.notes << ' ' << cell.confirmed << ' ';
}

bool read_grid(std::istream& input, Grid& grid, int side_length, bool decimal) {
    if (decimal) {
        for (auto& digit : grid) {
            int value = 0;
            if (!read_number(input, value) || value < 0 || value > side_length) {
                return false;
            }
            digit = static_cast<std::uint8_t>(value);
        }
        return true;
    }
    std::string digits;
    if (!(input >> digits) || digits.size() != grid.size()) {
        return false;
    }
    for (std::size_t position = 0; position < grid.size(); ++position) {
        if (digits[position] < '0' || digits[position] > '9') {
            return false;
        }
        grid[position] = static_cast<std::uint8_t>(digits[position] - '0');
    }
    return true;
}

void write_grid(std::ostream& output, const Grid& grid, bool decimal) {
    for (const auto value : grid) {
        if (decimal) {
            output << static_cast<int>(value) << ' ';
        } else {
            output << static_cast<char>('0' + value);
        }
    }
    output << '\n';
}

struct ResultSummary {
    Difficulty difficulty;
    AssistPreset preset;
    Assist assist;
    int checks_used;
    int reveals_used;
    std::int64_t elapsed_ms;
};

struct PlayData {
    std::optional<Session> session;
    std::optional<ResultSummary> result;
};

ResultSummary summarize(const SessionSnapshot& snapshot) {
    return {
        snapshot.puzzle.difficulty, snapshot.preset, snapshot.assist, snapshot.checks_used,
        snapshot.reveals_used, snapshot.elapsed_ms
    };
}

bool read_summary(std::istream& input, ResultSummary& summary) {
    return read_enum(input, summary.difficulty, Difficulty::Hard)
        && read_enum(input, summary.preset, AssistPreset::Custom)
        && read_bool(input, summary.assist.block_conflicts) && read_bool(input, summary.assist.highlight)
        && read_number(input, summary.assist.checks) && summary.assist.checks >= -1
        && read_number(input, summary.assist.reveals) && summary.assist.reveals >= -1
        && read_number(input, summary.checks_used) && summary.checks_used >= 0
        && read_number(input, summary.reveals_used) && summary.reveals_used >= 0
        && (summary.assist.checks == -1 || summary.checks_used <= summary.assist.checks)
        && (summary.assist.reveals == -1 || summary.reveals_used <= summary.assist.reveals)
        && read_number(input, summary.elapsed_ms) && summary.elapsed_ms >= 0;
}

void write_summary(std::ostream& output, const ResultSummary& summary) {
    output << static_cast<int>(summary.difficulty) << ' ' << static_cast<int>(summary.preset) << ' '
           << summary.assist.block_conflicts << ' ' << summary.assist.highlight << ' ' << summary.assist.checks
           << ' ' << summary.assist.reveals << ' ' << summary.checks_used << ' ' << summary.reveals_used
           << ' ' << summary.elapsed_ms << '\n';
}

bool solved(const SessionSnapshot& snapshot) {
    if (snapshot.cells.size() != snapshot.puzzle.solution.size() || snapshot.cells.empty()) {
        return false;
    }
    for (std::size_t cell = 0; cell < snapshot.cells.size(); ++cell) {
        if (snapshot.cells[cell].value != snapshot.puzzle.solution[cell]) {
            return false;
        }
    }
    return true;
}

std::expected<PlayData, std::error_code> parse_play_with_puzzle(std::string_view record, const Session* verified) {
    int version = 0;
    const auto payload = decode("PLAY", record, &version, 5);
    if (!payload) {
        return std::unexpected(payload.error());
    }
    std::istringstream input{std::string(*payload)};
    input.imbue(std::locale::classic());
    PlayData data;
    bool has_result = false;
    if (!read_bool(input, has_result)) {
        return failure(corrupted);
    }
    if (has_result) {
        ResultSummary summary{};
        if (!read_summary(input, summary)) {
            return failure(corrupted);
        }
        data.result = summary;
    }
    bool has_session = false;
    if (!read_bool(input, has_session)) {
        return failure(corrupted);
    }
    if (!has_session) {
        if (!complete(input)) {
            return failure(corrupted);
        }
        return data;
    }
    SessionSnapshot snapshot{};
    ResultSummary summary{};
    if (!read_summary(input, summary) || !read_number(input, snapshot.puzzle.seed)) {
        return failure(corrupted);
    }
    if (version >= 2) {
        int format = 0;
        if (!read_number(input, format) || !valid_format(static_cast<Format>(format))
            || !read_number(input, snapshot.puzzle.generation)) {
            return failure(corrupted);
        }
        snapshot.puzzle.format = static_cast<Format>(format);
        if (version >= 3) {
            int type = 0;
            std::size_t cage_count = 0;
            if (!read_number(input, type) || !read_number(input, cage_count) || cage_count > cell_count) {
                return failure(corrupted);
            }
            if (type == static_cast<int>(PuzzleType::Killer) && snapshot.puzzle.format == Format::Classic) {
                snapshot.puzzle.type = PuzzleType::Killer;
            } else if (version == 5 && type == static_cast<int>(PuzzleType::Thermo) && cage_count == 0) {
                snapshot.puzzle.type = PuzzleType::Thermo;
                if (!platform::read_thermometers(input, snapshot.puzzle)) {
                    return failure(corrupted);
                }
            } else if (version == 3 || type != static_cast<int>(PuzzleType::Classic) || cage_count != 0) {
                return failure(corrupted);
            }
            for (std::size_t i = 0; i < cage_count; ++i) {
                Cage cage;
                std::size_t count = 0;
                if (!read_number(input, cage.sum) || !read_number(input, count) || count < 1 || count > max_cage_size) {
                    return failure(corrupted);
                }
                cage.cells.resize(count);
                for (auto& cell : cage.cells) {
                    if (!read_number(input, cell)) {
                        return failure(corrupted);
                    }
                }
                snapshot.puzzle.cages.push_back(std::move(cage));
            }
        }
        const int expected = generation_for(snapshot.puzzle.type, snapshot.puzzle.format);
        if (snapshot.puzzle.generation != expected) {
            return failure(std::errc::protocol_not_supported);
        }
    }
    const auto size = cells(snapshot.puzzle.format);
    const auto side_length = side(snapshot.puzzle.format);
    snapshot.cells.resize(size);
    snapshot.puzzle.givens.resize(size);
    snapshot.puzzle.solution.resize(size);
    if (!read_grid(input, snapshot.puzzle.givens, side_length, version >= 2)
        || !read_grid(input, snapshot.puzzle.solution, side_length, version >= 2)) {
        return failure(corrupted);
    }
    snapshot.puzzle.difficulty = summary.difficulty;
    snapshot.preset = summary.preset;
    snapshot.assist = summary.assist;
    snapshot.checks_used = summary.checks_used;
    snapshot.reveals_used = summary.reveals_used;
    snapshot.elapsed_ms = summary.elapsed_ms;
    for (auto& cell : snapshot.cells) {
        if (!read_cell(input, cell, side_length)) {
            return failure(corrupted);
        }
    }
    std::size_t entries = 0;
    if (!read_number(input, entries) || entries > platform::max_session_history
        || !read_number(input, snapshot.cursor) || snapshot.cursor > entries
        || (version >= 4 && (!read_number(input, snapshot.fixed_history) || snapshot.fixed_history > snapshot.cursor))) {
        return failure(corrupted);
    }
    const auto read_edit = [&](CellEdit& change) {
        return read_number(input, change.cell) && change.cell >= 0 && change.cell < size
            && read_cell(input, change.before, side_length) && read_cell(input, change.after, side_length);
    };
    snapshot.history.reserve(entries);
    for (std::size_t i = 0; i < entries; ++i) {
        Edit edit{};
        bool has_second = false;
        if (!read_edit(edit) || (version >= 4 && !read_bool(input, has_second))) {
            return failure(corrupted);
        }
        if (has_second && !read_edit(edit.second.emplace())) {
            return failure(corrupted);
        }
        snapshot.history.push_back(edit);
    }
    if (!complete(input) || solved(snapshot)) {
        return failure(corrupted);
    }
    data.session = Session::restore(std::move(snapshot), verified);
    if (!data.session) {
        return failure(corrupted);
    }
    return data;
}

std::expected<PlayData, std::error_code> parse_play(std::string_view record) {
    return parse_play_with_puzzle(record, nullptr);
}

std::string write_play(const std::optional<ResultSummary>& result, const SessionSnapshot* snapshot) {
    const bool killer = snapshot && snapshot->puzzle.type == PuzzleType::Killer;
    const bool thermo = snapshot && snapshot->puzzle.type == PuzzleType::Thermo;
    const bool grouped = thermo || (snapshot && (snapshot->fixed_history != 0 ||
        std::ranges::any_of(snapshot->history, [](const Edit& edit) { return edit.second.has_value(); })));
    const bool extended = grouped || killer || (snapshot && snapshot->puzzle.format != Format::Classic);
    std::ostringstream output;
    output.imbue(std::locale::classic());
    output << result.has_value() << '\n';
    if (result) {
        write_summary(output, *result);
    }
    output << (snapshot != nullptr) << '\n';
    if (snapshot) {
        write_summary(output, summarize(*snapshot));
        output << snapshot->puzzle.seed << '\n';
        if (extended) {
            output << side(snapshot->puzzle.format) << ' ' << snapshot->puzzle.generation << '\n';
        }
        if (killer || grouped) {
            output << static_cast<int>(snapshot->puzzle.type) << ' ' << snapshot->puzzle.cages.size() << '\n';
            for (const auto& cage : snapshot->puzzle.cages) {
                output << cage.sum << ' ' << cage.cells.size();
                for (int cell : cage.cells) output << ' ' << cell;
                output << '\n';
            }
            if (thermo) {
                platform::write_thermometers(output, snapshot->puzzle);
                output << '\n';
            }
        }
        write_grid(output, snapshot->puzzle.givens, extended);
        write_grid(output, snapshot->puzzle.solution, extended);
        for (const auto& cell : snapshot->cells) {
            write_cell(output, cell);
        }
        output << '\n' << snapshot->history.size() << ' ' << snapshot->cursor;
        if (grouped) {
            output << ' ' << snapshot->fixed_history;
        }
        output << '\n';
        const auto write_edit = [&](const CellEdit& change) {
            output << change.cell << ' ';
            write_cell(output, change.before);
            write_cell(output, change.after);
        };
        for (const auto& edit : snapshot->history) {
            write_edit(edit);
            if (grouped) {
                output << edit.second.has_value() << ' ';
                if (edit.second) {
                    write_edit(*edit.second);
                }
            }
            output << '\n';
        }
    }
    return encode("PLAY", output.str(), thermo ? 5 : grouped ? 4 : killer ? 3 : extended ? 2 : 1);
}

template<class T>
using Parser = std::expected<T, std::error_code>(*)(std::string_view);

template<class T>
std::expected<T, std::error_code> recover(const std::filesystem::path& path, Parser<T> parse) {
    const auto primary = read_file(path).and_then(parse);
    // При наличии файла будущей версии нельзя откатываться к более старым данным.
    if (primary || primary.error() == std::errc::protocol_not_supported) {
        return primary;
    }
    const auto backup = read_file(backup_path(path)).and_then(parse);
    if (backup || backup.error() == std::errc::protocol_not_supported) {
        return backup;
    }
    return primary.error() == missing ? backup : primary;
}

template<class T>
std::expected<void, std::error_code> write_record(const std::filesystem::path& path, std::string record,
                                                  Parser<T> parse, bool discard_old = false) {
    const auto previous = read_file(path);
    const auto backup = backup_path(path);
    if (discard_old) {
        const auto compact = platform::atomic_write(backup, record);
        if (!compact) {
            return compact;
        }
    } else if (previous && parse(*previous)) {
        const auto previous_copy = platform::atomic_write(backup, *previous);
        if (!previous_copy) {
            return previous_copy;
        }
    }
    return platform::atomic_write(path, record);
}

}  // namespace

std::expected<platform::LegacyData, std::error_code> platform::load_legacy(const std::filesystem::path& root) {
    LegacyData result;
    const auto settings = recover(root / "settings.gsv", parse_settings);
    if (settings) {
        result.settings = *settings;
    } else if (settings.error() != missing) {
        return std::unexpected(settings.error());
    }
    auto play = recover(root / "play.gsv", parse_play);
    if (play) {
        result.session = std::move(play->session);
        if (const auto& summary = play->result) {
            result.result = LegacyResult{summary->difficulty, summary->preset, summary->assist,
                summary->checks_used, summary->reveals_used, summary->elapsed_ms};
        }
    } else if (play.error() != missing) {
        return std::unexpected(play.error());
    }
    return result;
}

std::string platform::encode_snapshot(const SessionSnapshot& snapshot) {
    return write_play(std::nullopt, &snapshot);
}

std::expected<Session, std::error_code> platform::decode_snapshot(std::string_view record, const Session* verified) {
    auto parsed = parse_play_with_puzzle(record, verified);
    if (!parsed) {
        return std::unexpected(parsed.error());
    }
    if (!parsed->session || parsed->result) {
        return failure(corrupted);
    }
    return std::move(*parsed->session);
}

std::expected<std::string, std::error_code> platform::read_record(const std::filesystem::path& path) {
    return read_file(path, std::numeric_limits<std::uintmax_t>::max());
}

std::expected<std::string, std::error_code> platform::read_record(const std::filesystem::path& path,
                                                                std::uintmax_t size_limit) {
    return read_file(path, size_limit);
}

std::string platform::pack_record(std::string_view kind, std::string payload, int version) {
    return encode(kind, std::move(payload), version);
}

std::expected<std::string_view, std::error_code> platform::unpack_record(std::string_view kind,
    std::string_view record, int* version, int max_version) {
    return decode(kind, record, version, max_version);
}

std::expected<void, std::error_code> platform::atomic_write(const std::filesystem::path& path, std::string_view data) {
    static std::atomic<unsigned> revision = 0;
    auto temporary_path = path;
#ifdef _WIN32
    temporary_path += L".tmp-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++revision);
    const auto raw = CreateFileW(temporary_path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                 FILE_ATTRIBUTE_NORMAL, nullptr);
    if (raw == INVALID_HANDLE_VALUE) {
        return std::unexpected(win_error());
    }
    Handle file(raw);
    while (!data.empty()) {
        const auto requested = static_cast<DWORD>(std::min<std::size_t>(data.size(), std::numeric_limits<DWORD>::max()));
        DWORD written = 0;
        if (!WriteFile(file.get(), data.data(), requested, &written, nullptr) || written == 0) {
            const auto error = win_error();
            file.reset();
            DeleteFileW(temporary_path.c_str());
            return std::unexpected(error);
        }
        data.remove_prefix(written);
    }
    if (!FlushFileBuffers(file.get())) {
        const auto error = win_error();
        file.reset();
        DeleteFileW(temporary_path.c_str());
        return std::unexpected(error);
    }
    file.reset();
    constexpr int replace_attempts = 6;
    DWORD replace_error = ERROR_SUCCESS;
    for (int attempt = 0; attempt < replace_attempts; ++attempt) {
        if (MoveFileExW(temporary_path.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            replace_error = ERROR_SUCCESS;
            break;
        }
        replace_error = GetLastError();
        const bool temporarily_busy = replace_error == ERROR_ACCESS_DENIED || replace_error == ERROR_SHARING_VIOLATION
            || replace_error == ERROR_LOCK_VIOLATION;
        if (!temporarily_busy || attempt + 1 == replace_attempts) {
            break;
        }
        // Windows может кратковременно запрещать замену открытого для чтения файла.
        Sleep(10);
    }
    if (replace_error != ERROR_SUCCESS) {
        DeleteFileW(temporary_path.c_str());
        return std::unexpected(win_error(replace_error));
    }
#else
    temporary_path += ".tmp-" + std::to_string(++revision);
    std::ofstream output(temporary_path, std::ios::binary | std::ios::trunc);
    output.write(data.data(), static_cast<std::streamsize>(data.size()));
    output.close();
    std::error_code error;
    if (output) {
        std::filesystem::rename(temporary_path, path, error);
    } else {
        error = std::make_error_code(std::errc::io_error);
    }
    if (error) {
        std::error_code ignored;
        std::filesystem::remove(temporary_path, ignored);
        return std::unexpected(error);
    }
#endif
    return {};
}

std::expected<std::filesystem::path, std::error_code> data_root() {
#ifdef _WIN32
    PWSTR raw = nullptr;
    const auto result = SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &raw);
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> local_app_data(raw, &CoTaskMemFree);
    if (FAILED(result) || raw == nullptr) {
        return std::unexpected(win_error(static_cast<DWORD>(HRESULT_CODE(result))));
    }
    return std::filesystem::path(local_app_data.get()) / L"Gridelium";
#else
    return failure(std::errc::operation_not_supported);
#endif
}

Storage::Storage(std::filesystem::path root) : root_(std::move(root)) {}

const std::filesystem::path& Storage::root() const {
    return root_;
}

std::expected<Settings, std::error_code> Storage::load_settings() const {
    if (const auto valid_root = validate_storage_root(root_); !valid_root) {
        return std::unexpected(valid_root.error());
    }
    const auto result = recover(root_ / "settings.gsv", parse_settings);
    if (!result && result.error() == missing) {
        return Settings{};
    }
    return result;
}

std::expected<void, std::error_code> Storage::save_settings(const Settings& settings) const {
    if (!valid_settings(settings)) {
        return failure(std::errc::invalid_argument);
    }
    std::error_code error;
    std::filesystem::create_directories(root_, error);
    if (error) {
        return std::unexpected(error);
    }
#ifdef _WIN32
    const auto lock = lock_storage(root_);
    if (!lock) {
        return std::unexpected(lock.error());
    }
#endif
    const auto name = root_ / "settings.gsv";
    const auto current = recover(name, parse_settings);
    if (!current && current.error() == std::errc::protocol_not_supported) {
        return std::unexpected(current.error());
    }
    std::ostringstream output;
    output.imbue(std::locale::classic());
    output << settings.russian << ' ' << settings.drag_digits << ' ' << settings.sound << ' '
           << static_cast<int>(settings.display) << ' ' << settings.width << ' ' << settings.height << '\n';
    return write_record(name, encode("SETTINGS", output.str()), parse_settings);
}

std::expected<std::optional<Session>, std::error_code> Storage::load_session() const {
    if (const auto valid_root = validate_storage_root(root_); !valid_root) {
        return std::unexpected(valid_root.error());
    }
    auto result = recover(root_ / "play.gsv", parse_play);
    if (result) {
        return std::move(result->session);
    }
    if (result.error() == missing) {
        return std::optional<Session>{};
    }
    return std::unexpected(result.error());
}

std::expected<void, std::error_code> Storage::save_session(const SessionSnapshot& snapshot) const {
    if (snapshot.puzzle.format != Format::Classic || snapshot.history.size() > platform::max_session_history
        || solved(snapshot) || !Session::restore(snapshot)) {
        return failure(std::errc::invalid_argument);
    }
    std::error_code error;
    std::filesystem::create_directories(root_, error);
    if (error) {
        return std::unexpected(error);
    }
#ifdef _WIN32
    const auto lock = lock_storage(root_);
    if (!lock) {
        return std::unexpected(lock.error());
    }
#endif
    const auto name = root_ / "play.gsv";
    const auto current = recover(name, parse_play);
    if (!current && current.error() == std::errc::protocol_not_supported) {
        return std::unexpected(current.error());
    }
    return write_record(name, write_play(current ? current->result : std::nullopt, &snapshot), parse_play);
}

std::expected<void, std::error_code> Storage::finish_session(const SessionSnapshot& snapshot) const {
    if (snapshot.puzzle.format != Format::Classic || !valid_solution(snapshot.puzzle.solution) || !solved(snapshot)) {
        return failure(std::errc::invalid_argument);
    }
    std::error_code error;
    std::filesystem::create_directories(root_, error);
    if (error) {
        return std::unexpected(error);
    }
#ifdef _WIN32
    const auto lock = lock_storage(root_);
    if (!lock) {
        return std::unexpected(lock.error());
    }
#endif
    const auto name = root_ / "play.gsv";
    const auto current = recover(name, parse_play);
    if (!current && current.error() == std::errc::protocol_not_supported) {
        return std::unexpected(current.error());
    }
    return write_record(name, write_play(summarize(snapshot), nullptr), parse_play, true);
}

}  // namespace gridelium
