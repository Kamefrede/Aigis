#!/usr/bin/env python3
"""Checks how tools/p3vita/sound-cmp.py judges the volume of the music and reads the port's log, without the games and the disc: the volumes come from a
model of the driver, as H_Snd_Init sets it up.

    python3 tools/p3vita/sound_cmp_test.py
"""
import importlib.util
import math
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("sound_cmp", HERE / "sound-cmp.py")
cmp = importlib.util.module_from_spec(spec)
spec.loader.exec_module(cmp)

LEVEL, BEGIN = -30, 200         # tenths of a dB; the pass in which the asked fade begins


def driver(voices, asked, lowered=60, ends=600):
    """(volumes, last sample) of music under voices [(first, last pass)] that an event fades out over `asked` passes"""
    volumes, under, target, step, down = [(0, LEVEL)], 1.0, 1.0, 0, False
    for i in range(1, ends):
        talk = any(first <= i < last for first, last in voices)
        if talk != down:
            below, settled = -200 * math.log10(under), step == 0
            passes = max(0, 15 - 3 * below) if talk else 180 if settled else max(0, 15 - below / 4)
            target, down = 10 ** (-lowered / 200) if talk else 1.0, talk
            step = (target - under) / passes if passes >= 1 else target - under
        under = under + step
        if (step < 0 and under <= target) or (step > 0 and under >= target):
            under, step = target, 0
        left = 1 - max(0, i - BEGIN) / asked
        volume = round(LEVEL + 200 * math.log10(under) + 200 * math.log10(left)) if left > 1e-6 else -960
        if volume != volumes[-1][1]:
            volumes.append((round(i * cmp.PASS), volume))
        if volume == -960:
            break
    return volumes, round((i + 2) * cmp.PASS)


def asked(*arguments, **options):
    volumes, last = driver(*arguments, **options)
    return {passes: left for passes, (_, left) in cmp.asked_fades(volumes, 0, last, LEVEL).items()}


def check_fades():
    talks = {"no voice": [], "over before": [(50, 190)], "over in the fade": [(50, 230)], "begins in the fade": [(240, 400)], "both": [(50, 215), (250, 400)]}
    for name, voices in talks.items():
        assert asked(voices, 120) == {120: []}, name
        assert asked(voices, 240).get(120) != [], name + ": a fade that takes twice as long"
    assert not asked(talks["over in the fade"], 120, lowered=90), "the music goes too low under the voice"
    assert 120 in asked(talks["over in the fade"], 120, ends=BEGIN + 60), "the scene ends in the fade"


def check_log():
    log = """[input_script] log: flip=10 unit E1 begins
[open flip=11 t=1000] VOL:EVE_010.ADX
play adx se 10
[snd t=1100] stream_play v=2 on=1 rate=24000.0 category=0
play AdxSe start frame=1
play adx se 0
[open flip=12 t=40000] VOL:V001001.AFS
[member flip=12 t=40000] VOL:V001001.AFS 3 sector=1 sectors=9
[open flip=12 t=40001] VOL:EVE_011.ADX
[snd t=40100] stream_play v=1 on=1 rate=24000.0 category=0
[snd t=40101] stream_play v=2 on=1 rate=24000.0 category=0
[member flip=20 t=90000] VOL:V001001.AFS 4 sector=9 sectors=9
[snd t=90100] stream_play v=1 on=1 rate=24000.0 category=0
[input_script] log: flip=30 unit E1 done
"""
    with tempfile.TemporaryDirectory() as folder:
        (Path(folder) / "orpheus.log").write_text(log)
        (Path(folder) / "sound.wav").write_bytes(bytes(12) + b"data" + bytes(4 + 4 * 100000))
        port = cmp.Port(Path(folder))
    assert [s.name for s in port.starts] == ["VOL:EVE_010.ADX", "VOL:V001001.AFS 3", "VOL:EVE_011.ADX", "VOL:V001001.AFS 4"], "`play adx se 0` stops a channel"
    voice, effect = port.starts[1:3]
    heard = 40100 + cmp.STREAM_DELAY
    assert [port.player(start, heard) for start in (voice, effect)] == ["1", "2"], "a voice and an effect that start at once"


if __name__ == "__main__":
    check_fades()
    check_log()
    print("ok")
