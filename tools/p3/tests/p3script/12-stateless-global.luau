--! call SetGlobal
-- Globals can't change after load.
Level = 1

function SetGlobal()
	Level = 2
	return Level
end
