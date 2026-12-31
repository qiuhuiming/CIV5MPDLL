-- --steps 1 --check labor_power_preview.lua, with any database.
-- A road preview takes the best route for one that does not exist. It crashed when a tile of the path had a road.
Game.SetOption("GAMEOPTION_SP_CITY_CREWS", true)
local player = Players[0]
local city = assert(player:GetCapitalCity(), "no capital")
Teams[player:GetTeam()]:SetHasTech(GameInfoTypes.TECH_THE_WHEEL, true)

local function land(plot, direction)
	local next = Map.PlotDirection(plot:GetX(), plot:GetY(), direction)
	return next and not (next:IsWater() or next:IsMountain() or next:IsImpassable()) and next
end
local goal
for direction = 0, DirectionTypes.NUM_DIRECTION_TYPES - 1 do
	local near = land(city:Plot(), direction)
	goal = near and land(near, direction)
	if goal then
		near:SetRouteType(GameInfoTypes.ROUTE_ROAD)
		goal:SetRevealed(player:GetTeam(), true)
		break
	end
end
assert(goal, "no land near the capital")

local function preview(route)
	local result = player:GetLaborPowerRoadPreview(route, city:GetX(), city:GetY(), goal:GetX(), goal:GetY())
	assert(not result.Why, result.Why)
	local tiles = {}
	for _, tile in ipairs(result.Path) do
		tiles[#tiles + 1] = table.concat({ tile.X, tile.Y, tostring(tile.Open), tile.LaborPowerNeeded }, ",")
	end
	return table.concat(tiles, " ")
end
local best = preview(-1)
print("CHECK best " .. best)
for _, route in ipairs({ GameInfoTypes.ROUTE_ROAD, -2, 99 }) do
	local got = preview(route)
	assert(got == best, "route " .. route .. ": " .. got)
end
print("CHECK preview passed")
