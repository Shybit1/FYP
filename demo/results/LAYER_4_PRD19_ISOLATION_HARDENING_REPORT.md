# PRD19 — SITL Runtime Isolation Gate Hardening

## Result

**PASS — source-level isolation gate hardening implemented and tested with synthetic `/proc` fixtures.** No SITL was started, no MAVLink traffic was generated, and no physical endpoint was contacted.

The verifier now reads route and socket evidence through the configured ArduCopter process's `/proc/<pid>/net` view, which is tied to the SITL network namespace. It accepts an empty route set or only explicitly reviewed loopback routes, rejects all other routes, and rejects wildcard TCP/UDP socket bindings without an exception. Existing process identity, shared namespace, and loopback-interface checks remain intact.

## Implementation

Changed paths:

- `CFR-Validator-main/include/cfr_validator/ardupilot/sitl_network_safety.hpp`
- `CFR-Validator-main/src/ardupilot/sitl_network_safety.cpp`
- `CFR-Validator-main/tests/unit/test_ardupilot_adapter.cpp`
- `demo/results/LAYER_4_PRD19_ISOLATION_HARDENING_REPORT.md`
- `demo/results/LAYER_4_PRD19_ISOLATION_HARDENING_EVIDENCE.json`

### Route policy

- Both `net/route` and `net/ipv6_route` are mandatory and must be readable. Missing, empty/malformed IPv4 headers, malformed entries, or unrecognized fields reject verification.
- An IPv4 route is permitted only for `lo`, destination `127.0.0.0/8` (the `/proc/net/route` little-endian encoding), zero gateway, the `UP` flag only, the exact loopback mask, and metric zero.
- An IPv6 route is permitted only for `::1/128` on `lo`, with an unspecified source prefix and zero next hop. The verifier recognizes the documented `/proc/net/ipv6_route` loopback encodings.
- Empty route tables are accepted. Default routes, external/interface routes, and every unreviewed route reject verification.
- Accepted and observed route rows are preserved in `SitlNetworkIsolationEvidence` and its JSON representation, including rows examined before a rejection.

### Socket policy

- TCP, TCP6, UDP, and UDP6 tables remain mandatory and must parse.
- Loopback-addressed sockets remain allowed.
- IPv4 `0.0.0.0` and IPv6 `::` wildcard bindings are explicitly identified and rejected; no namespace-wide wildcard exception remains.
- Each recorded binding includes a `wildcard` boolean.

The existing process identity (`comm == arducopter`), shared network namespace, and exactly-loopback interface requirements were not changed. The verifier remains a precondition to the mission runner's existing runtime gate; this change does not run or replace that gate.

## Tests and validation

Focused synthetic `/proc` tests cover empty routes, reviewed loopback routes, IPv4/IPv6 default and external routes, malformed and missing route evidence, wildcard TCP and UDP sockets, accepted loopback sockets, missing socket evidence, external interfaces, namespace mismatch, and process identity.

| Check | Result |
|---|---|
| Build `ardupilot_adapter_tests` | Passed |
| PRD4 safety fixtures, direct GoogleTest filter | **12/12 passed** |
| PRD4 safety fixtures, CTest with the same test filter | Passed |
| In-memory ArduPilot adapter lifecycle regressions | **23/23 passed** |
| `Layer4AdapterTests` CTest | Passed |

No live SITL, MAVLink test peer, mission runner, mission operation, or physical endpoint was used. Full ArduPilot adapter / read-back tests were not run because they open local sockets and exchange MAVLink; PRD19 forbids MAVLink traffic. The 23 additional adapter regressions were selected after inspection and use the in-memory adapter path.

## Commands executed

```text
cmake --build /home/shreevidya-n/fyp/CFR-Validator-main/build --target ardupilot_adapter_tests -j2
/home/shreevidya-n/fyp/CFR-Validator-main/build/tests/unit/ardupilot_adapter_tests --gtest_filter='ArduPilotAdapterTests.SitlNetworkSafety*'
GTEST_FILTER='ArduPilotAdapterTests.SitlNetworkSafety*' ctest --test-dir /home/shreevidya-n/fyp/CFR-Validator-main/build -R '^ArduPilotAdapterTests$' --output-on-failure
ctest --test-dir /home/shreevidya-n/fyp/CFR-Validator-main/build -R '^Layer4AdapterTests$' --output-on-failure
```

The in-memory adapter regression command and test list are recorded in the JSON evidence. No unrestricted CTest run was performed.

## Limitations

- This validates parsing and policy against synthetic fixtures; it does not certify a live SITL namespace or kernel route state.
- No live route evidence was collected. The verifier examines the required per-process IPv4 and IPv6 route files and socket tables; it does not inspect separate policy-routing rules or certify external firewall configuration.
- Route/socket snapshots are not atomic. The mission runner's existing repeated isolation checks remain important; no runtime behavior was changed here.

## Repository preservation

Before PRD19 edits, Git status contained **834 entries**: 295 staged paths, 96 unstaged paths, and 539 untracked files. The verifier sources, tests, and the two empty PRD19 deliverable files were already present as untracked paths. Those pre-existing changes were preserved; no files were staged or committed. Final status and whitespace results are recorded in the JSON evidence after artifact creation.