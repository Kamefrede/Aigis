# Zig in Orpheus: none

Orpheus (the Persona 3 FES port) compiles no Zig. `CMakeLists.txt` and `cmake/p3/*` never include `cmake/zig` or enable a Zig language,
there is no `.zig` source outside `parked/`, and no target (Linux i386 / x86-64, win32 / win64, Android arm64, macOS), test or package step
calls `zig` or reads `P4_ZIG`. The compiler came with the import from Izanagi (Izanagi), whose battle simulator, Luau port and build
graph are written in Zig; in Orpheus all of that is parked (`parked/p4`).

Removed (2026-12-14; the pinned nightly 0.18.0-dev.935+ead8f5a7a had also disappeared from ziglang.org/builds, so every
image build that missed its layer cache failed):
* the Zig layers of `ci/Dockerfile`, `ci/Dockerfile.arm64` and `ci/android/Dockerfile` (and `P4_ZIG` from their environment);
* `ci/zig/fetch_zig.sh` and `ci/zig/Dockerfile.overlay`;
* the Zig download of `ci/macos/build_deps.sh` and `-DP4_ZIG` of `ci/macos/configure.sh` (the P3 CMake never read it);
* `tools/p3/tests/ee_add_inline.sh`: the AArch64 target links with the a64 image's `aarch64-linux-gnu-gcc` (static, glibc) instead of
  `zig cc` (musl); the 32-bit ARM target is dropped (Orpheus ships no 32-bit ARM build; it needed Zig's musl ARM cross compiler).

Persona 4 / Izanagi only, kept as files but **not part of Orpheus CI** (they need a Zig that Orpheus's images no longer have):
`cmake/zig/*` (the CMake Zig language and the version pin), `tools/macos_census_linux.sh` (Zig's macOS libc headers as a census
sysroot), `tools/pc_lane.py`, the `tools/zig_*.py` / `tools/local_zig_origin_rows.py` build-graph tools and the Zig entries of
`tools/public_export/public_paths.txt`, `docs/platform/battle_sim.md`, the `luau-zig` rows of `REUSE.toml` / `THIRD_PARTY.md` (that directory
exists only under `parked/p4`), and the land-runner text of `CONTRIBUTING.md` that names Zig. If a P4 subsystem written in Zig is ever
revived in Orpheus, the archives are kept by the maintainers (exact official bytes, SHA-256 equal to `cmake/zig/pin.cmake`).
