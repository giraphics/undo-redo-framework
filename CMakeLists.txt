# undo-redo-framework - standalone, header-only, no dependencies.
#
# Configure on its own:
#     cmake -B build && cmake --build build && ctest --test-dir build
#
# or consume it from a parent project via add_subdirectory() / FetchContent, then:
#     target_link_libraries(YourTarget PRIVATE giraphics::undo)

cmake_minimum_required(VERSION 3.16)
project(undo VERSION 0.1.0 LANGUAGES CXX)

# True only when this is the top-level project, which is how we decide to build the tests by
# default without forcing them on every parent that embeds the library.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(UNDO_IS_TOP_LEVEL ON)
else()
    set(UNDO_IS_TOP_LEVEL OFF)
endif()

option(UNDO_BUILD_TESTS "Build the undo library's own tests" ${UNDO_IS_TOP_LEVEL})
option(UNDO_WERROR      "Treat warnings as errors (CI turns this on)" OFF)

add_library(undo INTERFACE)

# The CMake alias mirrors the C++ namespace: giraphics::undo <-> giraphics::undo::stack.
add_library(giraphics::undo ALIAS undo)

target_include_directories(undo INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)

# C++17, not 20 - deliberately one standard below the projects that use it, so the library also
# drops into codebases that have not moved yet.
target_compile_features(undo INTERFACE cxx_std_17)

if(UNDO_BUILD_TESTS)
    enable_testing()

    add_executable(undo_tests tests/undo_tests.cpp)
    target_link_libraries(undo_tests PRIVATE giraphics::undo)
    set_target_properties(undo_tests PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)

    # The cross-platform claim rests on being warning-clean, so the tests are built strictly.
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang|AppleClang")
        target_compile_options(undo_tests PRIVATE -Wall -Wextra -Wpedantic)
        if(UNDO_WERROR)
            target_compile_options(undo_tests PRIVATE -Werror)
        endif()
    elseif(MSVC)
        # /permissive- disables MSVC's non-conforming lookup relaxations. Without it MSVC accepts
        # two-phase-lookup mistakes that clang and GCC reject - which is exactly how header-only
        # libraries end up quietly MSVC-only.
        target_compile_options(undo_tests PRIVATE /W4 /permissive-)
        if(UNDO_WERROR)
            target_compile_options(undo_tests PRIVATE /WX)
        endif()
    endif()

    add_test(NAME undo_tests COMMAND undo_tests)
endif()
