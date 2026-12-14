# third_party

| Path | What | Licence |
|---|---|---|
| `miniz/` | miniz 3.0.2 (deflate and inflate codecs, checksums), used by the PNG capture writer and the save importer; `miniz_tinfl.c` carries upstream's guard against a zero code length (CVE-2018-12913) | MIT, see `miniz/LICENSE` |
| `izanagi-rwclean/` | the 19 pinned files of Izanagi's RenderWare clean layer (the commit they come from is not public), see its README | MIT (Izanagi contributors), [LICENSES/MIT-Izanagi.txt](../LICENSES/MIT-Izanagi.txt) |
| `licenses/` | the licence texts of the components in [THIRD_PARTY.md](../THIRD_PARTY.md) that this repository or its builds carry | each file says |

Nothing else is vendored. SDL3 and FFmpeg are linked from the system or from the pinned builds of `ci/win32/build_deps.sh`; the Persona 4 decompilation and the Izanagi
checkout that the full build takes as inputs (BUILDING.md) are never committed here.

## sky2hook

Parts of `src/render/` follow [sky2hook](https://github.com/tge-was-taken/sky2hook) (tge-was-taken), which has no licence file; its author granted permission to reuse parts of it (see
[licenses/sky2hook-permission.txt](licenses/sky2hook-permission.txt)). Mark every file or function derived from it with a comment naming the sky2hook source file it came from,
for example `/* Derived from sky2hook src/render/fog.cpp (tge-was-taken), reused with permission; see third_party/README.md */`. The port is C: translate sky2hook's C++ rather than
vendoring it. sky2hook hooked emulated code inside PCSX2, so its addresses and struct offsets are evidence to cross-check against the decomp and the retail asm, not ground truth.
