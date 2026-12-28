# 08 - Updated Claim/Evidence Matrix

| Claim | Evidence | Status | Boundary |
|---|---|---|---|
| SYS_STATUS fixture is portable across pinned and archived headers | Pinned and offline full builds, `ArduPilotAdapterTests` | Verified | Test fixture change only |
| Package B capture contains position, AMSL altitude, NED velocity, compass heading, attitude, GPS, and EKF records | Original 15,703-row JSONL and replay metrics | Observed | Latest values used; capture timestamps predate blocking receive |
| Captured telemetry satisfies canonical readiness | Production replay result | Rejected | GPS yaw is zero; true-north heading unavailable |
| Layer 5 distinguishes missing, stale, malformed, and incompatible observations | Existing 25-test suite and structured offline fixture outcomes | Verified | Fixtures are not SITL canonical observations |
| Health is advisory and emits no execution command | Runtime advisory serialization and offline non-interference scenario | Verified | No actuation path tested or added |
| Classifier features are compatible with captured SITL telemetry | Original feature/training code and raw zero/rate counts | Rejected | 10 Hz vs 100 Hz; zero response fields; absent command stream; mapping unverified |
| Concurrent SITL/observer/dashboard availability | Isolated 15-second benchmark and raw logs | Observed | Read-only dashboard health endpoint; telemetry disabled |
| Bounded runtime measurements establish hard real-time performance | No supporting evidence | Not claimed | Host/container observations only |
| Physical flight or hardware compatibility | No physical connection or flight | Out of scope | No aircraft command issued |