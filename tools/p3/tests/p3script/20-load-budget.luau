--! limits 2000 100000 5000 5000 33554432
--! call F
-- The start-up budget is separate from the callback budget.
local s = 0
for i = 1, 100000 do
	s += i
end

function F()
	return s
end
