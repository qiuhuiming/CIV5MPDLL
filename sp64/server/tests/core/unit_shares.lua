-- With a database made with --sql unit_shares.sql: --ai-logs --steps 0 --check unit_shares.lua
-- What the army shares do to the scores that a computer's city gives the units it can train. unit_shares.cpp tests the numbers themselves.
local G = GameInfoTypes
local names, land = {}, {}
for unit in GameInfo.Units() do if unit.Description then names[unit.Description] = names[unit.Description] or unit.Type end end
for i = 0, Map.GetNumPlots() - 1 do
	local plot = Map.GetPlotByIndex(i)
	if not plot:IsWater() and not plot:IsMountain() and not plot:IsNaturalWonder() and plot:GetOwner() == -1 and plot:GetNumUnits() == 0 then land[#land + 1] = plot end
end

local function log(name)
	local file = assert(io.open("Logs/" .. name, "rb"), "no " .. name .. ", run with --ai-logs")
	local text = file:read("*a")
	file:close()
	return text
end

-- A city with all that these units need, and no army
local function base(player, plot)
	for _, tech in ipairs({ "BRONZE_WORKING", "THE_WHEEL", "HORSEBACK_RIDING", "IRON_WORKING" }) do Teams[player:GetTeam()]:SetHasTech(G["TECH_" .. tech], true) end
	for _, resource in ipairs({ "MANPOWER", "IRON", "HORSE" }) do player:ChangeNumResourceTotal(G["RESOURCE_" .. resource], 50) end
	local city = assert(player:InitCity(plot:GetX(), plot:GetY()))
	for _, class in ipairs({ "BARRACKS", "ARMORY" }) do city:SetNumRealBuilding(player:GetCivBuilding(G["BUILDINGCLASS_" .. class]), 1) end
	return city
end

local function army(player, units)
	local old = {}
	for unit in player:Units() do if unit:IsCombatUnit() then old[#old + 1] = unit end end
	for _, unit in ipairs(old) do land[#land + 1] = unit:GetPlot() unit:Kill() end
	for name, count in pairs(units) do
		for _ = 1, count do
			local plot = table.remove(land)
			assert(player:InitUnit(G["UNIT_" .. name], plot:GetX(), plot:GetY()), name)
		end
	end
end

-- Lets the city choose what to make instead of a warrior, and reads the scores of the units
local function scores(city)
	if city:GetOrderQueueLength() == 0 then city:PushOrder(OrderTypes.ORDER_TRAIN, G.UNIT_WARRIOR, -1, 0, true, false) end
	local before = #log("citystrategyailog.csv")
	city:PopOrder(0, 0, 1)
	local found = {}
	for name, score in log("citystrategyailog.csv"):sub(before + 1):gmatch(", Unit, ([^,\n]+), (%d+), ") do found[names[name]:sub(6)] = tonumber(score) end
	return found
end
local function check(got, want, what)
	for _, name in ipairs({ "SWORDSMAN", "SPEARMAN", "HORSEMAN", "CHARIOT_ARCHER", "ROMAN_BALLISTA", "WARRIOR", "SCOUT" }) do
		assert(got[name] == want[name], what .. ", " .. name .. ": " .. tostring(got[name]) .. ", expected " .. tostring(want[name]))
	end
end

local player = Players[1]
assert(Game.GetGameTurn() == 0 and player:IsAlive() and not player:IsHuman())
local start = player:GetStartingPlot()
local city = base(player, start)
city:PushOrder(OrderTypes.ORDER_TRAIN, G.UNIT_WARRIOR, -1, 0, true, false)
city:PopOrder(0, 0, 1)	-- makes the log

-- An army at its shares, 60 to 40, changes no score. Militia has no weight, so its scores never change
army(player, { SWORDSMAN = 3, SPEARMAN = 3, HORSEMAN = 4 })
local old = scores(city)
for _, name in ipairs({ "SWORDSMAN", "SPEARMAN", "HORSEMAN", "CHARIOT_ARCHER", "WARRIOR" }) do assert((old[name] or 0) > 0, "the city cannot train " .. name) end

-- 80 to 20: foot keeps a quarter of its score, horses get the double. Then all rise or fall until the best unit has the best score from before
local function expect(foot, horse)
	local factors, best, bestNew, want = { SWORDSMAN = foot, SPEARMAN = foot, HORSEMAN = horse, CHARIOT_ARCHER = horse, ROMAN_BALLISTA = old.ROMAN_BALLISTA and horse }, 0, 0, {}
	for name, factor in pairs(factors) do
		best, bestNew = math.max(best, old[name]), math.max(bestNew, old[name] * factor)
	end
	for name, factor in pairs(factors) do
		want[name] = math.max(1, math.floor(old[name] * factor * best / bestNew))
	end
	want.WARRIOR, want.SCOUT = old.WARRIOR, old.SCOUT
	return want
end
army(player, { SWORDSMAN = 4, SPEARMAN = 4, HORSEMAN = 2 })
check(scores(city), expect(0.25, 2), "too much foot")
army(player, { SPEARMAN = 3, HORSEMAN = 4, CHARIOT_ARCHER = 3 })
check(scores(city), expect(2.5, 0.25), "too many horses")

-- While the city can train its unique unit, which belongs to Horse, 3 to 3 are the weights and 50 to 50 changes no score. Without oil it is 3 to 2 again
assert(old.ROMAN_BALLISTA == nil, "the unique unit needs no oil")
local without = old
army(player, { SWORDSMAN = 3, SPEARMAN = 2, HORSEMAN = 3, CHARIOT_ARCHER = 2 })
player:ChangeNumResourceTotal(G.RESOURCE_OIL, 1)
old = scores(city)
assert((old.ROMAN_BALLISTA or 0) > 0, "the city cannot train its unique unit")
army(player, { SWORDSMAN = 3, SPEARMAN = 3, HORSEMAN = 4 })
check(scores(city), expect(0.55, 1.6), "a unique unit among the horses")
player:ChangeNumResourceTotal(G.RESOURCE_OIL, -1)
old = without
check(scores(city), old, "no oil for the unique unit")

-- The hard maximum: with 2 of 9 the city may train militia, whatever it trains now. With one more in another city it is 3 of 10
army(player, { WARRIOR = 2, SPEARMAN = 4, HORSEMAN = 3 })
city:PushOrder(OrderTypes.ORDER_TRAIN, G.UNIT_WARRIOR, -1, 0, true, false)
assert(scores(city).WARRIOR == old.WARRIOR, "militia below its hard maximum")
local second = base(player, table.remove(land))
second:PushOrder(OrderTypes.ORDER_TRAIN, G.UNIT_WARRIOR, -1, 0, true, false)
assert(second:GetProductionUnit() == G.UNIT_WARRIOR and scores(city).WARRIOR == 0, "militia at its hard maximum")
assert(scores(second).WARRIOR > 0, "the order of the city itself")

-- City-states have no shares
local minor = Players[GameDefines.MAX_MAJOR_CIVS]
assert(minor:IsAlive() and minor:IsMinorCiv())
local town = base(minor, minor:GetStartingPlot())
army(minor, { SPEARMAN = 3, HORSEMAN = 2 })
local before = scores(town)
assert(before.WARRIOR > 0 and before.SPEARMAN > 0)
army(minor, { SPEARMAN = 1, WARRIOR = 4 })
check(scores(town), before, "city-state")

local complaints = {}
for row, why in log("CustomMods.log"):gmatch("AI_UnitShare[%w_]*: ([^:]+): ([^:,\r\n]+)") do complaints[row] = why end
for row, why in pairs({ ["Nowhere, DOMAIN_NOWHERE"] = "unknown Domain", ["Too low, DOMAIN_LAND"] = "no weight", ["Too high, DOMAIN_LAND"] = "no weight",
	["Too many, DOMAIN_LAND"] = "no hard maximum", ["Nobody, PROMOTION_TEST_FOOT"] = "unknown GroupType", ["Foot, PROMOTION_NOBODY"] = "unknown PromotionType",
	["DOMAIN_NOWHERE, 5"] = "unknown Domain", ["DOMAIN_AIR, -1"] = "no bonus", ["DOMAIN_SEA, 10001"] = "no bonus" }) do
	assert(complaints[row] == why, "CustomMods.log about " .. row .. ": " .. tostring(complaints[row]))
	complaints[row] = nil
end
assert(not next(complaints), "CustomMods.log about a good row: " .. tostring(next(complaints)))
print("CHECK unit shares passed")
