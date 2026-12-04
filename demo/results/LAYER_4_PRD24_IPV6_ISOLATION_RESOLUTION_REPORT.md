# PRD24 — IPv6 Isolation Verification Resolution

**Final outcome:** **PASS — Eligible for separate PRD22 retry authorization.**
**Scope:** Runtime isolation verifier and focused validation only; no SITL or MAVLink activity.

## 1. Original blocker

PRD22 stopped before SITL startup because the PRD19 verifier rejected two IPv6 `/proc/net/ipv6_route` rows for `::/0`. PRD19 allowed only the loopback destination `::1/128`. PRD23 found that the rows had zero next hops, metric `ffffffff`, and flags `00200200`, but left their origin unresolved.

## 2. Route provenance investigation

Three fresh unprivileged user/network namespaces were created for this investigation. Each exposed only `lo`; each produced the same two `::/0` rows and one `::1/128` row after `lo` initialization. In an earlier namespace, the two `::/0` rows were already present before bringing `lo` up. These observations show that the pair is stable across fresh namespaces and is created without adding a route or interface.

In all three fresh namespaces:

- IPv6 rules were only `local` and `main`; the visible IPv6 route listing contained only `local ::1 dev lo`.
- IPv4 rules were `local`, `main`, and `default`; IPv4 routes were loopback-only.
- `ip -6 route get ::1` resolved locally over `lo`.
- `ip -6 route get 2001:db8::1` returned `Network is unreachable`.
- TCP/TCP6/UDP/UDP6 tables contained only their headers.
- No non-loopback interface or external route was observed.

The local kernel UAPI headers define `RTF_REJECT=0x00000200` and `RTF_NONEXTHOP=0x00200000`; the observed flags are exactly their OR, `0x00200200`. `RTF_REJECT` means the route rejects traffic and `RTF_NONEXTHOP` means no next hop exists. The local kernel symbol table contains `ip6_route_init_special_entries` and the special templates `ip6_null_entry_template`, `ip6_prohibit_entry_template`, and `ip6_blk_hole_entry_template`. Together with reproducibility before route configuration, this supports that the rows are automatically initialized kernel FIB reject/sentinel entries, not external gateways or usable default routes.

`/proc/net/ipv6_route` does not expose a route-table ID or `fib6_type`, and the corresponding kernel source package is not installed. Therefore the exact mapping of each identical row to an individual internal template/table cannot be established from available local evidence. This residual does not make the safety semantics ambiguous: both rows carry the same explicit reject/no-next-hop flags and exact no-gateway signature; the namespace has only loopback and no observed forwarding path. The amendment recognizes the observed exact signature and pair cardinality only; it does not rely on an inferred one-to-one mapping to template names.

### Raw row and decoded properties

```text
00000000000000000000000000000000 00 00000000000000000000000000000000 00 00000000000000000000000000000000 ffffffff 00000001 00000000 00200200       lo
```

Both occurrences decode identically:

| Field | Value |
|---|---|
| Destination/prefix | `::/0` (`00`) |
| Source/prefix | `::/0` (`00`) |
| Next hop | `::` |
| Metric | `ffffffff` |
| Reference count / use count | `00000001` / `00000000` |
| Flags | `00200200` = `RTF_REJECT | RTF_NONEXTHOP` |
| Interface | `lo` (ifindex 1) |

The third row is the reviewed `::1/128` loopback route (`metric=0`, `ref=2`, `use=0`, `flags=80200001`, `lo`).

## 3. Exact acceptance rule — documented before implementation

Only the following exception is proposed:

1. Continue to require every route row to parse completely and validate all address/prefix/hex fields.
2. Continue to accept only the existing reviewed `::1/128` loopback route or the exact special pair below.
3. Accept a `::/0` row only when every field matches: destination `::`, destination prefix `00`, source `::`, source prefix `00`, next hop `::`, metric `ffffffff`, reference count `00000001`, use count `00000000`, flags exactly `00200200`, and interface exactly `lo`.
4. Require exactly two such rows if any occur. Reject one, three, or any other count; reject every non-matching default route and every unexpected route.
5. Preserve the existing exactly-loopback interface, namespace identity, route-file readability, and non-wildcard loopback-only socket checks. Zero next hop plus the reject flag precludes a usable gateway on these accepted rows.
6. Preserve fail-closed behavior for missing, unreadable, malformed, incomplete, or extra route evidence.

There is no general `::/0` allowance. The exception is justified by repeatable kernel-generated route evidence and exact reject semantics, not by the unsuccessful route lookup alone.

## 4. Implementation and regression tests

The verifier now accepts the exact two-row IPv6 reject/no-next-hop signature and continues to accept the reviewed `::1/128` route. One matching default row, three matching rows, any altered field, any other default route, and any extra/unreviewed route reject. The check covers destination/source addresses and prefixes, next hop, metric, reference/use counts, flags, interface, and duplicate count. An IPv6 route-file read error is also rejected after parsing, not just an open failure.

The first live-proc verifier probe exposed an independent format issue in `/proc/net/route`: the kernel header contains variable spaces/tabs (for example `Gateway ` and `Mask` followed by an extra tab), while PRD19 required one exact tab string. The verifier now tokenizes that header and still requires the exact eleven expected column labels in order. IPv4 route-row allowlist behavior is unchanged; malformed headers still fail closed.

Focused tests added:

- Exact duplicate kernel reject pair accepted; a single row and unexpected duplicate count rejected.
- Near-miss default routes rejected for a nonzero gateway, unexpected flags, unexpected interface, or usable-route flags.
- Unreadable IPv6 route-table evidence rejected.
- Kernel-style whitespace variation in the IPv4 proc header accepted without changing route policy.
- Opt-in live-proc test runs the complete verifier against the current fresh namespace. For this test only, the test process temporarily sets its `comm` to `arducopter` to exercise the verifier's process-name requirement; no ArduCopter/SITL binary is launched.

Existing focused tests continue to cover IPv4/IPv6 default and external routes, malformed and missing route evidence, external interfaces, wildcard and non-loopback sockets, and namespace identity mismatch.

## 5. Validation results

All commands used a separate build tree at `/tmp/fyp-prd24-build`; the existing workspace build tree and `demo/backend/mission_runner` binary were not overwritten.

| Validation | Result |
|---|---|
| Configure and build `ardupilot_adapter_tests` | Passed |
| PRD19 isolation tests (`GTEST_FILTER='ArduPilotAdapterTests.SitlNetworkSafety*' ctest ... -R '^ArduPilotAdapterTests$'`) | Passed; 17 cases, 16 passed and the opt-in live-proc case skipped outside its namespace invocation |
| Exact/adversarial fixture tests | Passed, including duplicate count, gateway, flags, interface, unreadable route file, existing IPv4 external, socket, and namespace checks |
| Live verifier against real `/proc` in a fresh unprivileged user/network namespace | Passed |
| `Layer4AdapterTests` CTest | Passed |
| Mission-runner upload preflight rejection Python test | Passed; adapter connect not reached |
| Mission-runner read-only verification preflight rejection Python test | Passed; no mission request or connection |
| `git diff --check` and new-file whitespace scan | Passed |

The first real-proc probe failed closed on the strict IPv4 route-header formatting before reaching IPv6 validation. After the whitespace-token parser correction, the same real-namespace verifier test passed. The two Python preflight tests ran the newly built `/tmp` runner with no SITL PID configured and asserted that isolation rejected before transport connection. The build emitted generated MAVLink packed-member warnings and one existing signedness warning at `test_ardupilot_adapter.cpp:575`; it completed without errors. No generic trajectory dispatch or adapter capability code was changed. Relevant tests are limited to the touched isolation path and Layer 4; unrelated full test suites were not run. No project Python test suite exercises this verifier beyond the two targeted mission-runner preflight cases.

## 6. Fresh namespace validation

Three fresh namespaces reproduced the exact same pair. In each, only `lo` existed; IPv6 rules were `local` and `main`; the only displayed IPv6 route was `local ::1 dev lo`; the IPv4 routes were loopback-local; the `::1` lookup resolved over `lo`; the `2001:db8::1` lookup returned `Network is unreachable`; and TCP/TCP6/UDP/UDP6 tables were empty. One namespace identity value was reused after its earlier namespace exited, so equal displayed inode IDs across separate runs are not treated as one namespace.

The revised verifier was then executed from within a fourth fresh unprivileged namespace after bringing up only `lo`. It accepted the actual `/proc/<pid>/net` evidence: exactly the two reject rows plus the `::1/128` row, loopback-only interfaces/sockets, and shared runner/target namespace identity. The test process name was set to `arducopter` solely to exercise the existing identity gate in a non-SITL test process; the approved SITL binary was never run.

## 7. Files modified

PRD24 content changes:

- `CFR-Validator-main/src/ardupilot/sitl_network_safety.cpp` — exact IPv6 reject-pair rule, route-read error handling, and whitespace-tolerant exact IPv4 header token validation.
- `CFR-Validator-main/tests/unit/test_ardupilot_adapter.cpp` — focused exact/adversarial tests and opt-in real-proc verifier test.
- `demo/results/LAYER_4_PRD24_IPV6_ISOLATION_RESOLUTION_REPORT.md` — this report.
- `demo/results/LAYER_4_PRD24_IPV6_ISOLATION_RESOLUTION_EVIDENCE.json` — machine-readable evidence.

The verifier and test source paths already existed as untracked PRD19 work before PRD24; their PRD24 edits are scoped to this resolution. The PRD19 header, mission runner source, TCS/Layer 3 code, approved binaries, and existing workspace build outputs were not changed.

## 8. Safety boundary and final recommendation

No ArduPilot SITL binary, MAVProxy, MAVLink endpoint, physical flight controller, or external network endpoint was contacted. The mission runner was invoked only by the two preflight regression tests; both rejected before adapter connection. No mission or flight operation occurred. PRD24 does not itself authorize a PRD22 retry; the PASS means only that separate retry authorization may be considered.

**Final recommendation:** **PASS — Eligible for separate PRD22 retry authorization.** This is an eligibility result only. Stop here and wait for separate authorization before any SITL or MAVLink mission verification.
