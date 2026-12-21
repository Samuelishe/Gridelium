#pragma once

#include <expected>
#include <filesystem>
#include <string_view>
#include <system_error>

namespace gridelium::platform {

std::expected<void, std::error_code> atomic_write(const std::filesystem::path& path, std::string_view data);

}  // namespace gridelium::platform
