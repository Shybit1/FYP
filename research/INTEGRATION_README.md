# Offline research annex integration

Original archives preserved in research/layer4 and research/layer5. New model trained with sklearn 1.8.0 using original script, outputs under research/layer5/retrained. Existing C++ sources and binary unchanged. This is an optional post-run annex, not closed-loop mission tracking or connected L4/L5 telemetry. No physical authority. The original JSON dependency blocker remains open.

## Run
From repository root, with original guide dependencies installed and Python packages listed in research/requirements.txt:

    bash demo/run_guide_demo.sh

Open http://127.0.0.1:8010/guide.html and select the independent research benchmarks checkbox. Run a supported command. Research annex is also included in exported JSON. Existing guide runs without the option are unchanged. Only load serialized models from trusted sources. The new model is version-gated to sklearn 1.8.0.

## Tests
    python -m unittest demo.tests.test_guide_demo demo.tests.test_number_fallback demo.tests.test_harness_wiring demo.tests.test_research_extension
    node --check demo/frontend/guide.js

Evidence in research/evidence; training log and results in research/layer5/retrained. The annex uses a fixed nominal roll reference and separate healthy synthetic four-motor episode; not trajectory following, online parameter adaptation, or physical fault recovery. Browser visual QA, fresh native compilation, and broad regression suite remain outstanding. Model dependency errors should be reported as unavailable; dependencies must be installed for research mode.

## Next decision
Retain PID as baseline; INDI is a fixed-parameter comparator, not demonstrated online adaptive control. For future generic control experiments, consider bounded online parameter estimation or gain scheduling and compare against a fixed baseline. For health analytics retain histogram gradient boosting and threshold baseline; evaluate abstention and false alarms on independent shifted data before any integration beyond advisory analytics. A shared independently validated telemetry model is required before claiming coupled simulation. No synthetic padding of missing motor or rate channels.
