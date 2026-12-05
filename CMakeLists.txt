cmake_minimum_required(VERSION 3.24)
project(DownloadThat LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

if(NOT WIN32)
    message(FATAL_ERROR "DownloadThat is Windows-only.")
endif()

option(DT_ENABLE_ASAN "Enable MSVC AddressSanitizer on engine and tests" OFF)

include(FetchContent)

# 1. SQLite3 amalgamation (threadsafe mode enabled)
FetchContent_Declare(
    sqlite3
    URL https://www.sqlite.org/2026/sqlite-amalgamation-3540100.zip
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(sqlite3)

add_library(sqlite3_lib STATIC
    ${sqlite3_SOURCE_DIR}/sqlite3.c
)
target_include_directories(sqlite3_lib PUBLIC ${sqlite3_SOURCE_DIR})
target_compile_definitions(sqlite3_lib PUBLIC SQLITE_THREADSAFE=1 SQLITE_ENABLE_FTS5=0)
if(MSVC)
    target_compile_options(sqlite3_lib PRIVATE /W0 /utf-8)
endif()

# 2. cJSON
FetchContent_Declare(
    cjson
    GIT_REPOSITORY https://github.com/DaveGamble/cJSON.git
    GIT_TAG v1.7.19
    GIT_SHALLOW TRUE
)
set(CMAKE_POLICY_VERSION_MINIMUM "3.5" CACHE STRING "" FORCE)
set(ENABLE_CUSTOM_COMPILER_FLAGS OFF CACHE BOOL "" FORCE)
set(ENABLE_CJSON_TEST OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(cjson)
if(MSVC AND TARGET cjson)
    target_compile_options(cjson PRIVATE /W0 /utf-8)
endif()

# 3. Raylib 5.5 (required by Clay v0.14's raylib renderer)
FetchContent_Declare(
    raylib
    GIT_REPOSITORY https://github.com/raysan5/raylib.git
    GIT_TAG 5.5
    GIT_SHALLOW TRUE
)
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BUILD_GAMES OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(raylib)
if(MSVC AND TARGET raylib)
    target_compile_options(raylib PRIVATE /W0)
endif()

# 4. Clay v0.14 (single-header UI layout library + raylib renderer)
FetchContent_Declare(
    clay
    GIT_REPOSITORY https://github.com/nicbarker/clay.git
    GIT_TAG v0.14
    GIT_SHALLOW TRUE
)
set(CLAY_INCLUDE_ALL_EXAMPLES OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(clay)

# 5. Core Engine Static Library (strictly isolated from raylib.h)
add_library(dt_engine STATIC
    src/engine/windows_platform.c
    src/engine/url_parser.c
    src/engine/database.c
    src/engine/proxy_pool.c
    src/engine/tool_manager.c
    src/engine/ytdlp_runner.c
    src/engine/speed_monitor.c
    src/engine/post_actions.c
    src/engine/app_updater.c
    src/engine/engine.c
)
target_include_directories(dt_engine
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/engine
        ${cjson_SOURCE_DIR}
)
target_link_libraries(dt_engine
    PUBLIC
        sqlite3_lib
        cjson
        winhttp
        ws2_32
        shell32
        ole32
        advapi32
        powrprof
        bcrypt
)
if(MSVC)
    target_compile_options(dt_engine PRIVATE /W4 /WX- /utf-8)
    target_compile_definitions(dt_engine PRIVATE
        _CRT_SECURE_NO_WARNINGS
        WIN32_LEAN_AND_MEAN
        NOMINMAX
    )
    if(DT_ENABLE_ASAN)
        target_compile_options(dt_engine PRIVATE /fsanitize=address /Zi)
    endif()
endif()

# 6. Clay + Raylib implementation wrapper (isolated warning suppression for third-party header)
add_library(clay_raylib_impl STATIC
    src/ui/clay_impl.c
)
target_include_directories(clay_raylib_impl
    PUBLIC
        ${clay_SOURCE_DIR}
        ${clay_SOURCE_DIR}/renderers/raylib
)
target_link_libraries(clay_raylib_impl PUBLIC raylib)
if(MSVC)
    target_compile_options(clay_raylib_impl PRIVATE /W0 /utf-8)
endif()

# 7. Main Desktop Executable (modular Clay + Raylib + Win32 Tray UI)
add_executable(DownloadThat
    src/ui/main.c
    src/ui/ui_widgets.c
    src/ui/ui_queue.c
    src/ui/ui_rules.c
    src/ui/ui_settings.c
    src/ui/ui_updates.c
    src/ui/win32_chrome.c
    assets/app.rc
    app.manifest
)
target_include_directories(DownloadThat PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src/ui
    ${clay_SOURCE_DIR}
    ${clay_SOURCE_DIR}/renderers/raylib
)
target_link_libraries(DownloadThat PRIVATE
    dt_engine
    clay_raylib_impl
    raylib
    comdlg32
)
if(MSVC)
    target_compile_options(DownloadThat PRIVATE /W4 /utf-8)
    target_compile_definitions(DownloadThat PRIVATE _CRT_SECURE_NO_WARNINGS)
    target_link_options(DownloadThat PRIVATE
        "$<$<NOT:$<CONFIG:Debug>>:/SUBSYSTEM:WINDOWS>"
        "$<$<NOT:$<CONFIG:Debug>>:/ENTRY:mainCRTStartup>"
    )
    if(DT_ENABLE_ASAN)
        target_compile_options(DownloadThat PRIVATE /fsanitize=address /Zi)
    endif()
endif()

# 8. Deterministic Mock yt-dlp Binary for End-to-End Engine Functional Tests
add_executable(mock_ytdlp
    tests/mock_ytdlp.c
)
if(MSVC)
    target_compile_options(mock_ytdlp PRIVATE /W4 /utf-8)
    target_compile_definitions(mock_ytdlp PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

# 9. Engine Unit, Functional & Leak Test Suite
add_executable(dt_tests
    tests/engine_tests.c
)
target_include_directories(dt_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src/engine
)
target_link_libraries(dt_tests PRIVATE dt_engine)
if(MSVC)
    target_compile_options(dt_tests PRIVATE /W4 /utf-8)
    target_compile_definitions(dt_tests PRIVATE
        _CRT_SECURE_NO_WARNINGS
        WIN32_LEAN_AND_MEAN
        NOMINMAX
    )
    if(DT_ENABLE_ASAN)
        target_compile_options(dt_tests PRIVATE /fsanitize=address /Zi)
    endif()
endif()
