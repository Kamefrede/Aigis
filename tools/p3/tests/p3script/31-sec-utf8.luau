-- luausec: utf8.len/offset/codepoint scan the text; its length is work.
--! limits 1000000 1000000 20000 5000 268435456
--! call F
S = string.rep("a", 1000000)
function F() local n = 0 for i = 1, 4000 do n = utf8.len(S) end return n end
