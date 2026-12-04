#include "deadline/block03_engine.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <iomanip>
#include <random>
#include <sstream>
#include <unordered_set>

namespace deadline {

namespace {

constexpr std::int64_t kSecondsPerMinute = 60;
constexpr std::int64_t kSecondsPerHour = 3600;
constexpr std::int64_t kSecondsPerDay = 86400;
constexpr std::int64_t kSecondsPerWeek = 604800;
constexpr std::int64_t kSecondsPerMonth = 2592000;

[[nodiscard]] int priority_rank(Priority priority) noexcept {
    switch (priority) {
        case Priority::Critical: return 3;
        case Priority::High: return 2;
        case Priority::Normal: return 1;
        case Priority::Low: return 0;
    }
    return 1;
}

void require_positive_epoch_ms(std::int64_t epoch_ms, std::string_view field_name) {
    if (epoch_ms <= 0) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            std::string(field_name) + " must be a positive UTC epoch millisecond timestamp."
        );
    }
}

[[nodiscard]] bool is_record_active_for_countdown(const DeadlineRecord& record) noexcept {
    return record.status == DeadlineStatus::Active &&
           record.sync_state != SyncState::PendingDelete;
}

[[nodiscard]] bool is_record_deleted_in_manager(const DeadlineRecord& record) noexcept {
    return record.status == DeadlineStatus::Deleted ||
           record.sync_state == SyncState::PendingDelete;
}

[[nodiscard]] bool compare_upcoming_order(
    const EvaluatedDeadline& lhs,
    const EvaluatedDeadline& rhs
) noexcept {
    if (lhs.remaining_ms != rhs.remaining_ms) {
        return lhs.remaining_ms < rhs.remaining_ms;
    }
    const int lhs_rank = priority_rank(lhs.record.priority);
    const int rhs_rank = priority_rank(rhs.record.priority);
    if (lhs_rank != rhs_rank) {
        return lhs_rank > rhs_rank;
    }
    return lhs.record.deadline_id < rhs.record.deadline_id;
}

// Overdue drawer puts most recently expired items first (closest to 0s) for immediate recovery.
[[nodiscard]] bool compare_overdue_order(
    const EvaluatedDeadline& lhs,
    const EvaluatedDeadline& rhs
) noexcept {
    if (lhs.remaining_ms != rhs.remaining_ms) {
        return lhs.remaining_ms > rhs.remaining_ms;
    }
    const int lhs_rank = priority_rank(lhs.record.priority);
    const int rhs_rank = priority_rank(rhs.record.priority);
    if (lhs_rank != rhs_rank) {
        return lhs_rank > rhs_rank;
    }
    return lhs.record.deadline_id < rhs.record.deadline_id;
}

[[nodiscard]] bool compare_manager_order(
    const DeadlineRecord& lhs,
    const DeadlineRecord& rhs
) noexcept {
    if (lhs.due_at_epoch_ms != rhs.due_at_epoch_ms) {
        return lhs.due_at_epoch_ms < rhs.due_at_epoch_ms;
    }
    const int lhs_rank = priority_rank(lhs.priority);
    const int rhs_rank = priority_rank(rhs.priority);
    if (lhs_rank != rhs_rank) {
        return lhs_rank > rhs_rank;
    }
    return lhs.deadline_id < rhs.deadline_id;
}

[[nodiscard]] std::string format_hms_duration(std::int64_t total_seconds) {
    const std::int64_t hours = total_seconds / kSecondsPerHour;
    const std::int64_t minutes = (total_seconds % kSecondsPerHour) / kSecondsPerMinute;
    const std::int64_t seconds = total_seconds % kSecondsPerMinute;

    std::ostringstream out;
    out << std::setfill('0')
        << std::setw(2) << hours << ':'
        << std::setw(2) << minutes << ':'
        << std::setw(2) << seconds;
    return out.str();
}

[[nodiscard]] std::string format_coarse_unit(
    std::int64_t positive_seconds,
    std::int64_t unit_seconds,
    const std::string& unit_label
) {
    const std::int64_t count = std::max<std::int64_t>(1, positive_seconds / unit_seconds);
    return std::to_string(count) + " " + unit_label;
}

// Lowercase ASCII letters only so multi-byte UTF-8 characters remain intact during keyword search.
[[nodiscard]] std::string lowercase_ascii(std::string_view text) {
    std::string result;
    result.reserve(text.size());
    for (const char ch : text) {
        if (ch >= 'A' && ch <= 'Z') {
            result.push_back(static_cast<char>(ch - 'A' + 'a'));
        } else {
            result.push_back(ch);
        }
    }
    return result;
}

[[nodiscard]] bool matches_manager_tab(const DeadlineRecord& record, ManagerTab tab) noexcept {
    switch (tab) {
        case ManagerTab::Active:
            return is_record_active_for_countdown(record);
        case ManagerTab::Completed:
            return record.status == DeadlineStatus::Completed &&
                   record.sync_state != SyncState::PendingDelete;
        case ManagerTab::Deleted:
            return is_record_deleted_in_manager(record);
        case ManagerTab::All:
            return true;
    }
    return false;
}

[[nodiscard]] bool matches_keyword(
    const DeadlineRecord& record,
    std::string_view lowered_keyword
) {
    if (lowered_keyword.empty()) {
        return true;
    }
    return lowercase_ascii(record.title).find(lowered_keyword) != std::string::npos ||
           lowercase_ascii(record.category).find(lowered_keyword) != std::string::npos;
}

void validate_unique_records(const std::vector<DeadlineRecord>& records) {
    std::unordered_set<std::string_view> seen_ids;
    seen_ids.reserve(records.size());
    for (const DeadlineRecord& record : records) {
        validate_deadline_record(record);
        if (!seen_ids.insert(record.deadline_id).second) {
            throw ContractViolationError(
                DomainErrorCode::ContractFieldInvalid,
                "Duplicate deadline_id in engine input: '" + record.deadline_id + "'."
            );
        }
    }
}

[[nodiscard]] std::size_t require_record_index(
    const std::vector<DeadlineRecord>& records,
    std::string_view deadline_id
) {
    for (std::size_t index = 0; index < records.size(); ++index) {
        if (records[index].deadline_id == deadline_id) {
            return index;
        }
    }
    throw ContractViolationError(
        DomainErrorCode::ContractFieldInvalid,
        "Deadline record not found for deadline_id: '" + std::string(deadline_id) + "'."
    );
}

[[nodiscard]] SyncState next_sync_state_after_modification(SyncState current) noexcept {
    switch (current) {
        case SyncState::LocalOnly: return SyncState::LocalOnly;
        case SyncState::Synced: return SyncState::Dirty;
        case SyncState::Dirty: return SyncState::Dirty;
        case SyncState::PendingDelete: return SyncState::Dirty;
    }
    return SyncState::LocalOnly;
}

[[nodiscard]] SyncState next_sync_state_after_soft_delete(SyncState current) noexcept {
    return (current == SyncState::LocalOnly) ? SyncState::LocalOnly : SyncState::PendingDelete;
}

[[nodiscard]] std::vector<DeadlineRecord> transition_non_delete_status(
    const std::vector<DeadlineRecord>& records,
    const StatusTransitionInput& input,
    DeadlineStatus target_status
) {
    require_positive_epoch_ms(input.now_epoch_ms, "StatusTransitionInput.now_epoch_ms");
    validate_unique_records(records);

    std::vector<DeadlineRecord> updated = records;
    const std::size_t target_index = require_record_index(updated, input.deadline_id);
    DeadlineRecord& target = updated[target_index];
    target.status = target_status;
    target.updated_at_epoch_ms = input.now_epoch_ms;
    target.sync_state = next_sync_state_after_modification(target.sync_state);
    validate_deadline_record(target);
    return updated;
}

}  // namespace

std::int64_t compute_remaining_seconds(std::int64_t remaining_ms) noexcept {
    if (remaining_ms >= 0) {
        return remaining_ms / constants::kMillisecondsPerSecond;
    }
    // Floor toward negative infinity so any negative millisecond delta maps to <= -1s.
    const std::int64_t quotient = remaining_ms / constants::kMillisecondsPerSecond;
    const std::int64_t remainder = remaining_ms % constants::kMillisecondsPerSecond;
    return (remainder != 0) ? (quotient - 1) : quotient;
}

UrgencyLevel classify_urgency_level(
    std::int64_t remaining_ms,
    const UrgencyThresholds& thresholds
) noexcept {
    if (remaining_ms < 0) {
        return UrgencyLevel::Overdue;
    }

    const std::int64_t remaining_seconds = compute_remaining_seconds(remaining_ms);
    if (remaining_seconds <= thresholds.level_panic) {
        return UrgencyLevel::Panic;
    }
    if (remaining_seconds <= thresholds.level_critical) {
        return UrgencyLevel::Critical;
    }
    if (remaining_seconds <= thresholds.level_warning) {
        return UrgencyLevel::Warning;
    }
    return UrgencyLevel::Calm;
}

TimeScale classify_time_scale(
    std::int64_t remaining_ms,
    const UrgencyThresholds& thresholds
) noexcept {
    if (remaining_ms < 0) {
        return TimeScale::Overdue;
    }

    const std::int64_t remaining_seconds = compute_remaining_seconds(remaining_ms);
    if (remaining_seconds <= thresholds.scale_subsecond_trigger) {
        return TimeScale::SubsecondScramble;
    }
    if (remaining_seconds <= thresholds.scale_day_to_hour) {
        return TimeScale::HoursMinutesSeconds;
    }
    if (remaining_seconds <= thresholds.scale_week_to_day) {
        return TimeScale::Days;
    }
    if (remaining_seconds <= thresholds.scale_month_to_week) {
        return TimeScale::Weeks;
    }
    return TimeScale::Months;
}

ActiveDeadlinesPartition evaluate_active_deadlines(
    const std::vector<DeadlineRecord>& records,
    const EvaluationContext& context
) {
    require_positive_epoch_ms(context.now_epoch_ms, "EvaluationContext.now_epoch_ms");
    validate_urgency_thresholds(context.thresholds);
    validate_unique_records(records);

    ActiveDeadlinesPartition partition;
    for (const DeadlineRecord& record : records) {
        if (!is_record_active_for_countdown(record)) {
            continue;
        }

        const std::int64_t remaining_ms = record.due_at_epoch_ms - context.now_epoch_ms;
        EvaluatedDeadline evaluated;
        evaluated.record = record;
        evaluated.remaining_ms = remaining_ms;
        evaluated.remaining_seconds = compute_remaining_seconds(remaining_ms);
        evaluated.time_scale = classify_time_scale(remaining_ms, context.thresholds);
        evaluated.urgency_level = classify_urgency_level(remaining_ms, context.thresholds);

        if (remaining_ms < 0) {
            partition.overdue_items.push_back(std::move(evaluated));
        } else {
            partition.upcoming_items.push_back(std::move(evaluated));
        }
    }

    std::sort(partition.overdue_items.begin(), partition.overdue_items.end(), compare_overdue_order);
    std::sort(partition.upcoming_items.begin(), partition.upcoming_items.end(), compare_upcoming_order);
    return partition;
}

HudDeadlineView slice_hud_deadlines(
    const ActiveDeadlinesPartition& partition,
    const DisplayConfig& display
) {
    validate_display_config(display);

    HudDeadlineView view;
    if (display.show_overdue) {
        view.overdue_items = partition.overdue_items;
    }

    const std::size_t max_visible = static_cast<std::size_t>(display.max_visible_items);
    const std::size_t visible_count = std::min(partition.upcoming_items.size(), max_visible);
    view.visible_upcoming_items.assign(
        partition.upcoming_items.begin(),
        partition.upcoming_items.begin() + static_cast<std::ptrdiff_t>(visible_count)
    );
    view.hidden_upcoming_count = partition.upcoming_items.size() - visible_count;

    view.requires_high_frequency_render = std::any_of(
        view.visible_upcoming_items.begin(),
        view.visible_upcoming_items.end(),
        [](const EvaluatedDeadline& item) noexcept {
            return item.time_scale == TimeScale::SubsecondScramble;
        }
    );
    return view;
}

std::string format_countdown_text(
    const EvaluatedDeadline& item,
    const LocaleStrings& locale
) {
    switch (item.time_scale) {
        case TimeScale::Months:
            return format_coarse_unit(item.remaining_seconds, kSecondsPerMonth, locale.unit_month);
        case TimeScale::Weeks:
            return format_coarse_unit(item.remaining_seconds, kSecondsPerWeek, locale.unit_week);
        case TimeScale::Days:
            return format_coarse_unit(item.remaining_seconds, kSecondsPerDay, locale.unit_day);
        case TimeScale::HoursMinutesSeconds:
        case TimeScale::SubsecondScramble:
            return format_hms_duration(std::max<std::int64_t>(0, item.remaining_seconds));
        case TimeScale::Overdue: {
            const std::int64_t elapsed_seconds =
                std::max<std::int64_t>(1, -item.remaining_seconds);
            if (elapsed_seconds >= kSecondsPerMonth) {
                return "-" + format_coarse_unit(elapsed_seconds, kSecondsPerMonth, locale.unit_month);
            }
            if (elapsed_seconds >= kSecondsPerWeek) {
                return "-" + format_coarse_unit(elapsed_seconds, kSecondsPerWeek, locale.unit_week);
            }
            if (elapsed_seconds >= kSecondsPerDay) {
                return "-" + format_coarse_unit(elapsed_seconds, kSecondsPerDay, locale.unit_day);
            }
            return "-" + format_hms_duration(elapsed_seconds);
        }
    }
    return "00:00:00";
}

std::vector<DeadlineRecord> filter_deadlines_for_manager(
    const std::vector<DeadlineRecord>& records,
    const ManagerFilterQuery& query
) {
    validate_unique_records(records);

    const std::string lowered_keyword = lowercase_ascii(query.keyword);
    std::vector<DeadlineRecord> filtered;
    filtered.reserve(records.size());

    for (const DeadlineRecord& record : records) {
        if (matches_manager_tab(record, query.tab) && matches_keyword(record, lowered_keyword)) {
            filtered.push_back(record);
        }
    }

    std::sort(filtered.begin(), filtered.end(), compare_manager_order);
    return filtered;
}

bool is_deadline_editable(const DeadlineRecord& record) noexcept {
    return record.source_provider == SourceProvider::Manual ||
           record.sync_state == SyncState::LocalOnly;
}

std::string generate_local_deadline_id() {
    std::random_device rd;
    std::mt19937_64 generator(
        (static_cast<std::uint64_t>(rd()) << 32) ^ static_cast<std::uint64_t>(rd())
    );
    std::uniform_int_distribution<unsigned int> byte_dist(0U, 255U);

    std::array<std::uint8_t, 16> bytes{};
    for (std::uint8_t& byte : bytes) {
        byte = static_cast<std::uint8_t>(byte_dist(generator));
    }
    // Apply RFC 4122 UUIDv4 version and variant bits.
    bytes[6] = static_cast<std::uint8_t>((bytes[6] & 0x0FU) | 0x40U);
    bytes[8] = static_cast<std::uint8_t>((bytes[8] & 0x3FU) | 0x80U);

    std::ostringstream out;
    out << "local:" << std::hex << std::nouppercase << std::setfill('0');
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) {
            out << '-';
        }
        out << std::setw(2) << static_cast<unsigned int>(bytes[i]);
    }
    return out.str();
}

std::vector<DeadlineRecord> create_local_deadline(
    const std::vector<DeadlineRecord>& records,
    const CreateDeadlineInput& input
) {
    require_positive_epoch_ms(input.now_epoch_ms, "CreateDeadlineInput.now_epoch_ms");
    validate_unique_records(records);

    for (const DeadlineRecord& existing : records) {
        if (existing.deadline_id == input.deadline_id) {
            throw ContractViolationError(
                DomainErrorCode::ContractFieldInvalid,
                "Cannot create local deadline with duplicate deadline_id: '" +
                    input.deadline_id + "'."
            );
        }
    }

    DeadlineRecord created;
    created.deadline_id = input.deadline_id;
    created.remote_id.clear();
    created.title = input.title;
    created.due_at_epoch_ms = input.due_at_epoch_ms;
    created.updated_at_epoch_ms = input.now_epoch_ms;
    created.is_all_day = input.is_all_day;
    created.source_provider = SourceProvider::Manual;
    created.category = input.category;
    created.priority = input.priority;
    created.status = DeadlineStatus::Active;
    created.sync_state = SyncState::LocalOnly;
    created.source_url = input.source_url;
    validate_deadline_record(created);

    std::vector<DeadlineRecord> updated = records;
    updated.push_back(std::move(created));
    return updated;
}

std::vector<DeadlineRecord> edit_deadline(
    const std::vector<DeadlineRecord>& records,
    const EditDeadlineInput& input
) {
    require_positive_epoch_ms(input.now_epoch_ms, "EditDeadlineInput.now_epoch_ms");
    validate_unique_records(records);

    std::vector<DeadlineRecord> updated = records;
    const std::size_t target_index = require_record_index(updated, input.deadline_id);
    DeadlineRecord& target = updated[target_index];

    target.title = input.title;
    target.due_at_epoch_ms = input.due_at_epoch_ms;
    target.updated_at_epoch_ms = input.now_epoch_ms;
    target.is_all_day = input.is_all_day;
    target.category = input.category;
    target.priority = input.priority;
    target.source_url = input.source_url;
    target.sync_state = next_sync_state_after_modification(target.sync_state);
    validate_deadline_record(target);
    return updated;
}

std::vector<DeadlineRecord> defer_deadline(
    const std::vector<DeadlineRecord>& records,
    const DeferDeadlineInput& input
) {
    require_positive_epoch_ms(input.now_epoch_ms, "DeferDeadlineInput.now_epoch_ms");
    validate_unique_records(records);

    std::vector<DeadlineRecord> updated = records;
    const std::size_t target_index = require_record_index(updated, input.deadline_id);
    DeadlineRecord& target = updated[target_index];

    if (!is_record_active_for_countdown(target)) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "Only active deadlines can be deferred: '" + input.deadline_id + "'."
        );
    }

    const std::int64_t delta_ms = defer_interval_ms(input.interval);
    // Overdue items defer relative to current time so they immediately return to upcoming cards.
    const std::int64_t base_epoch_ms =
        (target.due_at_epoch_ms < input.now_epoch_ms) ? input.now_epoch_ms : target.due_at_epoch_ms;
    target.due_at_epoch_ms = base_epoch_ms + delta_ms;
    target.updated_at_epoch_ms = input.now_epoch_ms;
    target.sync_state = next_sync_state_after_modification(target.sync_state);
    validate_deadline_record(target);
    return updated;
}

std::vector<DeadlineRecord> mark_deadline_completed(
    const std::vector<DeadlineRecord>& records,
    const StatusTransitionInput& input
) {
    return transition_non_delete_status(records, input, DeadlineStatus::Completed);
}

std::vector<DeadlineRecord> cancel_deadline(
    const std::vector<DeadlineRecord>& records,
    const StatusTransitionInput& input
) {
    return transition_non_delete_status(records, input, DeadlineStatus::Cancelled);
}

std::vector<DeadlineRecord> soft_delete_deadline(
    const std::vector<DeadlineRecord>& records,
    const StatusTransitionInput& input
) {
    require_positive_epoch_ms(input.now_epoch_ms, "StatusTransitionInput.now_epoch_ms");
    validate_unique_records(records);

    std::vector<DeadlineRecord> updated = records;
    const std::size_t target_index = require_record_index(updated, input.deadline_id);
    DeadlineRecord& target = updated[target_index];

    target.status = DeadlineStatus::Deleted;
    target.updated_at_epoch_ms = input.now_epoch_ms;
    target.sync_state = next_sync_state_after_soft_delete(target.sync_state);
    validate_deadline_record(target);
    return updated;
}

std::vector<DeadlineRecord> restore_deadline_to_active(
    const std::vector<DeadlineRecord>& records,
    const StatusTransitionInput& input
) {
    return transition_non_delete_status(records, input, DeadlineStatus::Active);
}

std::vector<DeadlineRecord> purge_deleted_local_deadline(
    const std::vector<DeadlineRecord>& records,
    std::string_view deadline_id
) {
    validate_unique_records(records);
    const std::size_t target_index = require_record_index(records, deadline_id);
    const DeadlineRecord& target = records[target_index];

    if (target.status != DeadlineStatus::Deleted) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "Cannot physically purge a deadline that is not in Deleted status."
        );
    }

    if (target.sync_state != SyncState::LocalOnly || !target.remote_id.empty()) {
        throw ContractViolationError(
            DomainErrorCode::ContractFieldInvalid,
            "Cannot physically purge a cloud-bound deadline prior to remote deletion."
        );
    }

    std::vector<DeadlineRecord> updated = records;
    updated.erase(updated.begin() + static_cast<std::ptrdiff_t>(target_index));
    return updated;
}

}  // namespace deadline