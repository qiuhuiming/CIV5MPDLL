-- Labor Power at sea: Germany's trait and a technology allow it. A trait for the ocean, as every civilization has it here, does not.
UPDATE Traits SET EmbarkedAllWater = 1;
INSERT INTO Traits(Type) VALUES ('TRAIT_TEST_FISHERS');
INSERT INTO Leader_Traits(LeaderType, TraitType) VALUES ('LEADER_BISMARCK', 'TRAIT_TEST_FISHERS');
INSERT INTO LaborPower_Bonuses(SourceType, Kind, Value) VALUES ('TRAIT_TEST_FISHERS', 'AT_SEA', 1), ('TECH_COMPASS', 'AT_SEA', 1);
INSERT INTO Unit_Builds(UnitType, BuildType) VALUES ('UNIT_WORKER', 'BUILD_FISHING_BOATS_NO_KILL');
