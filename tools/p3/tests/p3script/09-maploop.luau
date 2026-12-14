--! call ListLoop
--! call MapLoop
-- Looping directly over a table: lists (1, 2, 3, ...) only; a map loop stops the script.
function ListLoop()
	local s = 0
	for i, v in { 10, 20, 30 } do
		s += i * v
	end
	return s
end

function MapLoop()
	local s = 0
	for _, v in { a = 1, b = 2 } do
		s += v
	end
	return s
end
