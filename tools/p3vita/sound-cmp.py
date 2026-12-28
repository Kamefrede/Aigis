#!/usr/bin/env python3
"""Records the sound of the PS2 original (PCSX2) and of the port (the Linux build) over the same scenes, and tells where they differ.

    sound-cmp.py route units.tsv E137_001,F007_002_402 > two.route          a route over units of sweep-list.py, in this order
    sound-cmp.py record two.route OUT --card SAVE --side original       needs P3VITA_PCSX2_ROOT, see pcsx2/play.py
    sound-cmp.py record two.route OUT --card SAVE --side port --game P3PC
    sound-cmp.py compare OUT [--spoil WHAT]

A scene is what a route plays between `log unit NAME begins` and `log unit NAME done`. OUT/original and OUT/port hold sound.wav and the logs: they are
the game's sound, so keep them out of git. The Linux build and the Vita build mix with the same code (src/platform/sound/p4snd_mixer.c).

compare prints for each scene: what only one side started, then for each music, voice and tone the difference in level (port less original, left and
right), its delay against the game's call, and swapped sides, then stretches where one side is silent. Exit code: 0 no fault, 1 faults or nothing to compare.

How: the sides do not run in lockstep, so nothing is compared by the clock. A start in one log is paired with the same start in the other. A stream's own
file, decoded from the disc (P3VITA_ISO), is looked for on each side (sound-cmp.c), so what plays over it does not matter: the level of each side against
the file gives the difference, and the wait from the call to the sound gives the delay. The game lowers the music under a voice, and the voices come at other
moments on each side: so a fade is held against the game's rule for it, and a level is taken where both sides have the same volume. The original's volume calls tell when a page that closes mutes its
voice. A tone is judged over all its plays, by the original's waveform, and its number of plays is no fault: steps and idle people are random.

--spoil changes the port's recording first, to show that a fault is found: mute-left, mute-right, swap, gain:DB, or with a scene and a source of the
report: gain:DB:NAME (during that sound), cut:NAME (silent from 0.3 s after its start), drop:NAME (never started), slow:NAME, deep:NAME, flat:NAME (its
fades take twice as long, go to a lower level, or are left out).
"""
import argparse
import array
import collections
import ctypes
import difflib
import importlib.util
import math
import os
import re
import shutil
import statistics
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "p3" / "tests"))
import disc  # noqa: E402

RATE = 48000

LEVEL_FAULT = 1.5               # dB
DELAY_FAULT = 0.10              # s
LOCATED, FOUND, SURE = 0.3, 0.5, 0.9     # the correlation of a waveform: far above chance in a long stretch, found in a piece, clear enough to measure alone
MUTE = -482                     # tenths of a dB: from here down the original's volume is 0
MIXER_JITTER = RATE // 50
ALONE = RATE // 4               # after a call: only its own play is on by then
EARLY = RATE // 10              # how far the original's times may be off
STREAM_DELAY = 2944       # samples from a stream's voice on to its first sound, half a block more or less
SURE_TONES = 3                  # plays that have to agree
JUDGED_TONES = 6                # plays that give a level: other sounds lie over some
SILENT, AUDIBLE = -75, -50      # dB: no sound at all, while the other side is at least this loud
SILENT_WINDOWS = 4              # of 100 ms
WINDOW = RATE // 10

MUSIC = "BGM:", "ENV:"

Start = collections.namedtuple("Start", "kind name flip at player", defaults=(None,))
Scene = collections.namedtuple("Scene", "name flip at end")
Match = collections.namedtuple("Match", "lag left right swapped")
Stream = collections.namedtuple("Stream", "original port track places pieces rooms")  # places: a Heard for each side
Piece = collections.namedtuple("Piece", "offset original port")   # each side: (likeness, products, squares, whether its volume is on the move)
Heard = collections.namedtuple("Heard", "at end likeness")      # where the start of a stream's file lies in a recording, and where the stream stops


# ---- recordings

def samples(wav):
    """The bytes of the `data` chunk; its length is not to be trusted when the writer was killed."""
    at = 12
    while wav[at:at + 4] != b"data":
        at += 8 + int.from_bytes(wav[at + 4:at + 8], "little")
    return wav[at + 8:]


class Side:
    def __init__(self, folder):
        self.folder = folder
        data = samples((folder / "sound.wav").read_bytes())
        self.pcm = array.array("h", data[:len(data) // 4 * 4])
        self.frames = len(self.pcm) // 2
        self.volumes = collections.defaultdict(list)    # {player or voice: [(sample, tenths of a dB)]}, only changes
        self.starts, self.scenes = self.read_logs()
        self.failed = {m[2] for m in UNIT.finditer(self.log()) if m[3] == "failed"}
        self.starts.sort(key=lambda s: s.at)

    @property
    def pointer(self):
        return ctypes.addressof(ctypes.c_int16.from_buffer(self.pcm))

    def set_volume(self, player, at, volume):
        """True when this mutes the player: a page that closes mutes its voice, which plays on unheard."""
        history = self.volumes[player]
        before = history[-1][1] if history else 0
        if volume != before or not history:
            history.append((at, volume))
        return volume <= MUTE < before


def scenes_from(marks):
    """[(flip, at, unit, what)] to scenes; one that has no end lasts to the end of the log."""
    scenes = []
    for i, (flip, at, unit, what) in enumerate(marks):
        if what == "begins":
            end = next((later[1] for later in marks[i + 1:] if later[2] == unit and later[3] in ("done", "failed")), None)
            scenes.append(Scene(unit, flip, at, end))
    return scenes


UNIT = re.compile(r"\[input_script\] log: flip=(\d+) unit (\S+) (begins|done|failed)")


def kind_of(start):
    """Which channel of the game a stream belongs to: the music, an event's effects, or the voices"""
    return start.name[:5] if start.name.startswith("VOL:") else "BGM"


def stream_name(text):
    return text.upper().split(";")[0]


class Original(Side):
    def read_logs(self):
        frames, starts, archives, self.stops = [], [], {}, collections.defaultdict(list)
        for line in open(self.folder / "sound.tsv"):
            row = line.rstrip("\n").split("\t")
            flip, at = int(row[1]), int(row[2])
            if row[0] == "frame":
                frames.append(at)
                continue
            if row[0] == "movie":
                continue
            values = row[4].split(",")
            if row[3] == "archive":
                archives[values[0]] = stream_name(values[1])
            elif row[3] == "stream":
                starts.append(Start("music", stream_name(values[1]), flip, at, values[0]))
            elif row[3] == "member":
                starts.append(Start("voice", "%s %s" % (archives.get(values[1], "?"), values[2]), flip, at, values[0]))
            elif row[3] == "stop":
                self.stops[values[0]].append((at, flip))
            elif row[3] == "volume":
                if self.set_volume(values[0], at, int(values[1])):
                    self.stops[values[0]].append((at, flip))
            elif row[3] == "play" and values[1:3] == ["0", "10"]:
                starts.append(Start("tone", "%s/%s" % (values[3], values[4]), flip, at))
        marks = [(int(m[1]), frames[min(int(m[1]), len(frames)) - 1], m[2], m[3]) for m in UNIT.finditer(self.log())]
        return starts, scenes_from(marks)

    def places(self, start, after):
        """[(middle, reach)] where a stream may start: a call that stops the player before it sounds leaves it unheard, and what sounds then is the next play"""
        first, last = start.at - EARLY, min(start.at + after, self.end(start, None))
        return [((first + last) // 2, (last - first) // 2)]

    def end(self, start, _heard):
        return next((at for at, _ in self.stops.get(start.player, []) if at > start.at), self.frames)

    def player(self, start, _heard):
        return start.player

    def stopped(self, start, _heard):
        return [at for at, _ in self.stops.get(start.player, [])]

    def calls_to_stop(self, start):
        return self.stops.get(start.player, [])

    def end_flip(self, start):
        return next((flip for at, flip in self.stops.get(start.player, []) if at > start.at), None)

    def log(self):
        return (self.folder / "play.log").read_text(errors="replace")


class Port(Side):
    """The port's log has the sample in the lines of the mixer, the frame in those of the script, and both where a stream's file is opened. A tone gets the
    sample of the mixer's answer to it. The event's own line `play adx se N` is no start: number 0 stops the channel."""

    LINE = re.compile(r"\[(snd|sdr) t=(\d+)\] (?:stream_play v=(\d+) on=(\d).*|(note_on))?|\[(open|member) flip=(\d+) t=(\d+)\] (\S+)(?: (\d+))?|"
                      r"\[sound\] id=4 sub=2 args=\d+,0,10,(\d+),(\d+)|\[input_script\] log: flip=(\d+) unit (\S+) (begins|done|failed)")

    VOLUME = re.compile(r"\[snd t=(\d+)\] stream_volume v=(\d+) volume=(-?\d+)")

    def read_logs(self):
        starts, marks, at, flip, self.plays, tone = [], [], 0, 0, [], None      # tone: the last one that has no answer yet
        self.mutes, self.players = [], {}
        for line in open(self.folder / "orpheus.log", errors="replace"):
            if m := self.VOLUME.match(line):
                at = int(m[1])
                if self.set_volume(m[2], at, int(m[3])):
                    self.mutes.append((at, m[2]))
                continue
            if not (m := self.LINE.match(line)):
                continue
            if m[1]:
                at = int(m[2])
                if m[3]:
                    self.plays.append((at, m[3], m[4] == "1"))
                elif m[5] and tone is not None:
                    starts[tone], tone = starts[tone]._replace(at=at), None
                continue
            flip = int(m[7] or m[13] or flip)
            if m[6] == "member":
                starts.append(Start("voice", "%s %s" % (stream_name(m[9]), m[10]), flip, int(m[8])))
            elif m[6] == "open" and stream_name(m[9]).endswith(".ADX"):
                starts.append(Start("music", stream_name(m[9]), flip, int(m[8])))
            elif m[11]:
                tone = len(starts)
                starts.append(Start("tone", "%s/%s" % (m[11], m[12]), flip, at))
            elif m[13]:
                marks.append((flip, at, m[14], m[15]))
        return starts, scenes_from(marks)

    def log(self):
        return (self.folder / "orpheus.log").read_text(errors="replace")

    def places(self, start, after):
        """The mixer plays a stream as soon as its voice is on, and the log tells when: ambient sounds are alike at many other places. What is on after the
        same file is opened again is that play."""
        last = min([start.at + after] + [s.at for s in self.starts if s.name == start.name and s.at > start.at])
        return [(at + STREAM_DELAY, MIXER_JITTER) for at, _, on in self.plays if on and start.at <= at < last]

    def stopped(self, start, heard):
        player = self.player(start, heard)
        return [at for at, voice, on in self.plays if voice == player and not on]

    @staticmethod
    def calls_to_stop(_start):
        """The mixer's log does not tell a call that finds the stream over"""
        return []

    def play_of(self, start, heard):
        """The place in `plays` of the stream that is heard from there, or None. It sounds up to 67 ms after its voice is on (src/platform/sound/axrna.c).
        A page may start a voice and an effect at once: then the one on the player that the game has for the nearest other start of the kind."""
        near = [(abs(at + STREAM_DELAY - heard), i) for i, (at, _, on) in enumerate(self.plays) if on and abs(at + STREAM_DELAY - heard) <= MIXER_JITTER]
        if len({self.plays[i][1] for _, i in near}) > 1:
            usual = min(((abs(at - start.at), player) for at, player in self.known_players(kind_of(start)) if at != start.at), default=(0, None))[1]
            near = [one for one in near if self.plays[one[1]][1] == usual] or near
        return min(near, default=(0, None))[1]

    def known_players(self, kind):
        """[(sample of the call, player)] of the starts of a kind that have one play alone after them"""
        if kind not in self.players:
            self.players[kind] = []
            for start in self.starts:
                if start.kind != "tone" and kind_of(start) == kind:
                    plays = {voice for at, voice, on in self.plays if on and start.at <= at < start.at + ALONE}
                    self.players[kind] += [(start.at, voice) for voice in plays if len(plays) == 1]
        return self.players[kind]

    def player(self, start, heard):
        i = self.play_of(start, heard)
        return None if i is None else self.plays[i][1]

    def end(self, start, heard):
        if (i := self.play_of(start, heard)) is None:
            return self.frames
        begin, voice, _ = self.plays[i]
        ends = [at for at, other, on in self.plays[i + 1:] if other == voice and not on][:1] + [at for at, other in self.mutes if other == voice and at > begin][:1]
        return min(ends, default=self.frames)


# ---- the disc

class Tracks:
    """The streams' own files, as the disc has them: what a sound is, without the sounds that play over it."""

    PLACES = {"BGM": ("BGM", ("",)), "VOL": ("DATA", ("SOUND/", "SOUND/VOICE/", "SOUND2/EVENT/", "SOUND2/BATTLE/"))}    # the logs name no folder

    def __init__(self, calc, path):
        self.calc, self.disc, self.made = calc, disc.Disc(path), {}

    @staticmethod
    def find(volume, paths):
        for path in paths[:-1]:
            try:
                return volume.find(path)
            except disc.DiscError:
                pass
        return volume.find(paths[-1])

    def data(self, name):
        prefix, rest = name.split(":")
        label, folders = self.PLACES[prefix]
        path, *member = rest.split()
        volume = disc.cvm(self.disc, label)
        at, size = self.find(volume, [folder + path for folder in folders])
        if member:
            volume.fh.seek(at + 8 + 8 * int(member[0]))     # AFS: magic, count, then the place and size of each member
            place, size = struct.unpack("<II", volume.fh.read(8))
            at += place
        volume.fh.seek(at)
        return volume.fh.read(size)

    def has_voices(self, scene):
        """Whether the disc has the voices of an event: E110_001 speaks from V110001.AFS. The game calls for them all the same, and the driver refuses."""
        event = re.fullmatch(r"E(\d{3})_(\d{3})", scene)
        try:
            return not event or bool(disc.cvm(self.disc, "DATA").find("SOUND/V%s%s.AFS" % event.groups()))
        except disc.DiscError:
            return False

    def track(self, name, frames):
        if name not in self.made or self.made[name].frames < frames and self.made[name].loops:
            self.made[name] = Track(self.calc, self.data(name), frames)
        return self.made[name]


class Track:
    """An ADX file as 48 kHz stereo. One that loops is laid out up to `frames`."""

    def __init__(self, calc, data, frames):
        start = struct.unpack_from(">H", data, 2)[0] + 4
        coding, block, bits, channels, rate, total, cutoff, version = struct.unpack_from(">4BIIHB", data, 4)
        if data[:2] != b"\x80\0" or (coding, block, bits) != (3, 18, 4) or channels > 2:
            raise SystemExit("an ADX file of a kind that is not known")
        self.channels = channels
        blocks = min(-(-total // 32), (len(data) - start) // (18 * channels))
        pcm = array.array("h", bytes(2 * 32 * blocks * channels))
        calc.c.sound_adx(data[start:], blocks, channels, rate, cutoff, self.address(pcm))
        del pcm[total * channels:]
        table = 0x24 if version == 4 else 0x18
        flag, first, _, last = struct.unpack_from(">IIII", data, table) if start - 6 >= table + 20 else (0, 0, 0, 0)
        self.loops = bool(flag) and last > first
        if self.loops:
            del pcm[last * channels:]
            loop = pcm[first * channels:]
            while len(pcm) // channels * RATE // rate < frames:
                pcm += loop
        self.frames = len(pcm) // channels * RATE // rate
        self.pcm = array.array("h", bytes(4 * self.frames))
        self.pointer = self.address(self.pcm)
        calc.c.sound_resample(self.address(pcm), len(pcm) // channels, channels, rate, self.pointer, self.frames)

    @staticmethod
    def address(samples):
        return ctypes.addressof(ctypes.c_int16.from_buffer(samples))


# ---- arithmetic

class Arithmetic:
    def __init__(self, original, port):
        self.o, self.p = original, port
        with tempfile.TemporaryDirectory() as folder:
            built = os.path.join(folder, "sound-cmp.so")
            subprocess.run(["cc", "-O3", "-ffast-math", "-march=native", "-shared", "-fPIC", HERE / "sound-cmp.c", "-o", built, "-lm"], check=True)
            self.c = ctypes.CDLL(built)
        p, n = ctypes.c_void_p, ctypes.c_long
        self.c.sound_find.restype, self.c.sound_find.argtypes = ctypes.c_double, [p, n, n, p, n, n, n, n, p]
        self.c.sound_products.restype, self.c.sound_products.argtypes = None, [p, n, n, p, n, n, n, p, p]
        self.c.sound_levels.restype, self.c.sound_levels.argtypes = None, [p, n, n, p]
        self.c.sound_adx.restype, self.c.sound_adx.argtypes = None, [ctypes.c_char_p, n, ctypes.c_int, ctypes.c_int, ctypes.c_int, p]
        self.c.sound_resample.restype, self.c.sound_resample.argtypes = None, [p, n, ctypes.c_int, ctypes.c_int, p, n]
        self.c.sound_pcsx2_filter.restype, self.c.sound_pcsx2_filter.argtypes = None, [p, n]
        self.c.sound_loudness.restype, self.c.sound_loudness.argtypes = ctypes.c_double, [p, n, n]
        self.bands, self.window = self.c.sound_bands(), self.c.sound_window()

    def find(self, a, at, b, guess, length, reach):
        """(correlation, position in b) of a piece of a."""
        found = ctypes.c_long()
        likeness = self.c.sound_find(a.pointer, a.frames, at, b.pointer, b.frames, guess, length, reach, ctypes.byref(found))
        return likeness, found.value

    def products(self, a, at, b, there, length):
        products, squares = (ctypes.c_double * 4)(), (ctypes.c_double * 4)()
        self.c.sound_products(a.pointer, a.frames, at, b.pointer, b.frames, there, length, products, squares)
        return list(products), list(squares)

    def loudness(self, side, at):
        return self.c.sound_loudness(side.pointer, side.frames, at)

    def levels(self, side, at):
        """[[whole, band...] of the left, of the right]"""
        out = (ctypes.c_float * (2 * (1 + self.bands)))()
        self.c.sound_levels(side.pointer, side.frames, at, out)
        return [out[:1 + self.bands], out[1 + self.bands:]]


def decibels(ratio):
    return 20 * math.log10(max(ratio, 1e-3))


def gains(pieces):
    """(left dB, right dB, swapped) from [(products, squares)]: how much of the original's waveform the port's has. A side the original leaves empty is None."""
    products, squares = ([sum(column) for column in zip(*rows)] for rows in zip(*pieces))
    loud = max(squares[0], squares[1])
    sides = [decibels(max(products[3 * c], 0) / squares[c]) if squares[c] > loud / 1000 else None for c in (0, 1)]

    def likeness(a, b):
        return products[2 * a + b] / ((squares[a] * squares[2 + b]) ** 0.5 + 1e-9)
    return sides[0], sides[1], likeness(0, 1) + likeness(1, 0) > likeness(0, 0) + likeness(1, 1) + 0.2


# ---- comparison

TONE_LENGTH, TONE_REACH = int(0.2 * RATE), int(0.1 * RATE)
# Samples: the longest stretch that is looked for, a piece that is measured, and the way from one to the next.
SEARCHED = {"music": 2 * RATE, "voice": RATE}
PIECE = {"music": RATE, "voice": RATE // 4}
STEP = {"music": 2 * RATE, "voice": RATE // 4}
SHORTEST = RATE * 3 // 20
GAME_FRAME = RATE * 2 / 59.94    # samples
USUAL_WAIT = RATE // 5          # from the call to the sound
REACHES = 3 * RATE // 2, 12 * RATE      # after the call: where a stream mostly is, then as far as a slow disc can put it
DRIFT = RATE // 500
LONGEST = 300 * RATE
ROOM_ENOUGH = RATE              # a voice that lasts that long has the music at its lower level
DISC_ROOM = RATE * 3 // 2       # a stream that has less until the next one, on either side, may be over before the disc gives it: a page that is turned at once
AGREE = RATE // 1000            # three pieces of a stream that are found this close to one start are no chance, however much plays over them
LOST = -20                      # dB of the file: not there
FADE_STEP = RATE // 5           # samples: a longer stand of the volume parts two fades
SMALL_FADE = 10                 # tenths of a dB
JUMP = 0.4                      # s: of a fade that the end of a stream cuts, too little to tell
FADE_FAULT, FADE_PART = 0.1, 0.1        # s, and of the length: the longer of the two
LONG_WAY, END_DELAY = 20, 10    # passes: the 25 of H_Snd_StartChannel less the 5 of a start at once, and the end delay of H_Snd_Init
PASS, PASSES = RATE * 1001 // 30000, 2  # samples between two changes of a fade, and how many of them two fades may lie apart
HASTY = RATE * 6 // 10
STANDS_OUT = 6                  # dB
END_FAULT = RATE // 2
PAUSE = RATE * 3 // 2           # after a voice: the music has come back by more than 1 dB
SAME_VOLUME = 5                 # tenths of a dB
SCENE_END, CALL = "the end of the scene", "a call"
FADE = 0.7                      # dB between the halves of a piece: its volume is on the move


def match_tone(calc, original, port):
    """Listens for one tone of the original's recording in the port's."""
    if calc.loudness(calc.o, original.at) <= AUDIBLE:
        return None
    likeness, there = calc.find(calc.o, original.at, calc.p, port.at, TONE_LENGTH, TONE_REACH)
    if likeness < SURE:
        return None
    return Match(there - original.at, *gains([calc.products(calc.o, original.at, calc.p, there, TONE_LENGTH)]))


def loudest(calc, track, offsets, length):
    """The three of the pieces that are easiest to find; none of a file, or a part of it, that is silent."""
    loud = {at: calc.loudness(track, at + length // 3) for at in offsets}
    return sorted((at for at in loud if loud[at] > AUDIBLE), key=lambda at: -loud[at])[:3]


def locate(calc, track, kind, side, start, room):
    """A Heard, or None. `room`: samples from the call to the next stream of the kind."""
    played = min(track.frames, room - USUAL_WAIT)
    for after in REACHES:
        length = min(SEARCHED[kind], played)
        places = side.places(start, after)
        if not places:
            continue
        while length >= SHORTEST:
            last = min(played, 30 * RATE) - length
            offsets = loudest(calc, track, range(0, last + 1, length // 2), length)
            if not offsets:
                break
            likeness, there, offset = max((*calc.find(track, at, side, place + at, length, reach), at) for at in offsets for place, reach in places)
            if likeness >= (LOCATED if length >= RATE else FOUND):
                heard = there - offset
                return Heard(heard, side.end(start, heard), likeness)
            apart = loudest(calc, track, range(0, last + 1, length), length)
            covered = [max((*calc.find(track, at, side, place + at, length, reach), at) for place, reach in places) for at in apart]
            starts = [there - at for _, there, at in covered]
            if len(starts) == 3 and max(starts) - min(starts) < AGREE:
                heard = sorted(starts)[1]
                return Heard(heard, side.end(start, heard), max(covered)[0])
            length //= 2
    return None


def listen(calc, kind, original, port, rooms, skip, frames):
    """A Stream. `skip`: samples of it that lie before the scene; `rooms`: how long each side has for it, from the call."""
    track = calc.tracks.track(original.name, frames)
    rooms[0] = min(rooms[0], calc.o.end(original, None) - original.at)
    # The port's log does not have a mute, which comes in the same game frame. The original's frames last longer while it loads.
    if (flip := calc.o.end_flip(original)) is not None:
        rooms[1] = min(rooms[1], int((flip - original.flip) * GAME_FRAME))
    places = [locate(calc, track, kind, side, start, room) for side, start, room in ((calc.o, original, rooms[0]), (calc.p, port, rooms[1]))]
    if None in places:
        return Stream(original, port, track, places, [], rooms)
    last = min(track.frames, *(min(place.end, start.at + room) - place.at for place, start, room in zip(places, (original, port), rooms)))
    piece = min(PIECE[kind], max(last * 2 // 3, SHORTEST))      # a short file has no second
    pieces = []
    for offset in range(skip, last - piece + 1, STEP[kind]):
        if calc.loudness(track, offset) > AUDIBLE:
            sides = []
            for side, place in zip((calc.o, calc.p), places):
                likeness, there = calc.find(track, offset, side, place.at + offset, piece, DRIFT)
                half = piece // 2
                first, second = (gains([calc.products(track, offset + at, side, there + at, half)])[:2] for at in (0, half))
                fades = any(a is not None and b is not None and abs(a - b) > FADE for a, b in zip(first, second))
                sides.append((likeness, *calc.products(track, offset, side, there, piece), fades))
            pieces.append(Piece(offset, *sides))
    return Stream(original, port, track, places, pieces, rooms)


def pair_streams(ours, theirs):
    """As pair(), but the music and the voices each by themselves: which of the two comes first when a page brings both hangs on the disc.
    What starts in one frame, each on its own channel, is in no order either."""
    found = [], [], []
    for kind in ("music", "voice"):
        for some, more in zip(found, pair(*[sorted((s for s in starts if s.kind == kind), key=lambda s: (s.flip, s.name)) for starts in (ours, theirs)])):
            some += more
    found[0].sort(key=lambda both: both[0].at)
    return found


def pair(ours, theirs):
    """([(original, port)], only the original's, only the port's), in order."""
    pairs, only_o, only_p = [], [], []
    blocks = difflib.SequenceMatcher(None, [s[:2] for s in ours], [s[:2] for s in theirs], autojunk=False)
    for what, a, b, c, d in blocks.get_opcodes():
        if what == "equal":
            pairs += zip(ours[a:b], theirs[c:d])
        else:
            only_o += ours[a:b]
            only_p += theirs[c:d]
    return pairs, only_o, only_p


def calibrate(calc):
    """PCSX2's recording starts a little after its log. A tone sounds at once on both sides, so the tones tell by how much. Sets the original's times right."""
    lags = []
    for o, p in pair(*[[s for s in side.starts if s.kind == "tone"] for side in (calc.o, calc.p)])[0]:
        likeness, there = calc.find(calc.p, p.at, calc.o, o.at, RATE // 10, RATE // 2)
        if likeness >= SURE:
            lags.append(there - o.at)
    if len(lags) < SURE_TONES:
        raise SystemExit("too few tones are heard on both sides to lay the original's log over its recording")
    late = round(statistics.median(lags))
    print("the original's recording starts %.0f ms after its log, by %d tones" % (-late / RATE * 1000, len(lags)))
    calc.o.starts = [s._replace(at=s.at + late) for s in calc.o.starts]
    calc.o.stops = {player: [(at + late, flip) for at, flip in stops] for player, stops in calc.o.stops.items()}
    calc.o.volumes = {player: [(at + late, volume) for at, volume in history] for player, history in calc.o.volumes.items()}
    calc.o.scenes = [s._replace(at=s.at + late, end=s.end and s.end + late) for s in calc.o.scenes]


class Report:
    def __init__(self):
        self.faults, self.lines = [], []
        self.kinds = []         # of each fault, a text that is the same when it comes again in another recording
        self.streams = self.judged = 0      # how many both sides start, and of how many the level is compared

    def head(self, text):
        self.lines.append(text)

    def fault(self, text, kind):
        self.faults.append(text)
        self.kinds.append(kind)
        self.lines.append("  FAULT  " + text)

    def line(self, text):
        self.lines.append("         " + text)


def check_level(report, name, left, right, swapped, note):
    known = [g for g in (left, right) if g is not None]
    text = "%s: left %s, right %s dB%s" % (name, *("-" if g is None else "%+.1f" % g for g in (left, right)), note)
    if swapped:
        report.fault(text + ": left and right are swapped", name.split(" (")[0] + " swapped")
    elif any(abs(g) >= LEVEL_FAULT for g in known):
        sides = [side for side, g in (("left", left), ("right", right)) if g is not None and abs(g) >= LEVEL_FAULT]
        worst = max(known, key=abs)
        report.fault("%s: %s %s" % (text, " and ".join(sides), "too soft, one or both nearly silent" if worst < -20 else "too soft" if worst < 0 else "too loud"),
                     name.split(" (")[0] + (" too soft" if worst < 0 else " too loud"))
    else:
        report.line(text)


def compare_scene(calc, scene_o, scene_p, report):
    ends = [s.end or side.frames for s, side in ((scene_o, calc.o), (scene_p, calc.p))]
    inside = [[s for s in side.starts if scene.at <= s.at < end] for side, scene, end in ((calc.o, scene_o, ends[0]), (calc.p, scene_p, ends[1]))]
    whole = scene_o.end is not None and scene_p.end is not None
    report.head("%s: original frames %d.., %.1f s; port frames %d.., %.1f s%s" % (scene_o.name, scene_o.flip, (ends[0] - scene_o.at) / RATE, scene_p.flip,
          (ends[1] - scene_p.at) / RATE, "" if whole else "; one side ended early, only what both played is compared"))

    streams = [[s for s in starts if s.kind != "tone"] for starts in inside]
    streams[0] = name_archives(streams[0], streams[1])
    unnamed = [s for s in streams[0] if s.name.startswith("? ")]
    if unnamed and not calc.tracks.has_voices(scene_o.name):
        streams[0] = [s for s in streams[0] if s not in unnamed]
        report.line("%d calls for a voice of this scene, which has no archive on the disc: nothing to hear" % len(unnamed))
    pairs, only_o, only_p = pair_streams(*streams)
    if not whole and pairs:
        only_o = [s for s in only_o if s.at < pairs[-1][0].at]
        only_p = [s for s in only_p if s.at < pairs[-1][1].at]
    for s in only_o:
        report.fault("%s %s: missing, the original starts it at frame %d" % (s.kind, s.name, s.flip), "%s %s one side" % (s.kind, s.name))
    for s in only_p:
        report.fault("%s %s: extra, the port starts it at frame %d" % (s.kind, s.name, s.flip), "%s %s one side" % (s.kind, s.name))

    # The music that already plays when the scene starts goes on in it.
    running = [next((s for s in reversed(side.starts) if s.kind == "music" and s.at < scene.at), None) for side, scene in ((calc.o, scene_o), (calc.p, scene_p))]
    jobs = [(o, p, 0) for o, p in pairs]
    if all(running) and running[0].name == running[1].name:
        jobs.insert(0, (*running, max(scene_o.at - running[0].at, scene_p.at - running[1].at, 0)))
    streams_heard = []
    for o, p, skip in sorted(jobs, key=lambda job: job[0].kind):
        rooms = [next((s.at for s in starts if s.kind == o.kind and s.at > mine.at and s.name.startswith(MUSIC + ("VOL:V",))), end) - mine.at
                 for starts, mine, end in ((streams[0], o, ends[0]), (streams[1], p, ends[1]))]
        streams_heard.append(listen(calc, o.kind, o, p, rooms, skip, min(max(rooms), LONGEST)))
    voices = [stream for stream in streams_heard if stream.original.kind == "voice" and None not in stream.places]
    for stream in streams_heard:
        compare_stream(calc, stream, report)
        if stream.original.kind == "voice":
            compare_voice(stream, report)
        if None not in stream.places:
            compare_course(calc, stream, ends, voices, hasty_voices(pairs), report)
            compare_end(calc, stream, ends, report)
    heard = [stream for stream in streams_heard if stream.pieces]

    compare_tones(calc, inside, whole, report)
    compare_silence(calc, heard, report)
    compare_windows(calc, heard, report)


def name_archives(ours, theirs):
    """An archive that the original opened before its log starts has no name there: the port's start of the same member, in turn, gives it."""
    named = []
    for s in ours:
        if s.name.startswith("? "):
            turn = sum(other.name.split()[-1] == s.name[2:] for other in named if other.kind == "voice")
            same = [other.name for other in theirs if other.kind == "voice" and other.name.endswith(" " + s.name[2:])]
            s = s._replace(name=same[turn] if turn < len(same) else s.name)
        named.append(s)
    return named


def sounds_alike(calc, stream, wait):
    """Whether both sides are about as loud where a short file is due, and louder than right before it"""
    peaks = [[max(calc.loudness(side, start.at + wait + at) for at in range(first, first + 3 * WINDOW, WINDOW // 4)) for first in (-WINDOW // 2, -5 * WINDOW)]
             for side, start in ((calc.o, stream.original), (calc.p, stream.port))]
    return abs(peaks[0][0] - peaks[1][0]) < LEVEL_FAULT and all(due > before + STANDS_OUT for due, before in peaks)


def as_loud_under_cover(calc, stream):
    """Whether a file that only one side lets find lies in the other as well, where it is due and as loud, under sounds that hide its waveform"""
    levels = []
    length = min(stream.track.frames, PIECE[stream.original.kind])
    for side, start, place in zip((calc.o, calc.p), (stream.original, stream.port), stream.places):
        due = [(place.at, DRIFT)] if place else side.places(start, REACHES[0])
        likeness, there = max((calc.find(stream.track, 0, side, at, length, reach) for at, reach in due), default=(0, 0))
        if likeness < LOCATED:
            return False
        levels.append(max(g for g in gains([calc.products(stream.track, 0, side, there, length)])[:2] if g is not None))
    return abs(levels[0] - levels[1]) < 2 * LEVEL_FAULT


def same_volume(calc, stream, piece):
    """Whether the game had the stream at the same volume on both sides, all through a piece: the voices over the music come at other times"""
    volumes = []
    for side, start, place in zip((calc.o, calc.p), (stream.original, stream.port), stream.places):
        history = side.volumes.get(side.player(start, place.at), [])
        first, last = place.at + piece.offset, place.at + piece.offset + PIECE[start.kind]
        volumes += [volume_at(history, first)] + [volume for at, volume in history if first < at < last]
    return max(volumes) - min(volumes) <= SAME_VOLUME


def compare_stream(calc, stream, report):
    o, p, places, pieces = stream.original, stream.port, stream.places, stream.pieces
    report.streams += 1
    name = "%s %s (frame %d, port %s)" % (o.kind, o.name, o.flip, p.flip)
    if None in places:
        there = next((place for place in places if place), None)
        if there and stream.track.frames < RATE and sounds_alike(calc, stream, there.at - (o, p)[places.index(there)].at):
            report.line("%s: a short sound, found by its waveform only in the %s, but as loud in both at its time" % (name, "original" if places[0] else "port"))
            return
        if there and as_loud_under_cover(calc, stream):
            report.line("%s: clear only in the %s, but as loud in the other under other sounds" % (name, "original" if places[0] else "port"))
            return
        if there and there.likeness >= FOUND and min(stream.rooms) >= DISC_ROOM:
            report.fault("%s: heard only in the %s (likeness %.2f)" % (name, "original" if places[0] else "port", there.likeness), "%s %s unheard" % (o.kind, o.name))
        else:
            report.line("%s: quiet, covered or cut short, not judged" % name)
        return
    waits = [(place.at - start.at) / RATE for place, start in zip(places, (o, p))]
    clear = [piece for piece in pieces if min(piece.original[0], piece.port[0]) >= FOUND and not piece.original[3] and not piece.port[3] and same_volume(calc, stream, piece)]
    when = "heard %.0f ms after the call, port %.0f ms" % (1000 * waits[0], 1000 * waits[1])
    if clear:
        report.judged += 1
        sides = [[gains([piece[side][1:3]]) for piece in clear] for side in (1, 2)]
        middle = [statistics.median(known) if (known := [b[c] - a[c] for a, b in zip(*sides) if a[c] is not None and b[c] is not None]) else None for c in (0, 1)]
        swapped = [sum(g[2] for g in side) > len(clear) / 2 for side in sides]
        file = statistics.median(max(g[:2], key=lambda v: -99 if v is None else v) for g in sides[0])
        check_level(report, name, *middle, swapped[0] != swapped[1], ", %d pieces, the original at %+.1f dB of the file, %s" % (len(clear), file, when))
    else:
        report.line("%s: covered or fading, level not judged, %s" % (name, when))
    longer = [waits_for_old_music(side, start, place.at) for side, start, place in zip((calc.o, calc.p), (o, p), places)]
    if longer[0] != longer[1]:
        waits[longer.index(True)] -= LONG_WAY * PASS / RATE
        report.line("%s: the music before it still plays at the call in the %s only, so there it waits %d passes more" % (name, "original" if longer[0] else "port", LONG_WAY))
    if waits[1] - waits[0] >= DELAY_FAULT:
        report.fault("%s: %.0f ms late" % (name, 1000 * (waits[1] - waits[0])), "%s %s late" % (o.kind, o.name))


class Fade:
    """A run of volume steps in one direction"""

    def __init__(self, at, start, volume):
        self.at, self.start, self.steps = at, start, [(at, volume)]
        self.rests = self.entering = False      # the volume stays where the fade ends; it may have begun before the stream

    @property
    def end(self):
        return self.steps[-1][0]

    @property
    def to(self):
        return self.steps[-1][1]

    @property
    def seconds(self):
        return (self.end - self.at) / RATE

    @property
    def size(self):
        return abs(self.to - self.start)

    def __str__(self):
        return "%+.1f to %+.1f dB in %.2f s" % (self.start / 10, self.to / 10, self.seconds)


def fades(history, first, last):
    """[Fade] between two samples: the runs of the volume in one direction, small ones left out. The driver changes the volume in steps, one each server pass."""
    known = [(at, max(volume, MUTE)) for at, volume in history]
    level = next((volume for at, volume in reversed(known) if at <= first), 0)
    found = []
    for at, volume in known:
        if first < at < last:
            if found and at - found[-1].end < FADE_STEP and (volume > level) == (found[-1].to > found[-1].start):
                found[-1].steps.append((at, volume))
            else:
                found.append(Fade(at, level, volume))
            level = volume
    for fade, following in zip(found, [later.at for later in found[1:]] + [last]):
        fade.rests, fade.entering = following - fade.end > FADE_STEP, fade.at - first < FADE_STEP
    return [fade for fade in found if fade.size >= SMALL_FADE]


def amplitude(volume):
    return 10 ** (volume / 200) if volume > MUTE else 0


# What the game does to the volume of a stream, by the driver's own numbers (H_Snd_Init in decomp/src/h_snd.c, func_005353a8 in src/cri/nadx_acs.c):
# while a voice plays the music goes to LOWERED under its own level in LOWER passes, without one it comes back in RAISE passes. A fade goes evenly in
# amplitude. One that starts on the way takes a time that hangs on the level there only.
LOWERED, LOWER, RAISE = 60, 15, 180     # tenths of a dB, server passes
LEVELS = 0, -30, -50            # the levels that the game gives a stream
Course = collections.namedtuple("Course", "cause target passes")


def courses(start, level, entering):
    """What the game may do to a volume at `start` whose own level is `level`"""
    below = level - start
    if below < LOWERED - 1:
        yield Course("lowered for a voice", level - LOWERED, max(0, LOWER - below * RAISE // LOWERED))
        if entering:
            yield Course("lowered for a voice before", level - LOWERED, LOWER * (amplitude(-below) - amplitude(-LOWERED)) / (1 - amplitude(-LOWERED)))
    if below > 1:
        yield Course("raised after a voice", level, RAISE * (1 - amplitude(-below)) / (1 - amplitude(-LOWERED)))
        yield Course("raised after a short voice", level, max(0, LOWER - below * LOWER // LOWERED))


def follows(steps, start, course):
    """How many of the steps go along a course, give or take PASSES"""
    first, high, low = steps[0][0], amplitude(start), amplitude(course.target)
    best = 0
    for shift in range(-PASSES, PASSES + 1):
        kept = 0
        for at, volume in steps:
            passed = (at - first) / PASS + 1 + shift
            due = high + (low - high) * min(max(passed / course.passes, 0), 1) if course.passes else low
            if abs(volume - max(10 * decibels(due), MUTE)) > SMALL_FADE:
                break
            kept += 1
        best = max(best, kept)
    return best


def explain(fade, level):
    """[Course] that a fade follows, or None: at most two, as a voice may end while the music is still lowered for it, or begin"""
    steps, start, found = fade.steps, fade.start, []
    while steps and len(found) < 2:
        kept, course = max(((follows(steps, start, course), course) for course in courses(start, level, fade.entering)), default=(0, None), key=lambda one: one[0])
        if not kept:
            return None
        found.append(course)
        start, steps = steps[kept - 1][1], steps[kept:]
    return None if steps or fade.rests and abs(fade.to - found[-1].target) > SMALL_FADE else found


# A fade that the game asks for lies over that: the driver adds both in dB (func_00534888 in src/cri/acssnd.c). It goes from the level to nothing, evenly in
# amplitude too, in one of the lengths that the game's code gives H_Snd_StopBgmFade; an event always gives the first (evtMainPlayInstantChild).
ASKED = 120, 90, 30, 20, 10     # server passes
NEARLY_OVER = 12                # passes before the end of such a fade: from here on one pass is more than half a dB
TURNS = 4                       # how often a voice may begin or end while it lasts
CLEAR_TURN, UNSEEN = 5, 40      # passes
# The next music asked for while such a fade lasts begins it anew: from where it is to nothing in NEXT_MUSIC passes (H_Snd_StartChannel, func_00534488).
# The one call comes from the event's timeline, the other from a page of its text, so the way between them differs from play to play.
NEXT_MUSIC = 30
CLOSE = 3                       # tenths of a dB: with two lengths and a free start, SMALL_FADE lets a fade a third too long through


def soon_lowered(start, level):
    """The time to lower a music again hangs on each tenth of a dB while it is nearly back, which is finer than a turn is known under an asked fade"""
    return [Course("lowered for a voice", level - LOWERED, passes) for passes in range(0, LOWER, 3)] if 0 <= level - start <= SMALL_FADE else []


def keeps_to_rule(steps, level, close=SMALL_FADE):
    """Whether the volume that is left without an asked fade, one step each pass, stands still or goes along the courses. A turn shows only once it has gone
    SMALL_FADE, so it is looked for up to UNSEEN passes before."""
    known = {(0, level), (0, level - LOWERED), (0, round(steps[0][1]))}      # (the step of a turn, the volume there)
    for _ in range(TURNS + 1):
        turns = set()
        for first, start in known:
            for course in (Course("as it is", start, 0), *courses(start, level, True), *soon_lowered(start, level)):
                high, low = amplitude(start), amplitude(course.target)
                due = [10 * decibels(high + (low - high) * min((i + 1) / course.passes, 1)) if course.passes else course.target for i in range(len(steps) - first)]
                kept = next((i for i, volume in enumerate(due) if abs(volume - steps[first + i][1]) > close), len(due))
                if kept == len(due):
                    return True
                turns.update((first + i, 3 * round(due[i - 1] / 3)) for i in range(kept, max(kept - UNSEEN, CLEAR_TURN) - 1, -2) if i)
        known = turns
    return False


def asked_fades(history, first, last, level):
    """{passes: (its start, [Fade] before it that no rule explains)} of the asked fades that may end a stream: without one of these the rest of the volume keeps to
    the rule. The first pass of a long one is less than a tenth of a dB, so it may not show. The longest that ends in silence; a stream that is cut off before that may fit more than one."""
    moves = [at for at, _ in history if first < at < last]
    silent = next((at for at in moves if volume_at(history, at) <= MUTE), None)
    found = {}
    for passes in ASKED:
        length = passes * PASS
        near = [at - before * PASS for at in moves for before in (1, 2) if (abs(at + length - silent) <= (PASSES + 1) * PASS if silent else at + length + PASSES * PASS > last)]
        for start in near:
            until = min(start + length - NEARLY_OVER * PASS, last)
            steps = [(at, volume_at(history, at) - 10 * decibels(1 - (at - start) / length)) for at in
                     (start + PASS * i for i in range(1, int((until - start) / PASS) + 1))]
            if len(steps) < CLEAR_TURN or not all(level - LOWERED - SMALL_FADE <= volume <= level + SMALL_FADE for _, volume in steps) or not keeps_to_rule(steps, level):
                continue
            left = [fade for fade in fades(history, first, start) if explain(fade, level) is None]
            if passes not in found or len(left) < len(found[passes][1]):
                found[passes] = start, left
        if silent and found:
            break
    return found


def cut_fade(history, first, last, level):
    """(start, [Fade] before it that no rule explains) of the event's fade that the next music makes shorter, or None"""
    moves = [at for at, _ in history if first < at < last]
    silent = next((at for at in moves if volume_at(history, at) <= MUTE), None)
    if silent is None:
        return None
    length, rest = ASKED[0] * PASS, NEXT_MUSIC * PASS
    for cut in (silent - rest, silent - rest - PASS, silent - rest + PASS):
        for start in sorted({at - before * PASS for at in moves for before in (1, 2) if silent - length < at - before * PASS < cut - CLEAR_TURN * PASS}):
            def left(at):
                there = 1 - (min(at, cut) - start) / length
                return there * (1 - max(at - cut, 0) / rest)
            steps = [(at, volume_at(history, at) - 10 * decibels(left(at))) for at in
                     (start + PASS * i for i in range(1, int((silent - NEARLY_OVER * PASS - start) / PASS) + 1))]
            if all(level - LOWERED - SMALL_FADE <= volume <= level + SMALL_FADE for _, volume in steps) and keeps_to_rule(steps, level, CLOSE):
                return start, [fade for fade in fades(history, first, start) if explain(fade, level) is None]
    return None


def own_level(fades_of_both):
    """The level that the game gave a stream: the one that explains most"""
    return max(LEVELS, key=lambda level: sum(explain(fade, level) is not None for fade in fades_of_both))


def same_fade(one, other, level):
    """Whether two fades that the scene itself asks for, or that no rule explains, are the same"""
    if (one.to > one.start) != (other.to > other.start):
        return False
    if one.to < min(one.start, level - LOWERED - SMALL_FADE):
        # to silence, evenly in amplitude: what the volume was before does not matter, and the end of the scene may cut it
        return abs(silent_after(one) - silent_after(other)) <= max(FADE_FAULT, FADE_PART * silent_after(one))
    return abs(one.to - other.to) < SMALL_FADE and abs(one.start - other.start) < SMALL_FADE and abs(one.seconds - other.seconds) <= max(FADE_FAULT, FADE_PART * one.seconds)


def silent_after(fade):
    """Seconds from the start of a fade to silence at its speed"""
    gone = amplitude(fade.start) - amplitude(fade.to)
    return fade.seconds * amplitude(fade.start) / gone


def hasty_voices(pairs):
    """For each side [(first, last sample)] around the voices that the next one cuts at once, on either side. Whether such a voice sounds at all, and so what
    the music under it does, hangs on a few frames of the disc and of the page's turn."""
    voices = [pair for pair in pairs if pair[0].kind == "voice"]
    cut = [(one, following) for one, following in zip(voices, voices[1:]) if min(b.at - a.at for a, b in zip(one, following)) < HASTY]
    return [[(one[side].at, following[side].at + HASTY) for one, following in cut] for side in (0, 1)]


def waits_for_old_music(side, start, heard):
    """Whether the player still had the music before it when the game asked for this one. The driver stops a player END_DELAY after its music is silent. A call
    before that waits for the stop, opens the new file with it, and lets it wait LONG_WAY more than a call that finds the player stopped (ACSSND_Start in
    src/cri/acssnd.c). A scene that loads faster meets the fade of the scene before, so the sides may differ in it."""
    silent = next((at for at, volume in reversed(side.volumes.get(side.player(start, heard), [])) if volume <= MUTE and at < start.at), None)
    return kind_of(start) == "BGM" and silent is not None and start.at - silent < (2 * END_DELAY + 1) * PASS and not any(
        silent < at < start.at - 3 * PASS / 2 for at in side.stopped(start, heard))


def stopped_by(side, start, heard, end):
    """What cuts a stream off: the name of the next stream of its player, SCENE_END, or CALL"""
    following = next((s for s in side.starts if s.kind == start.kind and s.at > start.at and heard.end - FADE_STEP < s.at < heard.end + HASTY and same_channel(start, s)), None)
    return following.name if following else SCENE_END if heard.end > end - HASTY else CALL


def same_channel(one, other):
    return one.name.split(":")[0] == other.name.split(":")[0]


def compare_end(calc, stream, ends, report):
    """A file that one side plays to its end and the other does not. The original draws a heavy scene slower than the port, so the call that stops a stream may
    find it over there: no fault, as long as the original gets to that call too."""
    starts, places, track = (stream.original, stream.port), stream.places, stream.track
    if track.loops:
        return
    sides = calc.o, calc.p
    lengths = [min(place.end, end) - place.at for place, end in zip(places, ends)]
    whole = [length >= track.frames - RATE // 10 for length in lengths]
    if whole[0] == whole[1] or abs(lengths[0] - lengths[1]) <= END_FAULT:
        return
    cut = whole.index(False)
    name = "%s %s" % (stream.original.kind, stream.original.name)
    why = stopped_by(sides[cut], starts[cut], places[cut], ends[cut])
    over = places[1 - cut].at + track.frames
    reached = why == SCENE_END or why == CALL and any(over < at < ends[1 - cut] for at, _ in sides[1 - cut].calls_to_stop(starts[1 - cut])) or any(
        s.name == why and s.at > over - FADE_STEP for s in sides[1 - cut].starts if starts[1 - cut].at < s.at < ends[1 - cut])
    text = "%s (frame %d): %s, port %s" % (name, stream.original.flip, *("plays to its end" if w else "cut off after %.2f s" % (length / RATE) for w, length in zip(whole, lengths)))
    if reached:
        report.line("%s: by %s, which comes after the file's end on the other side" % (text, why))
    else:
        report.fault(text, name + " cut off")


def compare_course(calc, stream, ends, voices, hasty, report):
    """The volume of a stream: every change follows the game's rule or is one that both sides make, and both sides are as loud during and after a voice.
    When the changes come is no fault: the pages turn at other times. `voices`: the voices that both sides play, `hasty`: what hasty_voices() gives for each side"""
    starts, places = (stream.original, stream.port), stream.places
    sides = calc.o, calc.p
    name = "%s %s" % (stream.original.kind, stream.original.name)
    label = "%s (frame %d)" % (name, stream.original.flip)
    # The game goes on with the fade of a file that is over; nobody hears that.
    lasts = [min(place.end + 1, end, *([] if stream.track.loops else [place.at + stream.track.frames])) for place, end in zip(places, ends)]
    histories = [side.volumes.get(side.player(start, place.at), []) for side, start, place in zip(sides, starts, places)]
    both = [fades(history, place.at, last) for history, place, last in zip(histories, places, lasts)]
    level = own_level(both[0] + both[1])
    own = [[fade for fade in some if explain(fade, level) is None] for some in both]
    asked = [asked_fades(history, place.at, last, level) for history, place, last in zip(histories, places, lasts)] if any(own) else [{}, {}]
    over = [last + 1 for last in lasts]         # where an asked fade begins
    if passes := next((passes for passes in ASKED if passes in asked[0] and passes in asked[1]), None):
        over, own = zip(*(side[passes] for side in asked))
        report.line("%s: fades out over %.1f s on both sides, and but for that keeps to the rule for a voice" % (label, passes * PASS / RATE))
    elif any(own) and all(cut := [cut_fade(history, place.at, last, level) for history, place, last in zip(histories, places, lasts)]):
        over, own = zip(*cut)
        report.line("%s: fades out over %.1f s on both sides, faster once the next music is asked for, and but for that keeps to the rule for a voice" % (label, ASKED[0] * PASS / RATE))
    if any(both):
        report.line("%s: %s" % (label, "; port ".join(", ".join(map(str, some)) or "no fade" for some in both)))
    for who, mine, other in (("original", 0, 1), ("port", 1, 0)):
        for fade in own[mine]:
            if any(same_fade(fade, one, level) for one in own[other]) or fade.at > lasts[mine] - JUMP * RATE:
                continue
            report.fault("%s: the %s goes %s, which is no rule of the game and not what the other side does" % (label, who, fade), name + " fade")
    compared = 0
    for voice in voices if stream.original.kind == "music" else []:
        spoken = [voice_span(calc, voice, side, starts_of) for side, starts_of in ((0, calc.o.starts), (1, calc.p.starts))]
        if any(a <= first < b for (first, _, _), spans in zip(spoken, hasty) for a, b in spans):
            continue
        heard = min(last - first for first, last, _ in spoken)
        after = min(min(following, end) - last for (_, last, following), end in zip(spoken, lasts))
        moments = [("during", [first + heard - WINDOW for first, _, _ in spoken])] if heard >= ROOM_ENOUGH else []
        moments += [("after", [last + after - WINDOW for _, last, _ in spoken])] if heard >= ROOM_ENOUGH and after >= PAUSE else []
        for when, at in moments:
            if any(not place.at < a < min(last, begin) for a, place, last, begin in zip(at, places, lasts, over)):
                continue
            compared += 1
            volumes = [volume_at(history, a) for history, a in zip(histories, at)]
            if abs(volumes[0] - volumes[1]) > LEVEL_FAULT * 10 and not any(fade.at <= a and fade.to == MUTE and a < fade.end + ROOM_ENOUGH for some, a in zip(own, at) for fade in some):
                report.fault("%s: %s the voice %s at %+.1f dB, port %+.1f dB" % (label, when, voice.original.name, volumes[0] / 10, volumes[1] / 10), name + " " + when + " a voice")
    if compared:
        report.line("%s: as loud as on the other side at %d moments during or after a voice, but for the faults above" % (label, compared))


def volume_at(history, at):
    return next((volume for place, volume in reversed(history) if place <= at), 0)


def voice_span(calc, voice, side, starts):
    """(first, last sample of a voice, the call of the next)"""
    start, place = (voice.original, voice.port)[side], voice.places[side]
    following = next((s.at for s in starts if s.kind == "voice" and s.at > start.at), (calc.o, calc.p)[side].frames)
    return place.at, min(place.end, place.at + voice.track.frames, following), following


def compare_tones(calc, inside, whole, report):
    plays = [collections.defaultdict(list), collections.defaultdict(list)]
    for side, starts in zip(plays, inside):
        for s in starts:
            if s.kind == "tone":
                side[s.name].append(s)
    pairs = pair(*[[s for s in starts if s.kind == "tone"] for starts in inside])[0]
    for name in sorted(set(plays[0]) | set(plays[1])):
        counts = [len(side[name]) for side in plays]
        if 0 in counts:
            text = "tone %s: %s, played %d times by the %s" % (name, *(("missing", counts[0], "original") if counts[0] else ("extra", counts[1], "port")))
            if whole and max(counts) >= 2:
                report.fault(text, "tone %s one side" % name)
            else:
                report.line(text)
            continue
        found = [match_tone(calc, o, p) for o, p in pairs if o.name == name][:12]
        found = [m for m in found if m]
        note = ", %d plays, port %d, %d of them compared" % (*counts, len(found))
        if len(found) < JUDGED_TONES:
            report.line("tone %s: not judged%s" % (name, note))
            continue
        middle = [statistics.median(known) if len(known := [g for g in side if g is not None]) else None
                  for side in ([m.left for m in found], [m.right for m in found])]
        check_level(report, "tone " + name, *middle, sum(m.swapped for m in found) > len(found) / 2, note)


def compare_voice(stream, report):
    """A voice that one side stops playing while the other goes on."""
    for who, mine, other in (("port", 2, 1), ("original", 1, 2)):
        lost = [piece.offset for piece in stream.pieces if piece[other][0] >= FOUND and piece[mine][0] < LOCATED and max(g for g in gains([piece[mine][1:3]])[:2] if g is not None) < LOST]
        if len(lost) >= 2:
            report.fault("the %s does not play %.1f s of voice %s (frame %d), from %.1f s into it" % (who, len(lost) * STEP["voice"] / RATE, stream.original.name,
                         stream.original.flip, lost[0] / RATE), "voice %s stops" % stream.original.name)


def compare_silence(calc, streams, report):
    """A side is silent where the file of a stream that both sides play is not, and the other side is heard."""
    for stream in streams:
        quiet = {"port": 0, "original": 0}
        start, last = stream.pieces[0].offset, stream.pieces[-1].offset + PIECE[stream.original.kind]
        for offset in range(start, last + WINDOW, WINDOW):
            loud = [calc.loudness(side, place.at + offset) for side, place in zip((calc.o, calc.p), stream.places)] if offset < last else (0, 0)
            sounds = offset < last and calc.loudness(stream.track, offset) > AUDIBLE
            for who, mine, other in (("port", loud[1], loud[0]), ("original", loud[0], loud[1])):
                if sounds and other > AUDIBLE and mine < SILENT:
                    quiet[who] += 1
                    continue
                if quiet[who] >= SILENT_WINDOWS:
                    report.fault("the %s is silent for %.1f s, from %.1f s into %s %s (frame %d)" % (who, quiet[who] / 10, (offset - start) / RATE - quiet[who] / 10,
                                 stream.original.kind, stream.original.name, stream.original.flip), "%s %s silent" % (stream.original.kind, stream.original.name))
                quiet[who] = 0


def compare_windows(calc, streams, report):
    """The levels of the whole mix in windows of 100 ms, laid over each other by the music."""
    changes = [[[] for _ in range(1 + calc.bands)] for _ in range(2)]
    for stream in streams:
        if stream.original.kind == "music":
            for offset in range(stream.pieces[0].offset, stream.pieces[-1].offset, WINDOW):
                o, p = (calc.levels(side, place.at + offset) for side, place in zip((calc.o, calc.p), stream.places))
                for side in (0, 1):
                    for band, (a, b) in enumerate(zip(o[side], p[side])):
                        if a > AUDIBLE - 10:
                            changes[side][band].append(b - a)
    if changes[0][0]:
        for side, name in enumerate(("left", "right")):
            middle = ["%+.1f" % statistics.median(c) if c else "-" for c in changes[side]]
            report.line("windows of 100 ms, %s: whole %s dB; 40 150 400 1000 2500 5000 9000 Hz up: %s" % (name, middle[0], " ".join(middle[1:])))


def spoil_volumes(port, kind, name):
    """The fades of a stream as a wrong driver would make them"""
    start = next((s for s in port.starts if s.name == name), None)
    if start is None:
        raise SystemExit("--spoil: the port never starts " + name)
    near = [play for play in port.plays if play[2] and start.at <= play[0] < start.at + 2 * RATE]

    def span(play):
        begin, voice, _ = play
        return begin, next((at for at, other, on in port.plays if other == voice and on and at > begin), port.frames)
    # A voice may start beside the music: its volume changes once at most.
    begin, voice, _ = play = max(near, key=lambda play: sum(span(play)[0] <= at < span(play)[1] for at, _ in port.volumes[play[1]]))
    last = span(play)[1]
    history = port.volumes[voice]
    inside = [i for i, (at, _) in enumerate(history) if begin <= at < last]
    for fade in fades(history, begin, last) if kind == "slow" else []:
        moved = {at: volume for at, volume in fade.steps}
        for i in inside:
            if history[i][0] in moved:
                history[i] = round(fade.at + 2 * (history[i][0] - fade.at)), history[i][1]
    if kind == "deep":
        for i in inside:
            history[i] = history[i][0], round(history[i][1] * 1.4) if history[i][1] > MUTE else history[i][1]
    elif kind == "flat":
        port.volumes[voice] = [one for i, one in enumerate(history) if i not in inside[1:]]


def spoil(port, what):
    if what.split(":")[0] in ("slow", "deep", "flat"):
        spoil_volumes(port, *what.split(":", 1))
        return
    if what.startswith("drop:"):
        name = what.split(":", 1)[1]
        port.starts = [s for s in port.starts if s.name != name]
        return
    kind, *values = what.split(":", 2)
    pcm, first, last = port.pcm, 0, port.frames
    if kind == "gain" and len(values) == 2 or kind == "cut":
        name = values[-1] if kind == "gain" else what.split(":", 1)[1]
        i = next((i for i, s in enumerate(port.starts) if s.name == name), None)
        if i is None:
            raise SystemExit("--spoil: the port never starts " + name)
        first = port.starts[i].at
        last = next((s.at for s in port.starts[i + 1:] if s.kind == port.starts[i].kind), port.frames)
    if kind == "mute-left" or kind == "mute-right":
        pcm[kind == "mute-right"::2] = array.array("h", bytes(2 * port.frames))
    elif kind == "swap":
        pcm[0::2], pcm[1::2] = pcm[1::2], pcm[0::2]
    elif kind in ("gain", "cut"):
        factor = 10 ** (float(values[0]) / 20) if kind == "gain" else 0
        first += int(0.3 * RATE) + USUAL_WAIT if kind == "cut" else 0
        pcm[2 * first:2 * last] = array.array("h", (max(-32768, min(32767, int(v * factor))) for v in pcm[2 * first:2 * last]))
    else:
        raise SystemExit("--spoil: " + what)


def compare(a):
    if not (iso := os.environ.get("P3VITA_ISO")):
        raise SystemExit("set P3VITA_ISO to your disc image: the streams are looked for by their own files")
    original, port = Original(a.out / "original"), Port(a.out / "port")
    if a.spoil:
        spoil(port, a.spoil)
    calc, report = Arithmetic(original, port), Report()
    calc.tracks = Tracks(calc, iso)
    calibrate(calc)
    by_name = {s.name: s for s in port.scenes}
    if not original.scenes:
        raise SystemExit("the original's recording has no scene: see its play.log")
    for scene in original.scenes:
        if a.only and scene.name not in a.only.split(","):
            continue
        if scene.name not in by_name:
            report.fault("%s: the port's recording does not reach it" % scene.name, scene.name)
            continue
        compare_scene(calc, scene, by_name[scene.name], report)
    print("\n".join(report.lines + ["%d faults" % len(report.faults)]))
    return 1 if report.faults else 0


# ---- routes and recording

def sweep_scenes():
    spec = importlib.util.spec_from_file_location("sweep_scenes", HERE / "sweep-scenes.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def route(a):
    sweep = sweep_scenes()
    rows = {row["id"]: row for row in sweep.read_list(a.list)}
    print("include %s" % (sweep.ROUTES / "lib/load_slot1_any.route"))
    for unit in a.units.split(","):
        steps = sweep.make_unit(rows[unit]).steps
        start = next(s for s in steps if s.startswith(("event ", "area ", "movie ")))
        play = {"event": ["talk idle=30 until event_over timeout=9000"],
                "area": ["include %s" % (sweep.ROUTES / "lib/sound_area.route")],
                "movie": ["wait movie_over timeout=20000"]}[start.split()[0]]
        print("\n".join([sweep.RANDOM, "log unit %s begins" % unit, re.sub(r" else=\S+", "", start), *play, "log unit %s done" % unit]))
    print("include %s" % (sweep.ROUTES / "lib/sound_end.route"))


def record(a):
    out = (a.out / a.side).resolve()
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    if a.side == "original":
        with open(out / "play.log", "wb") as log:
            return subprocess.run([sys.executable, HERE / "pcsx2/play.py", a.route, out, "--card", a.card, "--no-states", "--sound"], stderr=log).returncode
    return subprocess.run([HERE / "run-linux.sh", "-b", a.game, "-o", out, "-r", a.route, "-s", a.card, "-t", str(a.seconds), "P4PC_SOUND_LOG=1", "P4PC_TURBO=2",
                           "P4PC_AUDIO_DUMP=%s" % (out / "sound.wav"), "P4PC_MOVIE_LOG=%s" % (out / "movie.log")]).returncode


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = p.add_subparsers(dest="command", required=True)
    c = commands.add_parser("route")
    c.add_argument("list", type=Path)
    c.add_argument("units")
    c = commands.add_parser("record")
    c.add_argument("route", type=Path)
    c.add_argument("out", type=Path)
    c.add_argument("--side", choices=("original", "port"), required=True)
    c.add_argument("--card", type=Path, required=True)
    c.add_argument("--game", type=Path)
    c.add_argument("--seconds", type=int, default=600)
    c = commands.add_parser("compare")
    c.add_argument("out", type=Path)
    c.add_argument("--only", help="these scenes, with commas")
    c.add_argument("--spoil", metavar="WHAT")
    a = p.parse_args()
    sys.exit({"route": route, "record": record, "compare": compare}[a.command](a))


if __name__ == "__main__":
    main()
