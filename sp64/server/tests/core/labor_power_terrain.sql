-- Labor Power with the terrain rows of another mod: reeds in the marsh, tents in the desert, buoys at sea, and gardens of Germany.
INSERT INTO Improvements(Type, Water, SpecificCivRequired, CivilizationType) VALUES
	('IMPROVEMENT_TEST_REEDS', 0, 0, NULL), ('IMPROVEMENT_TEST_TENTS', 0, 0, NULL), ('IMPROVEMENT_TEST_BUOY', 1, 0, NULL),
	('IMPROVEMENT_TEST_GARDEN', 0, 1, 'CIVILIZATION_GERMANY');
INSERT INTO Improvement_ValidFeatures(ImprovementType, FeatureType) VALUES ('IMPROVEMENT_TEST_REEDS', 'FEATURE_MARSH');
INSERT INTO Improvement_ValidTerrains(ImprovementType, TerrainType) VALUES
	('IMPROVEMENT_TEST_TENTS', 'TERRAIN_DESERT'), ('IMPROVEMENT_TEST_BUOY', 'TERRAIN_COAST'), ('IMPROVEMENT_TEST_GARDEN', 'TERRAIN_GRASS');
INSERT INTO Builds(Type, Time, ImprovementType, Water) VALUES
	('BUILD_TEST_REEDS', 500, 'IMPROVEMENT_TEST_REEDS', 0), ('BUILD_TEST_TENTS', 500, 'IMPROVEMENT_TEST_TENTS', 0),
	('BUILD_TEST_BUOY', 500, 'IMPROVEMENT_TEST_BUOY', 1), ('BUILD_TEST_GARDEN', 500, 'IMPROVEMENT_TEST_GARDEN', 0);
INSERT INTO BuildFeatures(BuildType, FeatureType, Time, Remove) VALUES ('BUILD_TEST_GARDEN', 'FEATURE_FOREST', 100, 1), ('BUILD_TEST_GARDEN', 'FEATURE_JUNGLE', 100, 1);
INSERT INTO Unit_Builds(UnitType, BuildType) VALUES
	('UNIT_WORKER', 'BUILD_TEST_REEDS'), ('UNIT_WORKER', 'BUILD_TEST_TENTS'), ('UNIT_WORKER', 'BUILD_TEST_BUOY'), ('UNIT_WORKER', 'BUILD_TEST_GARDEN');
INSERT INTO LaborPower_TerrainBuilds(BuildType, FeatureType, TerrainType, OnHills, OnlyMinorCivs, Priority) VALUES
	('BUILD_TEST_REEDS', 'FEATURE_MARSH', NULL, NULL, 0, 1),
	('BUILD_TEST_TENTS', NULL, 'TERRAIN_DESERT', NULL, 0, 20),
	('BUILD_MINE', NULL, NULL, 1, 0, 10),
	('BUILD_FARM', NULL, NULL, 0, 0, 10),
	('BUILD_FARM', 'FEATURE_JUNGLE', NULL, NULL, 1, 5),
	('BUILD_FARM', 'FEATURE_FOREST', NULL, NULL, 0, 0),
	('BUILD_TEST_BUOY', NULL, NULL, NULL, 0, 10);
INSERT INTO LaborPower_UniqueBuilds(BuildType, Priority) VALUES ('BUILD_TEST_GARDEN', 1);
-- Rows with wrong names do nothing. CustomMods.log names each of them and says why.
INSERT INTO LaborPower_TerrainBuilds(BuildType, FeatureType, TerrainType, Priority) VALUES
	('BUILD_NOTHING', NULL, NULL, 99),
	('BUILD_TEST_TENTS', 'FEATURE_NOTHING', NULL, 99),
	('BUILD_TEST_TENTS', NULL, 'TERRAIN_NOTHING', 99),
	('BUILD_TEST_TENTS', NULL, 'TERRAIN_HILL', 99),
	('BUILD_ROAD', NULL, NULL, 99),
	('BUILD_TEST_GARDEN', NULL, NULL, 99);
