--!strict
-- A full-moon countdown in the corner. Redrawn when the day changes and after a load; never every frame.
UI.Hud:Tracker("moon", {
    label = "Full moon",
    corner = "TopRight",
    on = { Calendar.DayStarted, Game.Loaded },   -- signal objects, not strings
    value = function(): string
        local days = Calendar.DaysToFullMoon
        if days == 0 then return "TONIGHT" end
        return days .. " day" .. (if days == 1 then "" else "s")
    end,
})
