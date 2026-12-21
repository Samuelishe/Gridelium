#pragma once

#include "storage.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace gridelium {

struct Profile {
    std::string id;
    std::string name;
    bool operator==(const Profile&) const = default;
};

struct GlobalPreferences {
    DisplayMode display = DisplayMode::Windowed;
    int width = 1280;
    int height = 720;
    bool operator==(const GlobalPreferences&) const = default;
};

struct PlayerPreferences {
    bool russian = true;
    bool sound = true;
    bool drag_digits = false;
    Difficulty difficulty = Difficulty::Easy;
    AssistPreset preset = AssistPreset::Low;
    Assist assist{true, true, 3, 1};
    bool operator==(const PlayerPreferences&) const = default;
};

enum class PuzzleType { Classic };

struct AttemptResult {
    std::string attempt_id;
    Difficulty difficulty;
    AssistPreset preset;
    Assist assist;
    int checks_used;
    int reveals_used;
    std::int64_t elapsed_ms;
    std::optional<std::int64_t> completed_unix_ms;
    PuzzleType type = PuzzleType::Classic;
    int size = 9;
    bool operator==(const AttemptResult&) const = default;
};

struct ActiveAttempt {
    std::string id;
    Session session;
};

struct ResultsFilter {
    std::optional<Difficulty> difficulty;
    std::optional<AssistPreset> preset;
    std::optional<Assist> assist;
};

struct ResultStatistics {
    std::size_t solved = 0;
    std::int64_t total_elapsed_ms = 0;
    std::optional<std::int64_t> average_elapsed_ms;
    std::optional<std::int64_t> best_elapsed_ms;
    std::int64_t checks_used = 0;
    std::int64_t reveals_used = 0;
};

std::vector<AttemptResult> filter_results(const std::vector<AttemptResult>& results, const ResultsFilter& filter);
ResultStatistics summarize_results(const std::vector<AttemptResult>& results);

class Profiles {
public:
    static std::expected<Profiles, std::error_code> open(std::filesystem::path root);

    ~Profiles();
    Profiles(Profiles&&) noexcept;
    Profiles& operator=(Profiles&&) noexcept;
    Profiles(const Profiles&) = delete;
    Profiles& operator=(const Profiles&) = delete;

    const std::filesystem::path& root() const;
    const std::vector<Profile>& profiles() const;
    const std::string& active_id() const;
    const GlobalPreferences& global_preferences() const;
    std::expected<void, std::error_code> save_global_preferences(const GlobalPreferences& preferences);

    std::expected<Profile, std::error_code> create(std::string_view name);
    std::expected<void, std::error_code> rename(std::string_view id, std::string_view name);
    std::expected<void, std::error_code> activate(std::string_view id);
    std::expected<void, std::error_code> erase(std::string_view id);

    std::expected<PlayerPreferences, std::error_code> player_preferences() const;
    std::expected<PlayerPreferences, std::error_code> player_preferences(std::string_view id) const;
    std::expected<void, std::error_code> save_player_preferences(const PlayerPreferences& preferences);

    std::expected<std::optional<ActiveAttempt>, std::error_code> load_attempt() const;
    std::expected<std::optional<ActiveAttempt>, std::error_code> load_attempt(std::string_view id) const;
    std::expected<std::string, std::error_code> start_attempt(const SessionSnapshot& snapshot);
    std::expected<void, std::error_code> save_attempt(std::string_view id, const SessionSnapshot& snapshot);
    std::expected<void, std::error_code> finish_attempt(std::string_view id, const SessionSnapshot& snapshot,
                                                       std::int64_t completed_unix_ms);
    std::expected<std::vector<AttemptResult>, std::error_code> history() const;

private:
    struct State;
    explicit Profiles(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
};

}  // namespace gridelium
