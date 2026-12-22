"""tools/ is split into build/, check/ and corpus/. Several of those scripts only run on the Windows release runner, so the
suite cannot execute them; this test reads them instead. It fails when a script imports a tools module from another folder
without putting that folder on its path, when a script still finds the repo root as if it sat directly in tools/, or when
any file names a tools script by a path that does not exist."""
import ast
import pathlib
import re
import subprocess
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
GROUPS = ("build", "check", "corpus")
# Repo-root lookups written for a file directly in tools/: one level short for a file in tools/<group>/.
SHALLOW = ('.resolve().parents[1]', '.resolve().parent.parent', 'os.path.abspath(__file__)), "..")',
           'os.path.dirname(__file__), "..")', 'HERE, "..")', 'HERE, "..", "tests"')
TWO_UP = re.compile(r"(?<!dirname\()os\.path\.dirname\(os\.path\.dirname\(os\.path\.abspath\(__file__\)\)\)")


def modules():
    return {p.stem: g for g in GROUPS for p in (ROOT / "tools" / g).glob("*.py")}


def problems(path, text, where):
    """What is wrong with one tools/<group>/ script: cross-folder imports with no path entry, shallow root lookups."""
    own = path.parent.name
    out = []
    for node in ast.walk(ast.parse(text)):
        names = [a.name for a in node.names] if isinstance(node, ast.Import) else \
            [node.module] if isinstance(node, ast.ImportFrom) and node.module and node.level == 0 else []
        for n in names:
            g = where.get(n.split(".")[0])
            if g and g != own and f"'tools' / '{g}'" not in text and f'"tools", "{g}"' not in text and "for g in" not in text:
                out.append(f"{path.name} imports {n} from tools/{g} without that folder on its path")
    for s in SHALLOW:
        if s in text:
            out.append(f"{path.name} finds the repo root one level short: {s.strip()}")
    if TWO_UP.search(text):
        out.append(f"{path.name} finds the repo root one level short: two dirname() calls")
    return out


class ToolsLayout(unittest.TestCase):
    def test_every_script_is_in_a_group(self):
        loose = [p.name for p in (ROOT / "tools").iterdir() if p.is_file() and p.name not in ("README.md", "test-all.sh")]
        self.assertEqual(loose, [])

    def test_imports_and_root_lookups(self):
        where = modules()
        found = [m for g in GROUPS for p in sorted((ROOT / "tools" / g).glob("*.py")) for m in problems(p, p.read_text(), where)]
        self.assertEqual(found, [])

    def test_controls_fire(self):
        where = modules()
        fake = ROOT / "tools" / "check" / "x.py"
        self.assertTrue(problems(fake, "import v3_kit\n", where), "a check script importing a build module must be caught")
        self.assertFalse(problems(fake, "import sys\nsys.path.insert(0, str(repo / 'tools' / 'build'))\nimport v3_kit\n", where))
        self.assertTrue(problems(fake, "REPO = Path(__file__).resolve().parents[1]\n", where), "the old depth must be caught")
        self.assertTrue(problems(fake, "R = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))\n", where))
        self.assertFalse(problems(fake, "R = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))\n", where))

    def test_named_tool_paths_exist(self):
        files = subprocess.run(["git", "ls-files"], cwd=ROOT, capture_output=True, text=True, check=True).stdout.split()
        pat = re.compile(r"(?<![\w.-])(?<!\w/)tools/((?:build|check|corpus)/[\w.-]+)")
        missing = set()
        for f in files:
            p = ROOT / f
            if p.suffix not in (".py", ".sh", ".md", ".yml", ".cs", ".json", ".env", ".h", ".tsv") or not p.is_file():
                continue
            for m in pat.finditer(p.read_text(encoding="utf-8", errors="replace")):
                name = m.group(1).rstrip(".")
                if not (ROOT / "tools" / name).exists():
                    missing.add(f"{f}: tools/{name}")
        self.assertEqual(sorted(missing), [])


if __name__ == "__main__":
    unittest.main()
