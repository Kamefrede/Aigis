#!/usr/bin/env python3
"""Tells how loud the sound of each movie is, and where it lies against the picture, on the PS2 original and on the port.

    sound-cmp.py route units.tsv p3ct002_00,p3ct017 > films.route       then `sound-cmp.py record` for each side, as its help says
    movie-sync.py OUT

A unit is a movie's file name. A route written by hand can play one more often, as `p3ct017@2`: each start on the PS2 falls differently.

For each movie: the level against the film's own sound track, then for the pictures the time from the place in the sound where a picture belongs to the
moment the game got it (plus: the picture is late), as the median of each quarter of the film. The screen and the loudspeaker come after both.
The original's log is laid over its recording by the tones that both sides play (good to about 5 ms), so OUT needs both recordings.
"""
import array
import bisect
import collections
import ctypes
import importlib.util
import os
import re
import statistics
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("sound_cmp", HERE / "sound-cmp.py")
sound_cmp = importlib.util.module_from_spec(spec)
spec.loader.exec_module(sound_cmp)
RATE = sound_cmp.RATE

PICTURE = RATE * 1001 / 30000
PIECE, PIECES = RATE // 2, 16
HEARD = 0.15        # the correlation of a piece under the scene's music; a wrong place stays below 0.05
TONE_HEARD = 0.8
STALL = RATE // 4   # the original's sound can stand still for as long in a film
FIRST = 4           # pictures at the start that both sides hold or hurry


def sound_track(film):
    """The ADX stream in an MPEG program stream."""
    out, at = bytearray(), 0
    while at + 12 <= len(film):
        if film[at:at + 3] != b"\0\0\1":
            at += 1
            continue
        kind = film[at + 3]
        if kind == 0xb9:
            break
        if kind == 0xba:
            at += 14 + (film[at + 13] & 7) if film[at + 4] >> 6 == 1 else 12
            continue
        end = at + 6 + int.from_bytes(film[at + 4:at + 6], "big")
        if kind == 0xc0:
            data = at + 6
            if film[data] >> 6 == 2:
                data += 3 + film[data + 2]
            else:
                while film[data] == 0xff:
                    data += 1
                if film[data] >> 6 == 1:
                    data += 2
                data += {2: 5, 3: 10}.get(film[data] >> 4, 1)
            out += film[data:end]
        at = end
    return bytes(out)


class Track:
    def __init__(self, calc, film):
        data = sound_track(film)
        start, channels, rate = int.from_bytes(data[2:4], "big") + 4, data[7], int.from_bytes(data[8:12], "big")
        if channels != 2 or rate != RATE:
            raise SystemExit("movie-sync: a sound track of another kind: %d channels, %d Hz" % (channels, rate))
        blocks = (len(data) - start) // 36
        while blocks and data[start + 36 * (blocks - 1)] & 0x80:
            blocks -= 1
        self.pcm, self.frames = array.array("h", bytes(128 * blocks)), 32 * blocks
        calc.c.sound_adx(data[start:], blocks, channels, rate, int.from_bytes(data[16:18], "big"), self.pointer)

    @property
    def pointer(self):
        return ctypes.addressof(ctypes.c_int16.from_buffer(self.pcm))


def places(calc, track, side, first, last):
    """[(place in the track, where the track's start would lie in the recording, left dB, right dB)]"""
    ats = range(0, track.frames - PIECE, max(PIECE, track.frames // PIECES))
    middle, reach = (first + last) // 2, (last - first) // 2
    likeness, there, sure = max((*calc.find(track, at, side, middle, PIECE, reach), at) for at in ats)
    if likeness < HEARD:
        return []
    out = []
    for at in ats:
        likeness, found = calc.find(track, at, side, there - sure + at, PIECE, STALL)
        if likeness >= HEARD:
            products, squares = calc.products(track, at, side, found, PIECE)
            out.append((at, found - at, *(sound_cmp.decibels(products[3 * c] / max(squares[c], 1)) for c in (0, 1))))
    return out


def recording_after_log(calc):
    """What to add to a time of the original's log for its place in the recording. A route of movies has few tones: they need not be as alike as sound-cmp.py asks."""
    lags = []
    for ours, theirs in sound_cmp.pair(*[[s for s in side.starts if s.kind == "tone"] for side in (calc.o, calc.p)])[0]:
        likeness, there = calc.find(calc.p, theirs.at, calc.o, ours.at, RATE // 10, RATE // 2)
        if likeness >= TONE_HEARD:
            lags.append(there - ours.at)
    if len(lags) < sound_cmp.SURE_TONES:
        raise SystemExit("movie-sync: too few tones are heard on both sides to lay the original's log over its recording")
    print("the original's log is laid over its recording by %d tones, which differ by %.0f ms" % (len(lags), (max(lags) - min(lags)) / RATE * 1000))
    return round(statistics.median(lags))


def level(found):
    return "left %+.1f, right %+.1f dB" % tuple(statistics.median(row[i] for row in found) for i in (2, 3))


def lateness(late):
    late = [1000 * v / RATE for v in late[FIRST:]]
    return "pictures late by %s ms" % ", ".join("%+.0f" % statistics.median(late[i * len(late) // 4:(i + 1) * len(late) // 4]) for i in range(4))


def original_pictures(folder):
    """[(sample at which the game got it, picture)] with the calls of mwPlyGetCurFrm, which is what found a new picture"""
    calls, out = [], []
    for line in open(folder / "sound.tsv"):
        row = line.rstrip("\n").split("\t")
        if row[0] == "call" and row[3] == "picture":
            calls.append(int(row[2]))
        elif row[0] == "movie" and int(row[3]) >= 0:
            out.append((calls[bisect.bisect_left(calls, int(row[2])) - 1], int(row[3])))
    return out


def port_films(folder):
    """{flip of a film's first picture: [(samples of its sound that the mixer has played, picture)]}"""
    films, film = collections.OrderedDict(), None
    for line in open(folder / "movie.log"):
        if m := re.match(r"flip (\d+) .* frame index (\d+) .* played (\d+)", line):
            if m[2] == "0":
                film = films[int(m[1])] = []
            film.append((int(m[3]), int(m[2])))
    return films


def main():
    if len(sys.argv) != 2 or sys.argv[1].startswith("-"):
        print(__doc__)
        return 2
    out, iso = Path(sys.argv[1]), os.environ.get("P3VITA_ISO")
    if not iso:
        raise SystemExit("movie-sync: set P3VITA_ISO to the disc image")
    original, port = sound_cmp.Original(out / "original"), sound_cmp.Port(out / "port")
    calc = sound_cmp.Arithmetic(original, port)
    late = recording_after_log(calc)
    original.scenes = [s._replace(at=s.at + late, end=s.end and s.end + late) for s in original.scenes]
    pictures, films = original_pictures(out / "original"), port_films(out / "port")
    data = sound_cmp.disc.cvm(sound_cmp.disc.Disc(iso), "DATA")
    for name in [scene.name for scene in original.scenes]:
        track = Track(calc, data.read("SFD/%s.SFD" % name.split("@")[0].upper()))
        for label, side in (("PS2", original), ("port", port)):
            scene = next((s for s in side.scenes if s.name == name), None)
            if scene is None:
                print("%s %s: not recorded" % (name, label))
                continue
            end = scene.end or side.frames
            found = places(calc, track, side, scene.at, max(end, scene.at + 2 * track.frames))     # the port's log takes its times from the last sound call
            if not found:
                print("%s %s: not heard" % (name, label))
                continue
            if side is original:
                seen = [(at + late, n) for at, n in pictures if scene.at <= at + late < end]
                late_by = [at - n * PICTURE - min(found, key=lambda row: abs(row[0] + PIECE // 2 - n * PICTURE))[1] for at, n in seen]
            else:
                last = next((s.flip for s in port.scenes if s.flip > scene.flip), None)
                film = next((f for flip, f in films.items() if flip >= scene.flip and (last is None or flip < last)), [])
                late_by = [at - n * PICTURE for at, n in film]
            print("%s %s: %s; %s" % (name, label, level(found), lateness(late_by)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
