--! limits 100000 100000 100000000 50000 33554432
--! call Slow
-- A backtracking pattern: every matcher step is work, so it stops instead of hanging.
function Slow()
	local s = string.rep("a", 3000)
	return string.find(s, ".-.-.-b") or 0
end
