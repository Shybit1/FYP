# Round 3: all 10 controllers re-tuned on a scenario set with a gust and an actuator fault

Reproduce (about 15 min on 1 CPU, each command < 5 min):
  python compare_all.py tune3 pid indi_act smc l1 mrac lqg fuzzy hinf mpc     # gains_r3.json
  R3=1 python ppo_train.py 600   (run twice; resumes)                          # ppo3_weights.npz
  python compare_all.py eval3 pid indi_act lqg hinf smc l1 mrac fuzzy ppo mpc  # results_r3.json, traces_r3_*.npz
Plant, sensors, metrics, evaluation seeds (5000+) unchanged from round 2.

## Protocol
- Tuning set (3 scenarios, 1 seed each, seeds 2000, disjoint from evaluation seeds): nominal; 0.03 N·m gust 3.0-3.5 s; actuator effectiveness 50% from 3.0 s.
- Cost per scenario: IAE + 3*overshoot + 300*cmd_rms, averaged over the 3. Same 300 evaluations for every controller (200 random + 100 local refinement).
- PPO: retrained with actuator effectiveness U(0.5,1) and gusts <=0.04 N·m added to its randomisation (still J +-15%, delay 1-3 steps, noise 1-2x); 487 iterations.
- Held out (never tuned on, any controller): gust 0.02 and 0.05 N·m (different magnitude), 40% loss (different severity), J+30% with 8 ms delay, noise x3, 16 ms delay. Caveat: PPO's training range covers 0.02 N·m gusts and 60% remaining effectiveness, and the 0.05 N·m gust lies just outside it; the other controllers were tuned at 0.03 N·m / 50%.
- PID kp range widened to 1.0 (round 1 hit 0.4 bound).

## Summary (means over 30 seeds; per-scenario tables in results_r3.json, deltas vs round 2 in comparison_round3.png)
See summary_round3.json for mean IAE over the 7 evaluation scenarios, worst-case overshoot, 0.05 N·m gust peak error and 40%-LOE settling time.

## Caveats
1. The cost still penalises control effort (300*cmd_rms), so the smooth controllers (LQG, H-inf, MPC, MRAC, L1, SMC, fuzzy) stay at ~0.025 RMS vs ~0.047 for PID; PID/INDI's gust advantage partly reflects higher bandwidth/effort. A different effort weight could change the ranking.
2. Several tuned values sit on a bound again: L1 filter bandwidth 1.0 rad/s (lower bound), MRAC state-gain adaptation 0.01 (lower bound), LQG integral weight 0.01, MPC disturbance-observer gain 0, fuzzy integral gain 0. The tuner turned adaptation/integral action off or very low even with a gust in the tuning set, because a 0.5 s gust pulse is too short for slow integral/adaptive action and noise costs effort. This is a property of this scenario and cost, not proof that those methods cannot help.
3. H-inf = state-feedback H-inf gain + the LQG Kalman filter (not full output-feedback synthesis). Single-axis plant, first-order actuator, no coupling or wind model: simulation evidence only.
