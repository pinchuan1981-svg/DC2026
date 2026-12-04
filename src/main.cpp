#include "deadline/block05_app_controller.hpp"
#include "deadline/block05_hud_host.hpp"

#include <windows.h>

#include <exception>
#include <filesystem>
#include <memory>
#include <string>

namespace {

[[nodiscard]] std::wstring utf8_to_wide_error(const std::string& utf8_text) {
    if (utf8_text.empty()) {
        return L"Unknown fatal error.";
    }
    const int needed = ::MultiByteToWideChar(
        CP_UTF8,
        0,
        utf8_text.data(),
        static_cast<int>(utf8_text.size()),
        nullptr,
        0
    );
    if (needed <= 0) {
        return L"Fatal error during initialization.";
    }
    std::wstring wide(static_cast<std::size_t>(needed), L'\0');
    ::MultiByteToWideChar(
        CP_UTF8,
        0,
        utf8_text.data(),
        static_cast<int>(utf8_text.size()),
        wide.data(),
        needed
    );
    return wide;
}

}  // namespace

int WINAPI wWinMain(
    HINSTANCE /*instance*/,
    HINSTANCE /*prev_instance*/,
    PWSTR /*cmd_line*/,
    int /*show_cmd*/
) {
    ::SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    try {
        const std::filesystem::path base_dir = deadline::resolve_app_base_directory();
        auto worker = std::make_unique<deadline::ProcessSyncWorker>(base_dir);
        deadline::DeadlineAppController controller(base_dir, std::move(worker));
        controller.initialize();

        deadline::HudHostApplication host(controller);
        return host.run();
    } catch (const std::exception& err) {
        const std::wstring wide_message = utf8_to_wide_error(err.what());
        ::MessageBoxW(nullptr, wide_message.c_str(), L"DeadlineTimer", MB_OK | MB_ICONERROR);
        return 1;
    }
}