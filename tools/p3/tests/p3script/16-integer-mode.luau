--! numbers integer
--! call F 10
-- The integer-only fallback profile (if N1's decimal proof ever fails): decimals and '/' are refused with the Scale rewrite.
function F(x)
	return x * 1.3 + 7 / 2
end
