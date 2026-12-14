-- luausec: table.maxn/find/clear and Data.SortedPairs scan the table's allocated slots; the slots are work.
--! limits 1000000 1000000 20000 5000 268435456
--! call F
T = {}
for i = 1, 60000 do T["k" .. i] = i end
for i = 1, 60000 do T["k" .. i] = nil end
T.only = 1
function F() local n = 0 for i = 1, 1000 do n = n + table.maxn(T) end return n end
