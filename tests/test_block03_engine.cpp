#include "deadline/block02_storage.hpp"
#include "deadline/block03_engine.hpp"

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

namespace {

constexpr std::int64_t kBaseNowMs = 1796284800000;
constexpr std::int64_t kSecMs = 1000;
constexpr std::int64_t kHourMs = 3600 * kSecMs;
constexpr std::int64_t kDayMs = 86400 * kSecMs;
constexpr std::int64_t kWeekMs = 604800 * kSecMs;
constexpr std::int64_t kMonthMs = 2592000 * kSecMs;

void require(bool condition, const char* check_name) {
    if (!condition) {
        std::cerr << "[FAIL] " << check_name << '\n';
        std::exit(EXIT_FAILURE);
    }
}

deadline::DeadlineRecord make_sample_record(
    std::string id,
    std::string title,
    std::int64_t due_ms,
    deadline::Priority priority = deadline::Priority::Normal
) {
    deadline::DeadlineRecord record;
    record.deadline_id = std::move(id);
    record.title = std::move(title);
    record.due_at_epoch_ms = due_ms;
    record.updated_at_epoch_ms = kBaseNowMs;
    record.priority = priority;
    record.source_provider = deadline::SourceProvider::Manual;
    record.status = deadline::DeadlineStatus::Active;
    record.sync_state = deadline::SyncState::LocalOnly;
    return record;
}

void test_remaining_seconds_floor_and_thresholds() {
    require(deadline::compute_remaining_seconds(1000) == 1, "remaining_1000ms_is_1s");
    require(deadline::compute_remaining_seconds(999) == 0, "remaining_999ms_is_0s");
    require(deadline::compute_remaining_seconds(0) == 0, "remaining_0ms_is_0s");
    require(deadline::compute_remaining_seconds(-1) == -1, "remaining_neg1ms_floors_to_neg1s");
    require(deadline::compute_remaining_seconds(-1000) == -1, "remaining_neg1000ms_is_neg1s");
    require(deadline::compute_remaining_seconds(-1001) == -2, "remaining_neg1001ms_floors_to_neg2s");

    const deadline::UrgencyThresholds t{};

    require(deadline::classify_urgency_level(-1, t) == deadline::UrgencyLevel::Overdue, "urgency_overdue");
    require(deadline::classify_time_scale(-1, t) == deadline::TimeScale::Overdue, "scale_overdue");

    require(deadline::classify_urgency_level(0, t) == deadline::UrgencyLevel::Panic, "urgency_panic_zero");
    require(deadline::classify_urgency_level(kHourMs, t) == deadline::UrgencyLevel::Panic, "urgency_panic_1h");
    require(deadline::classify_time_scale(kHourMs, t) == deadline::TimeScale::SubsecondScramble,
            "scale_scramble_at_1h");

    // Critical (<= 24h, > 1h) must stay integer-second HMS without subsecond scramble.
    require(deadline::classify_urgency_level(kHourMs + kSecMs, t) == deadline::UrgencyLevel::Critical,
            "urgency_critical_lower");
    require(deadline::classify_urgency_level(kDayMs, t) == deadline::UrgencyLevel::Critical,
            "urgency_critical_24h");
    require(deadline::classify_time_scale(kHourMs + kSecMs, t) ==
                deadline::TimeScale::HoursMinutesSeconds,
            "scale_critical_no_scramble");
    require(deadline::classify_time_scale(kDayMs, t) == deadline::TimeScale::HoursMinutesSeconds,
            "scale_hms_at_24h");

    require(deadline::classify_urgency_level(kDayMs + kSecMs, t) == deadline::UrgencyLevel::Warning,
            "urgency_warning_lower");
    require(deadline::classify_urgency_level(kWeekMs, t) == deadline::UrgencyLevel::Warning,
            "urgency_warning_1w");
    require(deadline::classify_time_scale(kWeekMs, t) == deadline::TimeScale::Days, "scale_days_at_1w");

    require(deadline::classify_urgency_level(kWeekMs + kSecMs, t) == deadline::UrgencyLevel::Calm,
            "urgency_calm_over_1w");
    require(deadline::classify_time_scale(kWeekMs + kSecMs, t) == deadline::TimeScale::Weeks,
            "scale_weeks_over_1w");
    require(deadline::classify_time_scale(kMonthMs + kSecMs, t) == deadline::TimeScale::Months,
            "scale_months_over_30d");
}

void test_partition_sorting_hud_slicing_and_adaptive_fps() {
    std::vector<deadline::DeadlineRecord> items;
    items.push_back(make_sample_record("local:overdue_old", "Old Overdue", kBaseNowMs - (5 * kDayMs)));
    items.push_back(make_sample_record("local:overdue_recent", "Recent Overdue", kBaseNowMs - (3 * kHourMs)));
    items.push_back(make_sample_record("local:tie_low", "Tie Low", kBaseNowMs + (2 * kHourMs), deadline::Priority::Low));
    items.push_back(make_sample_record("local:tie_high", "Tie High", kBaseNowMs + (2 * kHourMs), deadline::Priority::High));
    items.push_back(make_sample_record("local:panic", "Panic Task", kBaseNowMs + (1800 * kSecMs), deadline::Priority::Normal));
    items.push_back(make_sample_record("local:far", "Far Task", kBaseNowMs + (2 * kMonthMs)));

    deadline::DeadlineRecord completed = make_sample_record("local:done", "Completed", kBaseNowMs + kHourMs);
    completed.status = deadline::DeadlineStatus::Completed;
    items.push_back(completed);

    deadline::DeadlineRecord deleted = make_sample_record("local:trash", "Deleted", kBaseNowMs + kHourMs);
    deleted.status = deadline::DeadlineStatus::Deleted;
    items.push_back(deleted);

    const deadline::EvaluationContext context{kBaseNowMs, deadline::UrgencyThresholds{}};
    const deadline::ActiveDeadlinesPartition partition =
        deadline::evaluate_active_deadlines(items, context);

    require(partition.overdue_items.size() == 2, "partition_two_overdue");
    require(partition.overdue_items[0].record.deadline_id == "local:overdue_recent",
            "overdue_sorted_most_recent_first");
    require(partition.overdue_items[1].record.deadline_id == "local:overdue_old",
            "overdue_sorted_older_second");

    require(partition.upcoming_items.size() == 4, "partition_four_upcoming_active_only");
    require(partition.upcoming_items[0].record.deadline_id == "local:panic", "upcoming_soonest_first");
    require(partition.upcoming_items[1].record.deadline_id == "local:tie_high", "upcoming_priority_tiebreak");
    require(partition.upcoming_items[2].record.deadline_id == "local:tie_low", "upcoming_priority_lower_second");
    require(partition.upcoming_items[3].record.deadline_id == "local:far", "upcoming_farthest_last");

    deadline::DisplayConfig display = deadline::make_default_app_config().display;
    display.max_visible_items = 2;
    display.show_overdue = true;

    const deadline::HudDeadlineView hud = deadline::slice_hud_deadlines(partition, display);
    require(hud.overdue_items.size() == 2, "hud_overdue_not_truncated_by_upcoming_limit");
    require(hud.visible_upcoming_items.size() == 2, "hud_upcoming_truncated_to_limit");
    require(hud.hidden_upcoming_count == 2, "hud_hidden_upcoming_count_accurate");
    require(hud.requires_high_frequency_render, "hud_requires_24fps_when_panic_visible");

    // Disable show_overdue and verify overdue drawer clears while upcoming stays intact.
    display.show_overdue = false;
    const deadline::HudDeadlineView hidden_overdue = deadline::slice_hud_deadlines(partition, display);
    require(hidden_overdue.overdue_items.empty(), "hud_hides_overdue_when_disabled");

    // Cross-sleep jump forward by 3 hours: panic & tie tasks become overdue, only far task stays upcoming -> 1 FPS.
    const deadline::EvaluationContext after_sleep{kBaseNowMs + (3 * kHourMs), deadline::UrgencyThresholds{}};
    const deadline::ActiveDeadlinesPartition slept_partition =
        deadline::evaluate_active_deadlines(items, after_sleep);
    const deadline::HudDeadlineView slept_hud = deadline::slice_hud_deadlines(slept_partition, display);
    require(slept_partition.overdue_items.size() == 5, "cross_sleep_moves_expired_to_overdue");
    require(slept_hud.visible_upcoming_items.size() == 1, "cross_sleep_leaves_far_upcoming");
    require(!slept_hud.requires_high_frequency_render, "hud_drops_to_1fps_without_panic");
}

void test_countdown_formatting_with_external_locale() {
    const deadline::LocaleStrings en = deadline::make_default_locale_strings();
    const deadline::LocaleStrings zh = deadline::load_locale_strings(
        deadline::utf8_to_path(deadline::constants::kDefaultLocaleFile)
    );
    const deadline::EvaluationContext context{kBaseNowMs, deadline::UrgencyThresholds{}};

    std::vector<deadline::DeadlineRecord> samples = {
        make_sample_record("local:m", "Months", kBaseNowMs + (2 * kMonthMs) + (5 * kDayMs)),
        make_sample_record("local:w", "Weeks", kBaseNowMs + (2 * kWeekMs) + kDayMs),
        make_sample_record("local:d", "Days", kBaseNowMs + (3 * kDayMs) + kHourMs),
        make_sample_record("local:hms", "HMS", kBaseNowMs + (14 * kHourMs) + (20 * 60 * kSecMs) + (5 * kSecMs)),
        make_sample_record("local:p", "Panic", kBaseNowMs + (42 * 60 * kSecMs) + (18 * kSecMs) + 750),
        make_sample_record("local:oh", "OverdueH", kBaseNowMs - (3 * kHourMs) - (5 * kSecMs)),
        make_sample_record("local:od", "OverdueD", kBaseNowMs - (2 * kDayMs) - kHourMs)
    };

    const deadline::ActiveDeadlinesPartition part = deadline::evaluate_active_deadlines(samples, context);
    require(deadline::format_countdown_text(part.upcoming_items[0], en) == "00:42:18",
            "panic_base_hms_deterministic_without_subsecond");
    require(deadline::format_countdown_text(part.upcoming_items[1], en) == "14:20:05",
            "critical_hms_exact");
    require(deadline::format_countdown_text(part.upcoming_items[2], en) == "3 d",
            "warning_days_en");
    require(deadline::format_countdown_text(part.upcoming_items[3], en) == "2 wk",
            "calm_weeks_en");
    require(deadline::format_countdown_text(part.upcoming_items[4], en) == "2 mo",
            "calm_months_en");

    require(deadline::format_countdown_text(part.overdue_items[0], en) == "-03:00:05",
            "overdue_under_24h_uses_negative_hms");
    require(deadline::format_countdown_text(part.overdue_items[1], en) == "-2 d",
            "overdue_days_en");

    // Verify zh_TW locale units flow cleanly without hardcoded Chinese in C++.
    require(deadline::format_countdown_text(part.upcoming_items[2], zh) == "3 " + zh.unit_day,
            "warning_days_uses_zh_locale_unit");
    require(deadline::format_countdown_text(part.overdue_items[1], zh) == "-2 " + zh.unit_day,
            "overdue_days_uses_zh_locale_unit");
}

void test_local_crud_defer_and_soft_delete_restore_lifecycle() {
    const std::string generated_id = deadline::generate_local_deadline_id();
    require(generated_id.rfind("local:", 0) == 0 && generated_id.size() == 42,
            "generated_local_id_matches_uuidv4_prefix_and_length");

    std::vector<deadline::DeadlineRecord> store;

    deadline::CreateDeadlineInput create_input;
    create_input.deadline_id = generated_id;
    create_input.title = "OS Project";
    create_input.due_at_epoch_ms = kBaseNowMs + kHourMs;
    create_input.now_epoch_ms = kBaseNowMs;
    create_input.category = "Course";
    create_input.priority = deadline::Priority::High;

    const std::vector<deadline::DeadlineRecord> after_create =
        deadline::create_local_deadline(store, create_input);
    require(store.empty(), "create_is_pure_no_input_mutation");
    require(after_create.size() == 1, "created_one_local_record");
    require(deadline::is_deadline_editable(after_create[0]), "local_record_is_editable");

    // Edit title & priority.
    deadline::EditDeadlineInput edit_input;
    edit_input.deadline_id = generated_id;
    edit_input.title = "OS Final Project";
    edit_input.due_at_epoch_ms = kBaseNowMs + kHourMs;
    edit_input.now_epoch_ms = kBaseNowMs + 5000;
    edit_input.category = "Course";
    edit_input.priority = deadline::Priority::Critical;
    const std::vector<deadline::DeadlineRecord> after_edit =
        deadline::edit_deadline(after_create, edit_input);
    require(after_edit[0].title == "OS Final Project", "edit_updates_title");
    require(after_edit[0].priority == deadline::Priority::Critical, "edit_updates_priority");
    require(after_edit[0].sync_state == deadline::SyncState::LocalOnly, "local_stays_local_only");

    // Quick defer on upcoming item: adds directly to existing due_at_epoch_ms.
    const std::vector<deadline::DeadlineRecord> deferred_upcoming =
        deadline::defer_deadline(after_edit, {generated_id, deadline::DeferInterval::OneDay, kBaseNowMs + 10000});
    require(deferred_upcoming[0].due_at_epoch_ms == (kBaseNowMs + kHourMs + kDayMs),
            "defer_upcoming_adds_to_due_time");

    // Quick defer on overdue item: resets relative to now_epoch_ms so it exits Overdue immediately.
    const std::int64_t overdue_now = deferred_upcoming[0].due_at_epoch_ms + (5 * kHourMs);
    const std::vector<deadline::DeadlineRecord> deferred_overdue =
        deadline::defer_deadline(deferred_upcoming, {generated_id, deadline::DeferInterval::OneWeek, overdue_now});
    require(deferred_overdue[0].due_at_epoch_ms == (overdue_now + kWeekMs),
            "defer_overdue_resets_from_now");

    // Mark completed -> Restore -> Soft delete -> Purge.
    const std::vector<deadline::DeadlineRecord> completed =
        deadline::mark_deadline_completed(deferred_overdue, {generated_id, overdue_now + 1000});
    require(completed[0].status == deadline::DeadlineStatus::Completed, "mark_completed_sets_tag");

    const std::vector<deadline::DeadlineRecord> restored =
        deadline::restore_deadline_to_active(completed, {generated_id, overdue_now + 2000});
    require(restored[0].status == deadline::DeadlineStatus::Active, "restore_returns_to_active");

    bool threw_purge_active = false;
    try {
        static_cast<void>(deadline::purge_deleted_local_deadline(restored, generated_id));
    } catch (const deadline::ContractViolationError&) {
        threw_purge_active = true;
    }
    require(threw_purge_active, "cannot_purge_non_deleted_record");

    const std::vector<deadline::DeadlineRecord> soft_deleted =
        deadline::soft_delete_deadline(restored, {generated_id, overdue_now + 3000});
    require(soft_deleted[0].status == deadline::DeadlineStatus::Deleted, "soft_delete_sets_tag");
    require(soft_deleted[0].sync_state == deadline::SyncState::LocalOnly, "local_soft_delete_stays_local");

    const std::vector<deadline::DeadlineRecord> purged =
        deadline::purge_deleted_local_deadline(soft_deleted, generated_id);
    require(purged.empty(), "purge_removes_deleted_local_record");
}

void test_cloud_transitions_and_manager_filtering() {
    deadline::DeadlineRecord cloud = make_sample_record(
        "gcal:primary:evt_1", "Team Sync Review", kBaseNowMs + kDayMs
    );
    cloud.remote_id = "gcal:primary:evt_1";
    cloud.source_provider = deadline::SourceProvider::GoogleCalendar;
    cloud.category = "Work";
    cloud.sync_state = deadline::SyncState::Synced;
    require(!deadline::is_deadline_editable(cloud), "synced_cloud_record_defaults_readonly");

    const std::vector<deadline::DeadlineRecord> cloud_deleted =
        deadline::soft_delete_deadline({cloud}, {"gcal:primary:evt_1", kBaseNowMs + 1000});
    require(cloud_deleted[0].status == deadline::DeadlineStatus::Deleted, "cloud_soft_delete_status");
    require(cloud_deleted[0].sync_state == deadline::SyncState::PendingDelete,
            "cloud_soft_delete_marks_pending_delete");

    bool threw_purge_cloud = false;
    try {
        static_cast<void>(deadline::purge_deleted_local_deadline(cloud_deleted, "gcal:primary:evt_1"));
    } catch (const deadline::ContractViolationError&) {
        threw_purge_cloud = true;
    }
    require(threw_purge_cloud, "cannot_purge_cloud_bound_record");

    const std::vector<deadline::DeadlineRecord> cloud_restored =
        deadline::restore_deadline_to_active(cloud_deleted, {"gcal:primary:evt_1", kBaseNowMs + 2000});
    require(cloud_restored[0].sync_state == deadline::SyncState::Dirty,
            "restored_cloud_record_marks_dirty");

    // Manager filtering across tabs and case-insensitive keyword search.
    deadline::DeadlineRecord local_done = make_sample_record("local:done", "Alpha Report", kBaseNowMs + kHourMs);
    local_done.status = deadline::DeadlineStatus::Completed;
    local_done.category = "Finance";

    const std::vector<deadline::DeadlineRecord> all_records = {
        cloud_restored[0], local_done, cloud_deleted[0]
    };
    // Avoid duplicate IDs for manager test by giving deleted item a distinct ID.
    deadline::DeadlineRecord trashed = make_sample_record("local:trashed", "Old Draft", kBaseNowMs + (2 * kDayMs));
    trashed.status = deadline::DeadlineStatus::Deleted;
    const std::vector<deadline::DeadlineRecord> manager_pool = {
        cloud_restored[0], local_done, trashed
    };

    const auto active_tab = deadline::filter_deadlines_for_manager(
        manager_pool, {deadline::ManagerTab::Active, ""}
    );
    require(active_tab.size() == 1 && active_tab[0].deadline_id == "gcal:primary:evt_1",
            "manager_active_tab");

    const auto completed_tab = deadline::filter_deadlines_for_manager(
        manager_pool, {deadline::ManagerTab::Completed, "alpha"}
    );
    require(completed_tab.size() == 1 && completed_tab[0].deadline_id == "local:done",
            "manager_completed_tab_case_insensitive_search");

    const auto deleted_tab = deadline::filter_deadlines_for_manager(
        manager_pool, {deadline::ManagerTab::Deleted, ""}
    );
    require(deleted_tab.size() == 1 && deleted_tab[0].deadline_id == "local:trashed",
            "manager_deleted_tab");

    const auto all_tab = deadline::filter_deadlines_for_manager(
        manager_pool, {deadline::ManagerTab::All, "work"}
    );
    require(all_tab.size() == 1 && all_tab[0].deadline_id == "gcal:primary:evt_1",
            "manager_all_tab_category_search");
}

void test_fail_fast_guards() {
    bool threw_zero_now = false;
    try {
        static_cast<void>(deadline::evaluate_active_deadlines({}, {0, deadline::UrgencyThresholds{}}));
    } catch (const deadline::ContractViolationError&) {
        threw_zero_now = true;
    }
    require(threw_zero_now, "zero_now_epoch_ms_throws");

    bool threw_missing_id = false;
    try {
        static_cast<void>(deadline::defer_deadline(
            {}, {"local:nonexistent", deadline::DeferInterval::OneHour, kBaseNowMs}
        ));
    } catch (const deadline::ContractViolationError&) {
        threw_missing_id = true;
    }
    require(threw_missing_id, "missing_id_on_defer_throws");
}

}  // namespace

int main() {
    test_remaining_seconds_floor_and_thresholds();
    test_partition_sorting_hud_slicing_and_adaptive_fps();
    test_countdown_formatting_with_external_locale();
    test_local_crud_defer_and_soft_delete_restore_lifecycle();
    test_cloud_transitions_and_manager_filtering();
    test_fail_fast_guards();

    std::cout << "[PASS] Block 03 pure engine, sorting, formatting, and CRUD lifecycle verified.\n";
    return EXIT_SUCCESS;
}