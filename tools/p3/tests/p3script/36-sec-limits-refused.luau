-- luausec: a memory cap below what the work limits can use is refused at load (the cap must be out of reach of every
-- script on every target, or 32- and 64-bit builds could diverge).
--! limits 100000 100000 20000 5000 1000000
--! call F
function F() return 1 end
