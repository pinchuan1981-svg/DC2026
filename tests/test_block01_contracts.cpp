#include "deadline/block01_contracts.hpp"

#include <cstdlib>
#include <iostream>
#include <limits>

namespace {

void require(bool condition, const char* check_name) {
    if (!condition) {
        std::cerr << "[FAIL] " << check_name << '\n';
        std::exit(EXIT_FAILURE);
    }
}

void test_default_config_matches_v1_baseline() {
    const deadline::AppConfig config = deadline::make_default_app_config();
    deadline::validate_app_config(config);

    require(!config.sync.enabled, "default_sync_disabled");
    require(!config.sync.auto_sync, "default_auto_sync_disabled");
    require(config.sync.worker_mode == deadline::WorkerMode::Mock, "default_worker_mode_is_mock");
    require(config.paths.local_deadlines_file == "data/local_deadlines.json", "default_local_deadlines_path");
    require(config.paths.pending_ops_file == "data/pending_ops.json", "default_pending_ops_path");

    require(!config.display.overdue_expanded_default, "default_overdue_drawer_collapsed");
    require(config.display.subsecond_scramble_fps == 24, "default_scramble_fps_is_24");
    require(config.display.stepped_opacity.calm.background_alpha == 0.08f, "default_calm_bg_alpha");
    require(config.display.stepped_opacity.calm.text_alpha == 0.35f, "default_calm_text_alpha");
    require(config.display.stepped_opacity.overdue.background_alpha == 0.95f, "default_overdue_bg_alpha");
    require(config.display.stepped_opacity.overdue.text_alpha == 1.00f, "default_overdue_text_alpha");

    require(config.urgency_thresholds_seconds.level_warning == 604800, "default_warning_is_one_week");
    require(config.urgency_thresholds_seconds.level_critical == 86400, "default_critical_is_24_hours");
    require(config.urgency_thresholds_seconds.level_panic == 3600, "default_panic_is_one_hour");
    require(config.urgency_thresholds_seconds.scale_subsecond_trigger == 3600, "default_scramble_trigger_is_one_hour");
}

void test_stepped_opacity_bounds_and_nan_guard() {
    deadline::AppConfig valid_zero = deadline::make_default_app_config();
    valid_zero.display.stepped_opacity.calm.background_alpha = 0.00f;
    deadline::validate_app_config(valid_zero);

    deadline::AppConfig negative_opacity = deadline::make_default_app_config();
    negative_opacity.display.stepped_opacity.calm.background_alpha = -0.01f;
    bool threw_on_negative = false;
    try {
        deadline::validate_app_config(negative_opacity);
    } catch (const deadline::ConfigValidationError&) {
        threw_on_negative = true;
    }
    require(threw_on_negative, "negative_opacity_fails_fast");

    deadline::AppConfig nan_opacity = deadline::make_default_app_config();
    nan_opacity.display.stepped_opacity.warning.text_alpha =
        std::numeric_limits<float>::quiet_NaN();
    bool threw_on_nan = false;
    try {
        deadline::validate_app_config(nan_opacity);
    } catch (const deadline::ConfigValidationError&) {
        threw_on_nan = true;
    }
    require(threw_on_nan, "nan_opacity_fails_fast");
}

void test_invalid_thresholds_and_paths_fail_fast() {
    deadline::AppConfig non_descending_urgency = deadline::make_default_app_config();
    non_descending_urgency.urgency_thresholds_seconds.level_critical =
        non_descending_urgency.urgency_thresholds_seconds.level_warning;
    bool threw_urgency = false;
    try {
        deadline::validate_app_config(non_descending_urgency);
    } catch (const deadline::ConfigValidationError& err) {
        threw_urgency = (err.error_code() == deadline::DomainErrorCode::ConfigConstraintViolated);
    }
    require(threw_urgency, "non_descending_urgency_throws");

    deadline::AppConfig overlapping_scale = deadline::make_default_app_config();
    overlapping_scale.urgency_thresholds_seconds.scale_subsecond_trigger =
        overlapping_scale.urgency_thresholds_seconds.scale_day_to_hour;
    bool threw_scale = false;
    try {
        deadline::validate_app_config(overlapping_scale);
    } catch (const deadline::ConfigValidationError&) {
        threw_scale = true;
    }
    require(threw_scale, "overlapping_scale_throws");

    deadline::AppConfig blank_path = deadline::make_default_app_config();
    blank_path.paths.local_deadlines_file = "   ";
    bool threw_path = false;
    try {
        deadline::validate_app_config(blank_path);
    } catch (const deadline::ConfigValidationError&) {
        threw_path = true;
    }
    require(threw_path, "blank_local_deadlines_path_throws");

    deadline::AppConfig negative_spacing = deadline::make_default_app_config();
    negative_spacing.display.card_spacing_px = -1.0f;
    bool threw_spacing = false;
    try {
        deadline::validate_app_config(negative_spacing);
    } catch (const deadline::ConfigValidationError&) {
        threw_spacing = true;
    }
    require(threw_spacing, "negative_card_spacing_throws");
}

void test_deadline_record_contract_guard() {
    deadline::DeadlineRecord valid_record;
    valid_record.deadline_id = "local:00000000-0000-4000-8000-000000000001";
    valid_record.title = "Submit OS Project Report";
    valid_record.due_at_epoch_ms = 1796918399000;
    valid_record.updated_at_epoch_ms = 1796284800000;
    deadline::validate_deadline_record(valid_record);

    deadline::DeadlineRecord blank_title = valid_record;
    blank_title.title = "   \t  ";
    bool threw_blank_title = false;
    try {
        deadline::validate_deadline_record(blank_title);
    } catch (const deadline::ContractViolationError& err) {
        threw_blank_title = (err.error_code() == deadline::DomainErrorCode::ContractFieldInvalid);
    }
    require(threw_blank_title, "blank_record_title_throws_contract_violation");
}

void test_enum_roundtrips_and_visual_mappings() {
    require(deadline::parse_deadline_status("deleted") == deadline::DeadlineStatus::Deleted,
            "parse_deadline_status_deleted");
    require(deadline::to_string(deadline::DeadlineStatus::Deleted) == "deleted",
            "deadline_status_deleted_to_string");

    require(deadline::parse_sync_state("local_only") == deadline::SyncState::LocalOnly,
            "parse_sync_state_local_only");
    require(deadline::parse_sync_state("pending_delete") == deadline::SyncState::PendingDelete,
            "parse_sync_state_pending_delete");
    require(!deadline::parse_sync_state("unknown").has_value(),
            "parse_sync_state_invalid");
    require(deadline::to_string(deadline::SyncState::Dirty) == "dirty",
            "sync_state_dirty_to_string");

    require(deadline::defer_interval_ms(deadline::DeferInterval::OneHour) == 3600000,
            "defer_one_hour_ms");
    require(deadline::defer_interval_ms(deadline::DeferInterval::OneDay) == 86400000,
            "defer_one_day_ms");
    require(deadline::defer_interval_ms(deadline::DeferInterval::OneWeek) == 604800000,
            "defer_one_week_ms");

    require(deadline::card_background_color_for_urgency(deadline::UrgencyLevel::Overdue) ==
                deadline::palette::kOverdueCardBgColor,
            "overdue_card_is_pure_white");

    const deadline::SteppedOpacityConfig opacity{};
    require(deadline::tier_opacity_for_urgency(opacity, deadline::UrgencyLevel::Panic) ==
                opacity.panic,
            "panic_stepped_opacity_mapping");
}

}  // namespace

int main() {
    test_default_config_matches_v1_baseline();
    test_stepped_opacity_bounds_and_nan_guard();
    test_invalid_thresholds_and_paths_fail_fast();
    test_deadline_record_contract_guard();
    test_enum_roundtrips_and_visual_mappings();

    std::cout << "[PASS] Block 01 revised contract verification succeeded.\n";
    return EXIT_SUCCESS;
}