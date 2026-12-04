#include "deadline/block01_contracts.hpp"

#include <cctype>
#include <cmath>
#include <string>

namespace deadline {

namespace {

constexpr std::size_t kMaxMajorVersionDigits = 9;

[[nodiscard]] bool is_major_version_compatible(std::string_view version_text) noexcept {
    const std::size_t dot_position = version_text.find('.');
    if (dot_position == std::string_view::npos ||
        dot_position == 0 ||
        dot_position > kMaxMajorVersionDigits) {
        return false;
    }

    const std::string_view major_segment = version_text.substr(0, dot_position);
    std::int32_t parsed_major = 0;
    for (const char ch : major_segment) {
        if (ch < '0' || ch > '9') {
            return false;
        }
        parsed_major = (parsed_major * 10) + (ch - '0');
    }

    return parsed_major == constants::kSchemaMajorVersion;
}

[[nodiscard]] bool is_blank_text(std::string_view text) noexcept {
    for (const char ch : text) {
        if (!std::isspace(static_cast<unsigned char>(ch))) {
            return false;
        }
    }
    return true;
}

// Reject NaN and infinity explicitly because IEEE-754 comparisons with NaN evaluate to false.
[[nodiscard]] bool is_valid_opacity_channel(float alpha) noexcept {
    return std::isfinite(alpha) &&
           alpha >= constants::kMinAllowedOpacity &&
           alpha <= constants::kMaxAllowedOpacity;
}

void validate_tier_opacity(const TierOpacity& tier, std::string_view tier_name) {
    if (!is_valid_opacity_channel(tier.background_alpha) ||
        !is_valid_opacity_channel(tier.text_alpha)) {
        throw ConfigValidationError(
            "Stepped opacity channels for tier '" + std::string(tier_name) +
            "' must be finite and within [0.00, 1.00]."
        );
    }
}

}  // namespace

AppConfig make_default_app_config() {
    AppConfig config;
    config.schema_version = std::string(constants::kSchemaVersion);

    config.paths.local_deadlines_file = std::string(constants::kDefaultLocalDeadlinesFile);
    config.paths.deadlines_file = std::string(constants::kDefaultDeadlinesFile);
    config.paths.pending_ops_file = std::string(constants::kDefaultPendingOpsFile);
    config.paths.sync_log_file = std::string(constants::kDefaultSyncLogFile);
    config.paths.locale_file = std::string(constants::kDefaultLocaleFile);

    config.sync.enabled = false;
    config.sync.auto_sync = false;
    config.sync.worker_mode = WorkerMode::Mock;
    config.sync.interval_seconds = constants::kDefaultSyncIntervalSeconds;
    config.sync.timeout_seconds = constants::kDefaultSyncTimeoutSeconds;
    config.sync.python_executable = std::string(constants::kDefaultPythonExecutable);
    config.sync.worker_entry = std::string(constants::kDefaultWorkerEntry);
    config.sync.provider = SyncProvider::Ical;
    config.sync.lookahead_days = constants::kDefaultLookaheadDays;
    config.sync.provider_settings.oauth_credentials_path =
        std::string(constants::kDefaultOAuthCredentialsPath);
    config.sync.provider_settings.oauth_token_path =
        std::string(constants::kDefaultOAuthTokenPath);
    config.sync.provider_settings.service_account_key_path =
        std::string(constants::kDefaultServiceAccountKeyPath);
    config.sync.provider_settings.calendar_ids = {
        std::string(constants::kDefaultCalendarId)
    };

    config.display.window_pos_x = constants::kDefaultWindowPosX;
    config.display.window_pos_y = constants::kDefaultWindowPosY;
    config.display.window_width = constants::kDefaultWindowWidth;
    config.display.window_height = constants::kDefaultWindowHeight;
    config.display.always_on_top = true;
    config.display.click_through = false;
    config.display.max_visible_items = constants::kDefaultMaxVisibleItems;
    config.display.show_overdue = true;
    config.display.overdue_expanded_default = false;
    config.display.overdue_max_visible_before_scroll =
        constants::kDefaultOverdueMaxVisibleBeforeScroll;
    config.display.card_spacing_px = constants::kDefaultCardSpacingPx;
    config.display.stepped_opacity = SteppedOpacityConfig{};
    config.display.title_font_path = std::string(constants::kDefaultTitleFontPath);
    config.display.digits_font_path = std::string(constants::kDefaultDigitsFontPath);
    config.display.base_font_size_px = constants::kDefaultBaseFontSizePx;
    config.display.subsecond_scramble_fps = constants::kDefaultSubsecondScrambleFps;

    config.urgency_thresholds_seconds = UrgencyThresholds{};
    return config;
}

LocaleStrings make_default_locale_strings() {
    LocaleStrings strings;
    strings.app_title = "Deadline Timer";
    strings.label_remaining = "Remaining";
    strings.label_overdue = "Overdue";
    strings.label_overdue_drawer_hint = "Click to expand";
    strings.label_empty_state = "No active deadlines";
    strings.label_last_synced = "Last synced";
    strings.label_hidden_deadlines_hint = "More distant deadlines...";

    strings.status_sync_ok = "Synced";
    strings.status_sync_running = "Syncing...";
    strings.status_sync_offline = "Offline mode";
    strings.status_auth_required = "Authorization required";
    strings.status_config_error = "Configuration error";

    strings.unit_month = "mo";
    strings.unit_week = "wk";
    strings.unit_day = "d";

    strings.action_add_deadline = "Add Deadline";
    strings.action_edit_deadline = "Edit";
    strings.action_mark_completed = "Mark Completed";
    strings.action_delete_deadline = "Delete";
    strings.action_open_source_url = "Open Source Link";
    strings.action_open_manager = "All Deadlines";
    strings.action_sync_now = "Sync Now";
    strings.action_connect_google = "Connect Google Account";
    strings.action_open_settings = "Settings";
    strings.action_save_apply = "Save & Apply";
    strings.action_restore_defaults = "Restore Defaults";
    strings.action_cancel = "Cancel";
    strings.action_confirm = "Confirm";

    strings.defer_menu_label = "Quick Defer";
    strings.defer_plus_one_hour = "+1 Hour";
    strings.defer_plus_one_day = "+1 Day";
    strings.defer_plus_one_week = "+1 Week";

    strings.manager_title = "All Deadlines Manager";
    strings.manager_tab_active = "Active";
    strings.manager_tab_completed = "Completed";
    strings.manager_tab_deleted = "Trash";
    strings.manager_tab_all = "All";
    strings.manager_action_restore = "Restore to Active";
    strings.manager_action_purge = "Purge Permanently";
    strings.manager_search_placeholder = "Search title or category...";

    strings.tray_enable_click_through = "Enable Click-Through";
    strings.tray_disable_click_through = "Disable Click-Through";
    strings.tray_exit_app = "Exit";

    strings.settings_title = "Settings";
    strings.settings_tab_appearance = "Appearance & Behavior";
    strings.settings_tab_thresholds = "Scales & Thresholds";
    strings.settings_tab_sync = "Cloud Sync";
    strings.settings_auto_sync = "Scheduled Auto Sync";

    strings.form_title_label = "Title";
    strings.form_due_date_label = "Due Date & Time";
    strings.form_all_day_label = "All-Day Event";
    strings.form_category_label = "Category";
    strings.form_priority_label = "Priority";
    strings.form_source_url_label = "Source URL";
    strings.form_preset_today = "Today";
    strings.form_preset_tomorrow = "Tomorrow";
    strings.form_preset_plus_3_days = "+3 Days";
    strings.form_preset_next_week = "Next Week";

    strings.priority_low = "Low";
    strings.priority_normal = "Normal";
    strings.priority_high = "High";
    strings.priority_critical = "Critical";
    return strings;
}

void validate_path_config(const PathConfig& paths) {
    if (is_blank_text(paths.local_deadlines_file) ||
        is_blank_text(paths.deadlines_file) ||
        is_blank_text(paths.pending_ops_file) ||
        is_blank_text(paths.locale_file)) {
        throw ConfigValidationError(
            "Required storage and locale paths in config.paths must not be empty."
        );
    }
}

void validate_sync_config(const SyncConfig& sync) {
    if (sync.interval_seconds <= 0 ||
        sync.timeout_seconds <= 0 ||
        sync.lookahead_days <= 0) {
        throw ConfigValidationError(
            "sync.interval_seconds, sync.timeout_seconds, and sync.lookahead_days must be positive."
        );
    }
}

void validate_stepped_opacity(const SteppedOpacityConfig& opacity) {
    validate_tier_opacity(opacity.calm, "calm");
    validate_tier_opacity(opacity.warning, "warning");
    validate_tier_opacity(opacity.critical, "critical");
    validate_tier_opacity(opacity.panic, "panic");
    validate_tier_opacity(opacity.overdue, "overdue");
}

void validate_display_config(const DisplayConfig& display) {
    if (display.window_width <= 0 ||
        display.window_height <= 0 ||
        display.max_visible_items <= 0 ||
        display.overdue_max_visible_before_scroll <= 0) {
        throw ConfigValidationError(
            "Display dimensions, visible item limit, and overdue scroll limit must be positive."
        );
    }

    if (!std::isfinite(display.base_font_size_px) || display.base_font_size_px <= 0.0f) {
        throw ConfigValidationError("display.base_font_size_px must be finite and positive.");
    }

    if (!std::isfinite(display.card_spacing_px) || display.card_spacing_px < 0.0f) {
        throw ConfigValidationError("display.card_spacing_px must be finite and non-negative.");
    }

    if (display.subsecond_scramble_fps < constants::kMinSubsecondScrambleFps ||
        display.subsecond_scramble_fps > constants::kMaxSubsecondScrambleFps) {
        throw ConfigValidationError("display.subsecond_scramble_fps must be within [1, 60].");
    }

    validate_stepped_opacity(display.stepped_opacity);
}

void validate_urgency_thresholds(const UrgencyThresholds& thresholds) {
    if (thresholds.scale_subsecond_trigger <= 0 ||
        thresholds.scale_day_to_hour <= thresholds.scale_subsecond_trigger ||
        thresholds.scale_week_to_day <= thresholds.scale_day_to_hour ||
        thresholds.scale_month_to_week <= thresholds.scale_week_to_day) {
        throw ConfigValidationError(
            "Display scale thresholds must be positive and strictly descending: "
            "month > week > day > subsecond_trigger > 0."
        );
    }

    if (thresholds.level_panic <= 0 ||
        thresholds.level_critical <= thresholds.level_panic ||
        thresholds.level_warning <= thresholds.level_critical) {
        throw ConfigValidationError(
            "Urgency level thresholds must be positive and strictly descending: "
            "warning > critical > panic > 0."
        );
    }
}

void validate_app_config(const AppConfig& config) {
    if (!is_major_version_compatible(config.schema_version)) {
        throw ConfigValidationError(
            "Incompatible config schema_version major number; expected 1.x.x."
        );
    }

    validate_path_config(config.paths);
    validate_sync_config(config.sync);
    validate_display_config(config.display);
    validate_urgency_thresholds(config.urgency_thresholds_seconds);
}

void validate_deadline_record(const DeadlineRecord& record) {
    if (is_blank_text(record.deadline_id)) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "DeadlineRecord.deadline_id must not be blank."
        );
    }

    if (is_blank_text(record.title) || record.title.size() > constants::kMaxTitleLengthBytes) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "DeadlineRecord.title must be non-blank and within maximum byte length."
        );
    }

    if (record.due_at_epoch_ms <= 0) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "DeadlineRecord.due_at_epoch_ms must be a positive UTC epoch millisecond timestamp."
        );
    }

    if (record.updated_at_epoch_ms < 0) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "DeadlineRecord.updated_at_epoch_ms must not be negative."
        );
    }
}

std::optional<SyncOutcome> parse_sync_outcome(std::string_view raw) noexcept {
    if (raw == "ok") return SyncOutcome::Ok;
    if (raw == "partial") return SyncOutcome::Partial;
    if (raw == "error") return SyncOutcome::Error;
    return std::nullopt;
}

std::optional<SourceProvider> parse_source_provider(std::string_view raw) noexcept {
    if (raw == "google_calendar") return SourceProvider::GoogleCalendar;
    if (raw == "google_tasks") return SourceProvider::GoogleTasks;
    if (raw == "google_classroom") return SourceProvider::GoogleClassroom;
    if (raw == "ical") return SourceProvider::Ical;
    if (raw == "manual") return SourceProvider::Manual;
    return std::nullopt;
}

std::optional<Priority> parse_priority(std::string_view raw) noexcept {
    if (raw == "low") return Priority::Low;
    if (raw == "normal") return Priority::Normal;
    if (raw == "high") return Priority::High;
    if (raw == "critical") return Priority::Critical;
    return std::nullopt;
}

std::optional<DeadlineStatus> parse_deadline_status(std::string_view raw) noexcept {
    if (raw == "active") return DeadlineStatus::Active;
    if (raw == "completed") return DeadlineStatus::Completed;
    if (raw == "cancelled") return DeadlineStatus::Cancelled;
    if (raw == "deleted") return DeadlineStatus::Deleted;
    return std::nullopt;
}

std::optional<SyncState> parse_sync_state(std::string_view raw) noexcept {
    if (raw == "local_only") return SyncState::LocalOnly;
    if (raw == "synced") return SyncState::Synced;
    if (raw == "dirty") return SyncState::Dirty;
    if (raw == "pending_delete") return SyncState::PendingDelete;
    return std::nullopt;
}

std::optional<WorkerMode> parse_worker_mode(std::string_view raw) noexcept {
    if (raw == "mock") return WorkerMode::Mock;
    if (raw == "python_script") return WorkerMode::PythonScript;
    if (raw == "bundled_exe") return WorkerMode::BundledExe;
    return std::nullopt;
}

std::optional<SyncProvider> parse_sync_provider(std::string_view raw) noexcept {
    if (raw == "ical") return SyncProvider::Ical;
    if (raw == "google_oauth") return SyncProvider::GoogleOAuth;
    if (raw == "service_account") return SyncProvider::ServiceAccount;
    return std::nullopt;
}

std::string_view to_string(SyncOutcome value) noexcept {
    switch (value) {
        case SyncOutcome::Ok: return "ok";
        case SyncOutcome::Partial: return "partial";
        case SyncOutcome::Error: return "error";
    }
    return "error";
}

std::string_view to_string(SourceProvider value) noexcept {
    switch (value) {
        case SourceProvider::GoogleCalendar: return "google_calendar";
        case SourceProvider::GoogleTasks: return "google_tasks";
        case SourceProvider::GoogleClassroom: return "google_classroom";
        case SourceProvider::Ical: return "ical";
        case SourceProvider::Manual: return "manual";
    }
    return "manual";
}

std::string_view to_string(Priority value) noexcept {
    switch (value) {
        case Priority::Low: return "low";
        case Priority::Normal: return "normal";
        case Priority::High: return "high";
        case Priority::Critical: return "critical";
    }
    return "normal";
}

std::string_view to_string(DeadlineStatus value) noexcept {
    switch (value) {
        case DeadlineStatus::Active: return "active";
        case DeadlineStatus::Completed: return "completed";
        case DeadlineStatus::Cancelled: return "cancelled";
        case DeadlineStatus::Deleted: return "deleted";
    }
    return "active";
}

std::string_view to_string(SyncState value) noexcept {
    switch (value) {
        case SyncState::LocalOnly: return "local_only";
        case SyncState::Synced: return "synced";
        case SyncState::Dirty: return "dirty";
        case SyncState::PendingDelete: return "pending_delete";
    }
    return "local_only";
}

std::string_view to_string(WorkerMode value) noexcept {
    switch (value) {
        case WorkerMode::Mock: return "mock";
        case WorkerMode::PythonScript: return "python_script";
        case WorkerMode::BundledExe: return "bundled_exe";
    }
    return "mock";
}

std::string_view to_string(SyncProvider value) noexcept {
    switch (value) {
        case SyncProvider::Ical: return "ical";
        case SyncProvider::GoogleOAuth: return "google_oauth";
        case SyncProvider::ServiceAccount: return "service_account";
    }
    return "ical";
}

std::string_view to_string(SyncRunMode value) noexcept {
    switch (value) {
        case SyncRunMode::Sync: return "sync";
        case SyncRunMode::Auth: return "auth";
    }
    return "sync";
}

std::int64_t defer_interval_ms(DeferInterval interval) noexcept {
    switch (interval) {
        case DeferInterval::OneHour: return constants::kDeferOneHourMs;
        case DeferInterval::OneDay: return constants::kDeferOneDayMs;
        case DeferInterval::OneWeek: return constants::kDeferOneWeekMs;
    }
    return constants::kDeferOneHourMs;
}

RgbaColor card_background_color_for_urgency(UrgencyLevel level) noexcept {
    switch (level) {
        case UrgencyLevel::Calm: return palette::kCalmCardBgColor;
        case UrgencyLevel::Warning: return palette::kWarningCardBgColor;
        case UrgencyLevel::Critical: return palette::kCriticalCardBgColor;
        case UrgencyLevel::Panic: return palette::kPanicCardBgColor;
        case UrgencyLevel::Overdue: return palette::kOverdueCardBgColor;
    }
    return palette::kCalmCardBgColor;
}

TierOpacity tier_opacity_for_urgency(
    const SteppedOpacityConfig& opacity,
    UrgencyLevel level
) noexcept {
    switch (level) {
        case UrgencyLevel::Calm: return opacity.calm;
        case UrgencyLevel::Warning: return opacity.warning;
        case UrgencyLevel::Critical: return opacity.critical;
        case UrgencyLevel::Panic: return opacity.panic;
        case UrgencyLevel::Overdue: return opacity.overdue;
    }
    return opacity.calm;
}

}  // namespace deadline