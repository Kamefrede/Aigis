--!optimize 2
-- luausec: a script's --!optimize / --!native can't change the host's compile options (O2 inlines and folds builtins
-- with the C library): the steps below are the O1 count.
--! call F
local function add(a, b) return a + b end
function F() local s = 0 for i = 1, 100 do s = add(s, math.floor(i / 2)) end return s end
