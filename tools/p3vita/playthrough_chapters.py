"""The chapters of playthrough.py by story: one route of tools/p3/routes each, from a save to the next save, New Game to the ending."""
import dataclasses


@dataclasses.dataclass(frozen=True)
class Chapter:
    name: str
    route: str
    until: str                          # the date of the save it ends with, or a day before it. In The Answer, the last step of the story it plays
    params: tuple = ("",)               # ROUTE_PARAMS, one for each try. The next one plays only after a lost fight
    days: bool = False                  # plays a few evenings a run, again until the save has reached `until`
    needs: str = ""                     # a line the log must have, for a chapter that ends a story
    saves: bool = True                  # False: it ends without a save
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
    Chapter("last-battle", "last-battle-to-ending", "3/3", tuple("END=save N=0" + t for t in ("", " SEED=1", " SEED=2", " WEAPON=0 SEED=3", " SEED=4")), note="the save of 3/3 is new, not run yet"),
    Chapter("ending", "story-ending", "3/5", needs="W4 ending-title", note="its clear save starts New Game+, not checked yet"),
)

NEW_GAME_PLUS = (Chapter("new-game-plus", "save-lounge-4-18-plus", "4/18", note=UNPROVEN), *CHAPTERS[1:])


def answer(name, until, flag):
    tries = ("", " WEAPON=0", " WEAPON=0 SEED=1", " WEAPON=0 SEED=2", " WEAPON=1 SEED=3")  # his level is that of the first door: a boss can end the fight in one turn
    return Chapter(name, "answer-chapter", until, tuple("UNTIL=%d%s" % (flag, t) for t in tries), note=UNPROVEN + " in chapters")


# The date goes to and fro between 3/31 and 4/2, so a chapter ends with a step of EVENT/AEGIS_SEQ.BIN. The flag is the one that step sets as it ends
ANSWER = (
    Chapter("opening", "answer-opening", "phase_op", note="played to the lounge, its save has not passed yet"),
    answer("door-1", "phase_paulo", 734),
    answer("door-2", "phase_dng02", 722),
    answer("door-3", "phase_dng03", 723),
    answer("door-4", "phase_dng04", 724),
    answer("door-5", "phase_dng05", 725),
    answer("door-6", "phase_dng06", 726),
    answer("door-7", "phase_dng07", 728),
    answer("duel-1", "phase_sanadaamada", 730),
    answer("duel-2", "phase_junpeikoro", 731),
    answer("duel-3", "phase_yukarimituru", 732),
    Chapter("answer-ending", "answer-ending", "phase_end", needs="ANSWER ending-title", saves=False, note=UNPROVEN + " in chapters"),
)

STORIES = {"journey": CHAPTERS, "answer": ANSWER, "newgameplus": NEW_GAME_PLUS}
