-- luausec: table.move / table.unpack charge the requested range (a huge range used to be charged one unit).
--! call M
--! call U
function M() local a = {} table.move(a, 1, 2147483646, 2) return 1 end
function U() return select("#", table.unpack({}, 1, 1000000)) end
