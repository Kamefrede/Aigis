-- luausec: a module table nested 300 deep is sealed without recursion (it used to abort the process: an unprotected
-- error in the sealing pass); writes into it after load are refused.
--! call Depth
--! call Poke
local t = {}
local c = t
for i = 1, 300 do c.n = {} c = c.n end
Deep = t
function Depth() local n, c = 0, Deep while c.n do n = n + 1 c = c.n end return n end
function Poke() local c = Deep for i = 1, 250 do c = c.n end c.x = 1 return 1 end
