# Level 2 — isolated research preparation

Run from project root with the already installed research requirements:

    python3 research/level2/baseline_study.py --output research/evidence/level2-baseline-$(date -u +%Y%m%dT%H%M%SZ).json

The pilot evidence uses 45 fixed-gain roll experiments (five scenarios, three controllers, three fresh seeds) and 80 fresh synthetic health episodes across two noise/severity distributions. It preserves original training and tuning artifacts. The pilot is exploratory, not a replacement for the larger archived evaluation. Some classes are absent in the small pilot; macro-F1 explicitly includes all 13 classes with absent-class score zero. No model is tuned on these results. A new, independently specified test set will be needed for final evaluation.

## Next research gates

1. Freeze existing PID/INDI comparators and metric definitions. Define a separate mathematical study of online adaptation with preregistered criteria and fixed baseline, documenting parameter bounds and limitations. Do not claim fixed-gain INDI itself proves online adaptation.
2. Improve health-classifier evaluation: episode-disjoint validation, per-class support, confusion matrices, uncertainty and false-alarm analysis. Preserve the residual-threshold comparator. Evaluate any abstention policy on separate held-out data rather than on the pilot.
3. Define a versioned, independently validated simulation telemetry contract. The current L4 roll output has no four-motor command/response channels or three-axis rate channels. L5 expects 100 Hz four-motor command and response and three-axis rate windows with 34 features. Do not pad missing signals, invent telemetry or couple unrelated generators. Separate model fidelity, evidence provenance, and interface compatibility acceptance criteria.
4. Only after these gates, assess whether a shared offline simulation is justified. Preserve L5 advisory-only behavior and keep experimental results separate from authoritative mission verification. No real aircraft, external transport, or deployment claims.

Deliverables for Level 2: reproducible baseline report, preregistered comparative study, model evaluation with uncertainty and distribution shift, documented interface contract and independently verified offline integration if feasible. An adaptive controller or a unified simulation is not implemented by this preparation patch.
