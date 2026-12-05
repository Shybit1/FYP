import importlib.util
from pathlib import Path
import unittest

spec = importlib.util.spec_from_file_location('audit_offline_trajectory', Path(__file__).resolve().parents[1] / 'scripts/audit_offline_trajectory.py')
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)

class TrajectoryAuditTests(unittest.TestCase):
    def setUp(self):
        points = [{'time_from_start_s':t,'altitude':10-5*t,'altitude_reference':'AGL',
                   'position':{'latitude':0,'longitude':0},'velocity':{'north':0,'east':0,'down':5}}
                  for t in (0,1,2)]
        self.doc = {'scenarios':{'normal':{'layer3':{'status':'GENERATED','point_count':3,
            'trajectory_points':points,'resolved_targets':[{'geometry':{'latitude':0,'longitude':0,
            'altitude':0,'altitude_reference':'AGL'}}]}}}}
    def test_valid_fixture(self):
        self.assertTrue(module.audit(self.doc,5)['pass'])
    def test_excess_descent(self):
        self.doc['scenarios']['normal']['layer3']['trajectory_points'][1]['altitude'] = -62
        self.assertFalse(module.audit(self.doc,5)['pass'])
    def test_duplicate_timestamp(self):
        self.doc['scenarios']['normal']['layer3']['trajectory_points'][1]['time_from_start_s'] = 0
        with self.assertRaises(ValueError): module.audit(self.doc,5)
    def test_incomplete_evidence(self):
        self.doc['scenarios']['normal']['layer3']['trajectory_points'].pop()
        with self.assertRaises(ValueError): module.audit(self.doc,5)
