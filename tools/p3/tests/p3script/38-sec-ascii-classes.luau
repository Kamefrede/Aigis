-- luausec: character classes and case are ASCII byte rules (never the host's C locale): bytes 128-255 have no class/case.
--! call F
function F()
  local s = "aZ\233\196 9_"
  print(string.upper(s) == "AZ\233\196 9_", string.lower(s) == "az\233\196 9_")
  print((string.gsub(s, "%a", "A")) == "AA\233\196 9_", (string.gsub(s, "%W", "-")))
  print((string.gsub(s, "[\128-\255]", "?")), select(2, string.gsub(s, "%c", "")), select(2, string.gsub(s, "%p", "")))
  return 1
end
