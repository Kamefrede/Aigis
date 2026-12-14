--! call Read
--! call Write
-- Module tables are frozen when the script finishes loading.
local config = { level = 1, list = { 1, 2 } }

function Read()
	return config.level + #config.list
end

function Write()
	config.list[3] = 3
	return #config.list
end
