-- Disposable SP v11 Tiny Continents, Smart War off. Load sp_rules.lua first.
-- Baseline SP lets the city spend production or gold on a fifth archer
-- and removes it in CityTrained. The DLL must leave that decision to Lua.
assert(SPHeadlessRulesLoaded and Game.GetGameTurn() == 0)
assert(GameDefines.SP_SMART_WAR_AI == 0 or Game.GetCustomModOption("SP_SMART_AI") == 0
    or Game.GetCustomModOption("AI_SMART_V3") == 0, "requires Smart War off")
-- Also runnable on the reference DLL from before the preflight API.
assert(not Game.IsSPRecruitmentPreflight or not Game.IsSPRecruitmentPreflight())
local p, ids = Players[1], GameInfoTypes
assert(p:IsAlive() and p:IsMajorCiv() and not p:IsHuman())
local start = p:GetStartingPlot()
local city = assert(p:InitCity(start:GetX(), start:GetY()))
local remove = {}
for u in p:Units() do
    if u:IsCombatUnit() then remove[#remove+1] = u end
end
for _,u in ipairs(remove) do u:Kill() end
local kind, class = ids.UNIT_ARCHER, ids.UNITCLASS_ARCHER
local gold = YieldTypes.YIELD_GOLD
p:ChangeNumResourceTotal(ids.RESOURCE_MANPOWER, 30)
p:ChangeGold(10000)
city:SetNumRealBuilding(p:GetCivBuilding(ids.BUILDINGCLASS_BARRACKS), 1)
assert(p:GetNumCities() == 1 and p:GetUnitClassCount(class) == 0)
for i = 0, Map.GetNumPlots() - 1 do
    local q = Map.GetPlotByIndex(i)
    if not q:IsWater() and not q:IsMountain() and not q:IsNaturalWonder()
        and q:GetOwner() == -1 and q:GetNumUnits() == 0 then
        assert(p:InitUnit(kind, q:GetX(), q:GetY()))
        if p:GetUnitClassCount(class) == 4 then break end
    end
end
assert(p:GetUnitClassCount(class) == 4 and city:CanTrain(kind))
local events = {}
GameEvents.CityTrained.Add(function(owner, id, uid, paid, faith)
    if owner == 1 and id == city:GetID() then
        events[#events+1] = {uid=uid, gold=paid and paid ~= 0, faith=faith and faith ~= 0}
    end
end)
city:PushOrder(OrderTypes.ORDER_TRAIN, kind, -1, 0, true, false)
assert(city:GetProductionUnit() == kind and city:CanTrain(kind, 1))
city:PopOrder(0, 1, 0)
assert(#events == 1 and not events[1].gold and not events[1].faith)
assert(not p:GetUnitByID(events[1].uid) and p:GetUnitClassCount(class) == 4)
assert(city:IsCanPurchase(true, true, kind, -1, -1, gold))
local balance, cost = p:GetGold(), city:GetUnitPurchaseCost(kind)
city:Purchase(kind, -1, -1, gold)
assert(#events == 2 and events[2].gold and not events[2].faith)
assert(not p:GetUnitByID(events[2].uid) and p:GetUnitClassCount(class) == 4)
assert(cost > 0 and p:GetGold() == balance - cost, "legacy purchase must still cost gold")
print("CHECK Smart War off, original production, gold charge and SP post-training limits")
