# Player settings

[Platform index](../platform.md) · [Input](input.md) · [Video](video_presentation.md)

Every PC option below is set in `orpheus.ini` (RecompLauncher's settings write the same file), by a `P4PC_*` variable, or **in the game**: the PC rows that follow the retail options in System > Config and
the title's CONFIG ([In-game settings](#in-game-settings)).

## File and precedence

`src/platform/config/p4cfg.c` reads `orpheus.ini` in
`SDL_GetPrefPath("Orpheus", "Persona3FES")`:

- Windows: `%APPDATA%\Orpheus\Persona3FES\`;
- Linux: `~/.local/share/Orpheus/Persona3FES/`;
- macOS: `~/Library/Application Support/Orpheus/Persona3FES/`;
- Android/iOS: the app's files directory.

Started by [RecompLauncher](https://recomplauncher.com) (`RECOMPLAUNCHER_DATA` set), the same files, the logs, the memory card
folder and the disc's boot file go in that `{data}` folder instead, and the shader cache in `{data}/cache/shadercache/`
(`p4cfg_pref_dir`); the update check is off there (`RECOMPLAUNCHER=1`): the launcher installs updates. See
[recomplauncher.json](../../recomplauncher.json).

`P4PC_CONFIG=<path>` selects another file; `P4PC_CONFIG=none` disables file access and
refuses writes. Precedence is **built-in default < INI < environment**. Sections and key
names together identify a setting. A player first run writes the commented template
with player defaults; no test/harness/capture/headless run creates one.
`p4cfg_player_run` excludes explicit config selection and automation environment variables,
including `SDL_AUDIODRIVER`. CTest and boot/scene/Android runners force `P4PC_CONFIG=none`.
Unknown keys are not alternate feature switches.

The generated desktop player template selects a 1280x960 window, `fit=4:3` and
`present=blit`; these are file values, distinct from the no-file gate defaults of
640x448, stretch and auto. Deleting a key restores its built-in default.

[Video settings](video_presentation.md#settings) lists every display key, default and env
mapping. Other player keys are:

- `[game] iso`: validated disc path; `P4PC_ISO` overrides it. See [startup](playing.md).
- `[mods] folder` / `P4PC_MODS_DIR`: the mods folder, a folder of loose game files laid out like an Aemulus Package Manager build (empty, the default: no mods).
  A launch from Aemulus (PCSX2's arguments) or with `--mods FOLDER` sets it for that run without writing the file. `[mods] notice` is written by the game: which
  "needs PCSX2" message the player has already seen. See [the player guide](../MODS.md) and [the contract](../p3/MODS-FILES.md).
- `[mods] reloaded` / `P4PC_RELOADED`: play the mods enabled for Orpheus in Reloaded-II (empty, the default: off). `auto` finds Reloaded-II where it keeps its
  settings (Windows: `%APPDATA%\Reloaded-Mod-Loader-II`; Linux: `$WINEPREFIX`, `~/.wine`, Steam's Proton prefixes); or give Reloaded-II's folder, its
  `ReloadedII.json` or its Wine prefix. `--reloaded[=WHERE]` and a start from Reloaded-II's launcher turn it on for that run without writing the file.
  `[mods] reloaded_app` / `P4PC_RELOADED_APP`: the Reloaded-II application id to use when it has more than one for Orpheus. `[mods] reloaded_notice` is
  written by the game (the last "cannot fully work" message seen). See [the player guide](../MODS.md#reloaded-ii).
- `[game] party_control` / `P4PC_PARTY_CONTROL`: 1 lets the player command every party member in battle, 0 (the default) leaves them to the game's AI. A member has the protagonist's wheel
  without what is his alone: Tactics, a change of Persona and the fusion spells. A member pays skills with their own HP or SP, takes items from the shared bag, and leaves the battle alone when they escape.
  The game still picks the command under an ailment that takes it away (charm, fear, rage) and in Orgia Mode.
- `[game] mode` / `P4PC_MODE`, `[golden]` (`install`, `hca_key`), `[mods] enabled` / `load_order`, `[packs]` and `[lockstep]`: keys of Izanagi's Persona 4 layers (Golden mode, the mod host, the lockstep tooling), which Orpheus does not
  build (`parked/p4`). The template still lists some of them; nothing in Orpheus acts on them (`mods.enabled` and `mods.load_order` are dropped when the file is read).
- `movie.hwdecode` / `P4PC_MOVIE_HWDECODE`: `auto` (default) or `off`. Android: decode Golden's VP9 movies on the hardware decoder when there is one, libavcodec
  otherwise and if it fails. `movie.hwverify` / `P4PC_MOVIE_HWVERIFY`: pictures compared with libavcodec at the start (default 1, `-1` all, `0` none).
  `movie.gpuscale` / `P4PC_MOVIE_GPUSCALE`: `auto` (on for Android), `on`, `off`; `movie.gpu` / `P4PC_MOVIE_GPU=0`: no GPU movie path at all.
  See [movie player](../movie_player.md#7-goldens-movies-on-android-hardware-decode-and-gpu-scaling).
- `movie.thread` / `P4PC_MOVIE_THREAD`: `1` decodes the movie pictures on a thread of their own, a few pictures ahead of the player; every picture still
  comes out, in order, and the log gets the decode time per picture (median, p95, max) every 300 pictures and per movie. Default `1` on the Vita, `0`
  elsewhere. `movie.skip` / `P4PC_MOVIE_SKIP=1`: no movie plays (the decoder does not open, and the game goes on as after a movie that cannot play).
  See [movies](movies.md#decode-thread).
- `[textures] pack` / `P4PC_TEXTURE_PACK` / `p3pc --textures FOLDER` (that run only): an HD texture pack folder (a PCSX2 pack or an Orpheus native pack). Empty (the default): the game's own
  textures, pixel-identical. A PCSX2 pack is converted into `texture-cache/` in this folder. One of the mods gate's sources ([the player guide](../MODS.md)): `--safe-mode` turns it off.
- `[textures] convert` / `P4PC_TEXTURE_CONVERT`: how a PCSX2 pack is converted. `used` (the default on desktops): each texture when the game first shows it,
  in the background (the cache grows with what you play); `all`: the whole pack once, in the background (P3HD 0.14: 5.35 GB); `none` (the default on Android):
  nothing is converted, only an already converted pack is used (convert it on a desktop with `p3pc --convert-textures FOLDER --astc` and copy it). Empty: the default.
  RecompLauncher: the optional texture pack folder under Add-ons. See [texture packs](../p3/TEXTURE-REPLACE.md).
- `[updates] check` / `P4PC_UPDATE_CHECK`: `0` (the default: opt-in) never connects; `1` lets a player run look on GitHub at most once a day for a newer release and say so in **Config > SUPPORT**. One request,
  no identifier, no telemetry: see [diagnostics](diagnostics.md#update-check) and its [privacy note](diagnostics.md#privacy). The SUPPORT page (player runs only) also saves a crash report and has this
  setting as a toggle ([crash reports](diagnostics.md#crash-reports)). Tests and gates never connect; RecompLauncher (`RECOMPLAUNCHER=1`) leaves the check off.
- `audio.volume` / `P4PC_VOLUME`: 0..100, default 100, applied to the device stream via
  `p4snd_set_user_volume` once at startup (`src/platform/kernel_init.c`). Offline test renders do not observe device volume.
- `audio.latency` / `P4PC_AUDIO_LATENCY`: `normal` (default), `low` or `safe`; read when the output device opens. `normal` is the ordinary output path with the system's own buffer
  (Android: AAudio without its low-latency mode, about 40 ms on a Galaxy S20+, which is what most apps and emulators use). `low` asks the platform for its fastest path (Android:
  AAudio low-latency, on most phones an exclusive MMAP stream with a 1 ms burst; 16 ms of SDL buffer): the least delay, and the path that crackled on a Realme 9 Pro (Snapdragon 695)
  where an emulator on the same phone and speaker did not. `safe` (Android) is the OpenSL ES output with a fixed 40 ms buffer, a different driver stack again; where it does not open
  the default path is used and the boot log says so. Other platforms ignore the setting.
  Since v0.3.4, `normal` and `low` play through the port's own AAudio stream (`src/platform/sound/p4snd_aaudio.h`, Izanagi's 9f8123ba8), not SDL's: the device buffer is sized from what
  the phone says (its burst and data-callback size) and from the longest run of requests it makes back to back, never under 40 ms of device buffer and 30 ms of mixed sound ready in `normal`
  (20 / 20 ms in `low`), and it grows by a burst for every underrun the device reports (`AAudioStream_getXRunCount`). SDL 3.2.10's AAudio output, the path of v0.3.3 and before, keeps three of
  whatever buffer the system gives it ahead, never sets the device buffer and cannot see the device's underruns; it is what crackled continuously on a Realme 9 Pro in Izanagi.
  Where AAudio is missing (below Android 8) or does not open, SDL's output is used. `P4PC_AAUDIO_OUTPUT=sdl` (a test switch) keeps SDL's output.
- `input.deadzone` / `P4PC_STICK_DEADZONE`: 0..50 percent, default 0.
- `input.kb.<button>`: two SDL key-name slots, comma separated, or `none`.
- `input.pad.<button>`: one SDL gamepad button name, or `none`.

Input defaults and axis invariants are in [input](input.md#player-controls).

The `[lockstep]` template uses `hotkey=F9` and `interval=60`; its directory is supplied
by the lockstep launcher (private retail-comparison tooling, not part of the public repository), not
normal player startup.

## In-game settings

**In-game Config.** In a player run the PC options extend the game's own **System > Config** (the camp) and the title's **CONFIG**, which share one screen. The seven retail options keep their sprites, help lines and
behaviour (the decomp's own code, untouched); the PC rows follow them in the same list, with **CONFIRM** always last, and the list scrolls eight rows at a time through the same frame, row plates, cursor, ON/OFF pills and
OK pills. Their labels and values are drawn with the game's own fonts from the player's ISO (the retail labels are pre-rendered sprites that exist only for the seven options, so a PC label uses the big bold font tinted
to the retail label colours; the help line the small font): nothing is bundled and there is no second renderer.

| Row | Choices (`orpheus.ini` key) | Takes effect |
|---|---|---|
| FULLSCREEN | ON / OFF (`video.fullscreen`) | live, at the end of the present (desktop) |
| RESOLUTION | Up to 3x / Original / 2x / 3x / 4x / Match window (`video.resolution`: `native:3`, `scale:1`..`4`, `native`) | live; a target the GPU refuses keeps the old one and saves nothing |
| PICTURE SHAPE | 4:3 / 16:9 / Auto, the last two experimental (`video.aspect`) | after a restart (the row says so) |
| FIT TO WINDOW | Keep 4:3 / Multiples / Stretch (`video.fit`) | live |
| V-SYNC | Auto / On / Off (`video.vsync`) | live |
| VOLUME | 0..100 % in steps of 5 (`audio.volume`) | live |
| 60 HZ FIELD MODE | ON / OFF, **EXPERIMENTAL** (`video.framerate` 60 / 30, [FRAMERATE](../p3/FRAMERATE.md)) | after a restart |
| PARTY CONTROL | ON / OFF (`game.party_control`) | from the next turn of a party member |
| IMPORT SAVE | opens the system file (or folder) picker; the import runs while the screen is open, once a file is chosen | - |
| CONTROLS | a list: two keyboard keys and one pad button for each of the 16 PS2 buttons, and RESET ALL BINDINGS | live |
| SUPPORT | a list: LAST RUN, SAVE CRASH REPORT, INCLUDE MY SAVES, REPORT FOLDER, OPEN REPORT FOLDER, DISMISS CRASH NOTICE, and, only while `updates.check` is on, UPDATES / OPEN RELEASE PAGE / CHECK FOR UPDATES NOW, then the CHECK FOR UPDATES toggle; the root row reads NEW when a report is waiting or a release exists | - |

**On the Vita** three of these rows follow the retail ones: VOLUME, PARTY CONTROL, and SUPPORT with SAVE CRASH REPORT, INCLUDE MY SAVES and REPORT FOLDER. The console has one screen, one renderer and no keyboard, file dialog or browser, so the
other rows would do nothing there. The port is locked at 30 frames a second: a `video.framerate` in the Vita's `orpheus.ini` is ignored, and only a test's `P4PC_FRAMERATE` turns the 60 Hz mode on. No text there names the PC
project: a report goes to where the player downloaded the game. `tools/p3/tests/config_rows_test.sh` checks the rows, the texts, the saved volume and the report's zip as the Vita and as the desktop, on the build machine, and
`tools/p3/routes/cfg-vita.route` takes the pictures.

There is no Movie fit row: `video.movie_fit` (`P4PC_MOVIE_FIT`) is still read, but nothing in Persona 3 acts on it ([video presentation](video_presentation.md#settings)), so a row would offer a choice that changes nothing.

A row whose environment variable is set (`P4PC_FULLSCREEN`, `P4PC_RESOLUTION`, ...) cannot change anything and says so in its help line: the environment wins over the file. Values are written to `orpheus.ini` with
`p4cfg_set_str` / `p4cfg_set_batch` ([Persistence invariants](#persistence-invariants)); a live change that the renderer cannot make is saved and the help line says "Applies after a restart". The desktop-only rows
(Fullscreen) and CONTROLS are left out on a phone; SUPPORT is a desktop player run's.

**Opening it.** **Esc** or **F1** on the keyboard, or **Select + Start held for 0.6 s** on the pad. The request follows the real path with the input-script engine's state-keyed presses
([macros](../p3/INPUT-SCRIPTS.md#macros-the-config-shortcut)): from a field where the hero is free, Triangle opens the COMMAND menu, then System, then Config; on the title, Start (PRESS ANY BUTTON), the first list's entry
and the second list's CONFIG (it opens The Journey's list, as picking it by hand would). The game's own gates decide: during an event, a battle or a locked field the request times out and is **discarded, not forced or
replayed**. Esc again while it is being opened cancels it. Inside the screen Esc / F1 do what Circle does (Back out of a sub-list, or leave the page without saving the retail options); Cross on CONFIRM saves them as before.
Leaving the page returns to the System list (or the title's list): Circle again closes the camp.

**Controls.** Activate a row, press the key (or, for a pad row, the button); a binding already used by another button asks first ("Used by L1. Confirm replaces, Back cancels"); Left or Delete clears a slot;
Esc / Back cancels; RESET ALL BINDINGS restores every shipped mapping. All keys of one change are written in one transaction. The pad is idle while a key is being captured.

**Only where asked for.** The rows exist in a **player run** (`p4cfg_player_run`) and in a run with `P4PC_SETTINGS_TEST=1`; every other run (every test, gate, capture and matrix run, which carry automation variables) shows the
retail Config exactly as before, and `P4PC_SETTINGS_RETAIL_ONLY=1` does the same for a player run (the qualification path: the matrix is identical to a build without the rows). A test that drives the rows sets
`P4PC_SETTINGS_TEST=1` and a `P4PC_CONFIG` file to save to (the file is created when missing); the `key NAME` step of an input script delivers Esc / F1 / a binding key to the settings code only
([INPUT-SCRIPTS](../p3/INPUT-SCRIPTS.md)). The routes are `tools/p3/routes/cfg-*.route`.

**Not in Orpheus.** Izanagi's registered pages (`include/p4pc/settings_pages.h`), its MODS hub and optional-package recovery (there are no packages: `mods.enabled` and `packs.enabled` are dropped when the file is read),
touch and mouse row selection (the screen is driven by the pad and the keyboard), and Izanagi's regression tests (Persona 4 fixtures).

**Where it is.** `src/platform/config/p4settings.c` is the model (the rows, their values and help, the extension registry `p4_settings_register` that `src/render/p4gl_context.c` and the save import add rows to, Controls with
its capture, SUPPORT, the Esc / F1 / Select + Start request and the video queue that `p4gl_context_present` runs at the end of each present); `include/p4pc/cfgmenu.h` is the narrow interface the game side sees (counts, texts and
small integers, no host pointers). The game side is `overrides/00155830.c` (the decomp's Config draw function with the scrolling window and the PC rows' drawing, and the `p3cfg*` input helpers) and seven rows of
`config/mirror_fixes.txt` that call those helpers from both Config states; with no PC rows each is a no-op and the draw function is the decomp's, line for line.

## Persistence invariants

`p4cfg_set_batch` (and `p4cfg_set_str`, one key) writes a sibling `orpheus.ini.tmp`, checks the writes, flush and close, then renames it over `orpheus.ini`; all keys of one call are written
in one transaction. Unknown sections and keys, comments (including inline comments) and untouched bytes are kept. A failed write leaves the file and the cached values as they were.
`P4PC_CONFIG=none` has no file and refuses writes, and environment overrides keep their precedence over the file. Whitespace-separated `;` / `#` inline comments are not part of a cached
value: the parser and the writer share that rule.
