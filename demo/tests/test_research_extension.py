import unittest
from demo.guide_demo import perform
from demo.research_extension import evaluate

class ResearchTests(unittest.TestCase):
    def test_successful_offline_record(self):
        r=perform('GO TO WAYPOINT ALPHA')
        original=r.copy()
        a=evaluate(r)
        self.assertEqual(a['status'],'COMPLETED',a)
        self.assertEqual(r,original)
        self.assertEqual(a['mission_id'],r['id'])
        self.assertFalse(a['authority'])
        self.assertFalse(a['coupled_plant'])
        self.assertEqual(set(a['layer4']['metrics']),{'pid','indi_act','indi_cmd'})
        self.assertEqual(a['layer5']['windows'],23)
    def test_rejection_skips_research(self):
        r=perform('CLIMB TO 100 METERS')
        self.assertEqual(evaluate(r)['status'],'NOT_EXECUTED')
    def test_http_opt_in(self):
        from demo.tests.test_guide_demo import GuideHttpTests
        GuideHttpTests.setUpClass()
        try:
            h=GuideHttpTests(); code,r=h.post({'command':'GO TO WAYPOINT ALPHA','research':True})
            self.assertEqual(code,200)
            self.assertEqual(r['research_annex']['status'],'COMPLETED')
            code,r=h.post({'command':'GO TO WAYPOINT ALPHA'})
            self.assertNotIn('research_annex',r)
        finally: GuideHttpTests.tearDownClass()
