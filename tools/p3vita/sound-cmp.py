#!/usr/bin/env python3
"""Records the sound of the PS2 original (PCSX2) and of the port (the Linux build) over the same scenes, and tells where they differ.

    sound-cmp.py route units.tsv E137_001,F007_002_402 > two.route          a route over units of sweep-list.py, in this order
    sound-cmp.py record two.route OUT --card SAVE --side original       needs P3VITA_PCSX2_ROOT, see pcsx2/play.py
    sound-cmp.py record two.route OUT --card SAVE --side port --game P3PC
    sound-cmp.py compare OUT [--spoil WHAT]

A scene is what a route plays between `log unit NAME begins` and `log unit NAME done`. OUT/original and OUT/port hold sound.wav and the logs: they are
the game's sound, so keep them out of git. The Linux build and the Vita build mix with the same code (src/platform/sound/p4snd_mixer.c).

compare prints for each scene: what only one side started, then for each music, voice and tone the difference in level (port less original, left and
right), its delay against the game's call, and swapped sides, then stretches where one side is silent. Exit code: 0 no fault, 1 faults.

How: the sides do not run in lockstep, so nothing is compared by the clock. A start in one log is paired with the same start in the other, and its
waveform is looked for around the call (sound-cmp.c). Both sides decode the same file, so the level of one sound is read from the part of the mix that
follows its waveform, whatever plays over it. A tone is judged over all its plays, and its number of plays is no fault: steps and idle people are random.

--spoil changes the port's recording first, to show that a fault is found: mute-left, mute-right, swap, gain:DB, or with a scene and a source of the
report: gain:DB:NAME (during that sound), cut:NAME (silent from 0.3 s after its start).
"""
import argparse
import array
import collections
import ctypes
import difflib
import importlib.util
import os
import re
import shutil
import statistics
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
RATE = 48000
PORT_LEAD = 9609                # samples from the start of a stream to its first sound in the port: six game frames

LEVEL_FAULT = 1.5               # dB
DELAY_FAULT = 0.10              # s
FOUND, SURE = 0.5, 0.9          # the correlation of a waveform that was found, and of one that is clear enough to measure
LOUD = -35                      # dB
SURE_TONES = 3                  # plays that have to agree
SILENT, AUDIBLE = -75, -50      # dB: no sound at all, while the other side is at least this loud
SILENT_WINDOWS = 4              # of 100 ms
WINDOW = RATE // 10

PORT_LOGS = ("BGM:", "ENV:")    # the streams whose start the port logs (P4PC_SOUND_LOG in src/platform/files/adxf_partition.c)

Start = collections.namedtuple("Start", "kind name flip at")
Scene = collections.namedtuple("Scene", "name flip at end")
Match = collections.namedtuple("Match", "original port lag likeness left right swapped heard unheard")
Piece = collections.namedtuple("Piece", "likeness lag offset")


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
        self.starts, self.scenes = self.read_logs()
        self.starts.sort(key=lambda s: s.at)

    @property
    def pointer(self):
        return ctypes.addressof(ctypes.c_int16.from_buffer(self.pcm))


def scenes_from(marks):
    """[(flip, at, unit, what)] to scenes; one that has no end lasts to the end of the log."""
    scenes = []
    for i, (flip, at, unit, what) in enumerate(marks):
        if what == "begins":
            end = next((later[1] for later in marks[i + 1:] if later[2] == unit and later[3] in ("done", "failed")), None)
            scenes.append(Scene(unit, flip, at, end))
    return scenes


UNIT = re.compile(r"\[input_script\] log: flip=(\d+) unit (\S+) (begins|done|failed)")


def stream_name(text):
    return text.upper().split(";")[0]


class Original(Side):
    def read_logs(self):
        frames, starts, archives = [], [], {}
        for line in open(self.folder / "sound.tsv"):
            row = line.rstrip("\n").split("\t")
            flip, at = int(row[1]), int(row[2])
            if row[0] == "frame":
                frames.append(at)
                continue
            values = row[4].split(",")
            if row[3] == "archive":
                archives[values[0]] = stream_name(values[1])
            elif row[3] == "stream":
                starts.append(Start("music", stream_name(values[1]), flip, at))
            elif row[3] == "member":
                starts.append(Start("voice", "%s %s" % (archives.get(values[1], "?"), values[2]), flip, at))
            elif row[3] == "play" and values[1:3] == ["0", "10"]:
                starts.append(Start("tone", "%s/%s" % (values[3], values[4]), flip, at))
        marks = [(int(m[1]), frames[min(int(m[1]), len(frames)) - 1], m[2], m[3]) for m in UNIT.finditer(self.log())]
        return starts, scenes_from(marks)

    def log(self):
        return (self.folder / "play.log").read_text(errors="replace")


class Port(Side):
    """The port's log has the sample in the lines of the mixer and the frame in the others. A call gets the sample of the mixer's answer to it."""

    LINE = re.compile(r"\[(snd|sdr) t=(\d+)\] (stream_play .*on=1|note_on)?|\[(open|member) flip=(\d+)\] (\S+)(?: (\d+))?|"
                      r"\[sound\] id=4 sub=2 args=\d+,0,10,(\d+),(\d+)|\[input_script\] log: flip=(\d+) unit (\S+) (begins|done|failed)|play adx se (\d+)")

    def read_logs(self):
        starts, marks, at, flip = [], [], 0, 0
        stream = tone = None    # the last start of each that has no answer yet
        for line in open(self.folder / "orpheus.log", errors="replace"):
            if not (m := self.LINE.match(line)):
                continue
            if m[1]:
                at = int(m[2])
                if m[3] == "note_on" and tone is not None:
                    starts[tone], tone = starts[tone]._replace(at=at), None
                elif m[3] and m[3] != "note_on" and stream is not None:
                    starts[stream], stream = starts[stream]._replace(at=at - PORT_LEAD), None
                continue
            flip = int(m[5] or m[10] or flip)
            if m[4] == "member":
                stream = len(starts)
                starts.append(Start("voice", "%s %s" % (stream_name(m[6]), m[7]), flip, at))
            elif m[4] == "open" and m[6].startswith(PORT_LOGS):
                stream = len(starts)
                starts.append(Start("music", stream_name(m[6]), flip, at))
            elif m[8]:
                tone = len(starts)
                starts.append(Start("tone", "%s/%s" % (m[8], m[9]), flip, at))
            elif m[13]:
                stream = len(starts)
                starts.append(Start("music", "VOL:EVE_%03d.ADX" % int(m[13]), flip, at))
            elif m[11]:
                marks.append((flip, at, m[11], m[12]))
        return starts, scenes_from(marks)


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
        self.bands = self.c.sound_bands()

    def find(self, at, guess, length, reach):
        """(correlation, position in the port's recording) of a piece of the original's."""
        found = ctypes.c_long()
        likeness = self.c.sound_find(self.o.pointer, self.o.frames, at, self.p.pointer, self.p.frames, guess, length, reach, ctypes.byref(found))
        return likeness, found.value

    def products(self, at, there, length):
        products, squares = (ctypes.c_double * 4)(), (ctypes.c_double * 4)()
        self.c.sound_products(self.o.pointer, self.o.frames, at, self.p.pointer, self.p.frames, there, length, products, squares)
        return list(products), list(squares)

    def loudness(self, side, at):
        return max(whole[0] for whole in self.levels(side, at))

    def levels(self, side, at):
        """[[whole, band...] of the left, of the right]"""
        out = (ctypes.c_float * (2 * (1 + self.bands)))()
        self.c.sound_levels(side.pointer, side.frames, at, out)
        return [out[:1 + self.bands], out[1 + self.bands:]]


def decibels(ratio):
    from math import log10
    return 20 * log10(max(ratio, 1e-3))


def gains(pieces):
    """(left dB, right dB, swapped) from [(products, squares)]: how much of the original's waveform the port's has. A side the original leaves empty is None."""
    products, squares = ([sum(column) for column in zip(*rows)] for rows in zip(*pieces))
    loud = max(squares[0], squares[1])
    sides = [decibels(max(products[3 * c], 0) / squares[c]) if squares[c] > loud / 1000 else None for c in (0, 1)]

    def likeness(a, b):
        return products[2 * a + b] / ((squares[a] * squares[2 + b]) ** 0.5 + 1e-9)
    return sides[0], sides[1], likeness(0, 1) + likeness(1, 0) > likeness(0, 0) + likeness(1, 1) + 0.2


# ---- comparison

# Seconds: of a piece, between pieces, and how much earlier and later than its call the port may play it. A stream of the original waits for the disc, up to 2 s.
PIECES = {"music": (1.0, 4.0, 2.5, 1.0), "voice": (0.25, 0.25, 2.5, 1.0), "tone": (0.2, 0.2, 0.1, 0.1)}
SAME_LAG = 96                   # samples


def match(calc, original, port, length, others):
    """Listens for one sound. `length`: the samples that both sides play it. `others`: the lags of the music, which may be found in its place."""
    seconds, every, early, late = PIECES[original.kind]
    size, reach, middle = int(seconds * RATE), int((early + late) / 2 * RATE), int((late - early) / 2 * RATE)
    pieces = []
    for offset in range(0, length - size + 1, int(every * RATE)):
        if calc.loudness(calc.o, original.at + offset) > AUDIBLE:
            likeness, there = calc.find(original.at + offset, port.at + offset + middle, size, reach)
            pieces.append(Piece(likeness, there - original.at - offset, offset))
    if not pieces:
        return None
    own = [p for p in pieces if p.likeness >= FOUND and not any(abs(p.lag - lag) < SAME_LAG for lag in others)]
    if not own or max(own).likeness < SURE:
        return Match(original, port, None, max(pieces).likeness, None, None, False, 0,
                     sum(p.likeness < FOUND and calc.loudness(calc.o, original.at + p.offset) > LOUD for p in pieces))
    lag = max(own).lag
    same = [p for p in own if abs(p.lag - lag) < SAME_LAG]
    clear = [p for p in same if p.likeness >= SURE]
    left, right, swapped = gains([calc.products(original.at + p.offset, original.at + p.offset + p.lag, size) for p in clear])
    return Match(original, port, lag, max(own).likeness, left, right, swapped, len(clear), 0)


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
        found = ctypes.c_long()
        likeness = calc.c.sound_find(calc.p.pointer, calc.p.frames, p.at, calc.o.pointer, calc.o.frames, o.at, RATE // 10, RATE // 2, ctypes.byref(found))
        if likeness >= SURE:
            lags.append(found.value - o.at)
    if len(lags) < SURE_TONES:
        raise SystemExit("too few tones are heard on both sides to lay the original's log over its recording")
    late = round(statistics.median(lags))
    print("the original's recording starts %.0f ms after its log, by %d tones" % (-late / RATE * 1000, len(lags)))
    calc.o.starts = [s._replace(at=s.at + late) for s in calc.o.starts]
    calc.o.scenes = [s._replace(at=s.at + late, end=s.end and s.end + late) for s in calc.o.scenes]


class Report:
    def __init__(self):
        self.faults = 0

    def fault(self, text):
        self.faults += 1
        print("  FAULT  " + text)

    def line(self, text):
        print("         " + text)


def check_level(report, name, left, right, swapped, note):
    known = [g for g in (left, right) if g is not None]
    text = "%s: left %s, right %s dB%s" % (name, *("-" if g is None else "%+.1f" % g for g in (left, right)), note)
    if swapped:
        report.fault(text + ": left and right are swapped")
    elif any(abs(g) >= LEVEL_FAULT for g in known):
        sides = [side for side, g in (("left", left), ("right", right)) if g is not None and abs(g) >= LEVEL_FAULT]
        worst = max(known, key=abs)
        report.fault("%s: %s %s" % (text, " and ".join(sides), "too soft, one or both nearly silent" if worst < -20 else "too soft" if worst < 0 else "too loud"))
    else:
        report.line(text)


def compare_scene(calc, scene_o, scene_p, report):
    ends = [s.end or side.frames for s, side in ((scene_o, calc.o), (scene_p, calc.p))]
    inside = [[s for s in side.starts if scene.at <= s.at < end] for side, scene, end in ((calc.o, scene_o, ends[0]), (calc.p, scene_p, ends[1]))]
    whole = scene_o.end is not None and scene_p.end is not None
    print("%s: original frames %d.., %.1f s; port frames %d.., %.1f s%s" % (scene_o.name, scene_o.flip, (ends[0] - scene_o.at) / RATE, scene_p.flip,
          (ends[1] - scene_p.at) / RATE, "" if whole else "; one side ended early, only what both played is compared"))

    streams = [[s for s in starts if s.kind != "tone"] for starts in inside]
    pairs, only_o, only_p = pair(*streams)
    if not whole and pairs:
        only_o = [s for s in only_o if s.at < pairs[-1][0].at]
        only_p = [s for s in only_p if s.at < pairs[-1][1].at]
    unlogged = [s for s in only_o if s.kind == "music" and not s.name.startswith(PORT_LOGS)]
    for s in unlogged:    # looked for at the time that the last start before it gives
        o, p = next((pair for pair in reversed(pairs) if pair[0].at < s.at), (scene_o, scene_p))
        pairs.append((s, s._replace(flip=-1, at=p.at + s.at - o.at)))
        only_o.remove(s)
    pairs.sort(key=lambda pair: pair[0].at)
    for s in only_o:
        report.fault("%s %s: missing, the original starts it at frame %d" % (s.kind, s.name, s.flip))
    for s in only_p:
        report.fault("%s %s: extra, the port starts it at frame %d" % (s.kind, s.name, s.flip))

    # The music that already plays when the scene starts goes on in it.
    running = [next((s for s in reversed(side.starts) if s.kind == "music" and s.at < scene.at), None) for side, scene in ((calc.o, scene_o), (calc.p, scene_p))]
    matches, lags = [], []
    if all(running) and running[0].name == running[1].name:
        skip = max(scene_o.at - running[0].at, scene_p.at - running[1].at, 0)
        pairs.insert(0, tuple(s._replace(at=s.at + skip) for s in running))
    for kind in ("music", "voice"):
        for i, (o, p) in enumerate(pairs):
            if o.kind != kind:
                continue
            spans = [next((s.at for s in starts if s.kind == kind and s.at > mine.at), end) - mine.at
                     for starts, mine, end in ((streams[0], o, ends[0]), (streams[1], p, ends[1]))]
            if found := match(calc, o, p, min(*spans, calc.o.frames - o.at, calc.p.frames - p.at), lags):
                matches.append((found, spans))
                if kind == "music" and found.lag is not None:
                    lags.append(found.lag)

    for m, spans in matches:
        name = "%s %s (frame %d, port %s)" % (m.original.kind, m.original.name, m.original.flip, m.port.flip if m.port.flip >= 0 else "not logged")
        if m.lag is None or m.heard < 2:
            pauses = [sum(calc.loudness(side, start.at + at) < SILENT for at in range(0, min(spans) - WINDOW, WINDOW))
                      for side, start in ((calc.p, m.port), (calc.o, m.original))]
            silent = pauses[0] - pauses[1]  # the original has its own while it loads, at other moments
            if silent >= SILENT_WINDOWS:
                report.fault("%s: the port is silent for %.1f s of it" % (name, silent / 10))
                continue
        if m.lag is None:
            if m.unheard * PIECES[m.original.kind][0] >= 1 and spans[1] >= spans[0]:
                report.fault("%s: started, but nothing like it is heard" % name)
            else:
                report.line("%s: cut short, quiet or covered, not judged (likeness %.2f)" % (name, m.likeness))
            continue
        if m.heard < 2:
            report.line("%s: clear for one moment only, not judged (likeness %.2f)" % (name, m.likeness))
            continue
        late = (m.lag - (m.port.at - m.original.at)) / RATE
        check_level(report, name, m.left, m.right, m.swapped, ", likeness %.2f in %d pieces, %+.0f ms" % (m.likeness, m.heard, 1000 * late))
        if late >= DELAY_FAULT and m.port.flip >= 0:
            report.fault("%s: %.0f ms late" % (name, 1000 * late))

    compare_tones(calc, inside, whole, report)
    compare_windows(calc, [(m, min(spans)) for m, spans in matches if m.lag is not None], report)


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
            (report.fault if whole and max(counts) >= 2 else report.line)(text)
            continue
        found = [match(calc, o, p, int(0.2 * RATE), []) for o, p in pairs if o.name == name][:12]
        found = [m for m in found if m and m.lag is not None]
        note = ", %d plays, port %d, %d of them compared" % (*counts, len(found))
        if len(found) < SURE_TONES:
            report.line("tone %s: not judged%s" % (name, note))
            continue
        middle = [statistics.median(known) if len(known := [g for g in side if g is not None]) else None
                  for side in ([m.left for m in found], [m.right for m in found])]
        check_level(report, "tone " + name, *middle, sum(m.swapped for m in found) > len(found) / 2, note)


def compare_windows(calc, matches, report):
    """Windows of 100 ms, laid over each other by the lag of the sound that started last."""
    changes = [[[] for _ in range(1 + calc.bands)] for _ in range(2)]
    matches = sorted(matches, key=lambda m: m[0].original.at)
    for i, (m, span) in enumerate(matches):
        after = matches[i + 1][0].original.at - m.original.at if i + 1 < len(matches) else span
        quiet = {"port": 0, "original": 0}
        for n in range(1, max(0, min(span, after)) // WINDOW):
            at = m.original.at + n * WINDOW
            o, p = calc.levels(calc.o, at), calc.levels(calc.p, at + m.lag)
            for side in (0, 1):
                for band, (a, b) in enumerate(zip(o[side], p[side])):
                    if a > AUDIBLE - 10:
                        changes[side][band].append(b - a)
            loud_o, loud_p = max(o[0][0], o[1][0]), max(p[0][0], p[1][0])
            for who, loud, soft in (("port", loud_o, loud_p), ("original", loud_p, loud_o)):
                if loud > AUDIBLE and soft < SILENT:
                    quiet[who] += 1
                    continue
                report_silence(report, m, who, n, quiet)
        else:
            for who in quiet:
                report_silence(report, m, who, max(0, min(span, after)) // WINDOW, quiet)
    if changes[0][0]:
        for side, name in enumerate(("left", "right")):
            middle = [statistics.median(c) if c else None for c in changes[side]]
            report.line("windows of 100 ms, %s: whole %s dB; 40 150 400 1000 2500 5000 9000 Hz up: %s" % (name, "%+.1f" % middle[0] if middle[0] is not None else "-",
                        " ".join("-" if g is None else "%+.1f" % g for g in middle[1:])))


def report_silence(report, m, who, n, quiet):
    if quiet[who] >= SILENT_WINDOWS:
        report.fault("the %s is silent for %.1f s, from %.1f s after the start of %s %s (frame %d)"
                     % (who, quiet[who] / 10, (n - quiet[who]) / 10, m.original.kind, m.original.name, m.original.flip))
    quiet[who] = 0


def spoil(port, what):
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
        first += int(0.3 * RATE) if kind == "cut" else 0
        pcm[2 * first:2 * last] = array.array("h", (max(-32768, min(32767, int(v * factor))) for v in pcm[2 * first:2 * last]))
    else:
        raise SystemExit("--spoil: " + what)


def compare(a):
    original, port = Original(a.out / "original"), Port(a.out / "port")
    if a.spoil:
        spoil(port, a.spoil)
    calc, report = Arithmetic(original, port), Report()
    calibrate(calc)
    by_name = {s.name: s for s in port.scenes}
    for scene in original.scenes:
        if a.only and scene.name not in a.only.split(","):
            continue
        if scene.name not in by_name:
            report.fault("%s: the port's recording does not reach it" % scene.name)
            continue
        compare_scene(calc, scene, by_name[scene.name], report)
    print("%d faults" % report.faults)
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
                           "P4PC_AUDIO_DUMP=%s" % (out / "sound.wav")]).returncode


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
