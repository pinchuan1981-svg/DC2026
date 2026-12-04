#include "deadline/block02_storage.hpp"

#include <atomic>
#include <cctype>
#include <fstream>
#include <limits>
#include <nlohmann/json.hpp>
#include <sstream>
#include <unordered_set>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace deadline {

namespace {

using Json = nlohmann::json;

constexpr int kJsonIndentSpaces = 2;
constexpr std::size_t kMaxMajorVersionDigits = 9;
std::atomic<std::uint64_t> g_atomic_temp_counter{0};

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

[[nodiscard]] bool is_valid_sha256_hex(std::string_view value) noexcept {
    if (value.size() != constants::kSha256HexLength) {
        return false;
    }
    for (const char ch : value) {
        if (!std::isxdigit(static_cast<unsigned char>(ch))) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] std::uint64_t current_process_id() noexcept {
#ifdef _WIN32
    return static_cast<std::uint64_t>(::GetCurrentProcessId());
#else
    return static_cast<std::uint64_t>(::getpid());
#endif
}

[[nodiscard]] std::string read_text_file(const std::filesystem::path& file_path) {
    std::ifstream input(file_path, std::ios::in | std::ios::binary);
    if (!input.is_open()) {
        throw StorageIoError(
            DomainErrorCode::StorageReadFailed,
            "Failed to open file for reading: " + file_path.string()
        );
    }

    std::ostringstream buffer;
    buffer << input.rdbuf();
    if (input.bad()) {
        throw StorageIoError(
            DomainErrorCode::StorageReadFailed,
            "I/O failure while reading file: " + file_path.string()
        );
    }
    return buffer.str();
}

[[nodiscard]] Json parse_json_file(const std::filesystem::path& file_path) {
    const std::string raw_text = read_text_file(file_path);
    try {
        return Json::parse(raw_text);
    } catch (const Json::parse_error& err) {
        throw StorageIoError(
            DomainErrorCode::StorageReadFailed,
            "Invalid JSON syntax in '" + file_path.string() + "': " + err.what()
        );
    }
}

void remove_file_ignoring_errors(const std::filesystem::path& target_path) noexcept {
    std::error_code ec;
    std::filesystem::remove(target_path, ec);
}

[[nodiscard]] std::filesystem::path make_atomic_temp_path(
    const std::filesystem::path& target_path
) {
    const std::uint64_t sequence = g_atomic_temp_counter.fetch_add(1, std::memory_order_relaxed);
    const std::string suffix =
        "." + std::to_string(current_process_id()) + "." + std::to_string(sequence) + ".tmp";
    std::filesystem::path temp_path = target_path;
    temp_path += utf8_to_path(suffix);
    return temp_path;
}

// Keep temp file in the target directory so rename/MoveFileEx stays on the same filesystem volume.
void write_text_file_atomic(
    const std::filesystem::path& target_path,
    std::string_view utf8_payload
) {
    const std::filesystem::path parent_dir = target_path.parent_path();
    if (!parent_dir.empty()) {
        std::error_code dir_ec;
        std::filesystem::create_directories(parent_dir, dir_ec);
        if (dir_ec) {
            throw StorageIoError(
                DomainErrorCode::StorageWriteFailed,
                "Failed to create parent directory for '" + target_path.string() +
                    "': " + dir_ec.message()
            );
        }
    }

    const std::filesystem::path temp_path = make_atomic_temp_path(target_path);
    {
        std::ofstream output(temp_path, std::ios::out | std::ios::binary | std::ios::trunc);
        if (!output.is_open()) {
            throw StorageIoError(
                DomainErrorCode::StorageWriteFailed,
                "Failed to open temporary file for atomic write: " + temp_path.string()
            );
        }

        output.write(utf8_payload.data(), static_cast<std::streamsize>(utf8_payload.size()));
        output.flush();
        if (!output.good()) {
            output.close();
            remove_file_ignoring_errors(temp_path);
            throw StorageIoError(
                DomainErrorCode::StorageWriteFailed,
                "Failed to flush payload to temporary file: " + temp_path.string()
            );
        }
    }

#ifdef _WIN32
    const DWORD flags = MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH;
    if (::MoveFileExW(temp_path.c_str(), target_path.c_str(), flags) == 0) {
        const DWORD last_error = ::GetLastError();
        remove_file_ignoring_errors(temp_path);
        throw StorageIoError(
            DomainErrorCode::StorageWriteFailed,
            "Atomic MoveFileExW failed for '" + target_path.string() +
                "' with Win32 error code " + std::to_string(last_error) + "."
        );
    }
#else
    std::error_code rename_ec;
    std::filesystem::rename(temp_path, target_path, rename_ec);
    if (rename_ec) {
        remove_file_ignoring_errors(temp_path);
        throw StorageIoError(
            DomainErrorCode::StorageWriteFailed,
            "Atomic rename failed for '" + target_path.string() + "': " + rename_ec.message()
        );
    }
#endif
}

// ---------------------------------------------------------------------------
// Strict Typed JSON Field Accessors (Fail-Fast Boundary Guards)
// ---------------------------------------------------------------------------
[[nodiscard]] const Json& require_field(
    const Json& parent,
    const char* field_name,
    std::string_view context
) {
    if (!parent.is_object() || !parent.contains(field_name)) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "Missing required field '" + std::string(field_name) + "' in " + std::string(context) + "."
        );
    }
    return parent.at(field_name);
}

[[nodiscard]] const Json& require_object_field(
    const Json& parent,
    const char* field_name,
    std::string_view context
) {
    const Json& value = require_field(parent, field_name, context);
    if (!value.is_object()) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "Field '" + std::string(field_name) + "' in " + std::string(context) + " must be a JSON object."
        );
    }
    return value;
}

[[nodiscard]] const Json& require_array_field(
    const Json& parent,
    const char* field_name,
    std::string_view context
) {
    const Json& value = require_field(parent, field_name, context);
    if (!value.is_array()) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "Field '" + std::string(field_name) + "' in " + std::string(context) + " must be a JSON array."
        );
    }
    return value;
}

[[nodiscard]] std::string require_string_field(
    const Json& parent,
    const char* field_name,
    std::string_view context
) {
    const Json& value = require_field(parent, field_name, context);
    if (!value.is_string()) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "Field '" + std::string(field_name) + "' in " + std::string(context) + " must be a string."
        );
    }
    return value.get<std::string>();
}

[[nodiscard]] bool require_bool_field(
    const Json& parent,
    const char* field_name,
    std::string_view context
) {
    const Json& value = require_field(parent, field_name, context);
    if (!value.is_boolean()) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "Field '" + std::string(field_name) + "' in " + std::string(context) + " must be a boolean."
        );
    }
    return value.get<bool>();
}

[[nodiscard]] std::int64_t require_int64_field(
    const Json& parent,
    const char* field_name,
    std::string_view context
) {
    const Json& value = require_field(parent, field_name, context);
    if (!value.is_number_integer()) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "Field '" + std::string(field_name) + "' in " + std::string(context) + " must be an integer."
        );
    }
    return value.get<std::int64_t>();
}

[[nodiscard]] std::int32_t require_int32_field(
    const Json& parent,
    const char* field_name,
    std::string_view context
) {
    const std::int64_t raw = require_int64_field(parent, field_name, context);
    if (raw < std::numeric_limits<std::int32_t>::min() ||
        raw > std::numeric_limits<std::int32_t>::max()) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "Field '" + std::string(field_name) + "' in " + std::string(context) + " exceeds int32 range."
        );
    }
    return static_cast<std::int32_t>(raw);
}

[[nodiscard]] float require_float_field(
    const Json& parent,
    const char* field_name,
    std::string_view context
) {
    const Json& value = require_field(parent, field_name, context);
    if (!value.is_number()) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "Field '" + std::string(field_name) + "' in " + std::string(context) + " must be numeric."
        );
    }
    return value.get<float>();
}

[[nodiscard]] std::vector<std::string> require_string_array_field(
    const Json& parent,
    const char* field_name,
    std::string_view context
) {
    const Json& array_json = require_array_field(parent, field_name, context);
    std::vector<std::string> result;
    result.reserve(array_json.size());
    for (const Json& element : array_json) {
        if (!element.is_string()) {
            throw ContractViolationError(
                DomainErrorCode::ContractFieldInvalid,
                "All elements of '" + std::string(field_name) + "' in " +
                    std::string(context) + " must be strings."
            );
        }
        result.push_back(element.get<std::string>());
    }
    return result;
}

// ---------------------------------------------------------------------------
// AppConfig JSON Deserialization & Serialization
// ---------------------------------------------------------------------------
[[nodiscard]] PathConfig parse_path_config(const Json& paths_json) {
    constexpr std::string_view kContext = "config.paths";
    PathConfig paths;
    paths.local_deadlines_file = require_string_field(paths_json, "local_deadlines_file", kContext);
    paths.deadlines_file = require_string_field(paths_json, "deadlines_file", kContext);
    paths.pending_ops_file = require_string_field(paths_json, "pending_ops_file", kContext);
    paths.sync_log_file = require_string_field(paths_json, "sync_log_file", kContext);
    paths.locale_file = require_string_field(paths_json, "locale_file", kContext);
    return paths;
}

[[nodiscard]] ProviderSettings parse_provider_settings(const Json& settings_json) {
    constexpr std::string_view kContext = "config.sync.provider_settings";
    ProviderSettings settings;
    settings.ical_secret_urls = require_string_array_field(settings_json, "ical_secret_urls", kContext);
    settings.oauth_credentials_path =
        require_string_field(settings_json, "oauth_credentials_path", kContext);
    settings.oauth_token_path = require_string_field(settings_json, "oauth_token_path", kContext);
    settings.service_account_key_path =
        require_string_field(settings_json, "service_account_key_path", kContext);
    settings.calendar_ids = require_string_array_field(settings_json, "calendar_ids", kContext);
    settings.include_tasks = require_bool_field(settings_json, "include_tasks", kContext);
    settings.include_classroom = require_bool_field(settings_json, "include_classroom", kContext);
    return settings;
}

[[nodiscard]] SyncConfig parse_sync_config(const Json& sync_json) {
    constexpr std::string_view kContext = "config.sync";
    SyncConfig sync;
    sync.enabled = require_bool_field(sync_json, "enabled", kContext);
    sync.auto_sync = require_bool_field(sync_json, "auto_sync", kContext);

    const std::string raw_mode = require_string_field(sync_json, "worker_mode", kContext);
    const auto parsed_mode = parse_worker_mode(raw_mode);
    if (!parsed_mode.has_value()) {
        throw ConfigValidationError("Unknown config.sync.worker_mode value: '" + raw_mode + "'.");
    }
    sync.worker_mode = *parsed_mode;

    sync.interval_seconds = require_int32_field(sync_json, "interval_seconds", kContext);
    sync.timeout_seconds = require_int32_field(sync_json, "timeout_seconds", kContext);
    sync.python_executable = require_string_field(sync_json, "python_executable", kContext);
    sync.worker_entry = require_string_field(sync_json, "worker_entry", kContext);

    const std::string raw_provider = require_string_field(sync_json, "provider", kContext);
    const auto parsed_provider = parse_sync_provider(raw_provider);
    if (!parsed_provider.has_value()) {
        throw ConfigValidationError("Unknown config.sync.provider value: '" + raw_provider + "'.");
    }
    sync.provider = *parsed_provider;

    sync.lookahead_days = require_int32_field(sync_json, "lookahead_days", kContext);
    sync.provider_settings =
        parse_provider_settings(require_object_field(sync_json, "provider_settings", kContext));
    return sync;
}

[[nodiscard]] TierOpacity parse_tier_opacity(const Json& tier_json, std::string_view tier_name) {
    const std::string context = "config.display.stepped_opacity." + std::string(tier_name);
    TierOpacity tier;
    tier.background_alpha = require_float_field(tier_json, "background_alpha", context);
    tier.text_alpha = require_float_field(tier_json, "text_alpha", context);
    return tier;
}

[[nodiscard]] SteppedOpacityConfig parse_stepped_opacity(const Json& opacity_json) {
    constexpr std::string_view kContext = "config.display.stepped_opacity";
    SteppedOpacityConfig opacity;
    opacity.calm = parse_tier_opacity(require_object_field(opacity_json, "calm", kContext), "calm");
    opacity.warning =
        parse_tier_opacity(require_object_field(opacity_json, "warning", kContext), "warning");
    opacity.critical =
        parse_tier_opacity(require_object_field(opacity_json, "critical", kContext), "critical");
    opacity.panic = parse_tier_opacity(require_object_field(opacity_json, "panic", kContext), "panic");
    opacity.overdue =
        parse_tier_opacity(require_object_field(opacity_json, "overdue", kContext), "overdue");
    return opacity;
}

[[nodiscard]] DisplayConfig parse_display_config(const Json& display_json) {
    constexpr std::string_view kContext = "config.display";
    DisplayConfig display;
    display.window_pos_x = require_int32_field(display_json, "window_pos_x", kContext);
    display.window_pos_y = require_int32_field(display_json, "window_pos_y", kContext);
    display.window_width = require_int32_field(display_json, "window_width", kContext);
    display.window_height = require_int32_field(display_json, "window_height", kContext);
    display.always_on_top = require_bool_field(display_json, "always_on_top", kContext);
    display.click_through = require_bool_field(display_json, "click_through", kContext);
    display.max_visible_items = require_int32_field(display_json, "max_visible_items", kContext);
    display.show_overdue = require_bool_field(display_json, "show_overdue", kContext);
    display.overdue_expanded_default =
        require_bool_field(display_json, "overdue_expanded_default", kContext);
    display.overdue_max_visible_before_scroll =
        require_int32_field(display_json, "overdue_max_visible_before_scroll", kContext);
    display.card_spacing_px = require_float_field(display_json, "card_spacing_px", kContext);
    display.stepped_opacity =
        parse_stepped_opacity(require_object_field(display_json, "stepped_opacity", kContext));
    display.title_font_path = require_string_field(display_json, "title_font_path", kContext);
    display.digits_font_path = require_string_field(display_json, "digits_font_path", kContext);
    display.base_font_size_px = require_float_field(display_json, "base_font_size_px", kContext);
    display.subsecond_scramble_fps =
        require_int32_field(display_json, "subsecond_scramble_fps", kContext);
    return display;
}

[[nodiscard]] UrgencyThresholds parse_urgency_thresholds(const Json& thresholds_json) {
    constexpr std::string_view kContext = "config.urgency_thresholds_seconds";
    UrgencyThresholds thresholds;
    thresholds.scale_month_to_week =
        require_int64_field(thresholds_json, "scale_month_to_week", kContext);
    thresholds.scale_week_to_day =
        require_int64_field(thresholds_json, "scale_week_to_day", kContext);
    thresholds.scale_day_to_hour =
        require_int64_field(thresholds_json, "scale_day_to_hour", kContext);
    thresholds.scale_subsecond_trigger =
        require_int64_field(thresholds_json, "scale_subsecond_trigger", kContext);
    thresholds.level_warning = require_int64_field(thresholds_json, "level_warning", kContext);
    thresholds.level_critical = require_int64_field(thresholds_json, "level_critical", kContext);
    thresholds.level_panic = require_int64_field(thresholds_json, "level_panic", kContext);
    return thresholds;
}

[[nodiscard]] Json serialize_tier_opacity(const TierOpacity& tier) {
    return Json{
        {"background_alpha", tier.background_alpha},
        {"text_alpha", tier.text_alpha}
    };
}

[[nodiscard]] Json serialize_app_config(const AppConfig& config) {
    return Json{
        {"schema_version", config.schema_version},
        {"paths", Json{
            {"local_deadlines_file", config.paths.local_deadlines_file},
            {"deadlines_file", config.paths.deadlines_file},
            {"pending_ops_file", config.paths.pending_ops_file},
            {"sync_log_file", config.paths.sync_log_file},
            {"locale_file", config.paths.locale_file}
        }},
        {"sync", Json{
            {"enabled", config.sync.enabled},
            {"auto_sync", config.sync.auto_sync},
            {"worker_mode", std::string(to_string(config.sync.worker_mode))},
            {"interval_seconds", config.sync.interval_seconds},
            {"timeout_seconds", config.sync.timeout_seconds},
            {"python_executable", config.sync.python_executable},
            {"worker_entry", config.sync.worker_entry},
            {"provider", std::string(to_string(config.sync.provider))},
            {"lookahead_days", config.sync.lookahead_days},
            {"provider_settings", Json{
                {"ical_secret_urls", config.sync.provider_settings.ical_secret_urls},
                {"oauth_credentials_path", config.sync.provider_settings.oauth_credentials_path},
                {"oauth_token_path", config.sync.provider_settings.oauth_token_path},
                {"service_account_key_path", config.sync.provider_settings.service_account_key_path},
                {"calendar_ids", config.sync.provider_settings.calendar_ids},
                {"include_tasks", config.sync.provider_settings.include_tasks},
                {"include_classroom", config.sync.provider_settings.include_classroom}
            }}
        }},
        {"display", Json{
            {"window_pos_x", config.display.window_pos_x},
            {"window_pos_y", config.display.window_pos_y},
            {"window_width", config.display.window_width},
            {"window_height", config.display.window_height},
            {"always_on_top", config.display.always_on_top},
            {"click_through", config.display.click_through},
            {"max_visible_items", config.display.max_visible_items},
            {"show_overdue", config.display.show_overdue},
            {"overdue_expanded_default", config.display.overdue_expanded_default},
            {"overdue_max_visible_before_scroll", config.display.overdue_max_visible_before_scroll},
            {"card_spacing_px", config.display.card_spacing_px},
            {"stepped_opacity", Json{
                {"calm", serialize_tier_opacity(config.display.stepped_opacity.calm)},
                {"warning", serialize_tier_opacity(config.display.stepped_opacity.warning)},
                {"critical", serialize_tier_opacity(config.display.stepped_opacity.critical)},
                {"panic", serialize_tier_opacity(config.display.stepped_opacity.panic)},
                {"overdue", serialize_tier_opacity(config.display.stepped_opacity.overdue)}
            }},
            {"title_font_path", config.display.title_font_path},
            {"digits_font_path", config.display.digits_font_path},
            {"base_font_size_px", config.display.base_font_size_px},
            {"subsecond_scramble_fps", config.display.subsecond_scramble_fps}
        }},
        {"urgency_thresholds_seconds", Json{
            {"scale_month_to_week", config.urgency_thresholds_seconds.scale_month_to_week},
            {"scale_week_to_day", config.urgency_thresholds_seconds.scale_week_to_day},
            {"scale_day_to_hour", config.urgency_thresholds_seconds.scale_day_to_hour},
            {"scale_subsecond_trigger", config.urgency_thresholds_seconds.scale_subsecond_trigger},
            {"level_warning", config.urgency_thresholds_seconds.level_warning},
            {"level_critical", config.urgency_thresholds_seconds.level_critical},
            {"level_panic", config.urgency_thresholds_seconds.level_panic}
        }}
    };
}

// ---------------------------------------------------------------------------
// DeadlineRecord & Snapshot JSON Deserialization & Serialization
// ---------------------------------------------------------------------------
[[nodiscard]] DeadlineRecord parse_core_deadline_fields(
    const Json& item_json,
    std::string_view context
) {
    if (!item_json.is_object()) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "Each item in " + std::string(context) + " must be a JSON object."
        );
    }

    DeadlineRecord record;
    record.deadline_id = require_string_field(item_json, "deadline_id", context);
    record.title = require_string_field(item_json, "title", context);
    record.due_at_epoch_ms = require_int64_field(item_json, "due_at_epoch_ms", context);
    record.is_all_day = require_bool_field(item_json, "is_all_day", context);

    const std::string raw_provider = require_string_field(item_json, "source_provider", context);
    const auto parsed_provider = parse_source_provider(raw_provider);
    if (!parsed_provider.has_value()) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "Invalid source_provider '" + raw_provider + "' in " + std::string(context) + "."
        );
    }
    record.source_provider = *parsed_provider;

    record.category = require_string_field(item_json, "category", context);

    const std::string raw_priority = require_string_field(item_json, "priority", context);
    const auto parsed_priority = parse_priority(raw_priority);
    if (!parsed_priority.has_value()) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "Invalid priority '" + raw_priority + "' in " + std::string(context) + "."
        );
    }
    record.priority = *parsed_priority;

    const std::string raw_status = require_string_field(item_json, "status", context);
    const auto parsed_status = parse_deadline_status(raw_status);
    if (!parsed_status.has_value()) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "Invalid status '" + raw_status + "' in " + std::string(context) + "."
        );
    }
    record.status = *parsed_status;

    record.source_url = require_string_field(item_json, "source_url", context);
    return record;
}

[[nodiscard]] DeadlineRecord parse_local_deadline_record(const Json& item_json) {
    constexpr std::string_view kContext = "local_deadlines.items[]";
    DeadlineRecord record = parse_core_deadline_fields(item_json, kContext);
    record.remote_id = require_string_field(item_json, "remote_id", kContext);
    record.updated_at_epoch_ms = require_int64_field(item_json, "updated_at_epoch_ms", kContext);

    const std::string raw_sync_state = require_string_field(item_json, "sync_state", kContext);
    const auto parsed_sync_state = parse_sync_state(raw_sync_state);
    if (!parsed_sync_state.has_value()) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "Invalid sync_state '" + raw_sync_state + "' in local_deadlines.items[]."
        );
    }
    record.sync_state = *parsed_sync_state;

    validate_deadline_record(record);
    return record;
}

// Cloud snapshots from single-direction Python workers may omit local-tracking fields;
// apply explicit defaults only when absent while still rejecting invalid present values.
[[nodiscard]] DeadlineRecord parse_cloud_deadline_record(
    const Json& item_json,
    std::int64_t snapshot_synced_at_ms
) {
    constexpr std::string_view kContext = "deadlines_snapshot.items[]";
    DeadlineRecord record = parse_core_deadline_fields(item_json, kContext);

    record.remote_id = item_json.contains("remote_id")
                           ? require_string_field(item_json, "remote_id", kContext)
                           : record.deadline_id;

    record.updated_at_epoch_ms =
        item_json.contains("updated_at_epoch_ms")
            ? require_int64_field(item_json, "updated_at_epoch_ms", kContext)
            : snapshot_synced_at_ms;

    if (item_json.contains("sync_state")) {
        const std::string raw_sync_state = require_string_field(item_json, "sync_state", kContext);
        const auto parsed_sync_state = parse_sync_state(raw_sync_state);
        if (!parsed_sync_state.has_value()) {
            throw ContractViolationError(
                DomainErrorCode::ContractFieldInvalid,
                "Invalid sync_state '" + raw_sync_state + "' in deadlines_snapshot.items[]."
            );
        }
        record.sync_state = *parsed_sync_state;
    } else {
        record.sync_state = SyncState::Synced;
    }

    validate_deadline_record(record);
    return record;
}

[[nodiscard]] Json serialize_deadline_record(const DeadlineRecord& record) {
    return Json{
        {"deadline_id", record.deadline_id},
        {"remote_id", record.remote_id},
        {"title", record.title},
        {"due_at_epoch_ms", record.due_at_epoch_ms},
        {"updated_at_epoch_ms", record.updated_at_epoch_ms},
        {"is_all_day", record.is_all_day},
        {"source_provider", std::string(to_string(record.source_provider))},
        {"category", record.category},
        {"priority", std::string(to_string(record.priority))},
        {"status", std::string(to_string(record.status))},
        {"sync_state", std::string(to_string(record.sync_state))},
        {"source_url", record.source_url}
    };
}

[[nodiscard]] AuditStats parse_audit_stats(const Json& stats_json) {
    constexpr std::string_view kContext = "deadlines_snapshot.audit_stats";
    AuditStats stats;
    stats.fetched_total = require_int32_field(stats_json, "fetched_total", kContext);
    stats.active_exported = require_int32_field(stats_json, "active_exported", kContext);
    stats.skipped_invalid = require_int32_field(stats_json, "skipped_invalid", kContext);
    stats.duration_ms = require_int64_field(stats_json, "duration_ms", kContext);

    if (stats.fetched_total < 0 ||
        stats.active_exported < 0 ||
        stats.skipped_invalid < 0 ||
        stats.duration_ms < 0) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "AuditStats counters and duration_ms must be non-negative."
        );
    }
    return stats;
}

[[nodiscard]] std::optional<ErrorDetail> parse_error_detail(const Json& snapshot_json) {
    constexpr std::string_view kContext = "deadlines_snapshot";
    const Json& field = require_field(snapshot_json, "error_detail", kContext);
    if (field.is_null()) {
        return std::nullopt;
    }
    if (!field.is_object()) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "Field 'error_detail' in deadlines_snapshot must be null or a JSON object."
        );
    }

    ErrorDetail detail;
    detail.code = require_string_field(field, "code", "deadlines_snapshot.error_detail");
    detail.message = require_string_field(field, "message", "deadlines_snapshot.error_detail");
    return detail;
}

}  // namespace

std::filesystem::path utf8_to_path(std::string_view utf8_path) {
    std::u8string u8_text;
    u8_text.reserve(utf8_path.size());
    for (const char ch : utf8_path) {
        u8_text.push_back(static_cast<char8_t>(static_cast<unsigned char>(ch)));
    }
    return std::filesystem::path(u8_text);
}

bool file_exists(const std::filesystem::path& file_path) noexcept {
    std::error_code ec;
    return std::filesystem::exists(file_path, ec) && !ec;
}

AppConfig load_app_config(const std::filesystem::path& config_path) {
    const Json root = parse_json_file(config_path);
    if (!root.is_object()) {
        throw ConfigValidationError("Root element of config.json must be a JSON object.");
    }

    constexpr std::string_view kContext = "config";
    AppConfig config;
    try {
        config.schema_version = require_string_field(root, "schema_version", kContext);
        config.paths = parse_path_config(require_object_field(root, "paths", kContext));
        config.sync = parse_sync_config(require_object_field(root, "sync", kContext));
        config.display = parse_display_config(require_object_field(root, "display", kContext));
        config.urgency_thresholds_seconds = parse_urgency_thresholds(
            require_object_field(root, "urgency_thresholds_seconds", kContext)
        );
    } catch (const ContractViolationError& err) {
        throw ConfigValidationError(err.what());
    }

    validate_app_config(config);
    return config;
}

void save_app_config(const std::filesystem::path& config_path, const AppConfig& config) {
    validate_app_config(config);
    const std::string serialized = serialize_app_config(config).dump(kJsonIndentSpaces) + "\n";
    write_text_file_atomic(config_path, serialized);
}

LocaleStrings load_locale_strings(const std::filesystem::path& locale_path) {
    const Json root = parse_json_file(locale_path);
    if (!root.is_object()) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "Root element of locale file must be a JSON object."
        );
    }

    constexpr std::string_view kContext = "locale";
    LocaleStrings strings;
    strings.app_title = require_string_field(root, "app_title", kContext);
    strings.label_remaining = require_string_field(root, "label_remaining", kContext);
    strings.label_overdue = require_string_field(root, "label_overdue", kContext);
    strings.label_overdue_drawer_hint =
        require_string_field(root, "label_overdue_drawer_hint", kContext);
    strings.label_empty_state = require_string_field(root, "label_empty_state", kContext);
    strings.label_last_synced = require_string_field(root, "label_last_synced", kContext);
    strings.label_hidden_deadlines_hint =
        require_string_field(root, "label_hidden_deadlines_hint", kContext);

    strings.status_sync_ok = require_string_field(root, "status_sync_ok", kContext);
    strings.status_sync_running = require_string_field(root, "status_sync_running", kContext);
    strings.status_sync_offline = require_string_field(root, "status_sync_offline", kContext);
    strings.status_auth_required = require_string_field(root, "status_auth_required", kContext);
    strings.status_config_error = require_string_field(root, "status_config_error", kContext);

    strings.unit_month = require_string_field(root, "unit_month", kContext);
    strings.unit_week = require_string_field(root, "unit_week", kContext);
    strings.unit_day = require_string_field(root, "unit_day", kContext);

    strings.action_add_deadline = require_string_field(root, "action_add_deadline", kContext);
    strings.action_edit_deadline = require_string_field(root, "action_edit_deadline", kContext);
    strings.action_mark_completed = require_string_field(root, "action_mark_completed", kContext);
    strings.action_delete_deadline = require_string_field(root, "action_delete_deadline", kContext);
    strings.action_open_source_url = require_string_field(root, "action_open_source_url", kContext);
    strings.action_open_manager = require_string_field(root, "action_open_manager", kContext);
    strings.action_sync_now = require_string_field(root, "action_sync_now", kContext);
    strings.action_connect_google = require_string_field(root, "action_connect_google", kContext);
    strings.action_open_settings = require_string_field(root, "action_open_settings", kContext);
    strings.action_save_apply = require_string_field(root, "action_save_apply", kContext);
    strings.action_restore_defaults = require_string_field(root, "action_restore_defaults", kContext);
    strings.action_cancel = require_string_field(root, "action_cancel", kContext);
    strings.action_confirm = require_string_field(root, "action_confirm", kContext);

    strings.defer_menu_label = require_string_field(root, "defer_menu_label", kContext);
    strings.defer_plus_one_hour = require_string_field(root, "defer_plus_one_hour", kContext);
    strings.defer_plus_one_day = require_string_field(root, "defer_plus_one_day", kContext);
    strings.defer_plus_one_week = require_string_field(root, "defer_plus_one_week", kContext);

    strings.manager_title = require_string_field(root, "manager_title", kContext);
    strings.manager_tab_active = require_string_field(root, "manager_tab_active", kContext);
    strings.manager_tab_completed = require_string_field(root, "manager_tab_completed", kContext);
    strings.manager_tab_deleted = require_string_field(root, "manager_tab_deleted", kContext);
    strings.manager_tab_all = require_string_field(root, "manager_tab_all", kContext);
    strings.manager_action_restore = require_string_field(root, "manager_action_restore", kContext);
    strings.manager_action_purge = require_string_field(root, "manager_action_purge", kContext);
    strings.manager_search_placeholder =
        require_string_field(root, "manager_search_placeholder", kContext);

    strings.tray_enable_click_through =
        require_string_field(root, "tray_enable_click_through", kContext);
    strings.tray_disable_click_through =
        require_string_field(root, "tray_disable_click_through", kContext);
    strings.tray_exit_app = require_string_field(root, "tray_exit_app", kContext);

    strings.settings_title = require_string_field(root, "settings_title", kContext);
    strings.settings_tab_appearance = require_string_field(root, "settings_tab_appearance", kContext);
    strings.settings_tab_thresholds = require_string_field(root, "settings_tab_thresholds", kContext);
    strings.settings_tab_sync = require_string_field(root, "settings_tab_sync", kContext);
    strings.settings_auto_sync = require_string_field(root, "settings_auto_sync", kContext);

    strings.form_title_label = require_string_field(root, "form_title_label", kContext);
    strings.form_due_date_label = require_string_field(root, "form_due_date_label", kContext);
    strings.form_all_day_label = require_string_field(root, "form_all_day_label", kContext);
    strings.form_category_label = require_string_field(root, "form_category_label", kContext);
    strings.form_priority_label = require_string_field(root, "form_priority_label", kContext);
    strings.form_source_url_label = require_string_field(root, "form_source_url_label", kContext);
    strings.form_preset_today = require_string_field(root, "form_preset_today", kContext);
    strings.form_preset_tomorrow = require_string_field(root, "form_preset_tomorrow", kContext);
    strings.form_preset_plus_3_days = require_string_field(root, "form_preset_plus_3_days", kContext);
    strings.form_preset_next_week = require_string_field(root, "form_preset_next_week", kContext);

    strings.priority_low = require_string_field(root, "priority_low", kContext);
    strings.priority_normal = require_string_field(root, "priority_normal", kContext);
    strings.priority_high = require_string_field(root, "priority_high", kContext);
    strings.priority_critical = require_string_field(root, "priority_critical", kContext);
    return strings;
}

LocalDeadlinesFile load_local_deadlines(const std::filesystem::path& local_path) {
    const Json root = parse_json_file(local_path);
    if (!root.is_object()) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "Root element of local_deadlines.json must be a JSON object."
        );
    }

    constexpr std::string_view kContext = "local_deadlines";
    LocalDeadlinesFile store;
    store.schema_version = require_string_field(root, "schema_version", kContext);
    if (!is_major_version_compatible(store.schema_version)) {
        throw ContractViolationError(
            DomainErrorCode::SchemaVersionMismatch,
            "Incompatible local_deadlines.json schema_version; expected 1.x.x."
        );
    }

    store.updated_at_epoch_ms = require_int64_field(root, "updated_at_epoch_ms", kContext);
    if (store.updated_at_epoch_ms < 0) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "local_deadlines.updated_at_epoch_ms must not be negative."
        );
    }

    const Json& items_json = require_array_field(root, "items", kContext);
    store.items.reserve(items_json.size());
    std::unordered_set<std::string> seen_ids;
    seen_ids.reserve(items_json.size());

    for (const Json& item_json : items_json) {
        DeadlineRecord record = parse_local_deadline_record(item_json);
        if (!seen_ids.insert(record.deadline_id).second) {
            throw ContractViolationError(
                DomainErrorCode::ContractFieldInvalid,
                "Duplicate deadline_id in local_deadlines.json: '" + record.deadline_id + "'."
            );
        }
        store.items.push_back(std::move(record));
    }

    return store;
}

void save_local_deadlines(
    const std::filesystem::path& local_path,
    const LocalDeadlinesFile& store
) {
    if (!is_major_version_compatible(store.schema_version)) {
        throw ContractViolationError(
            DomainErrorCode::SchemaVersionMismatch,
            "Cannot write local_deadlines.json with incompatible schema_version."
        );
    }

    if (store.updated_at_epoch_ms < 0) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "Cannot write local_deadlines.json with negative updated_at_epoch_ms."
        );
    }

    Json items_array = Json::array();
    std::unordered_set<std::string> seen_ids;
    seen_ids.reserve(store.items.size());

    for (const DeadlineRecord& record : store.items) {
        validate_deadline_record(record);
        if (!seen_ids.insert(record.deadline_id).second) {
            throw ContractViolationError(
                DomainErrorCode::ContractFieldInvalid,
                "Cannot write duplicate deadline_id to local_deadlines.json: '" +
                    record.deadline_id + "'."
            );
        }
        items_array.push_back(serialize_deadline_record(record));
    }

    const Json root{
        {"schema_version", store.schema_version},
        {"updated_at_epoch_ms", store.updated_at_epoch_ms},
        {"items", std::move(items_array)}
    };
    const std::string serialized = root.dump(kJsonIndentSpaces) + "\n";
    write_text_file_atomic(local_path, serialized);
}

DeadlineSnapshot load_cloud_snapshot(const std::filesystem::path& snapshot_path) {
    const Json root = parse_json_file(snapshot_path);
    if (!root.is_object()) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "Root element of deadlines.json must be a JSON object."
        );
    }

    constexpr std::string_view kContext = "deadlines_snapshot";
    DeadlineSnapshot snapshot;
    snapshot.schema_version = require_string_field(root, "schema_version", kContext);
    if (!is_major_version_compatible(snapshot.schema_version)) {
        throw ContractViolationError(
            DomainErrorCode::SchemaVersionMismatch,
            "Incompatible deadlines.json schema_version; expected 1.x.x."
        );
    }

    snapshot.synced_at_epoch_ms = require_int64_field(root, "synced_at_epoch_ms", kContext);
    if (snapshot.synced_at_epoch_ms <= 0) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "deadlines_snapshot.synced_at_epoch_ms must be positive."
        );
    }

    const std::string raw_outcome = require_string_field(root, "sync_outcome", kContext);
    const auto parsed_outcome = parse_sync_outcome(raw_outcome);
    if (!parsed_outcome.has_value()) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "Invalid deadlines_snapshot.sync_outcome: '" + raw_outcome + "'."
        );
    }
    snapshot.sync_outcome = *parsed_outcome;

    snapshot.content_fingerprint = require_string_field(root, "content_fingerprint", kContext);
    if (snapshot.sync_outcome != SyncOutcome::Error &&
        !is_valid_sha256_hex(snapshot.content_fingerprint)) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "deadlines_snapshot.content_fingerprint must be a 64-character hex SHA-256 digest."
        );
    }

    snapshot.audit_stats = parse_audit_stats(require_object_field(root, "audit_stats", kContext));
    snapshot.error_detail = parse_error_detail(root);

    const Json& items_json = require_array_field(root, "items", kContext);
    snapshot.items.reserve(items_json.size());
    std::unordered_set<std::string> seen_ids;
    seen_ids.reserve(items_json.size());

    for (const Json& item_json : items_json) {
        DeadlineRecord record = parse_cloud_deadline_record(item_json, snapshot.synced_at_epoch_ms);
        if (!seen_ids.insert(record.deadline_id).second) {
            throw ContractViolationError(
                DomainErrorCode::ContractFieldInvalid,
                "Duplicate deadline_id in deadlines.json: '" + record.deadline_id + "'."
            );
        }
        snapshot.items.push_back(std::move(record));
    }

    return snapshot;
}

std::vector<DeadlineRecord> merge_deadline_sources(
    const std::vector<DeadlineRecord>& local_items,
    const std::optional<DeadlineSnapshot>& cloud_snapshot
) {
    std::vector<DeadlineRecord> merged;
    const std::size_t cloud_count = cloud_snapshot.has_value() ? cloud_snapshot->items.size() : 0;
    merged.reserve(local_items.size() + cloud_count);

    std::unordered_set<std::string> local_ids;
    std::unordered_set<std::string> claimed_remote_ids;
    local_ids.reserve(local_items.size());
    claimed_remote_ids.reserve(local_items.size());

    for (const DeadlineRecord& local_record : local_items) {
        validate_deadline_record(local_record);
        if (!local_ids.insert(local_record.deadline_id).second) {
            throw ContractViolationError(
                DomainErrorCode::ContractFieldInvalid,
                "Duplicate deadline_id in local_items during merge: '" +
                    local_record.deadline_id + "'."
            );
        }
        if (!local_record.remote_id.empty()) {
            claimed_remote_ids.insert(local_record.remote_id);
        }
        merged.push_back(local_record);
    }

    if (!cloud_snapshot.has_value()) {
        return merged;
    }

    std::unordered_set<std::string> seen_cloud_ids;
    seen_cloud_ids.reserve(cloud_count);
    for (const DeadlineRecord& cloud_record : cloud_snapshot->items) {
        validate_deadline_record(cloud_record);
        if (!seen_cloud_ids.insert(cloud_record.deadline_id).second) {
            throw ContractViolationError(
                DomainErrorCode::ContractFieldInvalid,
                "Duplicate deadline_id in cloud_snapshot during merge: '" +
                    cloud_record.deadline_id + "'."
            );
        }

        const bool overridden_by_local =
            local_ids.contains(cloud_record.deadline_id) ||
            claimed_remote_ids.contains(cloud_record.deadline_id);
        if (!overridden_by_local) {
            merged.push_back(cloud_record);
        }
    }

    return merged;
}

MockSyncWorker::MockSyncWorker(SyncInvocationResult canned_result)
    : configured_result_(std::move(canned_result)) {}

void MockSyncWorker::configure_result(SyncInvocationResult next_result) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    configured_result_ = std::move(next_result);
}

SyncInvocationResult MockSyncWorker::execute(
    SyncRunMode run_mode,
    std::string_view config_path
) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    ++call_count_;
    last_mode_ = run_mode;
    last_config_path_ = std::string(config_path);
    return configured_result_;
}

std::size_t MockSyncWorker::invocation_count() const {
    std::lock_guard<std::mutex> lock(state_mutex_);
    return call_count_;
}

std::optional<SyncRunMode> MockSyncWorker::last_run_mode() const {
    std::lock_guard<std::mutex> lock(state_mutex_);
    return last_mode_;
}

std::string MockSyncWorker::last_config_path() const {
    std::lock_guard<std::mutex> lock(state_mutex_);
    return last_config_path_;
}

}  // namespace deadline