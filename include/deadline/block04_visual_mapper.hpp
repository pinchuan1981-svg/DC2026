#pragma once

#include "deadline/block01_contracts.hpp"
#include "deadline/block03_engine.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace deadline {

// ---------------------------------------------------------------------------
// 1. Visual Mapping Constants (Zero Magic Numbers for Typography & Borders)
// ---------------------------------------------------------------------------
namespace visual_constants {

inline constexpr float kCardCornerRadiusPx = 10.0f;
inline constexpr float kDrawerCornerRadiusPx = 10.0f;

inline constexpr float kFocalTitleFontScale = 1.15f;
inline constexpr float kFocalDigitsFontScale = 2.25f;
inline constexpr float kSecondaryTitleFontScale = 1.00f;
inline constexpr float kSecondaryDigitsFontScale = 1.30f;
inline constexpr float kOverdueRowFontScale = 1.00f;

inline constexpr float kCalmBorderThicknessPx = 0.0f;
inline constexpr float kWarningBorderThicknessPx = 1.5f;
inline constexpr float kCriticalBorderThicknessPx = 2.5f;
inline constexpr float kPanicBorderThicknessPx = 4.0f;
inline constexpr float kOverdueBorderThicknessPx = 2.0f;

inline constexpr RgbaColor kSyncDotOfflineColor{0.55f, 0.58f, 0.62f, 1.00f};
inline constexpr RgbaColor kSyncDotRunningColor{0.96f, 0.76f, 0.14f, 1.00f};
inline constexpr RgbaColor kSyncDotOkColor{0.18f, 0.78f, 0.38f, 1.00f};
inline constexpr RgbaColor kSyncDotErrorColor{0.92f, 0.22f, 0.22f, 1.00f};

}  // namespace visual_constants

// ---------------------------------------------------------------------------
// 2. Sync Status Indicator Contracts
// ---------------------------------------------------------------------------
enum class SyncIndicatorState {
    Offline,
    Syncing,
    SyncedOk,
    AuthRequired,
    Error
};

struct SyncIndicatorVisual {
    SyncIndicatorState state = SyncIndicatorState::Offline;
    RgbaColor dot_color = visual_constants::kSyncDotOfflineColor;
    std::string label;

    [[nodiscard]] bool operator==(const SyncIndicatorVisual&) const = default;
};

// ---------------------------------------------------------------------------
// 3. Immutable Render Descriptor Value Objects (Consumed by Block 05)
// ---------------------------------------------------------------------------
struct HudVisualContext {
    DisplayConfig display{};
    LocaleStrings locale{};
    SyncIndicatorState sync_state = SyncIndicatorState::Offline;
};

struct DeadlineCardVisual {
    std::string deadline_id;
    std::string title;
    std::string category;
    std::string priority_label;
    std::string countdown_text;
    std::string source_url;

    UrgencyLevel urgency_level = UrgencyLevel::Calm;
    TimeScale time_scale = TimeScale::Months;

    bool is_primary_focal = false;
    bool is_editable = true;
    bool enable_subsecond_scramble = false;
    bool enable_border_pulse = false;

    RgbaColor background_color;
    RgbaColor text_color;
    RgbaColor border_color;

    float border_thickness_px = 0.0f;
    float corner_radius_px = visual_constants::kCardCornerRadiusPx;
    float title_font_size_px = constants::kDefaultBaseFontSizePx;
    float digits_font_size_px = constants::kDefaultBaseFontSizePx;

    [[nodiscard]] bool operator==(const DeadlineCardVisual&) const = default;
};

struct OverdueDrawerVisual {
    bool visible = false;
    bool default_expanded = false;
    bool requires_scroll = false;
    std::int32_t max_visible_before_scroll = constants::kDefaultOverdueMaxVisibleBeforeScroll;
    std::size_t overdue_count = 0;

    std::string header_text;
    std::string expand_hint_text;

    RgbaColor background_color;
    RgbaColor text_color;
    RgbaColor border_color;

    float border_thickness_px = 0.0f;
    float corner_radius_px = visual_constants::kDrawerCornerRadiusPx;
    float row_font_size_px = constants::kDefaultBaseFontSizePx;

    std::vector<DeadlineCardVisual> items;

    [[nodiscard]] bool operator==(const OverdueDrawerVisual&) const = default;
};

struct HudRenderModel {
    RgbaColor canvas_clear_color = palette::kTransparentCanvasColor;
    float card_spacing_px = constants::kDefaultCardSpacingPx;

    OverdueDrawerVisual overdue_drawer;
    std::vector<DeadlineCardVisual> upcoming_cards;

    bool show_empty_state = false;
    std::string empty_state_text;

    bool show_hidden_hint = false;
    std::size_t hidden_upcoming_count = 0;
    std::string hidden_hint_text;

    SyncIndicatorVisual sync_indicator;

    bool requires_high_frequency_render = false;
    std::int32_t target_fps = constants::kCalmRenderFps;
    std::int32_t frame_interval_ms = static_cast<std::int32_t>(constants::kMillisecondsPerSecond);

    [[nodiscard]] bool operator==(const HudRenderModel&) const = default;
};

// ---------------------------------------------------------------------------
// 4. Pure Visual Mapping Queries (Stateless, Zero Flag Arguments, Fail-Fast)
// ---------------------------------------------------------------------------
[[nodiscard]] SyncIndicatorState classify_sync_indicator_from_exit_code(
    SyncExitCode exit_code
) noexcept;

[[nodiscard]] SyncIndicatorVisual map_sync_indicator_visual(
    SyncIndicatorState state,
    const LocaleStrings& locale
);

[[nodiscard]] std::int32_t resolve_target_fps(
    const HudDeadlineView& hud_view,
    const DisplayConfig& display
);

[[nodiscard]] DeadlineCardVisual map_focal_card_visual(
    const EvaluatedDeadline& item,
    const HudVisualContext& context
);

[[nodiscard]] DeadlineCardVisual map_secondary_card_visual(
    const EvaluatedDeadline& item,
    const HudVisualContext& context
);

[[nodiscard]] DeadlineCardVisual map_overdue_row_visual(
    const EvaluatedDeadline& item,
    const HudVisualContext& context
);

[[nodiscard]] OverdueDrawerVisual build_overdue_drawer_visual(
    const std::vector<EvaluatedDeadline>& overdue_items,
    const HudVisualContext& context
);

[[nodiscard]] HudRenderModel build_hud_render_model(
    const HudDeadlineView& hud_view,
    const HudVisualContext& context
);

}  // namespace deadline