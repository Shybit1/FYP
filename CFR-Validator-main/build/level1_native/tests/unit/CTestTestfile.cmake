# CMake generated Testfile for 
# Source directory: /workspaces/FYP/CFR-Validator-main/tests/unit
# Build directory: /workspaces/FYP/CFR-Validator-main/build/level1_native/tests/unit
# 
# This file includes the relevant testing commands required for 
# testing this directory and lists subdirectories to be tested as well.
add_test([=[CFRValidatorUnitTests]=] "/workspaces/FYP/CFR-Validator-main/build/level1_native/tests/unit/cfr_validator_tests")
set_tests_properties([=[CFRValidatorUnitTests]=] PROPERTIES  _BACKTRACE_TRIPLES "/workspaces/FYP/CFR-Validator-main/tests/unit/CMakeLists.txt;30;add_test;/workspaces/FYP/CFR-Validator-main/tests/unit/CMakeLists.txt;0;")
add_test([=[Layer3AcceptanceTests]=] "/workspaces/FYP/CFR-Validator-main/build/level1_native/tests/unit/layer3_acceptance_tests")
set_tests_properties([=[Layer3AcceptanceTests]=] PROPERTIES  _BACKTRACE_TRIPLES "/workspaces/FYP/CFR-Validator-main/tests/unit/CMakeLists.txt;44;add_test;/workspaces/FYP/CFR-Validator-main/tests/unit/CMakeLists.txt;0;")
add_test([=[CanonicalCfrIntegrationTests]=] "/workspaces/FYP/CFR-Validator-main/build/level1_native/tests/unit/cfr_integration_tests")
set_tests_properties([=[CanonicalCfrIntegrationTests]=] PROPERTIES  _BACKTRACE_TRIPLES "/workspaces/FYP/CFR-Validator-main/tests/unit/CMakeLists.txt;68;add_test;/workspaces/FYP/CFR-Validator-main/tests/unit/CMakeLists.txt;0;")
add_test([=[Layer4AdapterTests]=] "/workspaces/FYP/CFR-Validator-main/build/level1_native/tests/unit/layer4_adapter_tests")
set_tests_properties([=[Layer4AdapterTests]=] PROPERTIES  _BACKTRACE_TRIPLES "/workspaces/FYP/CFR-Validator-main/tests/unit/CMakeLists.txt;82;add_test;/workspaces/FYP/CFR-Validator-main/tests/unit/CMakeLists.txt;0;")
add_test([=[ArduPilotAdapterTests]=] "/workspaces/FYP/CFR-Validator-main/build/level1_native/tests/unit/ardupilot_adapter_tests")
set_tests_properties([=[ArduPilotAdapterTests]=] PROPERTIES  _BACKTRACE_TRIPLES "/workspaces/FYP/CFR-Validator-main/tests/unit/CMakeLists.txt;100;add_test;/workspaces/FYP/CFR-Validator-main/tests/unit/CMakeLists.txt;0;")
add_test([=[webots_adapter_tests]=] "/workspaces/FYP/CFR-Validator-main/build/level1_native/tests/unit/webots_adapter_tests")
set_tests_properties([=[webots_adapter_tests]=] PROPERTIES  _BACKTRACE_TRIPLES "/workspaces/FYP/CFR-Validator-main/tests/unit/CMakeLists.txt;111;add_test;/workspaces/FYP/CFR-Validator-main/tests/unit/CMakeLists.txt;0;")
add_test([=[Layer5FaultRecoveryTests]=] "/workspaces/FYP/CFR-Validator-main/build/level1_native/tests/unit/layer5_fault_recovery_tests")
set_tests_properties([=[Layer5FaultRecoveryTests]=] PROPERTIES  _BACKTRACE_TRIPLES "/workspaces/FYP/CFR-Validator-main/tests/unit/CMakeLists.txt;122;add_test;/workspaces/FYP/CFR-Validator-main/tests/unit/CMakeLists.txt;0;")
add_test([=[Layer5AircraftStateIntegrationTests]=] "/workspaces/FYP/CFR-Validator-main/build/level1_native/tests/unit/layer5_aircraft_state_integration_tests")
set_tests_properties([=[Layer5AircraftStateIntegrationTests]=] PROPERTIES  _BACKTRACE_TRIPLES "/workspaces/FYP/CFR-Validator-main/tests/unit/CMakeLists.txt;133;add_test;/workspaces/FYP/CFR-Validator-main/tests/unit/CMakeLists.txt;0;")
