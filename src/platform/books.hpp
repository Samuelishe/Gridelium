#pragma once

#include "core/book.hpp"

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace gridelium {

class Profiles;

namespace books {

struct SavedBook {
    std::string id;
    std::string name;
    bool damaged = false;
};

// Операции привязаны к профилю, активному при создании объекта.
class Library {
public:
    explicit Library(const Profiles& profiles);

    [[nodiscard]] std::expected<std::vector<SavedBook>, std::error_code> list() const;
    [[nodiscard]] std::expected<book::Book, std::error_code> load(std::string_view id) const;
    [[nodiscard]] std::expected<std::string, std::error_code> save(const book::Book& document) const;
    [[nodiscard]] std::expected<void, std::error_code> rename(std::string_view id, std::string_view name) const;
    [[nodiscard]] std::expected<std::string, std::error_code> duplicate(std::string_view id,
        std::string_view name = {}) const;
    [[nodiscard]] std::expected<void, std::error_code> erase(std::string_view id) const;

private:
    [[nodiscard]] std::expected<std::filesystem::path, std::error_code> directory(bool create) const;

    const Profiles& profiles_;
    std::string owner_id_;
};

} // namespace books
} // namespace gridelium
