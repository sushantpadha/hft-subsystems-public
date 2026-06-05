cmake_minimum_required(VERSION 3.15)
project(HFTBootcampProjects CXX)

# Enforce modern C++
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Enforce x86_64 and ARM64 / AArch64 support
if(NOT (CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64" OR CMAKE_SYSTEM_PROCESSOR MATCHES "arm64" OR CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64" OR CMAKE_SYSTEM_PROCESSOR MATCHES "ARM64"))
    message(FATAL_ERROR "Unsupported architecture: ${CMAKE_SYSTEM_PROCESSOR}. This codebase only supports x86_64 and ARM64.")
endif()

# Workaround for macOS systems where the toolchain C++ headers folder is corrupted/incomplete.
# Must be done before any targets (including googletest) are declared so it applies globally.
if(APPLE)
    execute_process(
        COMMAND xcrun --show-sdk-path
        OUTPUT_VARIABLE SDK_PATH
        OUTPUT_STRIP_TRAILING_WHITESPACE
    )
    if(EXISTS "${SDK_PATH}/usr/include/c++/v1")
        message(STATUS "Adding macOS SDK C++ system include path: ${SDK_PATH}/usr/include/c++/v1")
        include_directories(SYSTEM "${SDK_PATH}/usr/include/c++/v1")
    endif()
endif()

# Strict compiler options for low-latency code
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang" OR CMAKE_CXX_COMPILER_ID MATCHES "GNU")
    add_compile_options(
        -O3
        -march=native
        -Wall
        -Wextra
        -Werror
        -pedantic
        -fno-omit-frame-pointer # Helpful for profiling (perf/valgrind)
        -Wno-deprecated-literal-operator  # nlohmann/json uses pre-C++23 UDL spacing
    )
endif()

# Create a shared interface library for header-only utility code
add_library(hft_common INTERFACE)
target_include_directories(hft_common INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/common/include)

message(STATUS "Configured HFT Bootcamp Projects for C++23 on ${CMAKE_SYSTEM_PROCESSOR}")

# Find libpcap (required for TUI dashboard and PCAP replay)
find_library(PCAP_LIBRARY NAMES pcap)
if(NOT PCAP_LIBRARY)
    message(WARNING "libpcap not found. TUI dashboard and PCAP exchange will be disabled.")
endif()

# External dependencies via FetchContent
include(FetchContent)

FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
)
FetchContent_MakeAvailable(nlohmann_json)

# Testing: students run `ctest` from the build directory.
option(HFT_BUILD_TESTS "Build unit/integration tests" ON)
if(HFT_BUILD_TESTS)
    FetchContent_Declare(
        googletest
        GIT_REPOSITORY https://github.com/google/googletest.git
        GIT_TAG v1.14.0
    )
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(googletest)
    # googletest has warnings that don't compile cleanly under our strict flags
    foreach(tgt gtest gtest_main gmock gmock_main)
        if(TARGET ${tgt})
            target_compile_options(${tgt} PRIVATE -Wno-error)
        endif()
    endforeach()
    enable_testing()
    include(GoogleTest)
endif()

add_subdirectory(simulator)
add_subdirectory(exchange)
add_subdirectory(trading_firm)

if(HFT_BUILD_TESTS)
    add_subdirectory(common/tests)
    add_subdirectory(tests/unit)
    add_subdirectory(tests/integration)
    add_subdirectory(tests/golden)
endif()
