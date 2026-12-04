# PRD23 — IPv6 Namespace Route Evidence Investigation

**Investigation date:** 2026-11-03
**Recommendation:** **B — Propose a narrowly scoped verifier amendment**
**Verifier/source changes:** None

## 1. PRD22 rejection context

PRD22 stopped during its isolation preflight because the PRD19 verifier allows only `::1/128` IPv6 routes on `lo`, while the fresh unprivileged network namespace exposed two additional `::/0` records in `/proc/net/ipv6_route`. PRD22 did not start SITL, invoke the live verifier against a SITL process, connect to MAVLink, or send a mission packet. The original findings remain in [the PRD22 report](./LAYER_4_PRD22_MISSION_UPLOAD_VERIFICATION_REPORT.md) and [PRD22 evidence](./LAYER_4_PRD22_MISSION_UPLOAD_VERIFICATION_EVIDENCE.json).

## 2. Bounded namespace diagnostics

Diagnostics were repeated in a fresh unprivileged user/network namespace. The latest namespace identities were `net:[4026533983]` and `user:[4026533982]`. A prior investigation namespace was `net:[4026533814]` / `user:[4026533813]`; PRD22 recorded the same two `::/0` rows there. The latest snapshot reproduced those rows exactly.

Only `lo` (ifindex 1) existed. Before loopback initialization it was DOWN, no IPv4 or IPv6 addresses/routes were displayed by `ip`, and `/proc/net/route` had no entries. After bringing `lo` UP, its only addresses were `127.0.0.1/8` and `::1/128`; the route views showed only the corresponding local loopback routes. IPv4 forwarding and IPv6 forwarding (`all`, `default`, and `lo`) were all `0`. The TCP/UDP socket inventory was empty.

The route lookup `ip -6 route get 2001:db8::1` returned `RTNETLINK answers: Network is unreachable`. This was a route lookup only: no connection or packet was sent. No route, firewall, or network configuration was changed.

### Raw `/proc/net/ipv6_route` evidence

Before loopback initialization, the two identical rows were:

```text
00000000000000000000000000000000 00 00000000000000000000000000000000 00 00000000000000000000000000000000 ffffffff 00000001 00000000 00200200       lo
00000000000000000000000000000000 00 00000000000000000000000000000000 00 00000000000000000000000000000000 ffffffff 00000001 00000000 00200200       lo
```

After loopback initialization, the same two rows remained, and the kernel also exposed:

```text
00000000000000000000000000000001 80 00000000000000000000000000000000 00 00000000000000000000000000000000 00000000 00000002 00000000 80200001       lo
```

The before/after observations establish that the `::/0` rows pre-existed loopback initialization and were not created by bringing `lo` up. `ip -6 route show table all` did not show them; after initialization it showed only `local ::1 dev lo table local`. The `/proc` record does not encode a routing-table identifier or the provenance of each duplicate. Thus the exact internal table/source of the duplicate records is **unresolved**; no unsupported claim about which kernel subsystem registered them is made.

### Decoded entries

| Row | Destination / prefix | Source / prefix | Next hop | Metric | Ref / use | Flags | Interface |
|---|---|---|---|---:|---|---|---|
| 1 | `::/0` | `::/0` | `::` | `0xffffffff` | `1 / 0` | `0x00200200` | `lo` (ifindex 1) |
| 2 | `::/0` | `::/0` | `::` | `0xffffffff` | `1 / 0` | `0x00200200` | `lo` (ifindex 1) |
| 3 | `::1/128` | `::/0` | `::` | `0` | `2 / 0` | `0x80200001` | `lo` (ifindex 1) |

The local Linux UAPI headers define `RTF_NONEXTHOP` as `0x00200000`, `RTF_REJECT` as `0x00000200`, `RTF_LOCAL` as `0x80000000`, and `RTF_UP` as `0x0001`. Therefore each `::/0` row has exactly `RTF_REJECT | RTF_NONEXTHOP`: it is a reject route with no next hop, not a usable external default route. The `::1/128` row has `RTF_LOCAL | RTF_NONEXTHOP | RTF_UP`.

The fact that procfs includes two reject/no-next-hop records while the `ip` route listing omits them is observed. Their exact duplicate provenance/table origin cannot be determined from the exposed proc rows or this bounded investigation. Their routing behavior is established by the flags and the failed route lookup.

## 3. PRD19 verifier implementation

The IPv6 parser in [sitl_network_safety.cpp](../../CFR-Validator-main/src/ardupilot/sitl_network_safety.cpp) reads the process namespace's `/proc/<pid>/net/ipv6_route`, requires all expected fields with no trailing field, validates address/prefix/metric/ref/use/flags syntax, requires a zero source and zero next hop, and accepts only its reviewed `::1/128` destination encoding, prefix `80`, source prefix `00`, and interface `lo`.

It rejects the PRD22 entries because destination `::` and prefix `00` do not satisfy the `::1/128` allowlist. It does not interpret route flags, metric, reference count, or use count for policy decisions; those values are syntax-checked only. It also does not distinguish an ordinary default route from a reject/no-next-hop default route. Thus the rejection is fail-closed and safe, but it over-rejects this specifically observed, non-forwarding kernel route state.

An unreadable route file fails with an explicit error. Malformed or incomplete rows fail closed. Empty IPv6 route files are accepted. There is no IPv6 route-file header requirement.

## 4. Threat-model assessment

### Case A — Harmless namespace-local route state

For the observed namespace, evidence supports this classification:

- The only interface was loopback; there was no non-loopback interface.
- Both `/proc` default rows had zero gateway, `RTF_REJECT | RTF_NONEXTHOP`, and interface `lo`.
- The route lookup to `2001:db8::1` returned unreachable.
- IPv4 and IPv6 forwarding were disabled.
- No TCP/UDP sockets were present.
- No external route appeared in the `ip` route views.

This is evidence that the two captured rows do not provide usable external IPv6 routing in the inspected namespace. It does not establish a general property of other kernels or namespaces.

### Case B — Potential external connectivity

Admission should remain rejected for any non-loopback interface, nonzero gateway, usable/unreviewed route, forwarding path, wildcard/non-loopback socket, unexpected relay/proxy, route lookup that succeeds externally, or evidence that is missing or ambiguous. A route whose flags or other fields differ from the observed exact signature must not inherit the proposed exception.

Separate policy-routing rules and firewall configuration were not exhaustively audited. This is a bounded namespace diagnosis, not a general certification of every possible host networking mechanism.

## 5. Regression-test review

The reviewed tests are in [test_ardupilot_adapter.cpp](../../CFR-Validator-main/tests/unit/test_ardupilot_adapter.cpp). The PRD19 evidence records that the focused `SitlNetworkSafety*` tests passed 12/12 at the time of that work. PRD23 did not rerun tests because it changes no code.

| Condition | Existing coverage |
|---|---|
| IPv4 default route | Explicit rejection test |
| IPv6 default route | Explicit rejection test |
| IPv4 / IPv6 loopback routes | Accepted fixtures |
| External IPv4 / IPv6 routes | Explicit rejection tests |
| Link-local IPv6 route | No dedicated fixture found |
| Zero/unspecified gateway | Present in allowed loopback fixtures; not a dedicated gateway test |
| Nonzero or malformed IPv6 gateway | Parser rejects nonzero gateway; no focused gateway-specific regression fixture found |
| Unknown IPv6 interface | Interface equality rejects it; no dedicated otherwise-loopback-route/unknown-interface fixture found |
| Malformed route row | Covered |
| Missing route file | Covered |
| Permission-denied route file | No dedicated fixture found; source open failure returns a fail-closed error |
| Namespace identity mismatch | Explicit rejection test |
| Flags/metric/ref/use semantics | Not policy-tested; parser validates only hexadecimal syntax |

The tests also cover wildcard TCP/UDP sockets, missing socket evidence, external interfaces, non-loopback socket bindings, wrong process identity, and incomplete proc evidence.

## 6. Recommendation

**Recommendation B — Propose a narrowly scoped verifier amendment; do not implement it in PRD23.**

The runtime evidence and UAPI flag definitions establish that these exact rows are reject/no-next-hop state, not usable external routes. A future amendment may permit only the captured signature: destination `::`, destination prefix `00`, source `::` and prefix `00`, next hop `::`, metric `ffffffff`, ref count `00000001`, use count `00000000`, flags exactly `00200200`, and interface exactly `lo`. It should accept only the observed duplicate cardinality (two identical rows) alongside the existing reviewed loopback route; continue rejecting any additional or differing route; retain fail-closed behavior on unreadable/malformed evidence; and add focused positive and negative tests for every field and multiplicity. It must not add a blanket exception for `::/0`.

Because duplicate provenance is not exposed by `/proc/net/ipv6_route`, the proposed amendment should be separately reviewed against the supported kernel/runtime before use. If that exact signature and cardinality cannot be guaranteed for the intended environment, retain the current rejection.

## 7. Safety, source integrity, and Git state

- No SITL, MAVProxy, mission runner, MAVLink connection, or physical endpoint was used.
- No route or firewall configuration was changed.
- The PRD4/PRD19 verifier, its header, and the inspected test source were not edited. Their SHA-256 values after investigation match the previously recorded values: `sitl_network_safety.cpp` `7d81e64093c6c176aefcafa0cab32c690bfd9f58f924ed987347364a0041419f`; header `0154d96f2164c5d0e7f7b9f6fa6e549ffa86fdce32d5e364b337fd57d7e995ef`; tests `be32f3a5543a19d70c5a5c0f7b8dfa8370bebf9469d1ad0646628e8a10e7c9da`.
- Before creating these deliverables, Git had 295 staged paths, 96 unstaged tracked paths, and 548 untracked files. Those pre-existing changes were preserved. The only paths created for PRD23 are this report and its evidence JSON.
- No files were staged or committed. No reset, clean, or broad cleanup command was used.
- `git diff --check` passed for the existing tracked diff before artifact creation; the final check is recorded in the JSON evidence.

## 8. Limitations

The exact origin/table of the duplicate procfs records remains unknown. Diagnostics establish behavior only for the inspected fresh unprivileged namespace on kernel `7.0.0-38-generic` and iproute2 `6.19.0`. No live SITL process or PRD19 runtime-gate invocation occurred. This report proposes no implemented policy change and does not authorize PRD22 retry or PRD24.
