-- Labor Power with a worker unit of one civilization: cows get its ranch instead of a pasture, and it has a road build of its own.
INSERT INTO Improvements(Type) VALUES ('IMPROVEMENT_TEST_RANCH');
INSERT INTO Improvement_ValidTerrains(ImprovementType, TerrainType) VALUES ('IMPROVEMENT_TEST_RANCH', 'TERRAIN_GRASS');
INSERT INTO Improvement_ResourceTypes(ImprovementType, ResourceType) VALUES ('IMPROVEMENT_TEST_RANCH', 'RESOURCE_COW');
INSERT INTO Builds(Type, Time, ImprovementType) VALUES ('BUILD_TEST_RANCH', 500, 'IMPROVEMENT_TEST_RANCH');
INSERT INTO Builds(Type, Time, RouteType) VALUES ('BUILD_TEST_PATH', 300, 'ROUTE_ROAD');
INSERT INTO Units(Type, Class, Cost, WorkRate) SELECT 'UNIT_TEST_HERDER', Class, Cost, 200 FROM Units WHERE Type = 'UNIT_WORKER';
INSERT INTO Civilization_UnitClassOverrides(CivilizationType, UnitClassType, UnitType) VALUES ('CIVILIZATION_GERMANY', 'UNITCLASS_WORKER', 'UNIT_TEST_HERDER');
INSERT INTO Unit_Builds(UnitType, BuildType) SELECT 'UNIT_TEST_HERDER', BuildType FROM Unit_Builds WHERE UnitType = 'UNIT_WORKER' AND BuildType NOT IN ('BUILD_PASTURE', 'BUILD_ROAD');
INSERT INTO Unit_Builds(UnitType, BuildType) VALUES ('UNIT_TEST_HERDER', 'BUILD_TEST_RANCH');
INSERT INTO Unit_Builds(UnitType, BuildType) VALUES ('UNIT_TEST_HERDER', 'BUILD_TEST_PATH');
