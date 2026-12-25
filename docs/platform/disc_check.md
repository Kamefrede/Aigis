# The disc image check

[Platform index](../platform.md) · [Playing](playing.md) · [Android](android.md)

Orpheus plays from the player's own disc image. Before 2026-12-12 a file that was not that disc ended in the log (`p4pc: open image: No such file or directory`) and, on Android, in an app that
simply closed ([Raikaru/Orpheus#1](https://github.com/Raikaru/Orpheus/issues/1): a Retroid Pocket 6, an `.iso` of 3,142,743,584 bytes, which is not a whole number of 2048-byte sectors and holds no
`SLUS_216.21` the executable copy could find). Now one check, `p4_disc_check` (`src/platform/files/disc_check.c`), looks at the file whenever one is taken, and says what is wrong in words a player can act on.

## Where it runs

| Where | When | What the player sees |
| --- | --- | --- |
| Desktop (Windows, Linux) `src/platform/config/p4iso.c` | the file dialog's answer, `[game] iso` in `orpheus.ini`, `P4PC_ISO` | a message box (and the log) with the sentence below; for the dialog and the settings file the player picks again |
| Android launcher `OrpheusLauncher`, through `libdisccheck.so` (`src/platform/android/disc_check_jni.c`) | right after the document picker returns, and every time the setup screen opens | the sentence under "Disc image: can't be used"; **Start** stays disabled until the file passes |
| Android game start `src/platform/android/android_main.c` | before the executable is read from the disc | the same sentence in a message box, then the app ends (the log, `boot.log`, has it too); `image.c` is never reached with a file that is not there |

The launcher loads `libdisccheck.so` (the check, the ISO reader and one JNI function: no SDL, no FFmpeg, no game); when it is missing the setup screen is as before the check existed and the game's own start
makes the check.

## The rules

It reads a few sectors (the volume descriptor, the root directory, the first bytes of the executable), never the whole 4.6 GB, so it is quick on a file behind a content:// descriptor. In this order, the first
that fails is the answer:

| # | Rule | Fails as | The sentence |
| --- | --- | --- | --- |
| 1 | the file can be opened and its size told | `unreadable` | Orpheus can't read this file. Check that it is still there, then pick it again. |
| 2 | at least 17 sectors (34,816 bytes: sector 16 holds the volume descriptor) | `too-small` | This file is empty. Copy it again. / This file is too small to be a disc image (1 KB of 4.6 GB). If it should be the whole disc, copy it again. |
| 3 | an ISO 9660 primary volume descriptor at sector 16 (`CD001`, 2048-byte blocks) | `not-iso` | This file isn't a disc image Orpheus can read. Pick the .iso of your Persona 3 FES (USA) disc. For a CSO, ZSO, CHD, ZIP, 7z, RAR or gzip file: This is a compressed CSO file, not a plain .iso. Extract or convert it to a .iso first, then pick that. |
| 4 | the size is a whole number of 2048-byte sectors | `incomplete` when the volume descriptor says the disc is longer than the file, else `bad-sectors` | This file is incomplete: 3.1 GB of 4.6 GB. Copy it again. / This file isn't a standard .iso disc image: its size (5.3 GB) isn't a whole number of 2048-byte sectors. Pick the .iso of your Persona 3 FES (USA) disc, not a raw .bin copy. |
| 5 | the root directory can be read and lists `SLUS_216.21` | `damaged`, `incomplete` (the volume is longer than the file: the directory or the start of the list is missing), `wrong-disc` | This disc image looks damaged: its list of files can't be read. Copy it again. / This isn't the US Persona 3 FES disc (SLUS_216.21 not found). Pick the .iso of your own USA disc (SLUS-21621). |
| 6 | `SLUS_216.21` is between 512 KB and 64 MB (retail: 9,096,860 bytes), lies inside the file, and starts with the ELF magic | `bad-exe`, `incomplete` | The game file on this disc image (SLUS_216.21) is damaged. Copy the disc image again. / the incomplete sentence |

"X of Y": X is the file's size, Y the disc's size as its own volume descriptor states it (the retail disc: 4,594,302,976 bytes, redump 4125), else the retail size. Sizes are decimal (GB = 10^9 bytes), as a file
manager shows them.

**Warnings do not block.** A file that is shorter than its own volume descriptor says although the executable is whole passes with a note:
`This disc image looks cut short (4.2 GB of 4.6 GB). Orpheus will try to start it, but if the game stops partway, copy the file again.` The note goes to the log on every platform and, on the Android setup
screen, under "Disc image: ready". An image that is as long as its descriptor says passes with no note, whatever its size: a rebuilt image (a community undub patch applied to the player's own disc image:
4,534,960,128 bytes) is whole and a different length.

Rule 4 is deliberately a hard stop: an interrupted copy almost never ends on a sector boundary (2047 in 2048 chances), and an image whose length is not whole sectors is another format (a raw 2352-byte `.bin`).
`SLUS_216.21` is the last file of the retail disc (at byte 4,564,203,520 of 4,594,302,976), so a copy that does end on a boundary is cut inside it, and rule 6 (the executable has to lie inside the file) says
"incomplete" too; the "cut short" note is only for an image whose executable is whole but which is shorter than its volume descriptor says.

## Tests

`tools/p3/tests/disc_check_test.c` builds synthetic images and checks the status and the sentence of every case above, word for word: a good image, one that is not the retail size, the retail size and the
reporter's 3,142,743,584 bytes as sparse files (Linux hosts), truncation at a sector, inside a sector, inside the executable and before the root directory, random bytes, a CSO, a ZIP, a CHD, an empty
file, a stub, 512-byte blocks, the Persona 4 executable, `SLUS_216.21` only in a subdirectory, an executable of 100 bytes / not an ELF / 80 MB, a whole volume plus 100 bytes, and a file that is not there.
`tools/p3/tests/disc_check.sh` runs it on a build host (under the host lock and the the other project's check gate) for Linux i386, Linux x86-64 and, under Wine, win32 and win64; `--iso` also checks a real disc image and a
copy of it cut to the reporter's length; `--neg` is the negative control (a check that no longer asks for whole sectors must fail the test). The public CI runs the same test
(`.github/actions/build/test.sh`).

`tools/p3/tests/disc_start.sh BINARY [--iso DISC]` is the start itself: it runs a built Linux `p3pc` on a build host with `P4PC_ISO` naming each kind of wrong file (another disc, random bytes, a CSO, an
empty file, a missing file, the real disc cut to the reporter's length and a sector shorter) and checks that the game says the sentence, ends with exit code 1 and never reaches the image loader's
`open image` (a small image that passes the check goes on and ends later, in the loader, with 2), and that the real disc passes with no complaint and its executable is read.
