--! call Fine
--! call Count
-- After load the script is sealed: a function can't keep state in a captured variable between calls.
local count = 0
count += 1 -- fine while loading

function Fine()
	local n = 0
	local function inc()
		n += 1 -- a local of the running call: fine
	end
	inc()
	inc()
	local t = { 3, 1, 2 }
	local compares = 0
	table.sort(t, function(a, b)
		compares += 1
		return a < b
	end)
	return n * 100 + count
end

function Count()
	count += 1
	return count
end
