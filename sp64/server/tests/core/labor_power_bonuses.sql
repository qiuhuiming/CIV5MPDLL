-- Labor Power with the bonuses of another mod: its names have no TECH_, POLICY_, BUILDING_ or TRAIT_ in front.
UPDATE CustomModOptions SET Value = 1 WHERE Name = 'GLOBAL_CITY_SCALES';
INSERT INTO CityScales(Type, MinPopulation) VALUES ('Hamlet', 1);
INSERT INTO CityScale_LaborPowerCap(CityScaleType, Cap) VALUES ('Hamlet', 3);
INSERT INTO Technologies(Type, Cost, Era, GridX, GridY) VALUES ('Bulldozers', 100, 'ERA_ANCIENT', 0, 0);
INSERT INTO Policies(Type) VALUES ('Trade Unions');
INSERT INTO BuildingClasses(Type, DefaultBuilding) VALUES ('Depots', 'Depot');
INSERT INTO Buildings(Type, BuildingClass, Cost) VALUES ('Depot', 'Depots', 100);
INSERT INTO Traits(Type) VALUES ('Nomads');
INSERT INTO Leader_Traits(LeaderType, TraitType) VALUES ('LEADER_BISMARCK', 'Nomads');
INSERT INTO LaborPower_Bonuses(SourceType, Kind, Value, BuildType) VALUES
	('Nomads', 'TRAINING_COST', -50, NULL),
	('Bulldozers', 'SPEED', 100, NULL),
	('Bulldozers', 'SPEED', 200, 'BUILD_MINE'),
	('Trade Unions', 'CAP', 2, NULL),
	('Depot', 'CAP', 1, NULL);
-- Rows with wrong names do nothing. CustomMods.log names each of them and says why.
INSERT INTO LaborPower_Bonuses(SourceType, Kind, Value, BuildType) VALUES
	('Nobody', 'CAP', 10, NULL),
	('Nomads', 'CAPS', 10, NULL),
	('Nomads', 'CAP', 10, 'BUILD_MINE'),
	('Nomads', 'SPEED', 10, 'BUILD_NOTHING');
INSERT INTO CityScale_LaborPowerCap(CityScaleType, Cap) VALUES ('Nowhere', 10);
INSERT INTO LaborPower_UniqueBuilds(BuildType, Priority) VALUES ('BUILD_NOTHING', 10), ('BUILD_FARM', 10), ('BUILD_ROAD', 10);
