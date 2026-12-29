# Functional offline research interface

Run from repository root with the pinned dependencies in `research/requirements.txt`.

```
python3 research/level2/functional_research.py --round round3 --controller pid --scenario nominal --seed 20261205 --health --output research/evidence/fresh-demo.json
```

Use `--help` for the complete selection list. Output must not already exist. Open the guide demo's research trace viewer and select the exported JSON. No network endpoint starts simulations, and no mission commands or hardware outputs are issued. The archived metrics and weights are unchanged. Health inference is optional and uses a separate synthetic generator; its accuracy is a small pilot, not a full validation. No four-motor telemetry is inferred from the roll model. The original simulator's nonfinite-command substitution and finite-horizon metrics remain limitations. This is not deployment-ready control software.
