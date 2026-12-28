# Input scripts

An input script, or route, plays the game without a person. It presses a button when the game's own memory says that the game can take the press, so
the same route works at any speed. The routes are in `tools/p3/routes`. To test a scene, start with [Scenes in one command](#scenes-in-one-command).
This runs one route by hand on the [Linux build](../BUILDING.md#linux-for-the-tests):

```sh
python3 tools/p3/routes/flatten.py tools/p3/routes/scenario-title.route /tmp/title.flat
P4PC_INPUT_SCRIPT=/tmp/title.flat P4PC_TURBO=1 P4PC_ISO=/path/to/disc.iso ~/.cache/p3vita/build-linux/p3pc
```

The game reads one file, so `flatten.py` puts the included files into it. The scripts under `tools/p3vita` do this themselves.

The game writes a line for most steps, with the line number of the flat file:

```
[input_script] line 22 ok flip=4385 waited=3521: talk until field=f006_003 control
```

A step that waits too long writes the step, the state, each condition with yes or NO, the running tasks and the game's last lines. The game
then exits with code 4. `tools/p3/routes/compare.py A.out B.out` compares two runs step by step.

A flip is one frame that the game hands over. `P4PC_TURBO=1` removes the frame limit. `P4PC_TURBO=2` also draws nothing.

## Steps

One step a line. `#` starts a comment. Times are in flips.

| Step | What it does |
|---|---|
| `wait COND... [timeout=N] [stable=N]` | Waits until all conditions hold for `stable` flips in a row: 2, or 4 with `control`. The timeout is 6000 |
| `press BTN [hold=N] [gap=N]` | Presses for 3 flips, then waits for 2 |
| `hold BTN N`, `hold BTN until COND...` | Holds a button, or several as in `up+left` |
| `spam BTN [every=N] [hold=N] until COND...` | Presses every 40 flips, and never while the condition holds |
| `talk [idle=N] [hold=BTN] until COND...` | Presses Cross when a page or a choice waits for it, and every `idle` (90) flips otherwise. It takes the choice under the cursor |
| `talk pick=N until COND...` | As `talk`, but each question gets its entry N, counted from 0, or its last one when it has fewer. A question that comes back gets the next entry, so that a menu ends |
| `nav BTN until COND...` | Moves the cursor of a fight's menu. Presses only when the menu takes a press |
| `sleep N` | Waits N flips |
| `label NAME`, `goto NAME [if COND...]` | Jumps |
| `inc K`, `zero K` | Counts in counter 0 to 7. The condition is `ctrK>=N` |
| `assert COND...` | Fails at once when a condition is false |
| `where TEXT` | Writes a log line with the scene and the place where the hero stands |
| `log TEXT`, `shot NAME` | Writes a log line, or a screenshot `shot_NAME.png` beside the path in `P4PC_CAPTURE_PNG` |
| `measure` | Draws each frame from here on and starts a new performance window |
| `exit [CODE]` | Leaves the game after a pending screenshot. Without it the game plays on |
| `key NAME` | A keyboard key for the settings code only. Needs `P4PC_SETTINGS_TEST=1` |
| `dump TAG` | Writes the game's memory to `PREFIX_FLIP.bin`. `P4PC_DUMP_RAM` is the prefix, and the tag is only for the log |

`!COND` holds when the condition does not. `or` between groups of conditions means that one whole group must hold. A step with `until` takes `timeout=N` too.
`else=LABEL` on `wait`, `assert` or a step with `until` jumps instead of failing.

These steps change the game. Use them to reach a scene, not to prove that a player can:

| Step | What it does |
|---|---|
| `teleport X Y Z` | Moves the party |
| `teleport enemy [N] [maxgroup=G] [mingroup=G]` | Moves the party onto an enemy. Contact starts the fight |
| `teleport hit ID` | Moves the party onto a hit box of the scene (a hexadecimal number). In Tartarus, 3400 is the stairs up |
| `teleport ap` | Moves the party onto the Access Point of the floor |
| `event E338_003 [sub=N] [link=L]` | Starts an event scene, and ends when it plays. `link` is its Social Link |
| `area f007_002 [at=N] [silent]` | Enters an area at the marker N, and ends when it is on screen. `silent` leaves out the scene that the area's own script plays on arrival |
| `floor N [at=N]` | Enters floor N of Tartarus or the Abyss, and ends when it is on screen. The game makes its Shadows. |
| `movie N` | Plays movie N (0 to 43, `HSfdId` in `decomp/include/h_sfdply.h`) as the game's script command does, and ends when its first picture is out |
| `sound KIND ...` | Calls the game's own sound functions: `bgm N`, `ambience FILE`, `file FILE`, `archive MAJOR MINOR` then `voice N`, `bank FILE` then `cue 2 SET SEQUENCE`, `pack FILE` then `line N`, `stop CHANNEL` |
| `flag N V` | Sets flag N of the game to V (0 or 1) |
| `script FILE PROCEDURE [timeout=N]` | Starts a procedure of a game script as a hit box would, when the hero has control, and ends when it has started. See below for FILE |
| `reach N` | The hero's swing in the field hits every Shadow in sight within N, all around him. A Cross with one in reach always swings |
| `foehp N`, `partyhp N` | Sets the hit points of all enemies, or of the living party, in a fight. `foehp N keep` and `partyhp N keep` set them again at each flip until the next such step. See below for one unit |
| `foebad MASK`, `partybad MASK` | Gives all enemies, or the living party, these ailments in a fight. The mask is hexadecimal: 1 charm, 2 distress, 4 panic, 8 fear, 10 rage, 20 freeze, 40 shock, 80 poison. 0 cures them |
| `poke ADDR[>OFF] VALUE` | Writes 16 bits of the game's memory at an even hexadecimal address, for a state that no other step gives. `>OFF` follows the pointer at ADDR |
| `partymember SLOT ID` | The companion in SLOT (0 to 2) becomes the party member ID from the next fight on. 0 empties the place |
| `partyskill SKILL [ID]` | The last skill of the Persona of all party members, or of member ID, becomes SKILL in a fight. `0x1de` repels fire, `0x1df` absorbs it (`skillIds.h`) |
| `tactic N` | Gives every living companion in a fight this tactic: 1 Act Freely, 2 Knock Down, 3 Attack Fallen, 4 Full Assault, 5 Heal/Support, 6 Conserve SP, 7 Assign Target (the first enemy), 8 Same Target, 9 Stand By, 10 Orgia Mode |
| `party 2,4,5` | Makes these characters the companions from the next scene on, as the save has them. Characters 2 to 5 and 7 to 10 |
| `people off` | From here to the end of the route, the field draws no character, the hero included, and no shadow of one. They still stand and walk there |
| `actlog 1` | From here on, writes a line for each action of a fight. See below. `actlog 0` ends it |
| `rng`, `rngload`, `rngarm`, `rnglog` | Load and log the state of the random numbers, to compare a fight with a PS2 |
| `rngkeep SEED` | From here on, the random numbers of a fight depend only on its turn and on what each unit does, so that the port and a PS2 play the same turns. `rngkeep 0` ends it |

A third word limits `foehp`, `partyhp`, `foebad` and `partybad` to some units: `allies` is the party without the hero, and a number is one character or enemy.
So `partyhp 40 allies` hurts the companions, and `partybad 8 2` frightens character 2.

A line of `actlog` is the same text on the port and on a PS2, so `diff` or `tools/p3vita/companion-tactics.py` compares two runs:

    act 19 p4:1 tactic 1 command 2 skill c2 item 0 to p3:2 | p1:0=999/999/0 p4:1=120/254/0 ...

It has the turn, the unit, its tactic, the command (`BtlCommandId`: 1 attack, 2 skill, 6 escape, 7 wait), the skill and the item in hexadecimal, and the targets. After the bar
stand the HP, the SP and the ailments (`UNIT_BADSTATUS_*`) of each unit after the action. `p4:1` is character 4 of the party at place 1 of the fight, and `f` an enemy.
A place counts the units that are there, so it changes when one leaves. `companion-tactics.route` plays each tactic this way.

`teleport` takes `off=X,Z` (a distance from the target), `nudge=BTN`, `post=N` and `press=BTN`. The game updates the hero only while he walks, so the step
holds `nudge` (up) until he has moved, and for `post` (4) flips more. He then faces that way.

`press=BTN` is held for the same time. Some doors ask that he faces them. Others give a prompt for one flip only, so they need `post=0` or `press=cross`.

`event`, `area` and `floor` take `date=M/D` and `time=N` (0 to 8, see the condition `time`). They wait until the player can walk or no scene runs, then ask as the
game's own scripts do. When the game does not start the scene within `timeout`, the step fails and says what it waited for. They set no story flags and no party.
A scene that reads those shows what the save has: after 3/3, for instance, a flag hides the days to the full moon in the date display.

Both steps have run on the original and on the port. `tools/p3vita/sweep-scenes.py` uses them to take pictures of all scenes, areas and movies,
and `tools/p3vita/sweep-rank-scenes.py` lists those pictures with the most suspicious pairs first.
With `--check` it also compares each unit at full resolution while it runs, and `tools/p3vita/closeups.py` draws the small faults as close-ups.
Without `at`, the hero stands at the room's origin. In Tartarus no floor is there: `at=0` is the entrance, and `at=1` can start a boss. A generated floor
(`f021_000` and the like) stays black. Some events leave a screen effect on that only the story's next scene ends, on both sides: `E990_003` is one.
`event` ends as the scene begins, while the screen can still be white. Wait for `event_frame=N` before a picture. Then `talk until event_over` plays it to
the end, and the next `event` can follow. A scene stops at its own last frame, so a wait for a later one never ends. `lib/event_pictures.route` does all this.

`movie` waits as `event` does. A movie takes the scene away, so enter an area or start an event after `movie_over`. A `shot` shows the frame after the one that
`movie_frame` names: for frame 100, use `wait movie_frame=99 stable=1`. The log names the frame of each picture, and at the end the first and last frame,
the length in flips, and the frames that were skipped or held.

`flatten.py` adds a few words of its own:

- `include FILE NAME=VALUE...` inserts a file. `$NAME` in it becomes the value. `default NAME VALUE` sets one that was not given.
- `ROUTE_PARAMS="NAME=VALUE ..."` in the environment gives values to the top file.
- Labels belong to one inclusion of a file. `^LABEL` is a label of the file that included this one.
- `{$X+90}` is a sum of whole numbers.

## Conditions

| Condition | True when |
|---|---|
| `field=f007_002`, `near=X,Z,R` | The hero is in this scene, or near this place |
| `control`, `nocontrol` | The player can walk, or can not. No message, map, menu or fight is open |
| `acting=WHO:STATE` | A unit of the fight has reached this state of its action |
| `btlcam=N`, `cut` | The battle camera is in state N, or has changed its state since the step began |
| `movie_frame=N`, `movie_over` | The movie of the `movie` step has reached its frame N by the player's own count, or has ended |
| `script_over=N`, `script_stops=N`, `script_waits` | During a `trace`: the script of the step `script` asks for a day, scene, floor, fight or film, or has been over for N flips. `script_waits`: it waits for a menu to be left, or has done nothing new for 600 flips. `script_stops`: either of them |
| `event_over`, `event_frame=N` | The event has ended (the player can walk, or no scene runs), or has reached its own frame N |
| `prompt` | Cross would act: a door or a person is in reach |
| `msg_open`, `msg_closed`, `msg_ready` | A message is open, is closed, or its page waits for a button |
| `choice`, `nochoice`, `choice_ready`, `choice_cursor=N` | A choice is open, is not, takes input, or is on entry N |
| `proc=NAME`, `proc_end=NAME`, `log=TEXT` | The game has written this line since the last `wait` or `until` ended |
| `task=NAME`, `notask=NAME` | A task of the game runs, or does not. Put quotes around a name with a space |
| `menu=townmap`, `slot=N`, `cursor=N` | The Town Map takes input, or its cursor is on this place (`slot`) or row (`cursor`) |
| `title=N`, `title_ready`, `title_cursor=N` | The title: 5 opening movie, 8 "press any button", 17 first menu, 9 second menu |
| `date=M/D`, `day=N`, `time=N` | The calendar. Day 0 is 4/5. Times: 1 early morning, 5 after school, 6 evening, 7 late night, 8 Dark Hour |
| `flag=N[:V]`, `noflag=N` | A flag of the game is set (or is V), or is not set |
| `floor=N`, `access`, `hit=ID`, `nohit=ID` | The Tartarus floor, its Access Point, a hit box of the scene |
| `enemy`, `enemy<N`, `enemy>N` | A living Shadow is on the floor, or one whose group is smaller or larger than N |
| `flip=N`, `ms=N` | At least this flip, or this many milliseconds since the step began |
| `slrank=L:N`, `slrank=L:>N`, `slactive=L` | The rank of a Social Link, or the link whose event runs |

In a fight:

| Condition | True when |
|---|---|
| `battle`, `nobattle` | A fight runs, or does not |
| `battle=command`, `battle=target`, `battle=allout` | The wheel, the target choice or the All-Out Attack question waits |
| `herohp<N`, `herosp<N`, `allylow<N`, `anydead` | The state of the party |
| `bpcID<N`, `bspID<N`, `bdeadID` | HP, SP or death of one party member, by character number |
| `efoeID`, `efhpID<N`, `efspID<N`, `efdownID` | A living enemy with this number is there, has fewer than N HP or SP, or is down |
| `efweakID_E`, `efnullID_E` | That enemy is weak to element E, or resists it. 0 slash, 1 strike, 2 pierce, 3 fire, 4 ice, 5 electricity, 6 wind |
| `atacID_N`, `tacticcur=N` | A member's tactic, or the cursor of the tactics list |

In the field, `fhero<N`, `fsp<N`, `fhp<N`, `fpcID<N`, `fspcID<N` and `fdead` read the party in the same way, and `flv<N` the hero's level.
`parseCond1` in `src/platform/pad/input_script.c` has the rest, such as `wheel=N`, `turn=ID` and `have=ITEM`.

For a menu without a condition of its own, read a word:

- `tw=TASK:OFF[>OFF...]:VAL` reads the work area of a running task. Each `>` follows a pointer. `tw16=` and `tw8=` read 16 and 8 bits. `:!VAL` means not equal.
- `word=ADDR[>OFF...]:VALUE` reads a game address.

## Run one script procedure

FILE of the step `script` says where the procedure is:

| FILE | Script |
|---|---|
| `area` | The one of the area, `FNNN.BF` in the room's pack |
| `room` | The one of the room's people, `NSNNN_NNN.BF` |
| `field`, `npccomu`, `siteibievent` | `FIELD.BF`, `NPCCOMU.BF` and the event master, which are always loaded |
| a path such as `field/script/lmap.bf` | A file of the disc |

```
area f007_002 date=5/8 time=6
script area save_point timeout=600
talk pick=0 idle=60 until event_over stable=60 timeout=3000
```

`P4PC_SCRIPT_LOG=1` logs each procedure, command and answer that runs. `tools/p3vita/script-coverage.py LOG...` lists what has run and what is missing.
`P4PC_SCRIPT_HEAP_LOG=1` logs the heap of the scripts and the tasks at each `state back`, new area and new day. `=2` adds its blocks. The heap has room
for 500 blocks. `tools/p3vita/pcsx2/play.py` logs the same for the original. A room that is entered from itself keeps the task records of the followers until
another room is entered, on both sides: about 70 times in the Tartarus Entrance with two followers fill the heap.
`tools/p3vita/sweep-scripts.py` plays every procedure with each of its answers. A procedure that reads the person talked to, a party member or a Tartarus floor
can go wrong for that reason alone.

## Write a new route

1. Copy a route that starts near your scene and end it with `exit 0`.
2. Run with `P4PC_INPUT_STATE_LOG=1`. The log then has a line each time the state changes. `=2` adds the tasks, `=3` the enemies.
3. Set `P4PC_SCENE_LOG=1` to list the hit boxes and persons of each scene, and `P4PC_TTY_FLIP=1` to put the flip on the game's own lines.
4. Wait for a state, not for a time. Shops and the Velvet Room have no condition of their own: use `tw=`, or `press` and `sleep`.

Common mistakes:

- A direction on the pad depends on the camera. A route that must face a door tries all four, with `else=`.
- The battle wheel remembers its last command. Use `nav` with `wheel=N`. Do not count from Attack.
- Many questions start on No. Wait for `choice_ready`, move the cursor, wait for `choice_cursor=N`, then press Cross.
- `talk` can answer a second question by itself. Use `wait choice_ready stable=3` between two questions.
- A new scene needs a few flips of walking (`hold up 6`) before its hit boxes and persons are known.
- A change to the game's logic can change who wins a fight. Routes keep a weak party alive with `partyhp`.

## The routes

| Files | What they are |
|---|---|
| `scenario-*.route` | The scenes of `tools/p3vita/scenario.sh` |
| `save-*.route` | Play to a save point and save. `tools/p3vita/make-saves.sh` chains them |
| `newgame-*.route` | From a new game to a day in April |
| `operation-*`, `monorail-*`, `june-*`, `story-*` | The full moons and the long parts of the story |
| `encounter.route`, `spells.route`, `party-*.route` | Any fight, any skill, the party's commands. They need the test hooks below |
| `ui-*`, `cfg-*`, `camp-*`, `velvet-*`, `shops-*` | Menus, settings and shops |
| `pictures-*` | Pictures to compare with the original. `pictures-scenes.route` starts four events with the `event` step |
| `sl-*`, `town-*`, `school-*`, `tartarus-*`, `kyoto-*` | Social Links and places |
| `probe-*`, `fps-*` | Looks at one question. Copy from them, but do not rely on them |
| `lib/` | Parts to include |

Useful parts: `lib/load_slot1.route` boots and loads slot 1. `lib/load_slot1_answer.route` does so for The Answer. `lib/boot_newgame.route` starts a new
game. `lib/fight.route` plays a fight with Attack. `lib/bt_policy.route` plays a harder one. `lib/to_evening.route` ends any free day in the lounge.
`lib/choice_to.route N=` moves the cursor of a choice.

The first lines of most routes say which save they need and where they end.

## Test hooks

| Variable | What it does |
|---|---|
| `P4PC_TEST_ENCOUNTER=N` | Each Shadow of a Tartarus or Abyss floor starts encounter N. Needs an input script. `encounter.route` plays it |
| `P4PC_TEST_SKILLS=LIST` | Each action of the hero becomes the next skill of the list, such as `0x2c` or `0-0x1cf`. `p0x05` changes his persona instead and leaves him the turn. Needs an input script. `spells.route` plays it |
| `P4PC_PARTY_CONTROL=1` | Turns on commands for the whole party |
| `P4PC_MC_NO_CARD=1` | Starts without a memory card |
| `P4PC_CAPTURE_FRAMES`, `P4PC_CAPTURE_PNG` | Take screenshots of the named flips |

With `P4PC_TEST_SKILLS` no skill costs, kills or ails, and every other turn ends at once. The log has a line as each skill starts.
The original does the same with `--casts LIST` of `tools/p3vita/pcsx2/play.py`, without ranges. `tools/p3vita/sweep-skills.py` takes pictures of all skills
and personas on both sides, at the same flips from the start of each cast.

The bosses of the main game are in `decomp/include/GameIds/encountIds.h`. These bosses need a save of The Answer:

| Number | Boss | Arena |
|---|---|---|
| 0x1af | Metis | f230_002 |
| 0x1b1, 0x1b2, 0x1b3 | Akihiko and Ken; Junpei and Koromaru; Yukari and Mitsuru | f239_001 |
| 0x1b4 | Erebus | f239_005 |
| 0x1eb, 0x1ee, 0x1f1 | Immortal Gigas; Harem Dancer; Cowardly Maya, Crying Table and Wondrous Magus | f271_001 |
| 0x1ec, 0x1f0 | Brilliant Cyclops; Primitive Idol, Wrathful Book and Shouting Tiara | f272_001 |
| 0x1ed, 0x1f3, 0x1f6 | Death Castle; Spastic Turret; Kaiden, Tenjin and Onnen Musha | f273_001 |
| 0x1ef, 0x1f4 | Brave Wheel, Judgement Sword and Ice Raven; Conceited Maya | f274_001 |
| 0x1f2, 0x1f5 | Neo Minotaur; Rebellious Cyclops | f275_001 |

## Scenes in one command

`tools/p3vita/scenario.sh` loads a save, runs to one scene, measures it and prints a short summary. It needs `P3VITA_ISO` and the saves, which
`tools/p3vita/make-saves.sh` makes by playing the game from the start. The saves are game data: never commit them.

```sh
tools/p3vita/scenario.sh --list
tools/p3vita/scenario.sh dorm            # the Linux build
tools/p3vita/scenario.sh dorm --vita     # the VPK in Vita3K
tools/p3vita/scenario.sh dorm --record   # keep this run's screenshots as the reference
```

- A run passes when the route reaches `measure` and `exit 0`, no function without a body was called (`TRAP` in the log), and the game ended cleanly.
- The measured part runs without a frame limit, so its times are CPU costs. `P4PC_MEASURE_PACED=1` runs it at 30 Hz.
- `make-saves.sh` does not make `entrance-1-31` and the saves named `gf-*`. Bring your own save of that date.
- `P3VITA_LINUX_BUILD` and `P3VITA_VITA_BUILD` name the build folders. The head of the script lists the other variables.

`tools/p3vita/run-vita-hw.sh OUT ROUTE [LINE...]` runs a route on a real Vita. Its head says what it needs.

## The whole story in one command

`tools/p3vita/playthrough.py` plays from New Game to the ending on one continuing save, chapter by chapter, and stops at the first trap, crash, hang or
broken story step. The same command goes on from the last good save. Its head lists what it writes and what stops it.

```sh
tools/p3vita/playthrough.py --list
tools/p3vita/playthrough.py --game ~/.cache/p3vita/build-linux/p3pc --out /path/to/run    # a .vpk plays in Vita3K
tools/p3vita/playthrough.py --story answer --game ~/.cache/p3vita/build-linux/p3pc --out /path/to/answer
```

`--story answer` plays The Answer in the same way, and `--story newgameplus --save CARD` plays the Journey again from its clear save: the last folder in
`saves/` of a finished Journey. Give each playthrough an `--out` of its own.

`tools/p3vita/calendar-list.py` lists what the story forces on each day, and the chapter that plays it. The list is game data: never commit it.
With `P4PC_TURBO=2` a `shot` is black before the `measure` step. Name the flips in `P4PC_CAPTURE_FRAMES` instead: the game then draws the 30 flips before each.

## Diagnostics on the Vita

Put lines in `ux0:data/Orpheus/Persona3FES/env.txt`. Players never have this file. `P3VITA_DIAG=` takes a list with commas:

| Name | What it writes |
|---|---|
| `heartbeat` | `heartbeat.log`, one line a second, kept after a crash: phase, free memory, battery, CPU time of each thread |
| `memory` | The highest use of each memory pool |
| `powertick` | Nothing. It keeps the console awake |
| `tty` | The game's own debug lines |
| `gpu` | Times of the GPU and the render thread, one line each 150 frames |
| `gpuslow` | The same, and a line for each frame that takes the GPU 33.3 ms or more |
| `waits` | For each late frame, what the game thread waited for |
| `pmu` | CPU counters: cycles, instructions, cache misses. Needs `P4PC_DIAG=1` and the plugin `p3pmu.skprx` of the VPK under `*KERNEL` in the taiHEN config |

The same file takes these lines:

- `P3VITA_CLOCKS=arm,bus,gpu,xbar` sets clocks in MHz. 0 leaves one as it is. Use it to measure, never to pass a test.
- `P3VITA_GAME_CORE=0` and `P3VITA_AUDIO_CORE=0` tie a thread to a core.
- `P3VITA_PACE=0` shows each frame as soon as it is ready.

Diagnostics cost time. Judge the frame rate in a run without them.
