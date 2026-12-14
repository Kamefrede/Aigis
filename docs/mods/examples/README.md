# Example mods (corrected: owner decision N4)

Three of the fifteen design sketches are in the first public slice, so they were corrected now (DESIGN-v2 §6 and §7.3 N4; the
review's per-example findings, REVIEW §1). The other twelve stay design sketches (`<work>/modapi3/examples/`, unchanged); none of
them is presented as runnable. These three are kept green by the tool's tests (`tools/p3/tests/orpheus_mods/`): `orpheus-mods check`
gives exactly the answer listed below on every pin, so a change in what Orpheus offers shows up as a test diff.

| # | Folder | What it shows | `orpheus-mods check` today (player profile) | Playable when |
|---:|---|---|---|---|
| 01 | [`01-stronger-agi`](01-stronger-agi/) | the two-file mod: one number (`[Agi] Power = 60`) | valid; preview `Skills.Agi.Power 40 -> 60` from your disc; **not playable yet**: `Data.Skills.Power` arrives with lane A3 (exit 3) | order 2 exit (A3 publisher + managed saves) |
| 05 | [`05-skill-names`](05-skill-names/) | skill names only | names validated (18 bytes, plain ASCII); **not playable yet**: `Data.Skills.Name` arrives with lane A4 (exit 3) | order 2 (A4) |
| 06 | [`06-moon-tracker`](06-moon-tracker/) | a full-moon countdown (script) | every member it uses listed with its lane; **not playable yet**: scripts need lanes B1 + B2b, the HUD X23, the calendar sites (exit 3) | order 3 exit |

## What was corrected

**01 Stronger Agi** (REVIEW §1 row 01):
- The README no longer invites the whole signed storage range: it gives the safe range for Agi (a formula skill: 0..32767 by the
  schema's constraint `power.signed`; try 40..200) and says Power is the formula's input, not the damage.
- Before -> after and Undo: `orpheus-mods check --disc` prints `Skills.Agi.Power 40 -> 60` from the player's own disc and how to undo it.
- No `Play.cmd` in the folder (launch scripts are made on the player's machine and never shared; `play` is order 2, D1).
- The test compares a controlled hit against the control run (the harness's `vs_control: changed`), names actor and skill by key,
  arms the input before the battle and uses the game's damage witness, not `Battle.Hit` (lane F6) and not `Damage > 0`.

**05 Skill names** (REVIEW §1 row 05: "make two folders"):
- Split: this folder has the names only. The dialogue line (`msg:` key, lane F9) stays in the design sketch; `check` refuses a
  dialogue key as `TEXT_KEY_UNAVAILABLE`.
- `save = "cosmetic"` removed: nothing is proven cosmetic yet (DESIGN-v2 §2.5: unknown means managed; a failing claim is refused,
  `MOD_SAVE_CLAIM`).
- Byte limit: MSG.TBL #1 names are 19 bytes with the end mark, so at most 18; `check` counts bytes and refuses tags and non-ASCII.
- Renaming does not move keys: `[Agi]` still means `skill/agi` for every other mod (01 and AI keyed by the skill are unaffected).

**06 Moon tracker** (REVIEW §1 row 06: "ship countdown alone"):
- Countdown only: the HP labels (need lane F6 + a public Analyze result) and the choice hints (lane F9) are gone.
- `on = { Calendar.DayStarted, Game.Loaded }` takes signal objects, and the tracker is evaluated again after a load.
- No settings (the Config page is lane X24) and no `save = "cosmetic"`.

## Try them

```
python tools/p3/orpheus_mods check docs/mods/examples/01-stronger-agi --disc "PATH/TO/Persona 3 FES (USA).iso"
python tools/p3/orpheus_mods check docs/mods/examples/05-skill-names
python tools/p3/orpheus_mods check docs/mods/examples/06-moon-tracker
```
