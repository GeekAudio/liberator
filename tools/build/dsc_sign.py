#!/usr/bin/env python3
"""Command line for p1401/dsc_sign.py (the signer lives there because the app's install step uses it).

    python3 tools/build/dsc_sign.py sign <cache>      replace the signature of <cache> in place
    python3 tools/build/dsc_sign.py check <cache>     say whether the signature equals the recomputed one
"""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
from p1401.dsc_sign import *  # noqa: E402,F401,F403
from p1401.dsc_sign import main  # noqa: E402

if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
