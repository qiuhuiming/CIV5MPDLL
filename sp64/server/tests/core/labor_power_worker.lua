-- With a database made with --sql labor_power_worker.sql: --spec germany.json --steps 1 --check labor_power_worker.lua
-- Labor Power does what the worker unit of the civilization can do, not what the default unit of the class can do.
Game.SetOption("GAMEOPTION_SP_CITY_CREWS", true)
local G = GameInfoTypes
local function check(got, want, what)
	assert(got == want, what .. ": " .. tostring(got) .. ", expected " .. tostring(want))
end

local function test(player, unit, ranch, path)
	local name, team = GameInfo.Units[unit].Type .. " ", Teams[player:GetTeam()]
	for _, tech in ipairs({ "TECH_ANIMAL_HUSBANDRY", "TECH_THE_WHEEL", "TECH_MASONRY" }) do team:SetHasTech(G[tech], true) end
	check(player:GetLaborPowerUnit(), unit, name .. "in the production list")
	local city = player:GetCapitalCity()
	city:ChangeLaborPower(5)
	local plots = {}
	for i = 1, city:GetNumCityPlots() - 1 do
		local plot = city:GetCityIndexPlot(i)
		if plot and plot:GetOwner() == player:GetID() and not plot:IsCity() and not plot:IsWater() and #plots < 2 then
			plot:SetPlotType(PlotTypes.PLOT_LAND, false, false)
			plot:SetTerrainType(G.TERRAIN_GRASS, false, false)
			plot:SetFeatureType(-1)
			plot:SetImprovementType(-1)
			plot:SetRouteType(-1)
			plot:SetResourceType(-1)
			plots[#plots + 1] = plot
		end
	end
	check(#plots, 2, name .. "tiles")

	local cows, road = plots[1], plots[2]
	cows:SetResourceType(G.RESOURCE_COW, 1)
	local tile = player:GetLaborPowerTile(cows:GetX(), cows:GetY())
	check(tile.Wanted, ranch, name .. "on cows")
	local menu = {}
	for _, entry in ipairs(tile.Builds) do menu[entry.Build] = true end
	check(menu[G.BUILD_TEST_RANCH] or false, ranch == G.BUILD_TEST_RANCH, name .. "ranch in the menu")
	check(menu[G.BUILD_PASTURE] or false, ranch == G.BUILD_PASTURE, name .. "pasture in the menu")

	for _, build in ipairs({ G.BUILD_TEST_RANCH, G.BUILD_PASTURE }) do
		player:LaborPowerBuild(cows:GetX(), cows:GetY(), build)
	end
	local orders = player:GetLaborPowerOrders()
	check(#orders, 1, name .. "orders")
	check(orders[1].Build, ranch, name .. "order")

	player:LaborPowerPlanRoad(-1, true, city:GetX(), city:GetY(), road:GetX(), road:GetY())
	local built
	for _, site in ipairs(player:GetLaborPowerSites()) do
		if site.X == road:GetX() and site.Y == road:GetY() then built = site.Build end
	end
	check(built, path, name .. "on a road")
end

check(GameInfo.Civilizations[Players[0]:GetCivilizationType()].Type, "CIVILIZATION_GERMANY", "player 0")
test(Players[0], G.UNIT_TEST_HERDER, G.BUILD_TEST_RANCH, G.BUILD_TEST_PATH)
test(Players[1], G.UNIT_WORKER, G.BUILD_PASTURE, G.BUILD_ROAD)
print("CHECK worker passed")
