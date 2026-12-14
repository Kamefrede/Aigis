-- luausec: a plain find is O(text x pattern); every candidate compare is work, so it stops instead of stalling.
--! limits 1000000 1000000 20000 5000 268435456
--! call F
S = string.rep("a", 75000)
P = string.rep("a", 37000) .. "b"
function F() return string.find(S, P, 1, true) end
