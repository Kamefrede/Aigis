#!/usr/bin/env python3
"""Compares every sound effect cue and battle line of the PS2 original (PCSX2) and of the port (the Linux build), each played by itself.

    sound-cues.py list > cues.tsv                                              every cue and line of the disc, the empty ones left out and counted
    sound-cues.py run cues.tsv OUT --card SAVE --game P3PC [--sessions N] [--only REGEX]      records, compares, and goes on where it stopped
    sound-cues.py compare OUT/batches/NAME [--spoil WHAT]                      one batch again, from its recordings (run --keep)

P3VITA_ISO is the disc. P3VITA_PCSX2_ROOT is as in pcsx2/play.py: each session works in its own copy, OUT/rootN, on its own display. OUT/verdicts.tsv has a
line for each cue. OUT holds the game's sound and data: keep it out of git. Exit code of run and compare: 0 no fault, 1 faults.

How: a route plays the cues of a batch one after another with the step `sound`, on a loaded save whose music is off, with silence between two. A cue's
window comes from its length on the disc. The original's recording starts up to a second off its log, by the same time for the whole batch: the median over its
cues. A cue is laid on the other side's by its waveform (sound-cmp.c). A cue whose waveform does not fit is judged by its bands: units with a random wave (the
module's sample and hold) sound different each time. PCSX2 filters the lowest bass out of its output, the port's recording goes through the same filter first
(sound_pcsx2_filter). --spoil changes the port's recording first: gain:DB, swap, or cut:ID.
"""
import argparse
import array
import collections
import concurrent.futures
import csv
import hashlib
import importlib.util
import math
import os
import queue
import re
import shutil
import signal
import statistics
import struct
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "p3" / "tests"))
import disc  # noqa: E402


def load(name):
    spec = importlib.util.spec_from_file_location(name.replace("-", "_"), HERE / (name + ".py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


cmp = load("sound-cmp")
RATE = cmp.RATE

FIELDS = ("id", "kind", "file", "set", "number", "seconds", "notes", "same_as")
NONE = 0xffffffff
ENDLESS = 4.0               # s of a cue that sounds until it is stopped
LONGEST_NOTE = 12.0


# ---- the list

def word(data, at):
    return struct.unpack_from("<I", data, at)[0]


def files(data):
    """[(name, bytes)] of a pack: a header of 0x100 bytes with the name and the size, then the file, padded to 64."""
    at, found = 0, []
    while at + 0x100 <= len(data) and data[at]:
        size = word(data, at + 0xfc)
        found.append((data[at:at + 0xfc].split(b"\0")[0].decode("latin-1").lower(), data[at + 0x100:at + 0x100 + size]))
        at += 0x100 + (size + 63) // 64 * 64
    return found


Tone = collections.namedtuple("Tone", "seconds loops random")


def tones(hd, bd):
    """{set << 8 | note: Tone}. A tone whose sample is silent, or that has no volume, is left out. The layout: src/platform/sound/hd_bank.h."""
    vagi, setb = word(hd, 0x30), word(hd, 0x34)
    samples = []
    for i in range(word(hd, vagi + 0xc) + 1):
        entry = word(hd, vagi + 0x10 + 4 * i)
        samples.append(None if entry == NONE else (word(hd, vagi + entry), struct.unpack_from("<H", hd, vagi + entry + 4)[0]))
    bank = setb + word(hd, setb + 0x10)
    found = {}
    for number in range(word(hd, bank) + 1):
        offset = word(hd, bank + 4 + 4 * number)
        if offset == NONE:
            continue
        at = setb + offset
        first, stride, lowest, highest = word(hd, at), hd[at + 4], hd[at + 5], hd[at + 6]
        for note in range(lowest, highest + 1):
            tone = hd[at + first + (note - lowest) * stride:][:stride]
            sample = samples[struct.unpack_from("<H", tone)[0]] if struct.unpack_from("<H", tone)[0] < len(samples) else None
            if sample is None or tone[3] == 0:
                continue
            blocks, loops, sounds, place = 0, False, False, sample[0]
            while place + 16 <= len(bd):
                blocks, sounds = blocks + 1, sounds or any(bd[place + 2:place + 16])
                if bd[place + 1] & 1:
                    loops = bool(bd[place + 1] & 2)
                    break
                place += 16
            if sounds:
                pitch = struct.unpack_from("b", tone, 5)[0]
                found[number << 8 | note] = Tone(blocks * 28 / sample[1] / 2 ** (pitch / 12), loops, 5 in (tone[0x12], tone[0x13]) and tone[0x31] & 0x77 != 0)
    return found


def variable(data, at):
    value = 0
    while True:
        value, more, at = value << 7 | data[at] & 0x7f, data[at] & 0x80, at + 1
        if not more:
            return value, at


def sequences(sq):
    """[(set, sequence, ticks a second, events)]: only the slots that are in use, events None for a slot that is not."""
    base = word(sq, 0x28)
    for number in range(word(sq, base + 0xc) + 1):
        at = base + word(sq, base + 0x20 + 4 * number)
        for sequence in range(word(sq, at) + 1):
            offset = word(sq, at + 0x10 + 4 * sequence)
            if offset == NONE:
                yield number, sequence, 0, None
                continue
            start = base + offset
            head, rate, size = word(sq, start), struct.unpack_from("<H", sq, start + 6)[0], word(sq, start + 8)
            yield number, sequence, rate or 1000, sq[start + head:start + head + size]


def length(events, rate, bank):
    """(seconds, notes about it) of a sequence, (0, "") when it has no tone that sounds."""
    at, ticks, on, end, flags = 0, 0, {}, 0, set()
    while at < len(events):
        delta, at = variable(events, at)
        ticks += delta
        status = events[at]
        at += 1
        if status == 0xff:
            break
        if status == 0xc0:
            at += 1 if events[at] == 0x7f else 5
            if events[at - 1] == 0 and events[at - 5] < 2:
                flags.add("endless")
            continue
        tone = events[at] << 8 | events[at + 1]
        if status == 0xb0:
            _, at = variable(events, at + 3)
            at += 2
            continue
        velocity, at = events[at + 2], at + 3
        if tone not in bank:
            continue
        if status == 0x90 and velocity:
            on[tone] = ticks / rate
            end = max(end, ticks / rate + min(bank[tone].seconds, LONGEST_NOTE))
            flags |= {"random"} if bank[tone].random else set()
        elif status == 0xa0 and bank[tone].loops and on.pop(tone, None) is not None:
            end = max(end, ticks / rate + 1)
    if any(bank[tone].loops for tone in on):
        flags.add("endless")
    return max(end, ENDLESS if "endless" in flags and end else 0), " ".join(sorted(flags))


def cues(kind, name, prefix, bank, rows, empty):
    hd, bd, sq = (next(data for file, data in bank if file.endswith(end)) for end in (".hd", ".bd", ".sq"))
    sounding = tones(hd, bd)
    same = hashlib.sha1(hd + bd + sq).hexdigest()[:12]
    for number, sequence, rate, events in sequences(sq):
        seconds, notes = length(events, rate, sounding) if events else (0, "")
        if not seconds:
            empty["%s, %s" % (kind, "unused slot" if events is None else "no tone that sounds")] += 1
            continue
        rows.append([prefix + "/%d/%d" % (number, sequence), kind, name, number, sequence, "%.2f" % seconds, notes, "%s/%d/%d" % (same, number, sequence)])


def lines(name, prefix, data, rows, empty):
    """The lines of an .acx: big-endian count at 4, then the place and size of each ADX."""
    for number in range(struct.unpack_from(">I", data, 4)[0]):
        place, size = struct.unpack_from(">II", data, 8 + 8 * number)
        adx = data[place:place + size]
        if len(adx) < 0x14 or adx[:2] != b"\x80\0":
            empty["line, no ADX"] += 1
            continue
        start = struct.unpack_from(">H", adx, 2)[0] + 4
        channels, rate, total = adx[7], *struct.unpack_from(">II", adx, 8)
        # a block of an ADX: a scale of two bytes, then 32 samples of four bits
        if not any(any(adx[at + 2:at + 18]) for at in range(start, min(len(adx) - 17, start + 18 * channels * (total // 32 + 1)), 18)):
            empty["line, silent"] += 1
            continue
        rows.append(["%s/%d" % (prefix, number), "line", name, 0, number, "%.2f" % (total / rate), "", hashlib.sha1(adx).hexdigest()[:12]])


def make_list(_):
    iso = disc.Disc(os.environ["P3VITA_ISO"])
    battle, data = disc.cvm(iso, "BTL"), disc.cvm(iso, "DATA")
    rows, empty, count = [], collections.Counter(), collections.Counter()

    def read(volume, path):
        at, size = volume.find(path)
        volume.fh.seek(at)
        return volume.fh.read(size)
    for number, name in ((0, "COMSE"), (1, "BSE")):
        cues("shared", str(number), name.lower(), [(end, read(data, "SOUND/SPU/%s%s" % (name, end.upper()))) for end in (".hd", ".bd", ".sq")], rows, empty)
    paths = {}
    disc._walk(battle, *battle.root, "", paths)
    for path in sorted(paths):
        stem = path.rsplit("/", 1)[-1].split(".")[0].lower()
        if path.startswith("SKILL/") and path.endswith(".SE"):
            count["SKILL/*.SE"] += 1
            cues("skill", path.lower(), "skill/" + stem, files(read(battle, path)), rows, empty)
        elif path.startswith("MODEL/PACK/") and path.endswith(".PAC"):
            pack = files(read(battle, path))
            for file, content in pack:
                if file.endswith(".se"):
                    count[".se in a pack"] += 1
                    cues("pack", path.lower(), "pack/" + stem, files(content), rows, empty)
                elif file.endswith(".acx"):
                    count[".acx in a pack"] += 1
                    lines(path.lower(), "line/" + stem, content, rows, empty)
    first = {}
    for row in rows:
        row[-1] = first.setdefault(row[-1], row[0])
        row[-1] = "" if row[-1] == row[0] else row[-1]
    out = csv.writer(sys.stdout, delimiter="\t", lineterminator="\n")
    out.writerows([FIELDS] + rows)
    for name, number in [*count.items(), *collections.Counter(row[1] for row in rows).items()]:
        print("%6d %s" % (number, name), file=sys.stderr)
    print("%6d with the same bytes as an earlier one, %.1f h in all, %.1f h without them" % (sum(bool(r[-1]) for r in rows), sum(float(r[5]) for r in rows) / 3600,
          sum(float(r[5]) for r in rows if not r[-1]) / 3600), file=sys.stderr)
    for name, number in empty.items():
        print("%6d left out: %s" % (number, name), file=sys.stderr)
    return 0


# ---- recording

FLIPS = 30                  # game frames a second
SILENCE = {"line": 0.8}     # s after the length on the disc: a pause that is really silent
CUE_SILENCE = 1.6           # with the release and the reverb before it, up to 0.7 s
BATCH = 300                 # s of game time
CUE_BANK = {"comse": 0, "bse": 1}       # the others go to the bank slot of a fight, 2
MARK = "sound cue 0 1 0"    # a sound of the shared bank tells where the log and the recording of a side lie
MARKS_BEFORE, MARK_SECONDS = 3, 3
TIMEOUT = 600
ROUTE = "cues.route"
TRIES = 3                   # PCSX2 can freeze anywhere; the same route goes through the next time


def window(row):
    return round((float(row["seconds"]) + SILENCE.get(row["kind"], CUE_SILENCE)) * FLIPS)


def play(name, start, flips):
    return ["log unit %s begins" % name, start, "sleep " + str(flips), "log unit %s done" % name]


def route(rows):
    marks = [play("mark/%d" % i, MARK, MARK_SECONDS * FLIPS) for i in range(MARKS_BEFORE + 1)]
    steps = ["include %s" % (HERE.parent / "p3/routes/lib/load_slot1_any.route"), "sound stop 0", "sleep 60", *sum(marks[:-1], [])]
    file = None
    for row in rows:
        if row["file"] != file:
            file = row["file"]
            if row["kind"] != "shared":
                steps.append("sound %s %s" % ("pack" if row["kind"] == "line" else "bank", file))
        start = "sound line %s" % row["number"] if row["kind"] == "line" else "sound cue %d %s %s" % (CUE_BANK.get(row["id"].split("/")[0], 2), row["set"], row["number"])
        steps += play(row["id"], start, window(row))
    return "\n".join(steps + ["sleep " + str(MARK_SECONDS * FLIPS)] + marks[-1] + ["exit 0", ""])


def batches(rows):
    """[(name, rows)]: whole banks and packs. The name holds the hash of the route, so another list or another window is another batch."""
    groups, size = [], BATCH * FLIPS
    for row in rows:
        same_file = groups and row["kind"] != "shared" and (groups[-1][-1]["kind"], groups[-1][-1]["file"]) == (row["kind"], row["file"])
        if size >= BATCH * FLIPS and not same_file:
            groups.append([])
            size = 0
        groups[-1].append(row)
        size += window(row)
    return [("%03d-%s" % (i, hashlib.sha1(route(group).encode()).hexdigest()[:8]), group) for i, group in enumerate(groups)]


def make_root(original, root):
    if (root / "ready").exists():
        return
    shutil.rmtree(root, ignore_errors=True)
    root.mkdir(parents=True)
    for part in ("app", "portable"):
        subprocess.run(["cp", "-a", original / part, root / part], check=True)
    (root / "ready").touch()


players = set()


def interrupted(number, _):
    for process in list(players):
        end_group(process)
    os._exit(128 + number)


def end_group(process):
    """A player that crashed leaves its emulator and its X display behind: they would block the next batch."""
    for number in (signal.SIGTERM, signal.SIGKILL):
        try:
            os.killpg(process.pid, number)
        except ProcessLookupError:
            break
        process.poll()
        time.sleep(1)
    process.wait()


def record(a, folder, side, root, display):
    """The exit code of one side of a batch. Only a whole recording leaves `finished` behind, with its seconds."""
    out = folder / side
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir()
    env = dict(os.environ, P3VITA_DISPLAY=display, P3VITA_PCSX2_ROOT=str(root))
    if side == "original":
        command = [sys.executable, HERE / "pcsx2/play.py", folder / ROUTE, out, "--card", a.card, "--no-states", "--sound", "--renderer", "null", "--fps", str(a.fps)]
    else:
        command = [HERE / "run-linux.sh", "-b", a.game, "-o", out, "-r", folder / ROUTE, "-s", a.card, "-t", str(TIMEOUT), "P4PC_SOUND_LOG=1", "P4PC_TURBO=2",
                   "P4PC_AUDIO_DUMP=%s" % (out / "sound.wav")]
    began = time.time()
    with open(out / "play.log", "wb") as log:
        process = subprocess.Popen(command, stdout=log, stderr=log, env=env, start_new_session=True)
        players.add(process)
        try:
            code = process.wait(TIMEOUT + 30)
        except subprocess.TimeoutExpired:
            code = 124
        finally:
            end_group(process)
            players.discard(process)
    if code == 0:
        (out / "finished").write_text("%.1f\n" % (time.time() - began))
    return code


# ---- comparison

BLOCK = RATE // 100
HEARD = 33                  # of 32768: -60 dB
FADED = 100                 # an end: 40 dB below the cue's peak
LEVEL_FAULT, BAND_FAULT = 1.5, 4.0       # dB
BAND_FLOOR = 25             # dB below the loudest band: too little to compare
LENGTH_FAULT, LENGTH_PART = 0.10, 0.10   # s, and of the length: the longer of the two, for the end of a slow fade hangs on a fraction of a dB
DELAY_FAULT = {"line": cmp.DELAY_FAULT}  # s: a stream is decoded first
CUE_DELAY_FAULT = 0.05
BALANCE_FAULT = 3.0         # dB of left less right, in one window; few cues have sides at all, and over a whole cue they can cancel out
UNBALANCED = 2              # windows side by side
OVERLAP = 4                 # windows over each sample
HOLE = 8                    # blocks of silence on one side alone
ALIKE = cmp.FOUND            # the waveform places the start; else the first sound does
REACH = BLOCK               # a steady tone fits in many places, and the starts are known to a block
DRIFT_FAULT = 0.02          # s
CUT = RATE // 2
Heard = collections.namedtuple("Heard", "start end dirty")
COLUMNS = ("verdict", "id", "kind", "started", "length_original", "length_port", "level_original", "level_port", "difference", "likeness", "bands", "delay_ms", "faults")


def calls(side):
    """{unit: the sample of its call}, by the log"""
    if isinstance(side, cmp.Original):
        return {scene.name: scene.at for scene in side.scenes}
    found, unit = {}, None
    for line in open(side.folder / "orpheus.log", errors="replace"):
        if m := cmp.UNIT.search(line):
            unit = m[2] if m[3] == "begins" else None
        elif unit and line.startswith("[snd t=") and "script call" in line:
            found.setdefault(unit, int(line[len("[snd t="):].split("]")[0]))
    return found


def loudest(side, first, last):
    """The peak of each block between two samples"""
    pieces = (side.pcm[2 * max(at, 0):2 * max(at + BLOCK, 0)] for at in range(first, last, BLOCK))
    return [max(max(piece), -min(piece)) if piece else 0 for piece in pieces]


def hole(one, other):
    """The longest silence, in blocks, of one side while the other is well heard"""
    longest = now = 0
    for quiet, loud in zip(one, other):
        now = now + 1 if quiet <= HEARD and loud > 4 * HEARD else 0
        longest = max(longest, now)
    return longest


def hear(side, first, last):
    """The sound between two samples, or None."""
    peaks = loudest(side, first, last)
    start = next((i for i, p in enumerate(peaks) if p > HEARD), None)
    if start is None:
        return None
    faded = max(max(peaks) // FADED, HEARD)
    end = max(i for i, p in enumerate(peaks) if p > faded) + 1
    return Heard(first + start * BLOCK, first + end * BLOCK, start == 0)


class Recording:
    def __init__(self, side):
        self.side, self.calls = side, calls(side)
        marks = []
        for i in range(MARKS_BEFORE + 1):
            at = self.calls.get("mark/%d" % i)
            heard = at is not None and hear(side, at - RATE, at + (MARK_SECONDS - 1) * RATE)
            if not heard:
                raise SystemExit("%s: mark %d is not heard" % (side.folder, i))
            marks.append(heard.start - at)
        self.lag = round(statistics.median(marks[:MARKS_BEFORE]))
        self.drift = (marks[-1] - self.lag) / RATE
        if abs(self.drift) > DRIFT_FAULT:
            raise SystemExit("%s: the log and the recording drift apart by %.3f s" % (side.folder, self.drift))

    def at(self, row):
        return self.calls[row["id"]] + self.lag

    def cue(self, row):
        if row["id"] not in self.calls:
            return None
        first = self.at(row) - RATE // 50
        return hear(self.side, first, first + window(row) * RATE // FLIPS)


def decibels(power):
    return 10 * math.log10(power + 1e-10)


def windows(calc, side, start, end):
    """The levels of windows that overlap by three quarters, from the first that reaches the start: each sample then has the same weight, wherever the windows
    lie. Side by side, they weigh a burst of 40 ms by its place in a window, and a cue that starts 5 ms later in them differs by up to 5 dB from itself."""
    step = calc.window // OVERLAP
    return [calc.levels(side, at) for at in range(start - calc.window + step, max(end, start + 1), step)]


def unbalanced(original, port, floor):
    """The number of windows in which the sides stand to each other in another way"""
    return sum(max(o[0][0], o[1][0]) > floor and max(p[0][0], p[1][0]) > floor and abs((o[0][0] - o[1][0]) - (p[0][0] - p[1][0])) > BALANCE_FAULT
               for o, p in zip(original, port))


def mean_levels(calc, rows):
    """For the left, then the right side: the mean level of the whole and of each band, in dB"""
    return [[decibels(statistics.fmean(10 ** (row[c][band] / 10) for row in rows)) for band in range(1 + calc.bands)] for c in (0, 1)]


def differences(original, port, floor):
    """Port less original, 0 where neither side is above the floor"""
    return [p - o if max(o, p) > floor else 0 for o, p in zip(original, port)]


def judge(calc, original, port, row):
    faults, o, p = [], original.cue(row), port.cue(row)
    line = dict.fromkeys(COLUMNS, "-") | {"id": row["id"], "kind": row["kind"], "started": "%s/%s" % ("yes" if o else "no", "yes" if p else "no")}
    for name, heard in (("original", o), ("port", p)):
        if heard is None:
            faults.append("not heard on the " + name)
        elif heard.dirty:
            faults.append("no silence before it on the " + name)
    if o and p:
        likeness, there = calc.find(original.side, o.start, port.side, p.start, min(o.end - o.start, 2 * RATE), REACH)
        start = there if likeness >= ALIKE else p.start
        delay = (start - port.at(row) - (o.start - original.at(row))) / RATE
        lengths = [(heard.end - heard.start) / RATE for heard in (o, p)]
        longest = max(o.end - o.start, p.end - start)
        rows = windows(calc, original.side, o.start, o.start + longest), windows(calc, port.side, start, start + longest)
        a, b = (mean_levels(calc, side) for side in rows)
        whole = [[side[0] for side in sides] for sides in (a, b)]
        floor = max(map(max, whole)) - BAND_FLOOR
        level = differences(*whole, floor)
        bands = [differences(a[c][1:], b[c][1:], max(floor, max(a[c][1:] + b[c][1:]) - BAND_FLOOR)) for c in (0, 1)]
        worst = [max(pair, key=abs) for pair in zip(*bands)]
        if max(map(abs, level)) > LEVEL_FAULT:
            faults.append("level left %+.1f right %+.1f dB" % tuple(level))
        if max(map(abs, worst)) > BAND_FAULT:
            faults.append("a band differs by %+.1f dB" % max(worst, key=abs))
        if abs(lengths[1] - lengths[0]) > max(LENGTH_FAULT, LENGTH_PART * lengths[0]):
            faults.append("length %+.2f s" % (lengths[1] - lengths[0]))
        if (count := unbalanced(*(side[::OVERLAP] for side in rows), floor)) >= UNBALANCED:
            faults.append("left and right stand differently in %d windows" % count)
        peaks = [loudest(recording.side, first, first + longest) for recording, first in ((original, o.start), (port, start))]
        for name, silent in (("original", hole(*peaks)), ("port", hole(*reversed(peaks)))):
            if silent >= HOLE:
                faults.append("the %s is silent for %.2f s of it" % (name, silent / 100))
        if abs(delay) > DELAY_FAULT.get(row["kind"], CUE_DELAY_FAULT):
            faults.append("delay %+.0f ms" % (delay * 1000))
        line |= {"length_original": "%.2f" % lengths[0], "length_port": "%.2f" % lengths[1], "level_original": "%.1f %.1f" % tuple(whole[0]),
                 "level_port": "%.1f %.1f" % tuple(whole[1]), "difference": "%+.1f %+.1f" % tuple(level), "likeness": "%.3f" % likeness,
                 "bands": " ".join("%+.1f" % value for value in worst), "delay_ms": "%+.0f" % (delay * 1000)}
    return line | {"verdict": "FAULT" if faults else "ok", "faults": ", ".join(faults)}


def spoil(port, what):
    kind, _, value = what.partition(":")
    pcm = port.side.pcm
    if kind == "gain":
        factor = 10 ** (float(value) / 20)
        pcm[:] = array.array("h", (max(-32768, min(32767, round(v * factor))) for v in pcm))
    elif kind == "swap":
        pcm[0::2], pcm[1::2] = pcm[1::2], pcm[0::2]
    elif kind == "cut" and value in port.calls:
        first = 2 * (port.calls[value] + port.lag + RATE // 5)
        pcm[first:first + 2 * CUT] = array.array("h", bytes(4 * CUT))
    else:
        raise SystemExit("--spoil: " + what)


def compare(folder, what=None):
    """The verdict lines of a batch"""
    original, port = Recording(cmp.Original(folder / "original")), Recording(cmp.Port(folder / "port"))
    calc = cmp.Arithmetic(original.side, port.side)
    calc.c.sound_pcsx2_filter(port.side.pointer, port.side.frames)
    if what:
        spoil(port, what)
    return [judge(calc, original, port, row) for row in read_rows(folder / "cues.tsv")]


# ---- the whole run

RECORDINGS = ("sound.wav", "orpheus.log", "sound.tsv")


def read_rows(path):
    with open(path, newline="") as file:
        return list(csv.DictReader(file, delimiter="\t"))


def write_rows(path, fields, rows):
    part = path.with_suffix(".part")
    with open(part, "w", newline="") as file:
        out = csv.DictWriter(file, fields, delimiter="\t", lineterminator="\n")
        out.writeheader()
        out.writerows(rows)
    part.replace(path)


def run(a):
    rows = [row for row in read_rows(a.list) if not a.only or re.search(a.only, row["id"])]
    work = [(a.out.resolve() / "batches" / name, group) for name, group in batches(rows)]
    places = queue.Queue()
    for i in range(a.sessions):
        root = a.out.resolve() / ("root%d" % i)
        make_root(Path(os.environ["P3VITA_PCSX2_ROOT"]), root)
        places.put((root, ":%d" % (a.display + i)))
    pool = concurrent.futures.ThreadPoolExecutor(a.sessions)

    def side(folder, name):
        place = places.get()
        try:
            return next((0 for _ in range(TRIES) if record(a, folder, name, *place) == 0), 1)
        finally:
            places.put(place)
    for number in (signal.SIGINT, signal.SIGTERM):
        signal.signal(number, interrupted)
    jobs, began = {}, time.time()
    for folder, group in work:
        if (folder / "verdicts.tsv").exists():
            continue
        folder.mkdir(parents=True, exist_ok=True)
        (folder / ROUTE).write_text(route(group))
        write_rows(folder / "cues.tsv", FIELDS, group)
        jobs[folder] = [pool.submit(side, folder, s) for s in ("original", "port") if not (folder / s / "finished").exists()]
    print("%d batches, %d still to do" % (len(work), len(jobs)), flush=True)
    for folder, sides in jobs.items():
        codes = [job.result() for job in sides]
        try:
            if any(codes):
                raise SystemExit("a side does not come to its end: see its play.log and orpheus.log")
            verdicts = compare(folder)
        except (SystemExit, OSError) as error:
            print("%s: no verdict, run again to retry: %s" % (folder.name, error), flush=True)
            continue
        write_rows(folder / "verdicts.tsv", COLUMNS, verdicts)
        faults = sum(v["verdict"] != "ok" for v in verdicts)
        print("%s: %d cues, %d faults, %.0f s since the start" % (folder.name, len(verdicts), faults, time.time() - began), flush=True)
        if not a.keep and not faults:
            for s in ("original", "port"):
                for file in RECORDINGS:
                    (folder / s / file).unlink(missing_ok=True)
    verdicts = [v for folder, _ in work if (folder / "verdicts.tsv").exists() for v in read_rows(folder / "verdicts.tsv")]
    write_rows(a.out / "verdicts.tsv", COLUMNS, verdicts)
    faults = sum(v["verdict"] != "ok" for v in verdicts)
    print("%d of %d cues have a verdict, %d faults: %s" % (len(verdicts), len(rows), faults, a.out / "verdicts.tsv"))
    return 1 if faults or len(verdicts) < len(rows) else 0


def compare_one(a):
    verdicts = compare(a.batch, a.spoil)
    out = csv.DictWriter(sys.stdout, COLUMNS, delimiter="\t", lineterminator="\n")
    out.writeheader()
    out.writerows(verdicts)
    return 1 if any(v["verdict"] != "ok" for v in verdicts) else 0


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = p.add_subparsers(dest="command", required=True)
    commands.add_parser("list")
    c = commands.add_parser("run")
    c.add_argument("list", type=Path)
    c.add_argument("out", type=Path)
    c.add_argument("--card", type=Path, required=True, help="a save in a silent room")
    c.add_argument("--game", type=Path, required=True)
    c.add_argument("--sessions", type=int, default=2, help="games at once, both sides together")
    c.add_argument("--display", type=int, default=700, help="the first X display, one for each session")
    c.add_argument("--only", metavar="REGEX", help="these ids")
    c.add_argument("--fps", type=float, default=0, help="the speed of PCSX2, 30 for a console's; default as fast as it goes")
    c.add_argument("--keep", action="store_true", help="keep the recordings of batches without a fault too")
    c = commands.add_parser("compare")
    c.add_argument("batch", type=Path)
    c.add_argument("--spoil", metavar="WHAT")
    a = p.parse_args()
    sys.exit({"list": make_list, "run": run, "compare": compare_one}[a.command](a))


if __name__ == "__main__":
    main()
