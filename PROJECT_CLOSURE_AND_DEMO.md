# Five-Layer UAV FYP — Engineering Closure & Demonstration Handoff
**Audited and enhanced:** 2 December 2026  
**Input:** `fyp_corrected_candidatee.zip` (SHA-256 `807572edab97a1d79d9b7b5a01357df0debfb79156afda63f9781bb6d09f7e11`).  
**Decision:** **Offline GUIDE DEMO READY** on the tested Linux environment; **full production engineering closure NOT established**. No connected autopilot, flight, SITL or actuator testing was performed during this work.

## 1. Start the guide demonstration

From this directory:

```bash
./demo/run_guide_demo.sh
# or
./demo/run_demo.sh --offline-guide
```

Open **http://127.0.0.1:8010/guide.html**. This binds **127.0.0.1** only. It does not connect to ArduPilot or a simulator. The **Archive** button opens the existing saved-harness evidence dashboard within the same local server. Use `--port 8011` if port 8010 is occupied.

Run the self-check and complete deterministic demo acceptance (requires Python 3.11+, installed ANTLR Python runtime, pytest, Node.js, and an executable Linux x86-64 archived mission runner):

```bash
python3 -m demo.guide_demo --check
./demo/run_guide_acceptance.sh
```

For a demo with **actual source-compiled Layer 4 in-memory ArduPilotAdapter and Layer 5 canonical handoff**, you must separately build the existing `CFR-Validator-main/tests/integration/five_layer_functional_harness.cpp` under compatible C++ dependencies, then provide `FIVE_LAYER_HARNESS=/path/to/five_layer_functional_harness ./demo/run_offline_demo.sh`. This is distinct from the new guide demo. The harness source exists, but its executable is absent from the supplied archive. The guide demo never silently substitutes for it.

## 2. Evidence and what actually runs

| Stage | Guide demo implementation | What the output proves | Not established here |
|---|---|---|---|
| Layer 1: command | **Actual Python normalization, grammar parsing, extraction and CFR builder**, with a narrowly scoped offline cardinal-number dependency fallback | Supported English commands produce CFR; invalid commands are rejected | General open-domain natural language, speech recognition, Kannada command parsing, unconstrained command execution |
| Layer 2: constraints | **Original archived C++ mission runner** invokes validator | CFR is checked by the archived validator; contract mutation rejected | Fresh compile/source-binary equivalence, all aircraft/terrain constraints |
| Layer 3: trajectory | **Original archived C++ runner** emits mission and TCS | Real archived trajectory records and actual rejection/error messages; five tested supported commands work | Verified flight dynamics, precise aerodynamic feasibility, all mission intents; formation rejected |
| Layer 4: interface | **MockFlightControllerAdapter** | Offline mock lifecycle transitions and completion with no sockets | Actual ArduPilot SITL/hardware acceptance, INDI controller, disturbance rejection, closed-loop tracking or mission execution |
| Layer 5: monitoring | **Original archived C++ advisory** consumes a reconstructed/rebased archived canonical telemetry document | Actual advisory status and signals on a clearly identified historical test fixture; optional warnings and required-field failures demo | Fresh production canonical producer in guide path, Bi-LSTM detection, continuous 100 Hz classifier, real CEM reallocation, actuator intervention or recovered flight |
| Evidence dashboard | Existing historical in-memory production-component artifacts, read-only | Browsing and exporting archived five-layer execution evidence | Live health telemetry, live mission upload or hardware outputs |

The guide frontend's **playback of five stages is post-run disclosure of recorded outputs**. It is not a live per-layer stream. Its map draws generated waypoints, not GPS aircraft tracks. The UI includes English/Kannada *display-label* switching; operator-command parsing remains English. The new guide API is memory-only and stores the last 40 runs per server lifetime, not a durable audit log.

## 3. Engineering gaps: corrected here versus outstanding

| Issue found in supplied archive | Disposition | Evidence |
|---|---|---|
| No reliable one-command browser demo without a local full C++ development build | **CLOSED FOR MOCK DEMO:** added `demo/run_guide_demo.sh`, safe `run_demo.sh --offline-guide`, and separate mock guide server | `python -m demo.guide_demo --check`, guide HTTP tests |
| Original frontend assumes optional text fields always have `.value` in a JS stub and aborts the request | **CLOSED:** hardened optional form values; startup/client regressions improved from 7/35 to 29/35 | JS test log; remaining six tests require unavailable production harness/environment |
| Missing optional `word2number` package prevents Layer 1 from starting | **CLOSED FOR SUPPORTED OFFLINE INTEGER EXPRESSIONS:** conservative local fallback, explicit errors outside supported forms | 2 fallback tests, guide/Layer1 tests. Install upstream dependency for full parity. |
| Old offline launcher contains a hardcoded `/tmp` build path and `.venv` assumption | **CLOSED FOR DIAGNOSTICS/PORTABILITY:** accepts `FIVE_LAYER_HARNESS` or `FYP_OFFLINE_HARNESS_BUILD_DIR`, with explicit fail-closed message | harness-absent launch test (exit 2 with instructions) |
| Archived runner missing executable permissions on extraction | **CLOSED IN THIS DISTRIBUTION:** executable bits set | guide smoke and acceptance |
| Need diverse genuine successes and failures in a browser demo | **CLOSED FOR MOCK DEMO:** mission presets; success, command rejection, unsupported capability, schema fault, source mismatch, missing/stale critical evidence, warning missing/stale | 38/38 controlled acceptance runs; 11 HTTP/unit tests |
| Need layer-by-layer evidence inspection, bilingual display, route visualization, export and historical evidence | **CLOSED FOR MOCK DEMO:** new responsive `guide.html`, `guide.css`, `guide.js`, playback, JSON inspector, SVG route, session history, export, language-label toggle, link to read-only archived-harness dashboard | HTTP static/API tests; JS syntax checks; source inspection |
| Require source-level rebuild from this package in this environment | **BLOCKED:** `nlohmann/json.hpp` and GTest not installed; no fresh complete build performed. The normal existing `run_demo.sh` still requires a complete toolchain | original `CMakeLists.txt` uses `find_package(nlohmann_json REQUIRED)` / GTest; baseline build failure |
| Real source-compiled L4→L5 integration harness runnable here | **BLOCKED:** harness C++ source exists but binary is missing from archive; source compilation needs unavailable dependencies. Historical artifacts document previous in-memory execution | source inspection; `run_offline_demo.sh` guard |
| Real Layer 4 INDI/MPC/disturbance-rejection controller | **NOT IMPLEMENTED/VERIFIED IN THIS ARCHIVE'S CODE PATH:** current Layer 4 comprises command/trajectory adapters and mock/Webots/ArduPilot interfaces | source symbols/adapter APIs; no proof of physical closed-loop control |
| Real Layer 5 continuously trained Bi-LSTM fault classifier, CEM calculation/reallocation commands | **NOT ESTABLISHED:** existing Layer 5 is an advisory/fault-recovery subsystem, not a demonstrated 100 Hz trained model or live actuator allocator | source and archived advisory outputs, no control outputs |
| Complete SITL, motor-in-loop, physical flight and mission safety acceptance | **OUTSTANDING, ENVIRONMENT DEPENDENT:** not attempted and cannot be inferred from mock success | no SITL/hardware present |
| Geometric clearance invariant under encoded mission read-back | **NOT CLOSED:** prior research found controlled counterexamples; this package does not alter safety-critical mission acceptance. Production corrective mechanism requires separate specification, testing and review | prior N6.11–N6.16 findings (discussion), no new flight intervention |
| Novel RASEP algorithm/methodology | **NO-GO AS PRIMARY RESEARCH CONTRIBUTION:** useful assurance ideas retained, no scientifically defended new mathematical method | N6.15–N6.16 research decision from the project history |

The source archive also includes older readiness/evaluation reports; some record prior SITL experiments. They are **historical evidence**, not newly rerun validation and not a replacement for current acceptance.

## 4. What was actually tested here

- **11/11** new guide server/HTTP/fault-scenario tests passed.
- **2/2** numerical dependency fallback tests passed.
- **19/19** focused existing Python dashboard, console observability, verification and archived runner integration tests passed when the runner binary was explicitly selected.
- **38/38** controlled guide-acceptance cases passed (five supported mission intents, command and contract/capability failures, canonical provenance/freshness failures, and optional-warning assessment). Median host wall time **162.25 ms** across *these 38 mixed-case runs*, not an end-to-end flight latency or randomized performance sample. See `demo/results/guide_acceptance/acceptance.json` for the exact records and provenance.
- **8/8** archived Layer 5 C++ integration tests passed.
- **4/4** archived canonical C++ integration tests passed after a **temporary, cleaned up filesystem mapping** was provided for the original absolute-path fixture, including a local loopback fake-telemetry test. These are precompiled archived binaries, not fresh builds.
- Original existing JS tests improved to **29/35** passing; six harness-dependent or environment-dependent cases remain **unresolved**. Do not represent that set as a full pass.
- **Optional Chromium/Playwright DOM QA:** desktop and mobile layout, actual generated-route SVG rendering, five-stage playback, JSON inspection, Kannada UI-label toggle and fail-closed scenario all passed with **zero browser JavaScript exceptions**. The browser in this environment blocked direct HTTP navigation; the DOM test therefore injected responses generated by the **real offline backend**, while the separate HTTP tests verified the actual local API. This is not a browser-to-server E2E claim. See `demo/results/guide_acceptance/guide_desktop.png`, `guide_mobile.png` and `demo/tests/guide_browser_qa.py`.
- Source was not recompiled end-to-end. The original Layer4→Layer5 functional harness executable remains missing in this environment. Hardware and SITL tests: **none**.

**Test provenance:** tests ran on Linux x86-64 with Python 3.13.5 and Node.js 22.16.0. The archived runner SHA-256 is `1695901970cc1e86a62560140698c3af81ef0778f64b354e02b995c5211be4d5`; equivalence to all current sources was not proven. Rebuilding independently on the user's laptop requires a complete compatible toolchain.

## 5. Guide demonstration sequence for your professor

1. Open the **Assurance Studio** and point out the **MOCK CONTROLLER / NO FLIGHT AUTHORITY** banner.
2. Run **GO TO WAYPOINT ALPHA**: reveal five actual processing outputs and the generated trajectory. Inspect CFR, validated VMP, TCS, mock execution and Layer 5 advisory JSON.
3. Run **CLIMB TO 250 METERS AGL**: inspect an altitude trajectory and its waypoints.
4. Run **FORMATION WEDGE**: show an unsupported execution-capability rejection instead of invented formation flight.
5. Run **Missing reference (reject)**: show Layer 1 rejects an underspecified command before downstream execution.
6. Select **Critical latitude missing** or **Critical latitude stale**: show canonical preflight fail-closed, downstream mock execution **not executed**.
7. Select **Optional pitch missing** or **Optional pitch stale**: show real advisory classification on a *manually reconstructed* historical canonical fixture. Clarify this is not a live sensor failure.
8. Export JSON for a recorded execution. Open **ARCHIVE ↗** to show authentic saved in-memory harness results from an earlier test run; distinguish this from the current guide mock.
9. Open `demo/results/guide_acceptance/acceptance.md` and explain the engineering acceptance count and stated limitations.

## 6. Acceptance decision

**Ready for an explicitly labeled, interactive, repeatable offline FYP demonstration.** The new mock guide path should work when its original Linux runner and Python/ANTLR dependencies are available. **Not ready to claim complete production UAV autonomy, live fault-tolerant adaptive control, flight assurance, or a novel research algorithm.** Do not remove these restrictions from slides or demonstration narration.
