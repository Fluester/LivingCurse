cmake_minimum_required(VERSION 3.24)
project(LivingCurse VERSION 1.0.0 LANGUAGES C CXX)

if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

include(FetchContent)

# Keep third-party subprojects quiet and fast
set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
set(JSON_Install OFF CACHE BOOL "" FORCE)
set(SPDLOG_BUILD_EXAMPLE OFF CACHE BOOL "" FORCE)
set(SPDLOG_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(SPDLOG_INSTALL OFF CACHE BOOL "" FORCE)
set(CATCH_INSTALL_DOCS OFF CACHE BOOL "" FORCE)
set(CATCH_INSTALL_EXTRAS OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.12.0
    GIT_SHALLOW TRUE
)

FetchContent_Declare(
    spdlog
    GIT_REPOSITORY https://github.com/gabime/spdlog.git
    GIT_TAG v1.15.3
    GIT_SHALLOW TRUE
)

FetchContent_Declare(
    Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG v3.8.1
    GIT_SHALLOW TRUE
)

FetchContent_Declare(
    mINI
    GIT_REPOSITORY https://github.com/metayeti/mINI.git
    GIT_TAG 0.9.20
    GIT_SHALLOW TRUE
)

FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.91.9b
    GIT_SHALLOW TRUE
)

FetchContent_Declare(
    minhook
    GIT_REPOSITORY https://github.com/TsudaKageyu/minhook.git
    GIT_TAG v1.3.4
    GIT_SHALLOW TRUE
)

FetchContent_Declare(
    sqlite3_amalgamation
    URL https://www.sqlite.org/2025/sqlite-amalgamation-3490100.zip
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)

FetchContent_MakeAvailable(
    nlohmann_json
    spdlog
    Catch2
    mINI
    imgui
    minhook
    sqlite3_amalgamation
)

# Wrapper target: mINI (header-only)
add_library(mini_headers INTERFACE)
target_include_directories(mini_headers SYSTEM INTERFACE "${mini_SOURCE_DIR}/src")

# Wrapper target: SQLite3 amalgamation
add_library(sqlite3 STATIC "${sqlite3_amalgamation_SOURCE_DIR}/sqlite3.c")
target_compile_definitions(sqlite3 PUBLIC SQLITE_THREADSAFE=1 SQLITE_OMIT_LOAD_EXTENSION=1)
target_include_directories(sqlite3 SYSTEM PUBLIC "${sqlite3_amalgamation_SOURCE_DIR}")
if(MSVC)
    target_compile_options(sqlite3 PRIVATE /w)
endif()

# Wrapper target: Dear ImGui (Win32 + DX11 backends)
add_library(imgui_dx11 STATIC
    "${imgui_SOURCE_DIR}/imgui.cpp"
    "${imgui_SOURCE_DIR}/imgui_draw.cpp"
    "${imgui_SOURCE_DIR}/imgui_tables.cpp"
    "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp"
)
target_include_directories(imgui_dx11 SYSTEM PUBLIC
    "${imgui_SOURCE_DIR}"
    "${imgui_SOURCE_DIR}/backends"
)
target_link_libraries(imgui_dx11 PUBLIC d3d11 dxgi)
if(MSVC)
    target_compile_options(imgui_dx11 PRIVATE /w)
endif()

# LivingCurse.Core (C++20 static library, no Windows/DX11/game dependencies)
add_library(LivingCurse.Core STATIC
    src/core/src/version.cpp
    src/core/src/config.cpp
    src/core/src/world_state.cpp
    src/core/src/ipc.cpp
    src/core/src/profiler.cpp
    src/core/src/database.cpp
    src/core/src/localization.cpp
    src/core/src/adaptation.cpp
    src/core/src/nemesis.cpp
    src/core/src/director.cpp
    src/core/src/lua_bridge_logic.cpp
    src/core/src/affix.cpp
    src/core/src/gear_rework.cpp
    src/core/src/fmg_patcher.cpp
    src/core/src/projection.cpp
)
target_include_directories(LivingCurse.Core PUBLIC src/core/include)
target_link_libraries(LivingCurse.Core PUBLIC
    nlohmann_json::nlohmann_json
    sqlite3
    mini_headers
)
if(MSVC)
    target_compile_options(LivingCurse.Core PRIVATE /W4 /permissive- /utf-8 /EHsc)
endif()

# LivingCurse.Hook (x64 DLL runtime adapter)
add_library(LivingCurse.Hook SHARED
    src/hook/src/dllmain.cpp
    src/hook/src/logger.cpp
    src/hook/src/crash_handler.cpp
    src/hook/src/safe_memory.cpp
    src/hook/src/aob_scanner.cpp
    src/hook/src/game_reader.cpp
    src/hook/src/tae_reader.cpp
    src/hook/src/adaptation_runtime.cpp
    src/hook/src/nemesis_runtime.cpp
    src/hook/src/director_runtime.cpp
    src/hook/src/lua_bridge.cpp
    src/hook/src/affix_runtime.cpp
    src/hook/src/param_patcher.cpp
    src/hook/src/msg_patcher.cpp
    src/hook/src/audio_cues.cpp
    src/hook/src/overlay.cpp
    src/hook/src/ipc_poller.cpp
    src/hook/src/test_input.cpp
)
set_target_properties(LivingCurse.Hook PROPERTIES
    OUTPUT_NAME "LivingCurse.Hook"
)
target_include_directories(LivingCurse.Hook PRIVATE src/hook/src)
target_link_libraries(LivingCurse.Hook PRIVATE
    LivingCurse.Core
    minhook
    imgui_dx11
    spdlog::spdlog
    d3d11
    dxgi
    dbghelp
    winmm
)
target_compile_definitions(LivingCurse.Hook PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    UNICODE
    _UNICODE
)
if(MSVC)
    target_compile_options(LivingCurse.Hook PRIVATE /W4 /permissive- /utf-8 /EHsc)
endif()

# LivingCurse.Loader (standalone dinput8.dll proxy loader, x64)
add_library(LivingCurse.Loader SHARED
    src/loader/src/dinput8_proxy.cpp
    src/loader/src/dinput8.def
)
set_target_properties(LivingCurse.Loader PROPERTIES
    OUTPUT_NAME "dinput8"
    PREFIX ""
)
target_compile_definitions(LivingCurse.Loader PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    UNICODE
    _UNICODE
)
if(MSVC)
    target_compile_options(LivingCurse.Loader PRIVATE /W4 /permissive- /utf-8 /EHsc)
endif()

# LivingCurse.Tests (Catch2 unit tests for Core)
add_executable(LivingCurse.Tests
    tests/test_smoke.cpp
    tests/test_world_state.cpp
    tests/test_adaptation.cpp
    tests/test_nemesis.cpp
    tests/test_director.cpp
    tests/test_lua_bridge.cpp
    tests/test_affixes_and_gear.cpp
    tests/test_systems_and_balance.cpp
)
target_link_libraries(LivingCurse.Tests PRIVATE
    LivingCurse.Core
    Catch2::Catch2WithMain
)
target_compile_definitions(LivingCurse.Tests PRIVATE
    LC_REPO_ROOT="${CMAKE_SOURCE_DIR}"
)
if(MSVC)
    target_compile_options(LivingCurse.Tests PRIVATE /W4 /permissive- /utf-8 /EHsc)
endif()
