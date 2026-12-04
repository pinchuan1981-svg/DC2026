#pragma once

#include "deadline/block01_contracts.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace deadline {

// ---------------------------------------------------------------------------
// 1. Evaluation & HUD View Data Contracts (Immutable Value Objects)
// ---------------------------------------------------------------------------
struct EvaluationContext {
    std::int64_t now_epoch_ms = 0;
    UrgencyThresholds thresholds{};

    [[nodiscard]] bool operator==(const EvaluationContext&) const = default;
};

struct EvaluatedDeadline {
    DeadlineRecord record;
    std::int64_t remaining_ms = 0;
    std::int64_t remaining_seconds = 0;
    TimeScale time_scale = TimeScale::Months;
    UrgencyLevel urgency_level = UrgencyLevel::Calm;

    [[nodiscard]] bool operator==(const EvaluatedDeadline&) const = default;
};

struct ActiveDeadlinesPartition {
    std::vector<EvaluatedDeadline> overdue_items;
    std::vector<EvaluatedDeadline> upcoming_items;

    [[nodiscard]] bool operator==(const ActiveDeadlinesPartition&) const = default;
};

struct HudDeadlineView {
    std::vector<EvaluatedDeadline> overdue_items;
    std::vector<EvaluatedDeadline> visible_upcoming_items;
    std::size_t hidden_upcoming_count = 0;
    bool requires_high_frequency_render = false;

    [[nodiscard]] bool operator==(const HudDeadlineView&) const = default;
};

// ---------------------------------------------------------------------------
// 2. All-Deadlines Manager Query Contracts
// ---------------------------------------------------------------------------
enum class ManagerTab {
    Active,
    Completed,
    Deleted,
    All
};

struct ManagerFilterQuery {
    ManagerTab tab = ManagerTab::Active;
    std::string keyword;

    [[nodiscard]] bool operator==(const ManagerFilterQuery&) const = default;
};

// ---------------------------------------------------------------------------
// 3. Pure State Transformation Parameter Objects (Monadic / Dyadic Discipline)
// ---------------------------------------------------------------------------
struct CreateDeadlineInput {
    std::string deadline_id;
    std::string title;
    std::int64_t due_at_epoch_ms = 0;
    std::int64_t now_epoch_ms = 0;
    bool is_all_day = false;
    std::string category;
    Priority priority = Priority::Normal;
    std::string source_url;
};

struct EditDeadlineInput {
    std::string deadline_id;
    std::string title;
    std::int64_t due_at_epoch_ms = 0;
    std::int64_t now_epoch_ms = 0;
    bool is_all_day = false;
    std::string category;
    Priority priority = Priority::Normal;
    std::string source_url;
};

struct DeferDeadlineInput {
    std::string deadline_id;
    DeferInterval interval = DeferInterval::OneHour;
    std::int64_t now_epoch_ms = 0;
};

struct StatusTransitionInput {
    std::string deadline_id;
    std::int64_t now_epoch_ms = 0;
};

// ---------------------------------------------------------------------------
// 4. Pure Timing, Classification, Partitioning & Formatting Queries
// ---------------------------------------------------------------------------
[[nodiscard]] std::int64_t compute_remaining_seconds(std::int64_t remaining_ms) noexcept;

[[nodiscard]] UrgencyLevel classify_urgency_level(
    std::int64_t remaining_ms,
    const UrgencyThresholds& thresholds
) noexcept;

[[nodiscard]] TimeScale classify_time_scale(
    std::int64_t remaining_ms,
    const UrgencyThresholds& thresholds
) noexcept;

[[nodiscard]] ActiveDeadlinesPartition evaluate_active_deadlines(
    const std::vector<DeadlineRecord>& records,
    const EvaluationContext& context
);

[[nodiscard]] HudDeadlineView slice_hud_deadlines(
    const ActiveDeadlinesPartition& partition,
    const DisplayConfig& display
);

// Formats deterministic integer-second countdown text; Block 05 appends decorative .xx in Panic.
[[nodiscard]] std::string format_countdown_text(
    const EvaluatedDeadline& item,
    const LocaleStrings& locale
);

[[nodiscard]] std::vector<DeadlineRecord> filter_deadlines_for_manager(
    const std::vector<DeadlineRecord>& records,
    const ManagerFilterQuery& query
);

[[nodiscard]] bool is_deadline_editable(const DeadlineRecord& record) noexcept;

// ---------------------------------------------------------------------------
// 5. Local CRUD, Quick Defer & Tag-Based Lifecycle Pure Transformations
// ---------------------------------------------------------------------------
[[nodiscard]] std::string generate_local_deadline_id();

[[nodiscard]] std::vector<DeadlineRecord> create_local_deadline(
    const std::vector<DeadlineRecord>& records,
    const CreateDeadlineInput& input
);

[[nodiscard]] std::vector<DeadlineRecord> edit_deadline(
    const std::vector<DeadlineRecord>& records,
    const EditDeadlineInput& input
);

[[nodiscard]] std::vector<DeadlineRecord> defer_deadline(
    const std::vector<DeadlineRecord>& records,
    const DeferDeadlineInput& input
);

[[nodiscard]] std::vector<DeadlineRecord> mark_deadline_completed(
    const std::vector<DeadlineRecord>& records,
    const StatusTransitionInput& input
);

[[nodiscard]] std::vector<DeadlineRecord> cancel_deadline(
    const std::vector<DeadlineRecord>& records,
    const StatusTransitionInput& input
);

[[nodiscard]] std::vector<DeadlineRecord> soft_delete_deadline(
    const std::vector<DeadlineRecord>& records,
    const StatusTransitionInput& input
);

[[nodiscard]] std::vector<DeadlineRecord> restore_deadline_to_active(
    const std::vector<DeadlineRecord>& records,
    const StatusTransitionInput& input
);

[[nodiscard]] std::vector<DeadlineRecord> purge_deleted_local_deadline(
    const std::vector<DeadlineRecord>& records,
    std::string_view deadline_id
);

}  // namespace deadline