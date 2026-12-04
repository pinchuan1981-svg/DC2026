#pragma once

#include "deadline/block05_app_controller.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_set>

struct HWND__;
struct ID3D11Device;
struct ID3D11DeviceContext;
struct IDXGISwapChain;
struct ID3D11RenderTargetView;
struct ImFont;

namespace deadline {

enum class EditorMode {
    Create,
    Edit
};

struct EditorDialogState {
    bool open = false;
    EditorMode mode = EditorMode::Create;
    std::string editing_deadline_id;
    std::array<char, 512> title_buffer{};
    std::array<char, 128> category_buffer{};
    std::array<char, 512> source_url_buffer{};
    LocalDateTimeParts due_parts{};
    bool is_all_day = false;
    int priority_index = 1;
    std::string validation_error;
};

struct ManagerWindowState {
    bool open = false;
    ManagerTab active_tab = ManagerTab::Active;
    std::array<char, 256> search_buffer{};
    std::string pending_purge_id;
};

struct SettingsWindowState {
    bool open = false;
    AppConfig draft{};
    std::array<char, 260> title_font_buffer{};
    std::array<char, 260> digits_font_buffer{};
    std::array<char, 260> python_exe_buffer{};
    std::array<char, 260> worker_entry_buffer{};
    std::array<char, 260> oauth_cred_buffer{};
    std::array<char, 260> oauth_token_buffer{};
    std::array<char, 260> service_key_buffer{};
    std::array<char, 2048> ical_urls_buffer{};
    std::string validation_error;
};

class HudHostApplication {
public:
    explicit HudHostApplication(DeadlineAppController& controller);
    ~HudHostApplication();

    HudHostApplication(const HudHostApplication&) = delete;
    HudHostApplication& operator=(const HudHostApplication&) = delete;
    HudHostApplication(HudHostApplication&&) = delete;
    HudHostApplication& operator=(HudHostApplication&&) = delete;

    [[nodiscard]] int run();

private:
    static std::intptr_t __stdcall static_wnd_proc(
        HWND__* hwnd,
        unsigned int message,
        std::uintptr_t wparam,
        std::intptr_t lparam
    );
    std::intptr_t handle_window_message(
        HWND__* hwnd,
        unsigned int message,
        std::uintptr_t wparam,
        std::intptr_t lparam
    );

    [[nodiscard]] float scaled_px(float logical_px) const noexcept;
    [[nodiscard]] bool is_in_post_drag_cooldown() const noexcept;
    void apply_imgui_style_for_dpi() const;
    void prepare_secondary_dialog_window(float logical_width, float logical_height) const;

    void start_tracking_hud_press() noexcept;
    void update_window_drag_from_cursor() noexcept;
    void finish_window_drag();

    void initialize_win32_window();
    void initialize_d3d11_device();
    void create_render_target();
    void release_render_target();
    void initialize_tray_icon();
    void remove_tray_icon();
    void initialize_imgui_context();
    void rebuild_font_atlas();
    void sync_required_glyphs();
    void shutdown_all();

    void apply_window_flags_from_config();
    void show_tray_context_menu();
    void handle_tray_command(unsigned int command_id);

    void open_create_dialog();
    void open_edit_dialog(std::string_view deadline_id);
    void open_manager_window();
    void open_settings_window();

    void render_frame();
    void render_main_hud(const HudRenderModel& model, std::int64_t now_epoch_ms);
    void render_hover_toolbar(const HudRenderModel& model);
    void render_error_banner();
    void render_overdue_drawer(const OverdueDrawerVisual& drawer);
    void render_deadline_card(const DeadlineCardVisual& card, float card_width);
    void render_card_context_menu(const DeadlineCardVisual& card);
    void render_deadline_editor_window();
    void render_manager_window();
    void render_settings_window();
    void render_settings_appearance_tab();
    void render_settings_thresholds_tab();
    void render_settings_sync_tab();

    void sync_hud_window_height(float desired_height_px);
    void wait_for_next_frame(const HudRenderModel& model);

    DeadlineAppController& controller_;

    HWND__* hwnd_ = nullptr;
    ID3D11Device* d3d_device_ = nullptr;
    ID3D11DeviceContext* d3d_context_ = nullptr;
    IDXGISwapChain* swap_chain_ = nullptr;
    ID3D11RenderTargetView* render_target_view_ = nullptr;

    ImFont* title_font_ = nullptr;
    ImFont* digits_font_ = nullptr;
    ImFont* focal_digits_font_ = nullptr;

    float dpi_scale_ = 1.0f;
    bool should_exit_ = false;
    bool tray_icon_installed_ = false;
    bool fonts_dirty_ = false;
    bool overdue_drawer_expanded_ = false;
    bool main_hud_hovered_ = false;

    bool can_start_hud_drag_ = true;
    bool non_draggable_control_hovered_ = false;
    bool hud_lbutton_pressed_ = false;
    bool is_dragging_window_ = false;
    std::int32_t drag_start_cursor_x_ = 0;
    std::int32_t drag_start_cursor_y_ = 0;
    std::int32_t drag_start_window_x_ = 0;
    std::int32_t drag_start_window_y_ = 0;
    std::int32_t last_applied_window_x_ = 0;
    std::int32_t last_applied_window_y_ = 0;

    unsigned int pending_resize_width_ = 0;
    unsigned int pending_resize_height_ = 0;
    std::uint32_t scramble_frame_seed_ = 1;
    std::int64_t last_interaction_epoch_ms_ = 0;
    std::int64_t last_hud_hover_epoch_ms_ = 0;
    std::int64_t last_drag_end_epoch_ms_ = 0;

    EditorDialogState editor_state_{};
    ManagerWindowState manager_state_{};
    SettingsWindowState settings_state_{};
    std::unordered_set<std::uint32_t> baked_non_ascii_codepoints_;
};

}  // namespace deadline