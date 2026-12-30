-- Questions of AI leaders: the buttons of the game's DiscussionDialog.lua, in their order. Its replies carry the number of the
-- button. "about" marks questions whose data names another player.
local D, E = DiploUIStateTypes, FromUIDiploEventTypes
local questions = {
    -- Trades have no menu for the items, so they can only be refused, with the calls of TradeLogic.lua.
    [D.DIPLO_UI_STATE_TRADE_AI_MAKES_OFFER] = {"offers a trade", false, "refuse"},
    [D.DIPLO_UI_STATE_TRADE_AI_MAKES_DEMAND] = {"demands something for nothing", E.FROM_UI_DIPLO_EVENT_DEMAND_HUMAN_REFUSAL, "refuse"},
    [D.DIPLO_UI_STATE_TRADE_AI_MAKES_REQUEST] = {"asks for help as a friend", E.FROM_UI_DIPLO_EVENT_REQUEST_HUMAN_REFUSAL, "refuse"},
    [D.DIPLO_UI_STATE_DISCUSS_AGGRESSIVE_MILITARY_WARNING] = {"complains about your troops near the border",
        E.FROM_UI_DIPLO_EVENT_AGGRESSIVE_MILITARY_WARNING_RESPONSE, "we mean no harm", "declare war"},
    [D.DIPLO_UI_STATE_DISCUSS_I_ATTACKED_YOUR_MINOR_CIV] = {"attacked a city-state that you protect",
        E.FROM_UI_DIPLO_EVENT_I_ATTACKED_YOUR_MINOR_CIV_RESPONSE, "forgive", "you will pay for this", about = true},
    [D.DIPLO_UI_STATE_DISCUSS_I_BULLIED_YOUR_MINOR_CIV] = {"bullied a city-state that you protect",
        E.FROM_UI_DIPLO_EVENT_I_BULLIED_YOUR_MINOR_CIV_RESPONSE, "forgive", "you will pay for this", about = true},
    [D.DIPLO_UI_STATE_DISCUSS_YOU_ATTACKED_MINOR_CIV] = {"complains that you attacked a city-state",
        E.FROM_UI_DIPLO_EVENT_ATTACKED_MINOR_RESPONSE, "not your business", "promise to withdraw"},
    [D.DIPLO_UI_STATE_DISCUSS_YOU_KILLED_MINOR_CIV] = {"complains that you conquered a city-state",
        E.FROM_UI_DIPLO_EVENT_KILLED_MINOR_RESPONSE, "not your business"},
    [D.DIPLO_UI_STATE_DISCUSS_YOU_BULLIED_MINOR_CIV] = {"complains that you bullied a city-state",
        E.FROM_UI_DIPLO_EVENT_BULLIED_MINOR_RESPONSE, "not your business", "promise to stop"},
    [D.DIPLO_UI_STATE_DISCUSS_YOU_EXPANSION_SERIOUS_WARNING] = {"warns you seriously about new cities",
        E.FROM_UI_DIPLO_EVENT_EXPANSION_SERIOUS_WARNING_RESPONSE, "we settle where we please"},
    [D.DIPLO_UI_STATE_DISCUSS_YOU_EXPANSION_WARNING] = {"complains about new cities near the border",
        E.FROM_UI_DIPLO_EVENT_EXPANSION_WARNING_RESPONSE, "we settle where we please", "promise to stop"},
    [D.DIPLO_UI_STATE_DISCUSS_YOU_PLOT_BUYING_SERIOUS_WARNING] = {"warns you seriously about buying land",
        E.FROM_UI_DIPLO_EVENT_PLOT_BUYING_SERIOUS_WARNING_RESPONSE, "not your business"},
    [D.DIPLO_UI_STATE_DISCUSS_YOU_PLOT_BUYING_WARNING] = {"complains about buying land near the border",
        E.FROM_UI_DIPLO_EVENT_PLOT_BUYING_WARNING_RESPONSE, "not your business", "promise to stop"},
    [D.DIPLO_UI_STATE_DISCUSS_WORK_WITH_US] = {"asks for a declaration of friendship",
        E.FROM_UI_DIPLO_EVENT_WORK_WITH_US_RESPONSE, "accept", "refuse"},
    [D.DIPLO_UI_STATE_DISCUSS_WORK_AGAINST_SOMEONE] = {"wants to work against another civilization",
        E.FROM_UI_DIPLO_EVENT_WORK_AGAINST_SOMEONE_RESPONSE, "refuse", "refuse angrily", "accept", about = true},
    [D.DIPLO_UI_STATE_DISCUSS_COOP_WAR] = {"wants a common war against another civilization",
        E.FROM_UI_DIPLO_EVENT_COOP_WAR_RESPONSE, "refuse", "refuse angrily", "accept, but later", "accept, war now", about = true},
    [D.DIPLO_UI_STATE_DISCUSS_COOP_WAR_TIME] = {"says that the time for the agreed common war has come",
        E.FROM_UI_DIPLO_EVENT_COOP_WAR_NOW_RESPONSE, "war now", "refuse", about = true},
    [D.DIPLO_UI_STATE_DISCUSS_PLAN_RESEARCH_AGREEMENT] = {"wants to plan a research agreement",
        E.FROM_UI_DIPLO_EVENT_PLAN_RA_RESPONSE, "accept", "refuse"},
    [D.DIPLO_UI_STATE_DISCUSS_AI_REQUEST_DENOUNCE] = {"asks you to denounce another civilization",
        E.FROM_UI_DIPLO_EVENT_AI_REQUEST_DENOUNCE_RESPONSE, "accept", "refuse", about = true},
    [D.DIPLO_UI_STATE_CAUGHT_YOUR_SPY] = {"caught your spy", E.FROM_UI_DIPLO_EVENT_CAUGHT_YOUR_SPY_RESPONSE, "we are not sorry", "apologize"},
    [D.DIPLO_UI_STATE_KILLED_YOUR_SPY] = {"killed your spy", E.FROM_UI_DIPLO_EVENT_CAUGHT_YOUR_SPY_RESPONSE, "we are not sorry", "apologize"},
    [D.DIPLO_UI_STATE_KILLED_MY_SPY] = {"apologizes for a spy that you killed", E.FROM_UI_DIPLO_EVENT_KILLED_MY_SPY_RESPONSE,
        "do not forgive", "forgive"},
    [D.DIPLO_UI_STATE_STOP_CONVERSIONS] = {"asks you to stop converting cities", E.FROM_UI_DIPLO_EVENT_STOP_CONVERSIONS, "refuse", "promise to stop"},
    [D.DIPLO_UI_STATE_STOP_DIGGING] = {"asks you to stop taking artifacts", E.FROM_UI_DIPLO_EVENT_STOP_DIGGING, "refuse", "promise to stop"},
}

local function civilization(id)
    return GameInfo.Civilizations[Players[id]:GetCivilizationType()].Type
end

-- The question comes alone, as in the game, where its dialog covers the map.
local function ask(state, from, screen, data)
    local options = {}
    local question = questions[screen]
    state.leader = {id = from, civilization = civilization(from), screen = screen,
                    question = question and question[1] or "shows an unknown screen"}
    if not question then
        return {{kind = "answer", id = from, item = 0, type = "close"}}
    end
    if question.about then state.leader.about = civilization(data) end
    for i = 3, #question do
        options[#options + 1] = {kind = "answer", id = from, type = question[i], event = question[2],
                                 item = question[i] == "refuse" and #question == 3 and 0 or i - 2, data = question.about and data or 0,
                                 trade = screen == D.DIPLO_UI_STATE_TRADE_AI_MAKES_OFFER or nil}
    end
    return options
end

return function()
    local id = Game.GetActivePlayer()
    local player = Players[id]
    local options = {}
    local state = {
        turn = Game.GetGameTurn(), player = id, autoplay = Game.GetAIAutoPlay(),
        human = player and player:IsHuman() or false, active = player and player:IsTurnActive() or false,
        alive = player and player:IsAlive() or false, cities = {}, units = {},
    }
    local from, screen, data = PlayerLeader()
    if not state.human or not state.alive or not (state.active or from) or state.autoplay ~= 0 then
        return state, options
    end

    local team = player:GetTeam()
    local tech = GameInfo.Technologies[player:GetCurrentResearch()]
    state.tech = tech and tech.Type or ""
    state.gold = player:GetGold()
    state.science = player:GetScience()
    state.culture = player:GetJONSCulture()
    state.nextPolicyCost = player:GetNextPolicyCost()
    state.freePolicies = player:GetNumFreePolicies()
    state.freeTechs = player:GetNumFreeTechs()
    state.faith = player:GetFaith()
    state.happiness = player:GetExcessHappiness()
    state.moveDenominator = GameDefines.MOVE_DENOMINATOR
    state.blocker = player:GetEndTurnBlockingType()

    -- What the player sees when it points at an enemy.
    local function enemies(plot)
        local list = {}
        for i = 0, plot:GetNumUnits() - 1 do
            local u = plot:GetUnit(i)
            if u and not u:IsInvisible(team, false) and Teams[team]:IsAtWar(u:GetTeam()) then
                list[#list + 1] = {type = GameInfo.Units[u:GetUnitType()].Type, owner = u:GetOwner(), damage = u:GetDamage(),
                                   combat = u:GetBaseCombatStrength()}
            end
        end
        return list
    end

    local function describe(plot)
        local tile = {
            x = plot:GetX(), y = plot:GetY(),
            visible = plot:IsVisible(team), revealed = plot:IsRevealed(team),
        }
        if tile.revealed then
            tile.owner = plot:GetRevealedOwner(team)
            tile.terrain = GameInfo.Terrains[plot:GetTerrainType()].Type
            tile.hills = plot:IsHills()
            tile.mountain = plot:IsMountain()
            tile.river = plot:IsRiver()
        end
        -- Resources require both visibility and the team's discovery tech.
        if tile.visible then
            local feature = GameInfo.Features[plot:GetFeatureType()]
            local resource = GameInfo.Resources[plot:GetResourceType(team)]
            local improvement = GameInfo.Improvements[plot:GetImprovementType()]
            tile.improvement = improvement and improvement.Type
            tile.feature = feature and feature.Type
            tile.resource = resource and resource.Type
            tile.enemy = plot:IsVisibleEnemyUnit(id)
            tile.enemies = tile.enemy and enemies(plot) or nil
        end
        return tile
    end

    -- Keep existing improvements. Ask the unit for legality, including tech and cost.
    local function builds(unit, plot, tile)
        local list = {}
        if tile.visible and tile.owner == id and not tile.improvement and not plot:IsCity() then
            for _, key in ipairs({"BUILD_FARM", "BUILD_MINE", "BUILD_PLANTATION", "BUILD_CAMP",
                                   "BUILD_QUARRY", "BUILD_PASTURE"}) do
                local build = GameInfo.Builds[key]
                if build and unit:CanBuild(plot, build.ID, 0, 1) then list[#list + 1] = build end
            end
        end
        return list
    end

    local function unexplored(x, y)
        local count = 0
        for dir = 0, 5 do
            local plot = Map.PlotDirection(x, y, dir)
            if plot and not plot:IsRevealed(team) then count = count + 1 end
        end
        return count
    end

    local function targets(shooter, kind, radius)
        for dx = -radius, radius do
            for dy = -radius, radius do
                local p = Map.PlotXYWithRangeCheck(shooter:GetX(), shooter:GetY(), dx, dy, radius)
                if p and p:IsVisible(team) and p:IsVisibleEnemyUnit(id)
                    and shooter:CanRangeStrikeAt(p:GetX(), p:GetY()) then
                    options[#options + 1] = {kind = kind, id = shooter:GetID(), x = p:GetX(), y = p:GetY(), enemies = enemies(p)}
                end
            end
        end
    end

    for unit in player:Units() do
        local plot = unit:GetPlot()
        if plot and not unit:IsDelayedDeath() and not unit:IsDead() then
            local u = {
                id = unit:GetID(), type = GameInfo.Units[unit:GetUnitType()].Type,
                x = plot:GetX(), y = plot:GetY(), moves = unit:GetMoves(), damage = unit:GetDamage(),
                ready = unit:IsReadyToMove(), busy = unit:IsBusy(), plot = describe(plot), neighbors = {},
                combat = unit:GetBaseCombatStrength(),
            }
            state.units[#state.units + 1] = u
            if unit:IsPromotionReady() then
                for promo in GameInfo.UnitPromotions() do
                    if unit:CanPromote(promo.ID, -1) then
                        options[#options + 1] = {kind = "promote", id = u.id, item = promo.ID, type = promo.Type}
                    end
                end
            end
            local work = GameInfo.Builds[unit:GetBuildType()]
            u.build = work and work.Type
            if u.ready and u.type == "UNIT_WORKER" then
                for _, build in ipairs(builds(unit, plot, u.plot)) do
                    if unit:CanStartMission(MissionTypes.MISSION_BUILD, build.ID, -1) then
                        options[#options + 1] = {kind = "build", id = u.id, item = build.ID,
                            x = u.x, y = u.y, type = build.Type, feature = u.plot.feature}
                    end
                end
            end
            if u.ready and unit:CanStartMission(MissionTypes.MISSION_FOUND, -1, -1) then
                options[#options + 1] = {kind = "found", id = u.id, x = u.x, y = u.y}
            end
            if u.ready and unit:CanRangeStrike() then targets(unit, "shoot", unit:Range()) end
            for dir = 0, 5 do
                local nextPlot = Map.PlotDirection(u.x, u.y, dir)
                if nextPlot then
                    local tile = describe(nextPlot)
                    u.neighbors[#u.neighbors + 1] = tile
                    -- Only attack a visible enemy, never declare war implicitly.
                    if u.ready and tile.enemy and unit:IsCanAttackWithMoveNow()
                        and unit:CanMoveOrAttackInto(nextPlot, 0, 1)
                        and unit:CanStartMission(MissionTypes.MISSION_MOVE_TO, tile.x, tile.y) then
                        options[#options + 1] = {kind = "attack", id = u.id, x = tile.x, y = tile.y}
                    end
                    if u.ready and tile.visible and not tile.enemy
                        and unit:CanMoveThrough(nextPlot) and unit:CanMoveOrAttackInto(nextPlot, 0, 1)
                        and unit:CanStartMission(MissionTypes.MISSION_MOVE_TO, tile.x, tile.y) then
                        options[#options + 1] = {
                            kind = "move", id = u.id, x = tile.x, y = tile.y, fog = unexplored(tile.x, tile.y),
                            canImprove = u.type == "UNIT_WORKER" and #builds(unit, nextPlot, tile) > 0 or nil,
                        }
                    end
                end
            end
            if u.ready and unit:CanStartMission(MissionTypes.MISSION_SKIP, -1, -1) then
                options[#options + 1] = {kind = "skip", id = u.id}
            end
        end
    end

    -- Offer new choices without overwriting existing production and research queues.
    for city in player:Cities() do
        local c = {
            id = city:GetID(), x = city:GetX(), y = city:GetY(), population = city:GetPopulation(),
            name = city:GetName(), production = "", puppet = city:IsPuppet(),
        }
        state.cities[#state.cities + 1] = c
        c.damage = city:GetDamage()
        if city:CanRangeStrikeNow() then
            targets(city, "bombard", city.GetBombardRange and city:GetBombardRange() or 2)
        end
        if city:IsProduction() then
            local item = GameInfo.Units[city:GetProductionUnit()] or GameInfo.Buildings[city:GetProductionBuilding()]
            c.production = item and item.Type or city:GetProductionNameKey()
            c.turns = city:GetProductionTurnsLeft()
        elseif not c.puppet and not city:IsProductionAutomated() then
            for unit in GameInfo.Units() do
                if city:CanTrain(unit.ID) then
                    options[#options + 1] = {kind = "train", id = c.id, item = unit.ID, type = unit.Type,
                                             turns = city:GetUnitProductionTurnsLeft(unit.ID, 0)}
                end
            end
            for building in GameInfo.Buildings() do
                if city:CanConstruct(building.ID) then
                    options[#options + 1] = {kind = "construct", id = c.id, item = building.ID, type = building.Type,
                                             turns = city:GetBuildingProductionTurnsLeft(building.ID, 0)}
                end
            end
        end
    end
    if state.freeTechs > 0 then
        for row in GameInfo.Technologies() do
            if player:CanResearchForFree(row.ID) then
                options[#options + 1] = {kind = "free_tech", id = row.ID, type = row.Type, item = state.freeTechs}
            end
        end
    elseif not tech and #state.cities > 0 then
        for row in GameInfo.Technologies() do
            if player:CanResearch(row.ID) then
                options[#options + 1] = {kind = "research", id = row.ID, type = row.Type,
                                         turns = player:GetResearchTurnsLeft(row.ID, true)}
            end
        end
    end
    if #state.cities > 0 and player:CanCreatePantheon(true) then
        for _, belief in ipairs(Game.GetAvailablePantheonBeliefs(id)) do
            options[#options + 1] = {kind = "pantheon", id = belief, type = GameInfo.Beliefs[belief].Type}
        end
    end
    for branch in GameInfo.PolicyBranchTypes() do
        if not player:IsPolicyBranchUnlocked(branch.ID) and player:CanUnlockPolicyBranch(branch.ID) then
            options[#options + 1] = {kind = "branch", id = branch.ID, type = branch.Type}
        end
    end
    for policy in GameInfo.Policies() do
        if player:CanAdoptPolicy(policy.ID) and not player:IsPolicyBlocked(policy.ID) then
            options[#options + 1] = {kind = "policy", id = policy.ID, type = policy.Type}
        end
    end
    if from then options = ask(state, from, screen, data) end
    return state, options
end
