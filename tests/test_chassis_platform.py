"""The measured chassis type decides laptop or desktop before the board-name guess does (LAP-P7)."""
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from p1401 import report  # noqa: E402


def platform(board_name, chassis, cpu="Intel(R) Xeon(R) W-2245 CPU @ 3.90GHz"):
    # a processor cpu_class() does not place, so only the chassis or the board name decides
    rep = {"Motherboard": {"Name": board_name, "Platform": "Unknown"},
           "CPU": {"Processor Name": cpu, "Manufacturer": "Intel"}}
    if chassis is not None:
        rep["Chassis"] = chassis
    notes = []
    report._field_gaps(rep, notes)
    return rep["Motherboard"]["Platform"], notes


class ChassisFirst(unittest.TestCase):
    def test_a_measured_laptop_chassis_wins_over_a_desktop_sounding_board(self):
        got, notes = platform("MSI MS-7D25", {"status": "measured", "Type": "laptop", "Chassis Types": [10]})
        self.assertEqual(got, "Laptop")
        self.assertTrue(any("chassis types [10]" in n for n in notes), notes)

    def test_a_measured_desktop_chassis_wins_over_a_laptop_word(self):
        self.assertEqual(platform("Legion Tower 7", {"status": "measured", "Type": "desktop", "Chassis Types": [3]})[0], "Desktop")

    def test_control_without_a_chassis_the_board_name_guess_still_decides(self):
        self.assertEqual(platform("Legion Tower 7", None)[0], "Laptop")

    def test_an_unavailable_or_other_chassis_falls_back_to_the_guess(self):
        self.assertEqual(platform("MSI MS-7D25", {"status": "unavailable", "reason": "x"})[0], "Desktop")
        self.assertEqual(platform("MSI MS-7D25", {"status": "measured", "Type": "all-in-one", "Chassis Types": [13]})[0], "Desktop")

    def test_a_platform_windows_already_gave_is_not_replaced(self):
        rep = {"Motherboard": {"Name": "x", "Platform": "Desktop"}, "CPU": {"Processor Name": "Intel(R) Xeon(R) W-2245", "Manufacturer": "Intel"}, "Chassis": {"status": "measured", "Type": "laptop"}}
        report._field_gaps(rep, [])
        self.assertEqual(rep["Motherboard"]["Platform"], "Desktop")


if __name__ == "__main__":
    unittest.main()
