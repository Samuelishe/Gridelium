#pragma once

#include "core/game.hpp"

#include <expected>
#include <filesystem>
#include <optional>
#include <system_error>

namespace gridelium {

enum class DisplayMode { Windowed, Fullscreen, Borderless };

struct Settings {
    bool russian = true;
    bool drag_digits = false;
    bool sound = true;
    DisplayMode display = DisplayMode::Windowed;
    int width = 1280;
    int height = 720;

    bool operator==(const Settings&) const = default;
};

std::expected<std::filesystem::path, std::error_code> data_root();

class Storage {
public:
    explicit Storage(std::filesystem::path root);

    const std::filesystem::path& root() const;
    std::expected<Settings, std::error_code> load_settings() const;
    std::expected<void, std::error_code> save_settings(const Settings& settings) const;
    std::expected<std::optional<Session>, std::error_code> load_session() const;
    std::expected<void, std::error_code> save_session(const SessionSnapshot& snapshot) const;
    std::expected<void, std::error_code> finish_session(const SessionSnapshot& snapshot) const;

private:
    std::filesystem::path root_;
};

}  // namespace gridelium
