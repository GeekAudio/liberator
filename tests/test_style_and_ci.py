"""The written style section, the one-session rule for waited-on requests, and the CI workflow's pins."""
import os
import re
import unittest

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def read(*p):
    with open(os.path.join(HERE, *p), encoding="utf-8") as fh:
        return fh.read()


class Style(unittest.TestCase):
    def test_developing_has_the_six_style_rules(self):
        text = read("DEVELOPING.md")
        section = text[text.index("## Style"):]
        self.assertEqual(len(re.findall(r"^\d\. ", section, re.M)), 6)

    def test_no_code_in_mac_sources_uses_the_shared_url_session(self):
        seen = 0
        for f in sorted(os.listdir(os.path.join(HERE, "mac", "Sources"))):
            if not f.endswith(".swift"):
                continue
            for line in read("mac", "Sources", f).splitlines():
                seen += 1
                if line.lstrip().startswith("//"):
                    continue
                self.assertNotIn("URLSession.shared", line, f)
        self.assertGreater(seen, 1000)
        planted = 'URLSession.shared.dataTask(with: r) { _, _, _ in }'   # control: the check's own pattern finds one
        self.assertIn("URLSession.shared", planted)

    def test_a_download_has_a_long_resource_timeout_and_a_short_request_timeout(self):
        self.assertIn("timedSession(30, resource: 1800).downloadTask", read("mac", "Sources", "App+Update.swift"))
        self.assertIn("timeoutIntervalForResource = resource", read("mac", "Sources", "Net.swift"))

    def test_waited_on_uploads_use_the_timed_session(self):
        # the three uploaders send through uploadWithRetry (SavedReports.swift), whose one attempt runs on the timed session
        for f in ("ReachedDesktop.swift", "TesterLane.swift", "ReportUpload.swift"):
            src = read("mac", "Sources", f)
            self.assertNotIn("URLSession.shared", src, f)
            self.assertIn("uploadWithRetry(", src, f)
        saved = read("mac", "Sources", "SavedReports.swift")
        self.assertNotIn("URLSession.shared", saved)
        self.assertIn("timedSession(90)", saved)
        self.assertIn("func timedSession(_ timeout: TimeInterval, resource: TimeInterval? = nil) -> URLSession", read("mac", "Sources", "Net.swift"))


class Workflow(unittest.TestCase):
    def test_every_action_is_pinned_to_a_full_commit(self):
        text = read(".github", "workflows", "tests.yml")
        uses = re.findall(r"uses:\s*(\S+)", text)
        self.assertTrue(uses)
        for u in uses:
            self.assertRegex(u, r"@[0-9a-f]{40}$", u)

    def test_the_pull_request_runs_the_one_test_command_and_shellcheck(self):
        text = read(".github", "workflows", "tests.yml")
        self.assertIn("pull_request:", text)
        self.assertIn("tools/test-all.sh", text)
        self.assertIn("shellcheck", text)
        self.assertIn("contents: read", text)


if __name__ == "__main__":
    unittest.main()
