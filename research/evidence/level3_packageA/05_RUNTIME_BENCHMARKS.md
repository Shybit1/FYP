# 05 - Runtime Benchmarks

## Build benchmark

- Configure: 4.260 s
- First target run returned no output in a stale incremental cache but explicit target compilation/link later succeeded.
- Explicit target wall time: 21.89 s
- Explicit target maximum RSS: 244,144 KiB
- Binary size: 5.2 MB

## Runtime benchmark

Primary live process sample:
- elapsed: 29 s at sample
- CPU: 3.7%
- RSS: 8.108 MiB
- VSZ: 85.304 MiB

The process remained in `Ssl+` state and connected to the loopback MAVLink stream. This is a cloud/container process measurement, not a hard-realtime guarantee.

## Service feasibility

- One native SITL: feasible.
- Existing FYP backend: source/dependency compatibility is not yet runtime-verified; no change to authoritative pathway was made.
- Research dashboard: no dedicated live integration was run in this package.
- Passive telemetry observation: feasible; passive heartbeat/TIMSYNC receive was confirmed.

## Simulation versus wall clock

The binary was started with `-S` synthetic clock mode and `--speedup 1`. Synthetic-clock simulation and wall-clock host scheduling can diverge under load. CPU, RSS, startup, and wall duration report host behavior. They do not establish deadlines, jitter bounds, or embedded real-time compliance.

## Resource conclusion

Running one simulator plus the existing backend/dashboard is likely feasible within 15 GiB memory and 4 CPUs, but final concurrency benchmark remains pending. The build requires 1.2 GiB checkout plus 139 MiB isolated venv, all disposable in `/tmp`.
