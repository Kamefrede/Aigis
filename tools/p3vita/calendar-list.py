#!/usr/bin/env python3
"""List what the story does on each day of the Journey, read from the retail Persona 3 FES (USA) disc, and the chapter of playthrough.py that plays it.

    P3VITA_ISO=GAME.iso python3 tools/p3vita/calendar-list.py > calendar.tsv

One day a line, 4/5 to 3/5, tab separated, after a header line. The list is game data: keep it out of git.

    date, weekday   the game's year, 2009
    kind            `full moon`, `exam`, `trip`, `story`, `skipped` (a forced row jumps over the day), `holiday` or `free`, the first that fits
    forced          the rows of the calendar's event table that always play, as TIME NAME. TIME as in sweep-list.py: t5 after school, t6 evening, t8 Dark Hour
    optional        the rows that ask for a choice, a club or a Social Link
    control         the rooms where a forced row leaves the player to walk, so where a route has to act
    chapter, route  what plays the day
    gap             what is not covered, or not proven

A row (decomp/include/comuTable.h SiteibiEvent) is forced when its only condition is its own "has played" flag. The game logs the number of each row it
starts (`## EXEC EVENT = N ##`), so playthrough.py can tell a forced row that never came.
"""
import collections
import importlib.util
import os
import re
import struct
import sys
from pathlib import Path

from playthrough_chapters import CHAPTERS

HERE = Path(__file__).resolve().parent
MONTH_DAYS = {4: 30, 5: 31, 6: 30, 7: 31, 8: 31, 9: 30, 10: 31, 11: 30, 12: 31, 1: 31, 2: 28, 3: 31}
WEEKDAYS = ("Su", "Mo", "Tu", "We", "Th", "Fr", "Sa")
FIRST_MONTH, FIRST_DAY = 4, 5       # day 0, a Sunday
GOOD_ENDING, BAD_ENDING = 2958, 2959    # the flag of 12/31's choice: 2958 goes on to 1/31, 2959 skips to 3/3
OPERATIONS = {(4, 9), (5, 9), (6, 8), (7, 7), (8, 6), (9, 5), (10, 4), (11, 3), (12, 2), (1, 31)}
CMD_FIELD = 33

Row = collections.namedtuple("Row", "number month day time name forced ending rooms end")


def load(name):
    spec = importlib.util.spec_from_file_location(name.replace("-", "_"), HERE / (name + ".py"))
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    return module


def day_number(month, day):
    """Days since 4/5, as the game counts them."""
    number, at = day - FIRST_DAY, FIRST_MONTH
    while at != month:
        number += MONTH_DAYS[at]
        at = at % 12 + 1
    return number


def date_of(number):
    month, day = FIRST_MONTH, FIRST_DAY + number
    while day > MONTH_DAYS[month]:
        day -= MONTH_DAYS[month]
        month = month % 12 + 1
    return month, day


def read_rows(iso):
    """Every row of the calendar's event table, in the order of the game's row numbers."""
    sweep = load("sweep-list")
    image = sweep.disc.Disc(iso)
    image.check()
    pack = sweep.pack_entries(sweep.disc.cvm(image, "DATA").read("EVENT/COMUPACK.PAK"))
    commands = sweep.flw_dis.cmd_table(image.iso.read(sweep.disc.ELF))
    script = pack["SITEIBIEVENT.BF"]
    procedures = sweep.procedure_names(script, 0)
    rooms = collections.defaultdict(list)
    for call in sweep.script_calls(script, 0, commands):
        if call.command == CMD_FIELD and call.args[0] is not None:
            rooms[call.procedure].append("f%03d_%03d" % call.args[:2])

    table = pack["COMUTABLE.BIN"]
    offset, size = sweep.rows(table[4:4 + 8 * 0x90], "<II")[0x60]
    raw = list(sweep.rows(table[offset:offset + size], "<3BxHBB4B6H"))
    shared = collections.Counter(row[-1] for row in raw)
    found = []
    for number, (month, day, time, script_id, variant, sub, end_month, end_day, _, link, _, on1, on2, off1, off2, sets) in enumerate(raw):
        procedure = sub == 0xff
        name = procedures[script_id] if procedure else "E%03d_%03d" % (script_id, variant)
        once = off1 == sets and not off2 and shared[sets] == 1
        plain = not off1 and not off2 and not sets
        ending = on1 if on1 in (GOOD_ENDING, BAD_ENDING) else 0
        forced = link == 0xff and on2 == 0 and on1 in (0, GOOD_ENDING) and (once or plain)
        found.append(Row(number, month, day, time, name, forced, ending, tuple(rooms[script_id]) if procedure else (), (end_month, end_day)))
    return found


def read_answer_steps(iso):
    """The steps of The Answer in the order they play: the names of their procedures, which the game logs as each starts."""
    sweep = load("sweep-list")
    image = sweep.disc.Disc(iso)
    image.check()
    data = sweep.disc.cvm(image, "DATA")
    procedures = sweep.procedure_names(sweep.pack_entries(data.read("EVENT/COMUPACK.PAK"))["SITEIBIEVENT.BF"], 0)
    return [procedures[number] for number, _, mode in sweep.rows(data.read("EVENT/AEGIS_SEQ.BIN"), "<HBB36x") if mode == 0xff]


def holidays():
    source = (HERE.parents[1] / "decomp/src/datCalendar.c").read_text()
    months = {name: n for n, name in enumerate(("JANUARY FEBRUARY MARCH APRIL MAY JUNE JULY AUGUST SEPTEMBER OCTOBER NOVEMBER DECEMBER").split(), 1)}
    return {(months[m], int(d)) for m, d in re.findall(r"\{CALENDAR_MONTH_(\w+), (\d+)\}", source)}


def kind_of(date, weekday, rows, off, skipped):
    if date in OPERATIONS:
        return "full moon"
    if any(r.name.startswith("siken") for r in rows):
        return "exam"
    if (7, 20) <= date <= (7, 22) or (11, 17) <= date <= (11, 20):
        return "trip"
    if rows:
        return "story"
    if date in skipped:
        return "skipped"
    return "holiday" if weekday == 0 or date in off else "free"


def main():
    rows = read_rows(os.environ["P3VITA_ISO"])
    by_day = collections.defaultdict(list)
    for row in rows:
        by_day[row.month, row.day].append(row)
    off = holidays()
    skipped = {date_of(n) for r in rows if r.forced or r.ending == GOOD_ENDING for n in range(day_number(r.month, r.day) + 1, day_number(*r.end))}
    print("date\tweekday\tkind\tforced\toptional\tcontrol\tchapter\troute\tgap")
    last = -1
    spans = []
    for chapter in CHAPTERS:
        end = day_number(*map(int, chapter.until.split("/")))
        spans.append((last + 1, end, chapter))
        last = max(last, end)
    for number in range(day_number(3, 5) + 1):
        date = date_of(number)
        today = by_day[date]
        forced = [r for r in today if r.forced]
        optional = [r for r in today if not r.forced]
        weekday = number % 7
        playing = [c for start, end, c in spans if start <= number <= end]
        print("\t".join(("%d/%d" % date, WEEKDAYS[weekday], kind_of(date, weekday, forced, off, skipped), " ".join("t%d %s;" % (r.time, r.name) for r in forced),
                         " ".join("t%d %s;" % (r.time, r.name) for r in optional), " ".join(sorted({room for r in forced for room in r.rooms})),
                         " ".join(c.name for c in playing), " ".join(c.route for c in playing), "; ".join(c.note for c in playing if c.note))))


if __name__ == "__main__":
    main()
