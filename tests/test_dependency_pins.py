"""DEP-C4: the Windows build's Python requirement is pinned with hashes, the C# project writes (and in CI enforces) a NuGet lock file,
and DEVELOPING.md carries the naming table (CLL-L20). The lock file itself needs a .NET SDK and the network and is not committed yet."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


class Pins(unittest.TestCase):
    def test_wmi_is_pinned_with_hashes(self):
        text = (ROOT / "requirements-build.txt").read_text()
        self.assertRegex(text, r"(?m)^wmi==\d+\.\d+\.\d+ \\$")
        self.assertGreaterEqual(len(re.findall(r"--hash=sha256:[0-9a-f]{64}", text)), 2)

    def test_csproj_writes_a_lock_file_and_locks_only_when_one_exists(self):
        s = (ROOT / "windows/App/App.csproj").read_text()
        self.assertIn("<RestorePackagesWithLockFile>true</RestorePackagesWithLockFile>", s)
        m = re.search(r"<RestoreLockedMode Condition=\"([^\"]+)\">true</RestoreLockedMode>", s)
        self.assertIsNotNone(m)
        self.assertIn("'$(CI)'=='true'", m.group(1))
        self.assertIn("Exists(", m.group(1))

    def test_naming_table_names_every_top_level_code_folder(self):
        text = (ROOT / "DEVELOPING.md").read_text()
        self.assertIn("## Names", text)
        for name in ("p1401/", "windows/App/", "mac/Sources/", "kit/", "loader/", "tools/"):
            self.assertIn("`%s`" % name, text.split("## Names", 1)[1])


if __name__ == "__main__":
    unittest.main()
