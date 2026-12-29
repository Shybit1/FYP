"""Final release regression checks. Archives are never overwritten."""
import copy
import json
from pathlib import Path
import tempfile
import unittest
import zipfile

import final_release as release


class FinalReleaseTests(unittest.TestCase):
    def test_archive_inventory_and_counts(self):
        data, manifest = release.read_archives()
        self.assertEqual(len(manifest), 2)
        result = release.assess(data)
        self.assertEqual(result['heldout_runs_reported'], 1120)
        self.assertEqual(result['heldout_divergences_reported'], 0)
        self.assertEqual(result['sweep_runs_reported'], 1760)
        self.assertEqual(len(result['criteria']), 8)
        self.assertEqual(result['all_four_criteria'], [])

    def test_reject_missing_and_inconsistent_evidence(self):
        data, _ = release.read_archives()
        missing = copy.deepcopy(data)
        del missing['item3_heldout.json']['CJ@high']['nominal']
        with self.assertRaises(ValueError):
            release.assess(missing)
        inconsistent = copy.deepcopy(data)
        inconsistent['item3_summary.json']['high']['CJ']['gust5'] += 1
        with self.assertRaises(ValueError):
            release.assess(inconsistent)

    def test_strict_json_and_authority_boundaries(self):
        data = release.collect()
        self.assertFalse(data['authority'])
        self.assertFalse(data['coupled_plant'])
        self.assertEqual(len(data['derived_json_nonfinite_tokens']), 2)
        json.dumps(data, allow_nan=False)
        self.assertEqual(data['extended_research']['item3_summary.json']['high']['A']['ratio'], 'Infinity')
        self.assertEqual(len(data['base_research']['rounds']), 2)

    def test_unpack_preserves_source_bytes(self):
        with tempfile.TemporaryDirectory() as directory:
            dest = Path(directory)/'original'
            release.unpack(dest)
            for archive, members in release.MEMBERS.items():
                with zipfile.ZipFile(release.ARCHIVES/archive) as z:
                    for member in members:
                        self.assertEqual((dest/member).read_bytes(), z.read(member))
            self.assertTrue((dest/'compare_all.py').is_file())
            self.assertTrue((dest/'pid_vs_indi.py').is_file())
            with self.assertRaises(FileExistsError):
                release.unpack(dest)

    def test_static_dashboard_snapshot(self):
        expected = release.render(release.collect(), guide=True)
        actual = (release.REPO/'demo/frontend/research_release.html').read_text(encoding='utf-8')
        self.assertEqual(actual, expected)
        self.assertIn('no flight authority', actual.lower())
        self.assertIn('Extended hybrid, jitter and latency study', actual)
        self.assertIn('/research_release.html', (release.REPO/'demo/frontend/guide.html').read_text())


if __name__ == '__main__':
    unittest.main()
