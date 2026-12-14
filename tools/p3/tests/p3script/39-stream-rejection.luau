-- luaurev §4: a forced-rejection stream vector. Stream v1 words of seed 1 / demo.mod / default: 7cdc74bd f64b3d67
-- 8f0b0dcd 01af917f (counters 0-3). Roll(1, 1) takes word 0; Roll(0, 2147483648) (span 2^31 + 1, so every word >= span
-- is rejected) skips words 1 and 2 and accepts 01af917f = 28283263; the counter is then 4.
--! mod demo.mod Demo
--! seed 1
--! call F
--! stream default
function F() Random.Roll(1, 1) return Random.Roll(0, 2147483648) end
