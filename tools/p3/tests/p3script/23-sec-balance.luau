-- luausec: %b scans to the end of the text at every start position; the scanned length is work.
--! limits 1000000 1000000 20000 5000 268435456
--! call F
S = string.rep("(", 70000)
function F() return string.find(S, "%b()") end
