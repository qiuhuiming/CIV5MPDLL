/*	-------------------------------------------------------------------------------------------------------
	Barbarian kings and their tribes

	A camp can turn into a barbarian city, and every such city has a king of its own. The troops that it trains are his
	tribe. They follow him (CvBarbarianTribeAI), and no other barbarian does. Whoever beats the king in battle gets him
	and his city. Whoever takes the city gets the king. Without him the tribe falls apart.
	If kings keep the cities that they take (KeepsCities), the victor gets those as well, and in other games if a mod wants it.
	A king can have an army of his own (BarbarianKing_ArmyLines): lines of units, each with its share. His cities train by it.

	Part of every game whose mods fill the BarbarianKings table. Without a row in it nothing here does anything.
	------------------------------------------------------------------------------------------------------- */
#ifndef CVBARBARIANTRIBES_H
#define CVBARBARIANTRIBES_H

#pragma once

#include "CvPlot.h"
#include "CvInfos.h"
#include "CvFieldArmy.h"

//!  \brief One row of the BarbarianKings table: a king who appears at most once per game
class CvBarbarianKingEntry : public CvBaseInfo
{
public:
	virtual bool CacheResults(Database::Results& kResults, CvDatabaseUtility& kUtility);

	UnitTypes GetUnitType() const { return m_eUnit; }
	UnitClassTypes GetLineUnitClass() const { return m_eLineUnitClass; }
	const CvString& GetCityName() const { return m_strCityName; }
	int GetWeight(bool bCoastal) const { return bCoastal ? m_iSeaWeight : m_iLandWeight; }
	DomainTypes GetDomain() const;
	int GetUnitClassPercent(UnitClassTypes eClass) const;
	PromotionTypes GetPromotion() const;

private:
	UnitTypes m_eUnit = NO_UNIT;
	mutable int m_iPromotion = -2;			// GetPromotion, -2 = not looked up yet
	UnitClassTypes m_eLineUnitClass = NO_UNITCLASS;
	CvString m_strCityName;
	int m_iLandWeight = 0;
	int m_iSeaWeight = 0;
	std::vector<int> m_viUnitClassPercents;	// BarbarianKing_UnitClassWeights, empty = 100 for every class
};

class CvBarbarianTribes
{
public:
	// What a tribe is up to: its campaign is the plan of a field army (CvFieldArmy.h). The king leads it, and the cities that they go for
	// are those of civilizations and city-states
	typedef CvFieldArmy Campaign;
	typedef CvFieldArmy::Strategy Strategy;
	typedef CvFieldArmy::Phase Phase;
	// Pillaging speeds up every unit of the king's own city once
	enum TrainingBoost
	{
		TRAINING_BOOST_NONE,
		TRAINING_BOOST_USED,	// for the unit that the city is training
		TRAINING_BOOST_SAVED,	// for the next one, or for this one as soon as the tribe has room for it
	};
	// This belongs to the invasion, even when the army changes targets or goes back to gathering.
	struct Invasion
	{
		int iStallUntil = -1;
		int iBestDamage = 0;
		bool bTookTarget = false;
	};
	struct Tribe
	{
		int iKing = -1;					// row of the BarbarianKings table, and the number of the tribe (CvUnit::GetBarbarianTribe)
		int iUnitID = -1;				// the king himself
		int iCityID = -1;				// his own city
		std::vector<int> viHeld;		// cities that the tribe took and did not burn. They train troops too
		std::vector<int> viCaptured;	// cities that it has just taken (DoCaptured)
		int iBurned = 0;				// cities that it has burned
		int iPillageTurn = -1;			// last turn when pillaging brought it a free unit, or something for its cities
		TrainingBoost eTrainingBoost = TRAINING_BOOST_NONE;
		Campaign kCampaign;
		Invasion kInvasion;
	};

	static bool IsEnabled();
	static bool KeepsCities();
	static bool IsPlunderUsed();
	static std::vector<CvBarbarianKingEntry*>& GetKingInfos() { return m_vpKingInfos; }
	static void CacheCityBuildings();
	static void CacheWorldDistances();
	static void CacheArmies();
	static int FindKingInfo(uint uiHash);
	static uint GetKingHash(int iKing);

	static const std::vector<Tribe>& GetTribes() { return m_vTribes; }
	static Tribe* FindTribe(int iKing);
	static Tribe* FindTribe(const CvUnit& kUnit);
	static bool IsSeaTribe(const Tribe& kTribe) { return m_vpKingInfos[kTribe.iKing]->GetDomain() == DOMAIN_SEA; }
	static std::vector<CvCity*> GetBases(const Tribe& kTribe);
	static bool HoldsCapitalOf(const Tribe& kTribe, PlayerTypes ePlayer);
	static int GetGuards(const Tribe& kTribe, int iCityID);

	static bool IsKing(const CvUnit* pUnit);
	static UnitTypes GetKingUnit(const CvUnit& kUnit);
	static UnitTypes GetLineUnit(UnitTypes eUnit);
	static bool IsCommanded(const CvUnit* pUnit);
	static bool GainsExperience(const CvUnit& kUnit);
	static bool HasEmpireRules(PlayerTypes ePlayer);

	// What its members are better at than other barbarians
	static int GetExtraHitPoints(const CvUnit& kUnit);
	struct CombatModifiers
	{
		int iBurned = 0;	// for cities that they burned
		int iHeld = 0;		// for cities that they hold, if the king keeps his cities
		int iCapital = 0;	// for the capital of the enemy
	};
	static CombatModifiers GetCombatModifiers(const CvUnit& kUnit, PlayerTypes eEnemy);
	static int GetCombatModifier(const CvUnit& kUnit, PlayerTypes eEnemy);
	static int GetCityAttackModifier(const CvUnit& kUnit, PlayerTypes eCityOwner);
	static int GetMaxUnits();
	static bool CanCapture(const CvUnit& kUnit);

	// What a barbarian city can train next, each with its weight: land units [0] and ships [1] apart
	typedef std::vector<std::pair<UnitTypes, int> > UnitWeights;
	static void GetUnitWeights(const CvCity& kCity, UnitWeights avChoices[2]);

	// The army of a king, if a mod gives him one: lines of units from the oldest to the newest, each with its share
	struct ArmyLine
	{
		CvString strType;
		int iPercent = 0;
		bool bSea = false;
		std::vector<UnitTypes> veUnits;
	};
	struct ArmyLineStatus
	{
		const ArmyLine* pkLine = NULL;
		UnitTypes eUnit = NO_UNIT;		// the last one that barbarians know
		int iShare = 0;					// in percent, with those of the lines that count for this one at the moment
		int iUnits = 0;					// those of the tribe, with those in training
	};
	static std::vector<ArmyLineStatus> GetArmy(const Tribe& kTribe);
	static UnitTypes GetNextUnit(const CvCity& kCity);
	static bool IsArmyUnit(const CvCity& kCity, UnitTypes eUnit);

	static void BeginTurn();
	static void DoCities();
	static void DoCityProduction(CvCity* pCity);
	static bool IsTraineeWaiting(CvCity& kCity);
	static void DoCaptured(int iKing);
	static void DoSurrenders();
	static void FinishOrder();
	static bool IsSurrendering(int iCityID, PlayerTypes eNewOwner);
	static bool IsPlunderBuilding(BuildingTypes eBuilding);

	// Called when something happens to a barbarian unit or city
	static void DoUnitCreated(CvUnit* pUnit);
	static void DoUnitDeleted(const CvUnit& kUnit);
	static void DoUnitTrained(const CvCity& kCity, CvUnit* pUnit);
	static void DoPillaged(CvUnit& kUnit, ImprovementTypes eImprovement);
	static void DoCityCaptured(const CvUnit& kUnit, int iCityID, PlayerTypes eOldOwner, int iOldCityID);
	static void DoCityLost(int iCityID, PlayerTypes eNewOwner);
	static void DoKingBeaten(const CvUnit* pKing, PlayerTypes eVictor);

	// Scripts cannot delete the units of this player for the moment
	static void SetSparedPlayer(PlayerTypes ePlayer) { m_eSparedPlayer = ePlayer; }
	static bool IsSpared(const CvUnit& kUnit);

	static void Reset();
	static void Read(FDataStream& kStream, uint uiVersion);
	static void Write(FDataStream& kStream);

private:
	// A beaten king on his way to a new owner
	struct Surrender
	{
		int iKing;
		PlayerTypes eVictor;
		int iCityID;
		std::vector<int> viCities;		// the others that he held, if the victor gets them too
		int iX;
		int iY;
		int iCombat;
		int iRangedCombat;
		std::vector<std::pair<uint, int> > vPromotions;	// type hash and turns remaining, -1 for permanent
	};
	// A script may replace an old unit with its upgrade on the same tile (DoUnitCreated).
	struct DeletedUnit
	{
		UnitTypes eType = NO_UNIT;
		int iTribe = -1;
		int iUnitID = -1;
		int iPlot = -1;
		int iTurn = -1;
	};

	static int GetStrengthLevel(const Tribe& kTribe);
	static std::vector<int> GetLiving(int iKing);
	static void KeepAlive(const std::vector<int>& viUnits);
	static const Tribe* FindTribeOfCity(int iCityID);
	static bool HasAvailableKing();
	static int ChooseKing(const CvPlot* pPlot);
	static void FoundCity(CvPlot* pPlot, int iKing);
	static void AddCityBuildings(CvCity& kCity);
	static void GetUnitWeights(const CvCity& kCity, const Tribe* pTribe, UnitWeights avChoices[2]);
	static UnitTypes ChooseUnit(const CvCity& kCity, const Tribe* pTribe);
	static bool HasArmy(const Tribe& kTribe) { return kTribe.iKing < (int)m_vArmies.size() && !m_vArmies[kTribe.iKing].empty(); }
	static int FindLine(const Tribe& kTribe, UnitTypes eUnit);
	static UnitTypes ChooseSpecialUnit(const CvCity& kCity, const Tribe& kTribe);
	static UnitTypes ChooseArmyUnit(const CvCity& kCity, const Tribe& kTribe);
	static bool ReplacesOutdated(const Tribe& kTribe);
	static std::vector<int> GetOutdated(const Tribe& kTribe);
	static void ReplaceOutdated(int iKing, int iNewUnitID);
	static bool HasRoomFor(const Tribe& kTribe, const CvCity& kCity);
	static int CountTroops(int iKing, int* piShips = NULL);
	static int CountTroopsAndTrainees(const Tribe& kTribe, const CvCity& kCity);
	static void AddFreeUnit(const Tribe& kTribe);
	static void HealFromPlunder(CvUnit& kPlunderer, bool bImprovement);
	static bool AddPlunderedImprovement(const Tribe& kTribe, ImprovementTypes eImprovement);
	static void ClaimLand(const Tribe& kTribe);
	static void AddPlunderedBuilding(const Tribe& kTribe);
	static void SpeedUpTraining(Tribe& kTribe);
	static void HealTroops(const Tribe& kTribe);
	static void AddSurrender(const Tribe& kTribe, const CvUnit& kKing, PlayerTypes eVictor, int iCityID);
	static void Dissolve(size_t iTribe);
	static void AdoptTroops();

	// A map size: its number in the database, its tiles, and how far kings rise from civilizations there, or -1
	struct WorldDistance
	{
		int iWorldSize;
		int iPlots;
		int iDistance;
	};
	static int GetCivilizationDistance();

	static std::vector<CvBarbarianKingEntry*> m_vpKingInfos;
	static std::vector<BuildingTypes> m_veCityBuildings;
	static std::vector<BuildingTypes> m_vePlunderBuildings;
	static std::vector<WorldDistance> m_vWorldDistances;
	static std::vector<std::vector<ArmyLine> > m_vArmies;	// one for each king, empty = he has no army of his own
	static std::vector<bool> m_vbKingSeen;
	static std::vector<Tribe> m_vTribes;
	static std::vector<Surrender> m_vSurrenders;
	static std::vector<DeletedUnit> m_vDeletedUnits;
	static PlayerTypes m_eSparedPlayer;
	static int m_iHandedOver;			// the city that DoSurrenders gives to the victor right now
};

#endif // CVBARBARIANTRIBES_H
