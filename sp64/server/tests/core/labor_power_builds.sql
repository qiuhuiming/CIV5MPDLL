-- Labor Power finds these three builds by what they do. The names are new, and the usual builds are gone.
INSERT INTO Builds(Type, Time, Repair) VALUES ('BUILD_TEST_MEND', 300, 1);
INSERT INTO Builds(Type, Time) VALUES ('BUILD_TEST_WASH', 300);
INSERT INTO BuildFeatures(BuildType, FeatureType, Time, Remove) VALUES ('BUILD_TEST_WASH', 'FEATURE_FALLOUT', 300, 1);
INSERT INTO Improvements(Type, SpecificCivRequired, CivilizationType, CreatedItemMod, CreatedResourceQuantity) VALUES ('IMPROVEMENT_TEST_HERD', 1, 'CIVILIZATION_GERMANY', 3, -2);
INSERT INTO Improvement_ValidTerrains(ImprovementType, TerrainType) VALUES ('IMPROVEMENT_TEST_HERD', 'TERRAIN_GRASS');
INSERT INTO Improvements_Create_Collection(ImprovementType, ResourceType, TerrainType) VALUES ('IMPROVEMENT_TEST_HERD', 'RESOURCE_COW', 'TERRAIN_GRASS');
INSERT INTO Builds(Type, Time, ImprovementType) VALUES ('BUILD_TEST_HERD', 300, 'IMPROVEMENT_TEST_HERD');
DELETE FROM Unit_Builds WHERE BuildType IN ('BUILD_REPAIR', 'BUILD_SCRUB_FALLOUT');
INSERT INTO Unit_Builds(UnitType, BuildType) SELECT 'UNIT_WORKER', Type FROM Builds WHERE Type LIKE 'BUILD_TEST_%';
INSERT INTO LaborPower_UniqueBuilds(BuildType, Priority) VALUES ('BUILD_TEST_HERD', 100);
