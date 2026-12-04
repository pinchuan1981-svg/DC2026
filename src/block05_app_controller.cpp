#include "deadline/block05_app_controller.hpp"

#include <chrono>
#include <ctime>
#include <iomanip>
#include <sstream>

#ifdef _WIN32
#include <windows.h>
#endif

namespace deadline {

namespace {

constexpr int kMinCalendarYear = 1970;
constexpr int kMaxCalendarYear = 2100;
constexpr int kMaxParentDirectoryClimb = 4;

[[nodiscard]] std::string path_to_utf8(const std::filesystem::path& path) {
    const std::u8string u8_text = path.u8string();
    std::string result;
    result.reserve(u8_text.size());
    for (const char8_t ch : u8_text) {
        result.push_back(static_cast<char>(ch));
    }
    return result;
}

[[nodiscard]] std::tm to_local_tm(std::time_t raw_time) {
    std::tm result{};
#ifdef _WIN32
    if (::localtime_s(&result, &raw_time) != 0) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "Failed to convert UTC timestamp to local calendar time."
        );
    }
#else
    if (::localtime_r(&raw_time, &result) == nullptr) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "Failed to convert UTC timestamp to local calendar time."
        );
    }
#endif
    return result;
}

void validate_calendar_parts_range(const LocalDateTimeParts& parts) {
    if (parts.year < kMinCalendarYear || parts.year > kMaxCalendarYear ||
        parts.month < 1 || parts.month > 12 ||
        parts.day < 1 || parts.day > 31 ||
        parts.hour < 0 || parts.hour > 23 ||
        parts.minute < 0 || parts.minute > 59 ||
        parts.second < 0 || parts.second > 59) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "Calendar date/time fields are out of valid bounds."
        );
    }
}

#ifdef _WIN32
[[nodiscard]] std::wstring utf8_to_wide(std::string_view utf8_text) {
    if (utf8_text.empty()) {
        return {};
    }
    const int required_chars = ::MultiByteToWideChar(
        CP_UTF8,
        0,
        utf8_text.data(),
        static_cast<int>(utf8_text.size()),
        nullptr,
        0
    );
    if (required_chars <= 0) {
        return {};
    }
    std::wstring wide_text(static_cast<std::size_t>(required_chars), L'\0');
    ::MultiByteToWideChar(
        CP_UTF8,
        0,
        utf8_text.data(),
        static_cast<int>(utf8_text.size()),
        wide_text.data(),
        required_chars
    );
    return wide_text;
}

[[nodiscard]] std::wstring quote_windows_arg(std::wstring_view arg) {
    std::wstring quoted;
    quoted.reserve(arg.size() + 2);
    quoted.push_back(L'"');
    for (const wchar_t ch : arg) {
        if (ch == L'"') {
            quoted.push_back(L'\\');
        }
        quoted.push_back(ch);
    }
    quoted.push_back(L'"');
    return quoted;
}

class ScopedWinHandle {
public:
    explicit ScopedWinHandle(HANDLE handle = nullptr) noexcept : handle_(handle) {}
    ~ScopedWinHandle() {
        if (handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE) {
            ::CloseHandle(handle_);
        }
    }

    ScopedWinHandle(const ScopedWinHandle&) = delete;
    ScopedWinHandle& operator=(const ScopedWinHandle&) = delete;

    [[nodiscard]] HANDLE get() const noexcept {
        return handle_;
    }

private:
    HANDLE handle_;
};

[[nodiscard]] SyncExitCode map_process_exit_code(DWORD raw_code) noexcept {
    switch (raw_code) {
        case 0: return SyncExitCode::Success;
        case 10: return SyncExitCode::ConfigInvalid;
        case 20: return SyncExitCode::NetworkError;
        case 30: return SyncExitCode::AuthRequired;
        case 40: return SyncExitCode::UpstreamApiError;
        case 50: return SyncExitCode::StorageWriteError;
        case 90: return SyncExitCode::ProcessLaunchFailed;
        case 91: return SyncExitCode::ProcessTimedOut;
        default: return SyncExitCode::UpstreamApiError;
    }
}

[[nodiscard]] std::filesystem::path resolve_executable_directory() {
    std::wstring buffer(MAX_PATH, L'\0');
    for (;;) {
        const DWORD written = ::GetModuleFileNameW(
            nullptr,
            buffer.data(),
            static_cast<DWORD>(buffer.size())
        );
        if (written == 0) {
            return std::filesystem::current_path();
        }
        if (written < buffer.size()) {
            buffer.resize(written);
            return std::filesystem::path(buffer).parent_path();
        }
        buffer.resize(buffer.size() * 2);
    }
}
#endif

[[nodiscard]] std::filesystem::path resolve_relative_to_base(
    const std::filesystem::path& base_directory,
    std::string_view configured_path
) {
    const std::filesystem::path parsed = utf8_to_path(configured_path);
    if (parsed.is_absolute()) {
        return parsed;
    }
    return base_directory / parsed;
}

[[nodiscard]] const DeadlineRecord& require_merged_record(
    const std::vector<DeadlineRecord>& records,
    std::string_view deadline_id
) {
    for (const DeadlineRecord& record : records) {
        if (record.deadline_id == deadline_id) {
            return record;
        }
    }
    throw ContractViolationError(
        DomainErrorCode::ContractFieldInvalid,
        "Deadline record not found for deadline_id: '" + std::string(deadline_id) + "'."
    );
}

}  // namespace

std::int64_t current_utc_epoch_ms() noexcept {
    const auto now = std::chrono::system_clock::now();
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        now.time_since_epoch()
    ).count();
}

LocalDateTimeParts epoch_ms_to_local_parts(std::int64_t epoch_ms) {
    if (epoch_ms <= 0) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "epoch_ms_to_local_parts requires a positive UTC epoch millisecond value."
        );
    }

    const std::time_t seconds = static_cast<std::time_t>(
        epoch_ms / constants::kMillisecondsPerSecond
    );
    const std::tm local_tm = to_local_tm(seconds);

    LocalDateTimeParts parts;
    parts.year = local_tm.tm_year + 1900;
    parts.month = local_tm.tm_mon + 1;
    parts.day = local_tm.tm_mday;
    parts.hour = local_tm.tm_hour;
    parts.minute = local_tm.tm_min;
    parts.second = local_tm.tm_sec;
    return parts;
}

std::int64_t local_parts_to_epoch_ms(const LocalDateTimeParts& parts) {
    validate_calendar_parts_range(parts);

    std::tm candidate{};
    candidate.tm_year = parts.year - 1900;
    candidate.tm_mon = parts.month - 1;
    candidate.tm_mday = parts.day;
    candidate.tm_hour = parts.hour;
    candidate.tm_min = parts.minute;
    candidate.tm_sec = parts.second;
    candidate.tm_isdst = -1;

    const std::time_t utc_seconds = std::mktime(&candidate);
    if (utc_seconds <= 0) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "Calendar date/time could not be converted to a valid UTC timestamp."
        );
    }

    // Reject impossible dates (such as Feb 30) that mktime silently normalizes into next month.
    if (candidate.tm_year != (parts.year - 1900) ||
        candidate.tm_mon != (parts.month - 1) ||
        candidate.tm_mday != parts.day) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "Invalid calendar date (day does not exist in the selected month)."
        );
    }

    return static_cast<std::int64_t>(utc_seconds) * constants::kMillisecondsPerSecond;
}

LocalDateTimeParts normalize_all_day_parts(LocalDateTimeParts parts) noexcept {
    parts.hour = 23;
    parts.minute = 59;
    parts.second = 59;
    return parts;
}

std::string format_local_datetime_summary(std::int64_t epoch_ms) {
    const LocalDateTimeParts parts = epoch_ms_to_local_parts(epoch_ms);
    std::ostringstream out;
    out << std::setfill('0')
        << std::setw(4) << parts.year << '-'
        << std::setw(2) << parts.month << '-'
        << std::setw(2) << parts.day << ' '
        << std::setw(2) << parts.hour << ':'
        << std::setw(2) << parts.minute;
    return out.str();
}

std::filesystem::path resolve_app_base_directory() {
    const std::filesystem::path locale_marker = utf8_to_path(constants::kDefaultLocaleFile);
    const std::filesystem::path cwd = std::filesystem::current_path();
    if (file_exists(cwd / locale_marker)) {
        return cwd;
    }

#ifdef _WIN32
    std::filesystem::path probe = resolve_executable_directory();
    for (int depth = 0; depth < kMaxParentDirectoryClimb; ++depth) {
        if (file_exists(probe / locale_marker)) {
            return probe;
        }
        if (!probe.has_parent_path() || probe.parent_path() == probe) {
            break;
        }
        probe = probe.parent_path();
    }
    return resolve_executable_directory();
#else
    return cwd;
#endif
}

std::string append_decorative_subseconds(
    std::string_view base_hms,
    std::uint32_t frame_seed
) {
    // Fast xorshift mix keeps centiseconds visually lively at 24 FPS with zero syscall overhead.
    std::uint32_t mixed = frame_seed ^ 0x9E3779B9U;
    mixed ^= (mixed << 13);
    mixed ^= (mixed >> 17);
    mixed ^= (mixed << 5);
    const std::uint32_t centiseconds = mixed % 100U;

    std::ostringstream out;
    out << base_hms << '.' << std::setfill('0') << std::setw(2) << centiseconds;
    return out.str();
}

ProcessSyncWorker::ProcessSyncWorker(std::filesystem::path base_directory)
    : base_directory_(std::move(base_directory)) {}

SyncInvocationResult ProcessSyncWorker::execute(
    SyncRunMode run_mode,
    std::string_view config_path
) {
    AppConfig config;
    try {
        config = load_app_config(utf8_to_path(config_path));
    } catch (const std::exception& err) {
        return {SyncExitCode::ConfigInvalid, err.what()};
    }

    if (config.sync.worker_mode == WorkerMode::Mock) {
        return {SyncExitCode::Success, "Mock worker mode completed with no external process."};
    }

#ifdef _WIN32
    const std::filesystem::path entry_path =
        resolve_relative_to_base(base_directory_, config.sync.worker_entry);

    std::wstring command_line;
    if (config.sync.worker_mode == WorkerMode::PythonScript) {
        command_line = quote_windows_arg(utf8_to_wide(config.sync.python_executable)) +
                       L" " + quote_windows_arg(entry_path.wstring());
    } else {
        command_line = quote_windows_arg(entry_path.wstring());
    }

    command_line += L" --config " + quote_windows_arg(utf8_to_wide(config_path)) +
                    L" --mode " + utf8_to_wide(to_string(run_mode));

    STARTUPINFOW startup_info{};
    startup_info.cb = sizeof(STARTUPINFOW);
    PROCESS_INFORMATION process_info{};

    // Hide console window during silent background sync; allow browser interaction during OAuth.
    const DWORD creation_flags =
        (run_mode == SyncRunMode::Sync) ? CREATE_NO_WINDOW : 0U;

    std::wstring mutable_command = command_line;
    const BOOL launched = ::CreateProcessW(
        nullptr,
        mutable_command.data(),
        nullptr,
        nullptr,
        FALSE,
        creation_flags,
        nullptr,
        base_directory_.c_str(),
        &startup_info,
        &process_info
    );
    if (launched == 0) {
        const DWORD last_error = ::GetLastError();
        return {
            SyncExitCode::ProcessLaunchFailed,
            "Failed to launch sync worker process (Win32 error " +
                std::to_string(last_error) + ")."
        };
    }

    ScopedWinHandle process_handle(process_info.hProcess);
    ScopedWinHandle thread_handle(process_info.hThread);

    const DWORD timeout_ms = static_cast<DWORD>(
        config.sync.timeout_seconds * constants::kMillisecondsPerSecond
    );
    const DWORD wait_status = ::WaitForSingleObject(process_handle.get(), timeout_ms);
    if (wait_status == WAIT_TIMEOUT) {
        ::TerminateProcess(
            process_handle.get(),
            static_cast<UINT>(SyncExitCode::ProcessTimedOut)
        );
        return {
            SyncExitCode::ProcessTimedOut,
            "Sync worker exceeded timeout_seconds and was terminated."
        };
    }

    DWORD raw_exit_code = 0;
    if (::GetExitCodeProcess(process_handle.get(), &raw_exit_code) == 0) {
        return {
            SyncExitCode::UpstreamApiError,
            "Failed to query exit code from completed sync worker."
        };
    }

    const SyncExitCode mapped_code = map_process_exit_code(raw_exit_code);
    if (mapped_code == SyncExitCode::Success) {
        return {SyncExitCode::Success, "Sync worker completed successfully."};
    }
    return {
        mapped_code,
        "Sync worker exited with code " + std::to_string(raw_exit_code) + "."
    };
#else
    return {
        SyncExitCode::ProcessLaunchFailed,
        "Cross-process worker launch is only implemented on Windows."
    };
#endif
}

SyncCoordinator::SyncCoordinator(std::unique_ptr<ISyncWorker> worker)
    : worker_(std::move(worker)) {
    if (worker_ == nullptr) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "SyncCoordinator requires a non-null ISyncWorker instance."
        );
    }
}

SyncCoordinator::~SyncCoordinator() {
    if (worker_thread_.joinable()) {
        worker_thread_.join();
    }
}

bool SyncCoordinator::is_running() const noexcept {
    return in_flight_.load(std::memory_order_acquire);
}

bool SyncCoordinator::try_start(SyncRunMode run_mode, std::string config_path) {
    bool expected = false;
    if (!in_flight_.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        return false;
    }

    join_completed_worker_if_needed();
    worker_thread_ = std::thread(
        [this, run_mode, captured_path = std::move(config_path)]() {
            SyncInvocationResult outcome;
            try {
                outcome = worker_->execute(run_mode, captured_path);
            } catch (const std::exception& err) {
                outcome = {SyncExitCode::UpstreamApiError, err.what()};
            }

            {
                std::lock_guard<std::mutex> lock(result_mutex_);
                pending_result_ = std::move(outcome);
            }
            in_flight_.store(false, std::memory_order_release);
        }
    );
    return true;
}

std::optional<SyncInvocationResult> SyncCoordinator::poll_completion() {
    std::optional<SyncInvocationResult> completed;
    {
        std::lock_guard<std::mutex> lock(result_mutex_);
        if (pending_result_.has_value()) {
            completed = std::move(pending_result_);
            pending_result_.reset();
        }
    }

    if (completed.has_value() && !is_running()) {
        join_completed_worker_if_needed();
    }
    return completed;
}

void SyncCoordinator::join_completed_worker_if_needed() {
    if (worker_thread_.joinable()) {
        worker_thread_.join();
    }
}

DeadlineAppController::DeadlineAppController(
    std::filesystem::path base_directory,
    std::unique_ptr<ISyncWorker> sync_worker
)
    : base_directory_(std::move(base_directory)),
      config_(make_default_app_config()),
      locale_(make_default_locale_strings()),
      sync_coordinator_(std::move(sync_worker)) {}

void DeadlineAppController::initialize() {
    const std::filesystem::path cfg_path = config_file_path();
    if (file_exists(cfg_path)) {
        config_ = load_app_config(cfg_path);
    } else {
        config_ = make_default_app_config();
        save_app_config(cfg_path, config_);
    }

    load_locale_with_fallback();
    load_local_store_or_bootstrap();
    reload_cloud_snapshot_if_present();
    rebuild_merged_records();

    sync_indicator_state_ =
        config_.sync.enabled ? SyncIndicatorState::Offline : SyncIndicatorState::Offline;
    last_auto_sync_trigger_ms_ = current_utc_epoch_ms();
}

const AppConfig& DeadlineAppController::config() const noexcept {
    return config_;
}

const LocaleStrings& DeadlineAppController::locale() const noexcept {
    return locale_;
}

const std::vector<DeadlineRecord>& DeadlineAppController::merged_records() const noexcept {
    return merged_records_;
}

const std::string& DeadlineAppController::last_error() const noexcept {
    return last_error_;
}

SyncIndicatorState DeadlineAppController::sync_indicator_state() const noexcept {
    return sync_coordinator_.is_running() ? SyncIndicatorState::Syncing : sync_indicator_state_;
}

bool DeadlineAppController::is_sync_running() const noexcept {
    return sync_coordinator_.is_running();
}

std::optional<std::int64_t> DeadlineAppController::last_synced_epoch_ms() const noexcept {
    if (!cloud_snapshot_.has_value()) {
        return std::nullopt;
    }
    return cloud_snapshot_->synced_at_epoch_ms;
}

std::filesystem::path DeadlineAppController::config_file_path() const {
    return base_directory_ / "config.json";
}

std::optional<DeadlineRecord> DeadlineAppController::find_record_by_id(
    std::string_view deadline_id
) const {
    for (const DeadlineRecord& record : merged_records_) {
        if (record.deadline_id == deadline_id) {
            return record;
        }
    }
    return std::nullopt;
}

HudRenderModel DeadlineAppController::build_render_model(std::int64_t now_epoch_ms) const {
    const EvaluationContext eval_ctx{now_epoch_ms, config_.urgency_thresholds_seconds};
    const ActiveDeadlinesPartition partition = evaluate_active_deadlines(merged_records_, eval_ctx);
    const HudDeadlineView hud_view = slice_hud_deadlines(partition, config_.display);

    HudVisualContext visual_ctx;
    visual_ctx.display = config_.display;
    visual_ctx.locale = locale_;
    visual_ctx.sync_state = sync_indicator_state();
    return build_hud_render_model(hud_view, visual_ctx);
}

std::vector<DeadlineRecord> DeadlineAppController::query_manager_records(
    const ManagerFilterQuery& query
) const {
    return filter_deadlines_for_manager(merged_records_, query);
}

void DeadlineAppController::clear_last_error() noexcept {
    last_error_.clear();
}

void DeadlineAppController::create_deadline(const CreateDeadlineInput& input) {
    local_store_.items = create_local_deadline(local_store_.items, input);
    persist_local_store(input.now_epoch_ms);
    rebuild_merged_records();
    clear_last_error();
}

void DeadlineAppController::update_deadline(const EditDeadlineInput& input) {
    const std::vector<DeadlineRecord> updated_pool = edit_deadline(merged_records_, input);
    const DeadlineRecord& modified = require_merged_record(updated_pool, input.deadline_id);
    upsert_record_into_local_store(modified, input.now_epoch_ms);
}

void DeadlineAppController::defer_deadline_by(const DeferDeadlineInput& input) {
    const std::vector<DeadlineRecord> updated_pool = defer_deadline(merged_records_, input);
    const DeadlineRecord& modified = require_merged_record(updated_pool, input.deadline_id);
    upsert_record_into_local_store(modified, input.now_epoch_ms);
}

void DeadlineAppController::complete_deadline(const StatusTransitionInput& input) {
    const std::vector<DeadlineRecord> updated_pool =
        mark_deadline_completed(merged_records_, input);
    const DeadlineRecord& modified = require_merged_record(updated_pool, input.deadline_id);
    upsert_record_into_local_store(modified, input.now_epoch_ms);
}

void DeadlineAppController::soft_delete_by_id(const StatusTransitionInput& input) {
    const std::vector<DeadlineRecord> updated_pool = soft_delete_deadline(merged_records_, input);
    const DeadlineRecord& modified = require_merged_record(updated_pool, input.deadline_id);
    upsert_record_into_local_store(modified, input.now_epoch_ms);
}

void DeadlineAppController::restore_by_id(const StatusTransitionInput& input) {
    const std::vector<DeadlineRecord> updated_pool =
        restore_deadline_to_active(merged_records_, input);
    const DeadlineRecord& modified = require_merged_record(updated_pool, input.deadline_id);
    upsert_record_into_local_store(modified, input.now_epoch_ms);
}

void DeadlineAppController::purge_local_deleted_by_id(std::string_view deadline_id) {
    local_store_.items = purge_deleted_local_deadline(local_store_.items, deadline_id);
    persist_local_store(current_utc_epoch_ms());
    rebuild_merged_records();
    clear_last_error();
}

void DeadlineAppController::apply_and_save_config(const AppConfig& next_config) {
    validate_app_config(next_config);
    save_app_config(config_file_path(), next_config);

    const bool locale_changed = (config_.paths.locale_file != next_config.paths.locale_file);
    const bool local_path_changed =
        (config_.paths.local_deadlines_file != next_config.paths.local_deadlines_file);
    const bool cloud_path_changed =
        (config_.paths.deadlines_file != next_config.paths.deadlines_file);

    config_ = next_config;
    if (locale_changed) {
        load_locale_with_fallback();
    }
    if (local_path_changed) {
        load_local_store_or_bootstrap();
    }
    if (cloud_path_changed) {
        reload_cloud_snapshot_if_present();
    }
    if (local_path_changed || cloud_path_changed) {
        rebuild_merged_records();
    }
    clear_last_error();
}

void DeadlineAppController::update_window_position(std::int32_t pos_x, std::int32_t pos_y) {
    if (config_.display.window_pos_x == pos_x && config_.display.window_pos_y == pos_y) {
        return;
    }
    AppConfig updated = config_;
    updated.display.window_pos_x = pos_x;
    updated.display.window_pos_y = pos_y;
    apply_and_save_config(updated);
}

void DeadlineAppController::set_click_through(bool enabled) {
    if (config_.display.click_through == enabled) {
        return;
    }
    AppConfig updated = config_;
    updated.display.click_through = enabled;
    apply_and_save_config(updated);
}

void DeadlineAppController::trigger_sync(SyncRunMode run_mode) {
    if (sync_coordinator_.try_start(run_mode, path_to_utf8(config_file_path()))) {
        sync_indicator_state_ = SyncIndicatorState::Syncing;
        clear_last_error();
    }
}

void DeadlineAppController::tick_background_sync(std::int64_t now_epoch_ms) {
    const std::optional<SyncInvocationResult> completed = sync_coordinator_.poll_completion();
    if (completed.has_value()) {
        sync_indicator_state_ = classify_sync_indicator_from_exit_code(completed->exit_code);
        if (completed->exit_code == SyncExitCode::Success) {
            reload_cloud_snapshot_if_present();
            rebuild_merged_records();
            clear_last_error();
        } else {
            record_error(completed->diagnostic_message);
        }
    }

    if (!config_.sync.enabled || !config_.sync.auto_sync || sync_coordinator_.is_running()) {
        return;
    }

    const std::int64_t interval_ms =
        static_cast<std::int64_t>(config_.sync.interval_seconds) *
        constants::kMillisecondsPerSecond;
    if ((now_epoch_ms - last_auto_sync_trigger_ms_) >= interval_ms) {
        last_auto_sync_trigger_ms_ = now_epoch_ms;
        trigger_sync(SyncRunMode::Sync);
    }
}

std::filesystem::path DeadlineAppController::resolve_storage_path(
    std::string_view configured_path
) const {
    return resolve_relative_to_base(base_directory_, configured_path);
}

void DeadlineAppController::load_locale_with_fallback() {
    const std::filesystem::path locale_path = resolve_storage_path(config_.paths.locale_file);
    try {
        locale_ = load_locale_strings(locale_path);
    } catch (const std::exception& err) {
        locale_ = make_default_locale_strings();
        record_error(std::string("Locale fallback active: ") + err.what());
    }
}

void DeadlineAppController::load_local_store_or_bootstrap() {
    const std::filesystem::path local_path =
        resolve_storage_path(config_.paths.local_deadlines_file);
    if (file_exists(local_path)) {
        local_store_ = load_local_deadlines(local_path);
    } else {
        local_store_ = LocalDeadlinesFile{};
        local_store_.updated_at_epoch_ms = current_utc_epoch_ms();
        save_local_deadlines(local_path, local_store_);
    }
}

void DeadlineAppController::reload_cloud_snapshot_if_present() {
    const std::filesystem::path cloud_path = resolve_storage_path(config_.paths.deadlines_file);
    if (!file_exists(cloud_path)) {
        cloud_snapshot_.reset();
        return;
    }

    try {
        cloud_snapshot_ = load_cloud_snapshot(cloud_path);
    } catch (const std::exception& err) {
        // Keep the previous valid snapshot in memory while surfacing the failure explicitly.
        record_error(std::string("Cloud snapshot rejected: ") + err.what());
    }
}

void DeadlineAppController::rebuild_merged_records() {
    merged_records_ = merge_deadline_sources(local_store_.items, cloud_snapshot_);
}

void DeadlineAppController::persist_local_store(std::int64_t now_epoch_ms) {
    local_store_.schema_version = std::string(constants::kSchemaVersion);
    local_store_.updated_at_epoch_ms = now_epoch_ms;
    save_local_deadlines(resolve_storage_path(config_.paths.local_deadlines_file), local_store_);
}

void DeadlineAppController::upsert_record_into_local_store(
    const DeadlineRecord& record,
    std::int64_t now_epoch_ms
) {
    bool replaced = false;
    for (DeadlineRecord& existing : local_store_.items) {
        if (existing.deadline_id == record.deadline_id) {
            existing = record;
            replaced = true;
            break;
        }
    }
    if (!replaced) {
        local_store_.items.push_back(record);
    }

    persist_local_store(now_epoch_ms);
    rebuild_merged_records();
    clear_last_error();
}

void DeadlineAppController::record_error(std::string message) noexcept {
    last_error_ = std::move(message);
}

}  // namespace deadline