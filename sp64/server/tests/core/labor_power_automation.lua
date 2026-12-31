-- With any database: --spec germany.json --steps 1 --setup labor_power_automation.lua --check labor_power_automation.lua
-- The DLL passes the order of a human on to the scripts and asks for no technology. The script of the mod decides who may use it.
Game.SetOption("GAMEOPTION_SP_CITY_CREWS", true)
local player, heard = Players[0], {}
GameEvents.LaborPowerAutomation.Add(function(id) heard[#heard + 1] = id end)
player:LaborPowerAutomation()
local want = player:IsHuman() and 1 or 0		-- before the turn the slot is a human, after it the computer has the slot
assert(#heard == want and (want == 0 or heard[1] == 0), "human " .. tostring(player:IsHuman()) .. ": heard " .. #heard .. " times")
Game.SetOption("GAMEOPTION_SP_CITY_CREWS", false)
player:LaborPowerAutomation()
assert(#heard == want, "heard without Labor Power")
Game.SetOption("GAMEOPTION_SP_CITY_CREWS", true)
print("CHECK automation passed, human " .. tostring(player:IsHuman()))
