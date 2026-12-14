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
- `n` flips took `avg`; `p50`, `p95`, `p99` are the flip time that share of flips did not exceed (to the millisecond); `max`.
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

## Tests

Orpheus has no test directory of its own (Izanagi's, for Persona 4, are in its repository). The log, the frame statistics and the header are exercised by every remote run (`P4PC_DIAG=1`: the `p4diag:` header, a `perf` line
per ten seconds, the clean-exit line). The SUPPORT page is driven by `tools/p3/routes/cfg-support.route` (a crash report zip is written to the run's profile folder, the toggles change, nothing connects); the zip code
(`p4report`) and the update logic (`p4update`) have Izanagi's unit tests, which Orpheus does not run.
