--! mod moon.tracker "Moon Tracker"
--! call Ok
--! call Boom
--! call Ok
--! safepoint
--! call Ok
-- D5: an error stops the whole mod at the next safe point; the message names the mod, file and line.
function Ok()
	return 1
end

function Boom()
	local t = nil
	return t.x
end
