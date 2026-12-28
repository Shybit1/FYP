add_executable(ardupilot_sitl_probe ardupilot_sitl_probe.cpp)
target_link_libraries(ardupilot_sitl_probe PRIVATE cfr_canonical_state_handoff)
target_compile_features(ardupilot_sitl_probe PRIVATE cxx_std_20)

add_executable(recorded_canonical_state_replay
	"${CMAKE_CURRENT_SOURCE_DIR}/../../../research/evidence/level3_packageC/recorded_canonical_state_replay.cpp"
)
target_link_libraries(recorded_canonical_state_replay PRIVATE cfr_canonical_state_handoff)
target_compile_features(recorded_canonical_state_replay PRIVATE cxx_std_20)
add_test(NAME RecordedCanonicalStateReplay
	COMMAND recorded_canonical_state_replay
		"${CMAKE_CURRENT_SOURCE_DIR}/../../../research/evidence/level3_packageB/raw/passive_requested_mavlink.jsonl"
)

add_executable(health_assessment_fixture_report
	"${CMAKE_CURRENT_SOURCE_DIR}/../../../research/evidence/level3_packageC/health_assessment_fixture_report.cpp"
)
target_link_libraries(health_assessment_fixture_report PRIVATE cfr_layer5)
target_compile_features(health_assessment_fixture_report PRIVATE cxx_std_20)
