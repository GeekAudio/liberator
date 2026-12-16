"""FileVault is the one Setup Assistant choice this start-up path cannot survive, and the person is told so.

It encrypts the data volume, the start-up path cannot read it, and macOS 27 then does not start at all (issue 3:
"DISABLE OR ELSE MACOS WON'T BOOT").

Checked, and the reason these arms test a sentence rather than a switch: there is no way to leave that pane out from
here. Apple's only documented control is the FileVault value in an automated-enrolment Setup Assistant skip list,
which needs device management, and Apple's deployment guide says that for macOS 15.4 and later a management service
can no longer hide the pane either. (`/var/db/.SkipFDESetup` is not an Apple mechanism; it was written here once and
removed.) So the app says it where the choice is made, the lay-down says it to anyone running the steps by hand, and
finish-setup.sh refuses afterwards if it was turned on anyway.
"""
import os
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def read(*parts):
    with open(os.path.join(ROOT, *parts), encoding="utf-8") as fh:
        return fh.read()


class SaidWhereItMatters(unittest.TestCase):
    def test_the_app_says_it_when_the_step_finishes(self):
        page = read("mac", "Resources", "index.html")
        self.assertIn("leave FileVault off there", page)
        self.assertIn("does not start from a FileVault volume", page)

    def test_the_lay_down_says_it_for_a_run_by_hand(self):
        lay = read("kit", "laydown", "lay-down-27.sh")
        self.assertIn("do NOT turn FileVault on when macOS 27 asks", lay)
        # and it must NOT say it can be turned on later: the same encryption breaks the same boot whenever it happens
        self.assertNotIn("turned on later", lay)
        self.assertIn("Leave it off for as long as this machine starts macOS 27", lay)

    def test_finish_refuses_afterwards_when_it_was_turned_on(self):
        fin = read("p1401", "finish-setup.sh")
        self.assertIn("FileVault is on for", fin)
        self.assertIn("turn FileVault off in System Settings", fin)

    def test_nothing_claims_to_hide_the_pane(self):
        # the file that was tried here does not exist in macOS; a claim to disable the pane would be a lie to the user
        for parts in (("kit", "laydown", "lay-down-27.sh"), ("mac", "Resources", "index.html"),
                      ("mac", "Resources", "nullmoth-golden-gate.sh")):
            text = read(*parts)
            self.assertNotIn("SkipFDESetup", text, parts[-1])
            self.assertNotIn("FileVault is not offered", text, parts[-1])


if __name__ == "__main__":
    unittest.main()
