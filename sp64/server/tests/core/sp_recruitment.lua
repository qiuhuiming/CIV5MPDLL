-- Disposable SP v11 Tiny Continents with Smart War on. Use as a turn-zero
-- setup probe. With --ai-logs and one step the first SPBudget row for player 1
-- against 2 must show one trained and one purchased recruit, not two of each.
local p, other, ids = Players[1], Players[2], GameInfoTypes
assert(Game.GetGameTurn() == 0)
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

-- Simulate a different mod removing a newly trained and a purchased unit.
-- Neither earns credit.
discard = true
queue()
city:PopOrder(0, 1, 0)
city:Purchase(kind, -1, -1, gold)
assert(delivered == 2 and p:GetUnitClassCount(class) == 0)
discard = false
queue()
city:PopOrder(0, 1, 0)
city:Purchase(kind, -1, -1, gold)
assert(delivered == 4 and p:GetUnitClassCount(class) == 2)
p:ChangeGold(-p:GetGold())
local team = Teams[p:GetTeam()]
team:Meet(other:GetTeam(), true)
team:DeclareWar(other:GetTeam())
assert(team:IsAtWar(other:GetTeam()))
print("CHECK post-hook deliveries")
