# Layer 4→5 Harness Recovery — 2 December 2026

## Engineering status: PARTIAL / SOURCE BUILD BLOCKED BY ONE MISSING HEADER

**The requested genuine 985-line `five_layer_functional_harness.cpp` has NOT been compiled or executed in this environment.** The original test source is present. The project now has a standalone, GoogleTest-independent CMake target, an explicit offline cached-MAVLink-header mode, a single-command build entry point and a fail-closed demo launcher. There is no substitution of the archived/mock implementation for the genuine harness.

### Verified today

| Check | Result | Meaning |
|---|---:|---|
| Standalone CMake target, `BUILD_TESTS=OFF` | CONFIGURE PASS | Only graph/configuration: a **temporary nonfunctional placeholder** `nlohmann/json.hpp` was provided in `/tmp` so CMake could find a path. **Not** a compile or working library; not shipped. |
| Missing dependency detection | EXPECTED EXIT 2 | Build helper refuses to claim completion until real `nlohmann/json.hpp` is present. |
| Full-harness launcher with no binary | EXPECTED EXIT 2 | No silent mock fallback. |
| Selected archived production ArduPilot adapter tests | **12/12 PASS** | Includes in-memory adapter operations, telemetry health, fake-peer loopback readback and error handling. **Archived binary**, not rebuilt. |
| Archived canonical integration suite | **4/4 PASS** | Includes canonical serializer and fake-peer local UDP. Original executable copied to temporary directory, fixture path constant relocated in the copy only; input and source unchanged. |
| Archived Layer 5 integration suite | **8/8 PASS** | Preserves evidence, stale/invalid guard and other acceptance. Archived binary. |
| Archived guide/mock end-to-end check | PASS | Real Layer 1 Python, archived Layer 2/3/5, MOCK Layer 4; NOT the production adapter harness. |
| New CMake/launcher contract unit tests | **4/4 PASS** | Source wiring and fail-closed provenance labeling. |
| SITL or hardware | **NOT RUN** | Remains out of scope. |

The component acceptance report is `demo/results/component_harness_acceptance.json`. Its status `PASS_COMPONENTS_ONLY` is deliberate. The genuine Layer 4→5 harness executable is still absent. The closest production-component runtime test already in the supplied archive is `CFR-Validator-main/tests/integration/five_layer_functional_harness.cpp`; it has not run here. No backend or frontend status should relabel the mock/component evidence as that harness.

### Why compilation is blocked

The required **nlohmann JSON C++ header** is absent in the runtime. The included prebuilt static libraries and generated MAVLink headers cannot substitute for C++ template headers during compilation. External package acquisition is unavailable from this container. The distributed archive also omits the ArduPilot MAVLink XML/generator, but *does* include archived generated C headers; these are now reusable only with an explicit offline build option. GoogleTest is not needed for the genuine harness because it has its own `main` and is now a standalone CMake target.

### Run the genuine source harness once the real dependency is installed

In a Linux or WSL2 development terminal after extracting the project:

```bash
sudo apt-get install -y cmake g++ nlohmann-json3-dev
./demo/build_offline_harness.sh
./demo/run_offline_demo.sh
```

If the dependency is installed into the project's Python environment, or in a nonstandard include directory:

```bash
export FYP_NLOHMANN_JSON_INCLUDE_DIR=/absolute/path/to/include
./demo/build_offline_harness.sh
```

The include directory must contain `nlohmann/json.hpp`. This script builds a fresh `CFR-Validator-main/build/harness_offline/tests/unit/five_layer_functional_harness` using actual project source and the explicitly selected *archived* MAVLink C headers. It disables GTest for the harness build. Build/execute results on your environment still require acceptance; do **not** assume source compilation and runtime are guaranteed merely because CMake configures.

### Run the currently verified available component acceptance suite

```bash
python3 demo/verify_archived_components.py
python3 -m unittest -v demo.tests.test_harness_wiring
```

The first command runs existing Linux x86-64 C++ test binaries with separate archived components, plus the mock guide smoke check. It can use a temporary modified **copy** of an archived test executable to relocate an old hardcoded fixture path without requiring root privileges or changing the shipped source. It does not compile the missing full harness.

### Files changed

- `CFR-Validator-main/CMakeLists.txt`: standalone `BUILD_OFFLINE_HARNESS` target; executable output at documented launcher path.
- `CFR-Validator-main/tests/unit/CMakeLists.txt`: remove duplicate target from GTest-only directory.
- `CFR-Validator-main/src/CMakeLists.txt`: optionally copy existing generated MAVLink C headers when explicitly selected; normal XML-generated behavior unchanged.
- `demo/build_offline_harness.sh`: detects dependency, configures and builds with no silent mock substitution.
- `demo/run_offline_demo.sh`: portable default build path and correct build invocation; still fails closed.
- `demo/verify_archived_components.py`: portable separate-component acceptance and provenance report.
- `demo/tests/test_harness_wiring.py`: checks harness wiring and honest labels.

**Next physical engineering gate:** install real `nlohmann/json.hpp`, compile the genuine harness, execute `demo/run_offline_demo.sh`, and inspect all scenario, non-interference and canonical provenance checks. No claim of B02 full closure before that.
