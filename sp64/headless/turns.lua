-- For check_core.py --setup: one line per player and turn in Logs/Lua.log, with a checksum over the player's treasury,
-- cities and units, and one line per turn over all plots. Two runs are the same game as long as these lines agree.
-- compare_runs.py shows the first line that differs.
local function checksum(values)
	local h = 7
	for _, v in ipairs(values) do
		if type(v) == "boolean" then v = v and 1 or 0 end
		h = (h * 31 + math.floor((tonumber(v) or 0) * 100) % 1000003) % 2147483647
	end
	return h
end

local function plots()
	local t = {}
	for i = 0, Map.GetNumPlots() - 1 do
		local p = Map.GetPlotByIndex(i)
		for _, v in ipairs({ p:GetOwner(), p:GetTerrainType(), p:GetFeatureType(), p:GetResourceType(-1), p:GetNumResource(),
			p:GetImprovementType(), p:GetRouteType(), p:IsImprovementPillaged() }) do t[#t + 1] = v end
	end
	return checksum(t)
end

local lastTurn = -1
GameEvents.PlayerDoTurn.Add(function(id)
	local player, turn = Players[id], Game.GetGameTurn()
	if turn ~= lastTurn then
		lastTurn = turn
		print(string.format("TURN %d map %d", turn, plots()))
	end
	local cities, units, nc, nu = {}, {}, 0, 0
	for c in player:Cities() do
		nc = nc + 1
		for _, v in ipairs({ c:GetX(), c:GetY(), c:GetPopulation(), c:GetFood(), c:GetProductionTimes100(), c:GetDamage(),
			c:GetNumBuildings(), c:GetProductionUnit(), c:GetProductionBuilding(), c:GetJONSCultureStored() }) do
			cities[#cities + 1] = v
		end
	end
	for u in player:Units() do
		nu = nu + 1
		for _, v in ipairs({ u:GetID(), u:GetUnitType(), u:GetX(), u:GetY(), u:GetDamage(), u:GetExperience(), u:GetLevel(),
			u:MovesLeft() }) do units[#units + 1] = v end
	end
	local own = checksum({ player:GetGold(), player:GetJONSCulture(), player:GetFaith(), player:GetScore(),
		player:GetHappiness(), Teams[player:GetTeam()]:GetTeamTechs():GetNumTechsKnown(), player:GetCurrentResearch() })
	print(string.format("TURN %d player %d gold %d score %d cities %d units %d state %d %d %d", turn, id, player:GetGold(),
		player:GetScore(), nc, nu, own, checksum(cities), checksum(units)))
end)
