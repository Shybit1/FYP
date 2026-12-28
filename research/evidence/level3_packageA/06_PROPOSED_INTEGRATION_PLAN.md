# 06 - Proposed Integration Plan

No implementation is included in this package.

| Priority | Change | Purpose | Component | Dependency | Difficulty | Verification | Research value | Risk |
|---|---|---|---|---|---|---|---|---|
| 1 | SITL loopback profile | Pin loopback host/port and serial endpoints | Adapter config | Native SITL binary | Low | ss/netstat + passive probe | Operational compatibility | Low |
| 2 | Request/parse attitude and velocity streams | Complete Layer 5 telemetry | MAVLink transport | Existing decode code | Low | Packet/unit/integration tests | High | Low |
| 3 | Canonical SITL heartbeat readiness | Connect real SITL readiness to existing state | Adapter/hand-off | Verified heartbeat | Low | 5-second stable readiness test | High | Low |
| 4 | Stream frequency probe | Measure heartbeat, attitude, position and actuator candidates | Passive probe | Pymavlink or adapter observer | Low | Long bounded capture; histogram Hz | High | Low |
| 5 | Paired actuator command/response | Investigate actual measured actuator channels | Adapter/telemetry model | ArduPilot message support | Medium | Source packet provenance and paired timestamps | High | Medium |
| 6 | Three-axis angular-rate ingestion | Add gyro rates if distinct and measured | Adapter/canonical state | MAVLink/ArduPilot stream | Medium | Units/frame/frequency validation | High | Medium |
| 7 | Independent controller adapter | Reuse existing state handoff for controller infrastructure | Integration layer | Canonical state v2 | Medium | Replay and co-simulation tests | High | Medium |
| 8 | Real-time characterization | Quantify wall/simulation clock divergence | Benchmark harness | One SITL + backend | Medium | Jitter and dropped packet tests | High | Medium |
| 9 | Mission/command interoperability | Minimum code only after read-only compatibility | Adapter | MAVLink mission/command implementation | High | Passive then bounded storage tests | Medium | High |

Reuse existing source and transport structures. Do not replace mock behavior with fake measurements or add synthetic actuator data.
