-- SP v11, default Tiny Continents scenario. See check_military.py for the log check.
-- Replace only the first AI's starting land troops in this disposable new game.
local player = assert(Players[1])
assert(Game.GetGameTurn() == 0 and player:IsAlive() and not player:IsHuman())
local start = assert(player:GetStartingPlot())
local remove = {}
for unit in player:Units() do
    if unit:GetDomainType() == DomainTypes.DOMAIN_LAND and unit:IsCombatUnit() then
        remove[#remove+1] = unit
    end
end
for _, unit in ipairs(remove) do unit:Kill() end

local function add(name)
    local ty = assert(GameInfoTypes["UNIT_" .. name], name)
    local unit = assert(player:InitUnit(ty, start:GetX(), start:GetY()), name)
    assert(unit:JumpToNearestValidPlot(), name)
    unit:FinishMoves()
end
-- Pikes, anti-tank units and flak use counter AI. The first two count as melee.
add("INFANTRY")
add("MOTORISED_INFANTRY")
add("MECHANIZED_INFANTRY")
add("PIKEMAN")
add("ANTI_TANK_GUN")
add("TANK_DESTROYER")
add("ATGM_VEHICLE")
add("TANK")
add("MONGOLIAN_KESHIK")
add("ARTILLERY")
add("ANTI_AIRCRAFT_GUN")
add("MOBILE_AA_GUN")
add("SAM_INFANTRY")
add("SCOUT")
add("UAV")
print("CHECK military role fixture ready")
