add_library(cfr_validator_impl
    types.cpp
    clock.cpp
    validator.cpp
    simulator.cpp
    constraint_engine.cpp
    refinement_engine.cpp
    aircraft_state_validator.cpp
    vmp_builder.cpp
    audit_logger.cpp
    json_boundary.cpp
)

target_include_directories(cfr_validator_impl PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/../include
)

target_link_libraries(cfr_validator_impl PUBLIC
    cfr_validator
)

target_compile_features(cfr_validator_impl PRIVATE cxx_std_20)

add_library(cfr_layer3 trajectory_generator.cpp)
target_include_directories(cfr_layer3 PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/../include
)
target_link_libraries(cfr_layer3 PUBLIC cfr_validator_impl)
target_compile_features(cfr_layer3 PRIVATE cxx_std_20)

add_library(cfr_layer4
    flight_controller_adapter.cpp
    mock_flight_controller_adapter.cpp
)
target_include_directories(cfr_layer4 PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/../include
)
target_link_libraries(cfr_layer4 PUBLIC cfr_layer3)
target_compile_features(cfr_layer4 PRIVATE cxx_std_20)

add_library(cfr_layer5
    layer5/fault_recovery.cpp
    layer5/runtime_advisory.cpp
)
target_include_directories(cfr_layer5 PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/../include
)
target_link_libraries(cfr_layer5 PUBLIC cfr_validator_impl)
target_compile_features(cfr_layer5 PRIVATE cxx_std_20)

find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_package(Threads REQUIRED)

add_library(cfr_webots_adapter
    webots/webots_adapter.cpp
)
target_include_directories(cfr_webots_adapter PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/../include
)
target_link_libraries(cfr_webots_adapter PUBLIC cfr_layer4 Threads::Threads)
target_compile_features(cfr_webots_adapter PRIVATE cxx_std_20)

set(_ardupilot_mavlink_root_candidates
    "${CMAKE_CURRENT_SOURCE_DIR}/../../ardupilot"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../../ardupilot"
    "${CMAKE_CURRENT_SOURCE_DIR}/../ardupilot"
)
set(_ardupilot_mavlink_xml "")
set(_ardupilot_mavlink_gen "")
foreach(_candidate IN LISTS _ardupilot_mavlink_root_candidates)
    if(EXISTS "${_candidate}/modules/mavlink/message_definitions/v1.0/ardupilotmega.xml" AND EXISTS "${_candidate}/modules/mavlink/pymavlink/tools/mavgen.py")
        set(_ardupilot_mavlink_xml "${_candidate}/modules/mavlink/message_definitions/v1.0/ardupilotmega.xml")
        set(_ardupilot_mavlink_gen "${_candidate}/modules/mavlink/pymavlink/tools/mavgen.py")
        break()
    endif()
endforeach()

# The distribution contains the *previously generated* MAVLink C headers but
# omits the ArduPilot XML/generator checkout. Using them must be explicit.
option(USE_ARCHIVED_MAVLINK_HEADERS
    "Reuse the distributed generated MAVLink headers (offline build only)" OFF)
set(_mavlink_generated_dir "${CMAKE_CURRENT_BINARY_DIR}/generated/mavlink")
if(_ardupilot_mavlink_xml AND _ardupilot_mavlink_gen)
    add_custom_command(
        OUTPUT "${_mavlink_generated_dir}/ardupilotmega/mavlink.h"
        COMMAND ${Python3_EXECUTABLE} "${_ardupilot_mavlink_gen}"
            --lang=C --wire-protocol=2.0 --output "${_mavlink_generated_dir}"
            "${_ardupilot_mavlink_xml}"
        DEPENDS "${_ardupilot_mavlink_gen}" "${_ardupilot_mavlink_xml}"
        VERBATIM
    )
    add_custom_target(cfr_ardupilot_mavlink_headers
        DEPENDS "${_mavlink_generated_dir}/ardupilotmega/mavlink.h")
elseif(USE_ARCHIVED_MAVLINK_HEADERS)
    set(_archived_mavlink_dir
        "${CMAKE_CURRENT_SOURCE_DIR}/../build/src/generated/mavlink")
    if(NOT EXISTS "${_archived_mavlink_dir}/ardupilotmega/mavlink.h")
        message(FATAL_ERROR
            "Explicit archived-header mode requested, but generated headers are absent: ${_archived_mavlink_dir}")
    endif()
    message(WARNING
        "Using archived MAVLink headers; they are not regenerated from the ArduPilot XML in this build. This is for offline verification, NOT SITL/flight deployment.")
    add_custom_target(cfr_ardupilot_mavlink_headers
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${_mavlink_generated_dir}"
        COMMAND "${CMAKE_COMMAND}" -E copy_directory "${_archived_mavlink_dir}" "${_mavlink_generated_dir}"
        COMMENT "Copying explicitly selected archived MAVLink headers"
        VERBATIM
    )
else()
    message(FATAL_ERROR
        "MAVLink XML/generator missing. For the distributed offline archive, configure with -DUSE_ARCHIVED_MAVLINK_HEADERS=ON. Do NOT use this fallback for flight deployment.")
endif()

add_library(cfr_ardupilot_adapter
    ardupilot/ardupilot_adapter.cpp
    ardupilot/sitl_network_safety.cpp
)
target_include_directories(cfr_ardupilot_adapter PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/../include
)
target_include_directories(cfr_ardupilot_adapter PRIVATE ${_mavlink_generated_dir})
target_link_libraries(cfr_ardupilot_adapter PUBLIC cfr_layer4 Threads::Threads)
add_dependencies(cfr_ardupilot_adapter cfr_ardupilot_mavlink_headers)
target_compile_features(cfr_ardupilot_adapter PRIVATE cxx_std_20)

add_library(cfr_canonical_state_handoff
    ardupilot/canonical_state_handoff.cpp
)
target_include_directories(cfr_canonical_state_handoff PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/../include
)
target_link_libraries(cfr_canonical_state_handoff PUBLIC
    cfr_ardupilot_adapter
    cfr_validator_impl
)
target_compile_features(cfr_canonical_state_handoff PRIVATE cxx_std_20)

get_target_property(_layer3_links cfr_layer3 LINK_LIBRARIES)
get_target_property(_layer2_links cfr_validator_impl LINK_LIBRARIES)
get_target_property(_layer4_links cfr_layer4 LINK_LIBRARIES)
if(NOT _layer3_links STREQUAL "cfr_validator_impl" OR "cfr_layer3" IN_LIST _layer2_links)
    message(FATAL_ERROR "Layer 3 must depend on Layer 2 core, never the reverse")
endif()
if(NOT _layer4_links STREQUAL "cfr_layer3" OR "cfr_layer4" IN_LIST _layer3_links)
    message(FATAL_ERROR "Layer 4 must depend on Layer 3, never the reverse")
endif()
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/trajectory_generator.cpp" _layer3_source)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/../include/cfr_validator/trajectory_generator.hpp" _layer3_header)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/flight_controller_adapter.cpp" _layer4_source)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/../include/cfr_validator/flight_controller_adapter.hpp" _layer4_header)
string(TOUPPER "${_layer3_source}\n${_layer3_header}\n${_layer3_links}" _layer3_dependency_surface)
string(TOUPPER "${_layer4_source}\n${_layer4_header}\n${_layer4_links}" _layer4_dependency_surface)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/ardupilot/ardupilot_adapter.cpp" _ardupilot_source)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/../include/cfr_validator/ardupilot/ardupilot_adapter.hpp" _ardupilot_header)
string(TOUPPER "${_ardupilot_source}\n${_ardupilot_header}" _ardupilot_dependency_surface)
foreach(_forbidden ARDUPILOT PX4 MAVLINK GAZEBO WEBOTS XPLANE ROS)
    if("${_layer3_dependency_surface}" MATCHES "${_forbidden}")
        message(FATAL_ERROR "Controller/simulator dependency leaked into Layer 3: ${_forbidden}")
    endif()
    if("${_layer4_dependency_surface}" MATCHES "${_forbidden}")
        message(FATAL_ERROR "Controller/simulator dependency leaked into the generic Layer 4 interface: ${_forbidden}")
    endif()
    if("${_ardupilot_dependency_surface}" MATCHES "${_forbidden}")
        message(STATUS "ArduPilot adapter surface intentionally includes controller-specific design markers: ${_forbidden}")
    endif()
endforeach()
