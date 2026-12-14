--! seed 42
--! call Draws
--! stream default
--! stream loot
--! call Draws
--! stream loot
--! rule RuleRandom
-- Random streams v1: keyed by the run seed, the mod id and the stream name; never the game's RNG.
function Draws()
	print(Random.Roll(1, 6), Random.Roll(1, 6), Random.Chance(50), Random.Pick({ "a", "b", "c" }))
	local loot = Random.Stream("loot")
	print(loot:Roll(1, 100), loot.Roll(1, 100), loot:Chance(0), loot:Chance(100))
	print(table.concat(loot:Shuffle({ 1, 2, 3, 4, 5, 6 }), ","))
	print(math.random(10), math.random(5, 7), math.random())
	return Random.Roll(-1000000, 1000000)
end

function RuleRandom()
	return Random.Roll(1, 6)
end
