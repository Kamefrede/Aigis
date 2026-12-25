# Izanagi's RenderWare clean layer (the 19 pinned files)

These are the files of [Izanagi](https://github.com/Raikaru/Izanagi)'s clean-room RenderWare layer that `config/rwclean_pin.txt` pins, copied byte for byte, and nothing else of Izanagi:

| Path here | What |
|---|---|
| `src/rwclean/*.c`, `src/rwclean/rwc.h` | the layer's sources (the math, `plcore` error / list / memory / stream / resource / registry subsystems) |
| `src/rwclean/bind/p4.h` | the layer's data bindings for Persona 4; `tools/p3/rwclean_bind.py` turns it into Orpheus's `config/rwclean/bind/p3.h` |
| `tools/rw_clean_bind.py` | the binding tool (Orpheus's address maps go in; it writes the binding) |
| `config/rw_clean.json` | the subsystems, their units and the port sources each one retires |

Licence: MIT, Copyright (c) 2026 Izanagi contributors ([LICENSES/MIT-Izanagi.txt](../../LICENSES/MIT-Izanagi.txt); the sources carry an SPDX line).

**Why they are here.** The commit they come from (Izanagi `11f56303d0`, 2026-12-07) is not in the public history of Raikaru/Izanagi, which is a rewritten series of "Update to upstream ..." commits that has
no commit with these files (its head has a newer layer whose `p4.h` and `rw_clean.json` differ, and whose data addresses Orpheus has not mapped). A build that needed a checkout of that commit could not
be made by anyone else. CMake uses this directory when `P3_RWCLEAN_IZANAGI` is not given (`cmake/p3/064-rwclean.cmake`); a checkout of Izanagi at the pin, given as `P3_RWCLEAN_IZANAGI`, is used instead.
`python tools/p3/rwclean_bind.py check --izanagi third_party/izanagi-rwclean` verifies the files against the pin and the committed binding against the address maps (CMake runs it at every configure).
Moving the layer to a newer Izanagi commit means regenerating the pin and the binding (`tools/p3/rwclean_bind.py`).
