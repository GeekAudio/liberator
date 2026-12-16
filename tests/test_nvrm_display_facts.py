"""The start report's "NVIDIA display" line: what the card says about its screens, read from the registry keys the
driver publishes. The function is cut from the script and fed registry listings; nothing else runs."""
import os, re, subprocess, unittest
HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "..", "kit", "system", "bringup", "start-report.sh")

def facts(listing):
    body = open(SRC).read()
    m = re.search(r"^nvrm_display_facts\(\) \{.*?^\}", body, re.S | re.M)
    assert m, "function not found"
    r = subprocess.run(["/bin/bash", "-c", m.group(0) + "\nnvrm_display_facts"], input=listing, capture_output=True, text=True)
    assert r.returncode == 0, r.stderr
    return r.stdout.strip()

NVRM = '"nvrm-claimed" = Yes\n"nvrm-bar1-placed" = Yes\n"nvrm-bar1-mb" = 8192\n"nvrm-autogo" = "go(2) failed"\n'
FB_PANEL_ELSEWHERE = ('"connected-displays" = 0\n"nvrm-fb-displays" = "4 heads, 4 connectors, 4 handles, 0 connected: #0 empty t3 e0; #1 empty t0 e0"\n')
FB_APERTURE_FAIL = ('"connected-displays" = 1\n"nvrm-fb-displays" = "4 heads, 4 connectors, 4 handles, 1 connected: #0 connected internal t3 e256"\n'
                    '"nvrm-fb-aperture" = "NONE after 9 retry round(s); refusals kernelPhys: kernel write did not read back (wrote c0de1111 c0de2222 read ffffffff ffffffff)"\n')

class T(unittest.TestCase):
    def test_panel_on_the_other_chip_reads_zero_connected_and_no_aperture_line(self):
        s = facts(NVRM + FB_PANEL_ELSEWHERE)
        self.assertIn("connected-displays=0", s); self.assertIn("0 connected", s); self.assertNotIn("aperture:", s)
    def test_internal_panel_found_but_aperture_refused_names_the_readback(self):
        s = facts(NVRM + FB_APERTURE_FAIL)
        self.assertIn("#0 connected internal", s); self.assertIn("read ffffffff ffffffff", s); self.assertIn("bar1 MB=8192", s)
    def test_negative_an_old_driver_publishes_nothing_and_the_line_is_empty(self):
        self.assertEqual(facts('"IOClass" = "NVRM"\n'), "")
if __name__ == "__main__":
    unittest.main(verbosity=2)
