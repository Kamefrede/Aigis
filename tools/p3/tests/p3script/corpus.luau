-- The interpreter's half of the N1 corpus (docs/p3/MODAPI-SCRIPT.md "N1"): every number operation of the profile runs
-- through the VM (register and constant forms, fastcall fallbacks, the library) and every result goes to TestHash, a
-- test-only host function hashing the canonical bits (NaN = one value) and the raw bits. Runs as the module body.
local seed = 12345
local function lcg()
	seed = (seed * 48271) % 2147483647 -- exact: the product stays below 2^47
	return seed
end

local function pow2(n)
	local x = 1
	if n >= 0 then
		for _ = 1, n do
			x = x * 2
		end
	else
		for _ = 1, -n do
			x = x * 0.5
		end
	end
	return x
end

local tiny = pow2(-1074)
local minnormal = pow2(-1022)
local maxf = (2 - pow2(-52)) * pow2(1023)
local big = pow2(53)
local specials = {
	0, -0, 1 / 0, -1 / 0, 0 / 0, -(0 / 0), 1, -1, 0.5, -0.5, 1.5, 2.5, -2.5, big, big + 1, big + 2, -big, tiny, -tiny,
	minnormal, minnormal - tiny, maxf, -maxf, 0.1, 0.2, 0.3, 1.3, 1.15, 2.675, 1e22, 1e-22, 123456.789, pow2(52) - 0.5,
	0.5 - pow2(-54), 2147483647, 2147483648, -2147483649, 4294967296,
}
local p10 = { 1, 10, 100, 1000, 10000, 100000, 1000000 }

local function operand()
	local r = lcg()
	local kind = r % 8
	if kind == 0 then
		return specials[(lcg() % #specials) + 1]
	elseif kind == 1 then
		return (lcg() % 2000001 - 1000000) / p10[lcg() % 7 + 1]
	elseif kind == 2 then
		return lcg() * lcg() * (if lcg() % 2 == 0 then 1 else -1)
	elseif kind == 3 then
		return (lcg() % 2000001 - 1000000) + 0.5
	elseif kind == 4 then
		return lcg() / lcg()
	elseif kind == 5 then
		return (lcg() % 4096) * tiny
	elseif kind == 6 then
		return (lcg() % 1000 + 1) * (maxf / 1000) * (if lcg() % 2 == 0 then 1 else -1)
	else
		return lcg() / 1024 - 1048576
	end
end

local N = 20000
for _ = 1, N do
	local a, b = operand(), operand()
	TestHash(a + b, a - b, a * b, a / b, a % b, a // b, -a, a == b, a < b, a <= b, a ~= a)
	TestHash(a * 1.3, a + 0.1, 1.3 * a, 2 - a, 1 / a, a / 0.3, a % 7, a // 0.5, a - 0.25, 0.1 + a)
	TestHash(math.floor(a), math.ceil(a), math.abs(a), math.sqrt(a), math.round(a), math.sign(a), math.min(a, b), math.max(a, b))
	local text = tostring(a)
	TestHash(text, "v" .. a)
	local back = tonumber(text)
	TestHash(back == nil, back or 0, back == a)
	TestHash(bit32.bxor(a, b), bit32.band(a, 0xFFFF), string.sub("abcdefgh", a, b))
	if a == a and math.abs(a) < big and math.floor(a) == a then
		TestHash(string.format("%d|%x|%5d", a, math.abs(a), a))
	end
	local ok, r = pcall(Scale, math.floor(a / 1024), math.floor(b), 7)
	TestHash(ok, r)
	ok = pcall(function()
		local t = {}
		t[a] = 1
		return t[a]
	end)
	TestHash(ok)
	if math.abs(a) < 1000000 then
		local steps = 0
		for x = a, a + 1, 0.125 do
			TestHash(x)
			steps += 1
		end
		TestHash(steps)
	end
	-- the kid case: a stat times a short decimal, then the one rounding into the game (math.round = the boundary rule)
	local stat = lcg() % 100000
	TestHash(stat * 1.3, math.round(stat * 1.15), math.round(stat * 0.8), math.floor(stat * 1.05), stat / 3)
end
