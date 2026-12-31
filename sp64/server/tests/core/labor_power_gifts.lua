-- With a database made with --sql labor_power_gifts.sql: --spec germany.json --steps 5 --setup labor_power_gifts.lua
-- Gifts of Labor Power: when a policy is adopted, for new cities, and one for each city below its cap every few turns.
Game.SetOption("GAMEOPTION_SP_CITY_CREWS", true)
local G = GameInfoTypes
local function check(got, want, what)
	assert(got == want, what .. ": " .. tostring(got) .. ", expected " .. tostring(want))
end
local function set(city, count) city:ChangeLaborPower(count - city:GetLaborPower()) end
local function found(player)
	for i = 0, Map.GetNumPlots() - 1 do
		local plot = Map.GetPlotByIndex(i)
		if plot:GetNumUnits() == 0 and player:CanFound(plot:GetX(), plot:GetY()) then
			player:Found(plot:GetX(), plot:GetY(), -1)
			return plot:GetPlotCity()
		end
	end
end

local player, team = Players[0], Teams[Players[0]:GetTeam()]
local capital = found(player)
local usual = found(player):GetLaborPower()
team:SetHasTech(G.TECH_COMPASS, true)
check(found(player):GetLaborPower(), usual + 2, "new city with the technology")
for city in player:Cities() do city:SetNumRealBuilding(G.BUILDING_MONUMENT, 1) end
check(found(player):GetLaborPower(), usual + 3, "new city with the technology and three monuments")

-- a policy gives only when it is adopted, also above the cap of the capital
set(capital, 2)
player:SetHasPolicy(G.POLICY_REPUBLIC, true)
check(capital:GetLaborPower(), 2, "policy from a script")
player:SetHasPolicy(G.POLICY_REPUBLIC, false)
player:SetPolicyBranchUnlocked(G.POLICY_BRANCH_LIBERTY, true)
player:SetHasPolicy(G.POLICY_LIBERTY, true)
player:SetNumFreePolicies(1)
player:DoAdoptPolicy(G.POLICY_REPUBLIC)
assert(player:HasPolicy(G.POLICY_REPUBLIC), "not adopted")
check(capital:GetLaborPower(), 7, "policy adopted")
print("CHECK gifts passed")

-- The refill comes after this event, so player 1 sees what player 0 got: up to the cap of 3, and nothing for a city above it
local cities = {}
GameEvents.PlayerDoTurn.Add(function(id)
	local turn = Game.GetGameTurn()
	if id == 1 and #cities > 0 then
		for i, city in ipairs(cities) do
			local want = i == 1 and 3 or i == 2 and 4 or turn % 2 == 0 and 2 or 1
			check(player:GetCityByID(city):GetLaborPower(), want, "city " .. i .. " on turn " .. turn)
		end
		print("CHECK refill of turn " .. turn .. " passed: " .. #cities .. " cities")
	elseif id == 0 then
		cities = {}
		for city in player:Cities() do
			cities[#cities + 1] = city:GetID()
			set(city, #cities == 1 and 3 or #cities == 2 and 4 or 1)
		end
	end
end)
