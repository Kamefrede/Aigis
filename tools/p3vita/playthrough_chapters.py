"""The chapters of playthrough.py: one route of tools/p3/routes each, from a save to the next save, New Game to the ending."""
import dataclasses


@dataclasses.dataclass(frozen=True)
class Chapter:
    name: str
    route: str
    until: str                          # the date of the save it ends with, or a day before it
    params: tuple = ("",)               # ROUTE_PARAMS, one for each try. The next one plays only after a lost fight
    days: bool = False                  # plays a few evenings a run, again until the save has reached `until`
    needs: str = ""                     # a line the log must have, for a chapter that ends without a save
    note: str = ""                      # what is not proven about it


UNPROVEN = "new route, not run yet"
NEW_SAVE = "the save after the operation is new, not run yet"


def after_operation(name, route, until, note=""):
    return Chapter(name, route, until, ("END=save N=0",), note=note)


def days(until, note=""):
    return Chapter("days-to-" + until.replace("/", "-"), "playthrough-days", until, ("N=6 UNTIL=" + until,), days=True, note=note or UNPROVEN)


CHAPTERS = (
    Chapter("new-game", "save-lounge-4-18", "4/18"),
    Chapter("first-tartarus", "save-entrance-4-20", "4/20"),
    Chapter("tutorial", "save-entrance-4-20-return", "4/20"),
    Chapter("days-to-4-21", "save-lounge-4-21", "4/21"),
    Chapter("days-to-4-25", "save-lounge-4-25", "4/25"),
    Chapter("forced-night", "save-lounge-5-1", "5/1", ("W=240", "W=0", "W=140", "W=400")),
    Chapter("days-to-5-8", "save-lounge-5-8", "5/8"),
    Chapter("operation-5-9", "save-lounge-5-11", "5/11", ("BOSS=debug_win W=200", "BOSS=debug_win W=300")),
    days("6/6"),
    Chapter("operation-6-8", "save-lounge-6-9-debug", "6/9"),
    days("7/6"),
    after_operation("operation-7-7", "operation-7-7", "7/8", NEW_SAVE),
    days("7/18"),
    after_operation("yakushima", "beach-7-20", "7/23", "the days before the beach and the save after it are new, not run yet"),
    after_operation("operation-8-6", "operation-8-6", "8/8", NEW_SAVE),
    days("8/25", UNPROVEN + ", and it may have to save by day"),
    days("9/4"),
    after_operation("operation-9-5", "operation-9-5", "9/6", NEW_SAVE),
    days("10/3"),
    after_operation("operation-10-4", "operation-10-4", "10/5", NEW_SAVE),
    days("10/31"),
    after_operation("operation-11-3", "operation-11-3", "11/4", NEW_SAVE),
    days("11/16"),
    after_operation("kyoto", "playthrough-kyoto", "11/20", UNPROVEN + ": 11/17 and 11/18 at the inn had no route"),
    after_operation("operation-11-22", "operation-11-22", "11/23", UNPROVEN + ", its night is that of kyoto-to-new-year"),
    days("12/26"),
    after_operation("new-year", "new-year-to-1-31", "1/1", "the save of 1/1 is new. 12/31's choice is the entry under the cursor"),
    days("1/30"),
    Chapter("briefing-1-31", "briefing-1-31", "1/31", note=UNPROVEN + ": nobody listed the people of that briefing"),
    after_operation("last-battle", "last-battle-to-ending", "3/3", "the save of 3/3 is new, not run yet"),
    Chapter("ending", "story-ending", "3/5", needs="W4 ending-title"),
)
