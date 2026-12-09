cmake_minimum_required(VERSION 3.24)

project(win_butler VERSION 0.1.0 LANGUAGES C CXX)

if(NOT WIN32)
    message(FATAL_ERROR "win-butler currently targets Windows only.")
endif()

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "win-butler currently targets x86 (32-bit). Configure with -A Win32.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(MSVC)
    add_compile_options(/utf-8)
endif()

option(WINBUTLER_BUILD_FIXTURES "Build local test fixtures" OFF)
option(WINBUTLER_BUILD_UI "Build the EUI-NEO desktop application" ON)
option(WINBUTLER_TUNE_EUI_TEXT_HINTING "Use FreeType normal hinting for UI text" ON)
set(WINBUTLER_EUI_NEO_SOURCE_DIR "" CACHE PATH "Use a local EUI-NEO source tree instead of fetching it")

function(winbutler_tune_eui_text_hinting eui_source_dir)
    if(NOT WINBUTLER_TUNE_EUI_TEXT_HINTING)
        return()
    endif()
    set(text_source "${eui_source_dir}/core/render/text.cpp")
    if(NOT EXISTS "${text_source}")
        return()
    endif()
    file(READ "${text_source}" text_contents)
    string(FIND "${text_contents}" "FT_LOAD_TARGET_LIGHT" light_hinting_position)
    if(light_hinting_position EQUAL -1)
        return()
    endif()
    string(REPLACE "FT_LOAD_TARGET_LIGHT" "FT_LOAD_TARGET_NORMAL" text_contents "${text_contents}")
    file(WRITE "${text_source}" "${text_contents}")
    message(STATUS "Applied FreeType normal-hinting compatibility patch to EUI-NEO text renderer")
endfunction()

add_library(win_butler_shell STATIC
    src/shell/src/catalog.cpp
    src/shell/src/manifest.cpp
    src/shell/src/menu_preview.cpp
    src/shell/src/operations.cpp
    src/shell/src/registry.cpp
    src/shell/src/snapshot_cache.cpp
)

target_include_directories(win_butler_shell PUBLIC src/shell/include)
target_compile_definitions(win_butler_shell PUBLIC
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)
target_compile_options(win_butler_shell PRIVATE /W4 /permissive-)
target_link_libraries(win_butler_shell PUBLIC
    advapi32
    ole32
    oleaut32
    shell32
    shlwapi
    uiautomationcore
    version
    windowscodecs
)

add_executable(win_butler_scan src/tools/scan_main.cpp)
target_link_libraries(win_butler_scan PRIVATE win_butler_shell)
target_compile_options(win_butler_scan PRIVATE /W4 /permissive-)

if(WINBUTLER_BUILD_UI)
    if(WINBUTLER_EUI_NEO_SOURCE_DIR)
        if(NOT EXISTS "${WINBUTLER_EUI_NEO_SOURCE_DIR}/CMakeLists.txt")
            message(FATAL_ERROR "WINBUTLER_EUI_NEO_SOURCE_DIR does not contain EUI-NEO CMakeLists.txt")
        endif()
        add_subdirectory("${WINBUTLER_EUI_NEO_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/eui-neo")
        winbutler_tune_eui_text_hinting("${WINBUTLER_EUI_NEO_SOURCE_DIR}")
    else()
        include(FetchContent)
        FetchContent_Declare(
            eui_neo
            GIT_REPOSITORY https://github.com/sudoevolve/EUI-NEO.git
            GIT_TAG v0.6.5
            GIT_SHALLOW TRUE
        )
        FetchContent_MakeAvailable(eui_neo)
        winbutler_tune_eui_text_hinting("${eui_neo_SOURCE_DIR}")
    endif()

    add_executable(win_butler WIN32 src/app/main.cpp)
    target_link_libraries(win_butler PRIVATE win_butler_shell)
    target_compile_options(win_butler PRIVATE /W4 /permissive-)
    eui_neo_configure_app(win_butler)
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(win_butler_tests tests/unit/scan_tests.cpp)
    target_link_libraries(win_butler_tests PRIVATE win_butler_shell)
    target_include_directories(win_butler_tests PRIVATE src/shell/src)
    target_compile_definitions(win_butler_tests PRIVATE WINBUTLER_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    target_compile_options(win_butler_tests PRIVATE /W4 /permissive-)
    add_test(NAME win_butler_tests COMMAND win_butler_tests)
endif()

if(WINBUTLER_BUILD_FIXTURES)
    add_subdirectory(fixtures/shellex)
endif()
