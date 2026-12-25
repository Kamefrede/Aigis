# Diagnostics and bug reports

[Platform index](../platform.md) · [Performance and profiling](performance.md) · [Audio](../audio.md) · [Packaging](packaging.md)

What a player can send us, and what the game writes so that a report can be answered without a second round of questions. Everything here
is for a player run (no test, capture or headless switch); a test or a gate sees none of it unless it sets `P4PC_DIAG=1`. `P4PC_DIAG=0` turns it off.

## Where the logs are

| | Folder | Files |
|---|---|---|
| Windows | `%APPDATA%\Orpheus\Persona3FES\` | `orpheus.log`, `orpheus.prev.log`, `orpheus.unclean.log`, `orpheus.ini` |
| Linux | `~/.local/share/Orpheus/Persona3FES/` | the same, and `p4pc-crash.log` |
| macOS | `~/Library/Application Support/Orpheus/Persona3FES/` | the same, and `p4pc-crash.log` |
| Android | the app's private files folder, reached by **Export logs** (below) | `boot.log`, `boot.prev.log`, `boot.unclean.log`, `p4pc-crash.log` |

- `orpheus.log` (Android: `boot.log`) is the current or last run. It is **not** truncated by the next start any more: the run before it is kept as
  `orpheus.prev.log`, and a run that did not end with the `p4diag: clean exit` line (a crash, a kill, a power cut) is also copied to
  `orpheus.unclean.log`, which the next clean run does not replace. A crash followed by a restart therefore does not lose the crash's log.
- A native crash report is in `p4pc-crash.log` on Linux, macOS and Android; on Windows the report is in `orpheus.log` (the last lines before the end).
  Every report starts with the `p4pc: context:` line: the build, the area and the time of the run it is from. Then, where known, `gpu:` (the GL driver's version, renderer and vendor, and the
  window's frame buffer format), `display:` (window size, display mode and refresh rate, swap interval, render target) and `thread:` (which thread faulted), and after the registers and the stack
  trace `threads:` (every thread's name) and the last lines of the game's log (a library that aborts writes its reason there first). On Android the handler replaces the system's, so a crash leaves no
  tombstone and `adb logcat -b crash` is empty: use `adb logcat -d -b all`.
- The logs never include a path of yours in the lines the game adds for diagnostics (the profile folder and the user name are replaced). Lines
  from before (such as the one naming the settings file) can still hold your user name: look before you post a log in public.

**Windows, Linux, macOS:** open the folder (Windows: press Win+R, paste `%APPDATA%\Orpheus\Persona3FES\`), and attach `orpheus.log`, and
`orpheus.prev.log` or `orpheus.unclean.log` or `p4pc-crash.log` if the problem was in an earlier run. `p4pc --help` prints the folder.

**Android:** open the app (the first screen) and tap **Export logs (for a bug report)**. The system's file dialog asks where to save one zip
(for example Downloads); attach that zip. After a crash the app offers it directly. The zip holds the logs, the settings without any path, and
`device.txt` (app version, device, SoC, Android version, screen, memory, battery saver and thermal state at that moment). It never holds saves,
the disc image or game files. Without the export, the only way to read the logs is `adb logcat -d -s p4pc` (the game also prints to logcat).

## The log header

The first lines of every log (`p4diag:` prefix), written before the game starts:

- `build:` the package's `VERSION.txt` (name, commit, build date), found beside the program or up to four folders above it; on Android
  the app's version name and code; otherwise "unknown" and the next line, `program:`, names the file, its size and date.
- `os:`, `cpu:` (model, logical cores, memory), the highest clock of every core when the system allows reading it (a phone's big and little
  cores), and on Android `device:` (maker, model, SoC, platform).
- `settings:` and `video policy:` the effective video, audio and input settings (the environment wins over the file; `(default)` is a
  setting that is not set), `mods:` the enabled mods, load order and packs, `environment:` any `P4PC_*` switches that are set.
- `disc:` the size of the disc image and the executable read from it, and the result of the disc check (`SLUS_216.21` in the image's root:
  Persona 3 FES, USA). Never the path of either.
- `display:` (once, at the first frame) the video driver, the window in pixels, the display and its refresh rate, the swap interval.
- The graphics card is the `p4gl:` line (GL version and driver, renderer, vendor) and the audio output the `p4snd: output` line (below).
  The `p4gl: optional features:` line after it says which optional graphics-driver features exist (persistent buffers, framebuffer fetch, parallel shader
  compile, timer queries, multi-draw, base-vertex draws, program binaries, framebuffer invalidation, ASTC and ETC2); the game runs without any of them.

## Performance lines

One line per ten seconds of play, and one when the area changes (at least 30 frames in it), tagged with the area:

```
p4diag: perf t=212s area="f12:r3 ev 176.1.0" fps=29.8 n=298 avg=33.5ms p50=34 p95=34 p99=51 max=84ms slow=2 hitch=0 cad=0/296/2/0 busy=18.2ms(54%) core=7@2400MHz(80%)
```

- `area` is the field and room (`f12:r3`), the running event's three ids when a cutscene or event task is running (`ev 176.1.0`) and
  `battle` during a battle. `no-scene` is the title or a load.
- `n` flips took `avg`; `p50`, `p95`, `p99` are the flip time that share of flips did not exceed (to the millisecond below 100 ms, to 10 ms
  from 100 ms to 2 s, never above `max`); `max`. The histogram is `src/platform/diag/p4diag_stats.c`, tested by `tools/p3/tests/p4diag_hist_test.c`.
  A 30 Hz game flips every 33 ms: `slow` counts flips of 42 ms or more (a missed tick), `hitch` 100 ms or more; `cad` counts flips of
  1, 2, 3 and 4 or more 60 Hz ticks.
- `busy` is the game thread's CPU time per flip and its share of the flip. **A share near 100% means the CPU is the limit** (the game
  is running as fast as that core goes); a low share means the thread waited (the display, the GPU, a file).
  `core` (Linux and Android) is the core the game thread was on and how often, with that core's highest clock: a phone running the
  game on a little core shows it here.
- A flip of 200 ms or more also gets its own `hitch` line (at most one a second, a hundred a run) with the CPU time in it.
- Flips of five seconds or more (the app in the background, the machine asleep) are not frames; they are counted in
  `background-gaps` in the summary.

At exit, `summary run=…` has the same figures for the whole run and `summary area "…"` lines give the eight worst areas (by p95, at
least 120 flips). The log ends with `p4diag: clean exit`.

The cost is one clock read and a few additions per flip, an area sample every 15 flips and one line every ten seconds; at most 3000
perf lines a run. Nothing is written per frame.

## Audio

`p4snd: output "<device>" via <driver>: device 48000 Hz, 2 ch, SDL_AUDIO_F32LE, buffer 1024 frames (21.3 ms)` names the output when it opens, and `p4snd: audio.latency=<mode>: the platform's low-latency path requested|not requested` says which path was asked for (the setting
`audio.latency`, [settings](settings.md); the driver and the buffer are on the line before). The settings echo in the header lists `audio.latency`.
The mixer renders into the device's callback; its own timing is counted there (`src/platform/sound/p4snd_mixer.c`, `P4SndDiag`) and the game
thread prints it:

- `audio underrun? …`: a device callback came more than 1.75 buffer periods after the last one, so the device probably ran dry; the
  line gives the gap, the buffer, the time and the area. (SDL does not report underruns; this is how they are seen.)
- `audio underrun t=…`: on Android's own AAudio output (`normal`, `low`): the device reported underruns, or the ring of mixed sound held less than one request; the line gives how many and the
  device buffer after the output grew it. The `audio output t=…` line next to each `audio t=…` line gives the stream's burst, the device buffer, the longest single request ("request"), the
  longest run of back-to-back requests ("request-group"), the ring's fill, the underruns (the device's and the ring's) and how often the sizes grew. On this output `late` counts those underruns,
  not the pattern of callbacks, and `gap-max` is the longest wait between runs of callbacks. The boot lines `p4snd: output "AAudio output (own stream)" ...` and `p4snd: AAudio stream: burst ...`
  say what the phone gave (burst, frames per data callback, capacity, performance mode).
- `P4PC_AAUDIO_BUFFER` / `P4PC_AAUDIO_FILL` (frames, Android's own AAudio output): the first device buffer and ring fill, instead of the ones chosen from the stream; for trying how the
  output grows from a short start on a phone that does not underrun by itself. The growth on underruns still applies. `P4PC_AAUDIO_OUTPUT=sdl` plays through SDL's output instead.
- `audio slow render …`: a callback took 80% or more of the time of the audio it made: no margin left.
- `audio lock wait …`: the callback waited 1 ms or more for the mixer lock, which the game thread held.
- `audio stream gap …`: a sound stream (a voice line, music, a movie's sound) ran dry in the middle and then had data again, so the output had that much silence in it: a click or a
  drop-out, and the producer (the game's decoder, the disc read) was late whatever the device did. A stream that ends is not counted. The `audio t=…` lines carry `stream-gaps` and `stream-gap-max`.
- One `audio t=…` line with each perf line: callbacks, late callbacks, slow renders, lock waits, **clipped samples** (output beyond ±1
  before it is cut, which sounds like crackle) and the loudest sample, render time (mean, max) and the largest gap since the last line, and `stream-low`: the least data a playing sound
  stream held when a mix chunk (5 ms) began, in milliseconds of its own rate (`-` when no stream played): the producer's margin over the device's requests; near 0 a stream is about to
  run dry (the producer, the game's ADX server pass, is late), a large value with clicks points at the output path instead.
  At most 60 event lines a run; the counters keep counting.
- With `P4PC_LATENCY_TRACE` set, a `latency (ms, mean/p50/p95/max) window ...` line follows each perf line and a `run` line the summary: the
  stages from the pad read to the blank that shows the frame, and the pad-read throttle ([Input-to-screen latency](latency.md)).

## Crash reports

When a run does not end by itself (a crash, a kill, a power cut) the next player start has a crash report waiting. It is a notice in the settings, never a window: nothing opens while you play, and nothing is sent anywhere.

On the desktop (Windows, Linux, macOS) the in-game **Config** has a **SUPPORT** row, after the PC options and CONTROLS, that reads **NEW** while a report is waiting (and while a newer release exists); the log's first lines say so too
(`p4support: the last run ended unexpectedly`). **Config > SUPPORT**: **SAVE CRASH REPORT** writes `orpheus-report-YYYYMMDD-HHMMSS.zip` to `crash-reports/` in the profile folder (the table above), the page then says
"Saved", **OPEN REPORT FOLDER** shows the folder in your file manager, and **DISMISS CRASH NOTICE** hides the mark until the next crash. Saving a report also clears the notice. Attach the zip to a new issue and say what
you were doing. Esc / F1 (or Select + Start) open Config from the field or the title ([settings](settings.md#in-game-settings)). Only a player run has the row: a test or a gate does not.

On the Vita, **Config > SUPPORT** has **SAVE CRASH REPORT**, **INCLUDE MY SAVES** and **REPORT FOLDER**. The zip goes to `ux0:data/Orpheus/Persona3FES/crash-reports/`, and the player attaches it where they downloaded the game. There is
no NEW mark or LAST RUN: closing the game from the home screen ends it as a crash does. The `psp2core` dump the system leaves in `ux0:data/` after a crash is not in the zip.

The zip holds:

- `report.txt`: when it was made, the release version and build id, and the facts from the log's header, so nobody has to open a log: the operating system, the CPU, the graphics card, its driver and the GL version, the
  display, the effective settings.
- `orpheus.log`, `orpheus.prev.log`, `orpheus.unclean.log` and, on Linux and macOS, `p4pc-crash.log`, the end of each (at most 2 MiB; a note says when the start is left out). Your home folder and user name are replaced by `~` and `<user>`.
- `orpheus.ini`, the settings, without the value of any key that names a path (the disc image, folders) and without the private Golden key (`hca_key`).
- `mods.txt`: the names of installed mods and packs (names only; Orpheus has none, so it is empty).
- `dumps/*.dmp`, any crash dump found in the profile folder. The game writes none today: the native report is the text in `p4pc-crash.log` or at the end of `orpheus.log` (Windows).

It **never** holds the disc image, the game executable or extracted game files. **Saves** are left out unless you turn on **INCLUDE MY SAVES** (the page's toggle, off every time you start the game); then the memory card
files are added under `saves/`, and `report.txt` says so.

How the notice works: a run that does not end with the `p4diag: clean exit` line leaves `orpheus.unclean.log` (the previous section); the newest crash file's time is compared with the one saved in `orpheus.report.ack`
(written when you save or dismiss). A newer crash makes the notice appear again. The code is `src/platform/diag/p4report.c` (the zip, the redaction, the notice) and `src/platform/config/p4settings.c` (the page). Android has no
SUPPORT page yet: its logs are in the launcher's **Export logs** where the app has one.

## Update check

The game can tell you when a newer release is out; there is no store that would. It is **opt-in: off by default**, and while it is off the game never connects. It is on when `[updates] check = 1` in
`orpheus.ini` (or `P4PC_UPDATE_CHECK=1`; an `orpheus.ini` written by an earlier build that says `check = 1` keeps checking). **Only while that setting is on does SUPPORT show the update rows.**

- **What it does:** one HTTPS request to `https://api.github.com/repos/Raikaru/Orpheus/releases/latest`, at most once a day (an attempt that got no answer, such as being offline, is tried again after three hours). The newest
  release tag is compared with this build's release (`p4_build_version`); a newer one shows as **v0.1.x** on the UPDATES row (and NEW on the SUPPORT row) with **OPEN RELEASE PAGE**; nothing is downloaded or installed.
  A prerelease or a draft is never offered; a build with no release number never asks. It also works offline: the last answer is remembered in `orpheus.update`.
- **Where it shows:** Config > SUPPORT: the **CHECK FOR UPDATES** toggle is always there (it is how you turn the check on: switching it on asks GitHub at once); while the check is on, UPDATES, OPEN RELEASE PAGE and
  CHECK FOR UPDATES NOW (ask now) appear above it. With the check off, nothing is shown and nothing is requested.
- **Turn it on or off:** the toggle, `[updates] check = 1` / `0` in `orpheus.ini`, or `P4PC_UPDATE_CHECK=1` / `0`. Under RecompLauncher (`RECOMPLAUNCHER=1`) it is always off: the launcher updates the game.
- **How:** it never blocks the game: a background thread, cancelled when the game exits. Windows asks through WinHTTP, Linux and macOS start the system `curl` (a fixed command line, no shell); with no `curl` the check is
  silently skipped. Only a player run checks: tests, gates and captures never connect (a settings test shows the SUPPORT rows but never starts the check).
- **Under RecompLauncher** (`RECOMPLAUNCHER=1`) no request of any kind starts, whatever the setting says: not at start, not by CHECK FOR UPDATES NOW, not by the toggle (which SUPPORT then leaves out), because the launcher
  updates the game (`p4update_managed`, `src/platform/diag/p4update.c`). `tools/p3/tests/p4update_managed.sh` runs the check with a fake transport on Linux i386 / x86-64 and win32 / win64 (Wine) and counts the requests.

## Privacy

- **No telemetry.** The game sends nothing about you, your machine, your settings, your saves or how you play, ever. A crash report is a file you save and you decide whether to attach it to an issue.
- **The only network request** is the opt-in update check above (nothing at all while it is off): a `GET` to `api.github.com` carrying a fixed `User-Agent` (`Orpheus-update-check`), the GitHub API's version and accept headers, and what any HTTPS request shows a server, your network
  address, which GitHub sees for every visitor. No cookie, no identifier, no build or version of yours, no settings. The answer is read and kept as three lines (time, whether it answered, the release tag).
- **Local files** (all in the profile folder): `orpheus.log` and its siblings (with your user name and home folder already replaced in the lines the game adds, see above), `orpheus.report.ack` (the time of the crash you have
  dealt with), `orpheus.update` (the last answer) and `crash-reports/` (the zips you saved). Delete any of them whenever you like.

## Reporting a problem

The GitHub issue form asks for the package or app version (the `build:` line, or `report.txt`), the platform, what happened, where and when,
the settings that matter (Resolution, in particular), and the files above or the crash-report zip. Do not attach the disc image, the game executable, extracted
game files, or save/memory-card files (unless a maintainer asks and you chose **INCLUDE MY SAVES**).

## PS Vita development diagnostics

A hardware run of the Vita build can turn on development diagnostics with one line in `env.txt` beside the ISO (`ux0:data/Orpheus/Persona3FES/`):
`P3VITA_DIAG=` and a comma separated list. A player never has the file, so none of them runs. `tools/p3vita/run-vita-hw.sh` takes the line as an
`ENV_LINE` and collects the files.

| Name | What it writes |
|---|---|
| `heartbeat` | `heartbeat.log` beside `orpheus.log`: one line a second (phase, free memory, battery, each thread's CPU), synced to the card, so a run that dies without a log line or a dump still shows its last second (#43) |
| `memory` | `p3vita: memory` lines in `orpheus.log`: the high-water marks of every pool of the 256 MiB budget (`large blocks` are the memblocks of the blocks of 1 MiB and up, now/peak KiB), when a peak grows by 1 MiB, once a minute and at exit (#55) |
| `powertick` | `sceKernelPowerTick` once a second, so a run with no input never reaches auto-suspend |
| `tty` | the game's own debug prints in `orpheus.log` (`extract data ID = …`, `… filter mode = …`, `procedure start <…>`): the retail `printf`, `scePrintf` and `vprintf`, which went nowhere a PS2 player saw. Off, a call returns before any formatting: on a boss floor load the lines cost the game thread 1.1-1.6 M instructions in one flip (`src/platform/ee_printf.c`). The PC builds always print them, for the oracle tools. An input script's `wait proc=` and `wait log=` see the lines either way |
| `gpu` | `p3gxm: perf` lines in `orpheus.log`, one every 150 live frames: `gpu` (the main scene's GPU time: from the later of its end and the frame before's fragment done, to its fragment done), `span` (the same from the first scene's end), `gpuperiod` (fragment done to fragment done), vertex done, and the render thread's `wait` (blocked on the frame fence), `render` (work), `queue` (display-queue add, blocked while two swaps are pending) and `period`, each mean/p95/max in ms; `gxmdraws` and `gxmcalls` are the mean `sceGxmDraw` calls and the mean calls to the GXM context (draws, state, uniforms, scenes, the flip; not the `sceGxmTexture*` helpers) a frame of the window; `late` counts the flips that came more than two vblanks after the flip before. A watcher thread on core 2 polls the notifications every 100 us (`src/render/gxm/gxm.c`) |
| `gpuslow` | the `gpu` timing and its `perf` lines, and a `p3gxm: gpuslow flip=2731 gpu=52.10ms vertex=3.20ms span=55.40ms draws=1432 targets=2 haze=0` line for every live frame whose `gpu` time is 33.3 ms or more: the game's flip number (the one Linux captures name), the GPU times as in `perf`, the frame's draws, its camera-texture target scenes and whether it drew the low-resolution haze scene. A window's lines are written with its `perf` line, so the render thread writes no file per frame. At exit, `p3gxm: gpuslow summary frames=N slow=K (>=33.3ms) max=X.XXms <16.7:a 16.7-33.3:b 33.3-40:c 40-50:d 50-66.7:e >=66.7:f` bins every stamped frame (`src/render/gxm/gpuslow.h`, tested by `tools/p3/tests/gxm_gpuslow_test.c`). `tools/p3vita/hw-suite/session-table.py` lists each run's slowest flips from these lines |
| `waits` | lowers the `p4diag: hitch` floor from 200 ms to 34 ms and lifts its once-a-second limit, up to 2000 lines a run (`hitch lines stop here (2000)` says when that is hit). In a paced run an ordinary 33.4 ms flip can round over the floor, so count a missed tick from 42 ms. After every `p4diag: hitch` line, a `p4diag: hitch waits flip=2421: render 309.9 ms, io-worker 0.0 ms, unexplained 0.0 ms; disc reads 0, 0 KiB` line: the flip's game-thread time blocked on the render thread (the Vita's packet slots, `src/render/gxm/live.c`; the GL render thread's chunks, calls and frames on a PC), blocked on the I/O worker (`io_worker.h`), what neither those nor its CPU time explain, and the disc reads and bytes of every thread (`iso_read_at`). On the Vita, every render-thread frame of 34 ms or more (up to 2000 lines a run) also gets a `p3gxm: slow frame flip=2418 render 316.7 ms (fence 307.3 ms): memblocks 0 0.0 ms, rasters 0 0.0 ms 0 KiB, geometry 0 0.0 ms 0 KiB, mesh index 0 0.0 ms, fragment programs 0 0.0 ms` line: the frame's wait for the GPU fence and its first-use work (memory blocks taken and freed, raster uploads, geometry copies, mesh index blocks, fragment programs made). The game-side variable is read by `src/platform/diag/p4diag.c`, so a Linux run's environment takes it too |
| `pmu` | `p3vita: pmu` lines in `orpheus.log`: the Cortex-A9 counters (cycles, instructions, cache refills, stalls, mispredicts) of the game thread and the render thread, one line each after every `perf` line; needs `P4PC_DIAG=1` and the `p3pmu.skprx` plugin (#79, below). With `waits` too, every hitch gets a `p3vita: pmu hitch flip=N thread=game ...` line: the same keys over that one flip |

For example `P3VITA_DIAG=heartbeat,memory`. The code is `src/platform/vita/diag_vita.c` and the files it names. Two more `env.txt` lines go with them:

- `P3VITA_CLOCKS=arm,bus,gpu,xbar` sets those clocks in MHz at the start, for a measurement only (0 or a missing value leaves a clock as it is). One line
  logs what was asked, the results and the clocks before and after: `p3vita: clocks: asked arm=444 bus=0 gpu=0 xbar=0 (0 leaves one), results 0x0 0x0 0x0 0x0;
  before arm=333 ...; after arm=444 ...` (`src/platform/vita/power_vita.c`).

- `P3VITA_GAME_CORE=0` (or 1, 2, or several, as `02`) keeps the game thread to those user cores; unset, the kernel runs it on any. One line logs the masks
  (`src/platform/vita/power_vita.c`).
- `P3VITA_PACE=0` shows each frame at the first refresh after it is ready and runs the game's step at 60 Hz, as before; unset, the screen follows the step
  (`src/render/gxm/pace.h`).
- `P3VITA_PMU_EVENTS=68,83,82,81,85,84` picks the six Cortex-A9 events `pmu` counts, in hexadecimal; unset, the six below (`src/platform/vita/pmu_vita.c`).

- `P3VITA_AUDIO_CORE=0|1|2` pins the audio thread to that user core; unset, its affinity stays SDL's, every user core. Only a real-time run (`P4PC_TURBO=0`, with
  `P4PC_PACING=carry` for a player's pacing) has the thread: under the virtual clock the game thread mixes. One line logs the call:
  `p3vita: audio thread: pin to core 2: result 0x00000000, mask 0x... -> 0x00040000` (`src/platform/vita/audio_vita.c`).

`tools/p3vita/hw-suite/finish-session.sh` runs `waits` and the audio thread in steps of their own (`loads-*`, `audio-*`), apart from the routes that judge 30 fps.

None of them costs anything when it is not named: the hooks stay NULL.

### `heartbeat.log`

`HH:MM:SS.mmm uptime_ms phase P (ms in it) | userRW … KiB | battery …% …mV temp … charging … ac … | "thread name" 12ms 1% st1 … | flip 2406 | audio cores 0/12/35/0`. Each thread is its name in
quotes, the milliseconds of CPU it used since the last line, that as a share of the time since the last line, and its kernel status. The threads are the
main thread (the game's) and every thread made since the start: the render thread, the movie decode thread and SDL's audio thread among them. A thread
that ends leaves the line. The kernel's current-CPU field is not printed: for a waiting thread it reads `-1` or `32767`, not where the thread ran.
`flip` is the game's flip number. `audio cores` counts the audio callbacks that began on cores 0/1/2/3 since the last line, which the audio thread samples itself.
Vita3K shows only that the threads and the fields are there: its patched `sceKernelGetThreadInfo` gives CPU time to the calling thread alone, so the others read
0 ms, and it does not implement `sceKernelGetCpuId`, so every callback counts on core 0, pinned or not.

### CPU counters (`pmu`)

The counters are per core, and only kernel code may set them up, so they come from a kernel plugin, `p3pmu.skprx` (`src/platform/vita/p3pmu/`). The
VPK carries it beside the eboot. The eboot is a safe self, and taiHEN lets only unsafe selfs load kernel modules, so the plugin goes in `ux0:tai/config.txt`
the way kubridge does, followed by a reboot:

```
*KERNEL
ux0:app/P3VT00001/p3pmu.skprx
```

At start the game asks the resident plugin. When none answers, it tries to load the plugin itself; that fails for the safe eboot. A plugin that a crash
left loaded answers on the next launch. Without the counters the run prints one line and is otherwise unchanged:

```
p3vita: pmu: off: cannot load ux0:app/P3VT00001/p3pmu.skprx: 0x90010009 (a safe self may not load kernel modules); list it under *KERNEL in ux0:tai/config.txt and reboot
```

With them, the self-test lines come first. The first two give the counts for code of known cost. A loop of 10 million instructions should give
`ev68` near 10000000. Four walks over 1 MiB, 32 bytes apart, should give `ev03` near 131072. The third line shows each core's PMU state from before the
plugin first touched it, and how often the plugin found its setup gone since (`rearms`). An odd `pmcr` (bit 0 set), nonzero `cnten` or `inten`, or
any `rearms` mean other code uses the PMU too:

```
p3vita: pmu self-test loop: expect ev68=10000000 got ev68=... cycles=... cpi=... ratio=...
p3vita: pmu self-test walk: expect ev03=131072 got ev03=... cycles=... cycles/refill=... ratio=...
p3vita: pmu: midr=... pmcr=... core0=armed/pmcr=.../cnten=.../userenr=.../inten=.../rearms=0 core1=... core2=... core3=...
```

After each `perf` line comes one line a counted thread, with the same `t=` and `area=` keys:

```
p3vita: pmu t=40s area="..." thread=game spans=1210 clean=1100 moved=4 reset=0 clock=0 long=0 shared=106 cover=91.2% cpu_ms=36000.0 ratio=1.012 cycles=... ev68=... ev03=... ev01=... ev61=... ev60=... ev10=...
```

- **Spans.** A thread reads a point after every flip's wait, around every host sleep, and, for the render thread, around every buffer swap. A span
  runs between two points. It counts only when it is clean (`src/platform/vita/pmu_span.h`). A clean span stays on one core, with no counter reset
  and no clock change, lasts under 4 s, and has core cycles of 0.9 to 1.05 times the thread's own CPU time at the clock.
- **The keys.** `moved`, `reset`, `clock`, `long` and `shared` count the dropped spans by reason. `cover` is the share of the thread's CPU time that clean
  spans hold. `cpu_ms` is that CPU time. `ratio` is the core's cycles over the thread's own cycles in the clean spans, so the rest is interrupts and the
  kernel. `cycles` and the `evNN` keys are sums over the clean spans, one key per event number.
- **The events.** `ev68` counts instructions out of the rename stage, the A9's count of instructions. `ev03` and `ev01` count L1 data and instruction
  refills. `ev61` and `ev60` count data-side and instruction-side stall cycles. `ev10` counts mispredicted branches. CPI is `cycles / ev68`.
- **Low cover.** When another thread shares the game thread's core during a wait that is not a host sleep, the span is `shared` and drops out. One case
  is the wait for the render thread; with `waits`, that wait is a span of its own, so only it drops. The window's counts then rest on fewer spans.

The plugin's `p3pmuConfigure` syscall picks other events. Vita3K loads the plugin, but it has no PMU, so the plugin reports none there. `tools/p3vita/pmu-test/run.sh`
tests the span logic on the host. `tools/p3vita/scenario.sh` takes `P3VITA_SCENARIO_ENV="P3VITA_DIAG=pmu"` for a Vita3K run.

### Per-draw counters in Vita3K (#83)

Our Vita3K (a patch of `tools/p3vita/vita3k-patches/`, built by `tools/p3vita/build-vita3k.sh`) writes one CSV line per GXM draw when `VITA3K_DRAW_COUNTERS`
names the file; without it nothing is counted.

- **D lines.** The frame (display queue entries before the draw), the draw's rank in it, the scene (BeginScene count), the vertex and fragment GXP
  hashes, index count and instances, each program's primary instruction count and branches (static: a program with branches may run fewer or more),
  the fragment program's SMP texture reads and iterated (non-dependent) reads, discard, depth replace, mask update, blend (the raw `SceGxmBlendInfo`,
  0 without blending), depth function and write, stencil function, colour format, whether the host drew it, and two fragment counts from the host
  GPU: `samples_passed` (after the depth and stencil tests and discard, in submission order: no hidden-surface removal) and
  `fragment_invocations` (fragment shader runs, before discard).
- **S lines.** Each scene's render target size, multisample mode, colour and depth formats.

## Tests

Orpheus has no test directory of its own (Izanagi's, for Persona 4, are in its repository). The log, the frame statistics and the header are exercised by every remote run (`P4PC_DIAG=1`: the `p4diag:` header, a `perf` line
per ten seconds, the clean-exit line). The SUPPORT page is driven by `tools/p3/routes/cfg-support.route` (a crash report zip is written to the run's profile folder, the toggles change, nothing connects), and the Vita's by `cfg-vita.route`; the zip code
(`p4report`, which `tools/p3/tests/config_rows_test.sh` writes two reports with) and the update logic (`p4update`) have Izanagi's unit tests, which Orpheus does not run.
