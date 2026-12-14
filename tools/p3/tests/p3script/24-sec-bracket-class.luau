-- luausec: a [set] is scanned once per character tested; its length is work.
--! limits 1000000 1000000 20000 5000 268435456
--! call F
S = string.rep("b", 70000)
P = "[" .. string.rep("a", 4000) .. "]"
function F() return string.find(S, P) end
