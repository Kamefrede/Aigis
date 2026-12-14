-- luausec: ordering two long texts compares them byte by byte; the common length is work.
--! limits 1000000 1000000 20000 5000 268435456
--! call F
A = string.rep("a", 500000) .. "a"
B = string.rep("a", 500000) .. "b"
function F() local n = 0 for i = 1, 4000 do if A < B then n = n + 1 end end return n end
