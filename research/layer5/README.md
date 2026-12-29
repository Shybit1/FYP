# Layer 5 trained actuator-health model (Level 2B prototype)

Run: `python3 train_layer5.py` (numpy, scikit-learn, joblib; ~20 s; fixed seeds). Outputs `results.json`, `layer5_model.joblib`.

**What it is:** HistGradientBoosting classifier on 1 s windows (100 Hz) of simulated quadrotor actuator telemetry. Inputs: command-vs-nominal-model residual statistics per motor, command/response correlation, body-rate stats. 13 classes: healthy, or {loss of effectiveness, stuck, bias} x motor 0-3. Train/val/test split by episode (no window leakage).

**What it is not:** a Bi-LSTM (no PyTorch/TensorFlow offline), trained on real flight data, or integrated into the C++ Layer 5. Data are from a first-order-lag motor simulation written for this script, not Webots/SITL. Baseline = single fixed residual threshold tuned on validation data; it is *not* the repo's runtime_advisory.cpp logic.

## Results (results.json)
| Set | Model fault-detect F1 | Baseline F1 | Model 13-class acc | Model false alarms | Baseline false alarms |
|---|---|---|---|---|---|
| Held-out episodes (same noise/severity ranges) | 0.996 | 0.978 | 0.995 | 0.0% | 0.06% |
| Shifted (noise above training range, milder faults) | 0.898 | 0.900 | 0.848 | 16.6% | 13.2% |

Findings to state honestly: (1) in-distribution the model beats the threshold only marginally on detection; its real advantage is **fault-type and motor localisation** (98.8%), which a scalar threshold cannot give. (2) Under distribution shift it is no better than the baseline for detection and raises more false alarms. (3) A first version trained at one noise level collapsed (100% false alarms under shift); noise randomisation fixed that. Report both.
