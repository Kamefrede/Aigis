--! call Convert
-- Text to number without the C library: the same answer everywhere, or nil.
function Convert()
	print(tonumber("1.3"), tonumber("  12  "), tonumber("0x10"), tonumber("1e400"), tonumber("abc"), tonumber("0.12345678901234567"))
	print(tonumber(" -2.5e3 "), tonumber("inf"), tonumber("nan"), tonumber("1e22"), tonumber("1e-22"), pcall(tonumber, "10", 16))
	print("10" + 1, pcall(function()
		return "0.12345678901234567" + 0
	end))
	return 0
end
