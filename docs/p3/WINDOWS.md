# Orpheus on Windows

`p3pc.exe` is the Windows build of Orpheus: the same 32-bit model as the Linux build (the guest's RAM is the PE image's own `.ps2ram` section at
`0x00100000`), compiled with llvm-mingw (`i686-w64-mingw32`, UCRT) against SDL3 and FFmpeg DLLs. It boots to the title, loads a memory card save and
walks on the NVIDIA GPU of the PC it was written on (M4 start: [status](#status)). The 64-bit x64 build ([x64](#x64)) does the same from the title to the first battle and shows no difference from the 32-bit build in the 4/18 walk.

## Running it

Unzip `p3pc-win32-<version>.zip` (`<dist>/` for the zip made here; never part of the repository) and double-click `p3pc.exe`. The first run asks for
the disc image (`Shin Megami Tensei - Persona 3 FES (USA).iso`, serial SLUS-21621, 4,594,302,976 bytes), checks it, remembers the path in
`%APPDATA%\Orpheus\Persona3FES\orpheus.ini` and extracts `SLUS_216.21` beside it. `README.txt` in the zip lists the controls (keyboard defaults and controller:
[input](../platform/input.md)); settings, saves and logs are under `%APPDATA%\Orpheus\Persona3FES\`:

| File | What |
| --- | --- |
| `orpheus.ini` | settings ([settings](../platform/settings.md)); `[game] iso` is the disc |
| `orpheus.log`, `orpheus.prev.log`, `orpheus.unclean.log` | the log of this run and the last, and of a last one that did not end by itself |
| `save\mc0\BASLUS-21621Save0\` | the memory card the game writes (a fixture tar of this folder is how the tests start from a save) |
| `shadercache\` | the GL driver's program binaries |

`P4PC_ISO` (the disc image), `P4PC_SAVE_DIR` (another card folder) and the other `P4PC_*` variables of [diagnostics](../platform/diagnostics.md) apply as on Linux.
To play a saved game from a card folder or tar of one (`./mc0/BASLUS-21621Save0/...`), unpack it into `save\`.

## Building it

Needs (all on the local machine): Git for Windows (Git Bash), MSYS2 (`pacman -S make patch diffutils mingw-w64-x86_64-nasm`: only the SDL3/FFmpeg build below uses it), CMake 3.20+, Ninja,
Python 3.12 (`python.exe`: CMake cannot start an extensionless shell wrapper or the Store alias; pass `-DP4_PYTHON=`). The compiler is **llvm-mingw 20261006**
(the Izanagi pin, clang/lld 23.1.3 with the UCRT): the `.ps2ram` placement uses lld's `/sectionlayout`. The PC's own MSYS2 clang 21 is not used.

```sh
tools/p3/win/setup.sh --p4 <P4 decomp git dir> --izanagi <Izanagi git dir>   # llvm-mingw, SDL3 3.4.22 and FFmpeg 7.1.6 DLLs, the two RenderWare inputs, under $P3W_TOOLS
tools/p3/win/build.sh                                                        # configure (first time) and build p3pc.exe and the DLLs beside it, -j2
tools/p3/win/run.sh -n t1 -t 60 --save-in <saves>/dorm-4-18-evening.save.tar   # a timed run in its own directory with its own card
tools/p3/win/package.sh                                                      # the zip
```

`setup.sh` puts everything under `$P3W_TOOLS` (default `~/p3win-tools`: `llvm-mingw/`, `p4win32/` = SDL3 + FFmpeg, `p4pin/` = `git archive 18016afe` of the Persona 4 decomp, `izanagi/` = `git
archive eedf6b8f`); `build.sh` reads the same places, overridable by `P4PC_LLVM_MINGW`, `P4_WIN32_PREFIX`, `P3_P4RW_DECOMP`, `P3_P4RW_IZANAGI`. Without the last two the
RenderWare functions stay traps and the game cannot draw (BUILDING.md, "The P4 RenderWare library"). A configure is about two seconds; a cold build is 660 steps, about ten minutes at `-j2`.
What differs from Linux, by file:

* `cmake/toolchain-win32.cmake` (Izanagi's) names the tools with `.exe` on a Windows host; `cmake/p3/010,050,060,065,070,900` have the Windows branches the Izanagi build has
  (`os_win32.c`, the `.ps2ram` link flags, DLL import libraries, `--coff` for `gen_port.py tables`, the `_` symbol prefix for the printf rewrite, the GUI subsystem).
* **`PYTHONUTF8=1`** (set by `build.sh`): the tools read the decomp as UTF-8 and Windows Python decodes with cp1252.
* **`-mno-ms-bitfields`**: clang's MinGW targets lay bitfields out the Microsoft way (a bitfield of another type starts a new storage unit); MWCC packs them as GCC does, and the decomp's own
  `sizeof` asserts (`FclShopDateBits`, ...) fail otherwise.
* **`tools/p3/p4rw_bind.py --coff`**: the P4 RenderWare library's COFF objects carry `_`-prefixed C names, `.obj` suffixes, unprefixed `__asm__("func_...")` labels (lld's MinGW driver resolves
  them) and `.refptr.<name>` COMDAT stubs that must be renamed with the symbol they point at (or two objects' stubs for the same name merge into one).
* `src/loader.c`: the player's disc flow (`p4iso.c`) is on for `_WIN32` too.
* `src/platform/pad/pad_sdl.c`: the settings file spells the face buttons `south/east/west/north`, which SDL before 3.4 only knows as `a/b/x/y`.

The link prints `Resolving func_... by linking to _func_...`: those are the asm-label references, as in the Izanagi build.

## Status

Measured on the local machine (a recent Intel laptop CPU, an NVIDIA laptop GPU, Windows 11; `P4PC_*` runs with the scripts above):

* boots to the memory card check and the title menu; the 4/18 evening fixture (`dorm-4-18-evening.save.tar`) loads at flip ~3250 and the protagonist walks the lounge (`P4PC_AUTOPRESS` runs: `shot_3500.png`)
* the **player path** (no test variable, a visible window, real keyboard events through `SendInput`: `tools/p3/win/keys.py`) does the same at the player's defaults: 1280x960 window, `native` internal
  resolution, OpenGL ES 3.2 on the NVIDIA driver, WASAPI audio (48 kHz, 10 ms buffer), 29.9 flips/s paced against a 240 Hz display
* a turbo run (`P4PC_TURBO=1`, scale 1) does 1,300-1,700 flips/s; no trap, crash or driver error in the logs of these runs

## x64

The 64-bit guest-memory model of Izanagi's player ([port64](../port64.md): guest memory is one block at any address, a pointer stored in guest memory is a 4-byte guest address, every
unit of the mirror is rewritten by `tools/port64/gptr_rewrite.py` and compiled for x86_64) builds for Windows from the same tree, in its own directory:

```sh
tools/p3/win/setup.sh --x64          # also SDL3 and FFmpeg for x86_64-w64-mingw32 (p4win64)
tools/p3/win/build.sh --x64          # cmake/toolchain-win64.cmake; p3pc.exe in <repo>/../orpheus-win64-build (cold: about 25 minutes at two jobs)
```

**Status (measured on the local machine, M4 end): it plays from the title to the first battle.** `p3pc.exe` (x64, 24 MB, same DLLs) finds the disc, allocates the 64 MiB guest block, loads the retail image into it, runs the
game's init and the RenderWare engine, and then, in the runs listed here (all with a hidden window and a dummy audio driver, see [running it without a window](#running-the-x64-build-without-a-window)):

* the title menu, New Game, the opening movie, name entry, the dorm lounge and the school lobby with control (`<work>/m3c/ap_h2.txt`, `<audio-work>/ap_a1.txt`): the audio route `ap_a1.txt`
  ran to flip 218,000 (575 flips/s, `P4PC_TURBO=1`, killed by the 460 s limit) with no `TRAP`/`CRASH` line in `run.out`; it passes the first battle (flip 74,000, "Cowardly Maya"), the Velvet Room, the hospital and the school gate;
* the 4/18 evening fixture loads and the protagonist walks the lounge: at the merge commit `a38aaa6` the shots at flips 1700, 3500, 3700 and 3900 are **0 differing pixels** against the i386 build of the same commit
  (`tools/p3/win/run.sh` runs, `pngdiff`), and the audio dump (`P4PC_AUDIO_DUMP`, flips 0-3950, 6,577,771 frames) differs in **1 sample of 13,155,542** (frame 1812775, one LSB, in the logo movie's audio window);
* the `ap_h2.txt` battle route is bit-identical to the i386 build from flip 34000 to 49100 and runs to flip 76500 without a crash; from flip 49200 (the Dark Hour tint) the shots differ at the edges of
  the picture (mean difference about 0, local bands of 2-7 levels, a few pixels to 83): both builds are deterministic with themselves, the cause is open ([remaining differences](#remaining-differences));
* the same `ap_a1.txt` on the 32-bit Windows build opens the first field BGM (`BGM:79.ADX`) at flip 6519, the x64 build and the Linux reference of the ADX work (`remote-adx-a1-tr.out`) at flip 6559: the i386 Windows build
  is the odd one there, both run to run deterministic.

The package: `tools/p3/win/package.sh --x64` makes `p3pc-win64-<commit>.zip` (6,576,791 bytes for `63ef615`: `p3pc.exe`, `SDL3.dll`, `avcodec-61.dll`, `avutil-59.dll`, `swscale-8.dll`, `README.txt`,
`README-windows.md`, `VERSION.txt` "Windows x64 (llvm-mingw x86_64-w64-mingw32 UCRT)", `licenses/`, `source/`). Unzipped and run, the 4/18 walk gives the same four shots as the build tree's exe (0 differing pixels) and the
same audio as the i386 dump (0 differing samples over 4,084,080 frames).

What the census says (`tools/port64/unit64.py report`; rule applications summed over the 403 units): **0 constructs the rewriter does not handle**; 32,301 guest-pointer reads, 8,284 stores, 5,924 integer-to-pointer
and pointer-to-integer conversions, 17,644 retail-data references through `p4_g2h`, 3,069 direct calls adapted to the callee's register classes, 4,144 indirect calls with a call-site signature, 1,712 struct-of-float
arguments packed, 81,801 layout assertions against the i386 oracle (`i686-w64-mingw32 -mno-ms-bitfields`; LLP64 makes `long` 4 bytes as on the PS2). All 403 units, the 89 units of the P4 RenderWare library and the 150 port sources compile
(`-DP4_GUEST_CHECK=1`: a host pointer that is not guest memory faults where `P4_H2G` meets it). What it took, by file:

* `cmake/toolchain-win64.cmake`, `cmake/p3/150-port64.cmake` (the `unit64.py abi / merge / build` steps, Izanagi's), `050/060/065/900`: the x64 branches; `--ptr64 --coff64` tables; no `.ps2ram` section (the block is `VirtualAlloc`ed).
  `kernel32` is **not** a `--host-lib` of the tables step: the PS2 kernel's `GetThreadId`/`CreateThread` would be taken for the Win32 functions; the port's Win32 calls are `__imp_` references, and four plain ones
  (`CreateToolhelp32Snapshot`, `Module32First/Next`, `RtlCaptureStackBackTrace`) are `--host-name`s.
* the rewriter (`tools/port64/gptr_rewrite.py`): the part files of flattened unity units (`#line 1 "src/.../x.c"` names relative to the mirror root: seven units were "foreign" text); a by-value struct of floats to a
  variadic callee's fixed parameter (`H_Dbprt_FmtAt(RwV2d, ...)`); pointers to typedef'd arrays of scalars (`DatPersonaExpCurve *`) and arrays of such typedefs (`ItfMesName table[]`); Ghidra's address-named data
  (`PTR_s_next_Friday_006a3bf4`, `DAT_..._str`, `LAB_...`: the same names the i386 placement resolves); `D_00847F00` declared as `void f(void)`; and `((T (*)(...))p4_fn_g2h(addr))(args)` in the translated code (mips2c
  overrides) now carries the call site's signature (`p4_fn_g2h_sig`): without it a guest integer reached a host-pointer function. `config/mirror_fixes*.txt`: `libc_core.c`/`btlSupport.c` declare `size_t` where libc.h does.
* `src/cri/svm_port.c`, `adx_init.c`: port natives that used the decomp's retail data as linker symbols read it with `P4_GDATA` (the callback pairs are two guest words); their addresses are in `config/p3_literals.tsv`.
* **the P4 RenderWare library** is the critical path (the four `src/rw/*.c` units, 277 overrides inside them, need its bindings: the i386 build fails the same four without it): `065-p4rw.cmake` rewrites its 89 units with Izanagi's own
  `unit64.py`, `tools/p3/p4rw_unit64.py` then maps every `p4_g2h(0x<Persona 4 address>)` of the rewritten text through the identical-twin data map (the i386 build's `D` bindings; 396 addresses mapped, 2 given private
  storage) and compiles, `tools/p3/p4rw_bind.py --coff64` binds, and `tools/p3/p4rw_abi.py` makes the ABI rows meet (an exported Persona 3 function takes the library definition's register classes: 2,377 rows over every spelling of the address; the library's
  imports take Persona 3's: 51 rows, which needs a second compile of the library against the final table).

**Izanagi's RenderWare clean layer (the math: 51 functions) is bound in the x64 model too** and on by default, as on the i386 builds: its six sources are rewritten by the library's own steps (`tools/p3/rwclean_x64_gen.py`,
`rwclean_abi.py`, `p4rw_unit64.py --p3-addresses`, `p4rw_bind.py --coff64 --rwclean-objects`; docs/p3/RWCLEAN.md "x64"). New Game route, layer on against off: 49/49 captures identical, 126,779,452 audio frames identical.

**The seam bug class and how the build keeps it out.** The 64-bit model has host pointers (8 bytes) and guest words (4 bytes) where i386 has one number, so a call between a port source and a translated
function is right only when the argument classes of the call meet the definition's row (`p` a host pointer, `i` a guest word). Every crash between the title and the first battle was this class (details and the list in
[bug-classes](bug-classes.md)); the build now checks it:

* **`p3_seam64`** (`tools/port64/seam_calls.py`; `P3_CHECK_SEAM64`, on): compares each call, each function-pointer store (`p4_fn_h2g_sig`) and each stored-word call (`p4_fn_g2h_sig`) of every `src/` port source against the merged ABI table
  (`gen/obj64w/abi.json`); exceptions are in `config/seam_ledger.tsv` (empty). The build fails on a finding; the report names the file, line, callee, argument and the declaration to change.
  At this commit: 165 sources, 0 findings. A port function that a retail thunk (a `jmp`) forwards to takes the thunk target's row.
* **`p3_alias_rows`** (`tools/p3/check_alias_rows.py`): every `#pragma alias` name must have the row of its target (1,333 aliases, 0 different; ledgers `config/alias_row_ledger.tsv`, `config/abi_alias_rows.tsv`).
* **`p3_rwclean_seam`** (`tools/p3/rwclean_seam_abi.py`, option `P3_CHECK_RWCLEAN_SEAM`, ledger `config/rwclean_seam_ledger.tsv`; Linux i386, win32 and x64): Izanagi's RenderWare clean layer defines 133 retail functions, and everything that reaches them was written against other signatures (the decomp's m2c views, a carried override's `s32` stream, the P4 library's matched C). The guard compares the layer's definitions with every declaration and call of them in the compiled mirror, the port's headers and sources (argument counts, a float result declared `void` or an integer: the i386 x87 leak, pointer/integer classes in port sources) and with the facts tables; on x64 it also checks the ABI table's row of every spelling of an owned address, the P4 library's own spellings (`func_003e1220`) in `abi_final.json` included. docs/p3/RWCLEAN.md "The seam ABI guard".
* the rows themselves (`unit64.py`, `gptr_rewrite.py`, `p4rw_abi.py`): the lower-case `FUN_<addr>` spelling, the 410 mirror-stripped names, `#pragma alias` names, thunk targets, the printf family, names bound to the P4 library
  (`p4rw_<name>` rows) and names with their own C definition (268 overrides keep their row); calls through casts of a function (`((T (*)())f)(x)`), through function-pointer variables, more than six arguments,
  and a function-pointer result (signature bit 11) are adapted like direct calls. The P4 library's text is fixed through `config/p4rw_fixes.txt`, the mirror's through `config/mirror_fixes_late.txt`.

A new port native in `src/cri` or `src/platform` that calls a Persona 3 function: declare it the way the row says (`gen/obj64w/abi.json`), pass a guest word with `P4_H2G(p)`, store a function with `p4_fn_h2g_sig(f, "sig")`.
The check names the line if that is wrong. (The identity casts cost nothing on i386.)

### x64 guards

Izanagi's checks over the 64-bit mirror, with Persona 3's baselines, run before `p3pc` links (`cmake/p3/910-x64-guards.cmake`, driver `tools/p3/x64_guards.py`; `-DP3_X64_GUARDS=OFF` skips them; about 35 s, skipped when nothing
they read changed; the output of the last run is `<build>/gen/x64-guards.log`):

| guard | tool, baseline | default | at the first run (403 units) |
| --- | --- | --- | --- |
| **census** | `unit64.py report --census-baseline config/port64w_census.txt --baseline config/port64_unsupported.txt`: the rewriter's rule counts per unit | `report` (`-DP3_CENSUS_CHECK=fail` gates): the counts move with every change of the mirror, the ABI table or the rewriter | equal to the baseline (403 units, clang 23); 0 constructs the rewriter does not handle |
| **no FMA** | `tools/check_no_fma.py`, `config/no_fma.json`: no fused multiply-add in the rewritten mirror, the library and layer units, the port and EE sources | `fail` (`-DP3_NOFMA_GUARD=warn`) | 674 objects, 1,993,306 instructions, 27,769 float instructions, 0 fused |
| **UB** | `tools/uninit_guard.py` (`config/uninit_expected.txt`) and `tools/fall_off_guard.py` (`config/fall_off_allow.txt`, `fall_off_noreturn.txt`): a read of a never-assigned local or a missing return that lets clang delete a body, a function that runs into the next | `fail`, the first run's findings allowlisted (`-DP3_UB_GUARD=warn`) | 19 uninitialised-read / missing-return kinds in 17 units (`TODO: reason` rows: each is a `config/mirror_fixes.txt` row to write or a proof of harmlessness) and 16 `#pragma alias` SCE stubs of `rwcore.c` that are a trap by design |
| **CRT** | `tools/crt_guard.py`, `config/crt_host_adapters.json` (empty: no adapter reviewed): the mirror's externals are retail functions, port names or reviewed host names | `report` (`-DP3_CRT_GUARD=fail`) | one finding: `K_Support_UpdateSetFreeCameraProcTask -> func_0052ea00`, the retail `asinf` that the tables step binds to a trap (no native body yet) |

`python tools/p3/gen_x64_config.py --build <x64 build dir>` writes the three baselines (census, `uninit_expected.txt`, `fall_off_allow.txt`: the reasons of rows already listed are kept, new rows get a TODO or the default reason, rows
that no longer apply are dropped) from a build of the default configuration; it reproduces the committed files byte for byte on the tree they were made from. The census is the default configuration's (the clean layer on: with
`-DP3_RW_CLEAN=none` the six units that lose an owned function count differently; a P3_RW_CLEAN=none x64 build should leave `P3_CENSUS_CHECK=report`).

## Running the x64 build without a window

Every local and test run uses a hidden window and a dummy audio driver: `P4PC_HIDDEN_WINDOW=1 SDL_AUDIODRIVER=dummy SDL_AUDIO_DRIVER=dummy` (`tools/p3/win/run.sh` exports them; `P3W_VISIBLE=1` is the only way
to lift that). Audio is checked through `P4PC_AUDIO_DUMP=<file.wav>` (48 kHz stereo 16-bit, with `P4PC_TURBO=1` identical run to run; `tools/p3/audio_cmp.py A.wav B.wav` counts the differing samples).
`tools/p3/win/check_hidden.py --exe <p3pc.exe>` starts the exe and polls the desktop (`EnumWindows`, the foreground window): the measured run (packaged exe, 20 s) had 381 polls, 0 with a visible window of the process
and 0 foreground changes.

## Remaining differences

1. **(Explained and gone, 2026-12-05) The Dark Hour blobs, from flip 49168 of the `ap_h2.txt` route, and the phase difference from flip 17,678 behind them.** The cause is not in the threads or the clock: the calendar's first early-morning slot (`clndAsaSeq`) returns the everyday-script task in retail; the x64 mirror returned it, the i386 builds returned a constant 0 and so did not wait for the script's file request (a C function that falls off its end, `docs/p3/bug-classes.md` class 19 and "Stack-layout sensitivity"). With the fix the first 60,000 draws of the effect generator happen at the same flips on win32 and x64 (60,000 of 60,000; before: 11,093, the first at draw 229: flip 17,703 vs 17,709), the x64 build did not change at all (old = new on the `a1`, `a1b` and `tart` oracle routes), and the `a1` captures at flips 49,000-50,400 (the Dark Hour) are identical on both. The numbers and what still differs between the two builds (scene timing from the first battle on, 2-level pixels, the movie audio) are in `bug-classes.md` "The x64 / win32 phase difference of `WINDOWS.md` was this bug". The text below is the investigation as it stood before the cause was found.
   Before the fix, from here on:
   **The Dark Hour blobs, from flip 49168 of the `ap_h2.txt` route** (x64 and win32 differ at the picture's periphery: 35,121 px at 49168, 148,959 at 49200). It is **not a rendering or float difference**: `P4PC_DRAW_LOG` shows the same
   draws except the Dark Hour's large soft sprites, which start at flip 49152 on win32 and about 49164 on x64 at other random positions; the effect generator (`effMiscRand`, `P4PC_LOG_EFFRNG=N`) gives the identical value stream in both
   builds (49,930 draws compared, 0 value differences), but the game's main thread draws from it at different flips: the first draw (no. 229) is at flip 17703 on win32 and 17709 on x64, then offsets of 1-7 flips. What the trace
   (`P4PC_KT_TRACE=1`: the flip, the virtual time and the clock-read count `polls=` in every thread switch; `P4PC_KT_CALLS=a-b`: every kernel call of those flips) showed:
   * The virtual clock reads (one per kernel call) advance virtual time by 1 us per 4096 reads, so any difference in the number of kernel calls of the ADX server thread shifts later timers by a microsecond and a wake-up can fall on the
     other side of a VBLANK. The first divergence between win32 and x64 was at flip 6213 (6 extra reads on x64: one more SVM lock round of the ADX server thread). **It and the 40-flip `BGM:79`/`BGM:44` shift between win32 and the
     Linux/x64 builds were one bug: the translation of retail 0x00532420 (an ACSSND slot, a tail jump to `ADXT_SetLpFlg(*(obj+4), flag)`) dropped the flag argument, so `adxt->lpsw` was stack junk that depended on the frame layout**
     (an earlier batch found it; `func 00532420 args=pi`, `sig 0054a138 v pi` in `tools/mips2c/p3_cri.spec`, on main). With it `BGM:79` opens at flip 6559 and `BGM:44` at 12129 on both builds.
   * What remains (time-boxed look, 1 h): the two builds' kernel call sequences are identical through flip 17677 (every thread switch, every kernel call, the same `t` and `polls=`); at flip 17678, right after the ADX server
     thread (thread 4) sleeps and the main thread resumes, the win32 main thread is at the top of `kwlnUpdate` and its `H_Cdvd_Read` (`kwlnUpdate` kwln.c:1051) finds a QUEUED read and opens a file through `func_0053c910` (ADXF open, `ADXSTM_Create`,
     21 server-pass rounds = 126 clock reads); on x64 the read queue is empty at that frame and the main thread goes on to the next `p4pc_vsync_wait` (the `kt_flips` of the next window). So the game's own logic is one frame ahead on win32 from before
     flip 17676 (the effect generator is drawn from at flips 17703 vs 17709, the stop of the 408,512-byte stream at 17680 vs 17686 with identical stream state, the Dark Hour blobs 12 flips apart): which game variable took the first different value is
     not found: all `RpRandom` draws, the effect-generator values, the stream state and the thread schedule were identical up to there, `P4PC_IO_WORKER=0` and `P4PC_KT_QUIET=1` change nothing, and the RAM dumps (`P4PC_DUMP_RAM_AT`, tools/ram_diff.py) of the
     two builds differ in thousands of words from flip 9000 on (host heap pointers against guest addresses, stale heap contents), which hides it. A state-keyed route (an earlier batch's `tools/p3/routes/`) compares the builds without depending on this phase.
2. Compared with the 32-bit builds, the audio of a long route differs where the game's timing differs (the remaining phase above) and in three windows that coincide with the movie audio streams of the log
   (`stream_play ... category=3`; the cause is not measured: the movie's ADX decoder is `src/movie/mwply.c`'s own). Against the Linux reference of the ADX work the x64 `[open]`/`[snd]`/`[sdr]` log lines (values of the envelopes masked)
   are the same lines in the same order up to the `BGM:ENV_005.ADX` open.
3. The P4 library's calls into Persona 3 (`F` bindings, 325) are adapted only where Persona 3 has a definition row; `p4rw_abi.py --report` lists the rest. Some `DEF` rows with omitted arguments (`RpSkyRenderStateSet`) are the same
   class as the i386 omitted-argument calls (their value is stack garbage in both).
4. The x64 guards are wired ([x64 guards](#x64-guards)): the census baseline, no-FMA, UB (allowlisted) and CRT (report) with `tools/p3/gen_x64_config.py` writing their baselines. What remains of this item: the census, UB and CRT
   findings above are baselines, not proofs (the `TODO: reason` rows of `config/uninit_expected.txt`, the unreviewed SCE stubs, `asinf`), and the CRT guard has no reviewed adapter and runs without the AST flow check. Only the first battle's Attack command has been exercised: Tartarus and the
   command variety of a battle are the next runs.
