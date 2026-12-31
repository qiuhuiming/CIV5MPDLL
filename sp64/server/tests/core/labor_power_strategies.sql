-- A strategy of a mod that stops the training of Labor Power, and one that does not. Every city holds 6 laborers.
UPDATE CustomModOptions SET Value = 1 WHERE Name = 'GLOBAL_CITY_SCALES';
INSERT INTO CityScales(Type, MinPopulation) VALUES ('CITYSCALE_TEST', 1);
INSERT INTO CityScale_LaborPowerCap(CityScaleType, Cap) VALUES ('CITYSCALE_TEST', 6);
INSERT INTO LaborPower_TerrainBuilds(BuildType, OnHills, Priority) VALUES ('BUILD_FARM', 0, 10), ('BUILD_MINE', 1, 10);
UPDATE Defines SET Value = 1 WHERE Name = 'LABOR_POWER_TRAINING_COST';
-- The DLL does not know their names, so they are on as long as the event MilitaryStrategyCanActivate allows it.
INSERT INTO AIMilitaryStrategies(Type, CheckTriggerTurnCount, NoLaborPowerTraining) VALUES ('MILITARYAISTRATEGY_TEST_STOP', 1, 1);
INSERT INTO AIMilitaryStrategies(Type, CheckTriggerTurnCount) VALUES ('MILITARYAISTRATEGY_TEST_OTHER', 1);
