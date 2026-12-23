#pragma once

#include "core/campaign.hpp"
#include "storage.hpp"

#include <cstdint>
#include <map>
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

enum class Binding { Undo, Redo, Erase, Notes, Check, Reveal, SaveBook, Duplicate, Up, Left, Down, Right, Center, View, Count };
inline constexpr std::size_t binding_count = static_cast<std::size_t>(Binding::Count);

// Код физической клавиши и маска модификаторов совпадают с контрактом ввода Godot 4.
inline constexpr std::uint32_t key_control = 1u << 28;
inline constexpr std::uint32_t key_code_mask = (1u << 23) - 1;
inline constexpr std::array<std::uint32_t, binding_count> default_bindings{
    key_control | 'Z', key_control | 'Y', 4194312, 'P', 'C', 'R',
    key_control | 'S', key_control | 'D', 'W', 'A', 'S', 'D', 'V', 4194337
};

struct Controls {
    std::array<std::uint32_t, binding_count> keys = default_bindings;
    bool edge_pan = true;
    bool frontal = false;
    bool reduced_effects = false;
    int camera_speed = 3;
    int glow = 2;
    int orbit_speed = 3;
    int zoom_speed = 3;
    int spatial_quality = 1;

    bool operator==(const Controls&) const = default;
};

[[nodiscard]] bool valid_binding(const Controls& controls, std::size_t index, std::uint32_t chord);

struct PlayerPreferences {
    bool russian = true;
    bool sound = true;
    bool drag_digits = false;
    Difficulty difficulty = Difficulty::Easy;
    AssistPreset preset = AssistPreset::Low;
    Assist assist{true, true, 3, 1};
    Format format = Format::Classic;
    PuzzleType type = PuzzleType::Classic;
    Controls controls{};
    bool operator==(const PlayerPreferences&) const = default;
};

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

enum class TutorialStatus { Pending, Skipped, Completed };

struct CampaignPreferences {
    campaign::Preset last_preset = campaign::Preset::Easy;
    TutorialStatus tutorial = TutorialStatus::Pending;
    bool show_all_themes = false;
    campaign::Theme free_theme = campaign::Theme::Classic;
    campaign::Theme shell_theme = campaign::Theme::Classic;
    bool operator==(const CampaignPreferences&) const = default;
};

struct CampaignState {
    CampaignPreferences preferences;
    std::vector<campaign::Record> records;
    std::map<std::string, std::string, std::less<>> active_attempts;
    std::map<std::string, std::uint64_t, std::less<>> recent_puzzles;
};

struct CampaignAttempt {
    std::string id;
    campaign::Preset preset;
    Session session;
};

std::uint64_t campaign_puzzle_signature(const Grid& givens);
std::uint64_t campaign_puzzle_signature(const Puzzle& puzzle);

struct ResultsFilter {
    std::optional<Difficulty> difficulty;
    std::optional<AssistPreset> preset;
    std::optional<Assist> assist;
    std::optional<Format> format = std::nullopt;
    std::optional<PuzzleType> type = std::nullopt;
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
    std::expected<void, std::error_code> save_attempt(std::string_view id, const SessionSnapshot& snapshot,
                                                     const Session* verified = nullptr);
    std::expected<void, std::error_code> finish_attempt(std::string_view id, const SessionSnapshot& snapshot,
                                                       std::int64_t completed_unix_ms);
    std::expected<std::vector<AttemptResult>, std::error_code> history() const;

    std::expected<CampaignState, std::error_code> campaign_state() const;
    std::expected<CampaignState, std::error_code> campaign_state(std::string_view profile_id) const;
    std::expected<void, std::error_code> save_campaign_preferences(const CampaignPreferences& preferences);
    std::expected<std::optional<CampaignAttempt>, std::error_code> campaign_attempt(std::string_view mission_id) const;
    std::expected<std::string, std::error_code> campaign_start(std::string_view mission_id, campaign::Preset preset,
        const SessionSnapshot& snapshot, campaign::ContentAccess access = campaign::ContentAccess::Progression);
    std::expected<void, std::error_code> campaign_save(std::string_view mission_id, std::string_view attempt_id,
                                                      const SessionSnapshot& snapshot, const Session* verified = nullptr);
    std::expected<campaign::Record, std::error_code> campaign_finish(std::string_view mission_id,
        std::string_view attempt_id, const SessionSnapshot& snapshot, std::int64_t completed_unix_ms);

private:
    struct State;
    explicit Profiles(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
};

}  // namespace gridelium
