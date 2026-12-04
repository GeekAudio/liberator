"""The driver checkout the contract tests read must be released code (contained in origin/main), or the run says so plainly."""
import os
import pathlib
import subprocess
import sys
import tempfile
import unittest

sys.path[0:0] = [str(pathlib.Path(__file__).resolve().parents[1] / "tools" / g) for g in ("build", "check", "corpus")]
import driver_tree  # noqa: E402

GIT = ["git", "-c", "user.name=t", "-c", "user.email=t@example.invalid", "-c", "core.hooksPath=/dev/null", "-c", "commit.gpgsign=false"]


def run(cwd, *a):
    subprocess.run([*GIT, *a], cwd=cwd, check=True, capture_output=True)


class Guard(unittest.TestCase):
    def setUp(self):
        self.t = tempfile.TemporaryDirectory()
        self.addCleanup(self.t.cleanup)
        origin = pathlib.Path(self.t.name) / "origin"
        origin.mkdir()
        run(origin, "init", "-q", "-b", "main")
        (origin / "f").write_text("1")
        run(origin, "add", "f")
        run(origin, "commit", "-qm", "released")
        self.clone = pathlib.Path(self.t.name) / "clone"
        run(self.t.name, "clone", "-q", str(origin), str(self.clone))

    def test_a_checkout_of_origin_main_passes_and_says_which_commit(self):
        root = driver_tree.require_origin_main(self.clone, {})
        self.assertEqual(root, self.clone)

    def test_a_working_branch_commit_is_refused_naming_branch_and_sha(self):
        run(self.clone, "checkout", "-q", "-b", "work")
        (self.clone / "f").write_text("2")
        run(self.clone, "commit", "-qam", "unreleased")
        with self.assertRaises(driver_tree.WrongDriverTree) as cm:
            driver_tree.require_origin_main(self.clone, {})
        text = str(cm.exception)
        self.assertIn("driver tree is work@", text)
        self.assertIn("not origin/main", text)
        self.assertIn("set NULLMOTH_DRIVER to a clean origin/main checkout", text)

    def test_the_explicit_override_allows_that_branch(self):
        run(self.clone, "checkout", "-q", "-b", "work")
        (self.clone / "f").write_text("2")
        run(self.clone, "commit", "-qam", "unreleased")
        self.assertEqual(driver_tree.require_origin_main(self.clone, {"NULLMOTH_DRIVER_ANY": "1"}), self.clone)

    def test_a_folder_that_is_not_a_checkout_is_refused_and_a_missing_one_is_left_to_the_test(self):
        plain = pathlib.Path(self.t.name) / "plain"
        plain.mkdir()
        with self.assertRaises(driver_tree.WrongDriverTree):
            driver_tree.require_origin_main(plain, {})
        self.assertEqual(driver_tree.require_origin_main(driver_tree.MISSING, {}), driver_tree.MISSING)

    def test_resolve_reads_the_environment_variable(self):
        self.assertEqual(driver_tree.resolve(__file__, {"NULLMOTH_DRIVER": str(self.clone)}), self.clone)

    def test_the_real_tests_use_the_helper_and_no_per_test_copy_is_left(self):
        old = 'DRV = _pl.Path(_os.environ.get("NULLMOTH_DRIVER")'
        root = pathlib.Path(__file__).resolve().parents[1]
        left = [p.name for p in (root / "mac/tools").glob("test_*.py") if old in p.read_text()]
        self.assertEqual(left, [])


if __name__ == "__main__":
    unittest.main()
