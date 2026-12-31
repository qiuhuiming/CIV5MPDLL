-- With a database made with --sql labor_power_builds.sql: --spec germany.json --steps 1 --setup labor_power_builds.lua --check labor_power_builds.lua
-- Repair, clearing fallout and unique improvements that create a resource are known by their data, not by their names.
Game.SetOption("GAMEOPTION_SP_CITY_CREWS", true)
local G, player = GameInfoTypes, Players[0]
for i = 0, Map.GetNumPlots() - 1 do
	local plot = Map.GetPlotByIndex(i)
	if not player:GetCapitalCity() and player:CanFound(plot:GetX(), plot:GetY()) then
		player:Found(plot:GetX(), plot:GetY(), -1)
	end
end
local city, tile = player:GetCapitalCity()
for i = 1, city:GetNumCityPlots() - 1 do
	local plot = city:GetCityIndexPlot(i)
	if plot and plot:GetOwner() == 0 and not plot:IsCity() and not plot:IsWater() then tile = plot end
end
tile:SetPlotType(PlotTypes.PLOT_LAND, false, false)
tile:SetTerrainType(G.TERRAIN_GRASS, false, false)

local function check(what, feature, improvement, route, build, never)
	tile:SetResourceType(-1)
	tile:SetFeatureType(feature)
	tile:SetImprovementType(improvement)
	tile:SetRouteType(route)
	if improvement ~= -1 then tile:SetImprovementPillaged(true) end
	if route ~= -1 then tile:SetRoutePillaged(true) end
	local got = player:GetLaborPowerTile(tile:GetX(), tile:GetY()).Wanted
	assert((got == build) == not never, what .. ": " .. got .. (never and "" or ", expected " .. build))
end
check("fallout", GameDefines.NUKE_FEATURE, -1, -1, G.BUILD_TEST_WASH)
check("pillaged farm", -1, G.IMPROVEMENT_FARM, -1, G.BUILD_TEST_MEND)
check("pillaged road", -1, -1, G.ROUTE_ROAD, G.BUILD_TEST_MEND)
-- Before the turn the slot is a human, who has to order it. After it the computer has the slot
check("herd", -1, -1, -1, G.BUILD_TEST_HERD, player:IsHuman())
print("CHECK builds passed, human " .. tostring(player:IsHuman()))
