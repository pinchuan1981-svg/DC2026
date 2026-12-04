#include "deadline/block04_visual_mapper.hpp"

#include <algorithm>

namespace deadline {

namespace {

struct CardTypographySpec {
    float title_scale = 1.0f;
    float digits_scale = 1.0f;
    bool primary_focal = false;
};

struct BorderVisualSpec {
    RgbaColor color;
    float thickness_px = 0.0f;
    bool pulse = false;
};

[[nodiscard]] RgbaColor with_alpha(RgbaColor color, float alpha) noexcept {
    color.alpha = alpha;
    return color;
}

[[nodiscard]] std::string priority_label_for(
    Priority priority,
    const LocaleStrings& locale
) {
    switch (priority) {
        case Priority::Low: return locale.priority_low;
        case Priority::Normal: return locale.priority_normal;
        case Priority::High: return locale.priority_high;
        case Priority::Critical: return locale.priority_critical;
    }
    return locale.priority_normal;
}

// Keep borders transparent in Calm tier so distant cards float cleanly with minimal visual weight.
[[nodiscard]] BorderVisualSpec resolve_border_visual(
    UrgencyLevel level,
    const TierOpacity& opacity
) noexcept {
    switch (level) {
        case UrgencyLevel::Calm:
            return {
                palette::kTransparentCanvasColor,
                visual_constants::kCalmBorderThicknessPx,
                false
            };
        case UrgencyLevel::Warning:
            return {
                RgbaColor{0.72f, 0.50f, 0.00f, opacity.background_alpha},
                visual_constants::kWarningBorderThicknessPx,
                false
            };
        case UrgencyLevel::Critical:
            return {
                RgbaColor{0.75f, 0.12f, 0.10f, opacity.background_alpha},
                visual_constants::kCriticalBorderThicknessPx,
                false
            };
        case UrgencyLevel::Panic:
            return {
                RgbaColor{0.55f, 0.00f, 0.04f, constants::kMaxAllowedOpacity},
                visual_constants::kPanicBorderThicknessPx,
                true
            };
        case UrgencyLevel::Overdue:
            return {
                with_alpha(palette::kTextBlackColor, opacity.background_alpha),
                visual_constants::kOverdueBorderThicknessPx,
                false
            };
    }
    return {palette::kTransparentCanvasColor, visual_constants::kCalmBorderThicknessPx, false};
}

[[nodiscard]] DeadlineCardVisual assemble_card_visual(
    const EvaluatedDeadline& item,
    const HudVisualContext& context,
    const CardTypographySpec& typography
) {
    validate_display_config(context.display);
    validate_deadline_record(item.record);

    const TierOpacity tier_opacity =
        tier_opacity_for_urgency(context.display.stepped_opacity, item.urgency_level);
    const BorderVisualSpec border = resolve_border_visual(item.urgency_level, tier_opacity);

    DeadlineCardVisual visual;
    visual.deadline_id = item.record.deadline_id;
    visual.title = item.record.title;
    visual.category = item.record.category;
    visual.priority_label = priority_label_for(item.record.priority, context.locale);
    visual.countdown_text = format_countdown_text(item, context.locale);
    visual.source_url = item.record.source_url;

    visual.urgency_level = item.urgency_level;
    visual.time_scale = item.time_scale;
    visual.is_primary_focal = typography.primary_focal;
    visual.is_editable = is_deadline_editable(item.record);
    visual.enable_subsecond_scramble = (item.time_scale == TimeScale::SubsecondScramble);
    visual.enable_border_pulse = border.pulse;

    visual.background_color = with_alpha(
        card_background_color_for_urgency(item.urgency_level),
        tier_opacity.background_alpha
    );
    visual.text_color = with_alpha(palette::kTextBlackColor, tier_opacity.text_alpha);
    visual.border_color = border.color;
    visual.border_thickness_px = border.thickness_px;
    visual.corner_radius_px = visual_constants::kCardCornerRadiusPx;
    visual.title_font_size_px = context.display.base_font_size_px * typography.title_scale;
    visual.digits_font_size_px = context.display.base_font_size_px * typography.digits_scale;
    return visual;
}

[[nodiscard]] std::int32_t compute_frame_interval_ms(std::int32_t target_fps) noexcept {
    const std::int64_t interval = constants::kMillisecondsPerSecond / target_fps;
    return static_cast<std::int32_t>(std::max<std::int64_t>(1, interval));
}

}  // namespace

SyncIndicatorState classify_sync_indicator_from_exit_code(SyncExitCode exit_code) noexcept {
    switch (exit_code) {
        case SyncExitCode::Success: return SyncIndicatorState::SyncedOk;
        case SyncExitCode::NetworkError: return SyncIndicatorState::Offline;
        case SyncExitCode::AuthRequired: return SyncIndicatorState::AuthRequired;
        case SyncExitCode::ConfigInvalid:
        case SyncExitCode::UpstreamApiError:
        case SyncExitCode::StorageWriteError:
        case SyncExitCode::ProcessLaunchFailed:
        case SyncExitCode::ProcessTimedOut:
            return SyncIndicatorState::Error;
    }
    return SyncIndicatorState::Error;
}

SyncIndicatorVisual map_sync_indicator_visual(
    SyncIndicatorState state,
    const LocaleStrings& locale
) {
    switch (state) {
        case SyncIndicatorState::Offline:
            return {state, visual_constants::kSyncDotOfflineColor, locale.status_sync_offline};
        case SyncIndicatorState::Syncing:
            return {state, visual_constants::kSyncDotRunningColor, locale.status_sync_running};
        case SyncIndicatorState::SyncedOk:
            return {state, visual_constants::kSyncDotOkColor, locale.status_sync_ok};
        case SyncIndicatorState::AuthRequired:
            return {state, visual_constants::kSyncDotErrorColor, locale.status_auth_required};
        case SyncIndicatorState::Error:
            return {state, visual_constants::kSyncDotErrorColor, locale.status_config_error};
    }
    return {
        SyncIndicatorState::Error,
        visual_constants::kSyncDotErrorColor,
        locale.status_config_error
    };
}

std::int32_t resolve_target_fps(
    const HudDeadlineView& hud_view,
    const DisplayConfig& display
) {
    validate_display_config(display);
    return hud_view.requires_high_frequency_render
               ? display.subsecond_scramble_fps
               : constants::kCalmRenderFps;
}

DeadlineCardVisual map_focal_card_visual(
    const EvaluatedDeadline& item,
    const HudVisualContext& context
) {
    const CardTypographySpec focal_spec{
        visual_constants::kFocalTitleFontScale,
        visual_constants::kFocalDigitsFontScale,
        true
    };
    return assemble_card_visual(item, context, focal_spec);
}

DeadlineCardVisual map_secondary_card_visual(
    const EvaluatedDeadline& item,
    const HudVisualContext& context
) {
    const CardTypographySpec secondary_spec{
        visual_constants::kSecondaryTitleFontScale,
        visual_constants::kSecondaryDigitsFontScale,
        false
    };
    return assemble_card_visual(item, context, secondary_spec);
}

DeadlineCardVisual map_overdue_row_visual(
    const EvaluatedDeadline& item,
    const HudVisualContext& context
) {
    const CardTypographySpec overdue_spec{
        visual_constants::kOverdueRowFontScale,
        visual_constants::kOverdueRowFontScale,
        false
    };
    return assemble_card_visual(item, context, overdue_spec);
}

OverdueDrawerVisual build_overdue_drawer_visual(
    const std::vector<EvaluatedDeadline>& overdue_items,
    const HudVisualContext& context
) {
    validate_display_config(context.display);

    OverdueDrawerVisual drawer;
    drawer.default_expanded = context.display.overdue_expanded_default;
    drawer.max_visible_before_scroll = context.display.overdue_max_visible_before_scroll;
    drawer.corner_radius_px = visual_constants::kDrawerCornerRadiusPx;
    drawer.row_font_size_px =
        context.display.base_font_size_px * visual_constants::kOverdueRowFontScale;

    if (!context.display.show_overdue || overdue_items.empty()) {
        drawer.visible = false;
        return drawer;
    }

    const TierOpacity overdue_opacity =
        tier_opacity_for_urgency(context.display.stepped_opacity, UrgencyLevel::Overdue);
    const BorderVisualSpec border =
        resolve_border_visual(UrgencyLevel::Overdue, overdue_opacity);

    drawer.visible = true;
    drawer.overdue_count = overdue_items.size();
    drawer.requires_scroll =
        overdue_items.size() > static_cast<std::size_t>(context.display.overdue_max_visible_before_scroll);
    drawer.header_text =
        context.locale.label_overdue + " (" + std::to_string(overdue_items.size()) + ")";
    drawer.expand_hint_text = context.locale.label_overdue_drawer_hint;

    drawer.background_color = with_alpha(
        card_background_color_for_urgency(UrgencyLevel::Overdue),
        overdue_opacity.background_alpha
    );
    drawer.text_color = with_alpha(palette::kTextBlackColor, overdue_opacity.text_alpha);
    drawer.border_color = border.color;
    drawer.border_thickness_px = border.thickness_px;

    drawer.items.reserve(overdue_items.size());
    for (const EvaluatedDeadline& overdue_item : overdue_items) {
        drawer.items.push_back(map_overdue_row_visual(overdue_item, context));
    }
    return drawer;
}

HudRenderModel build_hud_render_model(
    const HudDeadlineView& hud_view,
    const HudVisualContext& context
) {
    validate_display_config(context.display);

    HudRenderModel model;
    model.canvas_clear_color = palette::kTransparentCanvasColor;
    model.card_spacing_px = context.display.card_spacing_px;
    model.overdue_drawer = build_overdue_drawer_visual(hud_view.overdue_items, context);

    model.upcoming_cards.reserve(hud_view.visible_upcoming_items.size());
    for (std::size_t index = 0; index < hud_view.visible_upcoming_items.size(); ++index) {
        if (index == 0) {
            model.upcoming_cards.push_back(
                map_focal_card_visual(hud_view.visible_upcoming_items[index], context)
            );
        } else {
            model.upcoming_cards.push_back(
                map_secondary_card_visual(hud_view.visible_upcoming_items[index], context)
            );
        }
    }

    model.show_empty_state = model.upcoming_cards.empty() && !model.overdue_drawer.visible;
    model.empty_state_text = context.locale.label_empty_state;

    model.hidden_upcoming_count = hud_view.hidden_upcoming_count;
    model.show_hidden_hint = (hud_view.hidden_upcoming_count > 0);
    if (model.show_hidden_hint) {
        model.hidden_hint_text =
            std::to_string(hud_view.hidden_upcoming_count) + " " +
            context.locale.label_hidden_deadlines_hint;
    }

    model.sync_indicator = map_sync_indicator_visual(context.sync_state, context.locale);
    model.requires_high_frequency_render = hud_view.requires_high_frequency_render;
    model.target_fps = resolve_target_fps(hud_view, context.display);
    model.frame_interval_ms = compute_frame_interval_ms(model.target_fps);
    return model;
}

}  // namespace deadline