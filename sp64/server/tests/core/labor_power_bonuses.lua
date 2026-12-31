-- With a database made with --sql labor_power_bonuses.sql: --spec germany.json --steps 1 --check labor_power_bonuses.lua
-- Labor Power finds the source of a bonus by its name in the tables, whatever the name looks like.
Game.SetOption("GAMEOPTION_SP_CITY_CREWS", true)
local G = GameInfoTypes
local function check(got, want, what)
	assert(got == want, what .. ": " .. tostring(got) .. ", expected " .. tostring(want))
end

local player, other = Players[0], Players[1]
check(GameInfo.Civilizations[player:GetCivilizationType()].Type, "CIVILIZATION_GERMANY", "player 0")
local city, team = player:GetCapitalCity(), Teams[player:GetTeam()]

-- trait: half the price of the other player. A trait does not reach other players
local price, full = player:GetLaborPowerTraining(city:GetID()).Price, other:GetLaborPowerTraining(other:GetCapitalCity():GetID()).Price
check(price, math.floor(full / 2), "price with the trait")

-- policy and building: the cap. Every building counts
check(city:GetLaborPowerCap(), 3, "cap of the size")
player:SetHasPolicy(G["Trade Unions"], true)
check(city:GetLaborPowerCap(), 5, "cap with the policy")
city:SetNumRealBuilding(G.Depot, 1)
check(city:GetLaborPowerCap(), 6, "cap with the building")
check(other:GetCapitalCity():GetLaborPowerCap(), 3, "cap of the other player")
player:SetHasPolicy(G["Trade Unions"], false)
city:SetNumRealBuilding(G.Depot, 0)
check(city:GetLaborPowerCap(), 3, "cap without them")

-- technology: the speed of all builds and of one build
local hill
for i = 1, city:GetNumCityPlots() - 1 do
	local plot = city:GetCityIndexPlot(i)
	if plot and plot:GetOwner() == player:GetID() and not plot:IsWater() and not hill then hill = plot end
end
hill:SetPlotType(PlotTypes.PLOT_HILLS, false, false)
hill:SetTerrainType(G.TERRAIN_GRASS, false, false)
hill:SetFeatureType(-1)
hill:SetImprovementType(-1)
hill:SetRouteType(-1)
hill:SetResourceType(G.RESOURCE_IRON, 2)
for _, tech in ipairs({ "TECH_MINING", "TECH_BRONZE_WORKING", "TECH_IRON_WORKING", "TECH_CONSTRUCTION", "TECH_AGRICULTURE", "TECH_THE_WHEEL" }) do
	if G[tech] then team:SetHasTech(G[tech], true) end
end
local function rates()
	local r = {}
	for _, entry in ipairs(player:GetLaborPowerTile(hill:GetX(), hill:GetY()).Builds) do r[entry.Build] = entry.Rate end
	return r[G.BUILD_MINE], r[G.BUILD_ROAD]
end
local mine, road = rates()
assert(mine > 0 and road > 0, "no rates")
team:SetHasTech(G.Bulldozers, true)
local mine2, road2 = rates()
print("CHECK rates", mine, mine2, road, road2, "prices", price, full)
assert(math.abs(mine2 - 4 * mine) <= 4, "mine with the technology: " .. mine2 .. ", expected " .. 4 * mine)
assert(math.abs(road2 - 2 * road) <= 2, "road with the technology: " .. road2 .. ", expected " .. 2 * road)
print("CHECK bonuses passed")
