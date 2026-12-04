cmake_minimum_required(VERSION 3.20)
project(CFR-Validator
    VERSION 2.0.0
    LANGUAGES CXX
    DESCRIPTION "Layer 2: Iterative Refinement & Constraint Validation"
)

set(CMAKE_POLICY_VERSION_MINIMUM 3.5)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wall -Wextra -Wpedantic")

option(BUILD_TESTS "Build unit tests" ON)
option(BUILD_EXAMPLES "Build example executables" OFF)
option(BUILD_INTEGRATION_TESTS "Build read-only simulator integration probes" OFF)
option(BUILD_OFFLINE_HARNESS "Build the in-memory five-layer functional harness independently of GoogleTest" ON)

find_package(nlohmann_json 3.2.0 REQUIRED)

if(BUILD_TESTS)
    enable_testing()
    if(NOT TARGET GTest::gtest)
        set(_gtest_candidates
            "${CMAKE_CURRENT_SOURCE_DIR}/../ardupilot/modules/gtest/googletest"
            "${CMAKE_CURRENT_SOURCE_DIR}/../../ardupilot/modules/gtest/googletest"
        )
        foreach(_gtest_vendor IN LISTS _gtest_candidates)
            if(EXISTS "${_gtest_vendor}/CMakeLists.txt")
                add_subdirectory("${_gtest_vendor}" "${CMAKE_BINARY_DIR}/googletest")
                if(TARGET gtest AND NOT TARGET GTest::gtest)
                    add_library(GTest::gtest ALIAS gtest)
                endif()
                if(TARGET gtest_main AND NOT TARGET GTest::gtest_main)
                    add_library(GTest::gtest_main ALIAS gtest_main)
                endif()
                break()
            endif()
        endforeach()
        if(NOT TARGET GTest::gtest)
            find_package(GTest REQUIRED)
        endif()
    endif()
endif()

add_library(cfr_validator INTERFACE)
target_include_directories(cfr_validator INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)
target_link_libraries(cfr_validator INTERFACE nlohmann_json::nlohmann_json)
target_compile_features(cfr_validator INTERFACE cxx_std_20)

add_subdirectory(src)

add_executable(mission_runner
    ${CMAKE_CURRENT_SOURCE_DIR}/../demo/backend/mission_runner.cpp
)
target_include_directories(mission_runner PRIVATE
    "${CMAKE_BINARY_DIR}/src/generated/mavlink"
)
add_dependencies(mission_runner cfr_ardupilot_mavlink_headers)
target_link_libraries(mission_runner PRIVATE
    cfr_layer3
    cfr_layer4
    cfr_webots_adapter
    cfr_ardupilot_adapter
    cfr_canonical_state_handoff
    cfr_layer5
)
target_compile_features(mission_runner PRIVATE cxx_std_20)

# The production-component offline harness is a standalone executable, not a GTest.
# It must remain buildable with BUILD_TESTS=OFF (GTest is not a prerequisite).
if(BUILD_OFFLINE_HARNESS)
    add_executable(five_layer_functional_harness
        tests/integration/five_layer_functional_harness.cpp
    )
    target_link_libraries(five_layer_functional_harness PRIVATE
        cfr_layer3
        cfr_ardupilot_adapter
        cfr_canonical_state_handoff
        cfr_layer5
    )
    target_compile_features(five_layer_functional_harness PRIVATE cxx_std_20)
    add_dependencies(five_layer_functional_harness cfr_ardupilot_mavlink_headers)
    set_target_properties(five_layer_functional_harness PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/unit"
    )
endif()

if(BUILD_TESTS)
    add_subdirectory(tests)
    add_executable(cfr_validate_cli integration/cfr_validate_cli.cpp)
    target_link_libraries(cfr_validate_cli PRIVATE cfr_validator_impl)
    target_compile_features(cfr_validate_cli PRIVATE cxx_std_20)
endif()

install(DIRECTORY include/ DESTINATION include)
