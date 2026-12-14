--!strict
-- tests/agi.luau: runs with `orpheus-mods test` (the test runner: lane D3, order 3). Until then `check` notes it and does not run it.
-- The harness plays the route twice from the same fixture, seed and input: once with this mod (the run) and once without it (the
-- control), like modproof's `vs_control: changed`. A test compares the two; it never asks "damage > 0".
Test.Route("fixture:tartarus-1f-shadow", function(t)
    -- arm the input before the battle starts; name the actor and the skill by key, never by a translated name
    t:Input({ Actor = "character/protagonist", Skill = "key:skill/agi", Target = 1 })
    -- the witness is the game's own counted damage record of that action (not the Battle.Hit event, which arrives with lane F6)
    local run, control = t:Witness("damage.hp", { Actor = "character/protagonist", Skill = "skill/agi" })
    t:Expect(run.Count == 1 and control.Count == 1, "exactly one controlled Agi hit in each run")
    t:Expect(run.Value > control.Value, "Agi hits harder than in the control")
    -- neighbours unchanged: a skill this mod does not touch deals the same damage as in the control
    t:ExpectUnchanged("damage.hp", { Skill = "skill/bufu" })
end)
