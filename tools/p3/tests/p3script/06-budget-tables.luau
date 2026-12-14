--! limits 100000 100000 10000000 20000 33554432
--! call Grow
-- Growing a table: every slot the table allocates is work.
function Grow()
	local t = {}
	for i = 1, 1000000 do
		t[i] = i
	end
	return #t
end
