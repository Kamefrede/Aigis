-- luausec: the stop text keeps at most 300 bytes of the script's own error text.
--! limits 1000000 1000000 20000 50000 268435456
--! call F
S = string.rep("x", 200000)
function F() error(S) end
