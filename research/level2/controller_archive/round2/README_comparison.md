# Nine-controller comparison (PID, LQG, H-inf, SMC, L1, MRAC, MPC, PPO, fuzzy; INDI as reference)

Reproduce: `python compare_all.py tune <names>` -> `python ppo_train.py 470` -> `python compare_all.py eval <names>`. Results: `results_all.json`, `comparison_all.png`.
Same plant, scenarios, sensors, metrics, seeds as `pid_vs_indi.py` (single-axis roll, 500 Hz, 30 noise seeds, no divergences anywhere).
Tuning protocol: every controller tuned on the *nominal* scenario only, same cost (IAE + 3*overshoot + 300*cmd_rms), same budget (300 evaluations, 2 seeds), then frozen. PID/INDI gains are the earlier ones (cascade with fixed outer gain 8); the others are direct attitude controllers.
PPO: pure-numpy implementation, 467 iterations x 64 envs, mild domain randomisation (J +-15%, delay 1-3 steps, noise 1-2x, gusts <=0.01 N·m); the 40% LOE fault, gusts >=0.02, J+30% and delay >3 steps were NOT in training.

## Key results (means over 30 seeds)
| Ctrl | Nominal IAE | Gust peak err 0.02 / 0.05 N·m [deg] | LOE40 2nd-step settle [s] | J+30%+delay overshoot % | Delay 16 ms overshoot % |
|---|---|---|---|---|---|
| PID | 8.7 | 0.40 / 0.94 | 0.70 | 10.0 | 5.0 |
| INDI-act | 8.8 | 0.16 / 0.42 | 0.73 | 19.8 | 12.7 |
| LQG | 10.3 | 2.62 / 6.53 | 0.95 | 3.3 | 0.1 |
| H-inf | 9.8 | 2.54 / 6.29 | 0.92 | 4.4 | 0.2 |
| SMC | 11.3 | 0.90 / 2.26 | 0.54 | 0.1 | 0.1 |
| L1 | 11.8 | 1.72 / 4.61 | 0.79 | 0.3 | 0.4 |
| MRAC | 11.0 | 2.13 / 5.32 | 0.52 | 0.1 | 0.0 |
| MPC | 10.1 | 2.55 / 6.38 | 0.94 | 3.7 | 0.2 |
| Fuzzy | 11.0 | 1.58 / 3.94 | 0.83 | 2.4 | 0.1 |
| PPO | 10.3 | 0.70 / 1.38 | 0.72 | 25.1 | 21.4 |

## Caveats (state these in the report)
1. PID/INDI use about twice the control effort (cmd RMS 0.04 vs 0.02), so part of their gust-rejection lead is bandwidth/effort, not method. The shared cost picked different effort levels for different structures.
2. Tuning on nominal only means the adaptive methods barely adapt: tuned MRAC state-gain adaptation is ~0.04, L1 filter bandwidth 1.6 rad/s, MPC disturbance-observer gain = 0 (lower bound). Their weak gust results reflect this protocol, not a verdict on MRAC/L1/MPC. Re-tuning on a scenario set that includes disturbances would likely change the ranking.
3. H-inf here = state-feedback H-inf gain + the same Kalman estimator as LQG, not full output-feedback H-inf synthesis. LQG/H-inf have integral action.
4. PPO has ~13% overshoot and ~0.6 deg steady offset on nominal, and degrades outside its training delay range; it is a prototype, not tuned to convergence.
5. Single axis, first-order actuator, no coupling or wind model; not evidence about flight performance.
