--! rule Pure 3
--! call Pure 4
--! rule Impure
-- Rules: no random draws (a rule gives the same answer every time it is asked).
function Pure(x)
	return x * 2
end

function Impure()
	return Random.Chance(50) and 1 or 0
end
