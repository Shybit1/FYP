"""Offline mission-studio acceptance. No hardware, simulator, or external I/O."""
import json
import threading
import unittest
from http.server import ThreadingHTTPServer
from urllib.error import HTTPError
from urllib.request import Request, urlopen

from demo.guide_demo import DemoHandler, perform, MAX_COMMAND, RUNNER, PRESETS


class GuideDemoTests(unittest.TestCase):
    def test_real_layer1_to_mock_execution_and_actual_advisory(self):
        result = perform('GO TO WAYPOINT ALPHA')
        self.assertEqual(result['status'], 'SUCCESS')
        self.assertEqual([s['status'] for s in result['layers']],
                         ['SUCCESS', 'SUCCESS', 'SUCCESS', 'SUCCESS', 'ASSESSED'])
        self.assertTrue(result['trajectory_points'])
        self.assertFalse(result['physical_flight_authority'])
        self.assertIn('ARCHIVED', result['source_mode'])
        self.assertIn('DEGRADED', result['layer5_state'])
        self.assertIn('rebased', result['layers'][-1]['detail'].lower())

    def test_multiple_successful_intents(self):
        for command in ['GO TO WAYPOINT ALPHA', 'CLIMB TO 250 METERS AGL',
                        'DESCEND TO 50 METERS AGL', 'ABORT MISSION',
                        'LOITER FOR 30 SECONDS AT 100 METERS AGL']:
            with self.subTest(command=command):
                r = perform(command)
                self.assertEqual(r['status'], 'SUCCESS', r.get('runner_failure'))
                self.assertGreater(len(r['trajectory_points']), 0)

    def test_command_rejection_prevents_downstream_processing(self):
        r = perform('CLIMB TO 100 METERS')
        self.assertEqual(r['status'], 'REJECTED')
        self.assertEqual(r['layers'][0]['status'], 'REJECTED')
        self.assertTrue(all(x['status']=='NOT_EXECUTED' for x in r['layers'][1:]))

    def test_capability_rejection_is_not_success(self):
        r = perform('FORMATION WEDGE')
        self.assertEqual(r['status'], 'REJECTED')
        self.assertEqual(r['layers'][2]['status'], 'REJECTED')
        self.assertEqual(r['layers'][3]['status'], 'NOT_EXECUTED')

    def test_controlled_failure_scenarios(self):
        for scenario in ['critical_missing', 'critical_stale', 'source_mismatch', 'validation_rejection']:
            with self.subTest(scenario=scenario):
                r = perform('GO TO WAYPOINT ALPHA', scenario)
                self.assertEqual(r['status'], 'REJECTED')
                self.assertNotEqual(r['layers'][3]['status'], 'SUCCESS')
                self.assertEqual(r['layers'][4]['status'], 'NOT_ASSESSED')
                self.assertTrue(r['runner_failure'])

    def test_optional_warning_injected_from_serializer_shape(self):
        for scenario in ['warning_missing', 'warning_stale']:
            with self.subTest(scenario=scenario):
                r=perform('GO TO WAYPOINT ALPHA',scenario)
                self.assertEqual(r['status'],'SUCCESS')
                self.assertEqual(r['layers'][-1]['status'],'ASSESSED')
                signals=r['layers'][-1]['data']['assessment']['signals']
                pitch=next(s for s in signals if s['signal_id']=='pitch_deg')
                self.assertIn(pitch['status'],('MISSING','STALE','UNAVAILABLE'))

    def test_invalid_requests_rejected(self):
        for command,scenario in [('', 'normal'),('x'*(MAX_COMMAND+1), 'normal'),
                                 ('GO TO WAYPOINT ALPHA', 'nope'),('\x00','normal')]:
            with self.assertRaises(ValueError): perform(command,scenario)

    def test_archive_binary_available(self):
        self.assertTrue(RUNNER.is_file())
        self.assertTrue(PRESETS)


class GuideHttpTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.server=ThreadingHTTPServer(('127.0.0.1',0),DemoHandler)
        cls.thread=threading.Thread(target=cls.server.serve_forever,daemon=True)
        cls.thread.start()
        cls.base=f'http://127.0.0.1:{cls.server.server_port}'

    @classmethod
    def tearDownClass(cls):
        cls.server.shutdown();cls.server.server_close();cls.thread.join(timeout=2)

    def get(self,path):
        with urlopen(self.base+path,timeout=10) as res:
            return res.status,res.headers, res.read()

    def post(self,data):
        req=Request(self.base+'/api/guide/run',
                    data=json.dumps(data).encode(),
                    headers={'Content-Type':'application/json'},method='POST')
        with urlopen(req,timeout=10) as res:
            return res.status,json.loads(res.read())

    def test_static_and_status_do_not_execute(self):
        for path in ['/guide.html','/guide.css','/guide.js','/dashboard']:
            status,_,body=self.get(path)
            self.assertEqual(status,200)
            self.assertTrue(body)
        status,_,body=self.get('/api/guide/health')
        h=json.loads(body);self.assertEqual(status,200)
        self.assertFalse(h['physical_flight'])
        self.assertEqual(h['mode'],'ARCHIVED_OFFLINE_MOCK')
        self.assertNotIn('flight_controller_connected',h)

    def test_submit_history_and_read_only_archive(self):
        status,r=self.post({'command':'GO TO WAYPOINT ALPHA','scenario':'normal'})
        self.assertEqual(status,200)
        self.assertEqual(r['status'],'SUCCESS')
        _,_,history=self.get('/api/guide/runs')
        self.assertIn(r['id'],[x['id'] for x in json.loads(history)['runs']])
        _,_,again=self.get('/api/guide/runs/'+r['id'])
        self.assertEqual(json.loads(again)['id'],r['id'])
        _,_,legacy=self.get('/api/runs')
        self.assertGreater(len(json.loads(legacy)['runs']),0)

    def test_rejects_unsupported_requests(self):
        with self.assertRaises(HTTPError) as cm:
            self.post({'command':'GO TO WAYPOINT ALPHA','scenario':'invalid_custom'})
        self.assertEqual(cm.exception.code,400)
        with self.assertRaises(HTTPError) as cm:
            self.get('/../../etc/passwd')
        self.assertEqual(cm.exception.code,404)


if __name__=='__main__':unittest.main()
