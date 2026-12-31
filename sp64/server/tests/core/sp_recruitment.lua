-- Disposable SP v11 Tiny Continents with Smart War on. Use as a turn-zero
-- setup probe. With --ai-logs and one step the first SPBudget row for player 1
-- against 2 must show one trained and one purchased recruit, not two of each.
local p, other, ids = Players[1], Players[2], GameInfoTypes
assert(Game.IsSPRecruitmentPreflight() and Game.GetGameTurn() == 0)
assert(p:IsAlive() and other:IsAlive() and not p:IsHuman() and not other:IsHuman())
local start = p:GetStartingPlot()
local city = assert(p:InitCity(start:GetX(), start:GetY()))
local remove = {}
for u in p:Units() do
    if u:IsCombatUnit() then remove[#remove+1] = u end
end
for _,u in ipairs(remove) do u:Kill() end
local kind, class = ids.UNIT_ARCHER, ids.UNITCLASS_ARCHER
local train, gold = OrderTypes.ORDER_TRAIN, YieldTypes.YIELD_GOLD
p:ChangeNumResourceTotal(ids.RESOURCE_MANPOWER, 30)
p:ChangeGold(10000)
city:SetNumRealBuilding(p:GetCivBuilding(ids.BUILDINGCLASS_BARRACKS), 1)
assert(p:GetNumCities() == 1 and p:GetUnitClassCount(class) == 0)
assert(city:CanTrain(kind) and city:IsCanPurchase(true, true, kind, -1, -1, gold))

local function add(kind)
    for i = 0, Map.GetNumPlots() - 1 do
        local q = Map.GetPlotByIndex(i)
        if not q:IsWater() and not q:IsMountain() and not q:IsNaturalWonder()
            and q:GetOwner() == -1 and q:GetNumUnits() == 0 then
            return assert(p:InitUnit(kind, q:GetX(), q:GetY()))
        end
    end
    error("need a free land tile")
end

-- Militia has no limit of its own, also above the old three per city.
local warrior, militia = ids.UNIT_WARRIOR, {}
for n = 0, 4 do
    assert(p:GetUnitClassCount(ids.UNITCLASS_WARRIOR) == n)
    assert(city:CanTrain(warrior) and city:IsCanPurchase(true, true, warrior, -1, -1, gold),
        "militia limit at " .. n)
    militia[#militia+1] = add(warrior)
end
for _,u in ipairs(militia) do u:Kill() end

local function queue()
    city:PushOrder(train, kind, -1, 0, true, false)
    assert(city:GetOrderQueueLength() == 1 and city:GetProductionUnit() == kind)
end
local delivered = 0
local discard = false
GameEvents.CityTrained.Add(function(owner, id, uid)
    if owner ~= 1 or id ~= city:GetID() then return end
    local u = p:GetUnitByID(uid)
    if u and u:GetUnitType() == kind then
        delivered = delivered + 1
        if discard then u:Kill() end
    end
end)

add(kind)
add(kind)
local third = add(kind)
queue()
city:SetUnitProduction(kind, 5)
assert(city:CanTrain(kind, 1), "pending unit must not block its own continuation")
assert(city:IsCanPurchase(true, true, kind, -1, -1, gold), "cannot hurry the last slot")
city:PushOrder(train, kind, -1, 0, false, true)
assert(city:GetOrderQueueLength() == 1, "last place was reserved twice")
local extra = add(kind) -- a gift filled the last place after work began
assert(not city:CanTrain(kind) and not city:CanTrain(kind, 1))
local before, pop = p:GetGold(), city:GetPopulation()
city:Purchase(kind, -1, -1, gold)
city:PopOrder(0, 1, 0)
assert(p:GetGold() == before and city:GetPopulation() == pop)
assert(delivered == 0 and city:GetOrderQueueLength() == 0 and city:GetUnitProduction(kind) == 5)

-- Simulate a different mod removing a newly trained and a purchased unit.
-- These are intentional removals, not cap rejections; neither earns credit.
extra:Kill()
discard = true
queue()
city:PopOrder(0, 1, 0)
city:Purchase(kind, -1, -1, gold)
assert(delivered == 2 and p:GetUnitClassCount(class) == 3)
discard = false
third:Kill()
queue()
city:PopOrder(0, 1, 0)
city:Purchase(kind, -1, -1, gold)
assert(delivered == 4 and p:GetUnitClassCount(class) == 4)
p:ChangeGold(-p:GetGold())
local team = Teams[p:GetTeam()]
team:Meet(other:GetTeam(), true)
team:DeclareWar(other:GetTeam())
assert(team:IsAtWar(other:GetTeam()))
print("CHECK recruitment preflight, queue reservations and post-hook deliveries")
