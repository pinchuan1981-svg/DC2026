#include "deadline/block05_hud_host.hpp"

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

#include <d3d11.h>
#include <dwmapi.h>
#include <dxgi.h>
#include <shellapi.h>
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <initializer_list>
#include <sstream>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(
    HWND hWnd,
    UINT msg,
    WPARAM wParam,
    LPARAM lParam
);

namespace deadline {

namespace {

constexpr wchar_t kWindowClassName[] = L"DeadlineTimerHudWindowClassV1";
constexpr UINT kTrayCallbackMessage = WM_APP + 101;
constexpr UINT kTrayIconId = 1;

constexpr UINT kCmdTrayToggleClickThrough = 2001;
constexpr UINT kCmdTrayAddDeadline = 2002;
constexpr UINT kCmdTrayOpenManager = 2003;
constexpr UINT kCmdTraySyncNow = 2004;
constexpr UINT kCmdTrayOpenSettings = 2005;
constexpr UINT kCmdTrayExit = 2006;

constexpr std::int64_t kInteractiveBoostDurationMs = 350;
constexpr std::int64_t kToolbarLingerDurationMs = 600;
constexpr std::int64_t kPostDragClickCooldownMs = 250;
constexpr DWORD kInteractiveFrameIntervalMs = 16;

constexpr int kEditorMinYear = 1970;
constexpr int kEditorMaxYear = 2100;

constexpr float kBaseDpi = 96.0f;
constexpr float kMinDpiScale = 1.0f;
constexpr float kMaxDpiScale = 3.0f;

constexpr float kHudOuterPaddingPx = 10.0f;
constexpr float kCardInnerPaddingXPx = 16.0f;
constexpr float kCardInnerPaddingYPx = 12.0f;
constexpr float kToolbarButtonSizePx = 32.0f;
constexpr float kDragStartThresholdPx = 5.0f;
constexpr float kPanicJitterAmplitudePx = 1.6f;
constexpr float kMaxHudHeightRatio = 0.85f;
constexpr float kMaxTitleAtlasBakeSizePx = 34.0f;

enum class ToolbarIcon {
    Add,
    Manager,
    Sync,
    Settings,
    Pin
};

void emit_diagnostic_trace(std::string_view context, std::string_view detail) noexcept {
    try {
        std::string line = "[DeadlineTimer][";
        line.append(context);
        line.append("] ");
        line.append(detail);
        line.push_back('\n');
        ::OutputDebugStringA(line.c_str());
    } catch (...) {
        ::OutputDebugStringA("[DeadlineTimer] Diagnostic trace allocation failed.\n");
    }
}

[[nodiscard]] float query_window_dpi_scale(HWND hwnd) noexcept {
    const UINT dpi = (hwnd != nullptr) ? ::GetDpiForWindow(hwnd) : static_cast<UINT>(kBaseDpi);
    if (dpi == 0U) {
        return 1.0f;
    }
    return std::clamp(static_cast<float>(dpi) / kBaseDpi, kMinDpiScale, kMaxDpiScale);
}

[[nodiscard]] std::wstring utf8_to_wide(std::string_view utf8_text) {
    if (utf8_text.empty()) {
        return {};
    }
    const int needed = ::MultiByteToWideChar(
        CP_UTF8, 0, utf8_text.data(), static_cast<int>(utf8_text.size()), nullptr, 0
    );
    if (needed <= 0) {
        return {};
    }
    std::wstring wide(static_cast<std::size_t>(needed), L'\0');
    ::MultiByteToWideChar(
        CP_UTF8, 0, utf8_text.data(), static_cast<int>(utf8_text.size()), wide.data(), needed
    );
    return wide;
}

template <std::size_t N>
void copy_utf8_to_buffer(std::string_view source, std::array<char, N>& dest) noexcept {
    dest.fill('\0');
    const std::size_t count = std::min(source.size(), N - 1);
    if (count > 0) {
        std::memcpy(dest.data(), source.data(), count);
    }
}

[[nodiscard]] ImVec4 to_imvec4(const RgbaColor& color) noexcept {
    return ImVec4(color.red, color.green, color.blue, color.alpha);
}

[[nodiscard]] ImU32 to_imu32(const RgbaColor& color) noexcept {
    return ImGui::ColorConvertFloat4ToU32(to_imvec4(color));
}

[[nodiscard]] int priority_to_index(Priority priority) noexcept {
    switch (priority) {
        case Priority::Low: return 0;
        case Priority::Normal: return 1;
        case Priority::High: return 2;
        case Priority::Critical: return 3;
    }
    return 1;
}

[[nodiscard]] Priority index_to_priority(int index) noexcept {
    switch (index) {
        case 0: return Priority::Low;
        case 1: return Priority::Normal;
        case 2: return Priority::High;
        case 3: return Priority::Critical;
        default: return Priority::Normal;
    }
}

[[nodiscard]] int worker_mode_to_index(WorkerMode mode) noexcept {
    switch (mode) {
        case WorkerMode::Mock: return 0;
        case WorkerMode::PythonScript: return 1;
        case WorkerMode::BundledExe: return 2;
    }
    return 0;
}

[[nodiscard]] WorkerMode index_to_worker_mode(int index) noexcept {
    switch (index) {
        case 0: return WorkerMode::Mock;
        case 1: return WorkerMode::PythonScript;
        case 2: return WorkerMode::BundledExe;
        default: return WorkerMode::Mock;
    }
}

[[nodiscard]] int sync_provider_to_index(SyncProvider provider) noexcept {
    switch (provider) {
        case SyncProvider::Ical: return 0;
        case SyncProvider::GoogleOAuth: return 1;
        case SyncProvider::ServiceAccount: return 2;
    }
    return 0;
}

[[nodiscard]] SyncProvider index_to_sync_provider(int index) noexcept {
    switch (index) {
        case 0: return SyncProvider::Ical;
        case 1: return SyncProvider::GoogleOAuth;
        case 2: return SyncProvider::ServiceAccount;
        default: return SyncProvider::Ical;
    }
}

[[nodiscard]] std::string join_lines(const std::vector<std::string>& lines) {
    std::ostringstream out;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (i > 0) {
            out << '\n';
        }
        out << lines[i];
    }
    return out.str();
}

[[nodiscard]] std::vector<std::string> split_non_empty_lines(std::string_view raw) {
    std::vector<std::string> result;
    std::istringstream stream{std::string(raw)};
    std::string line;
    while (std::getline(stream, line)) {
        while (!line.empty() &&
               (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) {
            line.pop_back();
        }
        std::size_t start = 0;
        while (start < line.size() && (line[start] == ' ' || line[start] == '\t')) {
            ++start;
        }
        if (start < line.size()) {
            result.push_back(line.substr(start));
        }
    }
    return result;
}

void sync_settings_buffers_from_draft(SettingsWindowState& state) noexcept {
    copy_utf8_to_buffer(state.draft.display.title_font_path, state.title_font_buffer);
    copy_utf8_to_buffer(state.draft.display.digits_font_path, state.digits_font_buffer);
    copy_utf8_to_buffer(state.draft.sync.python_executable, state.python_exe_buffer);
    copy_utf8_to_buffer(state.draft.sync.worker_entry, state.worker_entry_buffer);
    copy_utf8_to_buffer(
        state.draft.sync.provider_settings.oauth_credentials_path,
        state.oauth_cred_buffer
    );
    copy_utf8_to_buffer(
        state.draft.sync.provider_settings.oauth_token_path,
        state.oauth_token_buffer
    );
    copy_utf8_to_buffer(
        state.draft.sync.provider_settings.service_account_key_path,
        state.service_key_buffer
    );
    copy_utf8_to_buffer(
        join_lines(state.draft.sync.provider_settings.ical_secret_urls),
        state.ical_urls_buffer
    );
}

void open_http_url_in_browser(std::string_view url) {
    const bool is_safe_scheme =
        url.rfind("https://", 0) == 0 || url.rfind("http://", 0) == 0;
    if (!is_safe_scheme) {
        return;
    }
    const std::wstring wide_url = utf8_to_wide(url);
    ::ShellExecuteW(nullptr, L"open", wide_url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

[[nodiscard]] bool render_toolbar_icon_button(
    const char* button_id,
    ToolbarIcon icon,
    std::string_view tooltip_text,
    float scale
) {
    const float btn_px = kToolbarButtonSizePx * scale;
    const bool clicked = ImGui::InvisibleButton(button_id, ImVec2(btn_px, btn_px));
    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();
    const ImVec2 p_min = ImGui::GetItemRectMin();
    const ImVec2 p_max = ImGui::GetItemRectMax();
    const ImVec2 center((p_min.x + p_max.x) * 0.5f, (p_min.y + p_max.y) * 0.5f);

    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImU32 bg_col = active
                             ? IM_COL32(220, 226, 235, 250)
                             : (hovered ? IM_COL32(255, 255, 255, 245) : IM_COL32(245, 247, 250, 220));
    const ImU32 fg_col = IM_COL32(0, 0, 0, 255);
    const float radius = 5.0f * scale;
    const float stroke = 2.0f * scale;
    const float arm = 6.5f * scale;

    draw->AddRectFilled(p_min, p_max, bg_col, radius);
    draw->AddRect(p_min, p_max, IM_COL32(0, 0, 0, 125), radius, 0, 1.2f * scale);

    switch (icon) {
        case ToolbarIcon::Add:
            draw->AddLine(ImVec2(center.x - arm, center.y), ImVec2(center.x + arm, center.y), fg_col, stroke);
            draw->AddLine(ImVec2(center.x, center.y - arm), ImVec2(center.x, center.y + arm), fg_col, stroke);
            break;
        case ToolbarIcon::Manager:
            draw->AddLine(ImVec2(center.x - arm, center.y - 5.0f * scale), ImVec2(center.x + arm, center.y - 5.0f * scale), fg_col, stroke);
            draw->AddLine(ImVec2(center.x - arm, center.y), ImVec2(center.x + arm, center.y), fg_col, stroke);
            draw->AddLine(ImVec2(center.x - arm, center.y + 5.0f * scale), ImVec2(center.x + arm, center.y + 5.0f * scale), fg_col, stroke);
            break;
        case ToolbarIcon::Sync:
            draw->AddCircle(center, 6.0f * scale, fg_col, 16, stroke);
            draw->AddTriangleFilled(
                ImVec2(center.x + 3.5f * scale, center.y - 7.5f * scale),
                ImVec2(center.x + 8.5f * scale, center.y - 2.5f * scale),
                ImVec2(center.x + 2.5f * scale, center.y - 1.5f * scale),
                fg_col
            );
            break;
        case ToolbarIcon::Settings:
            draw->AddCircle(center, 5.5f * scale, fg_col, 12, stroke);
            draw->AddCircleFilled(center, 2.2f * scale, fg_col);
            break;
        case ToolbarIcon::Pin:
            draw->AddCircleFilled(ImVec2(center.x, center.y - 3.5f * scale), 3.6f * scale, fg_col);
            draw->AddLine(ImVec2(center.x, center.y), ImVec2(center.x, center.y + 7.0f * scale), fg_col, stroke);
            break;
    }

    if (hovered && !tooltip_text.empty()) {
        ImGui::SetTooltip("%.*s", static_cast<int>(tooltip_text.size()), tooltip_text.data());
    }
    return clicked;
}

void draw_expanded_triangle(ImDrawList* draw, ImVec2 origin, float scale, ImU32 color) {
    draw->AddTriangleFilled(
        ImVec2(origin.x, origin.y + 2.0f * scale),
        ImVec2(origin.x + 10.0f * scale, origin.y + 2.0f * scale),
        ImVec2(origin.x + 5.0f * scale, origin.y + 9.0f * scale),
        color
    );
}

void draw_collapsed_triangle(ImDrawList* draw, ImVec2 origin, float scale, ImU32 color) {
    draw->AddTriangleFilled(
        ImVec2(origin.x + 2.0f * scale, origin.y),
        ImVec2(origin.x + 9.0f * scale, origin.y + 5.0f * scale),
        ImVec2(origin.x + 2.0f * scale, origin.y + 10.0f * scale),
        color
    );
}

[[nodiscard]] std::string collect_non_ascii_utf8(
    std::initializer_list<std::string_view> texts
) {
    std::string filtered;
    for (const std::string_view text : texts) {
        for (const char ch : text) {
            if (static_cast<unsigned char>(ch) >= 0x80U) {
                filtered.push_back(ch);
            }
        }
    }
    return filtered;
}

// Keep CJK atlas within DX11's 16384px texture limit via 1x oversampling and a bake-size cap.
[[nodiscard]] bool collect_bmp_non_ascii_codepoints(
    std::string_view utf8,
    std::unordered_set<std::uint32_t>& codepoints
) {
    bool added = false;
    const std::size_t len = utf8.size();
    std::size_t idx = 0;
    while (idx < len) {
        const auto lead = static_cast<unsigned char>(utf8[idx]);
        if (lead < 0x80U) {
            ++idx;
            continue;
        }
        if ((lead & 0xE0U) == 0xC0U && (idx + 1) < len) {
            const auto b1 = static_cast<unsigned char>(utf8[idx + 1]);
            const std::uint32_t cp =
                (static_cast<std::uint32_t>(lead & 0x1FU) << 6) |
                static_cast<std::uint32_t>(b1 & 0x3FU);
            if (cp >= 0x80U && codepoints.insert(cp).second) {
                added = true;
            }
            idx += 2;
        } else if ((lead & 0xF0U) == 0xE0U && (idx + 2) < len) {
            const auto b1 = static_cast<unsigned char>(utf8[idx + 1]);
            const auto b2 = static_cast<unsigned char>(utf8[idx + 2]);
            const std::uint32_t cp =
                (static_cast<std::uint32_t>(lead & 0x0FU) << 12) |
                (static_cast<std::uint32_t>(b1 & 0x3FU) << 6) |
                static_cast<std::uint32_t>(b2 & 0x3FU);
            if (cp >= 0x800U && cp <= 0xFFFFU && codepoints.insert(cp).second) {
                added = true;
            }
            idx += 3;
        } else if ((lead & 0xF8U) == 0xF0U && (idx + 3) < len) {
            idx += 4;
        } else {
            ++idx;
        }
    }
    return added;
}

[[nodiscard]] bool collect_locale_codepoints(
    const LocaleStrings& locale,
    std::unordered_set<std::uint32_t>& codepoints
) {
    const std::string_view fields[] = {
        locale.app_title, locale.label_remaining, locale.label_overdue,
        locale.label_overdue_drawer_hint, locale.label_empty_state, locale.label_last_synced,
        locale.label_hidden_deadlines_hint, locale.status_sync_ok, locale.status_sync_running,
        locale.status_sync_offline, locale.status_auth_required, locale.status_config_error,
        locale.unit_month, locale.unit_week, locale.unit_day, locale.action_add_deadline,
        locale.action_edit_deadline, locale.action_mark_completed, locale.action_delete_deadline,
        locale.action_open_source_url, locale.action_open_manager, locale.action_sync_now,
        locale.action_connect_google, locale.action_open_settings, locale.action_save_apply,
        locale.action_restore_defaults, locale.action_cancel, locale.action_confirm,
        locale.defer_menu_label, locale.defer_plus_one_hour, locale.defer_plus_one_day,
        locale.defer_plus_one_week, locale.manager_title, locale.manager_tab_active,
        locale.manager_tab_completed, locale.manager_tab_deleted, locale.manager_tab_all,
        locale.manager_action_restore, locale.manager_action_purge,
        locale.manager_search_placeholder, locale.tray_enable_click_through,
        locale.tray_disable_click_through, locale.tray_exit_app, locale.settings_title,
        locale.settings_tab_appearance, locale.settings_tab_thresholds, locale.settings_tab_sync,
        locale.settings_auto_sync, locale.form_title_label, locale.form_due_date_label,
        locale.form_all_day_label, locale.form_category_label, locale.form_priority_label,
        locale.form_source_url_label, locale.form_preset_today, locale.form_preset_tomorrow,
        locale.form_preset_plus_3_days, locale.form_preset_next_week, locale.priority_low,
        locale.priority_normal, locale.priority_high, locale.priority_critical
    };
    bool added = false;
    for (const std::string_view field : fields) {
        if (collect_bmp_non_ascii_codepoints(field, codepoints)) {
            added = true;
        }
    }
    return added;
}

[[nodiscard]] ImFont* load_title_cjk_font(
    ImGuiIO& io,
    const std::string& title_font_path,
    float font_size_px,
    const ImWchar* title_glyph_ranges
) {
    if (!file_exists(utf8_to_path(title_font_path))) {
        return io.Fonts->AddFontDefault();
    }

    const float bake_size_px = std::min(font_size_px, kMaxTitleAtlasBakeSizePx);
    ImFontConfig cfg;
    cfg.OversampleH = 1;
    cfg.OversampleV = 1;
    cfg.PixelSnapH = true;

    ImFont* font = io.Fonts->AddFontFromFileTTF(
        title_font_path.c_str(),
        bake_size_px,
        &cfg,
        title_glyph_ranges
    );
    if (font != nullptr && font_size_px > bake_size_px) {
        font->Scale = font_size_px / bake_size_px;
    }
    return font;
}

// Merge only the non-ASCII countdown unit glyphs (e.g. month/week/day) into the monospace font.
[[nodiscard]] ImFont* load_monospace_digits_font(
    ImGuiIO& io,
    const std::string& digits_font_path,
    const std::string& cjk_fallback_path,
    float font_size_px,
    const ImWchar* unit_glyph_ranges
) {
    ImFont* font = nullptr;
    if (file_exists(utf8_to_path(digits_font_path))) {
        font = io.Fonts->AddFontFromFileTTF(
            digits_font_path.c_str(),
            font_size_px,
            nullptr,
            io.Fonts->GetGlyphRangesDefault()
        );
    } else {
        font = io.Fonts->AddFontDefault();
    }

    if (unit_glyph_ranges != nullptr && file_exists(utf8_to_path(cjk_fallback_path))) {
        ImFontConfig merge_cfg;
        merge_cfg.MergeMode = true;
        merge_cfg.OversampleH = 1;
        merge_cfg.OversampleV = 1;
        merge_cfg.PixelSnapH = true;
        io.Fonts->AddFontFromFileTTF(
            cjk_fallback_path.c_str(),
            font_size_px * 0.85f,
            &merge_cfg,
            unit_glyph_ranges
        );
    }
    return font;
}

[[nodiscard]] ImVec2 compute_panic_jitter(std::uint32_t seed, float scale) noexcept {
    const float amp = kPanicJitterAmplitudePx * scale;
    const float dx = (static_cast<float>(static_cast<int>(seed % 3U) - 1)) * amp;
    const float dy = (static_cast<float>(static_cast<int>((seed / 3U) % 3U) - 1)) * (amp * 0.6f);
    return ImVec2(dx, dy);
}

}  // namespace

HudHostApplication::HudHostApplication(DeadlineAppController& controller)
    : controller_(controller) {}

HudHostApplication::~HudHostApplication() {
    shutdown_all();
}

float HudHostApplication::scaled_px(float logical_px) const noexcept {
    return logical_px * dpi_scale_;
}

bool HudHostApplication::is_in_post_drag_cooldown() const noexcept {
    return is_dragging_window_ ||
           ((current_utc_epoch_ms() - last_drag_end_epoch_ms_) < kPostDragClickCooldownMs);
}

void HudHostApplication::apply_imgui_style_for_dpi() const {
    ImGuiStyle& style = ImGui::GetStyle();
    style = ImGuiStyle();
    ImGui::StyleColorsLight(&style);
    style.WindowRounding = 10.0f;
    style.FrameRounding = 5.0f;
    style.PopupRounding = 6.0f;
    style.ScaleAllSizes(dpi_scale_);
}

void HudHostApplication::prepare_secondary_dialog_window(
    float logical_width,
    float logical_height
) const {
    ImGuiWindowClass dialog_class;
    dialog_class.ViewportFlagsOverrideSet = ImGuiViewportFlags_TopMost;
    ImGui::SetNextWindowClass(&dialog_class);

    const float width = scaled_px(logical_width);
    const float height = scaled_px(logical_height);
    ImGui::SetNextWindowSize(ImVec2(width, height), ImGuiCond_FirstUseEver);

    RECT work_area{};
    ::SystemParametersInfoW(SPI_GETWORKAREA, 0, &work_area, 0);
    const float center_x =
        (static_cast<float>(work_area.left + work_area.right) * 0.5f) - (width * 0.5f);
    const float center_y =
        (static_cast<float>(work_area.top + work_area.bottom) * 0.5f) - (height * 0.5f);
    ImGui::SetNextWindowPos(ImVec2(center_x, center_y), ImGuiCond_Appearing);
}

void HudHostApplication::start_tracking_hud_press() noexcept {
    if (hwnd_ == nullptr ||
        !can_start_hud_drag_ ||
        controller_.config().display.click_through) {
        hud_lbutton_pressed_ = false;
        return;
    }

    POINT cursor{};
    RECT rect{};
    if (::GetCursorPos(&cursor) == 0 || ::GetWindowRect(hwnd_, &rect) == 0) {
        hud_lbutton_pressed_ = false;
        return;
    }

    hud_lbutton_pressed_ = true;
    is_dragging_window_ = false;
    drag_start_cursor_x_ = cursor.x;
    drag_start_cursor_y_ = cursor.y;
    drag_start_window_x_ = rect.left;
    drag_start_window_y_ = rect.top;
    last_applied_window_x_ = rect.left;
    last_applied_window_y_ = rect.top;

    if (::GetCapture() != hwnd_) {
        ::SetCapture(hwnd_);
    }
}

// Drive position directly via physical screen cursor delta so borderless layered HUD always drags.
void HudHostApplication::update_window_drag_from_cursor() noexcept {
    if (!hud_lbutton_pressed_ || hwnd_ == nullptr) {
        return;
    }

    if ((::GetAsyncKeyState(VK_LBUTTON) & 0x8000) == 0) {
        finish_window_drag();
        return;
    }

    POINT cursor{};
    if (::GetCursorPos(&cursor) == 0) {
        return;
    }

    const std::int32_t delta_x = cursor.x - drag_start_cursor_x_;
    const std::int32_t delta_y = cursor.y - drag_start_cursor_y_;
    const std::int32_t threshold =
        static_cast<std::int32_t>(std::ceil(scaled_px(kDragStartThresholdPx)));

    if (!is_dragging_window_ &&
        (std::abs(delta_x) >= threshold || std::abs(delta_y) >= threshold)) {
        is_dragging_window_ = true;
    }

    if (!is_dragging_window_) {
        return;
    }

    const std::int32_t next_x = drag_start_window_x_ + delta_x;
    const std::int32_t next_y = drag_start_window_y_ + delta_y;
    if (next_x == last_applied_window_x_ && next_y == last_applied_window_y_) {
        return;
    }

    last_applied_window_x_ = next_x;
    last_applied_window_y_ = next_y;
    ::SetWindowPos(
        hwnd_,
        nullptr,
        next_x,
        next_y,
        0,
        0,
        SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE
    );
}

void HudHostApplication::finish_window_drag() {
    if (!hud_lbutton_pressed_ && !is_dragging_window_) {
        return;
    }

    const bool did_move = is_dragging_window_;
    hud_lbutton_pressed_ = false;
    is_dragging_window_ = false;

    if (hwnd_ != nullptr && ::GetCapture() == hwnd_) {
        ::ReleaseCapture();
    }

    if (!did_move || hwnd_ == nullptr) {
        return;
    }

    const std::int64_t now_ms = current_utc_epoch_ms();
    last_drag_end_epoch_ms_ = now_ms;
    last_interaction_epoch_ms_ = now_ms;

    RECT rect{};
    if (::GetWindowRect(hwnd_, &rect) != 0) {
        try {
            controller_.update_window_position(rect.left, rect.top);
        } catch (const std::exception& err) {
            emit_diagnostic_trace("FinishWindowDrag", err.what());
        }
    }
}

int HudHostApplication::run() {
    overdue_drawer_expanded_ = controller_.config().display.overdue_expanded_default;

    initialize_win32_window();
    initialize_d3d11_device();
    initialize_tray_icon();
    initialize_imgui_context();
    apply_window_flags_from_config();

    ::ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    ::UpdateWindow(hwnd_);

    MSG msg{};
    while (!should_exit_) {
        while (::PeekMessageW(&msg, nullptr, 0U, 0U, PM_REMOVE) != 0) {
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) {
                should_exit_ = true;
            }
        }
        if (should_exit_) {
            break;
        }

        if (pending_resize_width_ > 0 && pending_resize_height_ > 0) {
            release_render_target();
            swap_chain_->ResizeBuffers(
                0, pending_resize_width_, pending_resize_height_, DXGI_FORMAT_UNKNOWN, 0
            );
            pending_resize_width_ = 0;
            pending_resize_height_ = 0;
            create_render_target();
        }

        if (fonts_dirty_) {
            apply_imgui_style_for_dpi();
            ImGui_ImplDX11_InvalidateDeviceObjects();
            rebuild_font_atlas();
            ImGui_ImplDX11_CreateDeviceObjects();
            ImGui::GetIO().Fonts->ClearInputData();
            ImGui::GetIO().Fonts->ClearTexData();
            fonts_dirty_ = false;
        }

        update_window_drag_from_cursor();

        const std::int64_t now_ms = current_utc_epoch_ms();
        controller_.tick_background_sync(now_ms);
        const HudRenderModel render_model = controller_.build_render_model(now_ms);

        render_frame();
        wait_for_next_frame(render_model);
    }

    shutdown_all();
    return 0;
}

std::intptr_t __stdcall HudHostApplication::static_wnd_proc(
    HWND__* hwnd,
    unsigned int message,
    std::uintptr_t wparam,
    std::intptr_t lparam
) {
    HudHostApplication* instance = nullptr;
    if (message == WM_NCCREATE) {
        const auto* create_struct = reinterpret_cast<const CREATESTRUCTW*>(lparam);
        instance = static_cast<HudHostApplication*>(create_struct->lpCreateParams);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(instance));
    } else {
        instance = reinterpret_cast<HudHostApplication*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (instance != nullptr) {
        return instance->handle_window_message(hwnd, message, wparam, lparam);
    }
    return ::DefWindowProcW(hwnd, message, wparam, lparam);
}

std::intptr_t HudHostApplication::handle_window_message(
    HWND__* hwnd,
    unsigned int message,
    std::uintptr_t wparam,
    std::intptr_t lparam
) {
    if (ImGui_ImplWin32_WndProcHandler(hwnd, message, wparam, lparam) != 0) {
        last_interaction_epoch_ms_ = current_utc_epoch_ms();
        return 1;
    }

    switch (message) {
        case WM_LBUTTONDOWN:
            last_interaction_epoch_ms_ = current_utc_epoch_ms();
            start_tracking_hud_press();
            break;

        case WM_MOUSEMOVE:
            last_interaction_epoch_ms_ = current_utc_epoch_ms();
            update_window_drag_from_cursor();
            break;

        case WM_LBUTTONUP:
            last_interaction_epoch_ms_ = current_utc_epoch_ms();
            finish_window_drag();
            break;

        case WM_CAPTURECHANGED:
            if (reinterpret_cast<HWND>(lparam) != hwnd) {
                finish_window_drag();
            }
            break;

        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP:
        case WM_MOUSEWHEEL:
        case WM_KEYDOWN:
        case WM_CHAR:
            last_interaction_epoch_ms_ = current_utc_epoch_ms();
            break;

        case WM_DPICHANGED: {
            const UINT next_dpi = HIWORD(wparam);
            if (next_dpi > 0U) {
                dpi_scale_ = std::clamp(
                    static_cast<float>(next_dpi) / kBaseDpi, kMinDpiScale, kMaxDpiScale
                );
                fonts_dirty_ = true;
            }
            const auto* suggested = reinterpret_cast<const RECT*>(lparam);
            if (suggested != nullptr) {
                ::SetWindowPos(
                    hwnd,
                    nullptr,
                    suggested->left,
                    suggested->top,
                    suggested->right - suggested->left,
                    suggested->bottom - suggested->top,
                    SWP_NOZORDER | SWP_NOACTIVATE
                );
            }
            return 0;
        }

        case WM_SIZE:
            if (wparam != SIZE_MINIMIZED) {
                pending_resize_width_ = LOWORD(lparam);
                pending_resize_height_ = HIWORD(lparam);
            }
            return 0;

        case WM_EXITSIZEMOVE: {
            RECT rect{};
            if (::GetWindowRect(hwnd, &rect) != 0) {
                try {
                    controller_.update_window_position(rect.left, rect.top);
                } catch (const std::exception& err) {
                    emit_diagnostic_trace("WM_EXITSIZEMOVE", err.what());
                }
            }
            return 0;
        }

        case kTrayCallbackMessage:
            if (lparam == WM_RBUTTONUP || lparam == WM_CONTEXTMENU) {
                show_tray_context_menu();
            } else if (lparam == WM_LBUTTONDBLCLK) {
                if (controller_.config().display.click_through) {
                    try {
                        controller_.set_click_through(false);
                        apply_window_flags_from_config();
                    } catch (const std::exception& err) {
                        emit_diagnostic_trace("TrayDoubleClick", err.what());
                    }
                }
                ::SetForegroundWindow(hwnd);
            }
            return 0;

        case WM_COMMAND:
            handle_tray_command(LOWORD(wparam));
            return 0;

        case WM_DESTROY:
            ::PostQuitMessage(0);
            return 0;

        default:
            break;
    }

    return ::DefWindowProcW(hwnd, message, wparam, lparam);
}

void HudHostApplication::initialize_win32_window() {
    const HINSTANCE instance = ::GetModuleHandleW(nullptr);
    WNDCLASSEXW window_class{};
    window_class.cbSize = sizeof(WNDCLASSEXW);
    window_class.style = CS_CLASSDC | CS_DBLCLKS;
    window_class.lpfnWndProc = &HudHostApplication::static_wnd_proc;
    window_class.hInstance = instance;
    window_class.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
    window_class.lpszClassName = kWindowClassName;
    ::RegisterClassExW(&window_class);

    const DisplayConfig& display = controller_.config().display;
    const std::wstring wide_title = utf8_to_wide(controller_.locale().app_title);

    DWORD ex_style = WS_EX_TOOLWINDOW | WS_EX_LAYERED;
    if (display.always_on_top) {
        ex_style |= WS_EX_TOPMOST;
    }
    if (display.click_through) {
        ex_style |= WS_EX_TRANSPARENT;
    }

    hwnd_ = ::CreateWindowExW(
        ex_style,
        kWindowClassName,
        wide_title.c_str(),
        WS_POPUP,
        display.window_pos_x,
        display.window_pos_y,
        display.window_width,
        display.window_height,
        nullptr,
        nullptr,
        instance,
        this
    );
    if (hwnd_ == nullptr) {
        throw DomainError(
            DomainErrorCode::SyncExecutionFailed,
            "Failed to create Win32 transparent HUD host window."
        );
    }

    dpi_scale_ = query_window_dpi_scale(hwnd_);

    const int physical_width =
        static_cast<int>(std::ceil(scaled_px(static_cast<float>(display.window_width))));
    const int physical_height =
        static_cast<int>(std::ceil(scaled_px(static_cast<float>(display.window_height))));

    RECT work_area{};
    ::SystemParametersInfoW(SPI_GETWORKAREA, 0, &work_area, 0);
    int initial_x = display.window_pos_x;
    int initial_y = display.window_pos_y;
    if (initial_x == constants::kDefaultWindowPosX && initial_y == constants::kDefaultWindowPosY) {
        initial_x = std::max<int>(work_area.left + 16, work_area.right - physical_width - 24);
        initial_y = work_area.top + 24;
    }

    ::SetWindowPos(
        hwnd_,
        nullptr,
        initial_x,
        initial_y,
        physical_width,
        physical_height,
        SWP_NOZORDER | SWP_NOACTIVATE
    );

    ::SetLayeredWindowAttributes(hwnd_, RGB(0, 0, 0), 255, LWA_ALPHA);
    const MARGINS full_glass{-1, -1, -1, -1};
    ::DwmExtendFrameIntoClientArea(hwnd_, &full_glass);
}

void HudHostApplication::initialize_d3d11_device() {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd_;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    D3D_FEATURE_LEVEL feature_level = D3D_FEATURE_LEVEL_11_0;
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};

    HRESULT hr = ::D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2,
        D3D11_SDK_VERSION, &sd, &swap_chain_, &d3d_device_, &feature_level, &d3d_context_
    );
    if (FAILED(hr)) {
        hr = ::D3D11CreateDeviceAndSwapChain(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels, 2,
            D3D11_SDK_VERSION, &sd, &swap_chain_, &d3d_device_, &feature_level, &d3d_context_
        );
    }
    if (FAILED(hr)) {
        throw DomainError(
            DomainErrorCode::SyncExecutionFailed,
            "Failed to initialize DirectX 11 device and swap chain."
        );
    }

    create_render_target();
}

void HudHostApplication::create_render_target() {
    ID3D11Texture2D* back_buffer = nullptr;
    if (SUCCEEDED(swap_chain_->GetBuffer(0, IID_PPV_ARGS(&back_buffer))) && back_buffer != nullptr) {
        d3d_device_->CreateRenderTargetView(back_buffer, nullptr, &render_target_view_);
        back_buffer->Release();
    }
}

void HudHostApplication::release_render_target() {
    if (render_target_view_ != nullptr) {
        render_target_view_->Release();
        render_target_view_ = nullptr;
    }
}

void HudHostApplication::initialize_tray_icon() {
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(NOTIFYICONDATAW);
    nid.hWnd = hwnd_;
    nid.uID = kTrayIconId;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = kTrayCallbackMessage;
    nid.hIcon = ::LoadIconW(nullptr, IDI_APPLICATION);

    const std::wstring tip = utf8_to_wide(controller_.locale().app_title);
    const std::size_t tip_len = std::min<std::size_t>(tip.size(), 127);
    std::wmemcpy(nid.szTip, tip.c_str(), tip_len);
    nid.szTip[tip_len] = L'\0';

    if (::Shell_NotifyIconW(NIM_ADD, &nid) != FALSE) {
        tray_icon_installed_ = true;
    }
}

void HudHostApplication::remove_tray_icon() {
    if (!tray_icon_installed_ || hwnd_ == nullptr) {
        return;
    }
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(NOTIFYICONDATAW);
    nid.hWnd = hwnd_;
    nid.uID = kTrayIconId;
    ::Shell_NotifyIconW(NIM_DELETE, &nid);
    tray_icon_installed_ = false;
}

void HudHostApplication::initialize_imgui_context() {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();

    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;

    apply_imgui_style_for_dpi();
    sync_required_glyphs();
    rebuild_font_atlas();
    fonts_dirty_ = false;

    ImGui_ImplWin32_Init(hwnd_);
    ImGui_ImplDX11_Init(d3d_device_, d3d_context_);
    ImGui_ImplDX11_CreateDeviceObjects();
    io.Fonts->ClearInputData();
    io.Fonts->ClearTexData();
}

void HudHostApplication::sync_required_glyphs() {
    bool needs_rebuild = collect_locale_codepoints(controller_.locale(), baked_non_ascii_codepoints_);
    for (const DeadlineRecord& record : controller_.merged_records()) {
        if (collect_bmp_non_ascii_codepoints(record.title, baked_non_ascii_codepoints_)) {
            needs_rebuild = true;
        }
        if (collect_bmp_non_ascii_codepoints(record.category, baked_non_ascii_codepoints_)) {
            needs_rebuild = true;
        }
    }
    if (collect_bmp_non_ascii_codepoints(controller_.last_error(), baked_non_ascii_codepoints_)) {
        needs_rebuild = true;
    }
    if (editor_state_.open) {
        if (collect_bmp_non_ascii_codepoints(editor_state_.title_buffer.data(), baked_non_ascii_codepoints_)) {
            needs_rebuild = true;
        }
        if (collect_bmp_non_ascii_codepoints(editor_state_.category_buffer.data(), baked_non_ascii_codepoints_)) {
            needs_rebuild = true;
        }
    }
    if (manager_state_.open) {
        if (collect_bmp_non_ascii_codepoints(manager_state_.search_buffer.data(), baked_non_ascii_codepoints_)) {
            needs_rebuild = true;
        }
    }
    if (needs_rebuild) {
        fonts_dirty_ = true;
    }
}

void HudHostApplication::rebuild_font_atlas() {
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->Clear();

    const DisplayConfig& display = controller_.config().display;
    const LocaleStrings& locale = controller_.locale();
    const float base_size = scaled_px(display.base_font_size_px);

    static const ImWchar kCjkPunctuationRanges[] = {
        0x3000, 0x303F,
        0xFF00, 0xFFEF,
        0
    };
    ImVector<ImWchar> title_glyph_ranges;
    {
        ImFontGlyphRangesBuilder builder;
        builder.AddRanges(io.Fonts->GetGlyphRangesDefault());
        builder.AddRanges(kCjkPunctuationRanges);
        for (const std::uint32_t cp : baked_non_ascii_codepoints_) {
            builder.AddChar(static_cast<ImWchar>(cp));
        }
        builder.BuildRanges(&title_glyph_ranges);
    }

    ImVector<ImWchar> unit_glyph_ranges;
    const std::string non_ascii_units = collect_non_ascii_utf8({
        locale.unit_month,
        locale.unit_week,
        locale.unit_day
    });
    if (!non_ascii_units.empty()) {
        ImFontGlyphRangesBuilder builder;
        builder.AddText(non_ascii_units.c_str());
        builder.BuildRanges(&unit_glyph_ranges);
    }
    const ImWchar* unit_ranges_ptr =
        unit_glyph_ranges.empty() ? nullptr : unit_glyph_ranges.Data;

    title_font_ = load_title_cjk_font(
        io, display.title_font_path, base_size, title_glyph_ranges.Data
    );
    digits_font_ = load_monospace_digits_font(
        io,
        display.digits_font_path,
        display.title_font_path,
        base_size * visual_constants::kSecondaryDigitsFontScale,
        unit_ranges_ptr
    );
    focal_digits_font_ = load_monospace_digits_font(
        io,
        display.digits_font_path,
        display.title_font_path,
        base_size * visual_constants::kFocalDigitsFontScale,
        unit_ranges_ptr
    );
    io.FontDefault = title_font_;
    io.Fonts->Build();
}

void HudHostApplication::shutdown_all() {
    remove_tray_icon();

    if (ImGui::GetCurrentContext() != nullptr) {
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
    }

    release_render_target();
    if (swap_chain_ != nullptr) {
        swap_chain_->Release();
        swap_chain_ = nullptr;
    }
    if (d3d_context_ != nullptr) {
        d3d_context_->Release();
        d3d_context_ = nullptr;
    }
    if (d3d_device_ != nullptr) {
        d3d_device_->Release();
        d3d_device_ = nullptr;
    }
    if (hwnd_ != nullptr) {
        ::DestroyWindow(hwnd_);
        hwnd_ = nullptr;
        ::UnregisterClassW(kWindowClassName, ::GetModuleHandleW(nullptr));
    }
}

void HudHostApplication::apply_window_flags_from_config() {
    if (hwnd_ == nullptr) {
        return;
    }
    const DisplayConfig& display = controller_.config().display;
    LONG_PTR ex_style = ::GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
    ex_style |= (WS_EX_TOOLWINDOW | WS_EX_LAYERED);
    if (display.click_through) {
        ex_style |= WS_EX_TRANSPARENT;
    } else {
        ex_style &= ~static_cast<LONG_PTR>(WS_EX_TRANSPARENT);
    }
    ::SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex_style);

    const HWND z_order = display.always_on_top ? HWND_TOPMOST : HWND_NOTOPMOST;
    ::SetWindowPos(
        hwnd_,
        z_order,
        0,
        0,
        0,
        0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED
    );
}

void HudHostApplication::show_tray_context_menu() {
    HMENU menu = ::CreatePopupMenu();
    if (menu == nullptr) {
        return;
    }

    const LocaleStrings& locale = controller_.locale();
    const std::wstring click_label = utf8_to_wide(
        controller_.config().display.click_through
            ? locale.tray_disable_click_through
            : locale.tray_enable_click_through
    );

    ::AppendMenuW(menu, MF_STRING, kCmdTrayToggleClickThrough, click_label.c_str());
    ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    ::AppendMenuW(menu, MF_STRING, kCmdTrayAddDeadline, utf8_to_wide(locale.action_add_deadline).c_str());
    ::AppendMenuW(menu, MF_STRING, kCmdTrayOpenManager, utf8_to_wide(locale.action_open_manager).c_str());
    ::AppendMenuW(menu, MF_STRING, kCmdTraySyncNow, utf8_to_wide(locale.action_sync_now).c_str());
    ::AppendMenuW(menu, MF_STRING, kCmdTrayOpenSettings, utf8_to_wide(locale.action_open_settings).c_str());
    ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    ::AppendMenuW(menu, MF_STRING, kCmdTrayExit, utf8_to_wide(locale.tray_exit_app).c_str());

    POINT cursor{};
    ::GetCursorPos(&cursor);
    ::SetForegroundWindow(hwnd_);
    ::TrackPopupMenu(menu, TPM_RIGHTBUTTON, cursor.x, cursor.y, 0, hwnd_, nullptr);
    ::PostMessageW(hwnd_, WM_NULL, 0, 0);
    ::DestroyMenu(menu);
}

void HudHostApplication::handle_tray_command(unsigned int command_id) {
    last_interaction_epoch_ms_ = current_utc_epoch_ms();
    switch (command_id) {
        case kCmdTrayToggleClickThrough:
            try {
                controller_.set_click_through(!controller_.config().display.click_through);
                apply_window_flags_from_config();
            } catch (const std::exception& err) {
                emit_diagnostic_trace("TrayToggleClickThrough", err.what());
            }
            break;
        case kCmdTrayAddDeadline:
            open_create_dialog();
            break;
        case kCmdTrayOpenManager:
            open_manager_window();
            break;
        case kCmdTraySyncNow:
            controller_.trigger_sync(SyncRunMode::Sync);
            break;
        case kCmdTrayOpenSettings:
            open_settings_window();
            break;
        case kCmdTrayExit:
            should_exit_ = true;
            break;
        default:
            break;
    }
}

void HudHostApplication::open_create_dialog() {
    editor_state_ = EditorDialogState{};
    editor_state_.open = true;
    editor_state_.mode = EditorMode::Create;
    editor_state_.due_parts =
        epoch_ms_to_local_parts(current_utc_epoch_ms() + constants::kDeferOneDayMs);
    editor_state_.due_parts.second = 0;
    editor_state_.priority_index = priority_to_index(Priority::Normal);
}

void HudHostApplication::open_edit_dialog(std::string_view deadline_id) {
    const std::optional<DeadlineRecord> target = controller_.find_record_by_id(deadline_id);
    if (!target.has_value()) {
        return;
    }

    editor_state_ = EditorDialogState{};
    editor_state_.open = true;
    editor_state_.mode = EditorMode::Edit;
    editor_state_.editing_deadline_id = target->deadline_id;
    copy_utf8_to_buffer(target->title, editor_state_.title_buffer);
    copy_utf8_to_buffer(target->category, editor_state_.category_buffer);
    copy_utf8_to_buffer(target->source_url, editor_state_.source_url_buffer);
    editor_state_.due_parts = epoch_ms_to_local_parts(target->due_at_epoch_ms);
    editor_state_.is_all_day = target->is_all_day;
    editor_state_.priority_index = priority_to_index(target->priority);
}

void HudHostApplication::open_manager_window() {
    manager_state_.open = true;
    manager_state_.pending_purge_id.clear();
}

void HudHostApplication::open_settings_window() {
    settings_state_.open = true;
    settings_state_.draft = controller_.config();
    settings_state_.validation_error.clear();
    sync_settings_buffers_from_draft(settings_state_);
}

void HudHostApplication::render_frame() {
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();

    const std::int64_t now_ms = current_utc_epoch_ms();
    const HudRenderModel render_model = controller_.build_render_model(now_ms);
    if (render_model.requires_high_frequency_render) {
        ++scramble_frame_seed_;
    }

    render_main_hud(render_model, now_ms);
    render_deadline_editor_window();
    render_manager_window();
    render_settings_window();
    sync_required_glyphs();

    ImGui::Render();

    const float clear_rgba[4] = {
        render_model.canvas_clear_color.red,
        render_model.canvas_clear_color.green,
        render_model.canvas_clear_color.blue,
        render_model.canvas_clear_color.alpha
    };
    d3d_context_->OMSetRenderTargets(1, &render_target_view_, nullptr);
    d3d_context_->ClearRenderTargetView(render_target_view_, clear_rgba);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

    if ((ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable) != 0) {
        ImGui::UpdatePlatformWindows();
        ImGui::RenderPlatformWindowsDefault();
    }

    swap_chain_->Present(1, 0);
}

void HudHostApplication::render_main_hud(const HudRenderModel& model, std::int64_t now_epoch_ms) {
    const ImGuiViewport* main_vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(main_vp->Pos);
    ImGui::SetNextWindowSize(main_vp->Size);
    ImGui::SetNextWindowViewport(main_vp->ID);

    constexpr ImGuiWindowFlags kHudFlags =
        ImGuiWindowFlags_NoDecoration |
        ImGuiWindowFlags_NoBackground |
        ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoScrollbar |
        ImGuiWindowFlags_NoScrollWithMouse |
        ImGuiWindowFlags_NoDocking;

    non_draggable_control_hovered_ = false;

    const float outer_pad = scaled_px(kHudOuterPaddingPx);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(outer_pad, outer_pad));
    ImGui::Begin("##MainDeadlineHud", nullptr, kHudFlags);

    main_hud_hovered_ = ImGui::IsWindowHovered(
        ImGuiHoveredFlags_RootAndChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByPopup
    );
    if (main_hud_hovered_) {
        last_hud_hover_epoch_ms_ = now_epoch_ms;
    }

    const bool toolbar_visible =
        !controller_.config().display.click_through &&
        (main_hud_hovered_ ||
         is_dragging_window_ ||
         ((now_epoch_ms - last_hud_hover_epoch_ms_) < kToolbarLingerDurationMs));

    if (toolbar_visible) {
        render_hover_toolbar(model);
        ImGui::Dummy(ImVec2(0.0f, scaled_px(6.0f)));
    }

    render_error_banner();

    const float card_width = std::max(scaled_px(180.0f), ImGui::GetContentRegionAvail().x);
    const float spacing = scaled_px(model.card_spacing_px);

    if (model.overdue_drawer.visible) {
        render_overdue_drawer(model.overdue_drawer);
        if (!model.upcoming_cards.empty()) {
            ImGui::Dummy(ImVec2(0.0f, spacing));
        }
    }

    for (std::size_t idx = 0; idx < model.upcoming_cards.size(); ++idx) {
        render_deadline_card(model.upcoming_cards[idx], card_width);
        if (idx + 1 < model.upcoming_cards.size()) {
            ImGui::Dummy(ImVec2(0.0f, spacing));
        }
    }

    if (model.show_empty_state) {
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        const float box_height = ImGui::GetTextLineHeight() + scaled_px(28.0f);
        const ImVec2 size(card_width, box_height);

        const bool clicked_empty = ImGui::InvisibleButton("##EmptyStateAddCard", size);
        const bool empty_hovered = ImGui::IsItemHovered();

        draw->AddRectFilled(
            pos,
            ImVec2(pos.x + size.x, pos.y + size.y),
            empty_hovered ? IM_COL32(255, 255, 255, 225) : IM_COL32(245, 247, 250, 195),
            scaled_px(visual_constants::kCardCornerRadiusPx)
        );
        draw->AddRect(
            pos,
            ImVec2(pos.x + size.x, pos.y + size.y),
            IM_COL32(0, 0, 0, 110),
            scaled_px(visual_constants::kCardCornerRadiusPx),
            0,
            scaled_px(1.5f)
        );

        const float text_y = pos.y + ((size.y - ImGui::GetTextLineHeight()) * 0.5f);
        ImGui::SetCursorScreenPos(ImVec2(pos.x + scaled_px(kCardInnerPaddingXPx), text_y));
        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(0, 0, 0, 225));
        ImGui::TextUnformatted(model.empty_state_text.c_str());
        ImGui::PopStyleColor();
        ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + size.y));

        if (clicked_empty && !is_in_post_drag_cooldown()) {
            open_create_dialog();
        }
    }

    if (model.show_hidden_hint && toolbar_visible) {
        ImGui::Dummy(ImVec2(0.0f, scaled_px(6.0f)));
        ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(255, 255, 255, 210));
        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(0, 0, 0, 235));
        if (ImGui::Button(model.hidden_hint_text.c_str(), ImVec2(card_width, 0.0f))) {
            open_manager_window();
        }
        if (ImGui::IsItemHovered()) {
            non_draggable_control_hovered_ = true;
        }
        ImGui::PopStyleColor(2);
    }

    const bool popup_open = ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
    can_start_hud_drag_ =
        !controller_.config().display.click_through &&
        !popup_open &&
        !non_draggable_control_hovered_;

    const float desired_height = ImGui::GetCursorPosY() + outer_pad + scaled_px(10.0f);
    ImGui::End();
    ImGui::PopStyleVar();

    sync_hud_window_height(desired_height);
}

void HudHostApplication::render_hover_toolbar(const HudRenderModel& model) {
    const LocaleStrings& locale = controller_.locale();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec2 bar_pos = ImGui::GetCursorScreenPos();
    const float bar_width = ImGui::GetContentRegionAvail().x;
    const float btn_size = scaled_px(kToolbarButtonSizePx);
    const float btn_gap = scaled_px(5.0f);
    const float bar_height =
        std::max(btn_size + scaled_px(10.0f), ImGui::GetTextLineHeight() + scaled_px(12.0f));

    draw->AddRectFilled(
        bar_pos,
        ImVec2(bar_pos.x + bar_width, bar_pos.y + bar_height),
        IM_COL32(250, 252, 255, 238),
        scaled_px(8.0f)
    );
    draw->AddRect(
        bar_pos,
        ImVec2(bar_pos.x + bar_width, bar_pos.y + bar_height),
        IM_COL32(0, 0, 0, 95),
        scaled_px(8.0f),
        0,
        scaled_px(1.2f)
    );

    const ImVec2 dot_center(bar_pos.x + scaled_px(14.0f), bar_pos.y + (bar_height * 0.5f));
    draw->AddCircleFilled(dot_center, scaled_px(5.5f), to_imu32(model.sync_indicator.dot_color));

    const float label_y = bar_pos.y + ((bar_height - ImGui::GetTextLineHeight()) * 0.5f);
    ImGui::SetCursorScreenPos(ImVec2(bar_pos.x + scaled_px(26.0f), label_y));
    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(0, 0, 0, 240));
    ImGui::TextUnformatted(model.sync_indicator.label.c_str());
    ImGui::PopStyleColor();

    const float buttons_total_width = (btn_size * 5.0f) + (btn_gap * 4.0f);
    const float btn_y = bar_pos.y + ((bar_height - btn_size) * 0.5f);
    ImGui::SetCursorScreenPos(
        ImVec2(bar_pos.x + bar_width - buttons_total_width - scaled_px(6.0f), btn_y)
    );

    if (render_toolbar_icon_button("##BtnAdd", ToolbarIcon::Add, locale.action_add_deadline, dpi_scale_)) {
        open_create_dialog();
    }
    if (ImGui::IsItemHovered()) {
        non_draggable_control_hovered_ = true;
    }

    ImGui::SameLine(0.0f, btn_gap);
    if (render_toolbar_icon_button("##BtnMgr", ToolbarIcon::Manager, locale.action_open_manager, dpi_scale_)) {
        open_manager_window();
    }
    if (ImGui::IsItemHovered()) {
        non_draggable_control_hovered_ = true;
    }

    ImGui::SameLine(0.0f, btn_gap);
    if (render_toolbar_icon_button("##BtnSync", ToolbarIcon::Sync, locale.action_sync_now, dpi_scale_)) {
        controller_.trigger_sync(SyncRunMode::Sync);
    }
    if (ImGui::IsItemHovered()) {
        non_draggable_control_hovered_ = true;
    }

    ImGui::SameLine(0.0f, btn_gap);
    if (render_toolbar_icon_button("##BtnCfg", ToolbarIcon::Settings, locale.action_open_settings, dpi_scale_)) {
        open_settings_window();
    }
    if (ImGui::IsItemHovered()) {
        non_draggable_control_hovered_ = true;
    }

    ImGui::SameLine(0.0f, btn_gap);
    if (render_toolbar_icon_button("##BtnPin", ToolbarIcon::Pin, locale.tray_enable_click_through, dpi_scale_)) {
        try {
            controller_.set_click_through(true);
            apply_window_flags_from_config();
        } catch (const std::exception& err) {
            emit_diagnostic_trace("ToolbarEnableClickThrough", err.what());
        }
    }
    if (ImGui::IsItemHovered()) {
        non_draggable_control_hovered_ = true;
    }

    ImGui::SetCursorScreenPos(ImVec2(bar_pos.x, bar_pos.y + bar_height));
}

void HudHostApplication::render_error_banner() {
    if (controller_.last_error().empty()) {
        return;
    }

    ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(255, 232, 232, 245));
    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(150, 0, 0, 255));
    ImGui::BeginChild("##ErrorBanner", ImVec2(0.0f, scaled_px(42.0f)), ImGuiChildFlags_Borders);
    ImGui::TextWrapped("%s", controller_.last_error().c_str());
    ImGui::SameLine(ImGui::GetWindowWidth() - scaled_px(32.0f));
    if (ImGui::SmallButton("X##DismissErr")) {
        controller_.clear_last_error();
    }
    if (ImGui::IsItemHovered()) {
        non_draggable_control_hovered_ = true;
    }
    ImGui::EndChild();
    ImGui::PopStyleColor(2);
    ImGui::Dummy(ImVec2(0.0f, scaled_px(6.0f)));
}

void HudHostApplication::render_overdue_drawer(const OverdueDrawerVisual& drawer) {
    const float drawer_width = ImGui::GetContentRegionAvail().x;
    const float header_height = ImGui::GetTextLineHeight() + scaled_px(20.0f);
    const ImVec2 header_pos = ImGui::GetCursorScreenPos();
    const float corner_radius = scaled_px(drawer.corner_radius_px);
    ImDrawList* draw = ImGui::GetWindowDrawList();

    draw->AddRectFilled(
        header_pos,
        ImVec2(header_pos.x + drawer_width, header_pos.y + header_height),
        to_imu32(drawer.background_color),
        corner_radius
    );
    if (drawer.border_thickness_px > 0.0f) {
        draw->AddRect(
            header_pos,
            ImVec2(header_pos.x + drawer_width, header_pos.y + header_height),
            to_imu32(drawer.border_color),
            corner_radius,
            0,
            scaled_px(drawer.border_thickness_px)
        );
    }

    ImGui::SetCursorScreenPos(header_pos);
    const bool clicked_drawer =
        ImGui::InvisibleButton("##OverdueDrawerToggle", ImVec2(drawer_width, header_height));
    if (clicked_drawer && !is_in_post_drag_cooldown()) {
        overdue_drawer_expanded_ = !overdue_drawer_expanded_;
        last_interaction_epoch_ms_ = current_utc_epoch_ms();
    }

    const ImVec2 icon_origin(
        header_pos.x + scaled_px(12.0f),
        header_pos.y + ((header_height - scaled_px(10.0f)) * 0.5f)
    );
    const ImU32 icon_color = to_imu32(drawer.text_color);
    if (overdue_drawer_expanded_) {
        draw_expanded_triangle(draw, icon_origin, dpi_scale_, icon_color);
    } else {
        draw_collapsed_triangle(draw, icon_origin, dpi_scale_, icon_color);
    }

    const float text_y = header_pos.y + ((header_height - ImGui::GetTextLineHeight()) * 0.5f);
    ImGui::PushStyleColor(ImGuiCol_Text, to_imvec4(drawer.text_color));
    ImGui::SetCursorScreenPos(ImVec2(header_pos.x + scaled_px(30.0f), text_y));
    ImGui::TextUnformatted(drawer.header_text.c_str());

    if (!overdue_drawer_expanded_) {
        const ImVec2 hint_size = ImGui::CalcTextSize(drawer.expand_hint_text.c_str());
        ImGui::SetCursorScreenPos(
            ImVec2(header_pos.x + drawer_width - hint_size.x - scaled_px(14.0f), text_y)
        );
        ImGui::TextUnformatted(drawer.expand_hint_text.c_str());
    }
    ImGui::PopStyleColor();

    ImGui::SetCursorScreenPos(ImVec2(header_pos.x, header_pos.y + header_height));
    if (!overdue_drawer_expanded_) {
        return;
    }

    ImGui::Dummy(ImVec2(0.0f, scaled_px(6.0f)));
    const float row_height = ImGui::GetTextLineHeight() + scaled_px(28.0f);
    const float row_gap = scaled_px(6.0f);
    const float child_height =
        drawer.requires_scroll
            ? (static_cast<float>(drawer.max_visible_before_scroll) * (row_height + row_gap))
            : (static_cast<float>(drawer.items.size()) * (row_height + row_gap));

    ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(0, 0, 0, 0));
    ImGui::BeginChild("##OverdueDrawerList", ImVec2(drawer_width, child_height), ImGuiChildFlags_None);
    const float inner_width = ImGui::GetContentRegionAvail().x;
    for (std::size_t idx = 0; idx < drawer.items.size(); ++idx) {
        render_deadline_card(drawer.items[idx], inner_width);
        if (idx + 1 < drawer.items.size()) {
            ImGui::Dummy(ImVec2(0.0f, row_gap));
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

void HudHostApplication::render_deadline_card(const DeadlineCardVisual& card, float card_width) {
    ImGui::PushID(card.deadline_id.c_str());

    const std::string display_digits =
        card.enable_subsecond_scramble
            ? append_decorative_subseconds(card.countdown_text, scramble_frame_seed_)
            : card.countdown_text;

    ImFont* chosen_digits_font = card.is_primary_focal ? focal_digits_font_ : digits_font_;
    const float pad_x = scaled_px(kCardInnerPaddingXPx);
    const float pad_y = scaled_px(kCardInnerPaddingYPx);
    const float corner_radius = scaled_px(card.corner_radius_px);
    const float title_height = ImGui::GetTextLineHeight();
    const float digits_height =
        (chosen_digits_font != nullptr) ? chosen_digits_font->FontSize : title_height;

    const float card_height = card.is_primary_focal
                                  ? (pad_y * 2.0f + title_height + digits_height + scaled_px(6.0f))
                                  : (pad_y * 2.0f + std::max(title_height, digits_height));

    const ImVec2 card_pos = ImGui::GetCursorScreenPos();
    const ImVec2 card_end(card_pos.x + card_width, card_pos.y + card_height);
    const ImVec2 jitter =
        card.enable_subsecond_scramble
            ? compute_panic_jitter(scramble_frame_seed_, dpi_scale_)
            : ImVec2(0.0f, 0.0f);
    ImDrawList* draw = ImGui::GetWindowDrawList();

    draw->AddRectFilled(card_pos, card_end, to_imu32(card.background_color), corner_radius);

    if (card.border_thickness_px > 0.0f) {
        RgbaColor border = card.border_color;
        if (card.enable_border_pulse) {
            const float phase = static_cast<float>(scramble_frame_seed_ % 24U) / 24.0f;
            border.alpha = 0.45f + (0.55f * std::fabs(std::sin(phase * 3.1415926f)));
        }
        draw->AddRect(
            card_pos,
            card_end,
            to_imu32(border),
            corner_radius,
            0,
            scaled_px(card.border_thickness_px)
        );
    }

    ImGui::SetCursorScreenPos(card_pos);
    ImGui::InvisibleButton("##CardHitArea", ImVec2(card_width, card_height));
    const bool card_hovered = ImGui::IsItemHovered();
    if (card_hovered &&
        !is_in_post_drag_cooldown() &&
        ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        open_edit_dialog(card.deadline_id);
    }
    render_card_context_menu(card);

    const std::string title_line =
        card.category.empty() ? card.title : ("[" + card.category + "] " + card.title);

    ImGui::PushStyleColor(ImGuiCol_Text, to_imvec4(card.text_color));
    if (card.is_primary_focal) {
        ImGui::SetCursorScreenPos(ImVec2(card_pos.x + pad_x, card_pos.y + pad_y));
        ImGui::TextUnformatted(title_line.c_str());

        if (!card.priority_label.empty()) {
            const std::string badge = "[" + card.priority_label + "]";
            const ImVec2 badge_size = ImGui::CalcTextSize(badge.c_str());
            ImGui::SetCursorScreenPos(
                ImVec2(card_pos.x + card_width - pad_x - badge_size.x, card_pos.y + pad_y)
            );
            ImGui::TextUnformatted(badge.c_str());
        }

        if (chosen_digits_font != nullptr) {
            ImGui::PushFont(chosen_digits_font);
        }
        const ImVec2 digits_size = ImGui::CalcTextSize(display_digits.c_str());
        ImGui::SetCursorScreenPos(
            ImVec2(
                card_pos.x + card_width - pad_x - digits_size.x + jitter.x,
                card_pos.y + pad_y + title_height + scaled_px(4.0f) + jitter.y
            )
        );
        ImGui::TextUnformatted(display_digits.c_str());
        if (chosen_digits_font != nullptr) {
            ImGui::PopFont();
        }
    } else {
        if (chosen_digits_font != nullptr) {
            ImGui::PushFont(chosen_digits_font);
        }
        const ImVec2 digits_size = ImGui::CalcTextSize(display_digits.c_str());
        if (chosen_digits_font != nullptr) {
            ImGui::PopFont();
        }

        const float max_title_x =
            card_pos.x + card_width - pad_x - digits_size.x - scaled_px(12.0f);
        const float text_y = card_pos.y + ((card_height - title_height) * 0.5f);
        draw->PushClipRect(
            ImVec2(card_pos.x + pad_x, card_pos.y),
            ImVec2(std::max(card_pos.x + pad_x + scaled_px(24.0f), max_title_x), card_end.y),
            true
        );
        ImGui::SetCursorScreenPos(ImVec2(card_pos.x + pad_x, text_y));
        ImGui::TextUnformatted(title_line.c_str());
        draw->PopClipRect();

        if (chosen_digits_font != nullptr) {
            ImGui::PushFont(chosen_digits_font);
        }
        const float digits_y = card_pos.y + ((card_height - digits_size.y) * 0.5f);
        ImGui::SetCursorScreenPos(
            ImVec2(card_pos.x + card_width - pad_x - digits_size.x + jitter.x, digits_y + jitter.y)
        );
        ImGui::TextUnformatted(display_digits.c_str());
        if (chosen_digits_font != nullptr) {
            ImGui::PopFont();
        }
    }
    ImGui::PopStyleColor();

    ImGui::SetCursorScreenPos(ImVec2(card_pos.x, card_end.y));
    ImGui::PopID();
}

void HudHostApplication::render_card_context_menu(const DeadlineCardVisual& card) {
    if (!ImGui::BeginPopupContextItem("##CardContextMenu")) {
        return;
    }

    const LocaleStrings& locale = controller_.locale();
    const std::int64_t now_ms = current_utc_epoch_ms();

    if (ImGui::MenuItem(locale.action_edit_deadline.c_str())) {
        open_edit_dialog(card.deadline_id);
    }

    try {
        if (ImGui::BeginMenu(locale.defer_menu_label.c_str())) {
            if (ImGui::MenuItem(locale.defer_plus_one_hour.c_str())) {
                controller_.defer_deadline_by({card.deadline_id, DeferInterval::OneHour, now_ms});
            }
            if (ImGui::MenuItem(locale.defer_plus_one_day.c_str())) {
                controller_.defer_deadline_by({card.deadline_id, DeferInterval::OneDay, now_ms});
            }
            if (ImGui::MenuItem(locale.defer_plus_one_week.c_str())) {
                controller_.defer_deadline_by({card.deadline_id, DeferInterval::OneWeek, now_ms});
            }
            ImGui::EndMenu();
        }

        if (ImGui::MenuItem(locale.action_mark_completed.c_str())) {
            controller_.complete_deadline({card.deadline_id, now_ms});
        }

        if (ImGui::MenuItem(locale.action_delete_deadline.c_str())) {
            controller_.soft_delete_by_id({card.deadline_id, now_ms});
        }
    } catch (const std::exception& err) {
        emit_diagnostic_trace("CardContextMenu", err.what());
    }

    if (!card.source_url.empty()) {
        ImGui::Separator();
        if (ImGui::MenuItem(locale.action_open_source_url.c_str())) {
            open_http_url_in_browser(card.source_url);
        }
    }

    ImGui::EndPopup();
}

void HudHostApplication::render_deadline_editor_window() {
    if (!editor_state_.open) {
        return;
    }

    const LocaleStrings& locale = controller_.locale();
    const std::string window_title =
        (editor_state_.mode == EditorMode::Create
             ? locale.action_add_deadline
             : locale.action_edit_deadline) +
        "###DeadlineEditorWindow";

    prepare_secondary_dialog_window(600.0f, 520.0f);
    if (!ImGui::Begin(window_title.c_str(), &editor_state_.open, ImGuiWindowFlags_NoDocking)) {
        ImGui::End();
        return;
    }

    const float label_col_width = scaled_px(120.0f);
    if (ImGui::BeginTable("##EditorBasicFields", 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("##Label", ImGuiTableColumnFlags_WidthFixed, label_col_width);
        ImGui::TableSetupColumn("##Control", ImGuiTableColumnFlags_WidthStretch);

        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(locale.form_title_label.c_str());
        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputText(
            "##TitleInput",
            editor_state_.title_buffer.data(),
            editor_state_.title_buffer.size()
        );

        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(locale.form_category_label.c_str());
        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputText(
            "##CategoryInput",
            editor_state_.category_buffer.data(),
            editor_state_.category_buffer.size()
        );

        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(locale.form_priority_label.c_str());
        ImGui::TableNextColumn();
        const char* priorities[] = {
            locale.priority_low.c_str(),
            locale.priority_normal.c_str(),
            locale.priority_high.c_str(),
            locale.priority_critical.c_str()
        };
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::Combo("##PriorityCombo", &editor_state_.priority_index, priorities, 4);

        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(locale.form_source_url_label.c_str());
        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputText(
            "##SourceUrlInput",
            editor_state_.source_url_buffer.data(),
            editor_state_.source_url_buffer.size()
        );

        ImGui::EndTable();
    }

    ImGui::Spacing();
    ImGui::SeparatorText(locale.form_due_date_label.c_str());

    const std::int64_t now_ms = current_utc_epoch_ms();
    if (ImGui::Button(locale.form_preset_today.c_str())) {
        editor_state_.due_parts = normalize_all_day_parts(epoch_ms_to_local_parts(now_ms));
    }
    ImGui::SameLine();
    if (ImGui::Button(locale.form_preset_tomorrow.c_str())) {
        editor_state_.due_parts =
            normalize_all_day_parts(epoch_ms_to_local_parts(now_ms + constants::kDeferOneDayMs));
    }
    ImGui::SameLine();
    if (ImGui::Button(locale.form_preset_plus_3_days.c_str())) {
        editor_state_.due_parts = normalize_all_day_parts(
            epoch_ms_to_local_parts(now_ms + (3 * constants::kDeferOneDayMs))
        );
    }
    ImGui::SameLine();
    if (ImGui::Button(locale.form_preset_next_week.c_str())) {
        editor_state_.due_parts =
            normalize_all_day_parts(epoch_ms_to_local_parts(now_ms + constants::kDeferOneWeekMs));
    }
    ImGui::SameLine();
    if (ImGui::Button(locale.defer_plus_one_hour.c_str())) {
        editor_state_.due_parts = epoch_ms_to_local_parts(now_ms + constants::kDeferOneHourMs);
        editor_state_.is_all_day = false;
    }

    const float frame_h = ImGui::GetFrameHeight();
    const float inner_gap = ImGui::GetStyle().ItemInnerSpacing.x;
    const float year_width =
        ImGui::CalcTextSize("2026").x + (frame_h * 2.0f) + (inner_gap * 6.0f) + scaled_px(18.0f);
    const float two_digit_width =
        ImGui::CalcTextSize("99").x + (frame_h * 2.0f) + (inner_gap * 6.0f) + scaled_px(18.0f);

    ImGui::Spacing();
    ImGui::SetNextItemWidth(year_width);
    if (ImGui::InputInt("Y##DueYear", &editor_state_.due_parts.year)) {
        editor_state_.due_parts.year =
            std::clamp(editor_state_.due_parts.year, kEditorMinYear, kEditorMaxYear);
    }
    ImGui::SameLine(0.0f, scaled_px(12.0f));
    ImGui::SetNextItemWidth(two_digit_width);
    if (ImGui::InputInt("M##DueMonth", &editor_state_.due_parts.month)) {
        editor_state_.due_parts.month = std::clamp(editor_state_.due_parts.month, 1, 12);
    }
    ImGui::SameLine(0.0f, scaled_px(12.0f));
    ImGui::SetNextItemWidth(two_digit_width);
    if (ImGui::InputInt("D##DueDay", &editor_state_.due_parts.day)) {
        editor_state_.due_parts.day = std::clamp(editor_state_.due_parts.day, 1, 31);
    }

    ImGui::Spacing();
    ImGui::Checkbox(locale.form_all_day_label.c_str(), &editor_state_.is_all_day);

    if (!editor_state_.is_all_day) {
        ImGui::Spacing();
        ImGui::SetNextItemWidth(two_digit_width);
        if (ImGui::InputInt("H##DueHour", &editor_state_.due_parts.hour)) {
            editor_state_.due_parts.hour = std::clamp(editor_state_.due_parts.hour, 0, 23);
        }
        ImGui::SameLine(0.0f, scaled_px(12.0f));
        ImGui::SetNextItemWidth(two_digit_width);
        if (ImGui::InputInt("Min##DueMin", &editor_state_.due_parts.minute)) {
            editor_state_.due_parts.minute = std::clamp(editor_state_.due_parts.minute, 0, 59);
        }
    }

    if (!editor_state_.validation_error.empty()) {
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(200, 20, 20, 255));
        ImGui::TextWrapped("%s", editor_state_.validation_error.c_str());
        ImGui::PopStyleColor();
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    const ImVec2 action_btn_size(scaled_px(110.0f), 0.0f);
    if (ImGui::Button(locale.action_confirm.c_str(), action_btn_size)) {
        try {
            const LocalDateTimeParts final_parts =
                editor_state_.is_all_day
                    ? normalize_all_day_parts(editor_state_.due_parts)
                    : editor_state_.due_parts;
            const std::int64_t due_ms = local_parts_to_epoch_ms(final_parts);
            const std::int64_t commit_now = current_utc_epoch_ms();

            if (editor_state_.mode == EditorMode::Create) {
                CreateDeadlineInput input;
                input.deadline_id = generate_local_deadline_id();
                input.title = editor_state_.title_buffer.data();
                input.due_at_epoch_ms = due_ms;
                input.now_epoch_ms = commit_now;
                input.is_all_day = editor_state_.is_all_day;
                input.category = editor_state_.category_buffer.data();
                input.priority = index_to_priority(editor_state_.priority_index);
                input.source_url = editor_state_.source_url_buffer.data();
                controller_.create_deadline(input);
            } else {
                EditDeadlineInput input;
                input.deadline_id = editor_state_.editing_deadline_id;
                input.title = editor_state_.title_buffer.data();
                input.due_at_epoch_ms = due_ms;
                input.now_epoch_ms = commit_now;
                input.is_all_day = editor_state_.is_all_day;
                input.category = editor_state_.category_buffer.data();
                input.priority = index_to_priority(editor_state_.priority_index);
                input.source_url = editor_state_.source_url_buffer.data();
                controller_.update_deadline(input);
            }

            editor_state_.open = false;
            editor_state_.validation_error.clear();
        } catch (const std::exception& err) {
            editor_state_.validation_error = err.what();
        }
    }
    ImGui::SameLine(0.0f, scaled_px(12.0f));
    if (ImGui::Button(locale.action_cancel.c_str(), action_btn_size)) {
        editor_state_.open = false;
    }

    ImGui::End();
}

void HudHostApplication::render_manager_window() {
    if (!manager_state_.open) {
        return;
    }

    const LocaleStrings& locale = controller_.locale();
    const std::string window_title = locale.manager_title + "###AllDeadlinesManagerWindow";
    prepare_secondary_dialog_window(820.0f, 520.0f);
    if (!ImGui::Begin(window_title.c_str(), &manager_state_.open, ImGuiWindowFlags_NoDocking)) {
        ImGui::End();
        return;
    }

    ImGui::SetNextItemWidth(scaled_px(320.0f));
    ImGui::InputTextWithHint(
        "##ManagerSearch",
        locale.manager_search_placeholder.c_str(),
        manager_state_.search_buffer.data(),
        manager_state_.search_buffer.size()
    );
    ImGui::SameLine();
    if (ImGui::Button(locale.action_add_deadline.c_str())) {
        open_create_dialog();
    }

    if (ImGui::BeginTabBar("##ManagerTabs")) {
        if (ImGui::BeginTabItem(locale.manager_tab_active.c_str())) {
            manager_state_.active_tab = ManagerTab::Active;
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(locale.manager_tab_completed.c_str())) {
            manager_state_.active_tab = ManagerTab::Completed;
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(locale.manager_tab_deleted.c_str())) {
            manager_state_.active_tab = ManagerTab::Deleted;
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(locale.manager_tab_all.c_str())) {
            manager_state_.active_tab = ManagerTab::All;
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }

    const std::vector<DeadlineRecord> rows = controller_.query_manager_records(
        {manager_state_.active_tab, manager_state_.search_buffer.data()}
    );
    const std::int64_t now_ms = current_utc_epoch_ms();

    constexpr ImGuiTableFlags kTableFlags =
        ImGuiTableFlags_Borders |
        ImGuiTableFlags_RowBg |
        ImGuiTableFlags_Resizable |
        ImGuiTableFlags_ScrollY;

    if (ImGui::BeginTable("##ManagerTable", 5, kTableFlags)) {
        ImGui::TableSetupColumn(locale.form_title_label.c_str(), ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn(locale.form_category_label.c_str(), ImGuiTableColumnFlags_WidthFixed, scaled_px(110.0f));
        ImGui::TableSetupColumn(locale.form_due_date_label.c_str(), ImGuiTableColumnFlags_WidthFixed, scaled_px(165.0f));
        ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, scaled_px(95.0f));
        ImGui::TableSetupColumn("Actions", ImGuiTableColumnFlags_WidthFixed, scaled_px(240.0f));
        ImGui::TableHeadersRow();

        for (const DeadlineRecord& record : rows) {
            ImGui::TableNextRow();
            ImGui::PushID(record.deadline_id.c_str());

            ImGui::TableNextColumn();
            ImGui::TextUnformatted(record.title.c_str());

            ImGui::TableNextColumn();
            ImGui::TextUnformatted(record.category.c_str());

            ImGui::TableNextColumn();
            const std::string due_summary = format_local_datetime_summary(record.due_at_epoch_ms);
            ImGui::TextUnformatted(due_summary.c_str());

            ImGui::TableNextColumn();
            const std::string_view status_text = to_string(record.status);
            ImGui::Text("%.*s", static_cast<int>(status_text.size()), status_text.data());

            ImGui::TableNextColumn();
            try {
                if (record.status == DeadlineStatus::Active) {
                    if (ImGui::SmallButton(locale.action_edit_deadline.c_str())) {
                        open_edit_dialog(record.deadline_id);
                    }
                    ImGui::SameLine();
                    if (ImGui::SmallButton(locale.action_mark_completed.c_str())) {
                        controller_.complete_deadline({record.deadline_id, now_ms});
                    }
                    ImGui::SameLine();
                    if (ImGui::SmallButton(locale.action_delete_deadline.c_str())) {
                        controller_.soft_delete_by_id({record.deadline_id, now_ms});
                    }
                } else {
                    if (ImGui::SmallButton(locale.manager_action_restore.c_str())) {
                        controller_.restore_by_id({record.deadline_id, now_ms});
                    }
                    const bool can_purge =
                        record.status == DeadlineStatus::Deleted &&
                        record.sync_state == SyncState::LocalOnly &&
                        record.remote_id.empty();
                    if (can_purge) {
                        ImGui::SameLine();
                        if (manager_state_.pending_purge_id == record.deadline_id) {
                            if (ImGui::SmallButton(locale.action_confirm.c_str())) {
                                controller_.purge_local_deleted_by_id(record.deadline_id);
                                manager_state_.pending_purge_id.clear();
                            }
                        } else if (ImGui::SmallButton(locale.manager_action_purge.c_str())) {
                            manager_state_.pending_purge_id = record.deadline_id;
                        }
                    }
                }
            } catch (const std::exception& err) {
                emit_diagnostic_trace("ManagerAction", err.what());
            }

            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    ImGui::End();
}

void HudHostApplication::render_settings_window() {
    if (!settings_state_.open) {
        return;
    }

    const LocaleStrings& locale = controller_.locale();
    const std::string window_title = locale.settings_title + "###SettingsWindow";
    prepare_secondary_dialog_window(620.0f, 580.0f);
    if (!ImGui::Begin(window_title.c_str(), &settings_state_.open, ImGuiWindowFlags_NoDocking)) {
        ImGui::End();
        return;
    }

    if (ImGui::BeginTabBar("##SettingsTabs")) {
        if (ImGui::BeginTabItem(locale.settings_tab_appearance.c_str())) {
            render_settings_appearance_tab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(locale.settings_tab_thresholds.c_str())) {
            render_settings_thresholds_tab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem(locale.settings_tab_sync.c_str())) {
            render_settings_sync_tab();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }

    settings_state_.draft.display.title_font_path = settings_state_.title_font_buffer.data();
    settings_state_.draft.display.digits_font_path = settings_state_.digits_font_buffer.data();
    settings_state_.draft.sync.python_executable = settings_state_.python_exe_buffer.data();
    settings_state_.draft.sync.worker_entry = settings_state_.worker_entry_buffer.data();
    settings_state_.draft.sync.provider_settings.oauth_credentials_path =
        settings_state_.oauth_cred_buffer.data();
    settings_state_.draft.sync.provider_settings.oauth_token_path =
        settings_state_.oauth_token_buffer.data();
    settings_state_.draft.sync.provider_settings.service_account_key_path =
        settings_state_.service_key_buffer.data();
    settings_state_.draft.sync.provider_settings.ical_secret_urls =
        split_non_empty_lines(settings_state_.ical_urls_buffer.data());

    bool draft_valid = true;
    try {
        validate_app_config(settings_state_.draft);
        settings_state_.validation_error.clear();
    } catch (const std::exception& err) {
        draft_valid = false;
        settings_state_.validation_error = err.what();
    }

    if (!settings_state_.validation_error.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(200, 20, 20, 255));
        ImGui::TextWrapped("%s", settings_state_.validation_error.c_str());
        ImGui::PopStyleColor();
    }

    ImGui::Separator();
    ImGui::BeginDisabled(!draft_valid);
    if (ImGui::Button(locale.action_save_apply.c_str())) {
        try {
            const AppConfig previous = controller_.config();
            controller_.apply_and_save_config(settings_state_.draft);
            apply_window_flags_from_config();
            if (previous.display.title_font_path != settings_state_.draft.display.title_font_path ||
                previous.display.digits_font_path != settings_state_.draft.display.digits_font_path ||
                std::fabs(previous.display.base_font_size_px -
                          settings_state_.draft.display.base_font_size_px) > 0.1f) {
                fonts_dirty_ = true;
            }
            settings_state_.open = false;
        } catch (const std::exception& err) {
            settings_state_.validation_error = err.what();
        }
    }
    ImGui::EndDisabled();

    ImGui::SameLine();
    if (ImGui::Button(locale.action_restore_defaults.c_str())) {
        settings_state_.draft = make_default_app_config();
        sync_settings_buffers_from_draft(settings_state_);
    }

    ImGui::SameLine();
    if (ImGui::Button(locale.action_cancel.c_str())) {
        settings_state_.open = false;
    }

    ImGui::End();
}

void HudHostApplication::render_settings_appearance_tab() {
    DisplayConfig& display = settings_state_.draft.display;

    ImGui::Checkbox("Always On Top", &display.always_on_top);
    ImGui::Checkbox("Click-Through (Disable via System Tray)", &display.click_through);
    ImGui::Checkbox("Show Overdue Drawer", &display.show_overdue);
    ImGui::Checkbox("Overdue Expanded By Default", &display.overdue_expanded_default);

    ImGui::SliderInt("HUD Width (logical px)", &display.window_width, 320, 900);
    ImGui::SliderInt("Max Visible Upcoming Items", &display.max_visible_items, 1, 15);
    ImGui::SliderInt("Overdue Scroll Threshold", &display.overdue_max_visible_before_scroll, 1, 12);
    ImGui::SliderFloat("Card Spacing (px)", &display.card_spacing_px, 0.0f, 28.0f, "%.1f");
    ImGui::SliderFloat("Base Font Size (px)", &display.base_font_size_px, 14.0f, 44.0f, "%.1f");
    ImGui::SliderInt(
        "Panic Scramble FPS",
        &display.subsecond_scramble_fps,
        constants::kMinSubsecondScrambleFps,
        constants::kMaxSubsecondScrambleFps
    );

    ImGui::SeparatorText("Stepped Dual-Channel Opacity (bg_alpha / text_alpha)");
    auto render_tier_sliders = [this](const char* label, TierOpacity& tier) {
        ImGui::PushID(label);
        ImGui::TextUnformatted(label);
        ImGui::SetNextItemWidth(scaled_px(160.0f));
        ImGui::SliderFloat("BG", &tier.background_alpha, 0.00f, 1.00f, "%.2f");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(scaled_px(160.0f));
        ImGui::SliderFloat("Text", &tier.text_alpha, 0.00f, 1.00f, "%.2f");
        ImGui::PopID();
    };

    render_tier_sliders("Calm", display.stepped_opacity.calm);
    render_tier_sliders("Warning", display.stepped_opacity.warning);
    render_tier_sliders("Critical", display.stepped_opacity.critical);
    render_tier_sliders("Panic", display.stepped_opacity.panic);
    render_tier_sliders("Overdue", display.stepped_opacity.overdue);

    ImGui::SeparatorText("Font Paths");
    ImGui::InputText(
        "Title Font",
        settings_state_.title_font_buffer.data(),
        settings_state_.title_font_buffer.size()
    );
    ImGui::InputText(
        "Digits Font",
        settings_state_.digits_font_buffer.data(),
        settings_state_.digits_font_buffer.size()
    );
}

void HudHostApplication::render_settings_thresholds_tab() {
    UrgencyThresholds& thresholds = settings_state_.draft.urgency_thresholds_seconds;

    auto edit_seconds = [](const char* label, std::int64_t& seconds) {
        int as_int = static_cast<int>(std::clamp<std::int64_t>(seconds, 1, 200000000));
        if (ImGui::InputInt(label, &as_int, 60, 3600)) {
            seconds = static_cast<std::int64_t>(as_int);
        }
    };

    ImGui::SeparatorText("Display Scale Thresholds (seconds, strictly descending)");
    edit_seconds("Month -> Week", thresholds.scale_month_to_week);
    edit_seconds("Week -> Day", thresholds.scale_week_to_day);
    edit_seconds("Day -> HH:MM:SS", thresholds.scale_day_to_hour);
    edit_seconds("Panic Subsecond Trigger", thresholds.scale_subsecond_trigger);

    ImGui::SeparatorText("Urgency Level Thresholds (seconds, strictly descending)");
    edit_seconds("Warning Level", thresholds.level_warning);
    edit_seconds("Critical Level", thresholds.level_critical);
    edit_seconds("Panic Level", thresholds.level_panic);
}

void HudHostApplication::render_settings_sync_tab() {
    const LocaleStrings& locale = controller_.locale();
    SyncConfig& sync = settings_state_.draft.sync;

    ImGui::Checkbox("Enable Cloud Sync", &sync.enabled);
    ImGui::Checkbox(locale.settings_auto_sync.c_str(), &sync.auto_sync);
    ImGui::InputInt("Sync Interval (s)", &sync.interval_seconds, 60, 300);
    ImGui::InputInt("Worker Timeout (s)", &sync.timeout_seconds, 5, 10);
    ImGui::InputInt("Lookahead Days", &sync.lookahead_days, 7, 30);

    int mode_idx = worker_mode_to_index(sync.worker_mode);
    const char* mode_items[] = {"mock", "python_script", "bundled_exe"};
    if (ImGui::Combo("Worker Mode", &mode_idx, mode_items, 3)) {
        sync.worker_mode = index_to_worker_mode(mode_idx);
    }

    int provider_idx = sync_provider_to_index(sync.provider);
    const char* provider_items[] = {"ical", "google_oauth", "service_account"};
    if (ImGui::Combo("Sync Provider", &provider_idx, provider_items, 3)) {
        sync.provider = index_to_sync_provider(provider_idx);
    }

    ImGui::InputText("Python Executable", settings_state_.python_exe_buffer.data(), settings_state_.python_exe_buffer.size());
    ImGui::InputText("Worker Entry", settings_state_.worker_entry_buffer.data(), settings_state_.worker_entry_buffer.size());
    ImGui::InputText("OAuth Credentials", settings_state_.oauth_cred_buffer.data(), settings_state_.oauth_cred_buffer.size());
    ImGui::InputText("OAuth Token", settings_state_.oauth_token_buffer.data(), settings_state_.oauth_token_buffer.size());
    ImGui::InputText("Service Account Key", settings_state_.service_key_buffer.data(), settings_state_.service_key_buffer.size());
    ImGui::InputTextMultiline(
        "iCal Secret URLs",
        settings_state_.ical_urls_buffer.data(),
        settings_state_.ical_urls_buffer.size(),
        ImVec2(0.0f, scaled_px(72.0f))
    );

    ImGui::Separator();
    ImGui::BeginDisabled(controller_.is_sync_running());
    if (ImGui::Button(locale.action_sync_now.c_str())) {
        controller_.trigger_sync(SyncRunMode::Sync);
    }
    ImGui::SameLine();
    if (ImGui::Button(locale.action_connect_google.c_str())) {
        controller_.trigger_sync(SyncRunMode::Auth);
    }
    ImGui::EndDisabled();
}

void HudHostApplication::sync_hud_window_height(float desired_height_px) {
    if (hwnd_ == nullptr) {
        return;
    }

    const DisplayConfig& display = controller_.config().display;
    const int min_height =
        static_cast<int>(std::ceil(scaled_px(static_cast<float>(display.window_height))));
    const int target_width =
        static_cast<int>(std::ceil(scaled_px(static_cast<float>(display.window_width))));

    RECT work_area{};
    ::SystemParametersInfoW(SPI_GETWORKAREA, 0, &work_area, 0);
    const int max_height = std::max(
        min_height,
        static_cast<int>(static_cast<float>(work_area.bottom - work_area.top) * kMaxHudHeightRatio)
    );

    const int target_height = std::clamp(
        static_cast<int>(std::ceil(desired_height_px)), min_height, max_height
    );

    RECT current_rect{};
    if (::GetWindowRect(hwnd_, &current_rect) == 0) {
        return;
    }
    const int current_width = current_rect.right - current_rect.left;
    const int current_height = current_rect.bottom - current_rect.top;

    if (std::abs(current_height - target_height) > 2 || current_width != target_width) {
        ::SetWindowPos(
            hwnd_,
            nullptr,
            0,
            0,
            target_width,
            target_height,
            SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE
        );
    }
}

void HudHostApplication::wait_for_next_frame(const HudRenderModel& model) {
    const std::int64_t now_ms = current_utc_epoch_ms();
    const bool any_secondary_open =
        editor_state_.open || manager_state_.open || settings_state_.open;
    const bool interactive_active =
        main_hud_hovered_ ||
        hud_lbutton_pressed_ ||
        is_dragging_window_ ||
        any_secondary_open ||
        ((now_ms - last_interaction_epoch_ms_) < kInteractiveBoostDurationMs) ||
        ((now_ms - last_hud_hover_epoch_ms_) < kToolbarLingerDurationMs);

    DWORD wait_ms = static_cast<DWORD>(model.frame_interval_ms);
    if (interactive_active) {
        wait_ms = std::min<DWORD>(wait_ms, kInteractiveFrameIntervalMs);
    }

    ::MsgWaitForMultipleObjects(0, nullptr, FALSE, wait_ms, QS_ALLINPUT);
}

}  // namespace deadline