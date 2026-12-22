#pragma once

#include "file_io.hpp"

#include <algorithm>
#include <charconv>
#include <istream>
#include <limits>
#include <ostream>

namespace gridelium::platform {

inline constexpr auto missing = std::errc::no_such_file_or_directory;
inline constexpr auto corrupted = std::errc::illegal_byte_sequence;

std::expected<std::string, std::error_code> new_profile_record_id();

// Удаляет только файлы штатного формата и только внутри папки подтверждённого ID.
void cleanup_campaign_files(const std::filesystem::path& profile_directory, bool delete_profile);
void cleanup_book_files(const std::filesystem::path& profile_directory);

inline std::unexpected<std::error_code> failure(std::errc code) {
    return std::unexpected(std::make_error_code(code));
}

inline bool valid_id(std::string_view id) {
    return id.size() == 32 && std::ranges::all_of(id, [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    });
}

template<class Number>
bool number(std::istream& input, Number& result) {
    std::string token;
    if (!(input >> token)) {
        return false;
    }
    const auto [end, error] = std::from_chars(token.data(), token.data() + token.size(), result);
    return error == std::errc{} && end == token.data() + token.size();
}

inline bool flag(std::istream& input, bool& result) {
    int value = -1;
    if (!number(input, value) || (value != 0 && value != 1)) {
        return false;
    }
    result = value == 1;
    return true;
}

template<class Enum>
bool enumeration(std::istream& input, Enum& result, Enum upper) {
    int value = -1;
    if (!number(input, value) || value < 0 || value > static_cast<int>(upper)) {
        return false;
    }
    result = static_cast<Enum>(value);
    return true;
}

inline bool valid_assist(const Assist& assist) {
    return assist.checks >= -1 && assist.reveals >= -1;
}

inline bool read_assist(std::istream& input, Assist& assist) {
    return flag(input, assist.block_conflicts) && flag(input, assist.highlight)
        && number(input, assist.checks) && number(input, assist.reveals) && valid_assist(assist);
}

inline void write_assist(std::ostream& output, const Assist& assist) {
    output << assist.block_conflicts << ' ' << assist.highlight << ' ' << assist.checks << ' ' << assist.reveals;
}

inline std::filesystem::path backup_path(std::filesystem::path path) {
    path += ".bak";
    return path;
}

template<class Record>
using Parser = std::expected<Record, std::error_code>(*)(std::string_view);

template<class Record>
std::expected<Record, std::error_code> newest(std::expected<Record, std::error_code> primary,
                                              std::expected<Record, std::error_code> backup) {
    if (!primary && primary.error() == std::errc::protocol_not_supported) {
        return primary;
    }
    if (!backup && backup.error() == std::errc::protocol_not_supported) {
        return backup;
    }
    if (backup && (!primary || backup->revision > primary->revision)) {
        return backup;
    }
    if (!primary && !backup && primary.error() == missing) {
        return backup;
    }
    return primary;
}

template<class Record>
std::expected<Record, std::error_code> latest(const std::filesystem::path& path, Parser<Record> parse) {
    return newest(platform::read_record(path).and_then(parse),
                  platform::read_record(backup_path(path)).and_then(parse));
}

template<class Record>
std::expected<void, std::error_code> publish(const std::filesystem::path& path, const Record* previous,
                                            Record& next, std::string(*serialize)(const Record&), bool mirror) {
    if (previous && previous->revision == std::numeric_limits<std::uint64_t>::max()) {
        return failure(std::errc::value_too_large);
    }
    next.revision = previous ? previous->revision + 1 : 1;
    const auto contents = serialize(next);
    const auto backup = backup_path(path);
    if (mirror) {
        // Первая атомарная замена фиксирует всю транзакцию. При прерывании
        // чтение предпочитает больший номер записи, в том числе из резерва.
        if (const auto written = platform::atomic_write(backup, contents); !written) {
            return written;
        }
        (void)platform::atomic_write(path, contents);
        return {};
    }
    if (previous) {
        if (const auto written = platform::atomic_write(backup, serialize(*previous)); !written) {
            return written;
        }
    }
    return platform::atomic_write(path, contents);
}

} // namespace gridelium::platform
