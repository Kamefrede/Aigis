-- luausec: hexadecimal and binary literals are exact whole numbers up to 2^53 (0xFFFFFFFFFFFFFFFF used to round to 2^64).
--! call F
function F() return 0xFFFFFFFFFFFFFFFF end
