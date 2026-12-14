--! call Probe
-- Nothing reveals an address, the heap or the garbage collector; removed library members are absent at run time too.
function Probe()
	print(pcall(tostring, {}))
	print(pcall(tostring, function() end))
	print(pcall(setmetatable, {}, { __mode = "k" }))
	print(pcall(setmetatable, {}, { __iter = function() end }))
	local obj = setmetatable({}, { __index = { a = 1 }, __tostring = function()
		return "obj"
	end })
	print(obj.a, tostring(obj), pcall(function()
		getmetatable(obj).__mode = "k"
	end))
	print(pcall(string.format, "%f", 1.5))
	print(pcall(string.format, "%d", 1.5))
	local ok, e = pcall(function()
		error({})
	end)
	print(ok, type(e))
	print(pcall(function()
		local t = {}
		t[0 / 0] = 1
	end))
	print(string[("pa") .. "ck"], math[("s") .. "in"], table[("fore") .. "ach"], string[("for") .. "mat"] ~= nil)
	print(pcall(Data.SortedPairs, { 1, 2 }))
	return 0
end
