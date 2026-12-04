#include "deadline/block05_app_controller.hpp"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <thread>

namespace {

constexpr std::int64_t kBaseNowMs = 1796284800000;

void require(bool condition, const char* check_name) {
    if (!condition) {
        std::cerr << "[FAIL] " << check_name << '\n';
        std::exit(EXIT_FAILURE);
    }
}

class ScopedSandbox {
public:
    explicit ScopedSandbox(const std::string& folder_name)
        : path_(std::filesystem::temp_directory_path() / deadline::utf8_to_path(folder_name)) {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
        std::filesystem::create_directories(path_);
    }

    ~ScopedSandbox() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }

    ScopedSandbox(const ScopedSandbox&) = delete;
    ScopedSandbox& operator=(const ScopedSandbox&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const noexcept {
        return path_;
    }

private:
    std::filesystem::path path_;
};

class SlowTestSyncWorker final : public deadline::ISyncWorker {
public:
    deadline::SyncInvocationResult execute(
        deadline::SyncRunMode /*run_mode*/,
        std::string_view /*config_path*/
    ) override {
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
        return {deadline::SyncExitCode::Success, "Test worker completed"};
    }
};

void test_calendar_conversion_all_day_and_invalid_date_guard() {
    deadline::LocalDateTimeParts parts{2026, 12, 15, 14, 30, 0};
    const std::int64_t epoch_ms = deadline::local_parts_to_epoch_ms(parts);
    const deadline::LocalDateTimeParts roundtrip = deadline::epoch_ms_to_local_parts(epoch_ms);
    require(roundtrip == parts, "local_datetime_roundtrip_exact");

    const deadline::LocalDateTimeParts all_day = deadline::normalize_all_day_parts(parts);
    require(all_day.hour == 23 && all_day.minute == 59 && all_day.second == 59,
            "all_day_normalizes_to_235959");

    // Impossible date Feb 30 must fail fast instead of silently rolling into March.
    bool threw_invalid_date = false;
    try {
        static_cast<void>(deadline::local_parts_to_epoch_ms({2026, 2, 30, 12, 0, 0}));
    } catch (const deadline::ContractViolationError&) {
        threw_invalid_date = true;
    }
    require(threw_invalid_date, "feb_30_fails_fast");

    const std::string scrambled = deadline::append_decorative_subseconds("00:42:18", 7);
    require(scrambled.size() == 11 && scrambled.rfind("00:42:18.", 0) == 0,
            "decorative_subsecond_format_exact");
}

void test_controller_bootstrap_crud_defer_and_persistence(const std::filesystem::path& sandbox) {
    auto worker = std::make_unique<deadline::MockSyncWorker>(
        deadline::SyncInvocationResult{deadline::SyncExitCode::Success, "ok"}
    );
    deadline::DeadlineAppController controller(sandbox, std::move(worker));
    controller.initialize();

    require(deadline::file_exists(sandbox / "config.json"), "bootstrap_creates_config_json");
    require(deadline::file_exists(sandbox / "data" / "local_deadlines.json"),
            "bootstrap_creates_local_deadlines_json");

    const std::string new_id = deadline::generate_local_deadline_id();
    deadline::CreateDeadlineInput create_in;
    create_in.deadline_id = new_id;
    create_in.title = "Finish Block 05 Verification";
    create_in.due_at_epoch_ms = kBaseNowMs + (1800 * 1000);
    create_in.now_epoch_ms = kBaseNowMs;
    create_in.category = "Engineering";
    create_in.priority = deadline::Priority::High;
    controller.create_deadline(create_in);

    const deadline::HudRenderModel panic_model = controller.build_render_model(kBaseNowMs);
    require(panic_model.upcoming_cards.size() == 1, "hud_shows_created_card");
    require(panic_model.requires_high_frequency_render, "panic_card_activates_24fps");
    require(panic_model.target_fps == 24, "panic_target_fps_24");

    // Quick defer +1 day shifts the card out of Panic into Critical/Warning and drops to 1 FPS.
    controller.defer_deadline_by({new_id, deadline::DeferInterval::OneDay, kBaseNowMs + 1000});
    const deadline::HudRenderModel deferred_model = controller.build_render_model(kBaseNowMs + 1000);
    require(!deferred_model.requires_high_frequency_render, "deferred_card_drops_to_1fps");
    require(deferred_model.target_fps == 1, "deferred_target_fps_1");

    // Soft delete -> appears in Trash tab -> Restore -> Restart persistence -> Purge permanently.
    controller.soft_delete_by_id({new_id, kBaseNowMs + 2000});
    require(controller.query_manager_records({deadline::ManagerTab::Active, ""}).empty(),
            "soft_deleted_removed_from_active");
    require(controller.query_manager_records({deadline::ManagerTab::Deleted, ""}).size() == 1,
            "soft_deleted_visible_in_trash");

    controller.restore_by_id({new_id, kBaseNowMs + 3000});
    require(controller.query_manager_records({deadline::ManagerTab::Active, ""}).size() == 1,
            "restored_returns_to_active");

    auto reload_worker = std::make_unique<deadline::MockSyncWorker>();
    deadline::DeadlineAppController reloaded(sandbox, std::move(reload_worker));
    reloaded.initialize();
    require(reloaded.merged_records().size() == 1, "persisted_record_survives_restart");

    reloaded.soft_delete_by_id({new_id, kBaseNowMs + 4000});
    reloaded.purge_local_deleted_by_id(new_id);
    require(reloaded.merged_records().empty(), "purged_local_record_removed_physically");
}

void test_sync_coordinator_reentrancy_and_completion() {
    deadline::SyncCoordinator coordinator(std::make_unique<SlowTestSyncWorker>());
    require(!coordinator.is_running(), "coordinator_idle_initially");

    require(coordinator.try_start(deadline::SyncRunMode::Sync, "config.json"),
            "coordinator_starts_first_run");
    require(!coordinator.try_start(deadline::SyncRunMode::Sync, "config.json"),
            "coordinator_blocks_overlapping_reentrant_run");

    std::optional<deadline::SyncInvocationResult> result;
    for (int attempt = 0; attempt < 50 && !result.has_value(); ++attempt) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        result = coordinator.poll_completion();
    }
    require(result.has_value(), "coordinator_delivers_completion_result");
    require(result->exit_code == deadline::SyncExitCode::Success, "coordinator_reports_success");
    require(!coordinator.is_running(), "coordinator_returns_to_idle");
}

}  // namespace

int main() {
    const ScopedSandbox sandbox("dc2026_block05_host_test");

    test_calendar_conversion_all_day_and_invalid_date_guard();
    test_controller_bootstrap_crud_defer_and_persistence(sandbox.path());
    test_sync_coordinator_reentrancy_and_completion();

    std::cout << "[PASS] Block 05 app controller, datetime guards, and sync coordinator verified.\n";
    return EXIT_SUCCESS;
}