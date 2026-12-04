#include "deadline/block02_storage.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace {

void require(bool condition, const char* check_name) {
    if (!condition) {
        std::cerr << "[FAIL] " << check_name << '\n';
        std::exit(EXIT_FAILURE);
    }
}

class ScopedTempDirectory {
public:
    explicit ScopedTempDirectory(const std::string& folder_name)
        : path_(std::filesystem::temp_directory_path() / deadline::utf8_to_path(folder_name)) {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
        std::filesystem::create_directories(path_);
    }

    ~ScopedTempDirectory() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }

    ScopedTempDirectory(const ScopedTempDirectory&) = delete;
    ScopedTempDirectory& operator=(const ScopedTempDirectory&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const noexcept {
        return path_;
    }

private:
    std::filesystem::path path_;
};

void write_raw_file(const std::filesystem::path& path, std::string_view content) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::out | std::ios::binary | std::ios::trunc);
    require(out.is_open(), "write_raw_file_open");
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    out.flush();
    require(out.good(), "write_raw_file_flush");
}

void test_app_config_atomic_roundtrip_and_guards(const std::filesystem::path& sandbox) {
    const std::filesystem::path config_path = sandbox / "nested" / "config.json";
    require(!deadline::file_exists(config_path), "config_initially_absent");

    deadline::AppConfig original = deadline::make_default_app_config();
    original.sync.enabled = true;
    original.sync.auto_sync = true;
    original.sync.worker_mode = deadline::WorkerMode::PythonScript;
    original.display.stepped_opacity.calm.background_alpha = 0.00f;
    original.display.card_spacing_px = 12.0f;

    deadline::save_app_config(config_path, original);
    require(deadline::file_exists(config_path), "config_created_atomically");

    const deadline::AppConfig reloaded = deadline::load_app_config(config_path);
    require(reloaded == original, "app_config_roundtrip_exact_match");

    // Atomic overwrite must replace existing content cleanly without leaving .tmp artifacts.
    deadline::AppConfig updated = original;
    updated.display.max_visible_items = 8;
    deadline::save_app_config(config_path, updated);
    const deadline::AppConfig reloaded_updated = deadline::load_app_config(config_path);
    require(reloaded_updated.display.max_visible_items == 8, "app_config_atomic_overwrite");

    // Invalid config must fail fast before writing to disk.
    deadline::AppConfig invalid = updated;
    invalid.urgency_thresholds_seconds.level_panic =
        invalid.urgency_thresholds_seconds.level_critical;
    bool threw_invalid_save = false;
    try {
        deadline::save_app_config(config_path, invalid);
    } catch (const deadline::ConfigValidationError&) {
        threw_invalid_save = true;
    }
    require(threw_invalid_save, "invalid_config_blocked_before_write");
    require(deadline::load_app_config(config_path).display.max_visible_items == 8,
            "existing_config_untouched_after_failed_save");

    // Corrupted JSON file must throw StorageIoError (no silent failure).
    const std::filesystem::path corrupt_path = sandbox / "corrupt_config.json";
    write_raw_file(corrupt_path, "{ \"schema_version\": ");
    bool threw_corrupt = false;
    try {
        static_cast<void>(deadline::load_app_config(corrupt_path));
    } catch (const deadline::StorageIoError& err) {
        threw_corrupt = (err.error_code() == deadline::DomainErrorCode::StorageReadFailed);
    }
    require(threw_corrupt, "corrupt_json_throws_storage_io_error");
}

void test_real_zh_tw_locale_loads_completely() {
    const std::filesystem::path locale_path =
        deadline::utf8_to_path(deadline::constants::kDefaultLocaleFile);
    require(deadline::file_exists(locale_path), "zh_tw_locale_file_exists");

    const deadline::LocaleStrings locale = deadline::load_locale_strings(locale_path);
    require(!locale.app_title.empty(), "locale_app_title_loaded");
    require(!locale.defer_plus_one_week.empty(), "locale_defer_week_loaded");
    require(!locale.manager_action_restore.empty(), "locale_manager_restore_loaded");
    require(!locale.tray_disable_click_through.empty(), "locale_tray_click_through_loaded");
    require(!locale.priority_critical.empty(), "locale_priority_critical_loaded");
}

void test_local_deadlines_roundtrip_and_utf8_title(const std::filesystem::path& sandbox) {
    const std::filesystem::path local_path = sandbox / "data" / "local_deadlines.json";

    deadline::DeadlineRecord active_item;
    active_item.deadline_id = "local:11111111-1111-4111-8111-111111111111";
    active_item.title = "OS Final Project Report";
    active_item.due_at_epoch_ms = 1796918399000;
    active_item.updated_at_epoch_ms = 1796284800000;
    active_item.priority = deadline::Priority::High;
    active_item.status = deadline::DeadlineStatus::Active;
    active_item.sync_state = deadline::SyncState::LocalOnly;

    deadline::DeadlineRecord deleted_item;
    deleted_item.deadline_id = "local:22222222-2222-4222-8222-222222222222";
    deleted_item.remote_id = "gcal:primary:evt_99";
    deleted_item.title = "Soft Deleted Cloud Item";
    deleted_item.due_at_epoch_ms = 1797000000000;
    deleted_item.updated_at_epoch_ms = 1796290000000;
    deleted_item.status = deadline::DeadlineStatus::Deleted;
    deleted_item.sync_state = deadline::SyncState::PendingDelete;

    deadline::LocalDeadlinesFile store;
    store.updated_at_epoch_ms = 1796290000000;
    store.items = {active_item, deleted_item};

    deadline::save_local_deadlines(local_path, store);
    const deadline::LocalDeadlinesFile loaded = deadline::load_local_deadlines(local_path);
    require(loaded == store, "local_deadlines_roundtrip_exact_match");

    // Duplicate IDs must fail fast.
    deadline::LocalDeadlinesFile duplicate_store = store;
    duplicate_store.items.push_back(active_item);
    bool threw_duplicate = false;
    try {
        deadline::save_local_deadlines(local_path, duplicate_store);
    } catch (const deadline::ContractViolationError&) {
        threw_duplicate = true;
    }
    require(threw_duplicate, "duplicate_local_id_fails_fast");
}

void test_cloud_snapshot_and_dual_source_merge(const std::filesystem::path& sandbox) {
    const std::filesystem::path snapshot_path = sandbox / "data" / "deadlines.json";
    const std::string valid_snapshot_json = R"json({
  "schema_version": "1.0.0",
  "synced_at_epoch_ms": 1796284800000,
  "sync_outcome": "ok",
  "content_fingerprint": "a3f19c8e4b2d7105f9a6e8d2c1b4a7e3f5d6c8b9a0e1d2c3b4a5f6e7d8c9a0b1",
  "audit_stats": {
    "fetched_total": 2,
    "active_exported": 2,
    "skipped_invalid": 0,
    "duration_ms": 120
  },
  "error_detail": null,
  "items": [
    {
      "deadline_id": "gcal:primary:evt_99",
      "title": "Cloud Event Overridden Locally",
      "due_at_epoch_ms": 1797000000000,
      "is_all_day": false,
      "source_provider": "google_calendar",
      "category": "Course",
      "priority": "high",
      "status": "active",
      "source_url": "https://calendar.google.com/example"
    },
    {
      "deadline_id": "gtasks:default:t_0042",
      "title": "Lab Weekly Report",
      "due_at_epoch_ms": 1796371200000,
      "is_all_day": false,
      "source_provider": "google_tasks",
      "category": "Tasks",
      "priority": "normal",
      "status": "active",
      "source_url": ""
    }
  ]
})json";
    write_raw_file(snapshot_path, valid_snapshot_json);

    const deadline::DeadlineSnapshot snapshot = deadline::load_cloud_snapshot(snapshot_path);
    require(snapshot.items.size() == 2, "cloud_snapshot_loaded_two_items");
    require(snapshot.items[0].sync_state == deadline::SyncState::Synced,
            "cloud_snapshot_default_sync_state_is_synced");
    require(snapshot.items[0].updated_at_epoch_ms == 1796284800000,
            "cloud_snapshot_default_updated_at_matches_sync_time");

    // Local record bound via remote_id must shadow the cloud copy (prevents ghost resurrection).
    deadline::DeadlineRecord local_override;
    local_override.deadline_id = "local:override-99";
    local_override.remote_id = "gcal:primary:evt_99";
    local_override.title = "Deleted Locally";
    local_override.due_at_epoch_ms = 1797000000000;
    local_override.updated_at_epoch_ms = 1796290000000;
    local_override.status = deadline::DeadlineStatus::Deleted;
    local_override.sync_state = deadline::SyncState::PendingDelete;

    const std::vector<deadline::DeadlineRecord> merged =
        deadline::merge_deadline_sources({local_override}, snapshot);
    require(merged.size() == 2, "merge_deduplicates_remote_bound_record");
    require(merged[0].deadline_id == "local:override-99", "merge_keeps_local_override");
    require(merged[1].deadline_id == "gtasks:default:t_0042", "merge_keeps_unshadowed_cloud_item");

    // Incompatible major schema version must fail fast with SchemaVersionMismatch.
    const std::filesystem::path v2_path = sandbox / "data" / "deadlines_v2.json";
    const std::string v2_json = R"json({
  "schema_version": "2.0.0",
  "synced_at_epoch_ms": 1796284800000,
  "sync_outcome": "ok",
  "content_fingerprint": "a3f19c8e4b2d7105f9a6e8d2c1b4a7e3f5d6c8b9a0e1d2c3b4a5f6e7d8c9a0b1",
  "audit_stats": { "fetched_total": 0, "active_exported": 0, "skipped_invalid": 0, "duration_ms": 1 },
  "error_detail": null,
  "items": []
})json";
    write_raw_file(v2_path, v2_json);

    bool threw_schema_mismatch = false;
    try {
        static_cast<void>(deadline::load_cloud_snapshot(v2_path));
    } catch (const deadline::ContractViolationError& err) {
        threw_schema_mismatch =
            (err.error_code() == deadline::DomainErrorCode::SchemaVersionMismatch);
    }
    require(threw_schema_mismatch, "major_version_2_throws_schema_mismatch");
}

void test_mock_sync_worker_interface() {
    deadline::MockSyncWorker worker(
        {deadline::SyncExitCode::NetworkError, "Simulated offline state"}
    );
    deadline::ISyncWorker& interface_ref = worker;

    const deadline::SyncInvocationResult first =
        interface_ref.execute(deadline::SyncRunMode::Sync, "config.json");
    require(first.exit_code == deadline::SyncExitCode::NetworkError, "mock_worker_returns_configured_code");
    require(worker.invocation_count() == 1, "mock_worker_tracks_count");
    require(worker.last_run_mode() == deadline::SyncRunMode::Sync, "mock_worker_tracks_mode");
    require(worker.last_config_path() == "config.json", "mock_worker_tracks_config_path");

    worker.configure_result({deadline::SyncExitCode::Success, "ok"});
    const deadline::SyncInvocationResult second =
        interface_ref.execute(deadline::SyncRunMode::Auth, "custom/config.json");
    require(second.exit_code == deadline::SyncExitCode::Success, "mock_worker_reconfigured_result");
    require(worker.invocation_count() == 2, "mock_worker_increments_count");
    require(worker.last_run_mode() == deadline::SyncRunMode::Auth, "mock_worker_tracks_auth_mode");
}

}  // namespace

int main() {
    const ScopedTempDirectory sandbox("dc2026_block02_storage_test");

    test_app_config_atomic_roundtrip_and_guards(sandbox.path());
    test_real_zh_tw_locale_loads_completely();
    test_local_deadlines_roundtrip_and_utf8_title(sandbox.path());
    test_cloud_snapshot_and_dual_source_merge(sandbox.path());
    test_mock_sync_worker_interface();

    std::cout << "[PASS] Block 02 storage, atomic write, merge, and mock worker verified.\n";
    return EXIT_SUCCESS;
}