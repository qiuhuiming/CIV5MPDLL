-- With a database made with --sql labor_power_puppets.sql: --spec germany.json --steps 1 --check labor_power_puppets.lua
-- In a puppet nobody trains Labor Power. It is bought there wherever the player can buy units in puppets.
Game.SetOption("GAMEOPTION_SP_CITY_CREWS", true)
local player = Players[0]
local city = assert(player:GetCapitalCity(), "no capital")
city:SetPuppet(true)
local function closed()
	local training = player:GetLaborPowerTraining(city:GetID())
	return training.Why == "TXT_KEY_LABOR_POWER_WHY_PUPPET", training.GoldWhy == "TXT_KEY_LABOR_POWER_WHY_PUPPET"
end
for count = 0, 1 do
	city:SetNumRealBuilding(GameInfoTypes.BUILDING_MONUMENT, count)
	local training, buying = closed()
	assert(training, "trained in a puppet")
	assert(buying == (count == 0), "bought in a puppet with " .. count .. " such buildings: " .. tostring(not buying))
end
print("CHECK puppets passed")
