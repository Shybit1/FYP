# PRD — Layer 3 → Layer 4 Contract Freeze

**Project:** Adaptive Flight Control / Ballistic Mushroom

**Component:** Layer 3 → Flight Controller Adapter Interface

**Document Type:** Contract / Interface Specification

**Status:** **READY_TO_FREEZE — CONTRACT v2.0**

**Upstream:** Layer 3 — Trajectory Generation

**Downstream:** Layer 4 — Flight Controller Adapter

**Primary Artifact:** `TrajectoryCommandSequence` (TCS)

**Controller Independence:** **Mandatory**

---

# 1. Purpose

This document freezes the architectural contract between **Layer 3** and **Layer 4**.

The contract establishes a strict separation:

```
Layer 3
    │
    │  "What flight behavior should be executed?"
    ▼
TrajectoryCommandSequence
    │
    │  GENERIC CONTRACT
    ▼
Flight Controller Adapter
    │
    │  "How does this controller execute it?"
    ▼
Controller-specific interface
    │
    ├── ArduPilot
    ├── PX4
    └── Other controllers
```

The central invariant is:

> **Layer 3 defines desired executable flight behavior. Layer 4 determines how that behavior is realized by a particular flight controller.**

Layer 3 MUST NOT know which controller will ultimately execute the trajectory.

---

# 2. Architectural Goals

The contract MUST guarantee:

1. Layer 3 produces a deterministic executable flight description.
2. Layer 4 receives that description without requiring natural-language interpretation.
3. Layer 4 can independently determine whether the requested behavior is executable.
4. Controller-specific translation remains entirely inside Layer 4.
5. Layers 1–3 remain independent of:

- ArduPilot
- PX4
- MAVLink
- Gazebo
- Webots
- X-Plane
- ROS
- serial/UDP transport
- simulator-specific APIs.
6. A mock adapter can consume the contract without knowing any controller technology.
7. Multiple real adapters can consume the same TCS without changing Layers 1–3.

---

# 3. Contract Boundary

The contract begins when Layer 3 produces:

```
TrajectoryCommandSequence
```

and ends when the Layer 4 adapter receives it.

Therefore:

```
L1
 ↓
L2
 ↓
L3
 ↓
TCS
══════════════════════════════
        CONTRACT
══════════════════════════════
 ↓
L4 Adapter
 ↓
FC-specific protocol
 ↓
Flight Controller
 ↓
Simulator / Hardware
```

Nothing below the contract boundary may leak into TCS semantics.

---

# 4. Normative Language

The following terms are mandatory:

TermMeaningMUSTMandatoryMUST NOTProhibitedSHOULDRecommendedSHOULD NOTDiscouragedMAYOptional

---

# 5. Contract Artifacts

The Layer 3 → Layer 4 architecture consists of three conceptual artifacts.

## 5.1 `TrajectoryCommandSequence`

Direction:

```
Layer 3 → Layer 4
```

Purpose:

> Describes the flight behavior that should be executed.

This is the **primary contract artifact**.

---

## 5.2 `FlightControllerCapabilities`

Direction:

```
Layer 4 → Layer 4 orchestration/system
```

Purpose:

> Describes what the selected adapter can execute.

This prevents Layer 3 from containing controller-specific capability logic.

---

## 5.3 `ExecutionStatus` / `ExecutionResult`

Direction:

```
Layer 4 → system
```

Purpose:

> Describes what happened after the TCS was submitted.

Controller-specific statuses MUST be translated before being exposed upstream.

---

# 6. Canonical TCS

The canonical conceptual structure is:

```
TrajectoryCommandSequence
{
    contract_version
    command_id
    sequence_id

    generated_at_ms
    valid_until_ms

    intent

    parameters

    velocity_frame

    trajectory[]

    constraints[]

    metadata
}
```

The exact programming-language representation and serialization mechanism are **not part of the contract**.

---

# 7. Contract Version

TCS MUST contain:

```
contract_version
```

The version identifies the **Layer 3 → Layer 4 contract**, not:

- flight-controller firmware,
- aircraft version,
- simulator version,
- MAVLink version.

Example:

```
contract_version = "2.0"
```

Layer 4 MUST reject an unsupported contract version.

It MUST NOT guess or infer semantics from an unknown version.

### Status

**FROZEN**

The initial frozen contract candidate is `"2.0"`. Version `"1.0"` is unsupported because it did not define spatial semantics completely.

---

# 8. Command Identity

TCS MUST contain:

```
command_id
```

`command_id` identifies the originating command.

It MUST remain unchanged across:

```
Layer 1
 ↓
Layer 2
 ↓
VMP
 ↓
Layer 3
 ↓
TCS
 ↓
Layer 4
```

Layer 4 MUST NOT replace it with a controller-specific identifier.

A controller-specific execution ID MAY exist internally, but it MUST NOT replace `command_id`.

### Status

**FROZEN**

The previous repository audit established preservation of this identity through the Layer 3 pipeline.

---

# 9. Sequence Identity

TCS MUST contain:

```
sequence_id
```

`sequence_id` identifies the generated trajectory sequence.

It is deliberately distinct from `command_id`.

Conceptually:

```
command_id = original user command

sequence_id = generated executable trajectory
```

This permits:

```
same command_id
        ↓
trajectory sequence A
```

and later:

```
same command_id
        ↓
trajectory sequence B
```

without changing the original command identity.

### Status

**FROZEN**

---

# 10. Temporal Validity

TCS MUST contain:

```
generated_at_ms
valid_until_ms
```

These define the validity window of the generated trajectory.

The adapter MUST reject:

```
current_time_ms >= valid_until_ms
```

The adapter MUST NOT silently extend `valid_until_ms`.

The adapter MAY impose a stricter local deadline.

It MUST NOT extend the Layer 3-defined validity period.

### Status

**FROZEN**

Existing Layer 3 behavior propagating VMP expiry into TCS validity is to be preserved.

---

# 11. Execution Intent

TCS MUST contain a controller-neutral intent.

The currently established intents are:

```
ALTITUDE_CHANGE
WAYPOINT_NAVIGATION
FORMATION_CHANGE
HOLD_LOITER
ABORT_RTL
```

These represent **behavior**, not controller commands.

For example:

```
WAYPOINT_NAVIGATION
```

does NOT mean:

```
MAV_CMD_NAV_WAYPOINT
```

The latter belongs inside a controller adapter.

### Status

**FROZEN**

Exact repository enum representation is the existing string intent set listed above.

---

# 12. Unsupported Intent

If the selected adapter cannot execute an intent:

```
TCS
 ↓
Capability check
 ↓
Unsupported
 ↓
Explicit rejection
```

The adapter MUST NOT:

- silently reinterpret it,
- substitute another intent,
- invent missing behavior,
- silently downgrade it.

Example:

```
FORMATION_CHANGE
```

cannot become:

```
WAYPOINT_NAVIGATION
```

without an explicit higher-level decision.

### Status

**FROZEN**

---

# 13. Parameters

TCS MAY contain:

```
parameters
```

Parameters describe generic intent or trajectory semantics.

Examples:

```
target_altitude
direction
target_name
hold_duration
reference_frame
```

Parameters MUST NOT encode controller implementation.

### Forbidden

```
mav_command_id
mav_frame
px4_mode
ardupilot_mode
gazebo_topic
xplane_command
```

### Status

**FROZEN**

---

# 14. Canonical Units

The contract MUST use explicit canonical units.

Quantity | Canonical unit
---|---
Latitude / longitude | degrees
Distance / altitude | metres
Velocity components | metres/second
Heading | degrees
Duration / trajectory time | seconds
Timestamp | Unix epoch milliseconds

The adapter performs any conversion required by the target controller.

Example:

```
TCS:
velocity = 10 m/s

        ↓

Adapter

        ↓

Controller-specific representation
```

No implicit unit assumptions are permitted.

### Status

**FROZEN**

---

# 15. Numeric Validity

Every numerical value crossing the contract MUST be finite.

Formally:

```
finite(value) == true
```

The contract MUST NOT contain:

- NaN
- +∞
- −∞
- undefined numerical values

Layer 4 MUST reject malformed numerical values before dispatch.

### Status

**FROZEN**

---

# 16. Global Position

The TCS horizontal position representation is:

```
Position
{
    latitude
    longitude
}
```

Latitude:

```
-90° ≤ latitude ≤ +90°
```

Longitude:

```
-180° ≤ longitude ≤ +180°
```

Altitude MUST NOT be embedded in `position`. The sole executable vertical value is the sibling `altitude` with its required `altitude_reference_frame`.

### Status

**FROZEN**

The existing Layer 3 coordinate validation is to be preserved.

---

# 17. Altitude

Each trajectory altitude MUST have an explicit reference. Runtime target geometry passed to Layer 3 MUST also include an explicit reference.

Current project semantics:

```
AGL
AMSL
```

Example:

```
altitude:
    value = 50
    reference = AGL
```

means:

> 50 metres above ground level.

It MUST NOT be interpreted as 50 metres AMSL.

Similarly:

```
altitude:
    value = 120
    reference = AMSL
```

means:

> 120 metres above mean sea level.

AGL means metres above local ground level. AMSL means metres above mean sea level. The TCS carries the selected reference without conversion.

An adapter MUST NOT convert between AGL and AMSL without the terrain/elevation datum required for a valid transformation. If conversion is impossible, it MUST reject the command.

### Status

**FROZEN SEMANTICALLY**

The typed point stores `altitude` in metres and `altitude_reference` as `AGL` or `AMSL`. `Position::altitude` remains unchanged in Layers 1–3 runtime types but is excluded from TCS horizontal position.

---

# 18. Velocity

The generic velocity representation is:

```
velocity
{
    east
    north
    down
}
```

Canonical unit:

```
m/s
```

Example:

```
east  = 5
north = 2
down  = 0
```

means:

- +5 m/s east
- +2 m/s north
- 0 m/s down

Velocity is Earth-relative ground velocity expressed in a fixed WGS84 local tangent NED frame whose origin is the first TCS point's latitude/longitude. The axes remain fixed for the whole sequence. `down` is positive downward. No adapter may reinterpret these values in another frame without an explicit transform.

### Status

**FROZEN**

The `velocity_frame` root field MUST contain `identifier = WGS84_LOCAL_NED_FIXED` and an origin with latitude/longitude in degrees. The origin MUST equal the first trajectory point's horizontal position. The contract MUST NOT introduce a second competing velocity convention.

---

# 19. Heading

Heading MUST contain:

```
value
```

with canonical unit:

```
degrees
```

Heading is absolute vehicle yaw, measured in degrees clockwise from true north. Valid values satisfy $0 \le heading < 360$. Out-of-range values MUST be rejected; they MUST NOT be normalized. Heading is required at every point for every current intent. Layer 3 preserves the validated initial aircraft yaw at each generated point because no current intent requests a yaw maneuver. This is a project-approved v2.0 convention, not a previously established repository behavior.

### Status

**FROZEN BY PROJECT DECISION**

---

# 20. Time

Every trajectory point MUST contain:

```
time_from_start
```

Canonical unit:

```
seconds
```

Requirement:

```
time_from_start >= 0
```

Trajectory points MUST be monotonically ordered.

Example:

```
0.0
1.0
2.5
5.0
```

is valid.

```
0.0
2.0
1.0
```

is invalid.

Layer 4 MUST reject invalid temporal ordering.

### Status

**FROZEN**

---

# 21. Trajectory Point

The conceptual trajectory point is:

```
TrajectoryPoint
{
    time_from_start

    position

    altitude
    altitude_reference

    velocity

    heading
}
```

The exact field arrangement may follow the existing repository representation.

The semantic contract is what is frozen.

---

# 22. Trajectory Validity

A valid trajectory MUST:

- contain the required number of points,
- contain finite values,
- contain valid coordinates,
- contain explicit altitude semantics,
- contain valid velocity values,
- contain valid heading values where required,
- have monotonic timestamps,
- comply with the TCS validity period.

An empty trajectory is invalid **unless a specific intent explicitly defines empty trajectories as meaningful**.

No current intent should be assumed to permit this without repository verification.

---

# 23. Constraints

TCS MUST preserve the constraints generated upstream.

Examples include:

```
MAX_SPEED
MIN_SPEED
MAX_ALTITUDE
MIN_ALTITUDE
NO_FLY_ZONE
```

The contract MUST preserve the existing constraint semantics rather than introducing a second incompatible constraint model.

### Responsibilities

Layer 2:

```
semantic / mission constraint validation
```

Layer 3:

```
trajectory-level validation
```

Layer 4:

```
adapter-level executability validation
```

Layer 4 MUST NOT silently weaken a constraint.

### Status

**SEMANTICALLY FROZEN**

Exact constraint structure remains **TO VERIFY** against the repository.

---

# 24. Metadata

Metadata MAY contain:

- generation provenance,
- configuration version,
- aircraft information,
- environment information,
- trace information,
- generation timestamps.

Metadata MUST NOT be used as a backdoor for controller-specific commands.

Controller-specific information belongs in:

```
Adapter configuration
```

or:

```
FlightControllerCapabilities
```

---

# 25. Capability Contract

The adapter MUST expose capabilities separately from TCS.

Conceptually:

```
FlightControllerCapabilities
{
    supported_intents

    supported_altitude_references

    supported_position_modes

    supported_velocity_modes

    operational_limits
}
```

The capability interface is generic.

Its values describe the selected adapter.

Example:

```
supported_intents:
    WAYPOINT_NAVIGATION
    HOLD_LOITER
    ABORT_RTL
```

Layer 3 MUST NOT contain:

```
if ArduPilot
if PX4
if XPlane
```

Capability evaluation belongs to Layer 4.

---

# 26. Capability Negotiation

The execution path is:

```
Requested TCS
      ↓
Adapter capabilities
      ↓
Can this adapter execute it?
      ↓
YES → validate/dispatch
NO  → explicit rejection
```

Layer 3 MUST NOT modify its behavior based on the identity of the controller.

---

# 27. Execution State

Layer 4 MUST expose generic execution state.

The minimum state vocabulary is:

```
RECEIVED
VALIDATED
DISPATCHED
ACKNOWLEDGED
EXECUTING
COMPLETED
REJECTED
FAILED
ABORTED
TIMEOUT
```

The exact state-transition model remains a **Layer 4 implementation concern**, provided the external semantics remain controller-neutral.

Controller-specific statuses MUST NOT leak upstream.

---

# 28. Execution Result

The conceptual result is:

```
ExecutionResult
{
    command_id
    sequence_id
    state
    timestamp
    reason
}
```

The result MUST preserve:

```
command_id
sequence_id
```

This enables end-to-end correlation.

A controller-specific execution identifier MAY additionally exist internally.

---

# 29. Error Contract

Errors MUST be represented using generic categories.

Minimum categories:

```
INVALID_CONTRACT
UNSUPPORTED_VERSION
INVALID_TRAJECTORY
EXPIRED_COMMAND
UNSUPPORTED_INTENT
UNSUPPORTED_CAPABILITY
INVALID_COORDINATE
INVALID_UNIT
INVALID_PARAMETER
COMMUNICATION_FAILURE
EXECUTION_TIMEOUT
CONTROLLER_REJECTION
CONTROLLER_FAILURE
TELEMETRY_FAILURE
```

The adapter MAY retain the original controller error as diagnostic metadata.

However:

> **Upstream components consume the generic error category, not the controller-specific code.**

---

# 30. Adapter Validation Pipeline

The adapter MUST validate before dispatch.

```
TCS received
     │
     ▼
Contract validation
     │
     ├── version
     ├── required fields
     ├── identity
     └── validity
     │
     ▼
Numerical validation
     │
     ├── finite values
     ├── ranges
     └── units
     │
     ▼
Trajectory validation
     │
     ├── coordinates
     ├── altitude
     ├── velocity
     ├── heading
     └── temporal ordering
     │
     ▼
Capability validation
     │
     ├── intent
     ├── reference frames
     └── operational limits
     │
     ▼
Execution readiness
     │
     ├── freshness
     ├── connection
     └── controller readiness
     │
     ▼
Dispatch
```

---

# 31. Semantic Immutability

The adapter MAY perform **representation conversion**.

It MUST NOT change mission semantics.

The following MUST remain unchanged:

```
intent
target
trajectory meaning
constraints
command_id
sequence_id
validity
```

Example:

```
50 m AGL
```

may require conversion for a controller.

It MUST NOT silently become:

```
50 m AMSL
```

If semantic-preserving conversion cannot be performed:

```
REJECT
```

---

# 32. Controller-Specific Boundary

All controller-specific work belongs here:

```
┌──────────────────────────────────┐
│ Flight Controller Adapter       │
│                                  │
│ contract validation              │
│ capability evaluation            │
│ coordinate conversion            │
│ unit conversion                  │
│ reference-frame conversion       │
│ protocol translation             │
│ acknowledgement handling         │
│ telemetry translation            │
└──────────────────────────────────┘
```

Nothing above this boundary may depend on:

```
MAVLink
ArduPilot
PX4
Gazebo
Webots
X-Plane
ROS
```

---

# 33. Explicitly Forbidden Architecture

The following is prohibited:

```
TrajectoryCommandSequence
{
    mavlink_command
    mav_frame
    ardupilot_mode
    px4_mode
    gazebo_topic
    xplane_command
}
```

Also prohibited:

```
Layer 3

if controller == ArduPilot
    ...
else if controller == PX4
    ...
```

And prohibited:

```
Layer 3 → MAVLink
Layer 3 → Gazebo
Layer 3 → PX4
Layer 3 → ArduPilot
```

All such dependencies belong downstream.

---

# 34. Simulator Independence

TCS MUST NOT contain simulator semantics.

The architecture is:

```
Layer 3
   ↓
TCS
   ↓
Flight Controller Adapter
   ↓
Flight Controller
   ↓
Simulator / Hardware
```

Therefore Layer 3 does not care whether execution occurs in:

- Gazebo,
- Webots,
- X-Plane,
- another simulator,
- real hardware.

---

# 35. Serialization Independence

The contract defines **semantics**, not serialization.

The implementation MAY use:

- C++ structures,
- JSON,
- another typed representation.

The serialization mechanism MUST preserve all contract semantics.

Transport is a separate concern.

Therefore:

```
Contract ≠ Serialization ≠ Transport
```

---

# 36. Repository Compatibility Rule

The existing Layer 3 implementation is the starting point.

The implementation MUST prefer:

> **Making existing semantics explicit**

over:

> **Redesigning Layer 3.**

Existing concepts to preserve include:

```
TrajectoryCommandSequence
command_id
sequence_id
generated_at_ms
valid_until_ms
intent
parameters
constraints
trajectory points
altitude reference
velocity
heading
temporal sequencing
```

The previously performed audit established these as existing Layer 3 concepts.

---

# 37. Resolved Repository Issue

The repository audit identified an inconsistency:

```
C++:
status = "VALIDATED"

JSON schema:
status = "VALID"
```

This inconsistency has been resolved by changing the VMP JSON schema enum to `VALIDATED`.

However, it is a **VMP schema consistency issue**, not a reason to modify the Layer 3 → Layer 4 contract.

The producer, Layer 3 VMP gate, and existing C++ tests use `VALIDATED`; that established runtime value is preserved. The Python schema fixture has been updated to match it.

---

# 38. Spatial Semantics and Compatibility

The v2.0 spatial conventions below were approved for this contract revision. They are new contract decisions, not claims about prior Layer 3 behavior.

### Heading

- Absolute vehicle yaw.
- Degrees clockwise from true north.
- Valid range is `[0, 360)`; out-of-range values are rejected, not normalized.
- Heading is required at every point. Current intents do not request a yaw maneuver, so Layer 3 carries the validated initial aircraft yaw to every generated point.

### Altitude and position

- TCS `position` contains latitude and longitude only, in degrees.
- Point `altitude` is the sole executable vertical value, in metres, with required `altitude_reference_frame` equal to `AGL` or `AMSL`.
- Resolved runtime target geometry carries an explicit altitude reference.
- Layer 3 and adapters do not convert between AGL and AMSL without the terrain/elevation information required for a valid conversion; otherwise the request is rejected.
- The existing Layers 1–3 runtime `Position::altitude` remains unchanged but is not serialized into the TCS position.

### Velocity frame

- `velocity` is Earth-relative ground velocity in east/north/down components, metres per second, with positive down.
- The basis is a fixed WGS84 local tangent NED frame anchored at the first trajectory point's latitude/longitude.
- Root `velocity_frame` identifies `WGS84_LOCAL_NED_FIXED` and contains that origin. The origin MUST match the first point.
- Changing frames requires an explicit valid transform; no implicit reinterpretation is allowed.

### Version compatibility

The horizontal-only position and frame metadata are breaking shape/semantic changes. TCS v2.0 is required. The adapter MUST reject v1.0 rather than infer whether its embedded position altitude or velocity frame meant something compatible.

---

# 39. Contract Tests

The implementation MUST contain generic contract tests.

## Identity

Test:

```
command_id preserved
sequence_id preserved
```

---

## Validity

Test:

```
valid TCS accepted
expired TCS rejected
current_time == valid_until rejected
```

---

## Version

Test:

```
supported version accepted
unsupported version rejected
```

---

## Numeric validity

Test:

```
NaN rejected
+∞ rejected
−∞ rejected
```

---

## Coordinates

Test:

```
valid latitude accepted
invalid latitude rejected

valid longitude accepted
invalid longitude rejected
```

---

## Altitude

Test:

```
AGL preserved
AMSL preserved
missing reference rejected
```

---

## Velocity

Test:

```
east preserved
north preserved
down preserved
invalid numerical values rejected
```

---

## Heading

After V1 is frozen:

```
valid heading accepted
invalid heading rejected
boundary behavior verified
normalization behavior verified
```

---

## Timing

Test:

```
valid ordering accepted
non-monotonic ordering rejected
negative time rejected
```

---

## Intent

Test:

```
supported intent accepted
unsupported capability rejected
```

---

## Constraints

Test:

```
constraints preserved
constraint values preserved
constraint identity preserved
```

---

# 40. Adapter Independence Tests

The contract tests MUST NOT require:

```
ArduPilot
PX4
MAVLink
Gazebo
Webots
X-Plane
ROS
```

A completely generic mock adapter MUST be capable of executing the tests.

This is a **hard architectural acceptance criterion**.

---

# 41. Mock Adapter Requirement

Before implementing a real flight-controller adapter, implement or conceptually validate:

```
MockFlightControllerAdapter
```

It MUST be able to:

```
receive TCS
    ↓
validate
    ↓
check capabilities
    ↓
simulate dispatch
    ↓
simulate execution
    ↓
return ExecutionResult
```

The mock adapter must not know anything about:

```
MAVLink
ArduPilot
PX4
Gazebo
```

If this cannot be implemented cleanly, the contract is insufficiently abstract.

---

# 42. Acceptance Criteria

The contract can be declared **FROZEN** when all of the following are true:

### Identity

- `command_id` semantics frozen.
- `sequence_id` semantics frozen.
- End-to-end correlation defined.

### Validity

- `generated_at` defined.
- `valid_until` defined.
- Expiry behavior defined.

### Intent

- Supported intents documented.
- Intent semantics frozen.
- Unsupported-intent behavior defined.

### Spatial semantics

- Latitude semantics frozen.
- Longitude semantics frozen.
- Altitude semantics frozen.
- AGL/AMSL semantics frozen.
- Position/reference-frame semantics frozen.

### Motion semantics

- Velocity frame frozen.
- Velocity units frozen.
- Heading convention frozen.
- Heading units/range frozen.

### Temporal semantics

- `time_from_start` frozen.
- Ordering rules frozen.
- Time units frozen.

### Constraints

- Constraint semantics frozen.
- Constraint preservation frozen.

### Interface

- Contract version defined.
- Required/optional fields defined.
- Serialization independence preserved.

### Layer boundary

- No controller-specific fields.
- No simulator-specific fields.
- No controller-specific branching in Layer 3.
- Capability ownership assigned to Layer 4.

### Execution

- Generic state vocabulary defined.
- Execution result defined.
- Error categories defined.

### Verification

- Generic contract tests specified.
- Mock adapter possible.
- VMP `VALID`/`VALIDATED` inconsistency resolved.

---

# 43. Definition of Done

The Layer 3 → Layer 4 contract is **DONE** when:

```
Layer 3
   │
   ▼
TrajectoryCommandSequence
   │
   ▼
Generic Mock Adapter
   │
   ├── validates
   ├── checks capability
   ├── executes
   └── returns result
```

works without importing or depending upon:

```
ArduPilot
PX4
MAVLink
Gazebo
Webots
X-Plane
```

At that point, a real adapter can be substituted:

```
TrajectoryCommandSequence
        │
        ├──────────────► Mock Adapter
        │
        ├──────────────► ArduPilot Adapter
        │
        └──────────────► PX4 Adapter
```

without modifying Layers 1–3.

---

# 44. Final Frozen Architecture

```
                         LAYER 3
                            │
                            │
                            ▼
              ┌─────────────────────────┐
              │ TrajectoryCommandSequence│
              │                         │
              │ contract_version        │
              │ command_id              │
              │ sequence_id             │
              │ validity                │
              │ intent                  │
              │ parameters              │
              │ velocity_frame          │
              │ trajectory              │
              │ constraints             │
              │ metadata                │
              └────────────┬────────────┘
                           │
                           │
                           │ GENERIC CONTRACT
                           │
                           ▼
              ┌─────────────────────────┐
              │ Flight Controller       │
              │ Adapter                 │
              │                         │
              │ validate                │
              │ capability check        │
              │ convert                 │
              │ translate               │
              │ dispatch                │
              │ monitor                 │
              │ translate telemetry     │
              └────────────┬────────────┘
                           │
                 controller-specific
                           │
              ┌────────────┼────────────┐
              ▼            ▼            ▼
          ArduPilot       PX4        Other FC
              │            │            │
              └────────────┼────────────┘
                           ▼
                    Simulator / Hardware
```

# 45. The Architectural Invariant

The entire contract can ultimately be reduced to this:

```
             LAYER 3

      "What should happen?"

              │
              ▼

   TrajectoryCommandSequence

              │
              │
       GENERIC CONTRACT
              │
              ▼

             LAYER 4

      "How do I make it happen?"

              │
              ▼

     Controller-specific
          execution
```

**Layer 3 owns flight behavior.**

**Layer 4 owns execution realization.**

**Neither layer is allowed to steal the other's responsibility.**

That is the boundary we should now build against.

## Freeze Decision

**READY_TO_FREEZE** for the generic Layer 3 → Layer 4 contract v2.0. This decision applies only to the generic TCS boundary and mock adapter; it does not authorize or imply a production flight-controller adapter.
