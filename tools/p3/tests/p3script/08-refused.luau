-- The checker refuses everything that isn't deterministic, in plain English, with the line.
local t = {}
for k, v in pairs(t) do
end
local x = os.clock()
local y = math.sin(1)
local z = 2 ^ 3
local s = string.format("%.2f", 1.5)
local c = coroutine.create(function() end)
local g = _G
local w = math.randomseed
local u = undefinedThing
local p = string.pack
local n = next
local q = collectgarbage
