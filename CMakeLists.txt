cmake_minimum_required(VERSION 3.24)
project(Gridelium LANGUAGES CXX)

include(CTest)
option(GRIDELIUM_BUILD_GODOT "Build the Windows GDExtension" ON)
set(GRIDELIUM_TOOLS_DIR "${PROJECT_SOURCE_DIR}/.local/tools" CACHE PATH "Prepared Gridelium development tools")

function(gridelium_configure_cpp target)
    target_compile_features(${target} PUBLIC cxx_std_23)
    set_target_properties(${target} PROPERTIES CXX_EXTENSIONS OFF)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /utf-8)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endfunction()

add_library(gridelium_core STATIC
    src/core/book.cpp
    src/core/book_ink.cpp
    src/core/campaign.cpp
    src/core/campaign_content.cpp
    src/core/killer.cpp
    src/core/puzzle.cpp
    src/core/session.cpp
)
gridelium_configure_cpp(gridelium_core)
target_include_directories(gridelium_core PUBLIC src)

add_library(gridelium_platform STATIC
    src/platform/book_output.cpp
    src/platform/books.cpp
    src/platform/campaign_storage.cpp
    src/platform/printing.cpp
    src/platform/profiles.cpp
    src/platform/storage.cpp
)
gridelium_configure_cpp(gridelium_platform)
target_link_libraries(gridelium_platform PUBLIC gridelium_core)
if(WIN32)
    target_compile_definitions(gridelium_platform PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(gridelium_platform PRIVATE comdlg32 gdi32 gdiplus windowscodecs user32 shell32 ole32 uuid winspool)
endif()

if(GRIDELIUM_BUILD_GODOT)
    if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
        message(FATAL_ERROR "Gridelium GDExtension requires Windows x64. Set GRIDELIUM_BUILD_GODOT=OFF for core-only builds.")
    endif()
    set(godot_cpp_source "${GRIDELIUM_TOOLS_DIR}/godot-cpp-10.0.1-stable")
    if(NOT EXISTS "${godot_cpp_source}/CMakeLists.txt")
        message(FATAL_ERROR "In PowerShell 7 run .\\scripts\\bootstrap.ps1 -Scope Godot, then reload CMake. For a build without Godot use the core preset.")
    endif()
    if(NOT DEFINED Python3_EXECUTABLE AND EXISTS "${GRIDELIUM_TOOLS_DIR}/python/python.exe")
        set(Python3_EXECUTABLE "${GRIDELIUM_TOOLS_DIR}/python/python.exe")
    endif()
    set(GODOTCPP_API_VERSION "4.8" CACHE STRING "Godot API contract")
    set(GODOTCPP_TARGET "template_release" CACHE STRING "Godot compatible production target")
    set(GODOTCPP_BUILD_PROFILE "${PROJECT_SOURCE_DIR}/cmake/godot_api.json" CACHE PATH "Godot types used by the game")
    set(GODOTCPP_SYSTEM_HEADERS ON CACHE BOOL "Treat godot-cpp headers as third party")
    set(GODOTCPP_DISABLE_EXCEPTIONS OFF CACHE BOOL "Allow exceptions handled inside C++")
    if(MINGW)
        # Проверяемая сборка использует согласованный комплект библиотек MinGW.
        set(GODOTCPP_USE_STATIC_CPP OFF)
    endif()
    add_subdirectory("${godot_cpp_source}" "${PROJECT_BINARY_DIR}/godot-cpp" EXCLUDE_FROM_ALL)

    add_library(gridelium_extension SHARED
        src/godot/app.cpp
        src/godot/board.cpp
        src/godot/bureau.cpp
        src/godot/bureau_controls.cpp
        src/godot/classic_board.cpp
        src/godot/number_glyphs.cpp
        src/godot/classic_map.cpp
        src/godot/classic_preparation.cpp
        src/godot/classic_victory.cpp
        src/godot/classic_record_book.cpp
        src/godot/player_journal.cpp
        src/godot/book_editor.cpp
        src/godot/campaign.cpp
        src/godot/dev_inspect.cpp
        src/godot/board_space.cpp
        src/godot/neon_environment.cpp
        src/godot/neon_board.cpp
        src/godot/neon_shell.cpp
        src/godot/players.cpp
        src/godot/register_types.cpp
        src/godot/shell.cpp
        src/godot/workshop.cpp
    )
    gridelium_configure_cpp(gridelium_extension)
    target_link_libraries(gridelium_extension PRIVATE godot::cpp gridelium_platform)
    set_target_properties(gridelium_extension PROPERTIES
        PREFIX ""
        OUTPUT_NAME "gridelium"
        RUNTIME_OUTPUT_DIRECTORY "${PROJECT_SOURCE_DIR}/game/bin"
    )
    if(MINGW)
        get_filename_component(compiler_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
        foreach(runtime IN ITEMS libgcc_s_seh-1.dll libstdc++-6.dll libwinpthread-1.dll)
            if(NOT EXISTS "${compiler_bin}/${runtime}")
                message(FATAL_ERROR "MinGW runtime not found beside the selected compiler: ${runtime}")
            endif()
            add_custom_command(TARGET gridelium_extension POST_BUILD
                COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${compiler_bin}/${runtime}" "$<TARGET_FILE_DIR:gridelium_extension>"
            )
        endforeach()
    endif()
endif()

if(BUILD_TESTING)
    set(doctest_dir "${GRIDELIUM_TOOLS_DIR}/doctest-2.4.12")
    if(NOT EXISTS "${doctest_dir}/doctest/doctest.h")
        message(FATAL_ERROR "In PowerShell 7 run .\\scripts\\bootstrap.ps1 -Scope Core to prepare doctest, then reload CMake. To build without tests use BUILD_TESTING=OFF.")
    endif()
    foreach(suite IN ITEMS core platform)
        add_executable(gridelium_${suite}_tests "tests/${suite}_tests.cpp")
        gridelium_configure_cpp(gridelium_${suite}_tests)
        target_include_directories(gridelium_${suite}_tests SYSTEM PRIVATE "${doctest_dir}")
        target_link_libraries(gridelium_${suite}_tests PRIVATE gridelium_${suite})
        add_test(NAME ${suite} COMMAND gridelium_${suite}_tests)
        if(MINGW)
            get_filename_component(test_compiler_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
            set_tests_properties(${suite} PROPERTIES
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${test_compiler_bin}")
        endif()
    endforeach()
    target_sources(gridelium_core_tests PRIVATE tests/book_tests.cpp)
    target_sources(gridelium_platform_tests PRIVATE tests/book_storage_tests.cpp tests/book_output_tests.cpp)
endif()
