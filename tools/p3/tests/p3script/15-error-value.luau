--! call Raise
-- An error that isn't text still gets a plain message with the line.
function Raise()
	error({ code = 1 })
end
