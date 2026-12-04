# Layer 2 Validator - Unit Tests
#
# Test coverage matrix:
# - Input validation (CFR schema, types, ranges)
# - State validation (freshness, completeness, numerical safety)
# - Simulation (straight flight, climb, descent, turn, energy)
# - Constraints (stall, airspeed, altitude, load factor, geofence)
# - Refinement (single iteration, multiple iterations, cycles, limits)
# - Numerical safety (NaN, Infinity, divergence)
# - Concurrency (independent requests)
# - Determinism (identical inputs → identical outputs)
# - Performance (latency benchmarks)

add_executable(cfr_validator_tests
    test_types_validation.cpp
    test_state_validation.cpp
    test_clock.cpp
    test_validator_contract.cpp
    test_layer2_acceptance.cpp
)

target_link_libraries(cfr_validator_tests
    cfr_validator_impl
    GTest::gtest
    GTest::gtest_main
)

target_compile_features(cfr_validator_tests PRIVATE cxx_std_20)

add_test(NAME CFRValidatorUnitTests COMMAND cfr_validator_tests)

add_executable(layer3_acceptance_tests
    test_layer3_acceptance.cpp
)

target_link_libraries(layer3_acceptance_tests
    cfr_layer3
    GTest::gtest
    GTest::gtest_main
)

target_compile_features(layer3_acceptance_tests PRIVATE cxx_std_20)

add_test(NAME Layer3AcceptanceTests COMMAND layer3_acceptance_tests)

add_executable(cfr_integration_tests
    test_cfr_integration.cpp
)

target_compile_definitions(cfr_integration_tests PRIVATE
    CFR_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../../../CNL-Normalizer-main/integration/fixtures/cfr"
)

target_link_libraries(cfr_integration_tests
    cfr_validator_impl
    cfr_canonical_state_handoff
    GTest::gtest
    GTest::gtest_main
)

target_include_directories(cfr_integration_tests PRIVATE
    "${CMAKE_BINARY_DIR}/src/generated/mavlink"
)
add_dependencies(cfr_integration_tests cfr_ardupilot_mavlink_headers)

target_compile_features(cfr_integration_tests PRIVATE cxx_std_20)

add_test(NAME CanonicalCfrIntegrationTests COMMAND cfr_integration_tests)

add_executable(layer4_adapter_tests
    test_layer4_adapter.cpp
)

target_link_libraries(layer4_adapter_tests
    cfr_layer4
    GTest::gtest
    GTest::gtest_main
)

target_compile_features(layer4_adapter_tests PRIVATE cxx_std_20)

add_test(NAME Layer4AdapterTests COMMAND layer4_adapter_tests)

add_executable(ardupilot_adapter_tests
    test_ardupilot_adapter.cpp
)

target_link_libraries(ardupilot_adapter_tests
    cfr_ardupilot_adapter
    GTest::gtest
    GTest::gtest_main
)

target_include_directories(ardupilot_adapter_tests PRIVATE
    "${CMAKE_BINARY_DIR}/src/generated/mavlink"
)

target_compile_features(ardupilot_adapter_tests PRIVATE cxx_std_20)

add_test(NAME ArduPilotAdapterTests COMMAND ardupilot_adapter_tests)

add_executable(webots_adapter_tests
    test_webots_adapter.cpp
)
target_link_libraries(webots_adapter_tests
    cfr_webots_adapter
    GTest::gtest
    GTest::gtest_main
)
target_compile_features(webots_adapter_tests PRIVATE cxx_std_20)
add_test(NAME webots_adapter_tests COMMAND webots_adapter_tests)

add_executable(layer5_fault_recovery_tests
    test_layer5_fault_recovery.cpp
)
target_link_libraries(layer5_fault_recovery_tests
    cfr_layer5
    GTest::gtest
    GTest::gtest_main
)
target_compile_features(layer5_fault_recovery_tests PRIVATE cxx_std_20)
add_test(NAME Layer5FaultRecoveryTests COMMAND layer5_fault_recovery_tests)

add_executable(layer5_aircraft_state_integration_tests
    test_layer5_aircraft_state_integration.cpp
)
target_link_libraries(layer5_aircraft_state_integration_tests
    cfr_layer5
    GTest::gtest
    GTest::gtest_main
)
target_compile_features(layer5_aircraft_state_integration_tests PRIVATE cxx_std_20)
add_test(NAME Layer5AircraftStateIntegrationTests COMMAND layer5_aircraft_state_integration_tests)

# five_layer_functional_harness is built by the root CMakeLists.txt independently of GTest.
