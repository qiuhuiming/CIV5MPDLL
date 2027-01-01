/*	-------------------------------------------------------------------------------------------------------
	© 1991-2012 Take-Two Interactive Software and its subsidiaries.  Developed by Firaxis Games.  
	Sid Meier's Civilization V, Civ, Civilization, 2K Games, Firaxis Games, Take-Two Interactive Software 
	and their respective logos are all trademarks of Take-Two interactive Software, Inc.  
	All other marks and trademarks are the property of their respective owners.  
	All rights reserved. 
	------------------------------------------------------------------------------------------------------- */
#pragma once

#ifndef CIV5_MILITARY_AI_H
#define CIV5_MILITARY_AI_H

#include "SPWarLosses.h"
#include "SPCampaignMemory.h"
#include "SPRegroup.h"
#include "CvCivArmies.h"

struct SPMilitaryPlan;

enum DefenseState
{
    NO_DEFENSE_STATE = -1,
    DEFENSE_STATE_ENOUGH,
    DEFENSE_STATE_NEUTRAL,
    DEFENSE_STATE_NEEDED,
    DEFENSE_STATE_CRITICAL,
};

enum ArmyType
{
    NO_ARMY_TYPE = -1,
    ARMY_TYPE_LAND,
    ARMY_TYPE_NAVAL_INVASION,
};

//++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++
//  CLASS:      CvMilitaryAIStrategyXMLEntry
//!  \brief		A single entry in the AI strategy XML file
//
//!  Key Attributes:
//!  - Populated from XML\???? (not sure what path/name you want)
//!  - Array of these contained in CvAIStretegies class
//++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++
class CvMilitaryAIStrategyXMLEntry: public CvBaseInfo
{
public:
	CvMilitaryAIStrategyXMLEntry();
	virtual ~CvMilitaryAIStrategyXMLEntry();

	virtual bool CacheResults(Database::Results& kResults, CvDatabaseUtility& kUtility);

	// Accessor Functions
	int GetPlayerFlavorValue(int i) const;
	int GetCityFlavorValue(int i) const;

	int GetWeightThreshold() const;
	int GetPersonalityFlavorThresholdMod(int i) const;

	bool IsNoMinorCivs() const;
	bool IsOnlyMinorCivs() const;
	bool IsDontUpdateCityFlavors() const;
	bool RequiresCitySpecializationUpdate() const;
	bool IsNoLaborPowerTraining() const;

	int GetTechPrereq() const;
	int GetTechObsolete() const;
	int GetMinimumNumTurnsExecuted() const;
	int GetCheckTriggerTurnCount() const;
	int GetFirstTurnExecuted() const;

	AdvisorTypes GetAdvisor() const;
	const char* GetAdvisorCounselText() const;
	int GetAdvisorCounselImportance() const;

private:
	int* m_piPlayerFlavorValue;
	int* m_piCityFlavorValue;

	int m_iWeightThreshold;
	int* m_piPersonalityFlavorThresholdMod;

	bool m_bNoMinorCivs;
	bool m_bOnlyMinorCivs;
	bool m_bUpdateCitySpecializations;
	bool m_bNoLaborPowerTraining;

	int m_iTechPrereq;
	int m_iTechObsolete;
	int m_iMinimumNumTurnsExecuted;
	int m_iCheckTriggerTurnCount;
	int m_iFirstTurnExecuted;

	AdvisorTypes m_eAdvisor;
	CvString m_strAdvisorCounselText;
	int m_iAdvisorCounselImportance;
};

//++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++
//  CLASS:      CvMilitaryAIStrategyXMLEntries
//!  \brief		Game-wide information about possible AI strategies
//
//! Key Attributes:
//! - Plan is it will be contained in CvGameRules object within CvGame class
//! - Populated from XML\???? (not sure what path/name you want)
//! - Contains an array of CvAIStrategyXMLEntry from the above XML file
//! - One instance for the entire game
//! - Accessed heavily by CvPlayerAIStrategy class (which stores the AI strategy state for 1 player)
//++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++
class CvMilitaryAIStrategyXMLEntries
{
public:
	CvMilitaryAIStrategyXMLEntries(void);
	~CvMilitaryAIStrategyXMLEntries(void);

	// Accessor functions
	std::vector<CvMilitaryAIStrategyXMLEntry*>& GetMilitaryAIStrategyEntries();
	int GetNumMilitaryAIStrategies();
	_Ret_maybenull_ CvMilitaryAIStrategyXMLEntry* GetEntry(int index);

	void DeleteArray();

private:
	std::vector<CvMilitaryAIStrategyXMLEntry*> m_paAIStrategyEntries;
};

//++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++
//  STRUCT:     CvMilitaryTarget
//!  \brief		A possible operation target (and muster city) for evaluation
//++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++
struct CvMilitaryTarget
{
	CvMilitaryTarget() :
		m_pTargetCity(NULL),
		m_pMusterCity(NULL),
		m_bAttackBySea(false),
		iMusterNearbyUnitPower(0),
		iTargetNearbyUnitPower(0),
		m_iPathLength(0)
	{
	}

	CvCity* m_pTargetCity;
	CvCity* m_pMusterCity;
	int iTargetNearbyUnitPower;
	int iMusterNearbyUnitPower;
	int m_iPathLength;
	bool m_bAttackBySea;
};

//++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++
//  CLASS:      CvMilitaryAI
//!  \brief		Information about the AI military strategies of a single player
//
//!  Key Attributes:
//!  - Plan is it will be contained in CvPlayerState object within CvPlayer class
//!  - One instance for each civ (player or AI)
//!  - Accessed by any class that needs to check a civ's AI strategy state
//++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++++
enum CityAttackApproaches
{
    ATTACK_APPROACH_NONE,
    ATTACK_APPROACH_RESTRICTED,
    ATTACK_APPROACH_LIMITED,
    ATTACK_APPROACH_NEUTRAL,
    ATTACK_APPROACH_OPEN,
    ATTACK_APPROACH_UNRESTRICTED,
};

class CvMilitaryAI
{
public:
	CvMilitaryAI(void);
	~CvMilitaryAI(void);
	void Init(CvMilitaryAIStrategyXMLEntries* pAIStrategies, CvPlayer* pPlayer, CvDiplomacyAI* pDiplomacyAI);
	void Uninit();
	void Reset();
	void Read(FDataStream& kStream);
	void Write(FDataStream& kStream);

	CvPlayer* GetPlayer();
	CvMilitaryAIStrategyXMLEntries* GetMilitaryAIStrategies();

	bool IsUsingStrategy(MilitaryAIStrategyTypes eStrategy);
	void SetUsingStrategy(MilitaryAIStrategyTypes eStrategy, bool bValue);
	int GetTurnStrategyAdopted(MilitaryAIStrategyTypes eStrategy);
	void SetTurnStrategyAdopted(MilitaryAIStrategyTypes eStrategy, int iValue);

	void ResetCounters()
	{
		m_iNumLandAttacksRequested = 0;
		m_iNumNavalAttacksRequested = 0;
		m_eArmyTypeBeingBuilt =  NO_ARMY_TYPE;
	}
	void DoTurn();
	void RecordSPCombat(PlayerTypes enemy, bool lost);
	int GetSPWarPressure(PlayerTypes enemy) const;
	int GetSPRecentLosses(PlayerTypes enemy) const;
	void RecordSPCityChange(int plotIndex, bool gained, bool conquest);
	int GetSPReversals(int plotIndex) const;
	int GetSPLossAge(int plotIndex) const;
	void RecordSPRecruit(CvUnit& unit, bool paid);
	int GetSPBudgetPressure(PlayerTypes enemy) const;
	int GetSPStalemate(PlayerTypes enemy) const;
	bool ShouldSPRegroup(PlayerTypes enemy) const;
	bool IsSPRebuilding(PlayerTypes enemy) const;
	bool IsSPResuming(PlayerTypes enemy) const;
	bool IsSPTribeNear();
	/// The field armies of this civilization. Every player has the object; only an AI civilization with the new war AI on has armies in it
	CvCivArmies* GetArmies() { return &m_kArmies; }
	int GetSPFrontStretch(CvPlot* target) const;
	int GetSPBuildPercent(UnitTypes type, bool threatened, const CvCity& city) const;
#if defined(MOD_API_EXTENSIONS)
	void UseStrategy(MilitaryAIStrategyTypes eStrategy, bool bUsingStrategy);
#endif

	DefenseState GetLandDefenseState() const
	{
		return m_eLandDefenseState;
	};
	DefenseState GetNavalDefenseState() const
	{
		return m_eNavalDefenseState;
	};

	// Requests for military operations
	bool RequestSneakAttack(PlayerTypes eEnemy);
	bool RequestShowOfForce(PlayerTypes eEnemy);
	bool RequestBasicAttack(PlayerTypes eEnemy, int iNumUnitsWillingBuild);
	bool RequestPureNavalAttack(PlayerTypes eEnemy, int iNumUnitsWillingBuild);
	bool RequestCityStateAttack(PlayerTypes eEnemy);
	bool RequestPillageAttack(PlayerTypes eEnemy);
	bool RequestNukeAttack(PlayerTypes eEnemy);
	bool RequestSpecificAttack(CvMilitaryTarget kTarget, int iNumUnitsWillingToBuild);
	CvAIOperation* GetSneakAttackOperation(PlayerTypes eEnemy);
	CvAIOperation* GetShowOfForceOperation(PlayerTypes eEnemy);
	CvAIOperation* GetBasicAttackOperation(PlayerTypes eEnemy);
	CvAIOperation* GetCityStateAttackOperation(PlayerTypes eEnemy);
	CvAIOperation* GetNukeAttackOperation(PlayerTypes eEnemy);
	CvAIOperation* GetPureNavalAttackOperation(PlayerTypes eEnemy);

	// Planned sieges of barbarian cities
	static bool PlansBarbarianSieges();
	bool IsNeededAtHome(bool bUnderWay = false);
	bool UsesTribeCampaign() const;
	int TribeRecruitScore(const CvUnit& unit) const;
	bool IsAtHome(const CvUnit& kUnit) const;
	std::vector<int> GetCityGuards(bool bFieldArmy = false) const;
	CvAIOperation* GetBarbarianSiege();
	int GetNumSpareLandUnits(bool bFieldArmy = false) const;
	bool IsFreeForBarbarianSiege(const CvUnit& kUnit, const CvPlot* pMusterPlot, const std::vector<int>& viCityGuards, int iSpareLandUnits) const;
	MultiunitFormationTypes GetBarbarianSiegeFormation(const CvPlot* pMusterPlot, int* piPower = NULL, std::vector<int>* pviUnits = NULL) const;

	/// Do the land attacks of this civilization on cities of others go as field armies? Then the old operation does not start
	bool UsesWarArmies() const;
	void GetNavalRecruits(std::vector<int>& viUnits) const;

	// Emergency purchases
	bool IsSurplusWarship(UnitTypes eUnit, const CvCity* pChoosing) const;
	CvUnit* BuyEmergencyUnit(CvCity* pCity, DomainTypes eDomain, UnitAITypes eJob, UnitAITypes eSecondJob = NO_UNITAI, UnitAITypes eThirdJob = NO_UNITAI);
	CvUnit* BuyEmergencyUnit(UnitTypes eType, CvCity* pCity);
	CvUnit* BuyUnitForOperation(UnitAITypes eJob, CvCity* pCity);
	bool BuyEmergencyBuilding(CvCity* pCity);

	// Finding best cities to target
	CvMilitaryTarget FindBestAttackTarget(AIOperationTypes eAIOperationType, PlayerTypes eEnemy, int* piWinningScore = NULL);
	void ShouldAttackBySea(PlayerTypes eEnemy, CvMilitaryTarget& target);
	int ScoreTarget(CvMilitaryTarget& target, AIOperationTypes eAIOperationType);
	CityAttackApproaches EvaluateMilitaryApproaches(CvCity* pCity, bool bAttackByLand, bool bAttackBySea);
	CvCity* GetNearestCoastalCity(PlayerTypes eEnemy) const;
	CvPlot* GetCoastalPlotAdjacentToTarget(CvPlot *pTarget, CvArmyAI *pArmy) const;

	// Accessors to provide military data to other AI subsystems
	ThreatTypes GetHighestThreat();
	int GetThreatTotal() const
	{
		return m_iTotalThreatWeight;
	}
	int GetBarbarianThreatTotal();
	int GetThreatWeight(ThreatTypes eThreat);
	int GetNumberCivsAtWarWith() const;
	int GetRecommendedMilitarySize() const
	{
		return m_iRecommendedMilitarySize;
	};
	int GetMandatoryReserveSize() const
	{
		return m_iMandatoryReserveSize;
	};
	int GetLandReservesAvailable() const
	{
		return (m_iNumLandUnits - m_iNumLandUnitsInArmies - GetMandatoryReserveSize());
	};
	CvCity* GetMostThreatenedCity(int iIndex = 0); // pass in 0 for the most threatened city, 1 for the second most threatened, 2 for the third, etc.
	int GetPercentOfRecommendedMilitarySize() const;
	int GetPowerOfStrongestBuildableUnit(DomainTypes eDomain);
	bool HasAirforce() const
	{
		return m_iNumAirUnits > 0;
	};
	UnitHandle FindBestUnitToScrap(bool bLand, bool bDeficitForcedDisband, int& iScore);
	ArmyType GetArmyBeingBuilt() const
	{
		return m_eArmyTypeBeingBuilt;
	};
	UnitTypes GetUnitForArmy(CvCity* pCity) const;
	bool WillAirUnitRebase(CvUnit* pUnit) const;
#if defined(MOD_AI_SMART_V3)
	int GetMaxPossibleInterceptions(CvPlot* pCenterPlot, bool bCountPercents = false) const;
#endif
	int GetNumEnemyAirUnitsInRange(CvPlot* pCenterPlot, int iRange, bool bCountFighters, bool bCountBombers) const;
	CvPlot *GetBestAirSweepTarget(CvUnit* pFighter) const;

	int GetNumberOfTimesOpsBuildSkippedOver() const
	{
		return m_iNumberOfTimesOpsBuildSkippedOver;
	}
	void BumpNumberOfTimesOpsBuildSkippedOver()
	{
		++m_iNumberOfTimesOpsBuildSkippedOver;
	}
	void ResetNumberOfTimesOpsBuildSkippedOver()
	{
		m_iNumberOfTimesOpsBuildSkippedOver = 0;
	}

	// Public logging functions
	void LogDeclarationOfWar(PlayerTypes eOpponent);
	void LogCivilizationDestroyed();
	void LogCityCaptured(CvCity* pCity, PlayerTypes eOldOwner);
	void LogCityRazed(CvCity* pCity, PlayerTypes eOldOwner);
	void LogPeace(PlayerTypes eOpponent);
	void LogPeace(TeamTypes eOpponentTeam);
	void LogDeficitScrapUnit(UnitHandle pUnit);
	void LogMilitarySummaryMessage(const CvString& strMsg);

private:

	// Functions to process a turn
	void ResetSPMemory();
	SPWarLosses::Totals RecentSPCombat(PlayerTypes enemy) const;
	void UpdateBaseData();
	void ScanForBarbarians();
	void UpdateThreats();
	void ThreatIncrease(ThreatTypes eNewThreat, ThreatTypes eOldThreat);
	void ThreatDecrease(ThreatTypes eNewThreat, ThreatTypes eOldThreat);
	void UpdateWars();
	int UpdateDefenseState();
	void WarStateChange(PlayerTypes ePlayer, WarStateTypes eNewWarState, WarStateTypes eOldWarState);
	void UpdateMilitaryStrategies(const SPMilitaryPlan& plan);
	void UpdateSPBudget(const SPMilitaryPlan& plan);
	SPReplacementBudget::WarDemand GetSPWarDemand() const;
	void RebuildSPArmy(const SPMilitaryPlan& plan);
	void UpdateOperations(int iNavySize);
	CvAIOperation* FindWarOperation(AIOperationTypes eType);
	bool FindBarbarianSiegeForce(MultiunitFormationTypes eFormation, const CvPlot* pMusterPlot, int& iPower, std::vector<int>* pviUnits = NULL) const;
	bool CanReachBarbarianCity(const CvPlot* pMusterPlot, CvPlot* pTargetPlot);
	int GetBarbarianDefense(const CvCity& kCity) const;
	int GetBarbarianCityValue(const CvCity& kCity) const;
	void ReviewBarbarianSiege();
	// Local to one UpdateOperations. Only a completed land choice permits a raid. Any possible or unassessed attack rules it out
	struct RaidCheck
	{
		bool bLandChecked = false;
		bool bBlocked = false;
	};
	void StartBarbarianSiege(RaidCheck& kRaid);
	void StartKingHunt(const CvMilitaryTarget& kTarget, RaidCheck& kRaid);

	// Field armies against other civilizations. They know of an enemy city what the game shows a human in the same place
	typedef CvCivArmies::Target ArmyTarget;
	int GetArmyTargetWorth(const CvCity& kCity, const CvCity& kHomeCity) const;
	void FindArmyTargets(std::vector<ArmyTarget>& vTargets, bool bRaid = false) const;
	int GetNumSpareForArmy() const;
	int LandAvailableForInvasion(PlayerTypes eEnemy) const;
	void FindArmyRecruits(const CvCity& kCenter, std::vector<int>& viUnits, bool bReinforcing = false, const CvCity* pLandingTarget = NULL);
	bool IsNeededForOperation();
	bool IsArmyEnemy(PlayerTypes eEnemy) const;
	int CountFreeLandTroops(bool bOnTheMove = false) const;
	CvMilitaryTarget FindKnownHunt();
	CvMilitaryTarget FindKnownNavalTarget(PlayerTypes eEnemy, bool bFleet, int* piScore = NULL);
	bool CanReinforceSiege(const CvCivArmy& kArmy) const;
	void ReinforceSieges();
	int OfferLanding(ArmyTarget& kTarget, const CvCity& kPort, int iNavySize);
	bool StartWarArmy(RaidCheck& kRaid, int iNavySize);
	bool HandOverSneakAttack(RaidCheck& kRaid);
	void StartNavalPatrols(MilitaryAIStrategyTypes eStrategyBarbs, MilitaryAIStrategyTypes eStrategyFightAWar);
	void FindRaid();
	void MakeEmergencyPurchases();
	void MakeOffensivePurchases();
	void RequestImprovements();
	void DisbandObsoleteUnits();
	bool IsAttackReady(MultiunitFormationTypes eFormation, AIOperationTypes eOperationType) const;

	// Logging functions
	void LogStrategy(MilitaryAIStrategyTypes eStrategy, bool bValue);
	void LogWarStateChange(PlayerTypes ePlayer, WarStateTypes eNewWarState, WarStateTypes eOldWarState);
	void LogMilitaryStatus(const SPMilitaryPlan& plan);
	void LogAvailableForces();
	void LogScrapUnit(UnitHandle pUnit, bool bDeficit, bool bConquest);
	void LogAttackTargets(AIOperationTypes eAIOperationType, PlayerTypes eEnemy, CvWeightedVector<CvMilitaryTarget, SAFE_ESTIMATE_NUM_CITIES* 10, true>& weightedTargetList);
	void LogChosenTarget(AIOperationTypes eAIOperationType, PlayerTypes eEnemy, CvMilitaryTarget& target);
	CvString GetLogFileName(CvString& playerName, bool bSummary=false) const;

	CvPlayer* m_pPlayer;
	CvDiplomacyAI* m_pDiplomacyAI;
	CvMilitaryAIStrategyXMLEntries* m_pAIStrategies;
	bool* m_pabUsingStrategy;
	int* m_paiTurnStrategyAdopted;
	int* m_aiTempFlavors;

	// Archived state of threats/wars from last turn
	int* m_paeLastTurnWarState;
	int* m_paeLastTurnMilitaryThreat;
	int* m_paeLastTurnMilitaryStrength;
	int* m_paeLastTurnTargetValue;

	// Internal calculated values - must be serialized
	int m_iTotalThreatWeight;
	ArmyType m_eArmyTypeBeingBuilt;
	int m_iNumberOfTimesOpsBuildSkippedOver;

	// Data recomputed each turn (no need to serialize)
	int m_iNumLandUnits;
	int m_iNumRangedLandUnits;
	int m_iNumMobileLandUnits;
	int m_iNumMeleeLandUnits;
	int m_iNumNavalUnits;
	int m_iNumLandUnitsInArmies;
	int m_iNumNavalUnitsInArmies;
	int m_iNumAirUnits;
	int m_iNumAntiAirUnits;
	int m_iBarbarianCampCount;
	int m_iVisibleBarbarianCount;
	int m_iRecommendedMilitarySize;
	int m_iMandatoryReserveSize;
	int m_iNavyReserve = -1;
	int m_iNumLandAttacksRequested;
	int m_iNumNavalAttacksRequested;
	DefenseState m_eLandDefenseState;
	DefenseState m_eNavalDefenseState;

	// One slot for each major civilization, and the last for the tribes of barbarian kings (SPSlot)
	enum { SP_ENEMIES = MAX_MAJOR_CIVS + 1 };
	SPWarLosses m_spWarLosses[SP_ENEMIES];
	SPCampaignMemory m_spCampaign;
	SPReplacementBudget m_spBudget;
	SPCampaignProgress m_spProgress[SP_ENEMIES];
	SPRegroup::Cycle m_spCycles[SP_ENEMIES];
	// IsSPTribeNear: the answer, and the elapsed turn it was worked out in. Not saved
	bool m_bSPTribeNear;
	int m_iSPTribeNearTurn;
	CvCivArmies m_kArmies;
};

namespace MilitaryAIHelpers
{
int GetWeightThresholdModifier(MilitaryAIStrategyTypes eStrategy, CvPlayer* pPlayer);

// Functions that check triggers to see if a strategy should be adopted/continued
bool IsTestStrategy_EnoughMilitaryUnits(CvPlayer* pPlayer);
bool IsTestStrategy_EmpireDefense(CvPlayer* pPlayer);
bool IsTestStrategy_EmpireDefenseCritical(CvPlayer* pPlayer);
bool IsTestStrategy_EnoughNavalUnits(CvPlayer* pPlayer);
bool IsTestStrategy_NeedNavalUnits(CvPlayer* pPlayer);
bool IsTestStrategy_NeedNavalUnitsCritical(CvPlayer* pPlayer);
bool IsTestStrategy_WarMobilization(MilitaryAIStrategyTypes eStrategy, CvPlayer* pPlayer);
bool IsTestStrategy_AtWar(CvPlayer* pPlayer);
bool IsTestStrategy_MinorCivGeneralDefense();
bool IsTestStrategy_MinorCivThreatElevated(CvPlayer* pPlayer);
bool IsTestStrategy_MinorCivThreatCritical(CvPlayer* pPlayer);
bool IsTestStrategy_EradicateBarbarians(MilitaryAIStrategyTypes eStrategy, CvPlayer* pPlayer, int iBarbarianCampCount, int iVisibleBarbarianCount);
bool IsTestStrategy_WinningWars(CvPlayer* pPlayer);
bool IsTestStrategy_LosingWars(CvPlayer* pPlayer);
bool IsTestStrategy_EnoughRangedUnits(CvPlayer* pPlayer, int iNumRanged, int iNumMelee);
bool IsTestStrategy_NeedRangedUnits(CvPlayer* pPlayer, int iNumRanged, int iNumMelee);
bool IsTestStrategy_NeedRangedDueToEarlySneakAttack(CvPlayer* pPlayer);
bool IsTestStrategy_EnoughMobileUnits(CvPlayer* pPlayer, int iNumMobile, int iNumMelee);
bool IsTestStrategy_NeedMobileUnits(CvPlayer* pPlayer, int iNumMobile, int iNumMelee);
bool IsTestStrategy_EnoughAirUnits(CvPlayer* pPlayer, int iNumAir, int iNumMelee);
bool IsTestStrategy_NeedAirUnits(CvPlayer* pPlayer, int iNumAir, int iNumMelee);
bool IsTestStrategy_NeedANuke(CvPlayer* pPlayer);
bool IsTestStrategy_EnoughAntiAirUnits(CvPlayer* pPlayer, int iNumAA, int iNumMelee);
bool IsTestStrategy_NeedAntiAirUnits(CvPlayer* pPlayer, int iNumAA, int iNumMelee);
bool IsTestStrategy_NeedAirCarriers(CvPlayer* pPlayer);

// Functions that evaluate which operation to launch
int ComputeRecommendedNavySize(CvPlayer* pPlayer);
int NumberOfFillableSlots(CvPlayer* pPlayer, MultiunitFormationTypes formation, bool bRequiresNavalMoves=false, int* piNumberSlotsRequired=NULL, int* piNumberLandReservesUsed=NULL);
UnitAITypes FirstSlotCityCanFill(CvPlayer* pPlayer, MultiunitFormationTypes formation, bool bRequiresNavalMoves, bool bAtCoastalCity, bool bSecondaryUnit);
}

#endif //CIV5_MILITARY_AI_H