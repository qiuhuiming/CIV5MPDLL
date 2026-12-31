-- With a database made with --sql labor_power_terrain.sql: --spec germany.json --steps 1 --check labor_power_terrain.lua
-- What laborers build on tiles without a resource is in LaborPower_TerrainBuilds.
Game.SetOption("GAMEOPTION_SP_CITY_CREWS", true)
local G, LAND, HILLS = GameInfoTypes, PlotTypes.PLOT_LAND, PlotTypes.PLOT_HILLS
local function test(player, who, cases)
	local city, tile = player:GetCapitalCity()
	for _, tech in ipairs({ "TECH_AGRICULTURE", "TECH_MINING", "TECH_BRONZE_WORKING", "TECH_MASONRY" }) do
		Teams[player:GetTeam()]:SetHasTech(G[tech], true)
	end
	for i = 1, city:GetNumCityPlots() - 1 do
		local plot = city:GetCityIndexPlot(i)
		if plot and plot:GetOwner() == player:GetID() and not plot:IsCity() and not plot:IsWater() then tile = plot end
	end
	tile:SetResourceType(-1)
	tile:SetImprovementType(-1)
	tile:SetRouteType(-1)
	for _, case in ipairs(cases) do
		local ground, terrain, feature, build = unpack(case)
		tile:SetFeatureType(-1)
		tile:SetPlotType(ground, ground == PlotTypes.PLOT_OCEAN, ground == PlotTypes.PLOT_OCEAN)
		tile:SetTerrainType(G[terrain], false, false)
		tile:SetFeatureType(feature and G[feature] or -1)
		local got, want = player:GetLaborPowerTile(tile:GetX(), tile:GetY()).Wanted, build and G[build] or -1
		assert(got == want, ("%s, %s, %s, plot type %d: %d, expected %d"):format(who, terrain, tostring(feature), ground, got, want))
	end
	print("CHECK " .. who .. " passed: " .. #cases)
end

local minor
for i = GameDefines.MAX_MAJOR_CIVS, GameDefines.MAX_CIV_PLAYERS - 1 do
	if not minor and Players[i]:IsAlive() and Players[i]:GetCapitalCity() then minor = Players[i] end
end
test(Players[1], "computer", {
	{ LAND, "TERRAIN_GRASS", nil, "BUILD_FARM" },
	{ HILLS, "TERRAIN_GRASS", nil, "BUILD_MINE" },
	{ LAND, "TERRAIN_DESERT", nil, "BUILD_TEST_TENTS" },
	{ HILLS, "TERRAIN_DESERT", nil, "BUILD_TEST_TENTS" },
	{ LAND, "TERRAIN_GRASS", "FEATURE_MARSH", "BUILD_TEST_REEDS" },
	{ LAND, "TERRAIN_GRASS", "FEATURE_FOREST", nil },
	{ HILLS, "TERRAIN_GRASS", "FEATURE_FOREST", nil },
	{ LAND, "TERRAIN_GRASS", "FEATURE_JUNGLE", nil },
	{ PlotTypes.PLOT_OCEAN, "TERRAIN_COAST", nil, "BUILD_TEST_BUOY" },
})
test(minor, "city-state", {
	{ LAND, "TERRAIN_GRASS", nil, "BUILD_FARM" },
	{ LAND, "TERRAIN_GRASS", "FEATURE_JUNGLE", "BUILD_FARM" },
	{ LAND, "TERRAIN_GRASS", "FEATURE_FOREST", nil },
})
-- a unique improvement goes first, but it does not clear a feature that has a row
test(Players[0], "Germany", {
	{ LAND, "TERRAIN_GRASS", nil, "BUILD_TEST_GARDEN" },
	{ LAND, "TERRAIN_GRASS", "FEATURE_FOREST", nil },
	{ LAND, "TERRAIN_GRASS", "FEATURE_JUNGLE", nil },
	{ LAND, "TERRAIN_DESERT", nil, "BUILD_TEST_TENTS" },
})
