"""Offline interface smoke and boundary tests."""
import unittest
from functional_research import run, NAMES, SCENARIOS

class ResearchInterfaceTests(unittest.TestCase):
    def test_controller_inventory(self):
        for round_name in ('round2','round3'):
            for controller in NAMES:
                with self.subTest(round=round_name, controller=controller):
                    d=run(round_name,controller,'nominal',20261205)
                    self.assertEqual(len(d['trace']),3000)
                    self.assertFalse(d['authority'])
                    self.assertFalse(d['telemetry_compatibility']['coupled'])
                    self.assertFalse(d['metrics']['diverged'])
                    if controller=='ppo': self.assertIn('ppo_weights',d['sha256'])
    def test_scenario_inventory(self):
        for scenario in SCENARIOS:
            with self.subTest(scenario=scenario):
                self.assertEqual(run('round3','pid',scenario,20261205)['scenario'],scenario)
    def test_invalid_selection(self):
        with self.assertRaises(ValueError): run('round3','unknown','nominal',1)
        with self.assertRaises(ValueError): run('round3','pid','nominal',-1)
    def test_independent_health(self):
        d=run('round3','pid','nominal',20261205,True)
        h=d['independent_health']
        self.assertFalse(h['authority'])
        self.assertEqual(h['windows'],sum(h['class_counts']))
        self.assertEqual(h['windows'],sum(h['predicted_class_counts']))
        self.assertFalse(d['telemetry_compatibility']['coupled'])

if __name__=='__main__':unittest.main()
