--! call Basics
--! gameint Damage 100
--! gameint Damage 87
--! call Sorted
--! call Format
--! call Lists
-- Everyday Luau in the restricted profile: lists, text keys in sorted order, formatting, the game boundary.
local function sum(list)
	local s = 0
	for _, v in ipairs(list) do
		s += v
	end
	return s
end

function Basics()
	print("hello", 1, 2.5, -0, 0 / 0, 1 / 0, -1 / 0, true, nil)
	print(10 // 3, 10 % 3, -10 % 3, 7.5 // 2, 5.5 % 2, -5.5 % -2)
	print(sum({ 1, 2, 3, 4 }), #"text", ("abc"):upper(), string.rep("ab", 3, "-"))
	print(typeof(1), type("x"), select("#", 1, nil, 3), utf8.len("héllo"))
	return sum({ 10, 20, 30 })
end

function Damage(base)
	return base * 1.3
end

function Sorted()
	local m = { banana = 3, apple = 1, Zebra = 9, ["äpfel"] = 4, cherry = 2, [""] = 0 }
	local out = {}
	for k, v in Data.SortedPairs(m) do
		table.insert(out, k .. "=" .. v)
	end
	print(table.concat(out, " "))
	return #out
end

function Format()
	print(string.format("%d|%5d|%-5d|%05d|%x|%X|%s|%s|%c|%%|%3s|", 42, 42, 42, -42, 255, 255, 1.5, true, 65, "ab"))
	print(string.format("%s %s %s %s", 0.1, 1e22, 123456789012345, -0.0))
	return 0
end

function Lists()
	local t = { 5, 3, 9, 1, 7 }
	table.sort(t)
	print(table.concat(t, ","), table.find(t, 9), #t)
	table.sort(t, function(a, b)
		return a > b
	end)
	print(table.concat(t, ","), table.unpack(t, 2, 3))
	local words = string.split("a,b,,c", ",")
	print(#words, words[3] == "", string.find("hello world", "o w"), string.match("key=val", "(%w+)=(%w+)"))
	print(string.gsub("aaa", "a", "b"), bit32.band(0xFF0, 0x0FF), bit32.lshift(1, 4))
	return #t
end
