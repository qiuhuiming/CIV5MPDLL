-- Labor Power gifts from other sources than those of Super Power. Every city holds 3 laborers.
UPDATE CustomModOptions SET Value = 1 WHERE Name = 'GLOBAL_CITY_SCALES';
INSERT INTO CityScales(Type, MinPopulation) VALUES ('CITYSCALE_TEST', 1);
INSERT INTO CityScale_LaborPowerCap(CityScaleType, Cap) VALUES ('CITYSCALE_TEST', 3);
INSERT INTO Traits(Type) VALUES ('TRAIT_TEST_STEADY');
INSERT INTO Leader_Traits(LeaderType, TraitType) VALUES ('LEADER_BISMARCK', 'TRAIT_TEST_STEADY');
INSERT INTO LaborPower_Bonuses(SourceType, Kind, Value) VALUES
	('POLICY_REPUBLIC', 'ADOPTION_GIFT', 5),
	('TECH_COMPASS', 'NEW_CITY_GIFT', 2),
	('BUILDING_MONUMENT', 'NEW_CITY_GIFT', 1),
	('TRAIT_TEST_STEADY', 'REFILL_INTERVAL', 2);
-- These do nothing. CustomMods.log names each of them and says why.
INSERT INTO LaborPower_Bonuses(SourceType, Kind, Value) VALUES ('TECH_COMPASS', 'ADOPTION_GIFT', 9), ('TRAIT_TEST_STEADY', 'REFILL_INTERVAL', 0);
