AUDIT ONLY — PRE-LAYER-4 ARCHITECTURE STUDY

Do not modify any files.

Audit the repository specifically for the upcoming Layer 4 flight-controller integration.

Inspect:
- ardupilot/
- simulator/Gazebo-related files
- SITL configuration
- MAVLink-related tooling
- MAVProxy/pymavlink/MAVSDK/ROS2 if present
- launch scripts
- vehicle models
- worlds
- existing integration scripts
- existing tests
- documentation
- any existing Layer 4 implementation

Also inspect the frozen Layer 3 TCS output contract only as a consumer:
determine exactly what fields Layer 4 would receive.

Produce a factual report with:

1. Existing flight-controller infrastructure
2. Existing simulator infrastructure
3. Existing communication/telemetry infrastructure
4. Existing vehicle/model configuration
5. Existing launch/build commands
6. Existing tests
7. Exact TCS → flight-controller integration gap
8. What Layer 4 must implement
9. What should remain delegated to ArduPilot
10. Recommended Layer 4 architecture
11. Recommended first milestone
12. Risks/blockers
13. Files that would need modification/addition

IMPORTANT:
- Do not modify Layer 1, Layer 2, Layer 3, the L2→L3 adapter, CFR schemas, or TCS schemas.
- Do not write implementation code.
- Do not invent capabilities that are not present in the repository.
- Clearly distinguish observed facts from recommendations.
- End with a proposed Layer 4 implementation boundary.

The output will be used to write the Layer 4 PRD.
