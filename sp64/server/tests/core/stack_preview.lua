-- Disposable SP v11 Tiny Continents. Pass this to --setup and --check with
-- --steps 1 --ai-logs, then check_stack_preview.py on the resulting run.
-- For the river and flank controls, also pass --setup stack_terrain.lua
-- BEFORE --setup stack_preview.lua. Use the default Tiny map for both cases.
-- Repeat the default fixture with SP_SMART_WAR_AI, SP_SMART_AI or AI_SMART_V3
-- set to zero in a test database. The same fights must use legacy targeting.
-- To test the order of a two-musket attack, use --setup stack_support.lua
-- before this script and check the Lua assertions alone.
if SPPreviewShots then
    local a, b = SPPreviewShots[1], SPPreviewShots[2]
    assert(a and b and a.kind == 1 and b.kind == 0 and a.id == b.id,
        "the queue advanced before the first musket completed its melee")
    print("CHECK support shot and melee resolved in order")
    return
end
if SPPreviewTest then
    for _, test in ipairs(SPPreviewTest) do
        assert(test.hit == test.best, test.name .. ": did not strike the expected defender")
        print(string.format("CHECK preview %s %d %d %d %d %d %d", test.name,
            test.id, test.x, test.y, test.first, test.hit, test.strength))
        print(string.format("CHECK damage %s %d %d %d",test.name, test.defense,test.damage, test.loss))
    end
    return
end

local us, them = Players[1], Players[2]
assert(Game.GetGameTurn() == 0 and not us:IsHuman() and us:IsAlive() and them:IsAlive())
assert(GameDefines.PLOT_UNIT_LIMIT >= 2)
local smart = GameDefines.SP_SMART_WAR_AI > 0 and Game.GetCustomModOption("SP_SMART_AI") == 1
    and Game.GetCustomModOption("AI_SMART_V3") == 1
if Game.IsSPRecruitmentPreflight then
    assert(Game.IsSPRecruitmentPreflight() == smart, "recruitment and combat switches differ")
end
print("CHECK smart war " .. (smart and "on" or "off"))
local team = Teams[us:GetTeam()]
team:Meet(them:GetTeam(), true)
if not team:IsAtWar(them:GetTeam()) then team:DeclareWar(them:GetTeam()) end
assert(team:IsAtWar(them:GetTeam()))
local function empty(p)
    return p and not p:IsWater() and not p:IsNaturalWonder() and not p:IsRiver()
        and p:GetOwner() == -1 and p:GetNumUnits() == 0
end
local function isolated(p)
    for i = 0, Map.GetNumPlots()-1 do
        local q = Map.GetPlotByIndex(i)
        if (q:IsCity() or q:GetNumUnits() > 0)
            and Map.PlotDistance(p:GetX(), p:GetY(), q:GetX(), q:GetY()) <= 6 then return false end
    end
    return true
end
local function site()
    for i = 0, Map.GetNumPlots()-1 do
        local p = Map.GetPlotByIndex(i)
        if empty(p) then
            local q = Map.PlotDirection(p:GetX(), p:GetY(), DirectionTypes.DIRECTION_EAST)
            if empty(q) and isolated(p) then
                for _, hex in ipairs({p,q}) do
                    hex:SetFeatureType(-1)
                    hex:SetImprovementType(-1)
                    hex:SetPlotType(PlotTypes.PLOT_LAND, false, false)
                    hex:SetTerrainType(GameInfoTypes.TERRAIN_GRASS, false, false)
                    hex:ChangeVisibilityCount(us:GetTeam(), 1, -1, true, true)
                end
                return p,q
            end
        end
    end
    error("no isolated combat site")
end
local function place(player, kind, p)
    local u = assert(player:InitUnit(assert(GameInfoTypes["UNIT_" .. kind]), p:GetX(), p:GetY()))
    assert(u:GetX() == p:GetX() and u:GetY() == p:GetY())
    u:SetMoves(u:MaxMoves())
    return u
end

local function flank(target)
    local q = Map.PlotDirection(target:GetX(), target:GetY(), DirectionTypes.DIRECTION_NORTHEAST)
    q:SetPlotType(PlotTypes.PLOT_LAND, false, false)
    q:SetFeatureType(-1)
    q:SetTerrainType(GameInfoTypes.TERRAIN_GRASS, false, false)
    return q
end
if SPPreviewSupport then
    local from, target = site()
    local a = place(us, "MUSKETMAN", from):GetID()
    local b = place(us, "MUSKETMAN", flank(target)):GetID()
    place(them, "PIKEMAN", target)
    SPPreviewShots = {}
    local attack
    GameEvents.BattleStarted.Add(function(kind, x, y)
        attack = x == target:GetX() and y == target:GetY() and kind or nil
    end)
    GameEvents.BattleJoined.Add(function(owner, id, role, city)
        if attack and owner == 1 and not city and role == GameInfoTypes.BATTLEROLE_ATTACKER then
            assert(id == a or id == b)
            table.insert(SPPreviewShots, {kind=attack, id=id})
            print("CHECK musket", attack, id)
        end
    end)
    return
end

SPPreviewTest = {}
local function add(name)
    local mounted = name == "stack"
    local ranged = name == "ranged"
    local from, target = site()
    local a = place(us, mounted and "KNIGHT" or ranged and "VOLLEY_GUN" or "PIKEMAN", from)
    if mounted then
        -- The stronger base unit comes first. The pikeman's mounted-counter
        -- promotion makes it the stronger defender against this attacker.
        a:SetBaseCombatStrength(95)
        place(them, "LONGSWORDSMAN", target):SetDamage(70)
        place(them, "PIKEMAN", target):SetDamage(70)
    elseif ranged then
        -- Keep the original cycling order but make the second unit the
        -- stronger defender. Real shots use airStrikeTarget on this stack.
        place(them, "LONGSWORDSMAN", target):SetDamage(90)
        local guard = place(them, "PIKEMAN", target)
        guard:SetBaseCombatStrength(40)
        guard:SetDamage(90)
    else
        place(them, "KNIGHT", target):SetDamage(80)
    end
    if name == "river" then
        from:SetWOfRiver(true, FlowDirectionTypes.FLOWDIRECTION_NORTH)
        assert(from:IsRiverCrossing(DirectionTypes.DIRECTION_EAST))
    elseif name == "flank" then
        place(us, "PIKEMAN", flank(target)):SetMoves(0)
    end
    local first = target:GetUnit(0)
    local best = assert(target:GetBestDefender(-1, 1, a, 1))
    local strength = ranged and 0 or a:GetMaxAttackStrength(from, target, best)
    if mounted or ranged then
        assert(first:GetID() ~= best:GetID() and best:GetUnitType() == GameInfoTypes.UNIT_PIKEMAN)
    else
        assert(strength > a:GetMaxAttackStrength(nil, target, nil))
    end
    local defense = ranged and 0 or best:GetMaxDefenseStrength(target, a)
    local inflicted = ranged and a:GetRangeCombatDamage(best,nil,false)
        or a:GetCombatDamage(strength, defense, a:GetDamage(), false, false, false)
    local lost = ranged and 0 or best:GetCombatDamage(defense, strength, best:GetDamage(), false, false, false)
    table.insert(SPPreviewTest, { name=name, defense=defense, damage=inflicted, loss=lost,
        id=a:GetID(), x=target:GetX(), y=target:GetY(),
        first=first:GetID(), best=best:GetID(), strength=strength })
end
if SPPreviewTerrain then
    add("river")
    add("counter")
    add("flank")
    assert(SPPreviewTest[1].strength < SPPreviewTest[2].strength)
    assert(SPPreviewTest[2].strength < SPPreviewTest[3].strength)
else
    add("stack")
    add("counter")
    add("ranged")
end
local current
GameEvents.BattleStarted.Add(function(_, x, y)
    current = nil
    for _, t in ipairs(SPPreviewTest) do
        if not t.hit and t.x == x and t.y == y then current = t end
    end
end)
GameEvents.BattleJoined.Add(function(player, id, role, city)
    if not current or city then return end
    if role == GameInfoTypes.BATTLEROLE_ATTACKER then
        assert(player == 1 and id == current.id)
    elseif role == GameInfoTypes.BATTLEROLE_DEFENDER then
        assert(player == 2)
        current.hit = id
    end
end)
