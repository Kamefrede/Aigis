-- luausec: the integer-only profile is a runtime rule: decimals made at run time (text, sqrt, random(), coercion,
-- overflow) stop the script, not only decimal literals at check time.
--! numbers integer
--! call T
function T()
  print(tonumber("1.5"), tonumber("15"))
  print(pcall(function() return "1.5" + 0 end))
  print(pcall(math.sqrt, 2), math.sqrt(16))
  print(pcall(math.random))
  print(pcall(function() local x = 2 for i = 1, 60 do x = x * 2 end return x end))
  print(pcall(function() return 7 // 2, 7 % 3, -(5) end))
  return 1
end
