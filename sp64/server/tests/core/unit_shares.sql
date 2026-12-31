-- Army shares with rows of its own instead of Super Power's. New promotions without effects mark the kinds of units.
DELETE FROM AI_UnitShareGroup_Promotions;
DELETE FROM AI_UnitShareGroups;
DELETE FROM AI_UnitShareDomains;
INSERT INTO UnitPromotions(Type, CannotBeChosen) VALUES ('PROMOTION_TEST_FOOT', 1), ('PROMOTION_TEST_HORSE', 1), ('PROMOTION_TEST_MILITIA', 1);
INSERT INTO Unit_FreePromotions(UnitType, PromotionType) VALUES
	('UNIT_SWORDSMAN', 'PROMOTION_TEST_FOOT'),
	('UNIT_SPEARMAN', 'PROMOTION_TEST_FOOT'),
	('UNIT_HORSEMAN', 'PROMOTION_TEST_HORSE'),
	('UNIT_CHARIOT_ARCHER', 'PROMOTION_TEST_HORSE'),
	('UNIT_WARRIOR', 'PROMOTION_TEST_MILITIA');
-- 60 and 40 percent
INSERT INTO AI_UnitShareGroups(GroupType, Domain, Weight, HardMaxPercent) VALUES
	('Foot', 'DOMAIN_LAND', 3, NULL),
	('Horse', 'DOMAIN_LAND', 2, NULL),
	('Militia', 'DOMAIN_LAND', NULL, 30);
INSERT INTO AI_UnitShareGroup_Promotions(GroupType, PromotionType) VALUES
	('Foot', 'PROMOTION_TEST_FOOT'),
	('Horse', 'PROMOTION_TEST_HORSE'),
	('Militia', 'PROMOTION_TEST_MILITIA');
UPDATE Defines SET Value = 20 WHERE Name = 'AI_UNIT_SHARE_RANGE_PERCENT';
-- The unique unit of every civilization is a ballista that needs oil and belongs to Horse. A city that can train it wants 50 and 50 percent.
DELETE FROM Civilization_UnitClassOverrides WHERE UnitClassType = 'UNITCLASS_CATAPULT';
INSERT INTO Civilization_UnitClassOverrides(CivilizationType, UnitClassType, UnitType) SELECT Type, 'UNITCLASS_CATAPULT', 'UNIT_ROMAN_BALLISTA' FROM Civilizations;
INSERT INTO Unit_ResourceQuantityRequirements(UnitType, ResourceType, Cost) VALUES ('UNIT_ROMAN_BALLISTA', 'RESOURCE_OIL', 1);
INSERT INTO Unit_FreePromotions(UnitType, PromotionType) VALUES ('UNIT_ROMAN_BALLISTA', 'PROMOTION_TEST_HORSE');
INSERT INTO AI_UnitShareDomains(Domain, UniqueBonus) VALUES ('DOMAIN_LAND', 1);
-- Wrong rows and numbers do nothing. CustomMods.log names each of them and says why.
INSERT INTO AI_UnitShareGroups(GroupType, Domain, Weight, HardMaxPercent) VALUES
	('Nowhere', 'DOMAIN_NOWHERE', 10, NULL),
	('Too low', 'DOMAIN_LAND', -2, NULL),
	('Too high', 'DOMAIN_LAND', 10001, NULL),
	('Too many', 'DOMAIN_LAND', NULL, 101);
INSERT INTO AI_UnitShareGroup_Promotions(GroupType, PromotionType) VALUES
	('Nobody', 'PROMOTION_TEST_FOOT'),
	('Foot', 'PROMOTION_NOBODY');
INSERT INTO AI_UnitShareDomains(Domain, UniqueBonus) VALUES
	('DOMAIN_NOWHERE', 5),
	('DOMAIN_AIR', -1),
	('DOMAIN_SEA', 10001);
