--! gameint Boost 100
--! gameint Boost 115
--! gameint Boost 87
--! gameint Tenth 3
--! gameint Half 5
--! gameint Half -5
--! call Sums
-- Kid-friendly decimals (owner decision N1): x * 1.15 is fine; the game sees one rounding (nearest, ties away from zero).
function Boost(dmg)
	return dmg * 1.15
end

function Tenth(n)
	local s = 0
	for _ = 1, n do
		s += 0.1
	end
	return s * 10
end

function Half(n)
	return n / 2
end

function Sums()
	print(0.1 + 0.2, 0.1 + 0.2 == 0.3, 1.3 * 3, 100 * 1.1, 2.675 * 100, 1 / 3)
	print(math.round(2.5), math.round(-2.5), math.round(0.5 - 0.5 / 9007199254740992), math.floor(-0.5), math.ceil(-0.5))
	print(math.sqrt(2), math.sqrt(-1), math.abs(-3), math.min(3, 1, 2), math.max(3, 1, 2), math.clamp(15, 0, 10), math.sign(-2))
	print(Scale(100, 13, 10), Percent(250, 150), Scale(-7, 1, 2), Scale(9007199254740991, 9007199254740991, 9007199254740991))
	print(math.huge, -math.huge, math.pi)
	for x = 0, 1, 0.25 do
		print("step", x)
	end
	return 0
end
