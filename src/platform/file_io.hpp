#pragma once

#include "storage.hpp"

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>

namespace gridelium::platform {

inline constexpr std::size_t max_session_history = 100000;

std::expected<void, std::error_code> atomic_write(const std::filesystem::path& path, std::string_view data);

struct LegacyResult {
    Difficulty difficulty;
    AssistPreset preset;
    Assist assist;
    int checks_used;
    int reveals_used;
    std::int64_t elapsed_ms;
};

struct LegacyData {
    std::optional<Settings> settings;
    std::optional<Session> session;
    std::optional<LegacyResult> result;
};

std::expected<LegacyData, std::error_code> load_legacy(const std::filesystem::path& root);
std::string encode_snapshot(const SessionSnapshot& snapshot);
std::expected<Session, std::error_code> decode_snapshot(std::string_view record, const Session* verified = nullptr);
std::expected<std::string, std::error_code> read_record(const std::filesystem::path& path);
std::expected<std::string, std::error_code> read_record(const std::filesystem::path& path, std::uintmax_t size_limit);
std::string pack_record(std::string_view kind, std::string payload, int version = 1);
std::expected<std::string_view, std::error_code> unpack_record(std::string_view kind, std::string_view record,
                                                              int* version = nullptr, int max_version = 1);

}  // namespace gridelium::platform
