-- luausec: text -> number reads at most 128 bytes (string coercion is one instruction; a 1 MB text of spaces used to
-- be scanned at every '+', seconds per call). Longer text isn't a number, the same for tonumber and for arithmetic.
--! limits 1000000 1000000 20000 5000 268435456
--! call T
--! call F
S = string.rep(" ", 1000000) .. "1"
function T() if tonumber(S) == nil and tonumber("   7  ") == 7 then return 1 end return 0 end
function F() local x = 0 for i = 1, 4000 do x = x + S end return x end
