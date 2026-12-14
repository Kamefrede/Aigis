-- luausec: print is work by its text, and one host line is at most 1000 bytes.
--! limits 1000000 1000000 20000 5000 268435456
--! call F
S = string.rep("x", 20000)
function F() for i = 1, 3 do print(i, S) end return 1 end
