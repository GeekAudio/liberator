"""The Mac app's YT6801 pin (mac/Sources/NetDriver.swift) is the same file the build notice names (p1401/community_net.py),
and the app refuses before it opens anything."""
import sys
import unittest
from pathlib import Path

from p1401 import community_net

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "mac" / "tools"))
from mac_source import read_swift  # noqa: E402
SWIFT = (ROOT / "mac/Sources/NetDriver.swift").read_text()
MAIN = read_swift(ROOT / "mac/Sources/main.swift")


class Pin(unittest.TestCase):
    def test_swift_pin_equals_the_notice_pin(self):
        url, size, sha = community_net.DRIVERS[0]["file"]
        self.assertIn('static let url = "%s"' % url, SWIFT)
        self.assertIn("static let size = %d" % size, SWIFT)
        self.assertIn('static let sha256 = "%s"' % sha, SWIFT)

    def test_the_app_checks_the_pin_before_it_opens_anything(self):
        body = MAIN[MAIN.index("func yt6801("):]
        body = body[:body.index("    func download()")]
        self.assertLess(body.index("NetDriver.refusal(data)"), body.index("NSWorkspace.shared.open"))
        self.assertLess(body.index("NetDriver.offered("), body.index("syncGet("))
        self.assertNotRegex(body, r"URL\(string: (?!NetDriver\.url)")

    def test_the_build_runs_the_swift_arms(self):
        self.assertIn("tests/netdriver/main.swift", (ROOT / "mac/build.sh").read_text())


if __name__ == "__main__":
    unittest.main()
