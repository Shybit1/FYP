import json
import sys
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from demo.scripts import run_w3_4_24_verification as verification


class VerificationEvidenceTests(unittest.TestCase):
    def test_requested_evidence_path_is_reserved_without_overwrite(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            output = Path(tmpdir) / "evidence.json"
            reserved = verification.reserve_evidence_path(str(output))
            reserved.write_text('{"existing": true}\n', encoding="utf-8")

            with self.assertRaises(FileExistsError):
                verification.reserve_evidence_path(str(output))

            self.assertEqual(json.loads(output.read_text()), {"existing": True})

    def test_concurrent_reservations_cannot_claim_the_same_path(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            output = Path(tmpdir) / "shared.json"

            def reserve():
                try:
                    return verification.reserve_evidence_path(str(output))
                except FileExistsError:
                    return None

            with ThreadPoolExecutor(max_workers=2) as pool:
                results = list(pool.map(lambda _index: reserve(), range(2)))

            self.assertEqual(sum(result is not None for result in results), 1)
            self.assertTrue(output.exists())

    def test_timeout_preserves_partial_stdout_and_stderr(self):
        command = [
            sys.executable,
            "-c",
            "import sys,time; print('partial stdout', flush=True); "
            "print('partial stderr', file=sys.stderr, flush=True); time.sleep(3)",
        ]
        # Allow interpreter startup on loaded CI hosts before the bounded timeout.
        result = verification.command_result(command, timeout=1.2)

        self.assertEqual(result["exit_code"], 124)
        self.assertTrue(result["timed_out"])
        self.assertIn("partial stdout", result["stdout"])
        self.assertIn("partial stderr", result["stderr"])
        self.assertIn("timeout", result["failure_detail"].lower())

    def test_unittest_counts_are_parsed_from_stderr(self):
        result = verification.test_summary(
            [sys.executable, "-m", "unittest"],
            "",
            "Ran 7 tests in 0.1s\n\nFAILED (failures=1, errors=2, skipped=1)\n",
        )

        self.assertEqual(result, {
            "tests_discovered": 7,
            "passed": 3,
            "failures": 1,
            "errors": 2,
            "skipped": 1,
        })

    def test_source_manifest_records_hashes_and_sizes(self):
        manifest = verification.source_manifest()
        item = manifest["demo/frontend/app.js"]
        content = (verification.ROOT / "demo/frontend/app.js").read_bytes()

        self.assertEqual(item["size_bytes"], len(content))
        self.assertEqual(len(item["sha256"]), 64)


if __name__ == "__main__":
    unittest.main()
