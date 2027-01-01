INSERT INTO Defines(Name, Value) VALUES('ORIGINAL_CAPITAL_MODMAX', 10);
INSERT INTO Defines(Name, Value) VALUES('BONUS_PER_ADJACENT_FRIEND_RANGED', 0);

INSERT INTO Defines(Name, Value) VALUES('HEALTH_DISEASE_CONNECTION_MOD', 10);
INSERT INTO Defines(Name, Value) VALUES('HEALTH_DISEASE_TRADE_MOD',10);
INSERT INTO Defines(Name, Value) VALUES('FRESH_WATER_HEALTH_YIELD', 2);
INSERT INTO Defines(Name, Value) VALUES('AI_CITIZEN_VALUE_HEALTH', 7);

INSERT INTO Defines(Name, Value) VALUES('VERY_UNHAPPY_DISEASE_PENALTY_PER_UNHAPPY', 2);
INSERT INTO Defines(Name, Value) VALUES('VERY_UNHAPPY_MAX_DISEASE_PENALTY', 100);
INSERT INTO Defines(Name, Value) VALUES('VERY_UNHAPPY_CRIME_PENALTY_PER_UNHAPPY', 2);
INSERT INTO Defines(Name, Value) VALUES('VERY_UNHAPPY_MAX_CRIME_PENALTY', 100);

INSERT INTO Defines(Name, Value) VALUES('CITY_CRIME_SPY_YIELD', 6);
INSERT INTO Defines(Name, Value) VALUES('CITY_CRIME_OPINION_REVOLUTIONARY_WAVE_YIELD', 10);
INSERT INTO Defines(Name, Value) VALUES('CITY_CRIME_OPINION_CIVIL_RESISTANCE_YIELD', 4);
INSERT INTO Defines(Name, Value) VALUES('CITY_CRIME_OPINION_DISSIDENTS_YIELD', 1);
INSERT INTO Defines(Name, Value) VALUES('CITY_CRIME_GOLDEN_AGE_YIELD',-10);
INSERT INTO Defines(Name, Value) VALUES('CITY_LOYALTY_GOLDEN_AGE_YIELD', -10);

-- Spy points system: threshold progression (base 100, +50 per spy)
INSERT INTO Defines(Name, Value) VALUES('SPY_POINTS_THRESHOLD_BASE', 100);
INSERT INTO Defines(Name, Value) VALUES('SPY_POINTS_THRESHOLD_INCREASE', 50);

alter table Features add PseudoNaturalWonder integer default 0;
alter table Features add Volcano boolean default 0;

alter table HandicapInfos add StrategicResourceMod integer default 100;
alter table HandicapInfos add StrategicResourceModPerEra integer default 0;
-- If AIFirstProphetPercent is positive, it overrides AITrainPercent on AI's First Prophet Cost
alter table HandicapInfos add AIFirstProphetPercent integer default 0;

alter table Worlds add ExtraCityDistance integer default 0;
-- A barbarian camp can only become a king's city this many tiles or more away from every city of a civilization, human or computer.
-- City-states do not count, and nothing happens if somebody settles closer later. 0 = anywhere. -1 = not set: such a size has the number
-- of the biggest one with a number that is not bigger than it, or else of the smallest one. Without any number a camp can do it anywhere.
alter table Worlds add BarbarianKingCityDistance integer default -1;
create table World_HandicapExtraAIStartingUnit (
    WorldType text references Worlds(Type),
    HandicapType text references HandicapInfos(Type),
    ExtraAIStartingUnit integer default 0
);

alter table GameSpeeds add FreePromotion text references UnitPromotions(Type);
alter table GameSpeeds add SetterExtraPercent integer default 0;

alter table Processes add DefenseValue integer default 0;

alter table Projects add FreePromotion text references UnitPromotions(Type);
alter table Projects add NoBroadcast boolean default 0;
alter table Projects add PolicyBranchPrereq text references PolicyBranchTypes(Type);
create table Project_PolicyNeeded (
    ProjectType text references Projects(Type),
    PolicyType text references Policies(Type)
);

alter table Builds add ObsoleteTech text default null;
create table Build_ResourceRemove (
    BuildType text references Builds(Type),
    ResourceType text references Resources(Type)
);

-- Build action modifies plot terrain (e.g., land reclamation/canal building)
-- Empty/NULL TerrainType means this build does not involve terrain modification
create table Build_TerrainChange (
    BuildType text references Builds(Type),
    TerrainType text references Terrains(Type)
);

-- Terrains where the build action is allowed (whitelist)
-- When records exist, the build is only available on listed terrains; unrestricted when no records
create table Build_ValidTerrains (
    BuildType text references Builds(Type),
    TerrainType text references Terrains(Type)
);

-- Build action requires adjacent terrain (at least one match among 6 adjacent plots)
-- When records exist, the requirement must be met; unrestricted when no records
create table Build_AdjacentTerrainRequired (
    BuildType text references Builds(Type),
    TerrainType text references Terrains(Type)
);

-- Tech-triggered automatic building upgrade rules.
-- One UpgradeGroup upgrades at most once per city; SPriority decides which old
-- building is reported when several are present (lower = higher priority).
-- Human players always upgrade; AI players follow HandicapInfos.AIAutoBuildingUpgrade.
create table Building_AutoUpgrade (
    TechType text NOT NULL references Technologies(Type),
    UpgradeGroup text NOT NULL,
    OldBuildingClass text NOT NULL references BuildingClasses(Type),
    NewBuildingClass text NOT NULL references BuildingClasses(Type),
    SPriority integer NOT NULL default 0
);

-- 1 = AI players on this handicap also run the automatic building upgrade.
-- Human players are unaffected by this column.
alter table HandicapInfos add AIAutoBuildingUpgrade boolean default 0;

-- Turns before the same (target major, city-state) pair can be denounced again with aid points.
INSERT INTO Defines(Name, Value) VALUES('SP_AID_POINT_DENOUNCE_COOLDOWN', 20);
-- How many city-states the AI may pay to denounce the same target in one turn (0 = no limit).
INSERT INTO Defines(Name, Value) VALUES('SP_AID_POINT_DENOUNCE_MAX_POOLS_PER_TURN', 0);
-- The AI stops routine denouncements of a player whom this many city-states denounced within the
-- cooldown, whoever paid (0 = 3, negative = no routine denouncements).
INSERT INTO Defines(Name, Value) VALUES('SP_AID_POINT_DENOUNCE_TARGET_LIMIT', 3);
-- Extra gold (percent) both sides' international trade routes earn while a Trade Agreement runs.
INSERT INTO Defines(Name, Value) VALUES('TRADE_AGREEMENT_ROUTE_GOLD_PERCENT', 20);


-- Global percent modifier on every city's local-happiness cap:
-- LocalHappinessCap = population * (100 + Policy + Building + Trait) / 100.
-- Policies and traits apply once; each building copy applies once empire-wide.
alter table Policies add LocalHappinessCapModifier integer default 0;
alter table Buildings add LocalHappinessCapModifier integer default 0;
alter table Traits add LocalHappinessCapModifier integer default 0;

-- Building-local unrest modifiers in percent. Negative values lower that city's unrest,
-- clamped at -100 so an effect can remove a category but never create happiness.
alter table Buildings add ReligiousUnrestModifier integer default 0;
alter table Buildings add ClassDivideUnrestModifier integer default 0;
alter table Buildings add EthnicConflictUnrestModifier integer default 0;

-- Barbarian kings: a barbarian camp can turn into a city with a king. The table is empty here, and a mod that wants kings
-- adds one row for each. Every king appears at most once per game, so there are never more barbarian cities than kings.
CREATE TABLE IF NOT EXISTS BarbarianKings (
    ID integer primary key autoincrement,
    Type text NOT NULL UNIQUE,
    UnitType text NOT NULL references Units(Type),
    -- First unit class of his line. While barbarians own him he is as strong as the best unit of the line they know, and
    -- never weaker than his own unit row. Empty = always the strength in his unit row.
    LineUnitClassType text default NULL references UnitClasses(Type),
    -- Name of his city. Empty = a random barbarian city name.
    CityName text default NULL,
    -- How likely he is, compared with the other kings, at an inland and at a coastal camp.
    LandWeight integer NOT NULL default 0,
    SeaWeight integer NOT NULL default 0
);

-- Buildings every barbarian city starts with.
CREATE TABLE IF NOT EXISTS BarbarianCity_FreeBuildings (
    BuildingType text NOT NULL references Buildings(Type)
);

-- Buildings that plunder can bring to a king's city, see BARBARIAN_TRIBE_RAGING_PLUNDER. A city gets the cheapest one that it could build.
CREATE TABLE IF NOT EXISTS BarbarianCity_PlunderBuildings (
    BuildingType text NOT NULL references Buildings(Type)
);

-- How likely the cities of a king train units of a class, in percent of the usual chance: 200 = twice as likely, 0 = never. A class
-- without a row has 100. The cities decide between ships and land units first, so this only shifts the choice among the one or the other.
CREATE TABLE IF NOT EXISTS BarbarianKing_UnitClassWeights (
    KingType text NOT NULL references BarbarianKings(Type),
    UnitClassType text NOT NULL references UnitClasses(Type),
    Percent integer NOT NULL default 100
);

-- A line of units, from the oldest to the newest. All its units are for land, or all of them are ships.
CREATE TABLE IF NOT EXISTS BarbarianArmyLines (
    LineType text NOT NULL,
    Position integer NOT NULL,
    UnitType text NOT NULL references Units(Type)
);

-- The army of a king. His cities train the line that is furthest below its share, and the last unit of it whose technology barbarians
-- know. Percent counts among his land units or among his ships, depending on the units of the line. A line without a known unit is left
-- out, and the others share its part. Such an army needs no resources, buildings or projects, and it does not matter what other barbarians
-- may train (Units.BarbarianCanTrait, Civilization_UnitClassOverrides). BarbarianKing_UnitClassWeights is not used for him.
-- A king without a row trains what other barbarians may train, as BarbarianKing_UnitClassWeights says.
CREATE TABLE IF NOT EXISTS BarbarianKing_ArmyLines (
    KingType text NOT NULL references BarbarianKings(Type),
    LineType text NOT NULL,
    Percent integer NOT NULL
);

-- Combat strength in percent that all units have against barbarians with the game option Raging Barbarians (25 in the original game).
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_RAGING_COMBAT_MODIFIER', 25);

-- Both are scaled by the game speed's ConstructPercent: the first turn with a barbarian city, and the chance per camp and turn.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_CITY_START_TURN', 10);
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_CITY_CHANCE_PERCENT', 1);
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_CITY_POPULATION', 3);
-- Their cities train troops this much faster, in percent, on top of the discount that computer players have on the difficulty level
-- (HandicapInfos.AITrainPercent and AIPerEraModifier), and so much more for each era that barbarians have reached.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_CITY_UNIT_PRODUCTION_MODIFIER', 200);
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_CITY_UNIT_PRODUCTION_MODIFIER_PER_ERA', 0);
-- A king attacks enemies this close to his city.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_KING_LEASH', 3);
-- HP that his troops regain each turn in or next to one of their cities, and next to him. They heal nowhere else.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_KING_CITY_HEAL', 10);
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_KING_TROOP_HEAL', 10);
-- He leads his troops if he has this percentage of his HP, and leaves the front at the other one.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_KING_HEALTH_PERCENT', 75);
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_KING_RETREAT_PERCENT', 50);
-- 1 = wild kings gain experience in every fight and choose promotions like computer players do. Other barbarians never gain any.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_KING_GAINS_EXPERIENCE', 0);
-- 1 = rules for barbarians who have land and cities. They pay nothing for units, choose no pantheon or ideology, have no original capital
-- and are not killed with their last city. Capitals that they hold still count for a conquest victory, and nobody frees a city that they
-- founded. They may enter their own land early, and scripts do not clear away the units of a city that changes hands. New barbarian units
-- learn at the normal rate, a unit that they capture keeps its experience, and theirs does not count for Great Generals.
-- 0 = only in games with kings, where these rules always apply. Elsewhere barbarians are treated as before.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_EMPIRE_RULES', 0);

-- The units that a king's city trains are his tribe. It trains nothing while they are this many, wherever they are.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_TRIBE_MAX_UNITS', 20);
-- So many of them are ships if the city is on the coast: for a king on land, and for a king at sea.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_TRIBE_SHIP_PERCENT_LAND', 25);
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_TRIBE_SHIP_PERCENT_SEA', 75);
-- 1 = the cities of a king with rows in BarbarianKing_ArmyLines train on when he has all his units, as long as one of them is not the last
-- known one of its line. When the new unit is ready, the weakest of those leaves the game, but none that has fought in this turn.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_TRIBE_REPLACE_OUTDATED', 0);
-- So many of them always stay by each of their cities, and fight enemies this close to it.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_TRIBE_GUARDS', 2);
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_TRIBE_GUARD_RANGE', 5);
-- They can take cities, unlike other barbarians. Combat strength in percent when they attack one.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_TRIBE_CITY_ATTACK_MODIFIER', 200);
-- Their ships and kings at sea get this percentage of it, with what the difficulty level adds. City bonuses of their own always count.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_TRIBE_CITY_ATTACK_SHIP_PERCENT', 100);
-- What the difficulty level adds to BARBARIAN_TRIBE_MAX_UNITS and to BARBARIAN_TRIBE_CITY_ATTACK_MODIFIER. Can be negative.
ALTER TABLE HandicapInfos ADD BarbarianTribeMaxUnitsChange INTEGER DEFAULT 0;
ALTER TABLE HandicapInfos ADD BarbarianTribeCityAttackChange INTEGER DEFAULT 0;
-- Against the cities of human players the level adds no more to the second one than this level does: the ID of a row of HandicapInfos.
-- -1 = the same as against everyone else. A mod names the level in PostDefines, which looks up its ID after all mods are loaded:
-- INSERT INTO PostDefines(Name, "Key", "Table") VALUES('BARBARIAN_TRIBE_CITY_ATTACK_HUMAN_LEVEL', 'HANDICAP_PRINCE', 'HandicapInfos');
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_TRIBE_CITY_ATTACK_HUMAN_LEVEL', -1);
-- They burn a city that they take. Each makes them stronger for good: combat strength in percent and HP. This works for so many cities.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_TRIBE_BURN_STRENGTH', 20);
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_TRIBE_BURN_HIT_POINTS', 20);
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_TRIBE_BURN_MAX_LEVEL', 5);
-- 1 = with the game option Raging Barbarians they keep every city that they take and train troops there. The two bonuses above then count
-- the cities that they hold instead of those that they burned, and whoever defeats the king gets all his cities.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_TRIBE_RAGING_KEEPS_CITIES', 0);
-- In such a game so many of them stay by each city that they took, and BARBARIAN_TRIBE_GUARDS only by the king's own.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_TRIBE_HELD_GUARDS', 1);
-- 1 = whoever defeats the king or takes his own city gets all cities of the tribe in every game, not only if kings keep
-- their cities (BARBARIAN_TRIBE_RAGING_KEEPS_CITIES). In other games these are the ones that nobody can burn, such as original capitals.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_TRIBE_SURRENDER_ALL_CITIES', 0);
-- 1 = with the game option Raging Barbarians a city that a king with rows in BarbarianKing_ArmyLines took trains the special land combat
-- units of the civilization that founded it, if barbarians know the technology and it does not make them obsolete.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_TRIBE_RAGING_SPECIAL_UNITS', 0);
-- They hold the original capital of a civilization, and train troops there. Combat strength in percent against its founder meanwhile.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_TRIBE_CAPITAL_MODIFIER', 50);
-- Units that join them for each city that they take, and for the first improvement or trade route that they pillage in a turn.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_TRIBE_CITY_UNITS', 1);
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_TRIBE_PILLAGE_UNITS', 1);
-- The first of the two for a city that they burn instead of holding it. -1 = the same number.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_TRIBE_BURNED_CITY_UNITS', -1);
-- The first pillaging of a turn speeds up the unit that the king's own city is training by this percentage of its cost, but every unit only
-- once. If it trains nobody or they have as many units as they may, this waits for the next one. 100 = the unit is ready on the city's next
-- turn, 0 = never. The second number is for games with Raging Barbarians.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_TRIBE_PILLAGE_TRAINING_PERCENT', 0);
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_TRIBE_RAGING_PILLAGE_TRAINING_PERCENT', 0);
-- 1 = with the game option Raging Barbarians the first plunder of a turn also brings one of their cities an improvement and a building
-- from BarbarianCity_PlunderBuildings, even if the tribe has all its units, and every plunder heals them (the numbers below).
-- When no tile is left to improve, the city claims one that nobody owns instead. Whoever defeats the king or takes his first city gets his
-- cities with all the buildings of that table.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_TRIBE_RAGING_PLUNDER', 0);
-- HP for the unit that plunders, not less than PILLAGE_HEAL_AMOUNT for an improvement, and for each other one of its tribe this close to it.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_TRIBE_PLUNDER_HEAL', 50);
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_TRIBE_PLUNDER_TROOP_HEAL', 25);
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_TRIBE_PLUNDER_HEAL_RANGE', 2);
-- 1 = the improvement is of the pillaged kind if that fits a tile of the city, 0 = always a random one.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_TRIBE_PLUNDER_SAME_IMPROVEMENT', 1);

-- Their campaigns. Turns are scaled by the game speed's ConstructPercent.
-- They meet this far from a city, and wait there for the others at most so many turns once half of them have come.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_TRIBE_MEETING_DISTANCE', 4);
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_TRIBE_MEETING_TURNS', 3);
-- They leave the front at this percentage of their HP, and return to it at the other one if their king can heal them.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_TRIBE_RETREAT_PERCENT', 35);
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_TRIBE_RETURN_PERCENT', 70);
-- Turns between two campaigns, unless they hold the original capital of a civilization.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_TRIBE_PAUSE_TURNS', 5);

-- Raids: at least so many units pillage the land around a city that is this close to one of theirs. They go home after so many turns, or
-- when they have lost this percentage of their strength.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_RAID_RANGE', 12);
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_RAID_MIN_UNITS', 5);
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_RAID_TURNS', 10);
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_RAID_LOSS_PERCENT', 50);
-- What counts as the land around a city, also for its defenders.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_RAID_DEFENSE_RANGE', 3);

-- Invasions: at least so many units take one city after another, if they can expect the first to fall after a siege of so many turns.
-- The next one is this close to one of their own or to their king. If there is none to begin with, they go as far as the second range.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_INVASION_RANGE', 20);
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_INVASION_FAR_RANGE', 40);
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_INVASION_MIN_UNITS', 8);
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_INVASION_SIEGE_TURNS', 8);
-- They do not give up for so many turns, which begin again with every city that they take, until fewer than so many units are left.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_INVASION_COMMIT_TURNS', 20);
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_INVASION_RETREAT_UNITS', 3);
-- New troops follow them in groups of at least this many.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_INVASION_REINFORCEMENTS', 3);
-- Each tribe looks for a city of its own first, but if there is none, so many on land and so many at sea go for the same one.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_INVASION_TRIBES_PER_CITY', 2);
-- City-states are worth more to a tribe than civilizations, in percent: what it costs to take or raid one of their cities, in turns and
-- the like, is divided by this. At 150 a city-state's city that would fall in 9 turns counts as one of a civilization that falls in 6.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_INVASION_MINOR_PERCENT', 150);

-- 1 = computer players plan sieges of the cities that kings hold, as they do in a war against a civilization, if they know the city and can
-- spare the troops. 0 = their units only attack such a city when they happen to see it.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_SIEGES', 0);
-- 1 = they also sail to cities that they cannot walk to. 0 = only sieges over land, where the troops walk all the way.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_SIEGE_BY_SEA', 0);
-- Tiles from one of their own cities to the target.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_SIEGE_RANGE', 20);
-- They go if their army is this strong compared to what they see of the defense, in percent, and turn back below the second number.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_SIEGE_STRENGTH_PERCENT', 150);
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_SIEGE_RETREAT_PERCENT', 75);
-- An army that has not reached the city after so many turns goes home.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_SIEGE_MAX_TURNS', 30);
-- What a city is worth to them, in percent of an ordinary one: the king's own, and so much more for each other city that he holds and
-- would lose with it.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_SIEGE_KING_PERCENT', 200);
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_SIEGE_EMPIRE_PERCENT', 100);
-- One that is this close to a city of theirs is a threat, and its value is multiplied by this percentage.
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_SIEGE_THREAT_RANGE', 8);
INSERT INTO Defines(Name, Value) VALUES('BARBARIAN_SIEGE_THREAT_PERCENT', 150);

-- 1 = computer players use the new war AI: they plan their army, count losses, group before a siege, defend taken cities, rebuild and
-- end wars that lead nowhere. It needs AI_SMART_V3 and SP_SMART_AI, and with it Super Power gives them no free troops or unit
-- conversions in war. 0 = the AI from before. It can be changed between two sessions of a running game, but in multiplayer all players
-- need the same value.
INSERT INTO Defines(Name, Value) VALUES('SP_SMART_WAR_AI', 0);

-- The armies of computer players that use the new war AI (SP_SMART_WAR_AI). With it off none of these numbers is read. An army meets out of
-- range of a city, marches together, shoots first and storms in one turn. All distances are in tiles, all turns in game turns.
-- A barbarian king with a city or troops that they know of, this close to one of their cities, counts as a front when they plan their army.
INSERT INTO Defines(Name, Value) VALUES('SP_ARMY_TRIBE_FRONT_RANGE', 12);
-- An army meets this far from the city, and waits there this many turns for its last units (scaled with the game speed).
INSERT INTO Defines(Name, Value) VALUES('SP_ARMY_MEETING_DISTANCE', 4);
INSERT INTO Defines(Name, Value) VALUES('SP_ARMY_MEETING_TURNS', 3);
-- The fewest units for a siege, and for a raid.
INSERT INTO Defines(Name, Value) VALUES('SP_ARMY_MIN_UNITS', 6);
INSERT INTO Defines(Name, Value) VALUES('SP_ARMY_RAID_MIN_UNITS', 4);
-- An army sets out for a city only if it expects to take it within this many turns.
INSERT INTO Defines(Name, Value) VALUES('SP_ARMY_SIEGE_TURNS', 8);
-- Defenders and loot this close to a city belong to it. No target is farther away than the second number, along the way.
INSERT INTO Defines(Name, Value) VALUES('SP_ARMY_DEFENSE_RANGE', 3);
INSERT INTO Defines(Name, Value) VALUES('SP_ARMY_RANGE', 20);
-- A unit leaves the front below the first percentage of its hit points and comes back from the second.
INSERT INTO Defines(Name, Value) VALUES('SP_ARMY_RETREAT_PERCENT', 35);
INSERT INTO Defines(Name, Value) VALUES('SP_ARMY_RETURN_PERCENT', 70);
-- They storm when their blows add up to this percentage of the hit points that the city has left.
INSERT INTO Defines(Name, Value) VALUES('SP_ARMY_ASSAULT_SURPLUS', 110);
-- Only units above this percentage of their hit points strike at other units.
INSERT INTO Defines(Name, Value) VALUES('SP_ARMY_STRIKE_MIN_PERCENT', 33);
-- Defenders to expect at a city of another civilization that they do not see at the moment.
INSERT INTO Defines(Name, Value) VALUES('SP_ARMY_GUARDS_EXPECTED', 2);
-- How many sieges one player may estimate in a turn. Each costs time.
INSERT INTO Defines(Name, Value) VALUES('SP_ARMY_MAX_ESTIMATES', 12);
-- 1 = a siege of a barbarian king's city goes as such an army, if it expects to take the city within SP_ARMY_KING_SIEGE_TURNS turns (fewer =
-- fewer sieges). 0 = as an ordinary operation.
INSERT INTO Defines(Name, Value) VALUES('SP_ARMY_KING_HUNTS', 1);
INSERT INTO Defines(Name, Value) VALUES('SP_ARMY_KING_SIEGE_TURNS', 6);
-- An army goes home when it has not taken its city after this many turns, or when less than this percentage of its strength is left.
INSERT INTO Defines(Name, Value) VALUES('SP_ARMY_MAX_TURNS', 30);
INSERT INTO Defines(Name, Value) VALUES('SP_ARMY_LOSS_PERCENT', 50);
-- 1 = attacks on land against cities of other civilizations go as such armies, and a civilization has at most SP_ARMY_MAX at the same time.
-- 0 = as ordinary operations.
INSERT INTO Defines(Name, Value) VALUES('SP_ARMY_WARS', 1);
INSERT INTO Defines(Name, Value) VALUES('SP_ARMY_MAX', 2);
-- An army that attacks goes home when the city has lost no hit points for this many turns.
INSERT INTO Defines(Name, Value) VALUES('SP_ARMY_STALL_TURNS', 6);
-- Fresh troops join an army in groups of at least this many units.
INSERT INTO Defines(Name, Value) VALUES('SP_ARMY_REINFORCE_UNITS', 3);
-- 1 = Super Power gives units that computer players train no free promotions, and does not kill units of a weak computer player that nobody
-- sees. 0 = it does.
INSERT INTO Defines(Name, Value) VALUES('SP_ARMY_NO_FREE_PROMOTIONS', 1);
INSERT INTO Defines(Name, Value) VALUES('SP_ARMY_NO_UNIT_CULL', 1);
-- 1 = a civilization at war that can take no city may send an army to pillage. It goes home when less than this percentage of its strength is
-- left, or after this many turns.
INSERT INTO Defines(Name, Value) VALUES('SP_ARMY_RAIDS', 1);
INSERT INTO Defines(Name, Value) VALUES('SP_ARMY_RAID_HOME_PERCENT', 50);
INSERT INTO Defines(Name, Value) VALUES('SP_ARMY_RAID_TURNS', 10);
-- 0 = no ships in armies. 1 = ships help an army on land against a city on the coast. 2 = armies also cross the sea.
INSERT INTO Defines(Name, Value) VALUES('SP_ARMY_SHIPS', 2);

-- How much of its army a computer player wants of each kind of unit. The DLL knows no kinds: mods name them and set the numbers in these
-- tables. Without rows everything is as before. Humans, city-states and barbarians have no shares.
-- A city still gives everything that it can train a score. Then it compares the groups of a domain that it can train: the share of a group is its
-- part of their weights. Units of a group that has less than its share get a higher score and units of a group that has more a lower one. With
-- AI_UNIT_SHARE_RANGE_PERCENT percentage points too much they keep AI_UNIT_SHARE_FLOOR_PERCENT percent of it, and never less.
-- So a weight says what to train first. It is no promise and forbids nothing. The hard maximum does: the computer neither trains nor buys more
-- units of this group. Upgrades, gifts and captured units are always allowed. For both count the units that the player has and those that its
-- other cities train.
-- With the new war AI (SP_SMART_WAR_AI) two more things follow the shares. When the computer buys a unit for a job, such as the defense of a city, it
-- takes one of the group that lacks most compared with its share, out of all units that are good for the job. And if its strategies leave the
-- units of a group without a score, for example because it has enough aircraft, the group can take the place of the best unit of its domain if
-- it lacks more. So the computer trains another kind of unit, not more of them.
--   Only the proportion of the weights counts: 10, 10 and 5 do the same as 40, 40 and 20. Both mean 40, 40 and 20 percent.
--   Only a limit, for example for tanks: fill HardMaxPercent and leave Weight empty.
--   A weight alone does nothing. Two groups or more need one, because a city compares them with each other.
--   The range is a part of all weights of the domain in this table. A city that can train only groups with half of them has twice the range.
--   Units without a common promotion: give them a new one without effects as a mark.
-- Wrong rows and numbers are left out, and CustomMods.log says why.
create table if not exists AI_UnitShareGroups (
	GroupType text primary key not null,						-- any name
	Domain text not null references Domains(Type),				-- only units of this domain, and compared only with them
	Weight integer default null,								-- from 0 to 10000
	HardMaxPercent integer default null							-- of all units of the domain that can fight, also those without a group
);
-- A unit belongs to a group if its type starts with one of the promotions (Unit_FreePromotions). The first group of the table that fits counts.
create table if not exists AI_UnitShareGroup_Promotions (
	GroupType text not null references AI_UnitShareGroups(GroupType),
	PromotionType text not null references UnitPromotions(Type)
);
-- What counts for all groups of a domain. A domain without a row has no bonus.
-- UniqueBonus: while a city can train a unique unit of its civilization, the group of this unit weighs this much more there. Two of them in one
-- group count once. A unique unit is one that Civilization_UnitClassOverrides gives the civilization instead of the default unit of the class.
-- A group without a weight gets nothing. The range does not grow with the bonus.
create table if not exists AI_UnitShareDomains (
	Domain text primary key not null references Domains(Type),
	UniqueBonus integer not null default 0						-- from 0 to 10000
);
-- For all groups. A smaller range pulls harder, also below the share.
INSERT INTO Defines(Name, Value) VALUES('AI_UNIT_SHARE_RANGE_PERCENT', 5);
INSERT INTO Defines(Name, Value) VALUES('AI_UNIT_SHARE_FLOOR_PERCENT', 25);

-- What kings can do. Nothing here is limited to them.
-- Base combat strength grows by this percentage of the summed base strength of all visible enemy units within this range.
ALTER TABLE UnitPromotions ADD NearbyEnemyStrengthPercent INTEGER DEFAULT 0;
ALTER TABLE UnitPromotions ADD NearbyEnemyStrengthRange INTEGER DEFAULT 0;
-- Base ranged strength is at least this percentage of base combat strength. Needs a RangeChange to shoot with.
ALTER TABLE UnitPromotions ADD RangedStrengthFromCombatPercent INTEGER DEFAULT 0;
-- After every tile moved, a random enemy unit next to the unit takes this percentage of its ranged damage.
ALTER TABLE UnitPromotions ADD MoveShotDamagePercent INTEGER DEFAULT 0;
-- Each promotion can teach one or more permanent promotions on defeating a particular unit class.
-- Unique replacements share their class. A reward already on the winner is not awarded a second time.
CREATE TABLE IF NOT EXISTS UnitPromotions_KillRewards (
    PromotionType TEXT NOT NULL REFERENCES UnitPromotions(Type),
    KilledUnitClassType TEXT NOT NULL REFERENCES UnitClasses(Type),
    GrantedPromotionType TEXT NOT NULL REFERENCES UnitPromotions(Type)
);
-- A multi-column PRIMARY KEY is not portable through the MPMP Maker XML exporter.
CREATE UNIQUE INDEX IF NOT EXISTS UnitPromotions_KillRewards_Key
    ON UnitPromotions_KillRewards(PromotionType, KilledUnitClassType, GrantedPromotionType);
-- Extra percent gold and flat HP for improvements. Pillaging a route alone never pays these bonuses.
ALTER TABLE UnitPromotions ADD ImprovementPillageGoldModifier INTEGER DEFAULT 0;
ALTER TABLE UnitPromotions ADD ImprovementPillageHeal INTEGER DEFAULT 0;
-- Pillage random additional improvements worked by the target city, without triggering further raids.
ALTER TABLE UnitPromotions ADD CityAttackPillagePlots INTEGER DEFAULT 0;
ALTER TABLE UnitPromotions ADD PillageExtraPlots INTEGER DEFAULT 0;
-- Damaging a city prevents healing and causes resistance for this many defending city turns.
-- On conquest by that attacker during the siege, hit military units of the previous owner within the radius.
ALTER TABLE UnitPromotions ADD CityAttackSiegeTurns INTEGER DEFAULT 0;
ALTER TABLE UnitPromotions ADD SiegeCaptureRadius INTEGER DEFAULT 0;
ALTER TABLE UnitPromotions ADD SiegeCaptureDamage INTEGER DEFAULT 0;
-- A fortress, that is a unit bound to the improvement on this tile, regains this many HP each turn while the unit is in it.
ALTER TABLE UnitPromotions ADD GarrisonedFortHeal INTEGER DEFAULT 0;
-- Never disbanded for lack of gold or by a computer player who has better units, and scripts cannot remove it while it is upgraded.
ALTER TABLE UnitPromotions ADD NoAutoDisband BOOLEAN DEFAULT 0;
-- When this promotion survives an upgrade, retain any higher base strength.
-- Ranged strength carries over only if the new unit has a ranged attack.
ALTER TABLE UnitPromotions ADD KeepBaseCombatOnUpgrade BOOLEAN DEFAULT 0;

-- Pay the underlying terrain cost, still respecting hills, rivers, roads and zones of control.
ALTER TABLE UnitPromotions_Features ADD IgnoreFeatureCost BOOLEAN DEFAULT 0;
-- Extra damage on the first attack of the turn if launched from this feature.
ALTER TABLE UnitPromotions_Features ADD FirstAttackDamage INTEGER DEFAULT 0;

-- The improvement can also be built on unowned land and on the land of enemies.
ALTER TABLE Builds ADD OutsideBorders BOOLEAN DEFAULT 0;
-- The builder receives this promotion, and cannot use the build again while he has it.
ALTER TABLE Builds ADD CooldownPromotionType TEXT DEFAULT NULL;
-- A unit of this class appears with the improvement, unless a unit bound to the improvement is already there.
ALTER TABLE Builds ADD GarrisonUnitClassType TEXT DEFAULT NULL;

-- Labor Power (GAMEOPTION_SP_CITY_CREWS): it takes the place of workers.
-- The DLL has the rules and names no content. Mods name theirs in these four tables and set the LABOR_POWER_ numbers of Defines.
-- A table without rows does nothing. A row with a wrong name is left out, and CustomMods.log says why.

-- Who gives what: technologies, policies and tenets, buildings and wonders, and traits, for their owner.
-- Bonuses. All rows of a kind add up. A building counts once for each one of the player, a policy only while it is not blocked:
--   CAP					laborers more in every city
--   SPEED					percent, for all builds or only for BuildType
--   NEW_CITY_SPEED			percent, in cities that the player got in the last LABOR_POWER_NEW_CITY_TURNS turns
--   TRAINING_COST			percent, -20 is cheaper
--   TRANSFER_TURNS			turns more to another city, -1 is one less
--   TRAVEL_TURNS			turns more to a tile outside of own land and back, -1 is one less
--   AT_SEA					1: laborers improve water tiles. Without any row of this kind everybody can
--   NEED_UNOWNED			laborers more for a tile outside of own land, -1 is one less
--   NEED_ENEMY				the same for a tile in enemy land
--   ENEMY_LAND_PER_UNIT	laborers more in enemy land for each unit there
-- Gifts. Every row counts by itself, a building once however many there are, a policy also while it is blocked:
--   ADOPTION_GIFT			laborers for the capital when the policy is adopted, also above its cap. Only for policies
--   NEW_CITY_GIFT			laborers for each city that the player founds from then on, also above its cap
--   REFILL_INTERVAL		one laborer for each city below its cap, on each turn of the game that this number divides
-- Do not add a check on Kind: a mod may know more kinds than this DLL. Unknown ones are left out like wrong names.
create table if not exists LaborPower_Bonuses (
	SourceType text not null,			-- Type of a row in Technologies, Policies, Buildings or Traits
	Kind text not null,
	Value integer not null,
	BuildType text default null references Builds(Type)
);

-- What laborers build on tiles without a resource when nobody gives an order. The first row that fits and that the player can build wins:
-- higher Priority first, then lower Builds.ID. With no row for its feature, a tile takes the rows without a feature.
-- A feature with a row stays: only a row whose own build removes it clears it, by laborers without other work.
-- Builds on water also wait for laborers without other work. A unique improvement may replace what was built from here.
-- A row with Priority 0 builds nothing, it only protects its feature. Without any row for forest, a farm would clear it.
create table if not exists LaborPower_TerrainBuilds (
	BuildType text not null references Builds(Type),
	FeatureType text default null references Features(Type),		-- only on this feature
	TerrainType text default null references Terrains(Type),		-- only on this terrain. Hills are no terrain of a tile, see OnHills
	OnHills boolean default null,									-- 1: only on hills, 0: only on flat land, NULL: both
	OnlyMinorCivs boolean not null default 0,						-- 1: only city-states
	Priority integer not null default 1
);

-- Improvements of one civilization that its laborers build where possible, before the table above. Higher Priority first, 0 is off.
-- A build that makes a resource is only for computers, and only on tiles without any.
-- Keep the original two columns here. SP adds AIChance to this schema so it can also upgrade older DLL tables.
create table if not exists LaborPower_UniqueBuilds (
	BuildType text primary key references Builds(Type),
	Priority integer not null default 0
);

-- The most laborers that a city of this size can have, with those on the way to it. A size without a row has none
create table if not exists CityScale_LaborPowerCap (
	CityScaleType text references CityScales(Type),
	Cap integer not null default 0
);

-- 1: a computer trains no laborers while it follows this strategy, for example because its land is in danger. No row is marked here.
ALTER TABLE AIMilitaryStrategies ADD NoLaborPowerTraining BOOLEAN NOT NULL DEFAULT 0;

INSERT INTO Defines(Name, Value) VALUES('LABOR_POWER_AI_BONUS_SHARE', 20);			-- percent of Handicap AIWorkRateModifier that laborers of the AI get
INSERT INTO Defines(Name, Value) VALUES('LABOR_POWER_MAX_ON_ONE_TILE', 2);	-- before the next tile starts
INSERT INTO Defines(Name, Value) VALUES('LABOR_POWER_TRAINING_COST', 10);	-- production for one, at Standard speed
INSERT INTO Defines(Name, Value) VALUES('LABOR_POWER_ON_NEUTRAL_TILE', 2);
INSERT INTO Defines(Name, Value) VALUES('LABOR_POWER_ON_ENEMY_ROAD', 4);
INSERT INTO Defines(Name, Value) VALUES('LABOR_POWER_ON_ENEMY_REPAIR', 2);
INSERT INTO Defines(Name, Value) VALUES('LABOR_POWER_PER_UNIT_IN_ENEMY_LAND', 2);
INSERT INTO Defines(Name, Value) VALUES('LABOR_POWER_TRAVEL_TURNS', 1);	-- to a tile outside of own land and back
INSERT INTO Defines(Name, Value) VALUES('LABOR_POWER_ROAD_STEP_TILES', 3);	-- a tile outside this near takes no travel
INSERT INTO Defines(Name, Value) VALUES('LABOR_POWER_TRANSFER_TURNS', 1);	-- from one city to another, 0: at once
INSERT INTO Defines(Name, Value) VALUES('LABOR_POWER_WAIT_OUTSIDE_TURNS', 2);
INSERT INTO Defines(Name, Value) VALUES('LABOR_POWER_MAX_DISTANCE_OUTSIDE', 30);	-- tiles from a city, for roads and land outside
INSERT INTO Defines(Name, Value) VALUES('LABOR_POWER_NEW_CITY_TURNS', 15);
INSERT INTO Defines(Name, Value) VALUES('LABOR_POWER_WORK_RATE_PERCENT', 100);	-- after all bonuses

-- Names of places on the map, only for the display in the 64-bit renderer ([Extras] RiverNames, MountainNames and WaterNames of
-- SP64Options.ini).
-- A kind of places. The renderer knows RIVER, MOUNTAIN_RANGE, three or more connected mountains, and the waters (sizes in
-- sp64/server/src/extras/water_areas.h): LAKE, BAY, SEA, OCEAN, and OCEAN_NORTH and OCEAN_SOUTH for the largest ocean at that end of the map.
create table if not exists MapNameKinds (
	Kind text primary key not null,
	MaxDistance integer not null									-- tiles from a starting place to the places that it names
);
INSERT INTO MapNameKinds(Kind, MaxDistance) VALUES('RIVER', 12);
INSERT INTO MapNameKinds(Kind, MaxDistance) VALUES('MOUNTAIN_RANGE', 12);
INSERT INTO MapNameKinds(Kind, MaxDistance) VALUES('LAKE', 12);
INSERT INTO MapNameKinds(Kind, MaxDistance) VALUES('BAY', 12);
INSERT INTO MapNameKinds(Kind, MaxDistance) VALUES('SEA', 16);
-- No starting place is nearer than that: oceans only have general names, in their order in MapNames, the largest ocean first.
INSERT INTO MapNameKinds(Kind, MaxDistance) VALUES('OCEAN', 0);
INSERT INTO MapNameKinds(Kind, MaxDistance) VALUES('OCEAN_NORTH', 0);
INSERT INTO MapNameKinds(Kind, MaxDistance) VALUES('OCEAN_SOUTH', 0);
-- A place belongs to the major civilization whose starting place is nearest. Its most important place, such as the longest river, gets its first
-- name in this table, the next one the second. No name appears twice on a map: one that several civilizations have goes to the most important place.
create table if not exists MapNames (
	Kind text not null references MapNameKinds(Kind),
	CivilizationType text default null references Civilizations(Type),		-- null: a general name, for places without a civilization near
	NameZh text not null,
	NameEn text not null											-- plain letters without accents
);
-- When its own names are used up, a civilization borrows from the others of its group, first from those that are not in the game.
-- After that it gets general names, but never one that a civilization in the game has as its own.
create table if not exists MapNameGroups (
	CivilizationType text primary key not null references Civilizations(Type),
	GroupType text not null											-- any name
);
