# Final engineering release — offline research

## Scope and acceptance

This release freezes the existing five-layer offline mission-processing framework and adds a read-only extended research archive. It does not change the normalizer, validator, trajectory generator, adapter, advisory logic, or experimental controllers. The main guide gains one navigation link to an archived research dashboard. The earlier functional trace viewer remains available.

Historical Codespaces evidence: `research/evidence/level1-closure-20261205T014752Z-9lT4Iz.tar.gz` (SHA-256 `989475d3a9404dfa75c5ffc159a96ad0832a3bf4f82f717006b91de5547afe60`). The supplied archive recorded nine successful stages, 118 Python tests and 53 subtests, 35 frontend tests, eight native CTest groups, and rejection of external transport. These are historical acceptance results, not new tests executed by this release. The user subsequently reported four successful functional research tests and a fresh Round 3 PPO run without reported divergence. Full Level 1 rerun is optional for this additive release; use `bash demo/run_level1_closure.sh` if a fresh engineering baseline is required.

## One-command release verification

From repository root, using the existing environment (pinned research dependencies in `research/requirements.txt`):

```sh
bash research/level2/verify_final_release.sh
```

This runs archive/inventory and dashboard regression checks, the existing functional research tests, and generates a new evidence directory with `index.html`, strict `evidence.json`, `manifest.json` and the original jitter comparison plot. It does not retrain models, tune gains, or repeat the full archived studies. Any failing check stops the script. To open the output, use the path printed by the script with `python3 -m http.server 8080 --directory <printed-output-directory>`. Alternatively, start `bash demo/run_guide_demo.sh` and open the final comparative research archive link in the research annex. The standalone generated report and the bundled main-guide page both show archived statistics; fresh simulations remain a separate CLI and trace viewer.

## Inventory and provenance

| Study | Artifact location | Evidence |
|---|---|---|
| PID / INDI roll baseline | `research/layer4` | Original synthetic comparison |
| Ten-controller Rounds 2 and 3 | `controller_archive/round2` and `round3` | 140 controller/scenario aggregate records; 4,200 runs reported across both rounds |
| Layer 5 classifier | `research/layer5` | Original and retrained models and synthetic evaluation |
| Independent pilot | `pilot_baseline.json` | Three roll variants / five scenarios and independent health evaluation |
| Item 2 hybrid source and effort budgets | `final_archive/item3_dependencies_original.zip` | 14 parameter sets; full Item 2 evaluation records not supplied |
| Item 3 jitter and latency | Both ZIPs in `final_archive` | Eight held-out configuration/budget pairs and eight latency sweep records; 1,120 held-out runs and 1,760 sweep runs reported, not including timing repetitions |

Both added ZIPs are exact copies of the supplied `files(7).zip` and `files(9).zip`; the previous duplicate upload `files(6).zip` is not needed. No original code or measurement is altered. The export converts nonstandard JSON nonfinite tokens to explicit strings with paths recorded in `derived_json_nonfinite_tokens`; the original bytes remain in the archives. The SHA-256 manifest covers each archive and its members. The base export also records the SHA-256 of each controller comparison result file.

## Reproduction and extended source workspace

Create a separate workspace to inspect the original source and dependencies, without changing the archived evidence:

```sh
python3 research/level2/final_release.py \
  --output-dir /tmp/fyp-release-$(date +%s) \
  --unpack /tmp/fyp-extended-$(date +%s)
```

The new workspace contains both original sets of files plus Round 3 `compare_all.py`, `gains_r3.json`, `ppo3_weights.npz` and the original `pid_vs_indi.py`. The original scripts expect this working directory and may overwrite JSON results. See the supplied `README_item3.md` for protocol details. No full extended rerun is part of release verification. E uses a model-based stand-in detector rather than the trained Layer 5 classifier; F depends on residual PPO weights that were not supplied. Neither is accepted as validated integrated functionality.

## Known limitations

- Single-axis simulations and unequal sensor access/tuning protocols; no shared L4–L5 dynamics or physical validation. Layer 5 requires four individual actuator command/response channels and three-axis rates, which are not present in the roll trace. No fabricated mapping or automatic ML-based switching is introduced.
- Item 3 reference rows (A/C/SMC) are source-reported, not reconstructed from missing Item 2 detailed records. No variant/budget pair meets all four published criteria. The effort and jitter caps are penalties rather than hard constraints; timing results are host-specific.
- Archived simulation counts are aggregate records, not raw independent traces. No divergence count establishes formal stability. Original simulators may mask nonfinite commands by substituting zero.
- Independent synthetic health-monitoring performance degrades under distribution shift; it is not real-world validation. Normal mission behavior remains separate from the research models.
- The historical 72 m/s case remains unreplicated, and the trajectory fixture audit is not a general flight-safety proof.

Freeze scope for the academic deliverables: a verified offline mission-processing architecture with independent comparative controller and advisory ML research. Do not describe it as a flight-ready, dynamically integrated adaptive autopilot.
