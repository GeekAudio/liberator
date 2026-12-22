"""Laptop input facts (p1401/input_facts.py): classification, the Linux sysfs reader, and the capture allowing the key."""
import json
import tempfile
import unittest
from pathlib import Path

from p1401 import hwcapture, input_facts


class InputFacts(unittest.TestCase):
    def test_in_file_selftest(self):
        self.assertTrue(input_facts.selftest())

    def test_checkpoint_accepts_input_facts_key(self):
        # before the key was allowed, a checkpoint carrying it was discarded as unknown
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "c.json"
            path.write_text(json.dumps({"input_facts": {"status": "unavailable"}, "cpu_topology": {}}))
            self.assertIsNotNone(hwcapture._read_checkpoint(path))
            path.write_text(json.dumps({"surprise": {}}))
            self.assertIsNone(hwcapture._read_checkpoint(path))

    def test_native_collect_source_registers_the_key(self):
        src = Path(hwcapture.__file__).read_text()
        self.assertIn('out["input_facts"]', src)


if __name__ == "__main__":
    unittest.main()
