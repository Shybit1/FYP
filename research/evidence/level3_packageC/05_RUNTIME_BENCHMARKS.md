# 05 - Runtime Benchmarks

A fresh 15-second bounded observation ran the Package B Copter 4.6.3 SITL executable, passive pymavlink observer, and documented read-only research dashboard concurrently. The network namespace contained only `lo`, had no routes, and the simulator endpoint was `127.0.0.1:5760`. Simulator storage was temporary. Dashboard telemetry source was disabled.

| Measure | Observed |
|---|---:|
| Wall / monotonic progression | 15.084 s |
| Simulator clock progression | 12,600 ms |
| Host CPU at final sample | 8.5% |
| Mean process CPU (one-core scale): SITL / observer / dashboard | 3.87% / 2.54% / 0.34% |
| Peak RSS: SITL / observer / dashboard | 8.56 / 61.09 / 25.30 MB |
| Main telemetry frequency | approximately 9.998 Hz |
| Main-stream inter-arrival standard deviation | approximately 1.97-2.19 ms |
| Maximum inter-arrival (position, attitude, GPS, EKF, ESC, servo) | 105-106 ms |
| Observer message processing mean / p95 / max | 0.023 / 0.050 / 0.361 ms |
| Dashboard health probes | 63 successful, 1 startup-race error; 1.17 ms mean, 1.33 ms p95, 3.41 ms max |
| Missing expected streams | none |

The new observer samples wall and monotonic receipt timestamps immediately after `recv_match` returns. The older Package B capture used timestamps taken before its blocking receive; that original artifact is preserved and its limitation is explicitly carried into replay freshness interpretation.

CPU and RSS were sampled at 2 Hz, so short peaks may be missed. The dashboard probe tests the read-only health endpoint, not dashboard rendering or live telemetry. The clock rates and timings are specific to this host/container and short run; they are not embedded hard real-time guarantees. Raw runtime log, observed JSONL, metrics, and the runner are included.