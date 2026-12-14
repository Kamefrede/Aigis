# Publication audit

The tree of `origin/main` at the time of the audit (81a4c30: 6,469 tracked files, not counting the `decomp` submodule; the public branch was brought up to ea37ff0 afterwards, the gate 562 bump, which changes 24 files that all stay and were re-scrubbed; the v0.2.0 sync, from the private main of 2026-12-10, adds the 36 files listed below, 128 files change in all, and every one of them was scanned and scrubbed like the rest), classified file by file for the public release. The full table is [publication-audit.tsv](publication-audit.tsv) (path, origin, class, what Izanagi's own export lists say, number and kind of private-pattern hits, evidence, action).

## Method

- **Origin.** The first commit of this repository imports Izanagi (Persona4-PC, commit `eedf6b8f75`). A file that exists at that commit (same path, or the same content under another path: `git diff -M`) is `izanagi` (changed since: `izanagi-modified`); every other file was written for Orpheus.
- **Izanagi's own classification.** Izanagi keeps `tools/public_export/{public_paths,private_paths}.txt`: the paths its public repository takes and the paths it keeps private. A path of Izanagi origin that its own lists keep private is not ours to publish.
- **Content.** Every text file is scanned for the private patterns: local paths (drive letters, home directories), host names and remote-tool names, agent and work-batch names, the maintainers' working vocabulary, evidence-store references, e-mail addresses other than the noreply author, and credentials (a secrets pattern list: token prefixes, private-key armour, `key = "..."` assignments). Binary files are listed, not scanned.
- **Third-party text.** Vendor notices (`Copyright`, SPDX lines, SDK banners) are searched in every file; `git log --follow` and the import commit give the origin of the rest. The decompilation, which carries the RenderWare, CRI and Sony headers, is a separate repository (`decomp/`, public: Megami-Decomps/p3fes-decomp) and is not part of this tree.
- **Retail data.** No retail binary is tracked: the only binary files are 19 PNG images of Izanagi's Persona 4 mods (parked layers). The address and signature tables (`config/retail_fnptr_*.txt`, `tools/p3/data/*.tsv`, `docs/platform/crt_callers.tsv`) hold addresses, sizes and names only; the one hash that appears (`config/retail_fnptr_words.txt`) is the SHA-256 of the user's executable.

## Classes

| Class | Meaning | Files |
|---|---|---|
| (a) ours | written for Orpheus (tools, config, docs, the P3 build, the P3 platform code) | 535 |
| (b) Izanagi code | imported from Izanagi (MIT, Copyright Izanagi contributors): the platform layer, headers, tools, docs, and the whole of `parked/p4/` | 4388 |
| (b) other third-party | miniz, Luau, LodePNG, yxml, cgltf, bcdec; patches against PCSX2 (GPL); the translations of newlib, fdlibm, dlmalloc, libgcc; code derived from sky2hook | 367 |
| (b) reconstruction | functions of the retail game and its middleware reconstructed from the retail code: `overrides/`, `src/cri/`, `src/platform/rw_*.c` (the same kind of text as the decompilation) | 657 |
| (c) internal, whole file | Izanagi's own infrastructure that its export lists keep private (land queue, host policy, budgets, PCSX2 trace tooling, the export itself, notes) | 522 |
| | **total** | **6469** |

Class (c) also describes **content** inside files that are otherwise ours or Izanagi's: 211 of the files that stay in the public tree contain at least one private pattern (counted before the scrub; 770 files in all, including the ones removed). 4872 files are removed from the public tree (below); the rest is scrubbed.

## By directory

`rm` = removed from the public tree, `hit` = files with a private pattern (before the scrub).

| Directory | files | (a) | (b) Izanagi | (b) third-party | (b) reconstr. | (c) | hit | rm |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| `(root)` | 12 | 1 | 11 |  |  |  | 6 |  |
| `LICENSES/` | 3 |  |  | 3 |  |  |  | 2 |
| `ci/` | 6 |  | 6 |  |  |  | 5 | 5 |
| `ci/android` | 5 |  | 5 |  |  |  | 1 | 5 |
| `ci/hcavp9` | 4 |  | 4 |  |  |  | 2 | 4 |
| `ci/ios` | 8 |  | 8 |  |  |  |  | 8 |
| `ci/macos` | 2 |  | 2 |  |  |  |  | 2 |
| `ci/win32` | 1 |  | 1 |  |  |  |  |  |
| `ci/zig` | 2 |  | 2 |  |  |  | 1 | 2 |
| `cmake/` | 7 | 1 | 6 |  |  |  |  | 3 |
| `cmake/p3` | 10 | 10 |  |  |  |  | 1 |  |
| `cmake/zig` | 6 |  | 6 |  |  |  |  | 6 |
| `config/` | 47 | 24 | 23 |  |  |  | 9 |  |
| `config/rwclean` | 3 |  | 3 |  |  |  |  |  |
| `docs/` | 22 |  | 13 |  |  | 9 | 10 | 9 |
| `docs/p3` | 23 | 23 |  |  |  |  | 16 |  |
| `docs/platform` | 23 |  | 23 |  |  |  | 8 |  |
| `include/` | 188 | 5 | 183 |  |  |  | 6 | 125 |
| `overrides/` | 592 |  |  |  | 592 |  | 13 |  |
| `parked/p4/(files)` | 3 |  | 3 |  |  |  | 2 | 3 |
| `parked/p4/android` | 21 |  | 21 |  |  |  | 3 | 21 |
| `parked/p4/cmake` | 63 |  | 63 |  |  |  | 2 | 63 |
| `parked/p4/config` | 45 |  | 45 |  |  |  | 13 | 45 |
| `parked/p4/docs` | 422 |  | 422 |  |  |  | 163 | 422 |
| `parked/p4/drafts` | 434 |  | 434 |  |  |  |  | 434 |
| `parked/p4/examples` | 5 |  | 5 |  |  |  |  | 5 |
| `parked/p4/include` | 180 |  | 180 |  |  |  | 25 | 180 |
| `parked/p4/luau-zig` | 216 |  | 216 |  |  |  | 5 | 216 |
| `parked/p4/mods` | 41 |  | 41 |  |  |  |  | 41 |
| `parked/p4/overrides` | 714 |  | 714 |  |  |  | 21 | 714 |
| `parked/p4/overrides-failed` | 94 |  | 94 |  |  |  |  | 94 |
| `parked/p4/packaging` | 11 |  | 11 |  |  |  | 1 | 11 |
| `parked/p4/src` | 407 |  | 407 |  |  |  | 35 | 407 |
| `parked/p4/tests` | 1083 |  | 1083 |  |  |  | 152 | 1083 |
| `parked/p4/tools` | 34 |  | 34 |  |  |  | 4 | 34 |
| `parked/p4/zigbuild` | 13 |  | 13 |  |  |  | 1 | 13 |
| `src/` | 4 |  | 4 |  |  |  |  |  |
| `src/cri` | 50 |  |  |  | 50 |  | 6 |  |
| `src/movie` | 11 |  | 11 |  |  |  |  |  |
| `src/platform` | 140 | 9 | 107 | 9 | 15 |  | 8 |  |
| `src/render` | 48 | 7 | 35 | 6 |  |  | 6 |  |
| `src/rwclean` | 7 |  | 7 |  |  |  |  |  |
| `src/viewer` | 2 |  | 2 |  |  |  |  |  |
| `third_party/` | 1 |  | 1 |  |  |  | 1 |  |
| `third_party/bcdec` | 1 |  |  | 1 |  |  |  | 1 |
| `third_party/cgltf` | 1 |  |  | 1 |  |  |  | 1 |
| `third_party/licenses` | 18 |  |  | 18 |  |  | 3 | 7 |
| `third_party/lodepng` | 2 |  |  | 2 |  |  |  | 2 |
| `third_party/luau` | 308 |  |  | 308 |  |  | 14 | 308 |
| `third_party/luau_patches` | 1 |  |  | 1 |  |  |  | 1 |
| `third_party/miniz` | 9 |  |  | 9 |  |  | 2 |  |
| `third_party/yxml` | 2 |  |  | 2 |  |  |  | 2 |
| `tools/` | 275 | 8 | 75 | 2 |  | 190 | 82 | 230 |
| `tools/android_bin` | 2 |  | 2 |  |  |  |  | 2 |
| `tools/colab` | 14 |  |  |  |  | 14 | 8 | 14 |
| `tools/golden` | 4 |  | 4 |  |  |  | 1 | 4 |
| `tools/luau` | 1 |  | 1 |  |  |  |  | 1 |
| `tools/mips2c` | 7 | 6 | 1 |  |  |  |  |  |
| `tools/mipsdiff` | 27 |  | 17 |  |  | 10 | 4 | 10 |
| `tools/models` | 7 |  | 7 |  |  |  |  | 7 |
| `tools/p3` | 440 | 440 |  |  |  |  | 107 |  |
| `tools/pcsx2_trace` | 274 |  |  | 5 |  | 269 | 13 | 274 |
| `tools/physsplit` | 3 |  | 3 |  |  |  |  | 3 |
| `tools/port64` | 12 | 1 | 11 |  |  |  | 3 |  |
| `tools/public_export` | 15 |  |  |  |  | 15 | 7 | 15 |
| `tools/retail_refs_walks` | 4 |  |  |  |  | 4 |  | 4 |
| `tools/systems` | 28 |  | 17 |  |  | 11 |  | 28 |
| `tools/ui_art` | 1 |  | 1 |  |  |  |  | 1 |

## Class (b): third-party text, the action for each

### Vendor SDK text (RenderWare, CRI, Sony)

None in this tree. The SDK headers and sources the project compiles against are in the decompilation (`decomp/`, already published as a reviewed tree). What this tree holds of those middleware libraries is reconstructed code (`src/cri/`, `src/platform/rw_*.c`, `src/platform/cri_asm_callees.c`, `overrides/`), plus Izanagi's clean-room RenderWare math layer (`src/rwclean/`, MIT; its sources say they were written from behaviour, never from the SDK).

### Other third-party code

| Path | What | Action |
|---|---|---|
| `src/platform/ee_decimal.c` | translation of the retail newlib decimal conversion (AT&T notice) | keep with the notice |
| `src/platform/ee_dlibm.c` | translation of the retail libm (fdlibm: Sun Microsystems notice in the header) | keep with the notice and third_party/licenses/fdlibm-Sun.txt |
| `src/platform/ee_dtoa.c` | translation of the retail newlib dtoa (AT&T notice) | keep with the notice |
| `src/platform/ee_heap.c` | translation of the retail newlib allocator (dlmalloc, public domain) | keep |
| `src/platform/ee_libm.c` | translation of the retail libm (fdlibm: Copyright Sun Microsystems; notice kept in the header) | keep with the notice and third_party/licenses/fdlibm-Sun.txt |
| `src/platform/ee_printf.c` | translation of the retail newlib printf (UC Berkeley BSD notice in the header) | keep with the notice and third_party/licenses/newlib-BSD.txt |
| `src/platform/ee_scanf.c` | translation of the retail newlib scanf (UC Berkeley BSD notice) | keep with the notice |
| `src/platform/ee_strtod.c` | translation of the retail newlib strtod (AT&T notice) | keep with the notice |
| `src/platform/ps2_fpbit.c` | translation of the retail soft-float cores (GCC libgcc fp-bit.c, GPL with the runtime exception) | keep, described like the other reconstructions (maintainers' decision) |
| `src/render/p4gl_atomic.c` | parts derived from sky2hook (tge-was-taken), reused with the author's permission | keep with credit; the author's permission is recorded; scrub agent-id=2,agent-name=2 |
| `src/render/p4gl_im3d.c` | derived from sky2hook (tge-was-taken), reused with permission | keep with credit; the author's permission is recorded |
| `src/render/p4gl_mdleffect.c` | address list read from sky2hook (tge-was-taken) | keep with credit |
| `src/render/p4gl_ptank.c` | derived from sky2hook (tge-was-taken), reused with permission | keep with credit; the author's permission is recorded |
| `src/render/p4gl_raster.c` | parts derived from sky2hook (tge-was-taken), reused with permission | keep with credit; the author's permission is recorded; scrub lane-word=6,owner-word=1 |
| `src/render/p4gl_state.c` | parts derived from sky2hook (tge-was-taken), reused with permission | keep with credit; the author's permission is recorded |
| `third_party/bcdec/bcdec.h` | bcdec, MIT | remove: not built by Orpheus |
| `third_party/cgltf/cgltf.h` | cgltf, MIT (bundled jsmn) | remove: not built by Orpheus |
| `third_party/lodepng/lodepng.c` | LodePNG, Zlib | remove: not built by Orpheus |
| `third_party/lodepng/lodepng.h` | LodePNG, Zlib | remove: not built by Orpheus |
| `third_party/luau/**` (308 files) | Luau 0.744, MIT (Roblox; inherited Lua notices) | remove: not built by Orpheus (Persona 4 mod host) |
| `third_party/luau_patches/0001-analysis-cstdlib.patch` | patches to Luau (MIT) | remove: not built by Orpheus |
| `third_party/miniz/LICENSE` | miniz 3.0.2, MIT (RAD Game Tools, Valve, Rich Geldreich) | keep: licence text kept in third_party/miniz/LICENSE |
| `third_party/miniz/miniz.c` | miniz 3.0.2, MIT (RAD Game Tools, Valve, Rich Geldreich) | keep: licence text kept in third_party/miniz/LICENSE |
| `third_party/miniz/miniz.h` | miniz 3.0.2, MIT (RAD Game Tools, Valve, Rich Geldreich) | keep: licence text kept in third_party/miniz/LICENSE; scrub email=1 |
| `third_party/miniz/miniz_common.h` | miniz 3.0.2, MIT (RAD Game Tools, Valve, Rich Geldreich) | keep: licence text kept in third_party/miniz/LICENSE |
| `third_party/miniz/miniz_export.h` | miniz 3.0.2, MIT (RAD Game Tools, Valve, Rich Geldreich) | keep: licence text kept in third_party/miniz/LICENSE |
| `third_party/miniz/miniz_tdef.c` | miniz 3.0.2, MIT (RAD Game Tools, Valve, Rich Geldreich) | keep: licence text kept in third_party/miniz/LICENSE; scrub email=2 |
| `third_party/miniz/miniz_tdef.h` | miniz 3.0.2, MIT (RAD Game Tools, Valve, Rich Geldreich) | keep: licence text kept in third_party/miniz/LICENSE |
| `third_party/miniz/miniz_tinfl.c` | miniz 3.0.2, MIT (RAD Game Tools, Valve, Rich Geldreich) | keep: licence text kept in third_party/miniz/LICENSE |
| `third_party/miniz/miniz_tinfl.h` | miniz 3.0.2, MIT (RAD Game Tools, Valve, Rich Geldreich) | keep: licence text kept in third_party/miniz/LICENSE |
| `third_party/yxml/yxml.c` | yxml, MIT | remove: not built by Orpheus |
| `third_party/yxml/yxml.h` | yxml, MIT | remove: not built by Orpheus |
| `tools/mips2c.py` | generator template that embeds the fdlibm notice | keep |
| `tools/mips2c_double.py` | generator template that embeds the fdlibm notice | keep |
| `tools/pcsx2_trace/hook/patches/0001-queue-gs-dump.patch` | patches against PCSX2 (GPL-3.0-or-later; hunks carry its source text) | remove: GPL-derived text, and the hook is not published |
| `tools/pcsx2_trace/hook/patches/0002-regs-vu0.patch` | patches against PCSX2 (GPL-3.0-or-later; hunks carry its source text) | remove: GPL-derived text, and the hook is not published |
| `tools/pcsx2_trace/hook/patches/0003-disc-probe.patch` | patches against PCSX2 (GPL-3.0-or-later; hunks carry its source text) | remove: GPL-derived text, and the hook is not published |
| `tools/pcsx2_trace/hook/patches/0004-cpu-owned-save-queue.patch` | patches against PCSX2 (GPL-3.0-or-later; hunks carry its source text) | remove: GPL-derived text, and the hook is not published |
| `tools/pcsx2_trace/hook/patches/0005-windows-native.patch` | patches against PCSX2 (GPL-3.0-or-later; hunks carry its source text) | remove: GPL-derived text, and the hook is not published |

`third_party/licenses/` (18 files) and `LICENSES/` (3 files) are licence texts. Texts of components that stay are kept; the rest go with their component.

### Izanagi (Persona 4) code

4388 files. Izanagi's repository is MIT-licensed (`LICENSE`, "Copyright (c) 2026 Izanagi contributors"), so the code may be republished with its copyright notice. Three groups:

- **Kept with credit** (the platform layer `src/`, `include/p4pc/`, the shared build tools, `docs/platform/`, `cmake/`): copyright notice and MIT text stay with the tree; README and THIRD-PARTY credit Izanagi.
- **`src/rwclean/`, `config/rwclean/`** (Izanagi's RenderWare clean layer, pinned): MIT, kept with its SPDX line and the MIT text and copyright.
- **Removed**: `parked/p4/` (3,786 files: the Persona 4 layers the port parked: mods, Golden mode, battle simulator, lockstep, harnesses, Persona 4 overrides, drafts and test corpus) and the Persona 4 product tooling that no Persona 3 build step or document uses. 479 of the files under `parked/p4/` (the unreviewed machine decompilations in `drafts/`, land-queue and host-policy tests) are ones Izanagi itself does not publish. They remain in Izanagi's repository and in this project's private history.

### GPL-derived text

- `tools/pcsx2_trace/hook/patches/*.patch` (5 files): patches against PCSX2 (GPL-3.0-or-later; the hunks carry its source text). **Removed**, with the rest of `tools/pcsx2_trace/` (Izanagi's private trace tooling and walk scripts, 274 files). The retail-oracle documents (`docs/p3/ORACLE.md`) say that the oracle needs a PCSX2 build with Izanagi's hook, which this repository does not contain.
- Atlus-Script-Tools: no occurrence in the tree (searched: `Atlus-Script-Tools`, `flowscript`, `AtlusScript`).
- `src/platform/ps2_fpbit.c` is a translation of the retail executable's soft-float routines, which come from GCC's `libgcc` (`fp-bit.c`, GPL with the runtime library exception). It is reconstructed from the retail code, not copied from GCC; the maintainers confirmed that it stays as it is and is described like the other reconstructions.

### Needs credit or permission, kept

- `src/render/p4gl_{atomic,im3d,ptank,raster,state,mdleffect}.c`: parts derived from sky2hook (tge-was-taken), "reused with the author's permission" (`third_party/licenses/sky2hook-permission.txt`). The author granted the permission in a comment on issue #2 of Raikaru/Persona4-Decompilation (2026-10-17: "In regards to licensing sky2hook, feel free to reuse parts of it."); the maintainers confirmed that it stands. Kept with the credit and the recorded permission.
- `src/platform/ee_libm.c`, `ee_dlibm.c`, `ee_printf.c`, `ee_scanf.c`, `ee_strtod.c`, `ee_dtoa.c`, `ee_decimal.c`, `ee_heap.c`: translations of the retail executable's newlib and fdlibm code. The BSD, AT&T and Sun notices of the originals stay in the file headers, and their texts in `third_party/licenses/`.
- `src/platform/memcard/import_*.c`: format references to Ross Ridge's mymc (cited by URL in the headers; no mymc code copied).

### Reconstructions of retail code

`overrides/` (592 files), `src/cri/` (50), `src/platform/rw_*.c`, `cri_asm_callees.c` (15): functions decompiled or translated from the retail game and its middleware. Izanagi's NOTICE grants no licence for such code ("not theirs to license"). Orpheus's own code is MIT (maintainers' decision); these files are not licensed by the project (NOTICE).

### Retail data

None (see Method). `.gitignore` excludes disc images, the executable, memory-card files, save-state and key material.

## Class (c): private and internal content

### Whole files, removed

522 files that Izanagi's own export lists keep private: the land queue and its runners and policy (`tools/land_*`, `tools/lane_*`, `tools/nightly_*`, `tools/local_*`, `tools/lockstep*`, backups, budgets and host reservation), the PCSX2 trace tooling (`tools/pcsx2_trace/`), the export machinery (`tools/public_export/`, which lists internal work-batch names), Colab and walk scripts, and nine internal notes in `docs/` (`asm_worklist*.md`, `decomp_followups.md`, `prototype_audit.md`, `retail_refs.md`, `retail_untaken_paths.md`, `sif_rpc.md`, `unknown_address_stubs.md`, `skygl_scenes.json`). All other removals are listed in the table above (`rm` column) and per file in the TSV.

### Content in the files that stay, scrubbed

| Pattern class | hits | files |
|---|---:|---:|
| host | 732 | 51 |
| evidence-ref | 685 | 59 |
| remote-tool | 460 | 62 |
| path-drive | 437 | 62 |
| agent-id | 376 | 52 |
| agent-name | 323 | 65 |
| path-posix | 259 | 28 |
| owner-word | 122 | 49 |
| lane-word | 47 | 22 |
| agent-orpheus-lane | 41 | 15 |
| user | 34 | 22 |
| email | 9 | 6 |

`host` and `remote-tool` hits are the maintainers' remote build and run scripts and the documents about them; `path-*` and `evidence-ref` are local paths and run-record references in documents and tool defaults; `agent-*` and `lane-word` are work-batch names and orchestration wording in documents, comments and config reasons.

## What the scrub does

1. **Remove** the files above in one commit each (Izanagi's Persona 4 layers; Izanagi-internal tooling and notes; unused vendored libraries and CI recipes; GPL patches).
2. **Documents and comments**: local paths become placeholders (`<repo>`, `<work>`, `<evidence>`), work-batch and agent names become neutral wording or disappear, internal orchestration (parent and worker, hosts, pool logistics) is dropped; technical content stays.
3. **Tools** that hard-code hosts or local paths read them from environment variables with generic defaults; the remote build and run scripts are documented as maintainer tools.
4. **Links**: the 51 broken local links found by `tools/check_doc_links.py` are repaired.
5. **User-facing files**: README, BUILDING, THIRD-PARTY, NOTICE, `LICENSES/`, the MIT `LICENSE` of Orpheus's own code.

The result of the scrub is measured at the end of this file.

## Result

| | before | after |
|---|---:|---:|
| tracked files (without the `decomp` submodule) | 6,469 | 1,602 |
| (a) written for Orpheus | 535 | 535 (+ the user-facing files and this audit) |
| (b) Izanagi code | 4,388 | 364 |
| (b) other third-party | 367 | 39 (miniz 9, licence texts, translations that carry notices, sky2hook-derived renderer files) |
| (b) reconstructions of retail code | 657 | 657 |
| (c) Izanagi-internal, whole file | 522 | 0 |
| files with a private pattern | 770 (211 in files that stay) | 0 |

4,874 files left the tree: `parked/p4/` (3,786), Izanagi-internal tooling and notes (527, with the five GPL patches against PCSX2), the vendored libraries Orpheus does not
build (323) and Persona 4 product CI recipes, cmake modules and tools that no Persona 3 build step uses (238). Nothing that a Persona 3 build step or a documented tool reads
was removed: the build of the removal commit, of the scrub commit and of the original tree are the same executable (Linux i386, identical SHA-256).

The private-pattern scan (the categories above: drive and home paths, host names, agent and work-batch names, the maintainers' working vocabulary, evidence-store references, e-mail
addresses, credentials) finds nothing in the files of this tree except author e-mail addresses inside third-party licence texts and miniz headers, and symbol versions
such as `stdout@GLIBC_2.0` that look like addresses. The 51 broken local documentation links are repaired (`python tools/check_doc_links.py`: 0 broken).

## Added after the first import

Files added to the public tree after the audit above (their rows are at the end of [publication-audit.tsv](publication-audit.tsv)): `docs/QUICKSTART.txt`, `docs/RELEASING.md` and `tools/p3/release/package.sh`
(written for Orpheus, for the release packages); `ci/ffmpeg-7.1.1-hca-window-alignment.patch`, which the first import had removed by mistake although `ci/win32/build_deps.sh` and `ci/Dockerfile` need it (an FFmpeg
patch under the LGPL, stated in its header); and `third_party/izanagi-rwclean/`, the 19 files of Izanagi's clean RenderWare layer that `config/rwclean_pin.txt` pins, copied unchanged (MIT, Izanagi contributors), because the Izanagi
commit they come from is not in the public Izanagi history. None contains a private pattern; the scan of the tree after these additions finds only the two e-mail-shaped false positives.

## Added by the v0.2.0 sync (2026-12-10)

36 files are new in the public tree since the first import's audit; all are MIT (Orpheus's own work or derived from Izanagi, Copyright Izanagi contributors), none holds retail data, and each has a row in [publication-audit.tsv](publication-audit.tsv):

- **the Android app and its build:** `android/` (the Gradle project and the Java of the launcher, activity, touch pad and log export: adapted from Izanagi's Android app), `tools/p3/android_{apk.sh,sign.py,run.py,matrix.py,compare.py}`, `config/port64android_census.txt`, `docs/platform/android.md`;
  with `ci/android/Dockerfile` and `ci/android/build_deps.sh` (Izanagi's, used unchanged by the APK build) restored to the tree. The signing key is never in the repository.
- **the experimental 60 Hz field mode:** `src/platform/dt.c`, `include/p4pc/dt.h`, `tools/p3/dt_{hitch,scan,smallint,trans}.py`, the `tools/p3/routes/fps-*.route` scripts and `docs/p3/FRAMERATE.md`. The structure follows Izanagi's delta-time design for Persona 4; the code is new.

## Added by the v0.3.0 sync (2026-12-10)

36 files have a row since this sync (30 are new in the public tree, six were missing from the earlier sync's rows); all are MIT (Orpheus's own work, or derived from Izanagi, Copyright Izanagi contributors), except `overrides/00155830.c`, a reconstruction of retail code like the rest of `overrides/` (NOTICE), and none holds retail data:

- **the in-game settings menu:** `src/platform/config/p4settings.c` (adapted from Izanagi's settings model: the registry, the binding capture and the video queue; the list, the views and the bridge to Persona 3's Config screen are new), `include/p4pc/cfgmenu.h`, `overrides/00155830.c` (the decomp's Config draw function with the PC rows' drawing) and the `tools/p3/routes/cfg-*.route` scripts.
- **the 16:9 widescreen:** `config/widescreen_sites.tsv`, `src/platform/config/p3_widescreen.c`, `include/p4pc/p3_widescreen.h`, `tools/p3/p3_widescreen.py`, `docs/p3/WIDESCREEN.md`, `docs/p3/WIDESCREEN-ROWS.tsv`, `tools/p3/oracle/{ws_pnach,shotcmp}.py` and the `tools/p3/routes/widescreen-*.route` scripts. The layout follows the community PCSX2 widescreen patch for the US disc as a **specification only** (nemesis2000, devina, CeruleansBlue, Arapapa, The Calculator, Alexankitty; THIRD_PARTY.md): none of its code is copied and the patch file is not stored here.
- **older gaps:** `recomplauncher.json`, `docs/p3/README.md`, `tools/p3/remote/hosts.example.sh` and the three licence texts under `LICENSES/` that the earlier sync's rows missed.

## Added by the v0.3.1 sync (2026-12-11)

Seven files have a row since this sync (new in the public tree; all Orpheus's own work, MIT): `src/platform/config/p4elf_cache.{c,h}` (the boot executable's cache, keyed by name and SHA-256), `tools/p3/tests/p4iso_cache{.sh,_test.c}` and
`tools/p3/tests/p4update_managed{.sh,_test.c}` (their tests; the `.sh` runners take the build host from `ORPHEUS_BUILD_HOST`), `config/port_symbols_named_statics.txt` (the statics the decomp's symbol lists name, gate 584). `docs/decomp_followups.md` stays removed
(its row above). The `decomp` pin moved to a commit of github.com/Megami-Decomps/p3fes-decomp (readability renames only). No new third-party code and no new licence text.

## Added by the v0.3.2 sync (2026-12-11)

Four files have a row since this sync (new in the public tree; all Orpheus's own work, MIT): `docs/platform/linux.md` (the Linux x86-64 build), `config/port64l_census.txt` (its rule-count baseline), `tools/p3/census_compare.py` and
`tools/p3/release/test_linux64.sh` (the linux-x64 package in clean Debian, Ubuntu, Fedora and Arch containers). The linux-x64 package ships SDL3 and the LGPL-only FFmpeg beside `p3pc`, built by `ci/win32/build_deps.sh` from the same sources as the Windows DLLs
(THIRD_PARTY.md names them); no new third-party code and no new licence text. The `decomp` pin did not move.

## Added by the v0.3.3 sync (2026-12-13)

Eighteen files have a row since this sync (new in the public tree; all Orpheus's own work, MIT): the public CI (`.github/workflows/ci.yml`, the Build checks of pushes and pull requests to `main`, and `.github/actions/build/{action.yml,build.sh,run.sh,test.sh}`; the tag-triggered release workflow of the working branch is held back until the releases move to it), the disc image check (`src/platform/files/disc_check.{c,h}`, `src/platform/android/disc_check_jni.c`, `docs/platform/disc_check.md`, `tools/p3/tests/disc_check{.sh,_test.c}`, `tools/p3/tests/disc_start.sh`: synthetic images only, no game data), the GL submission trace (`src/render/p4gl_trace.h`, `docs/p3/GL-TRACE.md`, `tools/p3/tests/skin_dirty_test.c`) and three input scripts of the 60 Hz field mode (`tools/p3/routes/fps-{dorm,npc,tart}.route`). No new third-party code and no new licence text. The `decomp` pin moved to a commit of github.com/Megami-Decomps/p3fes-decomp (gate 612: readability renames only).

## Added by the v0.3.4 sync (2026-12-14)

Nine files have a row since this sync (new in the public tree): the port's own Android audio output and its simulated-device test, taken from Izanagi (MIT, the project Orpheus started from: `src/platform/sound/p4snd_aaudio.h`, `tools/p3/test/aaudio_output_test.c`), and Orpheus's own work (MIT): the 16 KiB alignment check of the APK (`tools/p3/check_elf_align.py`), the save importer's inflate test (`tools/p3/tests/cbs_import_test.c`), the FFmpeg comparison harness of the movie player (`tools/p3/test/movie_hash.c`: it reads the user's own movie files and ships none), the build queue of the maintainers' remote tools (`tools/p3/remote/rqueue.sh`, `rgate-load.sh`, `tools/p3/tests/rqueue_test.sh`) and `docs/p3/ZIG.md` (the Zig toolchain is removed). Third-party changes: FFmpeg 7.1.1 -> 7.1.6 (not vendored; the hca and vp9 decoders are no longer built; the patch is renamed `ci/ffmpeg-7.1-hca-window-alignment.patch`), SDL 3.2.12 for Android (not vendored), and in the vendored miniz upstream's guard against a zero code length (CVE-2018-12913). The working branch's LodePNG update and its test are not part of the public tree (LodePNG is not built by Orpheus). No new licence text. The `decomp` pin is unchanged.
