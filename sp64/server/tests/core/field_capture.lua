-- Disposable SP game, default Tiny Continents, smart war AI and two land slots.
-- Pass this file to both --setup and --check, with --steps 3.
-- A city falls to a civilization in the middle of its field orders, outside the
-- siege queue. The tactical AI must post a guard there in the same pass, before
-- the homeland AI gets the units that are left.
if FieldCapture then
    assert(FieldCapture.taken, "the test gun did not fire")
    print("CHECK entered " .. tostring(FieldCapture.entered))
    local city = Map.GetPlot(FieldCapture.x, FieldCapture.y):GetPlotCity()
    assert(city and city:GetOwner() == 1, "the city was lost")
    assert(city:GetGarrisonedUnit(), "no garrison in the captured city")
    print("CHECK field capture passed")
    return
end

local us, them = Players[1], Players[2]
assert(Game.GetGameTurn() == 0 and us:IsAlive() and them:IsAlive() and not us:IsHuman())
local function site()
    for i = 0, Map.GetNumPlots() - 1 do
        local p = Map.GetPlotByIndex(i)
        local row = {}
        for j = 1, 7 do
            if not p or p:IsWater() or p:IsNaturalWonder() or p:GetOwner() ~= -1 or p:GetNumUnits() ~= 0 then break end
            row[j] = p
            p = Map.PlotDirection(p:GetX(), p:GetY(), DirectionTypes.DIRECTION_EAST)
        end
        if #row == 7 then
            local clear = true
            for j = 0, Map.GetNumPlots() - 1 do
                local q = Map.GetPlotByIndex(j)
                if (q:IsCity() or q:GetNumUnits() > 0) and
                    Map.PlotDistance(row[4]:GetX(), row[4]:GetY(), q:GetX(), q:GetY()) <= 6 then
                    clear = false
                    break
                end
            end
            if clear then return row end
        end
    end
    error("no isolated position")
end

local row = site()
for _, p in ipairs(row) do
    p:SetFeatureType(-1)
    p:SetImprovementType(-1)
    p:SetPlotType(PlotTypes.PLOT_LAND, false, false)
    p:SetTerrainType(GameInfoTypes.TERRAIN_GRASS, false, false)
    p:ChangeVisibilityCount(us:GetTeam(), 1, -1, true, true)
end
local team = Teams[us:GetTeam()]
team:Meet(them:GetTeam(), true)
if not team:IsAtWar(them:GetTeam()) then team:DeclareWar(them:GetTeam()) end
local function place(owner, kind, p)
    local u = assert(owner:InitUnit(assert(GameInfoTypes["UNIT_" .. kind]), p:GetX(), p:GetY()))
    u:SetMoves(u:MaxMoves())
    return u:GetID()
end
local post = row[2]
local reserve, gun
FieldCapture = { x = post:GetX(), y = post:GetY() }
-- Not on turn 0: a new city counts as garrisoned in that turn.
GameEvents.PlayerDoTurn.Add(function(player)
    if player ~= 1 or gun or Game.GetGameTurn() < 2 then return end
    place(us, "INFANTRY", row[1])
    place(us, "INFANTRY", row[5])
    gun = place(us, "ARTILLERY", row[5])
    place(them, "TANK", row[7])
end)
local fired
GameEvents.BattleJoined.Add(function(player, id, role, city)
    if player == 1 and not city and role == 0 and id == gun then fired = true end
end)
GameEvents.BattleFinished.Add(function()
    if not fired or FieldCapture.taken then return end
    FieldCapture.taken = true
    us:AcquireCity(them:InitCity(post:GetX(), post:GetY()), true, false)
    -- The one unit that the orders of this turn have left idle.
    reserve = place(us, "INFANTRY", row[1])
    print("CHECK captured during a field order")
end)
GameEvents.UnitSetXY.Add(function(player, id, x, y)
    if FieldCapture.taken and player == 1 and x == post:GetX() and y == post:GetY() then
        FieldCapture.entered = id == reserve and "by the reserve" or "by another unit"
    end
end)
