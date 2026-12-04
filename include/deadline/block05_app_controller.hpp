#pragma once

#include "deadline/block01_contracts.hpp"
#include "deadline/block02_storage.hpp"
#include "deadline/block03_engine.hpp"
#include "deadline/block04_visual_mapper.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace deadline {

// ---------------------------------------------------------------------------
// 1. Local Calendar Date-Time Conversion & Subsecond Scramble Helpers
// ---------------------------------------------------------------------------
struct LocalDateTimeParts {
    int year = 2026;
    int month = 1;
    int day = 1;
    int hour = 23;
    int minute = 59;
    int second = 0;

    [[nodiscard]] constexpr bool operator==(const LocalDateTimeParts&) const = default;
};

[[nodiscard]] std::int64_t current_utc_epoch_ms() noexcept;
[[nodiscard]] LocalDateTimeParts epoch_ms_to_local_parts(std::int64_t epoch_ms);
[[nodiscard]] std::int64_t local_parts_to_epoch_ms(const LocalDateTimeParts& parts);
[[nodiscard]] LocalDateTimeParts normalize_all_day_parts(LocalDateTimeParts parts) noexcept;
[[nodiscard]] std::string format_local_datetime_summary(std::int64_t epoch_ms);
[[nodiscard]] std::filesystem::path resolve_app_base_directory();

// Pure visual scramble isolated in Block 05 so Block 03 remains 100% deterministic.
[[nodiscard]] std::string append_decorative_subseconds(
    std::string_view base_hms,
    std::uint32_t frame_seed
);

// ---------------------------------------------------------------------------
// 2. Concrete Cross-Process Sync Worker (Plan A: Detached Python / Bundled Exe)
// ---------------------------------------------------------------------------
class ProcessSyncWorker final : public ISyncWorker {
public:
    explicit ProcessSyncWorker(std::filesystem::path base_directory);

    [[nodiscard]] SyncInvocationResult execute(
        SyncRunMode run_mode,
        std::string_view config_path
    ) override;

private:
    std::filesystem::path base_directory_;
};

// ---------------------------------------------------------------------------
// 3. Non-Blocking Background Sync Coordinator (Re-Entrancy Guarded)
// ---------------------------------------------------------------------------
class SyncCoordinator {
public:
    explicit SyncCoordinator(std::unique_ptr<ISyncWorker> worker);
    ~SyncCoordinator();

    SyncCoordinator(const SyncCoordinator&) = delete;
    SyncCoordinator& operator=(const SyncCoordinator&) = delete;
    SyncCoordinator(SyncCoordinator&&) = delete;
    SyncCoordinator& operator=(SyncCoordinator&&) = delete;

    [[nodiscard]] bool is_running() const noexcept;
    [[nodiscard]] bool try_start(SyncRunMode run_mode, std::string config_path);
    [[nodiscard]] std::optional<SyncInvocationResult> poll_completion();

private:
    void join_completed_worker_if_needed();

    std::unique_ptr<ISyncWorker> worker_;
    std::atomic<bool> in_flight_{false};
    mutable std::mutex result_mutex_;
    std::optional<SyncInvocationResult> pending_result_;
    std::thread worker_thread_;
};

// ---------------------------------------------------------------------------
// 4. Headless Application Controller (Testable Without Win32 / DX11 / ImGui)
// ---------------------------------------------------------------------------
class DeadlineAppController {
public:
    DeadlineAppController(
        std::filesystem::path base_directory,
        std::unique_ptr<ISyncWorker> sync_worker
    );

    void initialize();

    // Pure queries (CQS)
    [[nodiscard]] const AppConfig& config() const noexcept;
    [[nodiscard]] const LocaleStrings& locale() const noexcept;
    [[nodiscard]] const std::vector<DeadlineRecord>& merged_records() const noexcept;
    [[nodiscard]] const std::string& last_error() const noexcept;
    [[nodiscard]] SyncIndicatorState sync_indicator_state() const noexcept;
    [[nodiscard]] bool is_sync_running() const noexcept;
    [[nodiscard]] std::optional<std::int64_t> last_synced_epoch_ms() const noexcept;
    [[nodiscard]] std::filesystem::path config_file_path() const;
    [[nodiscard]] std::optional<DeadlineRecord> find_record_by_id(
        std::string_view deadline_id
    ) const;

    [[nodiscard]] HudRenderModel build_render_model(std::int64_t now_epoch_ms) const;
    [[nodiscard]] std::vector<DeadlineRecord> query_manager_records(
        const ManagerFilterQuery& query
    ) const;

    // Explicit state mutation commands (CQS)
    void clear_last_error() noexcept;
    void create_deadline(const CreateDeadlineInput& input);
    void update_deadline(const EditDeadlineInput& input);
    void defer_deadline_by(const DeferDeadlineInput& input);
    void complete_deadline(const StatusTransitionInput& input);
    void soft_delete_by_id(const StatusTransitionInput& input);
    void restore_by_id(const StatusTransitionInput& input);
    void purge_local_deleted_by_id(std::string_view deadline_id);

    void apply_and_save_config(const AppConfig& next_config);
    void update_window_position(std::int32_t pos_x, std::int32_t pos_y);
    void set_click_through(bool enabled);

    void trigger_sync(SyncRunMode run_mode);
    void tick_background_sync(std::int64_t now_epoch_ms);

private:
    [[nodiscard]] std::filesystem::path resolve_storage_path(std::string_view configured_path) const;
    void load_locale_with_fallback();
    void load_local_store_or_bootstrap();
    void reload_cloud_snapshot_if_present();
    void rebuild_merged_records();
    void persist_local_store(std::int64_t now_epoch_ms);
    void upsert_record_into_local_store(const DeadlineRecord& record, std::int64_t now_epoch_ms);
    void record_error(std::string message) noexcept;

    std::filesystem::path base_directory_;
    AppConfig config_{};
    LocaleStrings locale_{};
    LocalDeadlinesFile local_store_{};
    std::optional<DeadlineSnapshot> cloud_snapshot_;
    std::vector<DeadlineRecord> merged_records_;

    SyncCoordinator sync_coordinator_;
    SyncIndicatorState sync_indicator_state_ = SyncIndicatorState::Offline;
    std::int64_t last_auto_sync_trigger_ms_ = 0;
    std::string last_error_;
};

}  // namespace deadline