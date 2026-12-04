"""Offline build-contract tests; does NOT assert compiled harness exists."""
from pathlib import Path
import json
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[2]
CMAKE = ROOT / 'CFR-Validator-main/CMakeLists.txt'
SRC_CMAKE = ROOT / 'CFR-Validator-main/src/CMakeLists.txt'
UNIT_CMAKE = ROOT / 'CFR-Validator-main/tests/unit/CMakeLists.txt'


class HarnessBuildContract(unittest.TestCase):
    def test_single_target_independent_of_gtest(self):
        a = CMAKE.read_text()
        b = UNIT_CMAKE.read_text()
        self.assertEqual(a.count('add_executable(five_layer_functional_harness'), 1)
        self.assertEqual(b.count('add_executable(five_layer_functional_harness'), 0)
        self.assertIn('if(BUILD_OFFLINE_HARNESS)', a)
        self.assertLess(a.index('if(BUILD_OFFLINE_HARNESS)'), a.index('if(BUILD_TESTS)\n    add_subdirectory(tests)'))

    def test_offline_headers_explicit_opt_in(self):
        s = SRC_CMAKE.read_text()
        self.assertIn('option(USE_ARCHIVED_MAVLINK_HEADERS', s)
        self.assertIn('elseif(USE_ARCHIVED_MAVLINK_HEADERS)', s)
        self.assertIn('NOT SITL/flight deployment', s)

    def test_launch_script_never_silently_falls_back(self):
        a = (ROOT / 'demo/run_offline_demo.sh').read_text()
        self.assertIn('"$ROOT/demo/build_offline_harness.sh"', a)
        self.assertIn('No mock has been silently substituted.', a)
        self.assertNotIn('guide_demo.py', a)

    def test_archived_component_evidence_is_labeled(self):
        p = ROOT / 'demo/results/component_harness_acceptance.json'
        d = json.loads(p.read_text())
        self.assertTrue(d['not_real_five_layer_functional_harness'])
        self.assertEqual(d['status'], 'PASS_COMPONENTS_ONLY')
        for component in ['ardupilot', 'canonical', 'layer5', 'guide_mock']:
            self.assertEqual(d[component]['status'], 'PASS')


if __name__ == '__main__':
    unittest.main()
