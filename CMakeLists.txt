cmake_minimum_required(VERSION 3.21)

# 必須置於 project() 之前，使 MSVC 靜態執行期連結 (/MT, /MTd) 生效
cmake_policy(SET CMP0091 NEW)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

project(DeadlineTimer
    VERSION 1.0.0
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(DEADLINE_BUILD_TESTS "Build automated verification targets" ON)
option(DEADLINE_BUILD_GUI "Build Win32 + DX11 + Dear ImGui desktop executable" ON)

# ---------------------------------------------------------------------------
# 1. 共用編譯與平台規範
# ---------------------------------------------------------------------------
add_library(deadline_build_options INTERFACE)

if(WIN32)
    target_compile_definitions(deadline_build_options
        INTERFACE
            WIN32_LEAN_AND_MEAN
            NOMINMAX
            UNICODE
            _UNICODE
    )
endif()

if(MSVC)
    target_compile_options(deadline_build_options
        INTERFACE
            /W4
            /permissive-
            /utf-8
            /Zc:__cplusplus
            /EHsc
    )
else()
    target_compile_options(deadline_build_options
        INTERFACE
            -Wall
            -Wextra
            -Wpedantic
    )
    target_link_options(deadline_build_options INTERFACE -static)
endif()

# ---------------------------------------------------------------------------
# 2. 第三方 JSON 依賴（優先使用本機 third_party 離線檔，否則自動拉取官方釋出包）
# ---------------------------------------------------------------------------
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/nlohmann/json.hpp")
    add_library(deadline_json_dep INTERFACE)
    target_include_directories(deadline_json_dep
        SYSTEM INTERFACE
            "${CMAKE_CURRENT_SOURCE_DIR}/third_party"
    )
else()
    include(FetchContent)
    set(JSON_BuildTests OFF CACHE INTERNAL "")
    set(JSON_Install OFF CACHE INTERNAL "")
    FetchContent_Declare(
        nlohmann_json
        URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
    )
    FetchContent_MakeAvailable(nlohmann_json)
    add_library(deadline_json_dep INTERFACE)
    target_link_libraries(deadline_json_dep INTERFACE nlohmann_json::nlohmann_json)
endif()

# ---------------------------------------------------------------------------
# 3. 核心靜態函式庫（積木 01 ~ 04 與積木 05 無頭控制層，與 GUI 繪圖解耦）
# ---------------------------------------------------------------------------
add_library(deadline_core STATIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/block01_contracts.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/block02_storage.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/block03_engine.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/block04_visual_mapper.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/block05_app_controller.cpp"
)

target_include_directories(deadline_core
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_link_libraries(deadline_core
    PRIVATE
        deadline_build_options
        deadline_json_dep
)

# ---------------------------------------------------------------------------
# 4. 桌面 HUD 主執行檔（Dear ImGui docking 分支 + Win32 / DirectX 11）
# ---------------------------------------------------------------------------
if(WIN32 AND DEADLINE_BUILD_GUI)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui/imgui.h")
        set(DEADLINE_IMGUI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui")
    else()
        include(FetchContent)
        FetchContent_Declare(
            imgui
            URL https://github.com/ocornut/imgui/archive/refs/tags/v1.91.3-docking.zip
        )
        FetchContent_MakeAvailable(imgui)
        set(DEADLINE_IMGUI_DIR "${imgui_SOURCE_DIR}")
    endif()

    add_library(deadline_imgui STATIC
        "${DEADLINE_IMGUI_DIR}/imgui.cpp"
        "${DEADLINE_IMGUI_DIR}/imgui_draw.cpp"
        "${DEADLINE_IMGUI_DIR}/imgui_tables.cpp"
        "${DEADLINE_IMGUI_DIR}/imgui_widgets.cpp"
        "${DEADLINE_IMGUI_DIR}/backends/imgui_impl_win32.cpp"
        "${DEADLINE_IMGUI_DIR}/backends/imgui_impl_dx11.cpp"
    )

    target_include_directories(deadline_imgui
        SYSTEM PUBLIC
            "${DEADLINE_IMGUI_DIR}"
            "${DEADLINE_IMGUI_DIR}/backends"
    )

    target_compile_definitions(deadline_imgui
        PUBLIC
            WIN32_LEAN_AND_MEAN
            NOMINMAX
            UNICODE
            _UNICODE
    )

    if(MSVC)
        target_compile_options(deadline_imgui
            PRIVATE
                /utf-8
                /EHsc
        )
    endif()

    add_executable(DeadlineTimer WIN32
        "${CMAKE_CURRENT_SOURCE_DIR}/src/block05_hud_host.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp"
    )

    target_link_libraries(DeadlineTimer
        PRIVATE
            deadline_core
            deadline_imgui
            deadline_build_options
            d3d11
            dxgi
            dwmapi
            shell32
    )
endif()

# ---------------------------------------------------------------------------
# 5. 自動化驗證測試目標（CTest）
# ---------------------------------------------------------------------------
if(DEADLINE_BUILD_TESTS)
    include(CTest)
    enable_testing()

    add_executable(test_block01_contracts
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_block01_contracts.cpp"
    )
    target_link_libraries(test_block01_contracts
        PRIVATE
            deadline_core
            deadline_build_options
    )
    add_test(
        NAME Block01ContractVerification
        COMMAND test_block01_contracts
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    )

    add_executable(test_block02_storage
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_block02_storage.cpp"
    )
    target_link_libraries(test_block02_storage
        PRIVATE
            deadline_core
            deadline_build_options
    )
    add_test(
        NAME Block02StorageVerification
        COMMAND test_block02_storage
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    )

    add_executable(test_block03_engine
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_block03_engine.cpp"
    )
    target_link_libraries(test_block03_engine
        PRIVATE
            deadline_core
            deadline_build_options
    )
    add_test(
        NAME Block03EngineVerification
        COMMAND test_block03_engine
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    )

    add_executable(test_block04_visual_mapper
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_block04_visual_mapper.cpp"
    )
    target_link_libraries(test_block04_visual_mapper
        PRIVATE
            deadline_core
            deadline_build_options
    )
    add_test(
        NAME Block04VisualMapperVerification
        COMMAND test_block04_visual_mapper
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    )

    add_executable(test_block05_host
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_block05_host.cpp"
    )
    target_link_libraries(test_block05_host
        PRIVATE
            deadline_core
            deadline_build_options
    )
    add_test(
        NAME Block05HostVerification
        COMMAND test_block05_host
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    )
endif()