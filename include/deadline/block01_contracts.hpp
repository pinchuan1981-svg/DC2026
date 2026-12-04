#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace deadline {

// ---------------------------------------------------------------------------
// 1. System Constants (Single Source of Truth, Zero Magic Numbers)
// ---------------------------------------------------------------------------
namespace constants {

inline constexpr std::string_view kSchemaVersion = "1.0.0";
inline constexpr std::int32_t kSchemaMajorVersion = 1;

inline constexpr std::size_t kMaxTitleLengthBytes = 600;
inline constexpr std::size_t kSha256HexLength = 64;

inline constexpr std::int64_t kMillisecondsPerSecond = 1000;
inline constexpr std::int64_t kDeferOneHourMs = 3600 * kMillisecondsPerSecond;
inline constexpr std::int64_t kDeferOneDayMs = 86400 * kMillisecondsPerSecond;
inline constexpr std::int64_t kDeferOneWeekMs = 604800 * kMillisecondsPerSecond;

inline constexpr std::int32_t kDefaultSyncIntervalSeconds = 600;
inline constexpr std::int32_t kDefaultSyncTimeoutSeconds = 30;
inline constexpr std::int32_t kDefaultLookaheadDays = 90;

inline constexpr std::int32_t kDefaultWindowPosX = 1480;
inline constexpr std::int32_t kDefaultWindowPosY = 40;
inline constexpr std::int32_t kDefaultWindowWidth = 480;
inline constexpr std::int32_t kDefaultWindowHeight = 260;
inline constexpr std::int32_t kDefaultMaxVisibleItems = 5;
inline constexpr std::int32_t kDefaultOverdueMaxVisibleBeforeScroll = 4;
inline constexpr float kDefaultCardSpacingPx = 10.0f;
inline constexpr float kDefaultBaseFontSizePx = 24.0f;

// Relaxed to 0.00f so distant cards can render near-invisible backgrounds over desktop wallpaper.
inline constexpr float kMinAllowedOpacity = 0.00f;
inline constexpr float kMaxAllowedOpacity = 1.00f;

inline constexpr float kDefaultCalmBgAlpha = 0.08f;
inline constexpr float kDefaultCalmTextAlpha = 0.35f;
inline constexpr float kDefaultWarningBgAlpha = 0.48f;
inline constexpr float kDefaultWarningTextAlpha = 0.68f;
inline constexpr float kDefaultCriticalBgAlpha = 0.78f;
inline constexpr float kDefaultCriticalTextAlpha = 0.88f;
inline constexpr float kDefaultPanicBgAlpha = 0.95f;
inline constexpr float kDefaultPanicTextAlpha = 1.00f;
inline constexpr float kDefaultOverdueBgAlpha = 0.95f;
inline constexpr float kDefaultOverdueTextAlpha = 1.00f;

// Adaptive FPS: 1 FPS for integer-second tiers; 24-30 FPS decorative scramble only in Panic tier.
inline constexpr std::int32_t kCalmRenderFps = 1;
inline constexpr std::int32_t kDefaultSubsecondScrambleFps = 24;
inline constexpr std::int32_t kMinSubsecondScrambleFps = 1;
inline constexpr std::int32_t kMaxSubsecondScrambleFps = 60;

inline constexpr std::int64_t kDefaultScaleMonthToWeekSeconds = 2592000;
inline constexpr std::int64_t kDefaultScaleWeekToDaySeconds = 604800;
inline constexpr std::int64_t kDefaultScaleDayToHourSeconds = 86400;
inline constexpr std::int64_t kDefaultScaleSubsecondTriggerSeconds = 3600;

inline constexpr std::int64_t kDefaultLevelWarningSeconds = 604800;
inline constexpr std::int64_t kDefaultLevelCriticalSeconds = 86400;
inline constexpr std::int64_t kDefaultLevelPanicSeconds = 3600;

inline constexpr std::string_view kDefaultLocalDeadlinesFile = "data/local_deadlines.json";
inline constexpr std::string_view kDefaultDeadlinesFile = "data/deadlines.json";
inline constexpr std::string_view kDefaultPendingOpsFile = "data/pending_ops.json";
inline constexpr std::string_view kDefaultSyncLogFile = "logs/sync_worker.log";
inline constexpr std::string_view kDefaultLocaleFile = "locales/zh_TW.json";
inline constexpr std::string_view kDefaultPythonExecutable = "python";
inline constexpr std::string_view kDefaultWorkerEntry = "worker/sync_worker.py";
inline constexpr std::string_view kDefaultOAuthCredentialsPath = "secrets/credentials.json";
inline constexpr std::string_view kDefaultOAuthTokenPath = "secrets/token.json";
inline constexpr std::string_view kDefaultServiceAccountKeyPath = "secrets/service_account.json";
inline constexpr std::string_view kDefaultCalendarId = "primary";
inline constexpr std::string_view kDefaultTitleFontPath = "C:/Windows/Fonts/msjhbd.ttc";
inline constexpr std::string_view kDefaultDigitsFontPath = "C:/Windows/Fonts/consolab.ttf";

}  // namespace constants

// ---------------------------------------------------------------------------
// 2. Strongly-Typed Domain Enumerations
// ---------------------------------------------------------------------------
enum class SyncOutcome {
    Ok,
    Partial,
    Error
};

enum class SourceProvider {
    GoogleCalendar,
    GoogleTasks,
    GoogleClassroom,
    Ical,
    Manual
};

enum class Priority {
    Low,
    Normal,
    High,
    Critical
};

enum class DeadlineStatus {
    Active,
    Completed,
    Cancelled,
    Deleted
};

enum class SyncState {
    LocalOnly,
    Synced,
    Dirty,
    PendingDelete
};

enum class DeferInterval {
    OneHour,
    OneDay,
    OneWeek
};

enum class WorkerMode {
    Mock,
    PythonScript,
    BundledExe
};

enum class SyncProvider {
    Ical,
    GoogleOAuth,
    ServiceAccount
};

enum class SyncRunMode {
    Sync,
    Auth
};

enum class SyncExitCode : std::int32_t {
    Success = 0,
    ConfigInvalid = 10,
    NetworkError = 20,
    AuthRequired = 30,
    UpstreamApiError = 40,
    StorageWriteError = 50,
    ProcessLaunchFailed = 90,
    ProcessTimedOut = 91
};

enum class TimeScale {
    Months,
    Weeks,
    Days,
    HoursMinutesSeconds,
    SubsecondScramble,
    Overdue
};

enum class UrgencyLevel {
    Calm,
    Warning,
    Critical,
    Panic,
    Overdue
};

enum class DomainErrorCode {
    SchemaVersionMismatch,
    ContractFieldInvalid,
    ConfigConstraintViolated,
    StorageReadFailed,
    StorageWriteFailed,
    SyncExecutionFailed
};

// ---------------------------------------------------------------------------
// 3. Visual Palette & Stepped Dual-Channel Opacity (Normalized RGBA 0.0-1.0)
// ---------------------------------------------------------------------------
struct RgbaColor {
    float red = 1.0f;
    float green = 1.0f;
    float blue = 1.0f;
    float alpha = 1.0f;

    [[nodiscard]] constexpr bool operator==(const RgbaColor&) const = default;
};

struct TierOpacity {
    float background_alpha = 1.0f;
    float text_alpha = 1.0f;

    [[nodiscard]] constexpr bool operator==(const TierOpacity&) const = default;
};

struct SteppedOpacityConfig {
    TierOpacity calm{constants::kDefaultCalmBgAlpha, constants::kDefaultCalmTextAlpha};
    TierOpacity warning{constants::kDefaultWarningBgAlpha, constants::kDefaultWarningTextAlpha};
    TierOpacity critical{constants::kDefaultCriticalBgAlpha, constants::kDefaultCriticalTextAlpha};
    TierOpacity panic{constants::kDefaultPanicBgAlpha, constants::kDefaultPanicTextAlpha};
    TierOpacity overdue{constants::kDefaultOverdueBgAlpha, constants::kDefaultOverdueTextAlpha};

    [[nodiscard]] constexpr bool operator==(const SteppedOpacityConfig&) const = default;
};

namespace palette {

// High-luminance backgrounds paired with uniform black text maximize legibility across all tiers.
inline constexpr RgbaColor kTextBlackColor{0.00f, 0.00f, 0.00f, 1.00f};
inline constexpr RgbaColor kTransparentCanvasColor{0.00f, 0.00f, 0.00f, 0.00f};

inline constexpr RgbaColor kCalmCardBgColor{0.92f, 0.94f, 0.96f, 1.00f};
inline constexpr RgbaColor kWarningCardBgColor{1.00f, 0.85f, 0.35f, 1.00f};
inline constexpr RgbaColor kCriticalCardBgColor{1.00f, 0.50f, 0.46f, 1.00f};
inline constexpr RgbaColor kPanicCardBgColor{1.00f, 0.30f, 0.32f, 1.00f};

// Pure white card background with black text symbolizes an expired ("dead") deadline.
inline constexpr RgbaColor kOverdueCardBgColor{1.00f, 1.00f, 1.00f, 1.00f};

}  // namespace palette

// ---------------------------------------------------------------------------
// 4. Hierarchical Domain Exceptions (Fail-Fast Boundary Guards)
// ---------------------------------------------------------------------------
class DomainError : public std::runtime_error {
public:
    DomainError(DomainErrorCode error_code, const std::string& message)
        : std::runtime_error(message), error_code_(error_code) {}

    [[nodiscard]] DomainErrorCode error_code() const noexcept {
        return error_code_;
    }

private:
    DomainErrorCode error_code_;
};

class ContractViolationError final : public DomainError {
public:
    ContractViolationError(DomainErrorCode error_code, const std::string& message)
        : DomainError(error_code, message) {}
};

class ConfigValidationError final : public DomainError {
public:
    explicit ConfigValidationError(const std::string& message)
        : DomainError(DomainErrorCode::ConfigConstraintViolated, message) {}
};

class StorageIoError final : public DomainError {
public:
    StorageIoError(DomainErrorCode error_code, const std::string& message)
        : DomainError(error_code, message) {}
};

class SyncWorkerError final : public DomainError {
public:
    SyncWorkerError(SyncExitCode exit_code, const std::string& message)
        : DomainError(DomainErrorCode::SyncExecutionFailed, message),
          exit_code_(exit_code) {}

    [[nodiscard]] SyncExitCode exit_code() const noexcept {
        return exit_code_;
    }

private:
    SyncExitCode exit_code_;
};

// ---------------------------------------------------------------------------
// 5. Deadline Data Contracts (Schema V1.0 SSOT)
// ---------------------------------------------------------------------------
struct AuditStats {
    std::int32_t fetched_total = 0;
    std::int32_t active_exported = 0;
    std::int32_t skipped_invalid = 0;
    std::int64_t duration_ms = 0;

    [[nodiscard]] bool operator==(const AuditStats&) const = default;
};

struct ErrorDetail {
    std::string code;
    std::string message;

    [[nodiscard]] bool operator==(const ErrorDetail&) const = default;
};

struct DeadlineRecord {
    std::string deadline_id;
    std::string remote_id;
    std::string title;
    std::int64_t due_at_epoch_ms = 0;
    std::int64_t updated_at_epoch_ms = 0;
    bool is_all_day = false;
    SourceProvider source_provider = SourceProvider::Manual;
    std::string category;
    Priority priority = Priority::Normal;
    DeadlineStatus status = DeadlineStatus::Active;
    SyncState sync_state = SyncState::LocalOnly;
    std::string source_url;

    [[nodiscard]] bool operator==(const DeadlineRecord&) const = default;
};

struct DeadlineSnapshot {
    std::string schema_version;
    std::int64_t synced_at_epoch_ms = 0;
    SyncOutcome sync_outcome = SyncOutcome::Ok;
    std::string content_fingerprint;
    AuditStats audit_stats;
    std::optional<ErrorDetail> error_detail;
    std::vector<DeadlineRecord> items;

    [[nodiscard]] bool operator==(const DeadlineSnapshot&) const = default;
};

// ---------------------------------------------------------------------------
// 6. config.json Data Contracts (Schema V1.0 SSOT)
// ---------------------------------------------------------------------------
struct PathConfig {
    std::string local_deadlines_file;
    std::string deadlines_file;
    std::string pending_ops_file;
    std::string sync_log_file;
    std::string locale_file;

    [[nodiscard]] bool operator==(const PathConfig&) const = default;
};

struct ProviderSettings {
    std::vector<std::string> ical_secret_urls;
    std::string oauth_credentials_path;
    std::string oauth_token_path;
    std::string service_account_key_path;
    std::vector<std::string> calendar_ids;
    bool include_tasks = false;
    bool include_classroom = false;

    [[nodiscard]] bool operator==(const ProviderSettings&) const = default;
};

struct SyncConfig {
    bool enabled = false;
    bool auto_sync = false;
    WorkerMode worker_mode = WorkerMode::Mock;
    std::int32_t interval_seconds = constants::kDefaultSyncIntervalSeconds;
    std::int32_t timeout_seconds = constants::kDefaultSyncTimeoutSeconds;
    std::string python_executable;
    std::string worker_entry;
    SyncProvider provider = SyncProvider::Ical;
    std::int32_t lookahead_days = constants::kDefaultLookaheadDays;
    ProviderSettings provider_settings;

    [[nodiscard]] bool operator==(const SyncConfig&) const = default;
};

struct DisplayConfig {
    std::int32_t window_pos_x = constants::kDefaultWindowPosX;
    std::int32_t window_pos_y = constants::kDefaultWindowPosY;
    std::int32_t window_width = constants::kDefaultWindowWidth;
    std::int32_t window_height = constants::kDefaultWindowHeight;
    bool always_on_top = true;
    bool click_through = false;
    std::int32_t max_visible_items = constants::kDefaultMaxVisibleItems;
    bool show_overdue = true;
    bool overdue_expanded_default = false;
    std::int32_t overdue_max_visible_before_scroll =
        constants::kDefaultOverdueMaxVisibleBeforeScroll;
    float card_spacing_px = constants::kDefaultCardSpacingPx;
    SteppedOpacityConfig stepped_opacity;
    std::string title_font_path;
    std::string digits_font_path;
    float base_font_size_px = constants::kDefaultBaseFontSizePx;
    std::int32_t subsecond_scramble_fps = constants::kDefaultSubsecondScrambleFps;

    [[nodiscard]] bool operator==(const DisplayConfig&) const = default;
};

struct UrgencyThresholds {
    std::int64_t scale_month_to_week = constants::kDefaultScaleMonthToWeekSeconds;
    std::int64_t scale_week_to_day = constants::kDefaultScaleWeekToDaySeconds;
    std::int64_t scale_day_to_hour = constants::kDefaultScaleDayToHourSeconds;
    std::int64_t scale_subsecond_trigger = constants::kDefaultScaleSubsecondTriggerSeconds;
    std::int64_t level_warning = constants::kDefaultLevelWarningSeconds;
    std::int64_t level_critical = constants::kDefaultLevelCriticalSeconds;
    std::int64_t level_panic = constants::kDefaultLevelPanicSeconds;

    [[nodiscard]] bool operator==(const UrgencyThresholds&) const = default;
};

struct AppConfig {
    std::string schema_version;
    PathConfig paths;
    SyncConfig sync;
    DisplayConfig display;
    UrgencyThresholds urgency_thresholds_seconds;

    [[nodiscard]] bool operator==(const AppConfig&) const = default;
};

// Externalized UI text contract loaded from locales/*.json (zero hardcoded Chinese in C++).
struct LocaleStrings {
    std::string app_title;
    std::string label_remaining;
    std::string label_overdue;
    std::string label_overdue_drawer_hint;
    std::string label_empty_state;
    std::string label_last_synced;
    std::string label_hidden_deadlines_hint;

    std::string status_sync_ok;
    std::string status_sync_running;
    std::string status_sync_offline;
    std::string status_auth_required;
    std::string status_config_error;

    std::string unit_month;
    std::string unit_week;
    std::string unit_day;

    std::string action_add_deadline;
    std::string action_edit_deadline;
    std::string action_mark_completed;
    std::string action_delete_deadline;
    std::string action_open_source_url;
    std::string action_open_manager;
    std::string action_sync_now;
    std::string action_connect_google;
    std::string action_open_settings;
    std::string action_save_apply;
    std::string action_restore_defaults;
    std::string action_cancel;
    std::string action_confirm;

    std::string defer_menu_label;
    std::string defer_plus_one_hour;
    std::string defer_plus_one_day;
    std::string defer_plus_one_week;

    std::string manager_title;
    std::string manager_tab_active;
    std::string manager_tab_completed;
    std::string manager_tab_deleted;
    std::string manager_tab_all;
    std::string manager_action_restore;
    std::string manager_action_purge;
    std::string manager_search_placeholder;

    std::string tray_enable_click_through;
    std::string tray_disable_click_through;
    std::string tray_exit_app;

    std::string settings_title;
    std::string settings_tab_appearance;
    std::string settings_tab_thresholds;
    std::string settings_tab_sync;
    std::string settings_auto_sync;

    std::string form_title_label;
    std::string form_due_date_label;
    std::string form_all_day_label;
    std::string form_category_label;
    std::string form_priority_label;
    std::string form_source_url_label;
    std::string form_preset_today;
    std::string form_preset_tomorrow;
    std::string form_preset_plus_3_days;
    std::string form_preset_next_week;

    std::string priority_low;
    std::string priority_normal;
    std::string priority_high;
    std::string priority_critical;
};

// ---------------------------------------------------------------------------
// 7. Dependency Inversion Interface for Cross-Process Python Sync Worker
// ---------------------------------------------------------------------------
struct SyncInvocationResult {
    SyncExitCode exit_code = SyncExitCode::Success;
    std::string diagnostic_message;
};

class ISyncWorker {
public:
    ISyncWorker() = default;
    virtual ~ISyncWorker() = default;

    ISyncWorker(const ISyncWorker&) = delete;
    ISyncWorker& operator=(const ISyncWorker&) = delete;
    ISyncWorker(ISyncWorker&&) = delete;
    ISyncWorker& operator=(ISyncWorker&&) = delete;

    [[nodiscard]] virtual SyncInvocationResult execute(
        SyncRunMode run_mode,
        std::string_view config_path
    ) = 0;
};

// ---------------------------------------------------------------------------
// 8. Pure Factories, Validation Guards & Serialization Queries
// ---------------------------------------------------------------------------
[[nodiscard]] AppConfig make_default_app_config();
[[nodiscard]] LocaleStrings make_default_locale_strings();

void validate_path_config(const PathConfig& paths);
void validate_sync_config(const SyncConfig& sync);
void validate_stepped_opacity(const SteppedOpacityConfig& opacity);
void validate_display_config(const DisplayConfig& display);
void validate_urgency_thresholds(const UrgencyThresholds& thresholds);
void validate_app_config(const AppConfig& config);
void validate_deadline_record(const DeadlineRecord& record);

[[nodiscard]] std::optional<SyncOutcome> parse_sync_outcome(std::string_view raw) noexcept;
[[nodiscard]] std::optional<SourceProvider> parse_source_provider(std::string_view raw) noexcept;
[[nodiscard]] std::optional<Priority> parse_priority(std::string_view raw) noexcept;
[[nodiscard]] std::optional<DeadlineStatus> parse_deadline_status(std::string_view raw) noexcept;
[[nodiscard]] std::optional<SyncState> parse_sync_state(std::string_view raw) noexcept;
[[nodiscard]] std::optional<WorkerMode> parse_worker_mode(std::string_view raw) noexcept;
[[nodiscard]] std::optional<SyncProvider> parse_sync_provider(std::string_view raw) noexcept;

[[nodiscard]] std::string_view to_string(SyncOutcome value) noexcept;
[[nodiscard]] std::string_view to_string(SourceProvider value) noexcept;
[[nodiscard]] std::string_view to_string(Priority value) noexcept;
[[nodiscard]] std::string_view to_string(DeadlineStatus value) noexcept;
[[nodiscard]] std::string_view to_string(SyncState value) noexcept;
[[nodiscard]] std::string_view to_string(WorkerMode value) noexcept;
[[nodiscard]] std::string_view to_string(SyncProvider value) noexcept;
[[nodiscard]] std::string_view to_string(SyncRunMode value) noexcept;

[[nodiscard]] std::int64_t defer_interval_ms(DeferInterval interval) noexcept;
[[nodiscard]] RgbaColor card_background_color_for_urgency(UrgencyLevel level) noexcept;
[[nodiscard]] TierOpacity tier_opacity_for_urgency(
    const SteppedOpacityConfig& opacity,
    UrgencyLevel level
) noexcept;

}  // namespace deadline
