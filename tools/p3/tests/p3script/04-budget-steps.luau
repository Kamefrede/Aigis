--! limits 100000 100000 5000 5000 33554432
--! mod spin.mod "Spinner"
--! call Short
--! call Spin
--! call Short
--! safepoint
--! call Short
-- A runaway loop: stopped by the step budget inside the interpreter; pcall can't swallow the stop (sticky).
function Short()
	local s = 0
	for i = 1, 100 do
		s += i
	end
	return s
end

function Spin()
	local ok = pcall(function()
		while true do
		end
	end)
	print("after pcall", ok) -- never printed
	return 1
end
