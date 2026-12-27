#!/usr/bin/env python3
"""Compare the actions of a fight on the port with those on the PS2 original, from logs of companion-tactics.route.

    companion-tactics.py PORT_LOG ORIGINAL_LOG [PORT_LOG ORIGINAL_LOG ...]

A log is what a run of a route with `actlog 1` wrote: orpheus.log of the port (tools/p3vita/run-linux.sh), the output of tools/p3vita/pcsx2/play.py.
One line a pair: the number of equal actions from the start, of actions on each side, `same` or `differs`, and the first line of each side that differs.
Exit code 1 when a pair differs or has no actions.
"""
import re
import sys
from itertools import zip_longest

ACTION = re.compile(r"\[input_script\] act (.*)")


def actions(path):
    with open(path, errors="replace") as lines:
        return [found[1] for found in map(ACTION.search, lines) if found]


def main(paths):
    if not paths or len(paths) % 2:
        sys.exit(__doc__)
    differs = False
    for port_path, original_path in zip(paths[::2], paths[1::2]):
        port, original = actions(port_path), actions(original_path)
        equal = next((i for i, (a, b) in enumerate(zip_longest(port, original)) if a != b), len(port))
        same = bool(port) and port == original
        differs |= not same
        print(f"{'same' if same else 'differs'}\t{equal} equal\t{len(port)} port\t{len(original)} original\t{port_path}")
        if not same:
            for side, lines in (("port", port), ("original", original)):
                print(f"  {side}: {lines[equal] if equal < len(lines) else '(no more actions)'}")
    return differs


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
