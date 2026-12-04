#include "deadline/block02_storage.hpp"
#include "deadline/block04_visual_mapper.hpp"

#include <cmath>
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

void require(bool condition, const char* check_name) {
    if (!condition) {
        std::cerr << "[FAIL] " << check_name << '\n';
        std::exit(EXIT_FAILURE);
    }
}

bool approx_equal(float lhs, float rhs) noexcept {
    return std::fabs(lhs - rhs) < 1e-5f;
}

deadline::DeadlineRecord make_record(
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

deadline::HudVisualContext make_zh_visual_context() {
    deadline::HudVisualContext context;
    context.display = deadline::make_default_app_config().display;
    context.locale = deadline::load_locale_strings(
        deadline::utf8_to_path(deadline::constants::kDefaultLocaleFile)
    );
    context.sync_state = deadline::SyncIndicatorState::Offline;
    return context;
}

void test_stepped_dual_channel_opacity_and_uniform_black_text() {
    const deadline::HudVisualContext context = make_zh_visual_context();
    const deadline::EvaluationContext eval_ctx{kBaseNowMs, deadline::UrgencyThresholds{}};

    const std::vector<deadline::DeadlineRecord> records = {
        make_record("local:panic", "Panic Task", kBaseNowMs + (1800 * kSecMs), deadline::Priority::Critical),
        make_record("local:critical", "Critical Task", kBaseNowMs + (10 * kHourMs), deadline::Priority::High),
        make_record("local:warning", "Warning Task", kBaseNowMs + (3 * kDayMs), deadline::Priority::Normal),
        make_record("local:calm", "Calm Task", kBaseNowMs + (3 * kWeekMs), deadline::Priority::Low)
    };

    const deadline::ActiveDeadlinesPartition partition =
        deadline::evaluate_active_deadlines(records, eval_ctx);
    const deadline::HudDeadlineView hud_view =
        deadline::slice_hud_deadlines(partition, context.display);
    const deadline::HudRenderModel model =
        deadline::build_hud_render_model(hud_view, context);

    require(model.canvas_clear_color == deadline::palette::kTransparentCanvasColor,
            "canvas_is_fully_transparent_for_per_pixel_alpha");
    require(model.upcoming_cards.size() == 4, "all_four_tiers_rendered");
    require(!model.overdue_drawer.visible, "overdue_drawer_hidden_when_empty");
    require(!model.show_empty_state, "empty_state_hidden_with_cards");
    require(model.requires_high_frequency_render, "panic_card_enables_high_freq_render");
    require(model.target_fps == 24, "panic_target_fps_is_24");
    require(model.frame_interval_ms == 41, "panic_frame_interval_is_41ms");

    // 1st card: Panic (focal, enlarged digits, subsecond scramble ON, border pulse ON, pure black text)
    const deadline::DeadlineCardVisual& panic_card = model.upcoming_cards[0];
    require(panic_card.is_primary_focal, "first_card_is_primary_focal");
    require(panic_card.enable_subsecond_scramble, "panic_enables_scramble");
    require(panic_card.enable_border_pulse, "panic_enables_border_pulse");
    require(approx_equal(panic_card.background_color.alpha, 0.95f), "panic_bg_alpha");
    require(approx_equal(panic_card.text_color.red, 0.0f) &&
                approx_equal(panic_card.text_color.green, 0.0f) &&
                approx_equal(panic_card.text_color.blue, 0.0f) &&
                approx_equal(panic_card.text_color.alpha, 1.00f),
            "panic_text_pure_black_opaque");
    require(panic_card.digits_font_size_px > model.upcoming_cards[1].digits_font_size_px,
            "focal_digits_larger_than_secondary");

    // 2nd card: Critical (NO scramble, NO pulse, integer HMS)
    const deadline::DeadlineCardVisual& critical_card = model.upcoming_cards[1];
    require(!critical_card.is_primary_focal, "second_card_not_focal");
    require(!critical_card.enable_subsecond_scramble, "critical_disables_scramble");
    require(!critical_card.enable_border_pulse, "critical_disables_pulse");
    require(approx_equal(critical_card.background_color.alpha, 0.78f), "critical_bg_alpha");
    require(approx_equal(critical_card.text_color.alpha, 0.88f), "critical_text_alpha");

    // 3rd card: Warning
    const deadline::DeadlineCardVisual& warning_card = model.upcoming_cards[2];
    require(approx_equal(warning_card.background_color.alpha, 0.48f), "warning_bg_alpha");
    require(approx_equal(warning_card.text_color.alpha, 0.68f), "warning_text_alpha");

    // 4th card: Calm (near-transparent background, faded black text, zero border)
    const deadline::DeadlineCardVisual& calm_card = model.upcoming_cards[3];
    require(approx_equal(calm_card.background_color.alpha, 0.08f), "calm_bg_alpha");
    require(approx_equal(calm_card.text_color.red, 0.0f) &&
                approx_equal(calm_card.text_color.alpha, 0.35f),
            "calm_faded_black_text");
    require(approx_equal(calm_card.border_thickness_px, 0.0f), "calm_card_borderless");
}

void test_overdue_white_drawer_scroll_and_1fps_fallback() {
    deadline::HudVisualContext context = make_zh_visual_context();
    context.display.max_visible_items = 1;
    context.display.overdue_max_visible_before_scroll = 2;

    const std::vector<deadline::DeadlineRecord> records = {
        make_record("local:ov1", "Overdue 1", kBaseNowMs - (1 * kHourMs)),
        make_record("local:ov2", "Overdue 2", kBaseNowMs - (2 * kHourMs)),
        make_record("local:ov3", "Overdue 3", kBaseNowMs - (3 * kHourMs)),
        make_record("local:up1", "Critical Upcoming", kBaseNowMs + (5 * kHourMs)),
        make_record("local:up2", "Hidden Distant", kBaseNowMs + (3 * kWeekMs))
    };

    const deadline::ActiveDeadlinesPartition partition =
        deadline::evaluate_active_deadlines(records, {kBaseNowMs, deadline::UrgencyThresholds{}});
    const deadline::HudDeadlineView hud_view =
        deadline::slice_hud_deadlines(partition, context.display);
    const deadline::HudRenderModel model =
        deadline::build_hud_render_model(hud_view, context);

    require(model.overdue_drawer.visible, "overdue_drawer_visible");
    require(!model.overdue_drawer.default_expanded, "overdue_drawer_collapsed_by_default");
    require(model.overdue_drawer.overdue_count == 3, "overdue_drawer_count_matches");
    require(model.overdue_drawer.requires_scroll, "overdue_drawer_scrolls_above_limit");
    require(approx_equal(model.overdue_drawer.background_color.red, 1.0f) &&
                approx_equal(model.overdue_drawer.background_color.green, 1.0f) &&
                approx_equal(model.overdue_drawer.background_color.blue, 1.0f) &&
                approx_equal(model.overdue_drawer.background_color.alpha, 0.95f),
            "overdue_drawer_is_pure_white");
    require(approx_equal(model.overdue_drawer.text_color.red, 0.0f) &&
                approx_equal(model.overdue_drawer.text_color.alpha, 1.00f),
            "overdue_drawer_text_is_pure_black");
    require(model.overdue_drawer.items.size() == 3, "overdue_drawer_maps_all_rows");
    require(!model.overdue_drawer.items[0].enable_subsecond_scramble, "overdue_never_scrambles");

    // Without Panic card, FPS drops strictly to 1 FPS (1000 ms interval).
    require(!model.requires_high_frequency_render, "no_panic_means_low_freq");
    require(model.target_fps == 1, "calm_critical_fallback_is_1fps");
    require(model.frame_interval_ms == 1000, "1fps_frame_interval_is_1000ms");

    // Hidden distant hint appears when upcoming count exceeds max_visible_items.
    require(model.show_hidden_hint, "hidden_hint_enabled");
    require(model.hidden_upcoming_count == 1, "hidden_upcoming_count_is_1");
    require(!model.hidden_hint_text.empty(), "hidden_hint_text_populated");
}

void test_empty_state_sync_indicator_and_fail_fast_guard() {
    deadline::HudVisualContext context = make_zh_visual_context();
    const deadline::HudDeadlineView empty_view{};
    const deadline::HudRenderModel empty_model =
        deadline::build_hud_render_model(empty_view, context);

    require(empty_model.show_empty_state, "empty_state_shown_when_no_items");
    require(empty_model.empty_state_text == context.locale.label_empty_state,
            "empty_state_uses_external_locale");

    require(deadline::classify_sync_indicator_from_exit_code(deadline::SyncExitCode::Success) ==
                deadline::SyncIndicatorState::SyncedOk,
            "exit_code_success_maps_synced_ok");
    require(deadline::classify_sync_indicator_from_exit_code(deadline::SyncExitCode::NetworkError) ==
                deadline::SyncIndicatorState::Offline,
            "exit_code_network_maps_offline");
    require(deadline::classify_sync_indicator_from_exit_code(deadline::SyncExitCode::AuthRequired) ==
                deadline::SyncIndicatorState::AuthRequired,
            "exit_code_auth_maps_auth_required");
    require(deadline::classify_sync_indicator_from_exit_code(deadline::SyncExitCode::ProcessTimedOut) ==
                deadline::SyncIndicatorState::Error,
            "exit_code_timeout_maps_error");

    const deadline::SyncIndicatorVisual ok_dot = deadline::map_sync_indicator_visual(
        deadline::SyncIndicatorState::SyncedOk, context.locale
    );
    require(ok_dot.dot_color == deadline::visual_constants::kSyncDotOkColor,
            "synced_ok_dot_is_green");
    require(ok_dot.label == context.locale.status_sync_ok, "synced_ok_uses_locale");

    // Invalid display config must fail fast inside visual mapper.
    context.display.stepped_opacity.calm.background_alpha = 1.5f;
    bool threw_on_invalid_display = false;
    try {
        static_cast<void>(deadline::build_hud_render_model(empty_view, context));
    } catch (const deadline::ConfigValidationError&) {
        threw_on_invalid_display = true;
    }
    require(threw_on_invalid_display, "invalid_display_config_fails_fast");
}

}  // namespace

int main() {
    test_stepped_dual_channel_opacity_and_uniform_black_text();
    test_overdue_white_drawer_scroll_and_1fps_fallback();
    test_empty_state_sync_indicator_and_fail_fast_guard();

    std::cout << "[PASS] Block 04 visual mapper, stepped opacity, and adaptive FPS verified.\n";
    return EXIT_SUCCESS;
}