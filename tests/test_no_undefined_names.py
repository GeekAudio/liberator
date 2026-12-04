"""Every name a p1401 function reads is defined somewhere it can see: in the function, an enclosing function, the module
or builtins. A name used in one function but bound only inside another (engine._finish_efi read build()'s apple_dir and
notices_27, so every macOS 27 build would stop with a NameError) fails here."""
import builtins
import os
import symtable
import unittest

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PKG = os.path.join(HERE, "p1401")


def undefined(source, name):
    top = symtable.symtable(source, name, "exec")
    module_names = {s.get_name() for s in top.get_symbols() if s.is_assigned() or s.is_imported()}
    known = module_names | set(dir(builtins)) | {"__file__", "__name__", "__doc__", "__spec__", "__builtins__"}
    out = []

    def walk(t):
        for child in t.get_children():
            if child.get_type() == "function":
                for s in child.get_symbols():
                    if s.is_global() and s.is_referenced() and s.get_name() not in known:
                        out.append(f"{child.get_name()}:{s.get_name()}")
            walk(child)
    walk(top)
    return out


class NoUndefinedNames(unittest.TestCase):
    def test_no_p1401_function_reads_a_name_nothing_defines(self):
        bad = []
        for n in sorted(os.listdir(PKG)):
            if n.endswith(".py"):
                path = os.path.join(PKG, n)
                bad += [f"{n}:{x}" for x in undefined(open(path, encoding="utf-8").read(), path)]
        self.assertEqual(bad, [])

    def test_a_name_bound_only_in_another_function_is_caught(self):
        src = "def build():\n    apple_dir = 1\n    finish()\n\ndef finish():\n    return apple_dir\n"
        self.assertEqual(undefined(src, "x.py"), ["finish:apple_dir"])


if __name__ == "__main__":
    unittest.main()
