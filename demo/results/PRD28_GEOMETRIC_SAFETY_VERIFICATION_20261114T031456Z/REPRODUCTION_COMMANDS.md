# Reproduction commands

Commands were run from the workspace root. The CMake source/build copy under `/tmp/fyp-copybuild-gptGUL` provided the available ArduPilot and GoogleTest inputs; it was built from the current workspace sources.

```bash
cmake --build /tmp/fyp-copybuild-gptGUL/build -j2
ctest --test-dir /tmp/fyp-copybuild-gptGUL/build --output-on-failure

FIVE_LAYER_HARNESS=/tmp/fyp-copybuild-gptGUL/build/tests/unit/five_layer_functional_harness \
  python -m unittest demo.tests.test_five_layer_functional_integration -v

python demo/scripts/offline_five_layer_demo.py \
  --harness /tmp/fyp-copybuild-gptGUL/build/tests/unit/five_layer_functional_harness \
  --summary

g++ -O2 -std=c++20 -Wall -Wextra -Wpedantic \
  -I CFR-Validator-main/include \
  -I /home/shreevidya-n/fyp/.venv/lib/python3.11/site-packages/nlohmann_json/include \
  demo/tests/geographic_no_fly_benchmark.cpp \
  -o /tmp/prd28-geographic-benchmark

python demo/scripts/run_prd28_geographic_safety.py \
  --runner /tmp/fyp-copybuild-gptGUL/build/mission_runner \
  --benchmark /tmp/prd28-geographic-benchmark \
  --output demo/results/PRD28_GEOMETRIC_SAFETY_VERIFICATION_<UTC_TIMESTAMP> \
  --benchmark-samples 200
```

The end-to-end runner command is executed by the script with
`MISSION_CONSOLE_ENABLE_TEST_HOOKS=1` and
`software_pipeline_test --demo-synthetic-state`. The harness input fixtures,
runner stdout JSON, per-case stderr, exit codes, and raw benchmark samples are
preserved alongside this file.

`demo.tests.test_pipeline` was also attempted. It invokes
`demo/backend/build_runner.sh`, which requires the absent
`<workspace>/.venv/bin/cmake`; that broad suite reported 4 failures and 21
errors in 39 tests. Its full captured output is in `logs/python_pipeline_full.log`.
