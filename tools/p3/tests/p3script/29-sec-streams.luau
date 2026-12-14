-- luausec: a mod has at most 64 random streams (their counters are host state that outlives calls).
--! call F
function F() for i = 1, 100 do Random.Stream("s" .. i) end return 1 end
