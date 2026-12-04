# CFR-Validator: Layer 2 Validation and Layer 3 Trajectory Generation

**Status:** Production Implementation  
**Layers:** 2 and 3  
**Upstream:** Layer 1 — Semantic Command Interpretation  
**Downstream:** Layer 3 — Guidance & Trajectory Generation

## Purpose

Layer 2 is a deterministic validation gate that receives the structured **Command Flight Representation (CFR)** produced by Layer 1 and determines whether the proposed mission/maneuver is:

- Sufficiently specified
- Feasible under the available aircraft/environment model
- Compliant with all applicable constraints

If validation succeeds, Layer 2 produces a **Validated Mission Plan (VMP)** for Layer 3.
If validation fails, Layer 2 produces a structured rejection with audit trail.

Layer 3 consumes only a non-expired, validated VMP and produces a typed
Trajectory Command Sequence (TCS) for the Layer 4 adapter boundary. It does
not parse natural language, revalidate a CFR, extend VMP validity, or implement
low-level flight control.

Layer 3 build artifacts include:

- `include/cfr_validator/trajectory_generator.hpp`: versioned TCS, generation result, generic execution states/capabilities, mock adapter, and runtime target context.
- `src/trajectory_generator.cpp`: VMP gate, intent generators, TCS validation, target resolution, and inherited constraint enforcement.
- `schemas/tcs.schema.json`: strict draft 2020-12 TCS schema with intent-specific parameters and unknown-field rejection.

Layer 3 is built separately as `cfr_layer3`, downstream of `cfr_validator_impl`. CMake checks this dependency direction and rejects controller/simulator dependencies in the Layer 3 production surface. TCS v2.0 validates receipt freshness, finite numeric values (including nested parameters and constraints), horizontal coordinate bounds, explicit AGL/AMSL altitude references, absolute vehicle yaw in `[0, 360)` degrees clockwise from true north, a fixed WGS84 local NED frame anchored at the first point, and strictly increasing elapsed-second timestamps. The frame and yaw conventions are project-approved v2.0 semantics.

## Core Invariant

> **Layer 3 shall receive a plan only after Layer 2 has successfully validated it.**
> There is no implicit bypass.

## Design Principles

- **Fail Closed:** Missing, invalid, stale, or inconsistent data = NO VMP
- **Deterministic:** Identical inputs produce identical results within numerical tolerances
- **Intent Preserving:** Refinement may alter parameters but never the mission objective
- **Model-Aware:** Never manufacture aircraft-performance data; only use supplied models

## Build

```bash
mkdir build && cd build
cmake ..
make -j$(nproc)
make test
```

## Configuration Defaults

All values are **project-specific**, not universal aviation standards:

```json
{
  "confidence_threshold": 0.75,
  "max_state_age_ms": 500,
  "simulation_horizon_s": 10,
  "simulation_step_s": 1,
  "max_refinement_iterations": 5,
  "vmp_ttl_s": 30,
  "stall_speed_margin_factor": 1.15,
  "minimum_safe_altitude_ft_agl": 500,
  "max_positive_load_factor_g": 4.0
}
```
