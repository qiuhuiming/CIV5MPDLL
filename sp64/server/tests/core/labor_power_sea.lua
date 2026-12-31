-- With a database made with --sql labor_power_sea.sql: --spec germany.json --steps 1 --check labor_power_sea.lua
-- Who improves water tiles with Labor Power is in the AT_SEA rows alone.
Game.SetOption("GAMEOPTION_SP_CITY_CREWS", true)
local G = GameInfoTypes
local function fish(player)
	local city = player:GetCapitalCity()
	Teams[player:GetTeam()]:SetHasTech(G.TECH_SAILING, true)
	for i = 1, city:GetNumCityPlots() - 1 do
		local plot = city:GetCityIndexPlot(i)
		if plot and plot:GetOwner() == player:GetID() then
			plot:SetPlotType(PlotTypes.PLOT_OCEAN, true, true)
			plot:SetTerrainType(G.TERRAIN_COAST, true, true)
			plot:SetFeatureType(-1)
			plot:SetImprovementType(-1)
			plot:SetResourceType(G.RESOURCE_FISH, 1)
			return plot
		end
	end
end
local function test(player, plot, may, what)
	local tile, why = player:GetLaborPowerTile(plot:GetX(), plot:GetY()), "not in the menu"
	for _, entry in ipairs(tile.Builds) do
		if entry.Build == G.BUILD_FISHING_BOATS_NO_KILL then why = entry.Why or "" end
	end
	print("CHECK " .. what, tile.Wanted, why)
	assert((tile.Wanted == G.BUILD_FISHING_BOATS_NO_KILL) == may, what .. ": wanted " .. tile.Wanted)
	assert((why == "TXT_KEY_LABOR_POWER_WHY_NO_SEA") == not may, what .. ": " .. why)
end
local with, without = Players[0], Players[1]
local a, b = fish(with), fish(without)
test(with, a, true, "with the trait")
test(without, b, false, "without it")
Teams[without:GetTeam()]:SetHasTech(G.TECH_COMPASS, true)
test(without, b, true, "with the technology")
