-- With a database made with --sql labor_power_strategies.sql: --spec germany.json --steps 20 --setup labor_power_strategies.lua --check labor_power_strategies.lua
-- A computer trains no Labor Power while it follows a strategy with NoLaborPowerTraining. Other strategies do not stop it.
local G = GameInfoTypes
local STOP, OTHER = G.MILITARYAISTRATEGY_TEST_STOP, G.MILITARYAISTRATEGY_TEST_OTHER

if LaborPowerStrategies then
	assert(Players[0]:IsActiveMilitaryStrategy(OTHER) and Players[1]:IsActiveMilitaryStrategy(OTHER), "the other strategy is off")
	for id, count in pairs(LaborPowerStrategies) do
		assert(count.stopped >= 4 and count.free >= 4, "player " .. id .. ": too few turns with or without the strategy")
		assert(count.trainedStopped == 0, "player " .. id .. " trained Labor Power in spite of the strategy")
		assert(count.trainedFree > 0, "player " .. id .. " never trained Labor Power without the strategy")
		print("CHECK strategies passed, player " .. id .. ": trained in " .. count.trainedFree .. " of " .. count.free .. " turns without the strategy, in 0 of " .. count.stopped .. " with it")
	end
	return
end

LaborPowerStrategies = {}
Game.SetOption("GAMEOPTION_SP_CITY_CREWS", true)
for id = 0, 1 do
	local player = Players[id]
	for i = 0, Map.GetNumPlots() - 1 do
		local plot = Map.GetPlotByIndex(i)
		if not player:GetCapitalCity() and plot:GetNumUnits() == 0 and player:CanFound(plot:GetX(), plot:GetY()) then
			player:Found(plot:GetX(), plot:GetY(), -1)
		end
	end
	local city = player:GetCapitalCity()
	city:SetPopulation(8, true)
	city:ChangeLaborPower(-city:GetLaborPower())
	for _, tech in ipairs({ "TECH_AGRICULTURE", "TECH_MINING" }) do
		Teams[player:GetTeam()]:SetHasTech(G[tech], true, id, false, false)
	end
	LaborPowerStrategies[id] = { stopped = 0, free = 0, trainedStopped = 0, trainedFree = 0 }
end

-- Five turns with the strategy and five without, player 1 the other way round
GameEvents.MilitaryStrategyCanActivate.Add(function(strategy, id)
	return strategy ~= STOP or (math.floor(Game.GetElapsedGameTurns() / 5) + id) % 2 == 0
end)
GameEvents.PlayerDoTurn.Add(function(id)
	local count, player = LaborPowerStrategies[id], Players[id]
	if not count or player:IsHuman() then return end
	local city, stopped = player:GetCapitalCity(), player:IsActiveMilitaryStrategy(STOP)
	if count.last == stopped then	-- the city chose in between, with the same strategies
		local turns, trained = "free", "trainedFree"
		if stopped then turns, trained = "stopped", "trainedStopped" end
		count[turns] = count[turns] + 1
		if city:GetProductionUnit() == player:GetLaborPowerUnit() then count[trained] = count[trained] + 1 end
	end
	count.last = stopped
	-- Needs a laborer and chooses again
	city:ChangeLaborPower(-city:GetLaborPower())
	city:ClearOrderQueue()
end)
