-- Army shares with rows of its own instead of Super Power's. New promotions without effects mark the kinds of units.
DELETE FROM AI_UnitShareGroup_Promotions;
DELETE FROM AI_UnitShareGroups;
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
-- Wrong rows and numbers do nothing. CustomMods.log names each of them and says why.
INSERT INTO AI_UnitShareGroups(GroupType, Domain, Weight, HardMaxPercent) VALUES
	('Nowhere', 'DOMAIN_NOWHERE', 10, NULL),
	('Too low', 'DOMAIN_LAND', -2, NULL),
	('Too high', 'DOMAIN_LAND', 10001, NULL),
	('Too many', 'DOMAIN_LAND', NULL, 101);
INSERT INTO AI_UnitShareGroup_Promotions(GroupType, PromotionType) VALUES
	('Nobody', 'PROMOTION_TEST_FOOT'),
	('Foot', 'PROMOTION_NOBODY');
