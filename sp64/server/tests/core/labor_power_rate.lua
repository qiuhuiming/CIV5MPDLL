-- With the plain database: --spec germany.json --steps 1 --setup labor_power_rate.lua
-- LABOR_POWER_WORK_RATE_PERCENT is 100 as long as no mod changes it: a laborer works as fast as a worker.
Game.SetOption("GAMEOPTION_SP_CITY_CREWS", true)
local G, player = GameInfoTypes, Players[0]
for i = 0, Map.GetNumPlots() - 1 do
	local plot = Map.GetPlotByIndex(i)
	if not player:GetCapitalCity() and player:CanFound(plot:GetX(), plot:GetY()) then
		player:Found(plot:GetX(), plot:GetY(), -1)
	end
end
local city = player:GetCapitalCity()
local tile = city:GetCityIndexPlot(1)
tile:SetPlotType(PlotTypes.PLOT_LAND, false, false)
tile:SetTerrainType(G.TERRAIN_GRASS, false, false)
tile:SetFeatureType(-1)
tile:SetResourceType(-1)
assert(player:IsHuman(), "the computer has a bonus of its own")
local rate
for _, entry in ipairs(player:GetLaborPowerTile(tile:GetX(), tile:GetY()).Builds) do
	if entry.Build == G.BUILD_FARM then rate = entry.Rate end
end
assert(rate == GameInfo.Units[player:GetLaborPowerUnit()].WorkRate, "rate " .. tostring(rate))
print("CHECK rate passed: " .. rate)
