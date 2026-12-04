# PRD27.3 — Transaction Provenance Investigation

**Verdict: `TRANSACTION_PROVENANCE_UNRESOLVED`.**

## Scope and preservation

This was an offline source inspection and loopback fake-peer test only. No
SITL, physical vehicle, external endpoint, live MAVLink traffic, mission
upload/read-back, mission clear/activation, arming, mode change, flight, or
actuator operation was performed. Historical PRD27.3 RUN2 evidence was not
modified. No files were staged or committed.

The starting short-status snapshot had 1,131 entries and SHA-256
`781eca266d0f3c8fcec317a0dc763899848f4ca0be707d1c1219581b266979ca`.
The adapter implementation and test source were already untracked. This task
added one fake-peer test to the test source and created this report and its
structured evidence file.

The final short-status snapshot has 1,133 entries. Removing the two new
evidence paths reproduces the initial 1,131 entries and SHA-256 exactly.
Staged and unstaged tracked-path counts remain unchanged at 295 and 107.
Unstaged `git diff --check` passes. The staged check reports 212 whitespace
diagnostics in existing staged files; those files were not touched. The test
source and new evidence files have no trailing whitespace.

## Production transport lifecycle

- `connect()` first calls `disconnect()`, creates a new IPv4 UDP socket, binds
  the configured loopback address and MAVLink port, resets telemetry, then
  starts `receive_loop()` on the new descriptor.
- `disconnect()` serializes against mission operations, disables protocol
  collection, joins the receiver thread, closes the socket, resets telemetry,
  and clears the in-memory protocol queue.
- The MAVLink parser's message/status objects are local to `receive_loop()`.
  Reconnection therefore starts with a fresh parser and an empty transport
  queue. This discards frames already queued on the closed socket and partial
  parser state from the old receive loop.
- Upload and read-only verification operations are serialized by
  `upload_mutex_`. Each operation clears the protocol queue and enables message
  collection only for its active scope. The receive loop queues messages only
  when their MAVLink system/component and UDP peer match the pinned vehicle.
- Each protocol response is timestamped when parsed. A wait discards messages
  received no later than its request-start timestamp, filters by message ID
  and expected source identity, and applies mission-type and sequence checks
  afterward. Waits are bounded by the configured timeout.
- Upload does not automatically retry timed-out protocol waits. The upload ID
  is consumed before protocol exchange, preventing reuse of that ID. A caller
  can still begin a new operation with another ID; read-only verification can
  be invoked again after timeout.

The lifecycle does **not** attach a socket-generation or request-generation
identifier to a received MAVLink message. A fresh socket resets local queue
and parser state, but it does not identify when or in response to which request
the peer created a packet. UDP provides no transaction-bound receive channel:
a delayed datagram can arrive at a rebound local port, and a peer can emit a
cached response to the endpoint observed on a later request. A different local
port could reduce delivery of datagrams already addressed to the old port, but
does not prove that the peer will not send an old response to the new endpoint.

The existing PRD26.1 report also confirms that mission messages have no
transaction identifier. Source IDs, UDP endpoint, mission type, sequence,
packet values, `MISSION_COUNT`, and `MISSION_ACK` are useful validation
attributes, not proof of response ownership.

## Adversarial fake-peer results

The new test
`DelayedIdenticalResponseAcrossSocketRecreationRemainsUnknown` extends the
existing timeout/retry scenario:

1. Transaction A requests read-back sequence 0. The peer caches the exact
   expected item but withholds it; A times out as `UNKNOWN`.
2. Fake stored home data is changed so the cached response no longer reflects
   current storage.
3. The adapter disconnects and reconnects, creating a new UDP socket and
   receiver/parser generation, then receives fresh fake telemetry.
4. Transaction B requests sequence 0. The peer sends A's cached item during
   B instead of the current stored item.
5. The delayed response has the same source system/component, peer endpoint,
   mission type, sequence, and item values expected by B. It matches B's
   expected sequence-0 content, even though the peer's current stored item
   differs.
6. The operation remains `UNKNOWN`, with the provenance-indeterminate reason.
   The test explicitly checks the pinned identity, endpoint, exact item
   sequence/type/coordinates, and that B's semantic comparison does not
   produce a verified outcome.

Related existing fake-peer tests remain in place:

- Delayed identical response during a retry on the existing socket:
  `DelayedIdenticalResponseAfterTimeoutCannotVerifyCurrentMission`.
- Stale queued item before a new request:
  `ReadOnlyMissionVerificationDiscardsQueuedPreRequestItems`.
- Wrong type, out-of-order item, and duplicate previous item:
  `ReadOnlyMissionVerificationRejectsWrongTypeOrOutOfOrderItems`.
- Wrong source identity:
  `ReadOnlyMissionVerificationDropsWrongSourceIdentity`.
- Duplicate and out-of-range upload requests:
  `MissionUploadRejectsDuplicateAndOutOfRangeRequests`.
- Wrong mission count type:
  `ReadOnlyMissionVerificationRejectsUnexpectedCountType`.

The timeout/retry cases demonstrate response ambiguity under both same-socket
and recreated-socket boundaries. Queue clearing, parser reset, and socket
recreation do not make a matching delayed response attributable to the
currently active request.

## Test evidence

Build directory: `/tmp/prd273-transaction-provenance-20261107`.

- CMake configuration: passed.
- Focused delayed-response, socket-recreation, stale-queue, wrong-type,
  out-of-order, and duplicate-response selection: 4/4 tests passed.
- `CanonicalCfrIntegrationTests`, `Layer4AdapterTests`, and
  `ArduPilotAdapterTests`: 3/3 CTest suites passed.
- No production transport code was changed. The only code change was the
  socket-recreation fake-peer test in
  `CFR-Validator-main/tests/unit/test_ardupilot_adapter.cpp`.

The first run of the new test used internal MAVLink `x`/`y` field names against
the adapter's JSON evidence shape (`latitude_deg`/`longitude_deg`) and aborted.
The test was corrected to assert the serialized evidence fields; the focused
tests and all three regression suites then passed.

## Conclusion

`PROVENANCE_RESOLVED` is not supportable. The fake peer demonstrates an old,
identical response being accepted as the current request's matching data after
the socket and parser are recreated. Since the protocol has no transaction
identifier or formally bounded response lifetime, the implementation must
continue to report `UNKNOWN` whenever its mission response ownership cannot be
established. Matching payloads, ACKs, counts, sequence numbers, source identity,
queue draining, and a fresh socket are not sufficient provenance evidence.
