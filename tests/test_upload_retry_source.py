"""The Windows uploader retries 429/503/507 (source-level check; the C# is not compiled here, so its behaviour is UNVERIFIED
until a Windows build runs it). The Mac side is proven by mac/tools/test_reached_desktop.py arms (l)."""
import sys as _sys, os as _os
_sys.path.insert(0, _os.path.dirname(_os.path.abspath(__file__)))
import re
import unittest
from pathlib import Path

SRC = __import__("winsrc").main_form()


class WindowsUploadRetry(unittest.TestCase):
    def test_retryable_statuses_are_exactly_429_503_507(self):
        m = re.search(r"SendStatusIsRetryable\(int status\)\s*\{\s*return ([^;]+);", SRC)
        self.assertIsNotNone(m)
        self.assertEqual(sorted(re.findall(r"status == (\d+)", m.group(1))), ["429", "503", "507"])

    def test_backoff_is_30s_2min_10min(self):
        self.assertRegex(SRC, r"SendRetryBackoffSeconds = \{ 30, 120, 600 \}")

    def test_send_loops_over_the_backoff_and_reuses_one_batch(self):
        body = SRC.split("string Send(string file", 1)[1].split("string SendOnce(", 1)[0]
        self.assertIn("foreach (var wait in SendRetryBackoffSeconds)", body)
        self.assertIn("batch = batch ?? NewBatch();", body)

    def test_status_is_read_from_the_refusal(self):
        self.assertIn("lastSendStatus = (int)httpResp.StatusCode", SRC)


if __name__ == "__main__":
    unittest.main()
