"""What this Orpheus offers: the capability catalogue (config/modapi/capabilities.tsv, the ONE catalogue the game's mc_check reads) and
the planned API members of DESIGN-v2 §3 with the order and lane that will make each available. A member is available only when its
catalogue row lists the target and the profile; everything else is refused by name with the lane that adds it."""
import re

import datafiles

TARGETS = ("lx", "l64", "w32", "w64", "android")
PROFILES = ("player", "dev", "proof", "stub")


class Catalogue:
    def __init__(self, data=None):
        data = data if data is not None else datafiles.read("capabilities.tsv")
        self.rows = {}
        for line in data.decode("utf-8").split("\n"):
            if not line or line.startswith("#") or line.startswith("member\t"):
                continue
            t = line.split("\t")
            if len(t) < 8:
                continue
            self.rows[t[0]] = {"member": t[0], "kind": t[1], "tier": t[2], "rev": t[3], "targets": t[4], "profiles": t[5], "owner": t[6],
                               "note": t[7]}

    def available(self, member, target, profile):
        r = self.rows.get(member)
        if r is None:
            return False

        def has(lst, x):
            return lst == "*" or (lst != "-" and x in lst.split(","))
        return has(r["targets"], target) and has(r["profiles"], profile)

    def lane(self, member):
        r = self.rows.get(member)
        if r is None:
            return None
        m = re.search(r"\blane ([A-Z][0-9A-Za-z]*)", r["note"])
        if m:
            return "lane " + m.group(1)
        return "lane " + r["owner"].upper()


# Script-facing members (DESIGN-v2 §3.3-3.8): root.member -> (capability key or None, when it arrives). The catalogue row wins when it
# exists; this table only says who adds a member the catalogue does not list yet.
PLANNED = {
    "Game.Scenario": "order 3, lane B2b", "Game.Mode": "order 3, lane B2b", "Game.ModeChanged": "order 3, lane B2b",
    "Game.Difficulty": "order 3, lane B2b", "Game.Frame": "order 3, lane B2b", "Game.Cycle": "order 3",
    "Game.NewGame": "order 2-3, lane X22", "Game.Loaded": "order 2-3, lane X22", "Game.ReturnedToTitle": "order 2-3, lane X22",
    "Mod.Id": "order 3, lane X24", "Mod.Version": "order 3, lane X24", "Mod.Settings": "order 3, lane X24", "Mod.SettingChanged": "order 3, lane X24",
    "Mod.Saved": "order 2-3, lane C1b", "Mod.Memory": "order 3", "Mod.Profile": "lane C1b+ (Climb R1d)", "Mod.Data": "lanes A2 + D1 (own tables)",
    "Mod.Has": "order 3 (needs the script host, lane B1)", "Mod.Publish": "order 5", "Mod.Shared": "order 5",
    "Random.Roll": "order 3, lane B1", "Random.Chance": "order 3, lane B1", "Random.Pick": "order 3, lane B1", "Random.Shuffle": "order 3, lane B1",
    "Random.Stream": "order 3, lane B1",
    "Data.SortedPairs": "order 3, lane B1", "Data.Skills": "order 3, lane B1 (script reads; data/*.toml patches are checked now)",
    "Player.Name": "order 3", "Player.Level": "order 3", "Player.Money": "order 3", "Player.AddMoney": "order 4 (field writers)",
    "Player.SpendMoney": "order 4 (field writers)", "Player.GivePersona": "lane X19 (Climb R2c)",
    "Party.Members": "order 3", "Party.Changed": "order 3", "Member.Heal": "order 4 (field writers)",
    "Inventory.Count": "order 3", "Inventory.Give": "order 4 (field writers)", "Inventory.Take": "order 4 (field writers)",
    "Inventory.Changed": "order 3",
    "Calendar.Date": "order 3 (calendar sites)", "Calendar.TimeOfDay": "order 3 (calendar sites)", "Calendar.IsDarkHour": "order 3 (calendar sites)",
    "Calendar.MoonPhase": "order 3 (calendar sites)", "Calendar.DaysToFullMoon": "order 3 (calendar sites)",
    "Calendar.IsSchoolDay": "order 3 (calendar sites)", "Calendar.DayStarted": "order 3 (calendar sites)",
    "Calendar.TimeChanged": "order 3 (calendar sites)", "Calendar.DarkHourStarted": "order 3 (calendar sites)",
    "Field.Map": "order 3", "Field.IsSafe": "order 3", "Field.Entered": "order 3", "Field.Left": "order 3", "Field.Talk": "order 5, lane F4",
    "Field.Destinations": "order 5, lane F2", "Field.Travel": "order 5, lane F2",
    "Tartarus.Floor": "order 3", "Tartarus.Block": "order 3", "Tartarus.HighestFloor": "order 3", "Tartarus.FloorEntered": "order 3",
    "Tartarus.FloorEffect": "order 3", "Tartarus.FloorEffectRule": "order 5 (orpheus.run)", "Tartarus.GoToFloor": "order 5 (orpheus.run)",
    "Battle.IsActive": "order 3, lane B2b", "Battle.Units": "order 3, lane B2b", "Battle.Party": "order 3, lane B2b",
    "Battle.Enemies": "order 3, lane B2b", "Battle.Turn": "order 3, lane B2b", "Battle.Started": "order 3, lane B2b",
    "Battle.Ended": "order 3, lane B2b", "Battle.TurnStarted": "order 3", "Battle.ActionStarted": "order 3", "Battle.ActionFinished": "order 3",
    "Battle.Hit": "order 5, lane F6", "Battle.UnitDefeated": "order 5, lane F6", "Battle.OneMore": "order 5, lane F6",
    "Battle.AllOutAttack": "order 5, lane F6", "Battle.AilmentApplied": "order 5, lane F6",
    "Battle.DamageRule": "order 4 (the X03 decision)", "Battle.CostRule": "order 5, lane F6", "Battle.AilmentRule": "order 5, lane F6",
    "Battle.RewardRule": "order 4, lane X16", "Battle.SpawnRule": "order 5, lane F6", "Battle.EnemyTurnRule": "order 5, lane F5",
    "Battle.CommandRule": "order 5, lane F11", "Battle.ControlRule": "order 5, lane F11", "Battle.Say": "order 5, lane F6",
    "UI.Notify": "order 3, lane X23", "UI.Hud": "order 3, lane X23", "UI.Annotate": "order 5, lane F9", "UI.Menu": "order 5, lane F1",
    "Audio.PlayMusic": "order 5, lane F10", "Audio.PlaySound": "order 5, lane F10", "Audio.StopMusic": "order 5, lane F10",
    "Audio.MusicRule": "order 5, lane F10", "Navigator.Say": "order 5, lane F1", "Scene.Run": "order 5, lane F4",
    "Shop.Opened": "order 5, lane F7", "Shop.Bought": "order 5, lane F7", "Shop.PriceRule": "order 5, lane F7", "Shop.Open": "order 5, lane F7",
    "Fusion.Opened": "order 5, lane F3", "Fusion.Fused": "order 5, lane F3", "Fusion.InheritRule": "order 5, lane F3",
    "SocialLinks.RankUp": "order 5, lane F4", "Input.Bind": "order 5, lane F1",
    "Run.Begin": "order 5 (orpheus.run)", "Run.Started": "order 5 (orpheus.run)", "Run.End": "order 5 (orpheus.run)",
    "Run.Checkpoint": "order 5 (orpheus.run)", "Run.Ending": "order 5 (orpheus.run)", "Run.Seed": "order 5 (orpheus.run)",
    "Test.Route": "order 3, lane D3 (the test runner)",
}
# catalogue keys of the members that already have a (still unavailable) catalogue row
CAP_KEY = {"Battle.DamageRule": "battle.damage_rule", "Battle.RewardRule": "battle.reward_rule", "Battle.Started": "battle.started",
           "Mod.Saved": "mod.saved", "Inventory.Give": "inventory.give", "UI.Notify": "ui.notify"}
ROOTS = sorted(set(k.split(".")[0] for k in PLANNED) | {"Member"})


def member_status(name, cat, target, profile):
    """(available, why) for a script-facing member Root.Member"""
    key = CAP_KEY.get(name)
    if key and cat.available(key, target, profile):
        return True, ""
    if name in PLANNED:
        return False, "It arrives with %s." % PLANNED[name]
    return None, ""
