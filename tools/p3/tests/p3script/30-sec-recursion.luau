-- luausec: the VM stack is charged as work (1 unit per slot, 4 per call frame) and never shrinks, so deep recursion
-- stops at the same point on every target; pcall can't catch the stop (it used to be a catchable "not enough memory"
-- that depended on the build's pointer size).
--! call F
--! call F
local function r(n) return r(n + 1) + 1 end
function F() local ok = pcall(r, 1) return ok and 1 or 2 end
