"""`python tools/p3/orpheus_mods ...` (a checkout) or `python orpheus-mods.pyz ...` (the bundled tool): see cli.py."""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import cli  # noqa: E402

sys.exit(cli.main())
