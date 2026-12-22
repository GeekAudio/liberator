"""The Windows app's main window source as one text: MainForm.cs and its partial-class files, in the order the code
was in before the split, so tests that read the window's source see every member."""
import os

APP = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "windows", "App")
PARTS = ("MainForm.cs", "MainForm.Layout.cs", "MainForm.Updates.cs", "MainForm.Steps.cs", "MainForm.Reports.cs",
         "MainForm.Stick.cs")


def main_form():
    return "\n".join(open(os.path.join(APP, p), encoding="utf-8-sig").read() for p in PARTS)
