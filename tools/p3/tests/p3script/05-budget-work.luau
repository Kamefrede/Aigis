--! limits 100000 100000 100000 2000 33554432
--! call Small
--! call Big
-- Too much data in one call: work units (string bytes / 16) are metered inside the VM.
function Small()
	return #string.rep("x", 1000)
end

function Big()
	local s = string.rep("x", 100000)
	return #s
end
