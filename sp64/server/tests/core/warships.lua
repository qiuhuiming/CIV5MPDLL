-- --ai-logs --steps 0 --check warships.lua, with the new war AI on (SP_SMART_WAR_AI)
-- A computer's city that has enough ships in its navy offers no more warships. It can still finish a ship that it has begun.
local G = GameInfoTypes
local names, sea = {}, {}
for unit in GameInfo.Units() do if unit.Description then names[unit.Description] = names[unit.Description] or unit.Type end end

local function log(name)
	local file = assert(io.open("Logs/" .. name, "rb"), "no " .. name .. ", run with --ai-logs")
	local text = file:read("*a")
	file:close()
	return text
end

-- Lets the city choose what to make instead of a warrior, and reads which units it gave a score
local function offers(city)
	city:PushOrder(OrderTypes.ORDER_TRAIN, G.UNIT_WARRIOR, -1, 0, true, false)
	city:PopOrder(0, 0, 1)	-- makes the log
	city:PushOrder(OrderTypes.ORDER_TRAIN, G.UNIT_WARRIOR, -1, 0, true, false)
	local before = #log("citystrategyailog.csv")
	while city:GetOrderQueueLength() > 1 do city:PopOrder(city:GetOrderQueueLength() - 1, 0, 0) end
	city:PopOrder(0, 0, 1)
	local found = {}
	for name, score in log("citystrategyailog.csv"):sub(before + 1):gmatch(", Unit, ([^,\n]+), (%d+), ") do found[names[name]:sub(6)] = tonumber(score) end
	return found
end

-- A city on the coast, and plots for ships. The seas are large enough for 15 ships: one in AI_CONFIG_MILITARY_TILES_PER_SHIP plots stops all ships
local taken = {}
for i = 0, Map.GetNumPlots() - 1 do
	local plot = Map.GetPlotByIndex(i)
	if plot:IsWater() and not plot:IsLake() and plot:GetNumUnits() == 0 and plot:Area():GetNumTiles() > 100 then sea[#sea + 1] = plot end
end
local function found(player)
	for i = 0, Map.GetNumPlots() - 1 do
		local plot = Map.GetPlotByIndex(i)
		if not taken[i] and not plot:IsWater() and not plot:IsMountain() and not plot:IsNaturalWonder() and plot:GetOwner() == -1 and plot:GetNumUnits() == 0 and plot:IsCoastalLand(100) then
			taken[i] = true
			local team = Teams[player:GetTeam()]
			for _, tech in ipairs({ "SAILING", "COMPASS", "ASTRONOMY" }) do team:SetHasTech(G["TECH_" .. tech], true) end
			player:ChangeNumResourceTotal(G.RESOURCE_MANPOWER, 300)
			local city = player:InitCity(plot:GetX(), plot:GetY())
			if city then
				for _, unit in ipairs({ "GALLEASS", "BYZANTINE_DROMON", "NAVAL_MILITIA" }) do
					for need in GameInfo.Unit_BuildingClassRequireds("UnitType = 'UNIT_" .. unit .. "'") do
						city:SetNumRealBuilding(player:GetCivBuilding(G[need.BuildingClassType]), 1)
					end
				end
				if city:CanTrain(G.UNIT_GALLEASS) then return city end
			end
		end
	end
	error("no city that can train ships")
end
local function fleet(player, count)
	local old = {}
	for unit in player:Units() do if unit:GetDomainType() == DomainTypes.DOMAIN_SEA then old[#old + 1] = unit end end
	for _, unit in ipairs(old) do sea[#sea + 1] = unit:GetPlot() unit:Kill() end
	for _ = 1, count do
		local plot = table.remove(sea)
		assert(player:InitUnit(G.UNIT_GALLEASS, plot:GetX(), plot:GetY()))
	end
end

local player = Players[1]
assert(Game.GetGameTurn() == 0 and GameDefines.SP_SMART_WAR_AI == 1 and player:IsAlive() and not player:IsHuman())
local city = found(player)
fleet(player, 0)
local few = offers(city)
assert((few.GALLEASS or 0) > 0, "no warship without a navy")
fleet(player, 15)
local many = offers(city)
assert(not many.GALLEASS and not many.BYZANTINE_DROMON and not many.NAVAL_MILITIA, "a warship with a navy of 15")
assert((many.WORKER or 0) > 0, "nothing else either")
city:SetUnitProduction(G.UNIT_GALLEASS, 20)
local begun = offers(city)
assert(begun.GALLEASS and not begun.BYZANTINE_DROMON, "a ship that the city has begun")
city:SetUnitProduction(G.UNIT_GALLEASS, 0)
fleet(player, 0)
assert((offers(city).GALLEASS or 0) > 0, "no warship after the navy is gone")
print("CHECK warships passed")
