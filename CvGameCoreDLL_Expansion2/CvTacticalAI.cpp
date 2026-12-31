/*	-------------------------------------------------------------------------------------------------------
	© 1991-2012 Take-Two Interactive Software and its subsidiaries.  Developed by Firaxis Games.  
	Sid Meier's Civilization V, Civ, Civilization, 2K Games, Firaxis Games, Take-Two Interactive Software 
	and their respective logos are all trademarks of Take-Two interactive Software, Inc.  
	All other marks and trademarks are the property of their respective owners.  
	All rights reserved. 
	------------------------------------------------------------------------------------------------------- */
#include "CvGameCoreDLLPCH.h"
#include "CvBarbarianTribes.h"
#include "CvSiegeLog.h"
#include "FFastVector.h"
#include "CvGameCoreUtils.h"
#include "CvAStar.h"
#include "CvEconomicAI.h"
#include "CvEnumSerialization.h"
#include "CvUnitCombat.h"
#include "cvStopWatch.h"
#include "CvMilitaryAI.h"
#include "CvNationalMilitaryDispatcher.h"
#include "CvTypes.h"

#include "CvDiplomacyAI.h"
#include "CvReplayMessage.h"
#include "SPFrontline.h"
#include "SPOccupation.h"
#include "SPRecapture.h"
#include "SPCityEntry.h"
#include "SPAssaultWave.h"
#include "SPAssaultGroup.h"
#include "SPAssaultMarch.h"
#include "SPRelief.h"
#include "LintFree.h"

CvTacticalUnit::CvTacticalUnit() :
	m_iID(0)
	, m_iAttackStrength(0)
	, m_iHealthPercent(0)
	, m_iMovesToTarget(0)
	, m_iExpectedTargetDamage(0)
	, m_iExpectedSelfDamage(0)
{
}

//=====================================
// CvTacticalMoveXMLEntry
//=====================================
/// Constructor
CvTacticalMoveXMLEntry::CvTacticalMoveXMLEntry(void)
{
	m_iPriority = -1;
	m_iOffenseWeight = 0;
	m_iOffenseWeight = 0;
	m_bOperationsCanRecruit = false;
}

/// Destructor
CvTacticalMoveXMLEntry::~CvTacticalMoveXMLEntry(void)
{
}

/// Load from XML (or cache)
bool CvTacticalMoveXMLEntry::CacheResults(Database::Results& kResults, CvDatabaseUtility& kUtility)
{
	if(!CvBaseInfo::CacheResults(kResults, kUtility))
		return false;

	const char* szMoveType = kResults.GetText("Type");
	m_eMoveType = (TacticalAIMoveTypes)GC.getInfoTypeForString(szMoveType);

	m_iPriority = kResults.GetInt("Priority");

	m_iOffenseWeight = kResults.GetInt("OffenseFlavorWeight");
	m_iDefenseWeight = kResults.GetInt("DefenseFlavorWeight");

	m_bOperationsCanRecruit = kResults.GetInt("OperationsCanRecruit");
	m_bDominanceZoneMove = kResults.GetInt("DominanceZoneMove");

	return true;
}
//=====================================
// CvTacticalMoveXMLEntries
//=====================================
/// Constructor
CvTacticalMoveXMLEntries::CvTacticalMoveXMLEntries(void)
{

}

/// Destructor
CvTacticalMoveXMLEntries::~CvTacticalMoveXMLEntries(void)
{
	DeleteArray();
}

/// Returns vector of AIStrategy entries
std::vector<CvTacticalMoveXMLEntry*>& CvTacticalMoveXMLEntries::GetTacticalMoveEntries()
{
	return m_paTacticalMoveEntries;
}

/// Number of defined AIStrategies
int CvTacticalMoveXMLEntries::GetNumTacticalMoves()
{
	return m_paTacticalMoveEntries.size();
}

/// Get a specific entry
CvTacticalMoveXMLEntry* CvTacticalMoveXMLEntries::GetEntry(int index)
{
	return m_paTacticalMoveEntries[index];
}

/// Clear entries
void CvTacticalMoveXMLEntries::DeleteArray()
{
	for(std::vector<CvTacticalMoveXMLEntry*>::iterator it = m_paTacticalMoveEntries.begin(); it != m_paTacticalMoveEntries.end(); ++it)
	{
		SAFE_DELETE(*it);
	}

	m_paTacticalMoveEntries.clear();
}

//=====================================
// CvTacticalTarget
//=====================================
// Keep SP's tactical choices local to the acting major. No cached target
// survives a change of owner, peace treaty or loss of sight.
static bool UseSPTactics(CvPlayer* player)
{
	return SP_SMART_WAR_AI_ON && player->isMajorCiv() && !player->isHuman();
}

// A mission can resolve combat at once and remove the unit that carries it out.
static bool SPStillThere(CvPlayer* player, int unitID)
{
	if(!SP_SMART_WAR_AI_ON)
		return true;
	CvUnit* unit = player->getUnit(unitID);
	return unit && !unit->isDelayedDeath();
}

static bool IsSPEnemyCity(CvPlayer* player, CvTacticalTarget& target, CvPlot* plot)
{
	return plot && plot->isVisible(player->getTeam(), false) && plot->getPlotCity() &&
		plot->getOwner() == target.GetTargetPlayer() && GET_TEAM(player->getTeam()).isAtWar(plot->getTeam());
}

// Does this barbarian city (ID) belong to a king? Ask only about cities that
// we see: the list of the tribes itself tells where every king is.
static bool IsSPTribeCity(int cityID)
{
	const std::vector<CvBarbarianTribes::Tribe>& tribes = CvBarbarianTribes::GetTribes();
	for(size_t i = 0; i < tribes.size(); ++i)
		if(tribes[i].iCityID == cityID ||
			std::find(tribes[i].viHeld.begin(), tribes[i].viHeld.end(), cityID) != tribes[i].viHeld.end())
			return true;
	return false;
}

// The cities that our memory of sieges and losses is about: those of major
// civilizations and of kings. Diplomacy only knows the first.
static bool IsSPRivalCity(const CvCity& city)
{
	const PlayerTypes owner = city.getOwner();
	return owner == BARBARIAN_PLAYER ? IsSPTribeCity(city.GetID()) : owner >= 0 && owner < MAX_MAJOR_CIVS;
}

static bool CanTakeSPCity(CvUnit* unit)
{
	return unit && !unit->isDelayedDeath() && !unit->isNoCapture() && unit->getDomainType() != DOMAIN_AIR &&
		unit->canMove() && !unit->isOutOfAttacks() && unit->IsCanAttackWithMoveNow();
}

// Use the same deterministic melee estimate for the reservation and the forecast.
static int EstimateCityAssaultDamage(CvUnit* attacker, CvPlot* plot, int strength)
{
	CvCity* city = plot->getPlotCity();
	CvUnit* support = CvUnitCombat::GetFireSupportUnit(city->getOwner(), plot->getX(), plot->getY(), attacker->getX(), attacker->getY());
	const int damage = attacker->getDamage() + (support ? support->GetRangeCombatDamage(attacker, NULL, false) : 0);
	return attacker->getCombatDamage(strength, city->getStrengthValue(), damage, false, false, true);
}

// A shot from an unprepared battery is usable only if it can finish
// setting up and still act this turn.
static bool SPBatteryReady(CvUnit* unit, CvPlot* center)
{
	return unit && !unit->isDelayedDeath() && !unit->isFighting() && !unit->TurnProcessed() &&
		unit->canMove() && !unit->isOutOfAttacks() && unit->IsCanAttackRanged() &&
		(unit->canRangeStrikeAt(center->getX(), center->getY()) ||
		 (unit->canSetUpForRangedAttack(NULL) &&
		  unit->getMoves() > GC.getMOVE_DENOMINATOR() * unit->GetSetUpCostModifier() / 100 &&
		  unit->canEverRangeStrikeAt(center->getX(), center->getY())));
}

// Score each pairing with legal fire from the other units. In particular,
// letting a strong hybrid shoot may allow a weaker swordsman to take the city.
static int ChooseSPCapturer(CvPlayer* player, CvPlot* plot, const std::vector<CvTacticalUnit>& units)
{
	CvCity* city = plot->getPlotCity();
	SPVolley volley = { max(1, city->GetMaxHitPoints() - city->getDamage()), 0 };
	if(volley.needed > 1)
		for(size_t i = 0; i < units.size(); ++i)
		{
			CvUnit* unit = player->getUnit(units[i].GetID());
			if(SPBatteryReady(unit, plot))
				volley.shots += unit->GetRangeCombatDamage(NULL, city, false);
		}

	int bestID = -1, bestScore = -1;
	SPVolley::Rank bestRank = SPVolley::FIRE;
	for(size_t i = 0; i < units.size(); ++i)
	{
		CvUnit* unit = player->getUnit(units[i].GetID());
		if(!CanTakeSPCity(unit) || unit->TurnProcessed() || unit->isFighting() ||
			plotDistance(unit->getX(), unit->getY(), plot->getX(), plot->getY()) != 1 ||
			!unit->canMoveInto(*plot, CvUnit::MOVEFLAG_ATTACK))
			continue;
		const int strength = unit->GetMaxAttackStrength(NULL, plot, NULL);
		const int ownShot = volley.needed > 1 && SPBatteryReady(unit, plot) ? unit->GetRangeCombatDamage(NULL, city, false) : 0;
		const int retaliation = unit->getCombatDamage(city->getStrengthValue(), strength, city->getDamage(), false, true, false);
		const SPVolley::Rank rank = volley.Evaluate(EstimateCityAssaultDamage(unit, plot, strength),
			ownShot, unit->GetCurrHitPoints() > retaliation, unit->IsCanAttackRanged());
		const int score = strength * unit->GetCurrHitPoints() / max(1, unit->GetMaxHitPoints());
		if(rank > bestRank || (rank != SPVolley::FIRE && rank == bestRank && score > bestScore))
		{
			bestRank = rank;
			bestScore = score;
			bestID = unit->GetID();
		}
	}
	return bestID;
}

/// Still a living target?
bool CvTacticalTarget::IsTargetStillAlive(PlayerTypes m_eAttackingPlayer)
{
	bool bRtnValue = false;

	AITacticalTargetType eType = GetTargetType();
	if(eType == AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT ||
	        eType == AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT ||
	        eType == AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT)
	{
		CvUnit* pUnit;
		CvPlot* pPlot;
		pPlot = GC.getMap().plot(m_iTargetX, m_iTargetY);
		pUnit = pPlot->getVisibleEnemyDefender(m_eAttackingPlayer);
		if(pUnit != NULL && !pUnit->isDelayedDeath())
		{
			bRtnValue = true;
		}
	}
	else if(eType == AI_TACTICAL_TARGET_CITY)
	{
		CvCity* pCity;
		CvPlot* pPlot;
		pPlot = GC.getMap().plot(m_iTargetX, m_iTargetY);
		pCity = pPlot->getPlotCity();
		CvPlayer& player = GET_PLAYER(m_eAttackingPlayer);
		if(UseSPTactics(&player))
			return IsSPEnemyCity(&player, *this, pPlot);
		if(pCity != NULL && pCity->getOwner() == GetTargetPlayer())
		{
			bRtnValue = true;
		}
	}
	return bRtnValue;
}

/// This target make sense for this domain of unit/zone?
bool CvTacticalTarget::IsTargetValidInThisDomain(DomainTypes eDomain)
{
	bool bRtnValue = false;

	switch(GetTargetType())
	{
	case AI_TACTICAL_TARGET_DEFENSIVE_BASTION:
	case AI_TACTICAL_TARGET_BARBARIAN_CAMP:
	case AI_TACTICAL_TARGET_IMPROVEMENT:
	case AI_TACTICAL_TARGET_IMPROVEMENT_TO_DEFEND:
	case AI_TACTICAL_TARGET_ANCIENT_RUINS:
	case AI_TACTICAL_TARGET_TRADE_UNIT_LAND:
	case AI_TACTICAL_TARGET_TRADE_UNIT_LAND_PLOT:
	case AI_TACTICAL_TARGET_CITADEL:
	case AI_TACTICAL_TARGET_IMPROVEMENT_RESOURCE:
		bRtnValue = (eDomain == DOMAIN_LAND);
		break;

	case AI_TACTICAL_TARGET_BLOCKADE_RESOURCE_POINT:
	case AI_TACTICAL_TARGET_BOMBARDMENT_ZONE:
	case AI_TACTICAL_TARGET_EMBARKED_CIVILIAN:
	case AI_TACTICAL_TARGET_EMBARKED_MILITARY_UNIT:
	case AI_TACTICAL_TARGET_TRADE_UNIT_SEA:
	case AI_TACTICAL_TARGET_TRADE_UNIT_SEA_PLOT:
		bRtnValue = (eDomain == DOMAIN_SEA);
		break;

	case AI_TACTICAL_TARGET_CITY:
	case AI_TACTICAL_TARGET_CITY_TO_DEFEND:
	case AI_TACTICAL_TARGET_LOW_PRIORITY_CIVILIAN:
	case AI_TACTICAL_TARGET_MEDIUM_PRIORITY_CIVILIAN:
	case AI_TACTICAL_TARGET_HIGH_PRIORITY_CIVILIAN:
	case AI_TACTICAL_TARGET_VERY_HIGH_PRIORITY_CIVILIAN:
	case AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT:
	case AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT:
	case AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT:
		bRtnValue = true;
		break;
	}

	return bRtnValue;
}

FDataStream& operator<<(FDataStream& saveTo, const CvTemporaryZone& readFrom)
{
	uint uiVersion = 1;
	saveTo << uiVersion;
	MOD_SERIALIZE_INIT_WRITE(saveTo);

	saveTo << (int)readFrom.GetTargetType();
	saveTo << readFrom.GetLastTurn();
	saveTo << readFrom.GetX();
	saveTo << readFrom.GetY();
	saveTo << (int)readFrom.IsNavalInvasion();
	return saveTo;
}

FDataStream& operator>>(FDataStream& loadFrom, CvTemporaryZone& writeTo)
{
	uint uiVersion;
	loadFrom >> uiVersion;
	MOD_SERIALIZE_INIT_READ(loadFrom);

	int iTemp;
	loadFrom >> iTemp;
	writeTo.SetTargetType((AITacticalTargetType)iTemp);
	loadFrom >> iTemp;
	writeTo.SetLastTurn(iTemp);
	loadFrom >> iTemp;
	writeTo.SetX(iTemp);
	loadFrom >> iTemp;
	writeTo.SetY(iTemp);
	loadFrom >> iTemp;
	writeTo.SetNavalInvasion(iTemp != 0);
	return loadFrom;
}

//=====================================
// CvTacticalAI
//=====================================

/// Constructor
CvTacticalAI::CvTacticalAI(void)
{
	m_iCurrentZoneIndex = -1;
}

/// Destructor
CvTacticalAI::~CvTacticalAI(void)
{
	Uninit();
}

/// Initialize
void CvTacticalAI::Init(CvPlayer* pPlayer)
{
	// Store off the pointer to the objects we need elsewhere in the game engine
	m_pPlayer = pPlayer;

	Reset();

	m_pMap = GC.getGame().GetTacticalAnalysisMap();

	// Initialize AI constants from XML
	m_iRecruitRange = GC.getAI_TACTICAL_RECRUIT_RANGE();
	m_iLandBarbarianRange = GC.getGame().getHandicapInfo().getBarbarianLandTargetRange();
	m_iSeaBarbarianRange = GC.getGame().getHandicapInfo().getBarbarianSeaTargetRange();
	m_iRepositionRange = GC.getAI_TACTICAL_REPOSITION_RANGE();
	m_iDeployRadius = GC.getAI_OPERATIONAL_CITY_ATTACK_DEPLOY_RANGE();
	m_iRandomRange = GC.getAI_TACTICAL_MOVE_PRIORITY_RANDOMNESS();
	m_fFlavorDampening = GC.getAI_TACTICAL_FLAVOR_DAMPENING_FOR_MOVE_PRIORITIZATION();

	// cache TypeInfos rather than doing a hash map look up of the string every time it is being used
	m_CachedInfoTypes[eTACTICAL_UNASSIGNED] = GC.getInfoTypeForString("TACTICAL_UNASSIGNED");
	m_CachedInfoTypes[eTACTICAL_POSTURE_SIT_AND_BOMBARD] = GC.getInfoTypeForString("TACTICAL_POSTURE_SIT_AND_BOMBARD");
	m_CachedInfoTypes[eTACTICAL_POSTURE_ATTRIT_FROM_RANGE] = GC.getInfoTypeForString("TACTICAL_POSTURE_ATTRIT_FROM_RANGE");
	m_CachedInfoTypes[eTACTICAL_POSTURE_EXPLOIT_FLANKS] = GC.getInfoTypeForString("TACTICAL_POSTURE_EXPLOIT_FLANKS");
	m_CachedInfoTypes[eTACTICAL_POSTURE_STEAMROLL] = GC.getInfoTypeForString("TACTICAL_POSTURE_STEAMROLL");
	m_CachedInfoTypes[eTACTICAL_POSTURE_SURGICAL_CITY_STRIKE] = GC.getInfoTypeForString("TACTICAL_POSTURE_SURGICAL_CITY_STRIKE");
	m_CachedInfoTypes[eTACTICAL_POSTURE_COUNTERATTACK] = GC.getInfoTypeForString("TACTICAL_POSTURE_COUNTERATTACK");
	m_CachedInfoTypes[eTACTICAL_MOVE_NONCOMBATANTS_TO_SAFETY] = GC.getInfoTypeForString("TACTICAL_MOVE_NONCOMBATANTS_TO_SAFETY");
	m_CachedInfoTypes[eTACTICAL_CAPTURE_CITY] = GC.getInfoTypeForString("TACTICAL_CAPTURE_CITY");
	m_CachedInfoTypes[eTACTICAL_DAMAGE_CITY] = GC.getInfoTypeForString("TACTICAL_DAMAGE_CITY");
	m_CachedInfoTypes[eTACTICAL_DESTROY_HIGH_UNIT] = GC.getInfoTypeForString("TACTICAL_DESTROY_HIGH_UNIT");
	m_CachedInfoTypes[eTACTICAL_DESTROY_MEDIUM_UNIT] = GC.getInfoTypeForString("TACTICAL_DESTROY_MEDIUM_UNIT");
	m_CachedInfoTypes[eTACTICAL_DESTROY_LOW_UNIT] = GC.getInfoTypeForString("TACTICAL_DESTROY_LOW_UNIT");
	m_CachedInfoTypes[eTACTICAL_TO_SAFETY] = GC.getInfoTypeForString("TACTICAL_TO_SAFETY");
	m_CachedInfoTypes[eTACTICAL_ATTRIT_HIGH_UNIT] = GC.getInfoTypeForString("TACTICAL_ATTRIT_HIGH_UNIT");
	m_CachedInfoTypes[eTACTICAL_ATTRIT_MEDIUM_UNIT] = GC.getInfoTypeForString("TACTICAL_ATTRIT_MEDIUM_UNIT");
	m_CachedInfoTypes[eTACTICAL_ATTRIT_LOW_UNIT] = GC.getInfoTypeForString("TACTICAL_ATTRIT_LOW_UNIT");
	m_CachedInfoTypes[eTACTICAL_REPOSITION] = GC.getInfoTypeForString("TACTICAL_REPOSITION");
	m_CachedInfoTypes[eTACTICAL_BARBARIAN_CAMP] = GC.getInfoTypeForString("TACTICAL_BARBARIAN_CAMP");
	m_CachedInfoTypes[eTACTICAL_PILLAGE] = GC.getInfoTypeForString("TACTICAL_PILLAGE");
	m_CachedInfoTypes[eTACTICAL_ATTACK_VERY_HIGH_PRIORITY_CIVILIAN] = GC.getInfoTypeForString("TACTICAL_ATTACK_VERY_HIGH_PRIORITY_CIVILIAN");
	m_CachedInfoTypes[eTACTICAL_ATTACK_HIGH_PRIORITY_CIVILIAN] = GC.getInfoTypeForString("TACTICAL_ATTACK_HIGH_PRIORITY_CIVILIAN");
	m_CachedInfoTypes[eTACTICAL_ATTACK_MEDIUM_PRIORITY_CIVILIAN] = GC.getInfoTypeForString("TACTICAL_ATTACK_MEDIUM_PRIORITY_CIVILIAN");
	m_CachedInfoTypes[eTACTICAL_ATTACK_LOW_PRIORITY_CIVILIAN] = GC.getInfoTypeForString("TACTICAL_ATTACK_LOW_PRIORITY_CIVILIAN");
	m_CachedInfoTypes[eTACTICAL_SAFE_BOMBARDS] = GC.getInfoTypeForString("TACTICAL_SAFE_BOMBARDS");
	m_CachedInfoTypes[eTACTICAL_HEAL] = GC.getInfoTypeForString("TACTICAL_HEAL");
	m_CachedInfoTypes[eTACTICAL_ANCIENT_RUINS] = GC.getInfoTypeForString("TACTICAL_ANCIENT_RUINS");
	m_CachedInfoTypes[eTACTICAL_GARRISON_TO_ALLOW_BOMBARD] = GC.getInfoTypeForString("TACTICAL_GARRISON_TO_ALLOW_BOMBARD");
	m_CachedInfoTypes[eTACTICAL_GARRISON_ALREADY_THERE] = GC.getInfoTypeForString("TACTICAL_GARRISON_ALREADY_THERE");
	m_CachedInfoTypes[eTACTICAL_BASTION_ALREADY_THERE] = GC.getInfoTypeForString("TACTICAL_BASTION_ALREADY_THERE");
	m_CachedInfoTypes[eTACTICAL_GUARD_IMPROVEMENT_ALREADY_THERE] = GC.getInfoTypeForString("TACTICAL_GUARD_IMPROVEMENT_ALREADY_THERE");
	m_CachedInfoTypes[eTACTICAL_GARRISON_1_TURN] = GC.getInfoTypeForString("TACTICAL_GARRISON_1_TURN");
	m_CachedInfoTypes[eTACTICAL_BASTION_1_TURN] = GC.getInfoTypeForString("TACTICAL_BASTION_1_TURN");
	m_CachedInfoTypes[eTACTICAL_GUARD_IMPROVEMENT_1_TURN] = GC.getInfoTypeForString("TACTICAL_GUARD_IMPROVEMENT_1_TURN");
	m_CachedInfoTypes[eTACTICAL_AIR_INTERCEPT] = GC.getInfoTypeForString("TACTICAL_AIR_INTERCEPT");
	m_CachedInfoTypes[eTACTICAL_AIR_SWEEP] = GC.getInfoTypeForString("TACTICAL_AIR_SWEEP");
	m_CachedInfoTypes[eTACTICAL_POSTURE_HEDGEHOG] = GC.getInfoTypeForString("TACTICAL_POSTURE_HEDGEHOG");
	m_CachedInfoTypes[eTACTICAL_POSTURE_WITHDRAW] = GC.getInfoTypeForString("TACTICAL_POSTURE_WITHDRAW");
	m_CachedInfoTypes[eTACTICAL_POSTURE_SHORE_BOMBARDMENT] = GC.getInfoTypeForString("TACTICAL_POSTURE_SHORE_BOMBARDMENT");
	m_CachedInfoTypes[eTACTICAL_CLOSE_ON_TARGET] = GC.getInfoTypeForString("TACTICAL_CLOSE_ON_TARGET");
	m_CachedInfoTypes[eTACTICAL_MOVE_OPERATIONS] = GC.getInfoTypeForString("TACTICAL_MOVE_OPERATIONS");
	m_CachedInfoTypes[eTACTICAL_EMERGENCY_PURCHASES] = GC.getInfoTypeForString("TACTICAL_EMERGENCY_PURCHASES");
	m_CachedInfoTypes[eTACTICAL_ESCORT_EMBARKED_UNIT] = GC.getInfoTypeForString("TACTICAL_ESCORT_EMBARKED_UNIT");
	m_CachedInfoTypes[eTACTICAL_PLUNDER_TRADE_UNIT] = GC.getInfoTypeForString("TACTICAL_PLUNDER_TRADE_UNIT");
	m_CachedInfoTypes[eTACTICAL_PARK_ON_TRADE_ROUTE] = GC.getInfoTypeForString("TACTICAL_PARK_ON_TRADE_ROUTE");
	m_CachedInfoTypes[eTACTICAL_DEFENSIVE_AIRLIFT] = GC.getInfoTypeForString("TACTICAL_DEFENSIVE_AIRLIFT");
	m_CachedInfoTypes[eTACTICAL_PILLAGE_CITADEL] = GC.getInfoTypeForString("TACTICAL_PILLAGE_CITADEL");
	m_CachedInfoTypes[eTACTICAL_PILLAGE_RESOURCE] = GC.getInfoTypeForString("TACTICAL_PILLAGE_RESOURCE");
	m_CachedInfoTypes[eTACTICAL_PILLAGE_CITADEL_NEXT_TURN] = GC.getInfoTypeForString("TACTICAL_PILLAGE_CITADEL_NEXT_TURN");
	m_CachedInfoTypes[eTACTICAL_PILLAGE_RESOURCE_NEXT_TURN] = GC.getInfoTypeForString("TACTICAL_PILLAGE_RESOURCE_NEXT_TURN");
	m_CachedInfoTypes[eTACTICAL_PILLAGE_NEXT_TURN] = GC.getInfoTypeForString("TACTICAL_PILLAGE_NEXT_TURN");
	m_CachedInfoTypes[eMUPOSITION_CIVILIAN_SUPPORT] = GC.getInfoTypeForString("MUPOSITION_CIVILIAN_SUPPORT");
	m_CachedInfoTypes[eMUPOSITION_NAVAL_ESCORT] = GC.getInfoTypeForString("MUPOSITION_NAVAL_ESCORT");
	m_CachedInfoTypes[eMUPOSITION_BOMBARD] = GC.getInfoTypeForString("MUPOSITION_BOMBARD");
	m_CachedInfoTypes[eMUPOSITION_FRONT_LINE] = GC.getInfoTypeForString("MUPOSITION_FRONT_LINE");

}

/// Deallocate memory created in initialize
void CvTacticalAI::Uninit()
{
}

/// Reset variables
void CvTacticalAI::Reset()
{
	m_SPSieges.Clear();
	m_SPMuster.Clear();
	m_MovePriorityTurn = -1;
	m_pMap = NULL;
}

/// Serialization read
void CvTacticalAI::Read(FDataStream& kStream)
{
	// Version number to maintain backwards compatibility
	uint uiVersion;
	kStream >> uiVersion;
	MOD_SERIALIZE_INIT_READ(kStream);

	int phony = 0;
	kStream >> phony;
	kStream >> m_TempZones;
	m_SPSieges.Clear();
	if(uiVersion >= 2)
	{
		for(int i = 0; i < SPSiegeHistory::CAPACITY; ++i)
		{
			SPSiegeRecord& r = m_SPSieges.sites[i];
			kStream >> r.plot >> r.owner >> r.acquired >> r.lastAttack >> r.beforeHP;
			kStream >> r.melee >> r.checked >> r.stalls >> r.pause;
		}
	}
	m_SPMuster.Clear();
	if(uiVersion >= 3)
	{
		kStream >> m_SPMuster.plot >> m_SPMuster.enemy >> m_SPMuster.acquired >> m_SPMuster.treaty >> m_SPMuster.turn;
		kStream >> m_SPMuster.line >> m_SPMuster.battery >> m_SPMuster.escort;
	}
	if(uiVersion >= 4)
	{
		for(int i = 0; i < SPSiegeHistory::CAPACITY; ++i)
			kStream >> m_SPSieges.sites[i].advanced;
	}

	// Saved with the new war AI on, loaded with it off: forget its memory.
	if(!SP_SMART_WAR_AI_ON)
	{
		m_SPSieges.Clear();
		m_SPMuster.Clear();
	}
}

/// Serialization write
void CvTacticalAI::Write(FDataStream& kStream)
{
	// Version 2 appends the siege history of the new war AI, version 3 its assault assignments,
	// version 4 the settled progress of its sieges.
	// With it off the save stays at version 1.
	uint uiVersion = SP_SMART_WAR_AI_ON ? 4 : 1;
	kStream << uiVersion;
	MOD_SERIALIZE_INIT_WRITE(kStream);
	int phony = 0;
	kStream << phony;
	kStream << m_TempZones;
	if(uiVersion < 2)
		return;

	for(int i = 0; i < SPSiegeHistory::CAPACITY; ++i)
	{
		const SPSiegeRecord& r = m_SPSieges.sites[i];
		kStream << r.plot << r.owner << r.acquired << r.lastAttack << r.beforeHP;
		kStream << r.melee << r.checked << r.stalls << r.pause;
	}
	kStream << m_SPMuster.plot << m_SPMuster.enemy << m_SPMuster.acquired << m_SPMuster.treaty << m_SPMuster.turn;
	kStream << m_SPMuster.line << m_SPMuster.battery << m_SPMuster.escort;
	for(int i = 0; i < SPSiegeHistory::CAPACITY; ++i)
		kStream << m_SPSieges.sites[i].advanced;
}

/// Mark all the units that will be under tactical AI control this turn
void CvTacticalAI::CommandeerUnits()
{
	UnitHandle pLoopUnit;
	int iLoop;

	m_CurrentTurnUnits.clear();

	// Loop through our units
	for(pLoopUnit = m_pPlayer->firstUnit(&iLoop); pLoopUnit; pLoopUnit = m_pPlayer->nextUnit(&iLoop))
	{
		// Never want immobile/dead units, explorers, ones that have already moved or automated human units
#if defined(MOD_AI_SMART_V3)
		bool bInnerNotNeeded = MOD_AI_SMART_V3 ? ((pLoopUnit->AI_getUnitAIType() == UNITAI_EXPLORE || pLoopUnit->AI_getUnitAIType() == UNITAI_EXPLORE_SEA) && pLoopUnit->getArmyID() == FFreeList::INVALID_INDEX) : pLoopUnit->AI_getUnitAIType() == UNITAI_EXPLORE;
		bool bNotNeeded = pLoopUnit->TurnProcessed() || pLoopUnit->isDelayedDeath() || pLoopUnit->AI_getUnitAIType() == UNITAI_UNKNOWN || bInnerNotNeeded || !pLoopUnit->canMove() || pLoopUnit->isHuman();
		if(bNotNeeded)
#else
		if(pLoopUnit->TurnProcessed() || pLoopUnit->isDelayedDeath() || pLoopUnit->AI_getUnitAIType() == UNITAI_UNKNOWN ||  pLoopUnit->AI_getUnitAIType() == UNITAI_EXPLORE || !pLoopUnit->canMove() || pLoopUnit->isHuman())
#endif
		{
			continue;
		}

		// Barbarian tribes get their orders in CvBarbarianTribeAI
		else if(CvBarbarianTribes::IsCommanded(pLoopUnit.pointer()))
		{
			continue;
		}

		// The field armies of a civilization get theirs in CvCivArmies
		else if(CvCivArmies::IsCommanded(*pLoopUnit))
		{
			continue;
		}

		// We want ALL the barbarians and air units (that are combat ready)
		else if(pLoopUnit->isBarbarian() || (pLoopUnit->getDomainType() == DOMAIN_AIR && pLoopUnit->getDamage() < (pLoopUnit->GetMaxHitPoints() -50) && !m_pPlayer->GetMilitaryAI()->WillAirUnitRebase(pLoopUnit.pointer())))
		{
			pLoopUnit->setTacticalMove((TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_UNASSIGNED]);
			m_CurrentTurnUnits.push_back(pLoopUnit->GetID());
		}

		// Now down to land and sea units ... in these groups our unit must have a base combat strength ... or be a great general
		else if(!pLoopUnit->IsCombatUnit() && !pLoopUnit->IsGreatGeneral())
		{
			continue;
		}

		else
		{
			// Is this one in an operation we can't interrupt?
			int iArmyID = pLoopUnit->getArmyID();
			const CvArmyAI* army = m_pPlayer->getArmyAI(iArmyID);
			if(iArmyID != FFreeList::INVALID_INDEX && NULL != army && !army->CanTacticalAIInterruptUnit(pLoopUnit->GetID()))
			{
				pLoopUnit->setTacticalMove(NO_TACTICAL_MOVE);
			}

			else
			{
				// Non-zero danger value, near enemy, or deploying out of an operation?
				int iDanger = m_pPlayer->GetPlotDanger(*(pLoopUnit->plot()));
				if(iDanger > 0 || NearVisibleEnemy(pLoopUnit, m_iRecruitRange) ||
				        pLoopUnit->GetDeployFromOperationTurn() + GC.getAI_TACTICAL_MAP_TEMP_ZONE_TURNS() >= GC.getGame().getGameTurn())
				{
					pLoopUnit->setTacticalMove((TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_UNASSIGNED]);
					m_CurrentTurnUnits.push_back(pLoopUnit->GetID());
				}
				else if (pLoopUnit->canParadrop(pLoopUnit->plot(),false))
				{
					pLoopUnit->setTacticalMove((TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_UNASSIGNED]);
					m_CurrentTurnUnits.push_back(pLoopUnit->GetID());
				}
			}
		}
	}
}

namespace
{
struct SPFront
{
	SPFrontline pressure;
	SPOccupation occupation;
	int ready; // Healthy second-ring defenders able to advance now.
	CvPlot* threat;
	int threatScore;
};

bool SPRecentCity(CvCity* city)
{
	return city->getPreviousOwner() != NO_PLAYER && city->getPreviousOwner() != city->getOwner() &&
		SPFrontline::Recent(GC.getGame().getGameTurn(), city->getGameTurnAcquired());
}

int SPDistance(CvPlot* a, CvPlot* b)
{
	return plotDistance(a->getX(), a->getY(), b->getX(), b->getY());
}

CvUnit* SPVisibleEnemy(CvPlayer* player, CvPlot* plot)
{
	if(!plot || !plot->isVisible(player->getTeam(), false))
		return NULL;
	CvUnit* enemy = plot->getVisibleEnemyDefender(player->GetID());
	if(!enemy || enemy->isDelayedDeath() || enemy->isEmbarked() || enemy->getDomainType() == DOMAIN_AIR ||
		!GET_TEAM(player->getTeam()).isAtWar(enemy->getTeam()))
		return NULL;
	return enemy;
}

// Of the barbarians only the troops of a king can take a city.
bool SPCannotTakeCities(const CvUnit& unit)
{
	return unit.isBarbarian() && !CvBarbarianTribes::CanCapture(unit);
}

// The count of wars leaves out the barbarians, and a king near our cities is
// an enemy even at peace with everybody else.
bool SPAtWar(CvPlayer* player)
{
	return GET_TEAM(player->getTeam()).getAtWarCount(false) > 0 || player->GetMilitaryAI()->IsSPTribeNear();
}

// A second-ring attacker needs an open approach. Its moves this turn and
// permission to attack its own city say nothing about its next turn.
bool SPHasApproach(CvPlayer* player, CvUnit* enemy, CvPlot* city)
{
	if(enemy->baseMoves() < 2)
		return false;
	for(int dir = 0; dir < NUM_DIRECTION_TYPES; ++dir)
	{
		CvPlot* gap = plotDirection(city->getX(), city->getY(), (DirectionTypes)dir);
		if(gap && gap->isVisible(player->getTeam(), false) && SPDistance(gap, enemy->plot()) == 1 &&
			!gap->isImpassable() && !gap->isMountain() && gap->isValidDomainForAction(*enemy) &&
			!gap->getNumDefenders(player->GetID()))
			return true;
	}
	return false;
}

void SPCountThreat(SPFront& front, CvCity* city, CvPlot* plot, CvUnit* enemy, bool melee, bool close)
{
	// Approximate one strike using visible base strength and current health.
	// The defender's buildings and garrison may change during conquest.
	const int strength = melee ? enemy->GetBaseCombatStrength() : enemy->GetBaseRangedCombatStrength();
	const int hit = enemy->getCombatDamage(max(1, strength * 100), max(1, city->getStrengthValue()),
		enemy->getDamage(), false, false, true);
	front.pressure.damage += hit;
	const int score = (melee ? 400 : 0) + (close ? 150 : 0) + min(100, hit) +
		100 * enemy->getDamage() / max(1, enemy->GetMaxHitPoints());
	if(!plot->isCity() && score > front.threatScore)
	{
		front.threatScore = score;
		front.threat = plot;
	}
}

// Estimate a next-turn approach without using the enemy pathfinder or
// treating the still-friendly target city as an illegal destination.
// Only follow strictly closer visible tiles. At radius five this visits
// at most 30 edges on a normal hex grid. Ignore ZOC, so this is a risk
// estimate, never authorization to issue a movement or attack mission.
bool SPReachCityEdge(CvPlayer* observer, CvUnit* unit, CvPlot* from, CvPlot* center, int distance, int moves)
{
	if(distance == 1)
		return moves > 0 && (unit->getDomainType() != DOMAIN_SEA || from->isWater());
	for(int dir = 0; dir < NUM_DIRECTION_TYPES; ++dir)
	{
		CvPlot* next = plotDirection(from->getX(), from->getY(), (DirectionTypes)dir);
		if(!next || SPDistance(next, center) != distance - 1 || !next->isVisible(observer->getTeam(), false) ||
			next->isCity() || !next->isValidDomainForAction(*unit) || !unit->canEnterTerrain(*next) ||
			!unit->canEnterTerritory(next->getTeam(), false, false, false, next->getOwner()))
			continue;
		if(unit->getOwner() == observer->GetID() ? next->isVisibleEnemyUnit(observer->GetID()) :
			next->getNumDefenders(observer->GetID()) > 0)
			continue;
		const int cost = next->MovementCostNoZOC(unit, from, moves);
		if(cost < moves && SPReachCityEdge(observer, unit, next, center, distance - 1, moves - cost))
			return true;
	}
	return false;
}

// Inspect every visible combatant in a stack. An artillery unit on top
// must not hide a tank or a melee ship. Only the owner of the unit taking
// the city can supply a relief garrison.
void SPInspectApproach(SPFront& front, CvPlayer* player, CvCity* city, CvPlot* plot, int distance, int occupier)
{
	bool covered = false;
	bool land = false;
	bool reserve = false;
	bool ready = false;
	CvPlot* center = city->plot();
	for(int i = 0; i < plot->getNumUnits(); ++i)
	{
		CvUnit* unit = plot->getUnitByIndex(i);
		if(!unit || unit->isInvisible(player->getTeam(), false) || unit->isDelayedDeath() ||
			unit->isCargo() || unit->isEmbarked() ||
			(unit->getDomainType() != DOMAIN_LAND && unit->getDomainType() != DOMAIN_SEA))
			continue;
		const bool ship = unit->getDomainType() == DOMAIN_SEA;
		if(unit->getOwner() == player->GetID())
		{
			if(distance > 2 || unit->GetID() == occupier || !unit->IsCanDefend() || plot->isCity() ||
				unit->GetCurrHitPoints() * 2 < unit->GetMaxHitPoints())
				continue;
			if(distance == 1)
			{
				covered = true;
				land = land || !ship;
			}
			else if(!ship && !ready && !unit->isFighting() && unit->getArmyID() == FFreeList::INVALID_INDEX &&
				!CvCivArmies::IsCommanded(*unit) && unit->GetCurrHitPoints() * 3 >= unit->GetMaxHitPoints() * 2 &&
				SPReachCityEdge(player, unit, plot, center, distance, unit->maxMoves()))
			{
				reserve = true;
				ready = !unit->TurnProcessed() && unit->ReadyToMove() && unit->AI_getUnitAIType() != UNITAI_EXPLORE &&
					SPReachCityEdge(player, unit, plot, center, distance, unit->getMoves());
			}
			continue;
		}

		// Of the barbarians only a king's troops besiege a city, those too that
		// can only shoot at it.
		if((unit->isBarbarian() && !CvBarbarianTribes::FindTribe(*unit)) || !GET_TEAM(player->getTeam()).isAtWar(unit->getTeam()))
			continue;
		const bool melee = !unit->isNoCapture() && unit->IsCanAttackWithMove() &&
			(!ship || center->isCoastalLand()) &&
			SPReachCityEdge(player, unit, plot, center, distance, unit->maxMoves());
		if(!melee && !(unit->IsCanAttackRanged() && distance <= unit->GetRange() &&
			unit->canEverRangeStrikeAt(city->getX(), city->getY())))
			continue;
		if(!melee)
			++front.pressure.fire;
		else if(distance == 1)
			++front.pressure.adjacent;
		else
		{
			++front.pressure.approaching;
			if(distance > 2)
				++front.occupation.mobile;
		}
		SPCountThreat(front, city, plot, unit, melee, distance == 1);
	}
	// One screen position per hex, even if the plot allows stacking.
	if(covered)
		++front.pressure.cover;
	if(land)
		++front.occupation.landCover;
	if(reserve)
		++front.occupation.relief;
	if(ready)
		++front.ready;
}

SPFront SPInspectFront(CvPlayer* player, CvCity* city, int occupierID)
{
	SPFront front = {};
	CvPlot* center = city->plot();
	// Wider scan for vulnerable objectives and recent occupations only.
	const bool watch = SPRecentCity(city) || player->GetMilitaryAI()->GetSPReversals(center->GetPlotIndex()) ||
		(city->getOwner() != player->GetID() && (occupierID != -1 || city->getDamage() * 2 >= city->GetMaxHitPoints()));
	const int radius = watch ? SPOccupation::RADIUS : 2;
	for(int dx = -radius; dx <= radius; ++dx)
	{
		for(int dy = -radius; dy <= radius; ++dy)
		{
			CvPlot* plot = plotXYWithRangeCheck(city->getX(), city->getY(), dx, dy, radius);
			if(!plot || plot == center || !plot->isVisible(player->getTeam(), false))
				continue;
			if(watch)
			{
				if(plot->getNumUnits())
					SPInspectApproach(front, player, city, plot, SPDistance(center, plot), occupierID);
				continue;
			}
			const bool close = SPDistance(center, plot) == 1;
			if(close && plot->getNumDefenders(player->GetID()))
			{
				UnitHandle ally = plot->getBestDefender(player->GetID());
				if(ally && ally->GetID() != occupierID && !ally->isDelayedDeath() && !ally->isEmbarked() &&
					ally->GetCurrHitPoints() * 2 >= ally->GetMaxHitPoints())
					++front.pressure.cover;
			}

			CvUnit* enemy = SPVisibleEnemy(player, plot);
			if(!enemy)
				continue;
			const bool melee = !SPCannotTakeCities(*enemy) && !enemy->isNoCapture() && enemy->IsCanAttackWithMove() &&
				(enemy->getDomainType() != DOMAIN_SEA || center->isCoastalLand()) &&
				(close || SPHasApproach(player, enemy, center));
			const bool ranged = enemy->IsCanAttackRanged() && enemy->canEverRangeStrikeAt(city->getX(), city->getY());
			if(!melee && !ranged)
				continue;
			if(melee)
			{
				if(close)
					++front.pressure.adjacent;
				else
					++front.pressure.approaching;
			}
			else
				++front.pressure.fire;

			SPCountThreat(front, city, plot, enemy, melee, close);
		}
	}
	return front;
}

void SPLogFront(CvTacticalAI& ai, const char* action, CvPlot* center, int id, const SPFront& front)
{
	if(!GC.getLogging() || !GC.getAILogging())
		return;
	CvString message;
	message.Format("SP4 %s x=%d y=%d unit=%d adjacent=%d approaching=%d fire=%d cover=%d damage=%d",
		action, center->getX(), center->getY(), id, front.pressure.adjacent, front.pressure.approaching,
		front.pressure.fire, front.pressure.cover, front.pressure.damage);
	ai.LogTacticalMessage(message);
}

bool SPFreeDefender(CvTacticalAI& ai, CvUnit* unit, bool allowShips = false)
{
	return unit && unit->getArmyID() == FFreeList::INVALID_INDEX && !CvCivArmies::IsCommanded(*unit) && !unit->TurnProcessed() &&
		unit->AI_getUnitAIType() != UNITAI_EXPLORE && unit->AI_getUnitAIType() != UNITAI_EXPLORE_SEA &&
		!unit->isDelayedDeath() && !unit->isFighting() && unit->canMove() && !unit->isEmbarked() &&
		(unit->getDomainType() == DOMAIN_LAND || (allowShips && unit->getDomainType() == DOMAIN_SEA)) &&
		unit->IsCanDefend() && !ai.IsInQueuedAttack(unit);
}

bool SPCanFire(CvTacticalAI& ai, CvUnit* unit, CvPlot* threat)
{
	return threat && !unit->isOutOfAttacks() && unit->IsCanAttackRanged() && ai.PlotAlreadyTargeted(threat) == -1 &&
		SPVisibleEnemy(ai.m_pPlayer, threat) && !threat->isCity() &&
		unit->canRangeStrikeAt(threat->getX(), threat->getY());
}

// Redirect a supporting shot without moving the shooter or spending the occupier.
bool SPCoverFire(CvTacticalAI& ai, CvPlot* center, const SPFront& front, int occupier, bool mustKill, const char* action)
{
	CvPlayer* player = ai.m_pPlayer;
	CvUnit* enemy = SPVisibleEnemy(player, front.threat);
	int shooter = -1;
	int best = 0;
	if(enemy)
	{
		for(std::list<int>::const_iterator it = ai.m_CurrentTurnUnits.begin(); it != ai.m_CurrentTurnUnits.end(); ++it)
		{
			CvUnit* unit = player->getUnit(*it);
			if(*it == occupier || !SPFreeDefender(ai, unit, true) || !SPCanFire(ai, unit, front.threat))
				continue;
			const int damage = unit->GetRangeCombatDamage(enemy, NULL, false);
			if(damage > best && (damage >= enemy->GetCurrHitPoints() || !mustKill))
			{
				shooter = *it;
				best = damage;
			}
		}
	}
	if(shooter != -1)
	{
		CvUnit* unit = player->getUnit(shooter);
		const int moves = unit->getMoves();
		unit->PushMission(CvTypes::getMISSION_RANGE_ATTACK(), front.threat->getX(), front.threat->getY());
		unit = player->getUnit(shooter);
		if(!unit || unit->isDelayedDeath() || unit->getMoves() < moves || unit->isOutOfAttacks() || unit->isFighting())
		{
			ai.UnitProcessed(shooter);
			SPLogFront(ai, action, center, shooter, front);
			return true;
		}
	}
	return false;
}

bool SPInContact(CvPlayer* player, CvPlot* plot, CvPlot* objective = NULL)
{
	for(int dir = 0; dir < NUM_DIRECTION_TYPES; ++dir)
	{
		CvPlot* neighbor = plotDirection(plot->getX(), plot->getY(), (DirectionTypes)dir);
		if(neighbor != objective && SPVisibleEnemy(player, neighbor))
			return true;
	}
	return false;
}

bool SPConsolidating(CvCity* city)
{
	return city->getPreviousOwner() != NO_PLAYER && city->getPreviousOwner() != city->getOwner() &&
		SPRelief::Consolidating(GC.getGame().getGameTurn(), city->getGameTurnAcquired());
}

bool SPOnPost(CvUnit* unit, CvPlot* post)
{
	return unit && SPRelief::CanRelieve(unit->plot() == post, unit->IsCanDefend(post),
		unit->isEmbarked(), unit->isDelayedDeath());
}

// Never take the last defender of an approach to another threatened city.
bool SPProtectSource(CvPlayer* player, CvPlot* origin, CvPlot* destinationCity)
{
	if(origin->getNumDefenders(player->GetID()) > 1)
		return false;
	for(int dir = 0; dir < NUM_DIRECTION_TYPES; ++dir)
	{
		CvPlot* nearCity = plotDirection(origin->getX(), origin->getY(), (DirectionTypes)dir);
		if(!nearCity || nearCity == destinationCity || nearCity->getOwner() != player->GetID() || !nearCity->isCity())
			continue;
		CvCity* city = nearCity->getPlotCity();
		if(city->getDamage() || SPConsolidating(city) || SPInContact(player, nearCity))
			return true;
	}
	return false;
}

void SPLogRelief(CvTacticalAI& ai, const char* action, int id, CvPlot* origin, CvPlot* post, CvPlot* actual, int outgoing)
{
	if(!GC.getLogging() || !GC.getAILogging())
		return;
	CvString message;
	message.Format("SP10 %s x=%d y=%d unit=%d tx=%d ty=%d ax=%d ay=%d outgoing=%d",
		action, origin->getX(), origin->getY(), id, post->getX(), post->getY(),
		actual ? actual->getX() : -1, actual ? actual->getY() : -1, outgoing);
	ai.LogTacticalMessage(message);
}

// A tactical gun may use a screen already in place, including a defender
// who finished his turn. Sharing a post never transfers command of him.
bool SPTacticalGun(CvUnit* gun)
{
	return gun && !gun->isDelayedDeath() && gun->getDomainType() == DOMAIN_LAND &&
		!gun->isEmbarked() && !gun->isCargo() && FieldArmy::IsSiegeWeapon(*gun) &&
		!CvCivArmies::IsCommanded(*gun);
}

bool SPGunGuard(CvUnit* guard, CvUnit* gun, CvPlot* post)
{
	return guard && guard != gun && guard->getOwner() == gun->getOwner() &&
		guard->getDomainType() == DOMAIN_LAND && !guard->isEmbarked() && !guard->isCargo() &&
		!guard->isDelayedDeath() && guard->IsCanAttackWithMove() && guard->IsCanDefend(post) &&
		FieldArmy::HealthOf(*guard) >= GC.getSP_ARMY_RETREAT_PERCENT() &&
		guard->GetMaxDefenseStrength(post, NULL) > gun->GetMaxDefenseStrength(post, NULL);
}

bool SPCanShareGunPost(CvUnit* gun, CvPlot* post)
{
	if(!SPTacticalGun(gun) || post->isCity() || post->isWater())
		return false;
	UnitHandle guard = post->getBestDefender(gun->getOwner());
	return SPGunGuard(guard.pointer(), gun, post) &&
		(gun->plot() == post || gun->canMoveInto(*post, CvUnit::MOVEFLAG_DESTINATION));
}

// Don't interrupt a muster or remove a potential capturer from a city.
bool SPFreeGunGuard(CvTacticalAI& ai, CvUnit* unit)
{
	if(!SPFreeDefender(ai, unit) || !CvCivArmies::IsFreeToJoin(*unit) ||
		unit->AI_getUnitAIType() == UNITAI_UNKNOWN || unit->GetID() == ai.m_SPMuster.line ||
		unit->GetID() == ai.m_SPMuster.escort || unit->GetID() == ai.m_SPMuster.battery)
		return false;
	for(int dir = 0; dir < NUM_DIRECTION_TYPES; ++dir)
	{
		CvPlot* nearCity = plotDirection(unit->getX(), unit->getY(), (DirectionTypes)dir);
		if(nearCity && nearCity->isVisible(unit->getTeam(), false) && nearCity->isEnemyCity(*unit))
			return false;
	}
	return true;
}

// Don't allow another assignment to peel a free guard off a battery that
// actually arrived. A stationary guard keeps his movement for healing.
bool SPKeepGunGuard(CvTacticalAI& ai, CvUnit* gun)
{
	CvPlot* post = gun->plot();
	UnitHandle guard = post->getBestDefender(gun->getOwner());
	if(!SPGunGuard(guard.pointer(), gun, post))
		return false;
	if(SPFreeGunGuard(ai, guard.pointer()))
		ai.UnitProcessed(guard->GetID());
	return true;
}

bool SPHasGunTarget(CvPlayer* player, CvUnit* gun, CvPlot* alternative = NULL)
{
	const int range = gun->GetRange();
	for(int dx = -range; dx <= range; ++dx)
		for(int dy = -range; dy <= range; ++dy)
		{
			CvPlot* plot = plotXYWithRangeCheck(gun->getX(), gun->getY(), dx, dy, range);
			if(!plot || !plot->isVisible(player->getTeam(), false))
				continue;
			if((plot->isEnemyCity(*gun) || (!gun->IsCityAttackOnly() && SPVisibleEnemy(player, plot))) &&
				SPBatteryReady(gun, plot) && (!alternative || gun->canEverRangeStrikeAt(plot->getX(), plot->getY(), alternative)))
				return true;
		}
	return false;
}

// Unlike the preliminary reposition scan, check stacking along the path
// and the real set-up cost at the firing position.
bool SPGunCanJoin(CvUnit* gun, CvPlot* post)
{
	if(!SPCanShareGunPost(gun, post) || gun->plot() == post ||
		TurnsToReachTarget(UnitHandle(gun), post, false, false, false, 0) != 0)
		return false;
	if(!gun->isMustSetUpToRangedAttack())
		return true;
	const CvAStarNode* path = GC.GetTacticalAnalysisMapFinder().GetLastNode();
	return path && path->m_iData1 > GC.getMOVE_DENOMINATOR() * gun->GetSetUpCostModifier() / 100;
}

// Look only at exposed positions or a real firing opportunity, after city
// relief and assault assignments. Never order the gun or delay its shot.
void SPCoverBatteries(CvTacticalAI& ai)
{
	CvPlayer* player = ai.m_pPlayer;
	std::vector<std::pair<int, int> > guns;
	for(std::list<int>::const_iterator it = ai.m_CurrentTurnUnits.begin(); it != ai.m_CurrentTurnUnits.end(); ++it)
	{
		CvUnit* gun = player->getUnit(*it);
		if(!SPTacticalGun(gun) || !SPFreeDefender(ai, gun) || !CvCivArmies::IsFreeToJoin(*gun))
			continue;
		CvPlot* post = gun->plot();
		if(post->isCity() || post->isWater() || post->getUnitLimit() == 1)
			continue;
		const int danger = player->GetPlotDanger(*post);
		if(danger <= 0 && !SPHasGunTarget(player, gun))
			continue;
		const int rank = (danger > 0 ? 0 : 100) + FieldArmy::HealthOf(*gun);
		guns.push_back(std::make_pair(rank, *it));
	}

	// UnitProcessed removes IDs from the live list. Re-read each unit after
	// earlier moves and never reassign an escort already covering a stack.
	std::sort(guns.begin(), guns.end());
	for(size_t i = 0; i < guns.size(); ++i)
	{
		CvUnit* gun = player->getUnit(guns[i].second);
		if(!SPTacticalGun(gun) || !SPFreeDefender(ai, gun) || !CvCivArmies::IsFreeToJoin(*gun) || SPKeepGunGuard(ai, gun))
			continue;
		CvPlot* post = gun->plot();
		std::vector<std::pair<int, int> > guards;
		for(int dx = -2; dx <= 2; ++dx)
			for(int dy = -2; dy <= 2; ++dy)
			{
				CvPlot* from = plotXYWithRangeCheck(post->getX(), post->getY(), dx, dy, 2);
				if(!from || from == post || from->isCity() || from->isWater() || from->getArea() != post->getArea() ||
					from->getNumUnits() != 1)
					continue;
				CvUnit* unit = from->getUnitByIndex(0);
				if(!unit || unit->getOwner() != player->GetID() || unit->hasMoved() || !unit->ReadyToMove() ||
					!SPGunGuard(unit, gun, post) || !SPFreeGunGuard(ai, unit) ||
					FieldArmy::HealthOf(*unit) < GC.getSP_ARMY_RETURN_PERCENT() ||
					SPProtectSource(player, from, NULL) || SPInContact(player, from) ||
					!unit->canMoveInto(*post, CvUnit::MOVEFLAG_DESTINATION))
					continue;
				const int rank = SPDistance(from, post) * 1000 - min(999, unit->GetBaseCombatStrengthConsideringDamage());
				guards.push_back(std::make_pair(rank, unit->GetID()));
			}
		std::sort(guards.begin(), guards.end());
		for(size_t j = 0; j < guards.size() && j < 4; ++j)
		{
			const int id = guards[j].second;
			CvUnit* unit = player->getUnit(id);
			if(!unit || TurnsToReachTarget(UnitHandle(unit), post, false, false, false, 1) > 1)
				continue;
			CvPlot* from = unit->plot();
			// Safe bombard can bring the gun to this guard. Don't send him
			// the opposite way just before the gun vacates its exposed tile.
			if(ai.m_pMap->GetCell(post->GetPlotIndex())->IsSubjectToAttack() &&
				!ai.m_pMap->GetCell(from->GetPlotIndex())->IsSubjectToAttack() &&
				SPGunCanJoin(gun, from) && SPHasGunTarget(player, gun, from))
				break;
			unit->PushMission(CvTypes::getMISSION_MOVE_TO(), post->getX(), post->getY());
			unit = player->getUnit(id);
			gun = player->getUnit(guns[i].second);
			if(unit && !unit->isDelayedDeath() && unit->plot() != from)
			{
				ai.UnitProcessed(id);
				const bool arrived = unit->plot() == post && SPTacticalGun(gun) && gun->plot() == post &&
					SPGunGuard(unit, gun, post) && post->getBestDefender(player->GetID()).pointer() == unit;
				SPLogRelief(ai, arrived ? "GuardGun" : "MissGun", id, from, post, unit->plot(), guns[i].second);
			}
			break;
		}
	}
}

// CommandeerUnits can leave quiet rear units out of the tactical list.
// Consider only idle, unassigned reserves and bound the number of searches.
int SPSendReserve(CvTacticalAI& ai, CvPlot* post, bool garrison, bool allowMarch, bool& sent, CvPlot* recentCity)
{
	CvPlayer* player = ai.m_pPlayer;
	std::vector<std::pair<int, int> > candidates;
	int index;
	for(CvUnit* unit = player->firstUnit(&index); unit; unit = player->nextUnit(&index))
	{
		if(unit->getDomainType() != DOMAIN_LAND || unit->isDelayedDeath() || (!recentCity && unit->hasMoved()) ||
			unit->getDamage() * 3 > unit->GetMaxHitPoints())
			continue;
		CvPlot* origin = unit->plot();
		if(!origin || origin == post || origin->isCity())
			continue;
		const int distance = SPDistance(origin, post);
		if(distance > (allowMarch ? 5 : 4) || (!garrison && unit->isOnlyDefensive()) ||
			!SPFreeDefender(ai, unit) || !unit->ReadyToMove() || unit->isCargo() || unit->AI_getUnitAIType() == UNITAI_UNKNOWN ||
			!SPRelief::LocalRelief(recentCity != NULL, distance, unit->hasMoved(), SPInContact(player, origin),
				origin->getNumDefenders(player->GetID())) ||
			SPProtectSource(player, origin, garrison ? post : NULL) ||
			!unit->canMoveInto(*post, CvUnit::MOVEFLAG_DESTINATION))
			continue;
		const int score = unit->GetBaseCombatStrength() * unit->GetCurrHitPoints() / max(1, unit->GetMaxHitPoints());
		const int weight = score * (garrison && unit->IsCanAttackRanged() ? 5 : 4) / (distance + 1);
		candidates.push_back(std::make_pair(-weight, unit->GetID()));
	}
	std::sort(candidates.begin(), candidates.end());
	CvPlot* next = NULL;
	int id = -1;
	for(size_t i = 0; i < candidates.size() && i < 6; ++i)
	{
		UnitHandle unit = player->getUnit(candidates[i].second);
		if(!unit)
			continue;
		const int turns = TurnsToReachTarget(unit, post, false, false, false, allowMarch && !next ? 2 : 1);
		if(turns <= 1)
		{
			next = post;
			id = unit->GetID();
			break;
		}
		if(allowMarch && !next && turns == 2)
		{
			// Consume the completed bounded search before doing any other pathfinding.
			CvPlot* step = GC.GetTacticalAnalysisMapFinder().GetPathEndTurnPlot();
			if(step && step->isVisible(player->getTeam(), false) && !step->isWater() && !step->isCity() &&
				step->IsFriendlyTerritory(player->GetID()) && unit->canMoveInto(*step, CvUnit::MOVEFLAG_DESTINATION) &&
				SPRelief::Stage(SPDistance(unit->plot(), post), SPDistance(step, post),
					player->GetPlotDanger(*unit->plot()), player->GetPlotDanger(*step), SPInContact(player, step)))
			{
				next = step;
				id = unit->GetID();
			}
		}
	}
	CvUnit* unit = id == -1 ? NULL : player->getUnit(id);
	if(!unit || !next)
		return -1;

	CvPlot* origin = unit->plot();
	sent = true;
	unit->PushMission(CvTypes::getMISSION_MOVE_TO(), next->getX(), next->getY());
	unit = player->getUnit(id);
	if(SPOnPost(unit, post))
	{
		SPLogRelief(ai, garrison ? "Garrison" : "Screen", id, origin, post, post, -1);
		return id;
	}

	CvPlot* actual = unit && !unit->isDelayedDeath() ? unit->plot() : NULL;
	const bool marching = actual && actual != origin && SPDistance(actual, post) < SPDistance(origin, post);
	SPLogRelief(ai, marching ? "March" : "Miss", id, origin, post, actual, -1);
	if(actual && actual != origin)
	{
		unit->finishMoves();
		ai.UnitProcessed(id);
	}
	return -1;
}

void SPHoldPost(CvTacticalAI& ai, CvPlot* post, int id, CvPlot* threat)
{
	CvUnit* unit = ai.m_pPlayer->getUnit(id);
	if(!unit || unit->isDelayedDeath() || unit->plot() != post || ai.IsInQueuedAttack(unit))
		return;
	if(unit->canMove() && !unit->isFighting())
	{
		if(SPCanFire(ai, unit, threat))
			unit->PushMission(CvTypes::getMISSION_RANGE_ATTACK(), threat->getX(), threat->getY());
		else if(post->isCity() && unit->getDamage() > 0 && !unit->hasMoved() && unit->canHeal(post))
		{
			// finishMoves would prevent a stationary garrison from healing.
			unit->PushMission(unit->canFortify(post) ? CvTypes::getMISSION_FORTIFY() : CvTypes::getMISSION_SKIP());
			ai.UnitProcessed(id);
			return;
		}
		else if(unit->canFortify(post))
			unit->PushMission(CvTypes::getMISSION_FORTIFY());
	}
	unit = ai.m_pPlayer->getUnit(id);
	if(unit && !unit->isDelayedDeath() && unit->plot() == post)
	{
		unit->finishMoves();
		ai.UnitProcessed(id);
	}
}

// The record of a siege, for a shot or an assault on its way. A record that
// has never seen an attack is new: the siege begins with this one.
SPSiegeRecord* SPOpenSite(CvTacticalAI& ai, CvCity* city)
{
	const int plot = city->plot()->GetPlotIndex();
	SPSiegeRecord* record = ai.m_SPSieges.Find(plot, city->getOwner(), city->getGameTurnAcquired(), true);
	if(record->lastAttack < 0)
	{
		CvSiegeLog::Begin(CvSiegeLog::WHO_SMART, ai.m_pPlayer->GetID(), plot, *city, 2, 0, 0);
		CvSiegeLog::Attack(CvSiegeLog::WHO_SMART, ai.m_pPlayer->GetID(), plot, *city, 0, 0);
	}
	return record;
}

void SPLogSiege(CvTacticalAI& ai, const char* action, CvPlot* center, int id, CvPlot* post, int hp, int remaining)
{
	if(!GC.getLogging() || !GC.getAILogging())
		return;
	CvString message;
	message.Format("SP5 %s x=%d y=%d unit=%d tx=%d ty=%d hp=%d remaining=%d", action,
		center->getX(), center->getY(), id, post->getX(), post->getY(), hp, remaining);
	ai.LogTacticalMessage(message);
}

// The usual cover volley knows only the most dangerous enemy. If it has
// no line of fire, look for a different visible counterattacker in range.
bool SPSiegeShot(CvTacticalAI& ai, CvPlot* center, int occupier, bool bombard)
{
	CvPlayer* player = ai.m_pPlayer;
	CvCity* city = center->getPlotCity();
	const int hp = city->GetMaxHitPoints() - city->getDamage();
	if(bombard && hp <= 1)
		return false;

	CvPlot* target = NULL;
	int shooter = -1;
	int best = 0;
	for(std::list<int>::const_iterator it = ai.m_CurrentTurnUnits.begin(); it != ai.m_CurrentTurnUnits.end(); ++it)
	{
		CvUnit* unit = player->getUnit(*it);
		if(*it == occupier || !SPFreeDefender(ai, unit, true) || !unit->IsCanAttackRanged() ||
			unit->isOutOfAttacks() || SPDistance(unit->plot(), center) > unit->GetRange() + (bombard ? 0 : 2))
			continue;

		if(bombard)
		{
			if(!unit->canRangeStrikeAt(center->getX(), center->getY()) &&
				!(unit->canSetUpForRangedAttack(NULL) &&
				unit->getMoves() > GC.getMOVE_DENOMINATOR() * unit->GetSetUpCostModifier() / 100 &&
				unit->canEverRangeStrikeAt(center->getX(), center->getY())))
				continue;
			const int score = min(hp - 1, unit->GetRangeCombatDamage(NULL, city, false));
			if(score > best)
			{
				best = score;
				target = center;
				shooter = *it;
			}
			continue;
		}
		if(unit->IsCityAttackOnly())
			continue;
		for(int dx = -2; dx <= 2; ++dx)
		{
			for(int dy = -2; dy <= 2; ++dy)
			{
				CvPlot* plot = plotXYWithRangeCheck(center->getX(), center->getY(), dx, dy, 2);
				CvUnit* enemy = SPVisibleEnemy(player, plot);
				if(!enemy || plot->isCity() || !SPCanFire(ai, unit, plot))
					continue;
				const bool close = SPDistance(center, plot) == 1;
				const bool retaker = enemy->IsCanAttackWithMove() && !enemy->isNoCapture() && !SPCannotTakeCities(*enemy) &&
					(enemy->getDomainType() != DOMAIN_SEA || center->isCoastalLand()) &&
					(close || SPHasApproach(player, enemy, center));
				if(!retaker && !(enemy->IsCanAttackRanged() && enemy->canEverRangeStrikeAt(center->getX(), center->getY())))
					continue;
				const int hit = unit->GetRangeCombatDamage(enemy, NULL, false);
				const int score = (retaker ? 400 : 0) + (hit >= enemy->GetCurrHitPoints() ? 200 : 0) +
					(close ? 100 : 0) + min(hit, 99);
				if(hit > 0 && score > best)
				{
					best = score;
					shooter = *it;
					target = plot;
				}
			}
		}
	}
	if(!target || ai.PlotAlreadyTargeted(target) != -1)
		return false;
	CvUnit* unit = player->getUnit(shooter);
	if(unit->canSetUpForRangedAttack(NULL))
		unit->setSetUpForRangedAttack(true);
	if(!unit->canMove() || !unit->canRangeStrikeAt(target->getX(), target->getY()))
	{
		if(!unit->canMove())
			ai.UnitProcessed(shooter);
		return false;
	}

	const int moves = unit->getMoves();
	const int attacks = unit->getNumAttacksMadeThisTurn();
	unit->PushMission(CvTypes::getMISSION_RANGE_ATTACK(), target->getX(), target->getY());
	unit = player->getUnit(shooter);
	city = center->getPlotCity();
	const int remaining = city ? city->GetMaxHitPoints() - city->getDamage() : -1;
	if(unit && !unit->isDelayedDeath() && !unit->isFighting() && unit->getMoves() >= moves &&
		unit->getNumAttacksMadeThisTurn() == attacks && remaining == hp)
		return false;
	// This direct support mission bypasses LaunchAttack. Include only a
	// real reduction in city HP, preserving the first shot of the turn.
	if(bombard && city && remaining < hp && IsSPRivalCity(*city) &&
		center->isVisible(player->getTeam(), false) && GET_TEAM(player->getTeam()).isAtWar(city->getTeam()))
		SPOpenSite(ai, city)->
			Launch(GC.getGame().getGameTurn(), hp, city->GetMaxHitPoints(), false);
	ai.UnitProcessed(shooter);
	SPLogSiege(ai, bombard ? "Bombard" : "Attrition", center, shooter, target, hp, remaining);
	return true;
}

// A siege reserve must be able to occupy the city. Prefer a free approach
// with movement left. Fall back to a safe second-ring post if the line is full.
int SPRallySiege(CvTacticalAI& ai, CvPlot* center, bool outerOnly, bool rebuilding = false)
{
	CvPlayer* player = ai.m_pPlayer;
	// During an operational pause let existing support keep firing, but
	// stop pulling replacements back into the same siege.
	CvCity* target = center->getPlotCity();
	if(target && IsSPRivalCity(*target) &&
		target->getOriginalOwner() != player->GetID() &&
		(target->getPreviousOwner() != player->GetID() || GC.getGame().getGameTurn() - target->getGameTurnAcquired() >= 5) &&
		player->GetMilitaryAI()->ShouldSPRegroup(target->getOwner()))
		return -1;
	std::vector<std::pair<int, int> > reserves;
	for(std::list<int>::const_iterator it = ai.m_CurrentTurnUnits.begin(); it != ai.m_CurrentTurnUnits.end(); ++it)
	{
		CvUnit* unit = player->getUnit(*it);
		if(!SPFreeDefender(ai, unit, true) || !CanTakeSPCity(unit) || unit->plot()->isCity() ||
			unit->getDamage() * 3 > unit->GetMaxHitPoints())
			continue;
		const int distance = SPDistance(unit->plot(), center);
		if(distance < 2 || distance > 4 || unit->hasMoved() || SPInContact(player, unit->plot()) ||
			(unit->getDomainType() == DOMAIN_SEA && !center->isCoastalLand()))
			continue;
		const int score = unit->GetBaseCombatStrength() * unit->GetCurrHitPoints() / max(1, unit->GetMaxHitPoints());
		reserves.push_back(std::make_pair(-score / distance, *it));
	}
	if(reserves.empty())
		return -1;
	std::sort(reserves.begin(), reserves.end());
	std::vector<std::pair<int, int> > posts;
	for(int dx = -2; dx <= 2; ++dx)
	{
		for(int dy = -2; dy <= 2; ++dy)
		{
			CvPlot* post = plotXYWithRangeCheck(center->getX(), center->getY(), dx, dy, 2);
			if(!post || post == center || !post->isVisible(player->getTeam(), false) || post->isCity() ||
				post->isMountain() || post->isImpassable() || post->isVisibleEnemyUnit(player->GetID()))
				continue;
			if(post->getNumDefenders(player->GetID()))
			{
				// A shot also costs moves. setXY records the actual move slice,
				// including arrival by a hybrid that then fired from its post.
				UnitHandle ally = post->getBestDefender(player->GetID());
				if(ally && ally->TurnProcessed() && ally->hasMoved() && ally->getLastMoveTurn() == GC.getGame().getTurnSlice() &&
					ai.m_pMap->GetCell(post->GetPlotIndex())->IsFriendlyTurnEndTile() &&
					!ally->isNoCapture() && ally->IsCanAttackWithMove() &&
					!ally->isEmbarked() && ally->GetCurrHitPoints() * 2 >= ally->GetMaxHitPoints())
					return -1;
				continue;
			}
			int contacts = 0;
			for(int dir = 0; dir < NUM_DIRECTION_TYPES; ++dir)
			{
				CvPlot* neighbor = plotDirection(post->getX(), post->getY(), (DirectionTypes)dir);
				if(neighbor != center && SPVisibleEnemy(player, neighbor))
					++contacts;
			}
			const bool adjacent = SPDistance(center, post) == 1;
			if((outerOnly && adjacent) || contacts > (adjacent && !rebuilding ? 1 : 0))
				continue;
			const int cost = (adjacent ? 0 : 20000) + contacts * 10000 + min(9999, player->GetPlotDanger(*post));
			posts.push_back(std::make_pair(cost, post->GetPlotIndex()));
		}
	}
	std::sort(posts.begin(), posts.end());
	int searches = 0;
	int chosen = -1;
	CvPlot* destination = NULL;
	int bestCost = MAX_INT;
	for(size_t j = 0; j < posts.size() && searches < 8; ++j)
	{
		if(posts[j].first >= bestCost)
			break;
		CvPlot* post = GC.getMap().plotByIndexUnchecked(posts[j].second);
		int compatible = 0;
		for(size_t i = 0; i < reserves.size() && compatible < 4 && searches < 8; ++i)
		{
			const int id = reserves[i].second;
			UnitHandle unit = player->getUnit(id);
			if(!unit || SPDistance(center, unit->plot()) <= SPDistance(center, post) ||
				post->getArea() != unit->plot()->getArea() || !post->isValidDomainForAction(*unit.pointer()) ||
				!unit->canMoveInto(*post, CvUnit::MOVEFLAG_DESTINATION))
				continue;
			++compatible;
			++searches;
			const int turns = TurnsToReachTarget(unit, post, false, false, false, 1);
			if(turns > 1)
				continue;
			const int cost = posts[j].first + (turns == 0 ? 0 : 5000);
			if(cost < bestCost)
			{
				bestCost = cost;
				chosen = id;
				destination = post;
			}
			if(turns == 0)
				break;
		}
	}
	if(!destination)
		return -1;
	UnitHandle unit = player->getUnit(chosen);
	unit->PushMission(CvTypes::getMISSION_MOVE_TO(), destination->getX(), destination->getY());
	unit = player->getUnit(chosen);
	if(!unit || unit->isDelayedDeath() || unit->plot() != destination)
		return -1;
	CvCity* city = center->getPlotCity();
	const int hp = city ? city->GetMaxHitPoints() - city->getDamage() : -1;
	if(rebuilding)
	{
		if(GC.getLogging() && GC.getAILogging())
		{
			CvString message;
			message.Format("SP7 Muster x=%d y=%d unit=%d tx=%d ty=%d", center->getX(), center->getY(),
				chosen, destination->getX(), destination->getY());
			ai.LogTacticalMessage(message);
		}
	}
	else
		SPLogSiege(ai, "Rally", center, chosen, destination, hp, hp);
	// Keep a potential finisher available for the immediate reassessment.
	return chosen;
}

// Revisit an isolated counteroffensive even if the last occupier has fallen.
// Only a visible recent loss with a nearby free force merits an extra pass.
bool SPRegroupNearCity(CvTacticalAI& ai, CvCity* city)
{
	CvPlayer* player = ai.m_pPlayer;
	if(!UseSPTactics(player) || !SPRecentCity(city) || city->getPreviousOwner() != player->GetID())
		return false;
	for(std::list<int>::const_iterator it = ai.m_CurrentTurnUnits.begin(); it != ai.m_CurrentTurnUnits.end(); ++it)
	{
		CvUnit* unit = player->getUnit(*it);
		if(SPFreeDefender(ai, unit, true) && !unit->isOutOfAttacks() && SPDistance(unit->plot(), city->plot()) <= 3 &&
			(unit->IsCanAttackRanged() || CanTakeSPCity(unit)))
			return true;
	}
	return false;
}

// Only consult our own saved acquisition events for a recently lost,
// visible city. Several cities can share one message on the same turn.
int SPRecentReversal(CvPlayer* player, CvCity* city)
{
	if(!SPRecentCity(city) || city->getPreviousOwner() != player->GetID())
		return 0;
	const int acquired = city->getGameTurnAcquired();
	const int since = max(city->getGameTurnFounded(), acquired - 2);
	const CvGame& game = GC.getGame();
	for(uint i = game.getNumReplayMessages(); i > 0; --i)
	{
		const CvReplayMessage* message = game.getReplayMessage(i - 1);
		if(!message || message->getTurn() < since)
			break;
		if(message->getPlayer() != player->GetID() || message->getType() != REPLAY_MESSAGE_CITY_CAPTURED ||
			message->getTurn() > acquired)
			continue;
		for(uint j = 0; j < message->getNumPlots(); ++j)
		{
			int x, y;
			if(message->getPlot(j, x, y) && x == city->getX() && y == city->getY())
				return 2;
		}
	}
	return 1;
}

SPSiegeRecord* SPSite(CvTacticalAI& ai, CvCity* city, bool create = false)
{
	if(create)
		return SPOpenSite(ai, city);
	return ai.m_SPSieges.Find(city->plot()->GetPlotIndex(), city->getOwner(), city->getGameTurnAcquired(), false);
}

int SPPressure(CvPlayer* player, CvCity* city)
{
	return IsSPRivalCity(*city) ? player->GetMilitaryAI()->GetSPWarPressure(city->getOwner()) : 0;
}

void SPLogCampaign(CvTacticalAI& ai, const char* action, CvPlot* center, int id, int hp, int pressure)
{
	if(!GC.getLogging() || !GC.getAILogging())
		return;
	CvString message;
	const int losses = ai.m_pPlayer->GetMilitaryAI()->GetSPRecentLosses(center->getOwner());
	message.Format("SP7 %s x=%d y=%d unit=%d hp=%d pressure=%d losses=%d", action,
		center->getX(), center->getY(), id, hp, pressure, losses);
	ai.LogTacticalMessage(message);
}

// Survey only previously attacked, still visible enemy cities. In particular,
// a captured city cannot inherit a cooldown from a different owner.
CvCity* SPObservedCity(CvPlayer* player, const SPSiegeRecord& r)
{
	if(r.plot < 0 || r.plot >= GC.getMap().numPlots())
		return NULL;
	CvPlot* p = GC.getMap().plotByIndexUnchecked(r.plot);
	if(!p->isVisible(player->getTeam(), false) || p->getOwner() != r.owner || !p->isCity() ||
		!GET_TEAM(player->getTeam()).isAtWar(p->getTeam()))
		return NULL;
	CvCity* city = p->getPlotCity();
	return city && city->getGameTurnAcquired() == r.acquired ? city : NULL;
}

void SPReviewSieges(CvTacticalAI& ai)
{
	const int now = GC.getGame().getGameTurn();
	for(int i = 0; i < SPSiegeHistory::CAPACITY; ++i)
	{
		SPSiegeRecord& r = ai.m_SPSieges.sites[i];
		if(r.plot < 0)
			continue;
		CvCity* city = SPObservedCity(ai.m_pPlayer, r);
		if(!city || (now - r.lastAttack > 1 && !r.Recovering(now)))
		{
			CvSiegeLog::End(CvSiegeLog::WHO_SMART, ai.m_pPlayer->GetID(), r.plot, (PlayerTypes)r.owner, city ? city->GetID() : -1, 0, 0, 1);
			r.Clear();
			continue;
		}
		const int pressure = SPPressure(ai.m_pPlayer, city);
		const int hp = max(1, city->GetMaxHitPoints() - city->getDamage());
		if(r.Assess(now, hp, city->GetMaxHitPoints(), pressure))
			SPLogCampaign(ai, "Pause", city->plot(), -1, hp, pressure);
	}
}

CvCity* SPRecoveringFront(CvTacticalAI& ai, CvPlot* from)
{
	const int now = GC.getGame().getGameTurn();
	int distance = 5;
	CvCity* nearest = NULL;
	for(int i = 0; i < SPSiegeHistory::CAPACITY; ++i)
	{
		const SPSiegeRecord& r = ai.m_SPSieges.sites[i];
		if(!r.Recovering(now))
			continue;
		CvCity* city = SPObservedCity(ai.m_pPlayer, r);
		if(city && SPDistance(from, city->plot()) < distance)
		{
			distance = SPDistance(from, city->plot());
			nearest = city;
		}
	}
	return nearest;
}

// The tactical list omits quiet reserves. Use the same availability and
// source-city checks for recruiting one and for counting the force in place.
bool SPGroupUnit(CvTacticalAI& ai, CvUnit* unit)
{
	return SPFreeDefender(ai, unit) && !unit->isCargo() && !unit->plot()->isCity() &&
		unit->AI_getUnitAIType() != UNITAI_UNKNOWN && !unit->isOutOfAttacks() &&
		unit->getDamage() * 3 <= unit->GetMaxHitPoints() && !SPProtectSource(ai.m_pPlayer, unit->plot(), NULL);
}

// A unit in an interruptible operation may fire from its post or finish
// an adjacent city. Only the free reserves in SPGroupUnit may be redeployed.
bool SPOnStation(CvTacticalAI& ai, CvUnit* unit, CvPlot* center)
{
	if(!unit || !unit->plot() || unit->getDomainType() != DOMAIN_LAND || unit->isDelayedDeath() ||
		unit->TurnProcessed() || !unit->canMove() || unit->isOutOfAttacks() || unit->isFighting() ||
		unit->isCargo() || unit->isEmbarked() || unit->GetCurrHitPoints() * 2 < unit->GetMaxHitPoints() ||
		unit->plot()->isCity() || ai.IsInQueuedAttack(unit) ||
		SPDistance(unit->plot(), center) > max(2, unit->GetRange()) || SPProtectSource(ai.m_pPlayer, unit->plot(), NULL))
		return false;
	return SPGroupUnit(ai, unit) || std::find(ai.m_CurrentTurnUnits.begin(), ai.m_CurrentTurnUnits.end(),
		unit->GetID()) != ai.m_CurrentTurnUnits.end();
}

bool SPContinues(CvTacticalAI& ai, CvCity* city)
{
	return ai.m_SPMuster.Continuing(city->plot()->GetPlotIndex(), city->getOwner(), city->getGameTurnAcquired(),
		GET_TEAM(ai.m_pPlayer->getTeam()).GetTurnMadePeaceTreatyWithTeam(city->getTeam()), GC.getGame().getGameTurn());
}

// Choose one focus across all recovering fronts. Only consider visible
// objectives with a nearby foothold. Prefer a breach or a progressing siege
// to returning yet another wave to a repeatedly lost outpost.
CvPlot* SPGroupFocus(CvTacticalAI& ai)
{
	CvPlayer* player = ai.m_pPlayer;
	CvPlot* best = NULL;
	int bestScore = 0;
	for(int i = 0; i <= MAX_MAJOR_CIVS; ++i)
	{
		// The tribes come last, all of them as one more enemy.
		const PlayerTypes enemy = i < MAX_MAJOR_CIVS ? (PlayerTypes)i : BARBARIAN_PLAYER;
		if(!player->GetMilitaryAI()->IsSPRebuilding(enemy) ||
			!GET_TEAM(player->getTeam()).isAtWar(GET_PLAYER(enemy).getTeam()))
			continue;
		int index;
		for(CvCity* city = GET_PLAYER(enemy).firstCity(&index); city; city = GET_PLAYER(enemy).nextCity(&index))
		{
			CvPlot* center = city->plot();
			if(!center->isVisible(player->getTeam(), false) || !IsSPRivalCity(*city) || ai.PlotAlreadyTargeted(center) != -1)
				continue;
			int close = 0, available = 0, u;
			bool line = false, guns = false, adjacent = false;
			for(CvUnit* unit = player->firstUnit(&u); unit; unit = player->nextUnit(&u))
			{
				if(!unit->plot() || unit->getDomainType() != DOMAIN_LAND)
					continue;
				const int distance = SPDistance(unit->plot(), center);
				if(distance > max(6, unit->GetRange()))
					continue;
				const bool onSite = SPOnStation(ai, unit, center);
				const bool gun = onSite && SPBatteryReady(unit, center);
				const bool melee = unit->plot()->getArea() == center->getArea() &&
					(onSite || SPGroupUnit(ai, unit)) && CanTakeSPCity(unit);
				if(!gun && !melee)
					continue;
				++available;
				if(gun || distance <= 3)
					++close;
				adjacent |= melee && distance == 1;
				line |= melee;
				guns |= gun;
			}
			const bool continuing = SPContinues(ai, city);
			if(!close || (!continuing && available < 2 && city->getDamage() * 2 < city->GetMaxHitPoints()))
				continue;
			const SPSiegeRecord* r = SPSite(ai, city);
			const int score = (continuing ? 60 : 0) + (line ? 30 : 0) + (guns ? 15 : 0) +
				(adjacent ? 45 : 0) + 20 * min(3, close) + 100 * city->getDamage() / max(1, city->GetMaxHitPoints()) +
				(r ? 25 : 0) + (player->GetMilitaryAI()->IsSPResuming(enemy) ? 30 : 0) -
				20 * min(3, player->GetMilitaryAI()->GetSPReversals(center->GetPlotIndex()));
			if(score > bestScore)
			{
				best = center;
				bestScore = score;
			}
		}
	}
	return best;
}

SPAssaultGroup SPCountGroup(CvTacticalAI& ai, CvPlot* center, int arrival)
{
	SPAssaultGroup group = {};
	int index;
	for(CvUnit* unit = ai.m_pPlayer->firstUnit(&index); unit; unit = ai.m_pPlayer->nextUnit(&index))
	{
		if(unit->GetID() != arrival && !SPOnStation(ai, unit, center))
			continue;
		const int distance = SPDistance(unit->plot(), center);
		// A third-ring gun can support a breach, but cannot stand in for
		// the troops that must physically reach the city.
		const bool line = !unit->isNoCapture() && unit->IsCanAttackWithMove() &&
			unit->plot()->getArea() == center->getArea();
		const bool canFire = SPBatteryReady(unit, center) || (unit->GetID() == arrival &&
			unit->IsCanAttackRanged() && unit->canEverRangeStrikeAt(center->getX(), center->getY()));
		group.Add(line, canFire, distance);
	}
	return group;
}

// Test destination stacking with the moving unit's rules. A second friendly
// defender is legal on many SP tiles, including a screened firing position.
bool SPApproachTile(CvPlayer* player, CvUnit* unit, CvPlot* post, CvPlot* center)
{
	return post && post->isVisible(player->getTeam(), false) && !post->isWater() &&
		!post->isCity() && post->getArea() == center->getArea() &&
		!post->isVisibleEnemyUnit(player->GetID()) && !SPInContact(player, post, center) &&
		unit->canMoveInto(*post, CvUnit::MOVEFLAG_DESTINATION);
}

// Plan to an actual assault or firing position. A bounded path may span
// several turns, but issue only the safe first leg and recheck next turn.
int SPFillGroup(CvTacticalAI& ai, CvPlot* center, SPAssaultGroup::Role role, bool approach,
	int preferred = -1, int reserved = -1)
{
	CvPlayer* player = ai.m_pPlayer;
	const bool battery = role == SPAssaultGroup::BATTERY;
	const int ring = role == SPAssaultGroup::CAPTURER && approach ? 1 : 2;
	std::vector<std::pair<int, int> > pool;
	int index;
	for(CvUnit* unit = player->firstUnit(&index); unit; unit = player->nextUnit(&index))
	{
		CvPlot* from = unit->plot();
		if(unit->GetID() == reserved || !from || from->getArea() != center->getArea())
			continue;
		const int distance = SPDistance(from, center);
		if(distance <= ring || distance > 6 || unit->hasMoved() || !SPGroupUnit(ai, unit) ||
			!unit->ReadyToMove() || SPInContact(player, from))
			continue;
		if(battery ? (!unit->IsCanAttackRanged() || unit->GetRange() < 2 ||
			unit->canEverRangeStrikeAt(center->getX(), center->getY())) : !CanTakeSPCity(unit))
			continue;
		const int rank = unit->GetID() == preferred ? -1 :
			distance * 100 - min(99, unit->GetBaseCombatStrengthConsideringDamage());
		pool.push_back(std::make_pair(rank, unit->GetID()));
	}
	std::sort(pool.begin(), pool.end());
	int bestScore = -1, id = -1;
	CvPlot* destination = NULL;
	for(size_t i = 0; i < pool.size() && i < 4; ++i)
	{
		UnitHandle unit = player->getUnit(pool[i].second);
		CvPlot* from = unit->plot();
		const int current = player->GetPlotDanger(*from);
		const int strength = max(1, unit->GetBaseCombatStrengthConsideringDamage()) * 100;
		const int distance = SPDistance(from, center);
		std::vector<std::pair<int, int> > posts;
		for(int dx = -2; dx <= 2; ++dx)
			for(int dy = -2; dy <= 2; ++dy)
			{
				CvPlot* post = plotXYWithRangeCheck(center->getX(), center->getY(), dx, dy, 2);
				if(!post || !SPApproachTile(player, unit.pointer(), post, center))
					continue;
				const int radius = SPDistance(post, center);
				if(radius < ring || radius >= distance)
					continue;
#if defined(MOD_AI_SMART_V3)
				if(battery && !unit->canEverRangeStrikeAt(center->getX(), center->getY(), post))
					continue;
#endif
				const int danger = player->GetPlotDanger(*post);
				const bool screened = post->getNumDefenders(player->GetID()) > 0;
				if(!SPAssaultMarch::Safe(danger, current, strength, screened, approach))
					continue;
				const int rank = radius * 100000 + SPDistance(from, post) * 10000 + min(9999, danger);
				posts.push_back(std::make_pair(rank, post->GetPlotIndex()));
			}
		std::sort(posts.begin(), posts.end());
		for(size_t j = 0; j < posts.size() && j < 4; ++j)
		{
			CvPlot* post = GC.getMap().plotByIndexUnchecked(posts[j].second);
			const int turns = TurnsToReachTarget(unit, post, false, false, false, 3);
			if(turns > 3)
				continue;
			// The search accounts for actual route costs and stacking. Read
			// its result before any other operation can replace the path.
			CvPlot* step = turns <= 1 ? post : GC.GetTacticalAnalysisMapFinder().GetPathEndTurnPlot();
			const CvAStarNode* path = GC.GetTacticalAnalysisMapFinder().GetLastNode();
			if(!step || step == from || !path)
				continue;
			const bool ready = turns == 0 && (!battery || !unit->isMustSetUpToRangedAttack() ||
				path->m_iData1 > GC.getMOVE_DENOMINATOR() * unit->GetSetUpCostModifier() / 100);
			// The estimate ignores danger. Do not cut through a hostile line
			// or detour over water on the way to an otherwise safe post.
			bool safe = true;
			for(const CvAStarNode* p = path; p && p->m_pParent; p = p->m_pParent)
			{
				if(p->m_iData2 > 1)
					continue;
				CvPlot* transit = GC.getMap().plotUnchecked(p->m_iX, p->m_iY);
				if(transit == step)
					continue;
				if(!transit->isVisible(player->getTeam(), false) || transit->isWater() ||
					SPInContact(player, transit, center) || player->GetPlotDanger(*transit) > max(current, 3 * strength))
				{
					safe = false;
					break;
				}
			}
			if(!safe || (step != post && !SPApproachTile(player, unit.pointer(), step, center)))
				continue;
			const int next = SPDistance(step, center);
			const int danger = player->GetPlotDanger(*step);
			const bool screened = step->getNumDefenders(player->GetID()) > 0;
			if(next < ring || next >= distance || !SPAssaultMarch::Safe(danger, current, strength, screened, approach))
				continue;
			const int risk = min(99, danger / max(1, strength / 30));
			const int score = SPAssaultMarch::Score(next, ring, ready, unit->GetID() == preferred, risk);
			if(score > bestScore)
			{
				bestScore = score;
				id = unit->GetID();
				destination = step;
			}
			if(next == ring && ready)
				break;
		}
	}
	if(!destination)
		return -1;
	UnitHandle unit = player->getUnit(id);
	CvPlot* from = unit->plot();
	unit->PushMission(CvTypes::getMISSION_MOVE_TO(), destination->getX(), destination->getY());
	unit = player->getUnit(id);
	if(!unit || unit->isDelayedDeath() || unit->plot() == from)
		return -1;
	if(!SPOnPost(unit.pointer(), destination))
	{
		ai.UnitProcessed(id);
		return -1;
	}
	return id;
}

void SPRebuildSieges(CvTacticalAI& ai)
{
	const int now = GC.getGame().getGameTurn();
	for(int i = 0; i < SPSiegeHistory::CAPACITY; ++i)
	{
		const SPSiegeRecord& r = ai.m_SPSieges.sites[i];
		if(!r.Recovering(now))
			continue;
		CvCity* city = SPObservedCity(ai.m_pPlayer, r);
		if(!city || ai.PlotAlreadyTargeted(city->plot()) != -1 ||
			ai.m_pPlayer->GetMilitaryAI()->IsSPRebuilding(city->getOwner()))
			continue;
		const SPFrontline front = SPInspectFront(ai.m_pPlayer, city, -1).pressure;
		if(front.cover >= 2)
			continue;
		const int hp = city->GetMaxHitPoints();
		const int post = max(1, hp - hp * GC.getCITY_CAPTURE_DAMAGE_PERCENT() / 100);
		// On an exposed approach assemble outside the city first. Movement
		// does not authorize a strike. The normal queue must check it again.
		const bool outside = front.Exposed(post, false) || (r.pause == now && front.adjacent > 0);
		SPRallySiege(ai, city->plot(), outside, true);
	}
}

// Recheck after a volley. A screened position can disappear between
// preparation, the attack queue and actual dispatch.
int SPRecaptureAge(CvPlayer* player, CvCity* city)
{
	if(city->getPreviousOwner() != player->GetID())
		return -1;
	return GC.getGame().getGameTurn() - city->getGameTurnAcquired();
}

bool SPDelayRecapture(CvTacticalAI& ai, CvCity* city, const SPFront& front,
	int occupier, int health, int afterCapture, int step, bool logDecision)
{
	CvPlayer* player = ai.m_pPlayer;
	if(!IsSPRivalCity(*city))
		return false;

	const int plot = city->plot()->GetPlotIndex();
	const SPRecapture site = { SPRecaptureAge(player, city),
		player->GetMilitaryAI()->GetSPReversals(plot), player->GetMilitaryAI()->GetSPLossAge(plot),
		city->isCapital() || city->IsOriginalCapital() || city->getOriginalOwner() == player->GetID(),
		city->getPopulation() <= 5 };
	const SPFrontline& p = front.pressure;
	const int melee = p.adjacent + p.approaching;
	if(!site.Contested() && !(melee && p.fire))
		return false;
	CvUnit* unit = occupier < 0 ? NULL : player->getUnit(occupier);
	const SPRecapture::Decision decision = site.Decide(melee, p.fire, p.damage, afterCapture,
		front.occupation.landCover, front.ready, p.cover, health, unit && unit->getDomainType() == DOMAIN_SEA);
	if(decision == SPRecapture::ADVANCE)
		return false;
	if(logDecision && GC.getLogging() && GC.getAILogging())
	{
		CvString message;
		message.Format("SP10 %s x=%d y=%d unit=%d step=%d age=%d losses=%d melee=%d fire=%d damage=%d cityhp=%d land=%d ready=%d hp=%d",
			decision == SPRecapture::FORM_LINE ? "FormLine" : decision == SPRecapture::SILENCE_GUNS ? "Suppress" : "NeedGuard",
			city->getX(), city->getY(), occupier, step, site.age, site.reversals, melee, p.fire, p.damage,
			afterCapture, front.occupation.landCover, front.ready, health);
		ai.LogTacticalMessage(message);
	}
	return true;
}

// Record the reason separately from the older value/cost estimate. A
// preparation and a later queue pass can evaluate the same target again.
bool SPDelayOccupation(CvTacticalAI& ai, CvCity* city, const SPFront& front,
	int occupier, int health, int afterCapture, SPCityEntry::Phase phase, bool logDecision)
{
	CvPlayer* player = ai.m_pPlayer;
	const int plot = city->plot()->GetPlotIndex();
	const int losses = player->GetMilitaryAI()->GetSPReversals(plot);
	if(SPDelayRecapture(ai, city, front, occupier, health, afterCapture, phase, logDecision))
		return true;
	if(!losses && !front.occupation.mobile)
		return false;
	const int age = player->GetMilitaryAI()->GetSPLossAge(plot);
	const bool strategic = city->isCapital() || city->IsOriginalCapital() || city->getOriginalOwner() == player->GetID();
	CvUnit* unit = occupier < 0 ? NULL : player->getUnit(occupier);
	const SPFrontline& p = front.pressure;
	const SPOccupation& holding = front.occupation;
	const SPOccupation::Decision decision = holding.Assess(losses, age, strategic, p.adjacent + p.approaching,
		p.fire, p.damage, afterCapture, p.cover, health, unit && unit->getDomainType() == DOMAIN_SEA);
	if(logDecision && GC.getLogging() && GC.getAILogging())
	{
		CvString msg;
		msg.Format("SP8 %s x=%d y=%d unit=%d prepare=%d losses=%d age=%d mobile=%d melee=%d fire=%d damage=%d cityhp=%d cover=%d land=%d relief=%d health=%d",
			decision == SPOccupation::RESET_LINE ? "Reset" : decision == SPOccupation::EXPOSED ? "Exposed" :
			decision == SPOccupation::NO_RELIEF ? "Relief" : "Clear", city->getX(), city->getY(), occupier,
			phase == SPCityEntry::PREPARE ? 1 : 0, losses, age, holding.mobile, p.adjacent + p.approaching, p.fire, p.damage,
			afterCapture, p.cover, holding.landCover, holding.relief, health);
		ai.LogTacticalMessage(msg);
	}
	return decision != SPOccupation::PROCEED;
}

// Match FieldArmy::BlowOn for the plan. The tactical fire support search
// can see units in the fog and ask Lua whether they can attack.
static int SPPlannedBlow(const CvUnit& unit, const CvCity& city)
{
	if(!unit.IsCanAttackWithMove() || unit.isEmbarked())
		return 0;
	const int attack = max(1, unit.GetMaxAttackStrength(unit.plot(), city.plot(), NULL));
	return unit.getCombatDamage(attack, max(1, city.getStrengthValue()), unit.getDamage(), false, false, true);
}

// All close attacks use the same occupation policy. A queued candidate
// may no longer be the unit that reaches the city after a volley or a move.
SPCityEntry::Order SPCheckEntry(CvTacticalAI& ai, CvCity* city, const SPFront& front,
	int id, int health, int post, SPCityEntry::Phase phase, bool planning = false)
{
	CvPlayer* player = ai.m_pPlayer;
	if(!IsSPRivalCity(*city))
		return SPCityEntry::ENTER;
	const SPFrontline& p = front.pressure;
	const int age = SPRecaptureAge(player, city);
	const bool ownLoss = age >= 0 && age < 5;
	const bool home = ownLoss || city->getOriginalOwner() == player->GetID();
	const bool rest = player->GetMilitaryAI()->ShouldSPRegroup(city->getOwner());
	const SPCityEntry policy = { p.adjacent + p.approaching, p.fire, front.occupation.landCover,
		front.ready, p.cover, p.damage, post, ownLoss || SPRecentCity(city), rest };
	CvUnit* unit = id < 0 ? NULL : player->getUnit(id);
	const int remaining = city->GetMaxHitPoints() - city->getDamage();
	const bool finish = unit && (remaining <= 1 || (rest && !home &&
		(planning ? SPPlannedBlow(*unit, *city) :
			EstimateCityAssaultDamage(unit, city->plot(), unit->GetMaxAttackStrength(NULL, city->plot(), NULL))) >= remaining));
	const SPCityEntry::Order action = SPDelayOccupation(ai, city, front, id, health, post, phase, !planning) ?
		SPCityEntry::OCCUPATION : policy.Assess(home, finish, health, unit && unit->getDomainType() == DOMAIN_SEA);
	if(!planning && GC.getLogging() && GC.getAILogging())
	{
		// Turn, attacker, defender, site, unit, phase, decision, regroup,
		// remaining city HP, attacker health, counterattackers and support.
		FILogFile* log = LOGFILEMGR.GetLog("SPCityEntry.csv", FILogFile::kDontTimeStamp);
		log->Msg("%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d",
			GC.getGame().getGameTurn(), player->GetID(), city->getOwner(), city->getX(), city->getY(), id,
			(int)phase, (int)action, (int)rest, remaining, health, policy.melee, p.fire, policy.land, front.ready);
	}
	return action;
}

// Apply to the actual attack queue, including damage-only passes which
// can otherwise send a second wave into the same counterattack.
bool SPContainSiege(CvTacticalAI& ai, CvCity* city, int occupier, const SPFront& inspection)
{
	const SPFrontline& front = inspection.pressure;
	CvPlayer* player = ai.m_pPlayer;
	const int now = GC.getGame().getGameTurn();
	SPSiegeRecord* record = SPSite(ai, city);
	const bool recovering = record && record->Recovering(now);
	const int pressure = SPPressure(player, city);
	const int lostAge = SPRecaptureAge(player, city);
	if(!front.adjacent && !front.approaching && front.fire < 3 && !recovering && pressure < 2 &&
		!(IsSPRivalCity(*city) && player->GetMilitaryAI()->ShouldSPRegroup(city->getOwner())) &&
		(lostAge < 0 || lostAge >= 5) &&
		!player->GetMilitaryAI()->GetSPReversals(city->plot()->GetPlotIndex()))
		return false;
	const PlayerTypes enemy = city->getOwner();
	bool strained = false;
	if(enemy >= 0 && enemy < MAX_MAJOR_CIVS) // never a king: diplomacy has no place for him
	{
		const CvDiplomacyAI& diplo = *player->GetDiplomacyAI();
		const WarStateTypes state = diplo.GetWarState(enemy);
		strained = state == WAR_STATE_NEARLY_DEFEATED || diplo.GetWarDamageLevel(enemy) >= WAR_DAMAGE_LEVEL_MAJOR;
	}
	const int hp = city->GetMaxHitPoints();
	const int afterCapture = max(1, hp - hp * GC.getCITY_CAPTURE_DAMAGE_PERCENT() / 100);
	const int recent = SPRecentReversal(player, city);
	const int value = SPWarObjective::Value(city->getPopulation(), city->isCapital() || city->IsOriginalCapital(),
		city->getOriginalOwner() == player->GetID(), city->getNumWorldWonders() > 0);
	CvUnit* unit = occupier == -1 ? NULL : player->getUnit(occupier);
	int remaining = unit ? unit->GetCurrHitPoints() : 0;
	for(size_t i = 0; unit && i < ai.m_CurrentMoveUnits.size(); ++i)
		if(ai.m_CurrentMoveUnits[i].GetID() == occupier)
		{
			remaining -= ai.m_CurrentMoveUnits[i].GetExpectedSelfDamage();
			break;
		}
	const bool fragile = unit && remaining * 3 < unit->GetMaxHitPoints();
	int cost = SPWarObjective::Cost(front, afterCapture, recent, fragile, strained);
	if(unit && (recovering || pressure))
	{
		// Count only the reserved occupier and shots available from the
		// current tiles, not every unit which could walk up this turn.
		int needed = max(1, hp - city->getDamage());
		needed -= EstimateCityAssaultDamage(unit, city->plot(), unit->GetMaxAttackStrength(NULL, city->plot(), NULL));
		for(size_t i = 0; needed > 0 && i < ai.m_CurrentMoveUnits.size(); ++i)
		{
			CvUnit* shooter = player->getUnit(ai.m_CurrentMoveUnits[i].GetID());
			if(shooter && shooter != unit && !shooter->isDelayedDeath() && !shooter->TurnProcessed() &&
				shooter->canMove() && !shooter->isOutOfAttacks() && !ai.IsInQueuedAttack(shooter) &&
				shooter->IsCanAttackRanged() && shooter->canRangeStrikeAt(city->getX(), city->getY()))
				needed -= shooter->GetRangeCombatDamage(NULL, city, false);
		}
		const int extra = SPAssaultBudget::ExtraCost(pressure, front.cover, fragile, unit->IsCheat(), needed <= 0);
		const int health = 100 * max(0, remaining) / max(1, unit->GetMaxHitPoints());
		const bool hold = recovering && !SPAssaultBudget::CanRenew(health, front.cover,
			front.adjacent + front.approaching + front.fire, pressure, needed <= 0,
			front.Exposed(afterCapture, recent > 0), now - record->pause);
		const bool conserve = pressure >= 2 && (remaining <= 0 || (fragile && needed > 0 && !front.cover));
		if(hold || conserve || (cost <= value && cost + extra > value))
			SPLogCampaign(ai, hold ? "Regroup" : "Conserve", city->plot(), occupier, health, pressure);
		cost += extra;
		if(hold || conserve)
			cost = max(cost, value + 1);
	}
	// During recovery allow ranged support, but do not move a new melee
	// wave up blindly. A fresh adjacent candidate gets its own assessment.
	const int healthAfter = unit ? 100 * max(0, remaining) / max(1, unit->GetMaxHitPoints()) : 100;
	if(SPCheckEntry(ai, city, inspection, occupier, healthAfter, afterCapture, SPCityEntry::QUEUE) != SPCityEntry::ENTER ||
		(recovering && !unit))
		cost = max(cost, value + 1);
	const bool contain = cost > value;
	if(GC.getLogging() && GC.getAILogging())
	{
		CvString message;
		message.Format("SP6 %s x=%d y=%d unit=%d value=%d cost=%d recent=%d cover=%d damage=%d",
			contain ? "Contain" : "Commit", city->getX(), city->getY(), occupier, value, cost, recent, front.cover, front.damage);
		ai.LogTacticalMessage(message);
	}
	return contain;
}

// Return true if the assault must still wait. A support mission invalidates
// both the unit list and its damage forecast, even if the city survived.
bool SPPrepareAssault(CvTacticalAI& ai, CvTacticalTarget& target, CvPlot* center, int& required, int& expected, bool regroupOnly = false)
{
	CvPlayer* player = ai.m_pPlayer;
	if(!IsSPEnemyCity(player, target, center) || ai.PlotAlreadyTargeted(center) != -1)
		return true;
	CvCity* city = center->getPlotCity();
	const int occupier = ChooseSPCapturer(player, center, ai.m_CurrentMoveUnits);
	const SPFront front = SPInspectFront(player, city, occupier);
	const bool recentLoss = SPRecentCity(city) && city->getPreviousOwner() == player->GetID();
	const int hp = city->GetMaxHitPoints();
	const int afterCapture = max(1, hp - hp * GC.getCITY_CAPTURE_DAMAGE_PERCENT() / 100);
	// A setback can justify counterfire even when the visible city is
	// empty. Re-evaluate after any move, and again on the actual queue.
	CvUnit* finisherUnit = occupier < 0 ? NULL : player->getUnit(occupier);
	const int health = finisherUnit ? 100 * finisherUnit->GetCurrHitPoints() / max(1, finisherUnit->GetMaxHitPoints()) : 100;
	const bool stop = SPCheckEntry(ai, city, front, occupier, health, afterCapture, SPCityEntry::PREPARE) != SPCityEntry::ENTER;
	if(!stop && !front.pressure.Exposed(afterCapture, recentLoss))
		return regroupOnly;

	const bool wait = stop || front.pressure.WaitForSupport(recentLoss);
	const bool suppressed = SPCoverFire(ai, center, front, occupier, !recentLoss && !stop, "Suppress");
	if(!suppressed && !wait)
		return regroupOnly;
	if(!suppressed && !stop)
		SPLogFront(ai, "Defer", center, occupier, front);

	if(!IsSPEnemyCity(player, target, center))
		return true;
	if(!suppressed || required <= 1 || front.pressure.StageOutside(afterCapture))
		SPSiegeShot(ai, center, occupier, false);
	if(!IsSPEnemyCity(player, target, center))
		return true;
	SPSiegeShot(ai, center, occupier, true);
	if(!IsSPEnemyCity(player, target, center))
		return true;

	// Do not strip the field army on repeated tactical passes. Stop bringing
	// units forward once there is both an occupier and adequate local cover.
	const SPFront cleared = SPInspectFront(player, center->getPlotCity(), occupier);
	const bool needRelief = stop && !cleared.occupation.landCover && !cleared.ready;
	const int reinforcement = (needRelief || cleared.pressure.NeedsRally(occupier != -1)) ?
		SPRallySiege(ai, center, stop || cleared.pressure.StageOutside(afterCapture)) : -1;
	if(!IsSPEnemyCity(player, target, center) || ai.PlotAlreadyTargeted(center) != -1)
		return true;

	city = center->getPlotCity();
	required = city->GetMaxHitPoints() - city->getDamage();
	target.SetAuxIntData(required);
	ai.m_CurrentMoveCities.clear();
	ai.FindUnitsWithinStrikingDistance(center, 1, 0, required <= 1);
	// The general search also accepts units which could move before shooting.
	// A resumed assault must be legal from the current positions.
	const int finisher = ChooseSPCapturer(player, center, ai.m_CurrentMoveUnits);
	for(std::vector<CvTacticalUnit>::iterator it = ai.m_CurrentMoveUnits.begin(); it != ai.m_CurrentMoveUnits.end(); )
	{
		CvUnit* unit = player->getUnit(it->GetID());
		if(!unit || unit->isDelayedDeath() || unit->TurnProcessed() || !unit->canMove() || unit->isOutOfAttacks() ||
			unit->isFighting() || ai.IsInQueuedAttack(unit) ||
			(it->GetID() != finisher && !(unit->IsCanAttackRanged() && unit->canRangeStrikeAt(center->getX(), center->getY()))))
			it = ai.m_CurrentMoveUnits.erase(it);
		else
			++it;
	}
	expected = ai.ComputeTotalExpectedDamage(&target, center);
	const int ready = ChooseSPCapturer(player, center, ai.m_CurrentMoveUnits);
	const SPFront updated = SPInspectFront(player, city, ready);
	if(ready != -1 && updated.pressure.CanResume(max(1, required), expected, afterCapture) &&
		!SPContainSiege(ai, city, ready, updated))
	{
		required = max(1, required);
		target.SetAuxIntData(required);
		SPLogSiege(ai, "Resume", center, ready, center, required, required);
		return false;
	}
	CvUnit* reserve = reinforcement == -1 ? NULL : player->getUnit(reinforcement);
	if(reserve && !reserve->isDelayedDeath())
		SPHoldPost(ai, reserve->plot(), reinforcement, updated.threat);
	return true;
}

// Prefer an existing blocker between a visible enemy and a friendly city.
// Only fill a gap on friendly soil and never send a second reserve here.
CvPlot* SPScreenPost(CvPlayer* player, CvPlot* center, CvPlot* threat)
{
	CvPlot* best = NULL;
	int danger = MAX_INT;
	for(int dir = 0; dir < NUM_DIRECTION_TYPES; ++dir)
	{
		CvPlot* post = plotDirection(center->getX(), center->getY(), (DirectionTypes)dir);
		if(!post || !post->isVisible(player->getTeam(), false) || post->getOwner() != player->GetID() || post->isCity() || post->isWater() ||
			post->isMountain() || post->isImpassable() || SPDistance(post, threat) != max(1, SPDistance(center, threat) - 1) ||
			post->isVisibleEnemyUnit(player->GetID()))
			continue;
		if(post->getNumDefenders(player->GetID()))
			return post;
		const int value = player->GetPlotDanger(*post);
		if(value < danger)
		{
			best = post;
			danger = value;
		}
	}
	return best;
}

// The best defender reported by the city may be a ship or a unit about to
// leave with its army. Pick an independent land guard we can actually retain.
CvUnit* SPStationedGuard(CvTacticalAI& ai, CvPlot* center)
{
	CvUnit* best = NULL;
	int strength = -1;
	for(int i = 0; i < center->getNumUnits(); ++i)
	{
		CvUnit* unit = center->getUnitByIndex(i);
		if(!unit || unit->getOwner() != ai.m_pPlayer->GetID() || unit->getDomainType() != DOMAIN_LAND ||
			unit->getArmyID() != FFreeList::INVALID_INDEX || CvCivArmies::IsCommanded(*unit) || unit->isFighting() || unit->isCargo() ||
			unit->AI_getUnitAIType() == UNITAI_EXPLORE || ai.IsInQueuedAttack(unit) || !SPOnPost(unit, center))
			continue;
		const int score = unit->GetBaseCombatStrength() * unit->GetCurrHitPoints() / max(1, unit->GetMaxHitPoints());
		if(!best || score > strength || (score == strength && unit->GetID() < best->GetID()))
		{
			strength = score;
			best = unit;
		}
	}
	return best;
}

// If the direct approach is impassable or already occupied by the enemy,
// a newly acquired city can still use a free land screen on a flank.
CvPlot* SPFlankPost(CvPlayer* player, CvPlot* center, CvPlot* threat)
{
	CvPlot* best = NULL;
	int cost = MAX_INT;
	for(int dir = 0; dir < NUM_DIRECTION_TYPES; ++dir)
	{
		CvPlot* post = plotDirection(center->getX(), center->getY(), (DirectionTypes)dir);
		if(!post || !post->isVisible(player->getTeam(), false) || post->isCity() || post->isWater() ||
			post->isMountain() || post->isImpassable() || post->isVisibleEnemyUnit(player->GetID()))
			continue;
		const int distance = SPDistance(post, threat);
		const bool occupied = post->getNumDefenders(player->GetID()) > 0;
		if(distance > max(2, SPDistance(center, threat)) || (!occupied && post->getOwner() != player->GetID()))
			continue;
		const int rank = (occupied ? 0 : 100000) + 10000 * distance + min(9999, player->GetPlotDanger(*post));
		if(rank < cost)
		{
			cost = rank;
			best = post;
		}
	}
	return best;
}

// Recount actual support without running another combat forecast just
// for logging. Count occupied approaches once even on a stacked tile.
int SPRetainedCover(CvPlayer* player, CvPlot* center)
{
	int cover = 0;
	for(int dir = 0; dir < NUM_DIRECTION_TYPES; ++dir)
	{
		CvPlot* post = plotDirection(center->getX(), center->getY(), (DirectionTypes)dir);
		if(!post || post->isCity() || !post->getNumDefenders(player->GetID()))
			continue;
		for(int i = 0; i < post->getNumUnits(); ++i)
		{
			CvUnit* unit = post->getUnitByIndex(i);
			if(unit && unit->getOwner() == player->GetID() && !unit->isCargo() &&
				(unit->getDomainType() == DOMAIN_LAND || unit->getDomainType() == DOMAIN_SEA) &&
				SPOnPost(unit, post) && unit->GetCurrHitPoints() * 2 >= unit->GetMaxHitPoints())
			{
				++cover;
				break;
			}
		}
	}
	return cover;
}

void SPDefendCity(CvTacticalAI& ai, CvCity* city, bool justTaken, bool recheck = false)
{
	CvPlayer* player = ai.m_pPlayer;
	const int turn = GC.getGame().getGameTurn();
	if(!city || city->getOwner() != player->GetID() || city->IsRazing() ||
		(!justTaken && city->GetLastTurnGarrisonAssigned() >= turn))
		return;
	CvPlot* center = city->plot();
	SPFront front = SPInspectFront(player, city, -1);
	const bool recent = justTaken || SPConsolidating(city);
	const int melee = front.pressure.adjacent + front.pressure.approaching;
	const int fire = front.pressure.fire;
	if(!recent && !melee)
		return;

	CvUnit* guard = SPStationedGuard(ai, center);
	const int original = guard ? guard->GetID() : -1;
	const int guardHP = guard ? 100 * guard->GetCurrHitPoints() / max(1, guard->GetMaxHitPoints()) : 0;
	bool sent = false;
	int relief = -1;
	if(SPRelief::NeedsReserve(recent, front.threat != NULL, guard != NULL, guardHP))
	{
		// A late recheck may still post a local guard. Do not start a
		// second march if a distant reserve is already on the way.
		relief = SPSendReserve(ai, center, true, recent && !guard && !recheck, sent, recent ? center : NULL);
		city = center->getPlotCity();
		if(!city || city->getOwner() != player->GetID())
			return;
		if(relief != -1)
		{
			SPLogFront(ai, "Reserve", center, relief, front);
			city->SetLastTurnGarrisonAssigned(turn);
			SPHoldPost(ai, center, relief, front.threat);
			if(!recent)
				return;
		}
		else
			guard = SPStationedGuard(ai, center);
	}

	// A march is not an arrival. Keep the original guard until relief
	// reaches the city. Retain the screen even after a successful handover.
	if(relief == -1 && guard)
	{
		if(justTaken || SPFreeDefender(ai, guard))
		{
			const int id = guard->GetID();
			city->SetLastTurnGarrisonAssigned(turn);
			SPLogFront(ai, recent ? "Hold" : "Garrison", center, id, front);
			SPHoldPost(ai, center, id, front.threat);
		}
		else if(!recent)
			return;
	}

	// Concentrate one extra shot on an immediate counterattacker. The
	// guard may have fired first, so rebuild the threat from the board.
	city = center->getPlotCity();
	if(!city || city->getOwner() != player->GetID())
		return;
	front = SPInspectFront(player, city, -1);
	const SPFrontline& pressure = front.pressure;
	bool shot = false;
	if(recent && front.threat && SPRelief::Counterfire(SPStationedGuard(ai, center) != NULL,
		pressure.adjacent + pressure.approaching, pressure.damage, max(1, city->GetMaxHitPoints() - city->getDamage())))
	{
		shot = SPCoverFire(ai, center, front, -1, false, "Cover");
		city = center->getPlotCity();
		if(!city || city->getOwner() != player->GetID())
			return;
		front = SPInspectFront(player, city, -1);
	}

	int screen = -1;
	if(front.threat && (pressure.adjacent || pressure.approaching) &&
		(recent || (pressure.cover < 2 && (city->getDamage() + pressure.damage) * 2 >= city->GetMaxHitPoints())))
	{
		CvPlot* post = SPScreenPost(player, center, front.threat);
		if(!post && recent)
			post = SPFlankPost(player, center, front.threat);
		if(post)
		{
			UnitHandle blocker = post->getBestDefender(player->GetID());
			if(blocker && SPFreeDefender(ai, blocker.pointer()) && blocker->getDamage() * 2 < blocker->GetMaxHitPoints())
			{
				SPLogFront(ai, "Screen", center, blocker->GetID(), front);
				SPHoldPost(ai, post, blocker->GetID(), front.threat);
			}
			else if(!blocker && !sent && pressure.cover < 2 && city->GetGarrisonedUnit())
			{
				screen = SPSendReserve(ai, post, false, false, sent, recent ? center : NULL);
				if(screen != -1)
				{
					SPLogFront(ai, "Relieve", center, screen, front);
					SPHoldPost(ai, post, screen, front.threat);
				}
			}
		}
	}
	city = center->getPlotCity();
	if(recent && city && city->getOwner() == player->GetID() && GC.getLogging() && GC.getAILogging())
	{
		// Count a reserve only at its verified destination. The guard may
		// be the original conqueror, and is logged separately from arrivals.
		CvUnit* retained = SPStationedGuard(ai, center);
		LOGFILEMGR.GetLog("SPBridgehead.csv", FILogFile::kDontTimeStamp)->Msg(
			"%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d", turn, player->GetID(), city->getPreviousOwner(),
			center->getX(), center->getY(), turn - city->getGameTurnAcquired(), (int)justTaken,
			melee, fire, original, retained ? retained->GetID() : -1, relief, screen, (int)shot,
			SPRetainedCover(player, center));
	}
}

void SPLogWave(CvTacticalAI& ai, const char* action, const SPAssaultWave& wave, CvPlot* plot, int id, int health)
{
	if(!GC.getLogging() || !GC.getAILogging())
		return;
	CvString message;
	message.Format("SP9 %s x=%d y=%d unit=%d hp=%d budget=%d stretch=%d queued=%d sent=%d",
		action, plot->getX(), plot->getY(), id, health, wave.pressure, wave.stretch, wave.queued, wave.sent ? 1 : 0);
	ai.LogTacticalMessage(message);
}

// Make room for fresh troops without moving garrisons or units already
// assigned to an operation. Drain the tactical pool only on verified arrival.
void SPReformLine(CvTacticalAI& ai, int id)
{
	CvPlayer* player = ai.m_pPlayer;
	CvUnit* unit = player->getUnit(id);
	if(!SPFreeDefender(ai, unit, true) || unit->hasMoved() || unit->plot()->isCity() || !unit->ReadyToMove())
		return;

	CvPlot* from = unit->plot();
	const bool outside = !from->IsFriendlyTerritory(player->GetID());
	const int hp = unit->GetCurrHitPoints() * 100 / max(1, unit->GetMaxHitPoints());
	if(!outside && hp > 65)
		return;
	const int danger = player->GetPlotDanger(*from);
	CvCity* failed = hp < 75 ? SPRecoveringFront(ai, from) : NULL;
	// Associate a wounded unit with the front it is actually fighting
	// on. Do not pull an unrelated formation out of a different war.
	const PlayerTypes enemyOwner = from->getOwner();
	const bool rival = enemyOwner == BARBARIAN_PLAYER ? IsSPTribeCity(from->GetCityPurchaseID()) :
		enemyOwner >= 0 && enemyOwner < MAX_MAJOR_CIVS;
	const bool pause = outside && hp <= 70 && rival &&
		GET_TEAM(player->getTeam()).isAtWar(from->getTeam()) && player->GetMilitaryAI()->ShouldSPRegroup(enemyOwner);
	SPAssaultWave strain = {};
	if(outside && hp <= 70)
		strain.stretch = player->GetMilitaryAI()->GetSPFrontStretch(from);
	if(danger <= 0)
	{
		// Rest in place. finishMoves would count as movement and prevent
		// the normal start-of-turn heal. Leave friendly city screens alone.
		// A depleted second echelon can also heal between sieges.
		if((!failed && !pause && !(strain.stretch >= 2 && hp <= 50)) ||
			(failed && SPDistance(from, failed->plot()) <= 2) || SPInContact(player, from) ||
			!unit->canHeal(from) || unit->healRate(from) <= 0)
			return;
		for(int dir = 0; dir < NUM_DIRECTION_TYPES; ++dir)
		{
			CvPlot* nearCity = plotDirection(from->getX(), from->getY(), (DirectionTypes)dir);
			if(nearCity && nearCity->getOwner() == player->GetID() && nearCity->isCity())
				return;
		}
		CvPlot* center = failed ? failed->plot() : from;
		const int pressure = failed ? SPPressure(player, failed) : 0;
		unit->PushMission(unit->canFortify(from) ? CvTypes::getMISSION_FORTIFY() : CvTypes::getMISSION_SKIP());
		ai.UnitProcessed(id);
		if(pause)
			SPLogCampaign(ai, "CampaignHeal", center, id, hp, pressure);
		else if(failed)
			SPLogCampaign(ai, "Rest", center, id, hp, pressure);
		else
			SPLogWave(ai, "Recover", strain, from, id, hp);
		return;
	}
	int enemies = 0, friends = 0;
	bool screening = false;
	for(int dir = 0; dir < NUM_DIRECTION_TYPES; ++dir)
	{
		CvPlot* plot = plotDirection(from->getX(), from->getY(), (DirectionTypes)dir);
		if(!plot || !plot->isVisible(player->getTeam(), false))
			continue;
		CvUnit* enemy = SPVisibleEnemy(player, plot);
		if(enemy)
		{
			++enemies;
			if(outside && hp <= 70 && (enemy->isBarbarian() ? CvBarbarianTribes::FindTribe(*enemy) != NULL :
				enemy->getOwner() >= 0 && enemy->getOwner() < MAX_MAJOR_CIVS))
			{
				const int budget = player->GetMilitaryAI()->GetSPBudgetPressure(enemy->getOwner());
				strain.pressure = max(strain.pressure, budget);
			}
		}
		if(plot->getNumDefenders(player->GetID()))
			++friends;
		if(plot->isCity() && plot->getOwner() == player->GetID())
			screening = true;
	}
	// City bombardment or a second-ring shooter can force a withdrawal
	// even when no melee unit is adjacent. Stay out of another city's screen.
	CvPlot* battle = failed ? failed->plot() : NULL;
	const int pressure = failed ? SPPressure(player, failed) : 0;
	const bool regroup = failed && outside && !screening && SPDistance(from, battle) <= 2 &&
		(hp <= 55 || (pressure >= 2 && hp <= 65));
	const bool rotateFront = SPCityEntry::PullBack(pause, outside, screening, hp);
	const bool disengage = rotateFront || regroup || SPWarObjective::BreakContact(hp, enemies, friends, outside);
	const bool extract = !disengage && !screening && strain.Extract(hp, enemies, friends);
	const bool withdraw = disengage || extract;
	const bool early = hp > 55 && (SPRelief::ScreenRotation(hp, screening, enemies, friends) ||
		(!screening && strain.Relieve(hp, enemies, friends)));
	const bool rotate = early || (enemies > 0 && hp <= 55 && enemies <= friends + 1);
	if(!withdraw && !rotate)
		return;

	// An injured screen must be replaced before the defender leaves. Check
	// every unit of a stack; getBestDefender may be busy or in an army.
	int relief = -1;
	int strength = 0;
	CvPlot* swap = NULL;
	CvPlot* reinforce = NULL;
	if(rotate)
	{
		for(int dir = 0; dir < NUM_DIRECTION_TYPES; ++dir)
		{
			CvPlot* rear = plotDirection(from->getX(), from->getY(), (DirectionTypes)dir);
			if(!rear || rear->isCity() || !rear->getNumDefenders(player->GetID()) || SPInContact(player, rear) ||
				SPProtectSource(player, rear, NULL) || player->GetPlotDanger(*rear) >= danger ||
				!rear->isValidDomainForAction(*unit))
				continue;
			for(int i = 0; i < rear->getNumUnits(); ++i)
			{
				UnitHandle fresh = rear->getUnitByIndex(i);
				if(!fresh || fresh->getOwner() != player->GetID() || !SPFreeDefender(ai, fresh.pointer(), true) ||
					!fresh->ReadyToMove() || fresh->hasMoved() || fresh->isCargo() || fresh->AI_getUnitAIType() == UNITAI_UNKNOWN ||
					fresh->getDomainType() != unit->getDomainType() || fresh->getDamage() * 5 > fresh->GetMaxHitPoints() ||
					fresh->GetBaseCombatStrength() * 4 < unit->GetBaseCombatStrength() * 3 ||
					!from->isValidDomainForAction(*fresh.pointer()) || !fresh->canEnterTerrain(*from))
					continue;
				// Swaps address a plot, not an ID. A normal move into an
				// open slot is also legal for badly wounded front lines.
				const bool canSwap = rear->getNumUnits() == 1 && unit->CanSwapWithUnitHere(*rear);
				const bool canReinforce = !canSwap && unit->canMoveInto(*rear, CvUnit::MOVEFLAG_DESTINATION) &&
					fresh->canMoveInto(*from, CvUnit::MOVEFLAG_DESTINATION) &&
					TurnsToReachTarget(fresh, from, false, false, false, 1) <= 1 &&
					TurnsToReachTarget(UnitHandle(unit), rear, false, false, false, 1) <= 1;
				if(!strain.ReliefReady(hp, 100 * fresh->GetCurrHitPoints() / max(1, fresh->GetMaxHitPoints()), canSwap, canReinforce))
					continue;
				const int score = fresh->GetBaseCombatStrength() + (canSwap ? 10000 : 0);
				if(score > strength)
				{
					strength = score;
					relief = fresh->GetID();
					swap = canSwap ? rear : NULL;
					reinforce = canReinforce ? rear : NULL;
				}
			}
		}
	}

	CvPlot* destination = swap;
	if(reinforce)
	{
		CvUnit* replacement = player->getUnit(relief);
		if(!SPFreeDefender(ai, replacement, true) || replacement->plot() != reinforce ||
			!replacement->canMoveInto(*from, CvUnit::MOVEFLAG_DESTINATION))
			return;
		replacement->PushMission(CvTypes::getMISSION_MOVE_TO(), from->getX(), from->getY());
		replacement = player->getUnit(relief);
		if(!SPOnPost(replacement, from))
		{
			SPLogRelief(ai, "Miss", relief, reinforce, from, replacement ? replacement->plot() : NULL, id);
			return;
		}
		SPHoldPost(ai, from, relief, NULL);
		unit = player->getUnit(id);
		if(!SPOnPost(player->getUnit(relief), from) || !SPFreeDefender(ai, unit, true) ||
			unit->plot() != from || !unit->canMoveInto(*reinforce, CvUnit::MOVEFLAG_DESTINATION))
			return;
		destination = reinforce;
	}
	if(!destination)
	{
		// A city screen or a unit fit to hold must swap directly. Only
		// leave an empty post if disengaging is worthwhile on its own.
		if(screening || !withdraw)
			return;
		std::vector<std::pair<int, int> > choices;
		for(int dx = -2; dx <= 2; ++dx)
		{
			for(int dy = -2; dy <= 2; ++dy)
			{
				CvPlot* rear = plotXYWithRangeCheck(from->getX(), from->getY(), dx, dy, 2);
				if(!rear || rear == from || !rear->isVisible(player->getTeam(), false) || rear->isCity() ||
					rear->isMountain() || rear->isImpassable() || !rear->isValidDomainForAction(*unit) ||
					rear->getNumDefenders(player->GetID()) || rear->isVisibleEnemyUnit(player->GetID()))
					continue;
				if(regroup && SPDistance(rear, battle) <= SPDistance(from, battle))
					continue;
				const int risk = player->GetPlotDanger(*rear);
				if(risk > danger / 2 || SPInContact(player, rear) || !unit->canMoveInto(*rear, CvUnit::MOVEFLAG_DESTINATION))
					continue;
				const int rank = min(100000, risk) * 10 + (rear->IsFriendlyTerritory(player->GetID()) ? 0 : 4) + SPDistance(from, rear);
				choices.push_back(std::make_pair(rank, rear->GetPlotIndex()));
			}
		}
		std::sort(choices.begin(), choices.end());
		for(size_t i = 0; i < choices.size() && i < 4; ++i)
		{
			CvPlot* rear = GC.getMap().plotByIndexUnchecked(choices[i].second);
			if(TurnsToReachTarget(UnitHandle(unit), rear, false, false, false, 1) <= 1)
			{
				destination = rear;
				break;
			}
		}
	}
	if(!destination)
		return;
	const int safe = player->GetPlotDanger(*destination);
	unit->PushMission(swap ? CvTypes::getMISSION_SWAP_UNITS() : CvTypes::getMISSION_MOVE_TO(),
		destination->getX(), destination->getY());
	unit = player->getUnit(id);
	if(!unit || unit->isDelayedDeath() || unit->plot() != destination)
		return;
	unit->finishMoves();
	ai.UnitProcessed(id);

	if(rotateFront)
		SPLogCampaign(ai, "CampaignWithdraw", from, id, hp, pressure);
	else if(regroup && !swap)
		SPLogCampaign(ai, "Retreat", battle, id, hp, pressure);

	if(relief != -1 && SPOnPost(player->getUnit(relief), from))
	{
		if(!reinforce)
			SPHoldPost(ai, from, relief, NULL);
		SPLogRelief(ai, "Handover", relief, destination, from, from, id);
	}
	else
		relief = -1;
	if(GC.getLogging() && GC.getAILogging())
	{
		CvString message;
		const char* action = relief == -1 ? (extract ? "SP9 Extract" : "SP6 Withdraw") :
			(early ? "SP9 Rotate" : "SP6 Rotate");
		message.Format("%s x=%d y=%d unit=%d tx=%d ty=%d relief=%d hp=%d danger=%d safe=%d",
			action, from->getX(), from->getY(), id,
			destination->getX(), destination->getY(), relief, hp, danger, safe);
		ai.LogTacticalMessage(message);
	}
}

void SPRotateWounded(CvTacticalAI& ai)
{
	if(!SPAtWar(ai.m_pPlayer))
		return;
	// UnitProcessed removes IDs from m_CurrentTurnUnits during the pass.
	const std::vector<int> pool(ai.m_CurrentTurnUnits.begin(), ai.m_CurrentTurnUnits.end());
	for(size_t i = 0; i < pool.size(); ++i)
		SPReformLine(ai, pool[i]);
}

void SPDefendFronts(CvTacticalAI& ai, bool freshOnly = false)
{
	CvPlayer* player = ai.m_pPlayer;
	if(!SPAtWar(player))
		return;

	std::vector<std::pair<int, int> > fronts;
	int index;
	for(CvCity* city = player->firstCity(&index); city; city = player->nextCity(&index))
	{
		if(city->IsRazing() || city->GetLastTurnGarrisonAssigned() >= GC.getGame().getGameTurn())
			continue;
		// A generic close attack may not have used the capture-city pass.
		// Before releasing the tactical list, inspect just those new posts.
		if(freshOnly && (city->getGameTurnAcquired() != GC.getGame().getGameTurn() || !SPConsolidating(city)))
			continue;
		const SPFront front = SPInspectFront(player, city, -1);
		const bool recent = SPConsolidating(city) && GET_TEAM(player->getTeam()).isAtWar(GET_PLAYER(city->getPreviousOwner()).getTeam());
		const int hp = max(1, city->GetMaxHitPoints());
		const int priority = front.pressure.Priority(recent, city->GetGarrisonedUnit() != NULL,
			100 * city->getDamage() / hp, 100 * min(hp, front.pressure.damage) / hp);
		if(priority > 0)
			fronts.push_back(std::make_pair(-priority, city->GetID()));
	}
	// IDs break ties deterministically when several cities need the same unit.
	std::sort(fronts.begin(), fronts.end());
	for(size_t i = 0; i < fronts.size(); ++i)
		SPDefendCity(ai, player->getCity(fronts[i].second), freshOnly, freshOnly);
}
}

// Form the extra wave from the units actually in position. A unit can
// contribute one action, even when it has both ranged and melee attacks.
static int SPFormVolley(CvTacticalAI& ai, CvPlot* center, int hp)
{
	CvPlayer* player = ai.m_pPlayer;
	std::vector<CvTacticalUnit>& wave = ai.m_CurrentMoveUnits;
	wave.clear();
	int index;
	for(CvUnit* unit = player->firstUnit(&index); unit; unit = player->nextUnit(&index))
	{
		if(!SPOnStation(ai, unit, center) || !unit->IsCanAttack() || unit->GetLengthMissionQueue() != 0 ||
			(!unit->ReadyToMove() && unit->GetID() != ai.m_SPMuster.line &&
			unit->GetID() != ai.m_SPMuster.escort && unit->GetID() != ai.m_SPMuster.battery))
			continue;
		const bool adjacent = SPDistance(unit->plot(), center) == 1 && CanTakeSPCity(unit) &&
			unit->canMoveInto(*center, CvUnit::MOVEFLAG_ATTACK);
		if(!adjacent && (hp <= 1 || !SPBatteryReady(unit, center)))
			continue;
		CvTacticalUnit candidate;
		candidate.SetID(unit->GetID());
		candidate.SetHealthPercent(unit->GetCurrHitPoints(), unit->GetMaxHitPoints());
		candidate.SetAttackStrength(unit->GetMaxAttackStrength(NULL, center, NULL));
		wave.push_back(candidate);
	}
	const int finisher = ChooseSPCapturer(player, center, wave);
	for(std::vector<CvTacticalUnit>::iterator it = wave.begin(); it != wave.end(); )
	{
		CvUnit* unit = player->getUnit(it->GetID());
		if(it->GetID() != finisher && (hp <= 1 || !SPBatteryReady(unit, center)))
			it = wave.erase(it);
		else
			++it;
	}
	return finisher;
}

static bool SPMusterTarget(CvPlayer* player, CvTacticalTarget& target, CvPlot* center, int acquired)
{
	return IsSPEnemyCity(player, target, center) && center->getPlotCity()->getGameTurnAcquired() == acquired;
}

// Protect cities and rotate wounded units first. Rebuild the target list
// afterwards, since a single support mission can change the board.
void CvTacticalAI::ReassembleSPAssault()
{
	const int now = GC.getGame().getGameTurn();
	if(m_SPMuster.turn == now)
		return;
	CvPlot* center = SPGroupFocus(*this);
	if(!center)
	{
		m_SPMuster.Clear();
		return;
	}
	const PlayerTypes enemy = center->getOwner();
	CvCity* city = center->getPlotCity();
	const int acquired = city->getGameTurnAcquired();
	const bool continuing = SPContinues(*this, city);
	if(!continuing)
		m_SPMuster.Clear();
	m_SPMuster.turn = now;
	m_SPMuster.enemy = enemy;
	m_SPMuster.plot = center->GetPlotIndex();
	m_SPMuster.acquired = acquired;
	m_SPMuster.treaty = GET_TEAM(m_pPlayer->getTeam()).GetTurnMadePeaceTreatyWithTeam(city->getTeam());
	const int hp = max(1, city->GetMaxHitPoints() - city->getDamage());
	const bool resume = m_pPlayer->GetMilitaryAI()->IsSPResuming(enemy);
	const SPSiegeRecord* record = SPSite(*this, city);
	const bool progress = record && record->Advanced(now, hp, city->GetMaxHitPoints());
	const SPFrontline risk = SPInspectFront(m_pPlayer, city, -1).pressure;
	const int post = max(1, city->GetMaxHitPoints() * (100 - GC.getCITY_CAPTURE_DAMAGE_PERCENT()) / 100);
	const bool approach = resume && !risk.Exposed(post, SPRecentCity(city)) &&
		(!record || !record->Recovering(now) || progress || hp == 1);

	CvTacticalTarget target;
	target.Clear();
	target.SetTargetType(AI_TACTICAL_TARGET_CITY);
	target.SetTargetPlayer(enemy);
	target.SetTargetX(center->getX());
	target.SetTargetY(center->getY());
	target.SetAuxIntData(hp);

	SPAssaultGroup group = SPCountGroup(*this, center, -1);
	int arrivals[2] = { -1, -1 };
	int moved = 0, formed = 0;
	SPAssaultGroup::Role previous = SPAssaultGroup::COMPLETE;
	for(int i = 0; i < 2; ++i)
	{
		SPAssaultGroup::Role role = group.Next(approach, hp == 1, previous);
		if(role == SPAssaultGroup::COMPLETE)
			break;
		int assigned = m_SPMuster.Assignment(role);
		const int reserved = moved ? arrivals[0] : -1;
		int id = SPFillGroup(*this, center, role, approach, assigned, reserved);
		if(!SPMusterTarget(m_pPlayer, target, center, acquired))
			break;
		// A blocked approach need not prevent bringing up the missing arm.
		if(id < 0 && !moved && role != SPAssaultGroup::ESCORT)
		{
			role = group.Next(approach, hp == 1, role);
			if(role == SPAssaultGroup::COMPLETE)
				break;
			assigned = m_SPMuster.Assignment(role);
			id = SPFillGroup(*this, center, role, approach, assigned, reserved);
		}
		if(id < 0 || !SPMusterTarget(m_pPlayer, target, center, acquired))
			break;
		CvUnit* arrival = m_pPlayer->getUnit(id);
		if(!arrival || arrival->isDelayedDeath())
			break;
		arrivals[moved++] = id;
		previous = role;
		m_SPMuster.Assign(role, id);
		const int distance = SPDistance(arrival->plot(), center);
		if(distance <= 2)
			++formed;
		if(GC.getLogging() && GC.getAILogging())
			LOGFILEMGR.GetLog("SPAssembly.csv", FILogFile::kDontTimeStamp)->Msg(
				"%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d", now, m_pPlayer->GetID(), enemy,
				center->getX(), center->getY(), (int)role, id, assigned, distance, (int)arrival->canMove(), (int)approach);
		if(i == 0)
			group = SPCountGroup(*this, center, id);
	}

	int expected = 0, shots = 0, finisher = -1;
	bool ordered = false, followup = false;
	if(resume && SPMusterTarget(m_pPlayer, target, center, acquired) && PlotAlreadyTargeted(center) == -1)
	{
		m_CurrentMoveCities.clear();
		m_CurrentAirUnits.clear();
		finisher = SPFormVolley(*this, center, hp);
		expected = ComputeTotalExpectedDamage(&target, center);
		for(size_t i = 0; i < m_CurrentMoveUnits.size(); ++i)
			if(m_CurrentMoveUnits[i].GetID() != finisher)
				shots += m_CurrentMoveUnits[i].GetExpectedTargetDamage();

		if(SPAssaultGroup::Press(hp, expected, shots, finisher >= 0, progress))
		{
			ordered = true;
			ExecuteAttack(&target, center, false, true, expected < hp || finisher < 0);
			// A volley may outperform the forecast. Never race a pending
			// queued strike or issue the same melee order twice.
			if(hp > 1 && (expected < hp || finisher < 0) &&
				SPMusterTarget(m_pPlayer, target, center, acquired) && PlotAlreadyTargeted(center) == -1)
			{
				CvCity* remaining = center->getPlotCity();
				if(remaining->getDamage() + 1 >= remaining->GetMaxHitPoints() && SPFormVolley(*this, center, 1) >= 0)
				{
					target.SetAuxIntData(1);
					ComputeTotalExpectedDamage(&target, center);
					followup = true;
					ExecuteAttack(&target, center, false, true);
				}
			}
			if(center->getOwner() == m_pPlayer->GetID() && center->getPlotCity())
			{
				SPDefendCity(*this, center->getPlotCity(), true);
				DeleteTemporaryZone(center);
			}
		}
		m_CurrentMoveUnits.clear();
	}
	for(int i = 0; i < moved; ++i)
	{
		CvUnit* unit = m_pPlayer->getUnit(arrivals[i]);
		if(unit && !unit->isDelayedDeath() && !unit->TurnProcessed() && !IsInQueuedAttack(unit))
		{
			unit->finishMoves();
			UnitProcessed(arrivals[i]);
		}
	}
	if(GC.getLogging() && GC.getAILogging())
	{
		const int left = center->getOwner() == m_pPlayer->GetID() ? 0 :
			(IsSPEnemyCity(m_pPlayer, target, center) ? max(1, center->getPlotCity()->GetMaxHitPoints() - center->getPlotCity()->getDamage()) : -1);
		LOGFILEMGR.GetLog("SPAssaultGroup.csv", FILogFile::kDontTimeStamp)->Msg(
			"%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d",
			now, m_pPlayer->GetID(), enemy, center->getX(), center->getY(), (int)resume, (int)progress,
			moved, formed, finisher, shots, expected, (int)ordered, hp, left);
		LOGFILEMGR.GetLog("SPCoordination.csv", FILogFile::kDontTimeStamp)->Msg(
			"%d,%d,%d,%d,%d,%d,%d,%d", now, m_pPlayer->GetID(), enemy, center->getX(), center->getY(),
			(int)continuing, (int)approach, (int)followup);
	}
}

bool CvTacticalAI::SPAdvancedAgainst(PlayerTypes enemy) const
{
	const int now = GC.getGame().getGameTurn();
	for(int i = 0; i < SPSiegeHistory::CAPACITY; ++i)
	{
		const SPSiegeRecord& r = m_SPSieges.sites[i];
		// Our own shots of this turn must not hide what the last turn achieved.
		if(r.owner != enemy || r.lastAttack < now - 1)
			continue;
		CvCity* city = SPObservedCity(m_pPlayer, r);
		if(city && r.Advanced(now, max(1, city->GetMaxHitPoints() - city->getDamage()), city->GetMaxHitPoints()))
			return true;
	}
	return false;
}

static bool SPEntryApplies(CvPlayer* player, CvUnit& unit, CvCity& city)
{
	return player && UseSPTactics(player) && unit.getOwner() == player->GetID() &&
		unit.getDomainType() != DOMAIN_AIR && !unit.isNoCapture() &&
		city.plot()->isVisible(player->getTeam(), false) && IsSPRivalCity(city) &&
		GET_TEAM(player->getTeam()).isAtWar(city.getTeam());
}

static SPCityEntry::Order SPEntryOrder(CvTacticalAI& ai, CvUnit& unit, CvCity& city, SPCityEntry::Phase phase, bool planning)
{
	const SPFront front = SPInspectFront(ai.m_pPlayer, &city, unit.GetID());
	const int hp = city.GetMaxHitPoints();
	const int post = max(1, hp - hp * GC.getCITY_CAPTURE_DAMAGE_PERCENT() / 100);
	const int health = 100 * unit.GetCurrHitPoints() / max(1, unit.GetMaxHitPoints());
	return SPCheckEntry(ai, &city, front, unit.GetID(), health, post, phase, planning);
}

SPCityEntry::Order CvTacticalAI::SPAssessEntry(CvUnit& unit, CvCity& city)
{
	if(!m_pPlayer || !m_pPlayer->GetMilitaryAI()->UsesWarArmies() || !city.plot() ||
		!SPEntryApplies(m_pPlayer, unit, city) || city.plot()->getPlotCity() != &city)
		return SPCityEntry::ENTER;
	return SPEntryOrder(*this, unit, city, SPCityEntry::ATTACK, true);
}

// This runs before committing movement or combat. Never veto the advance
// after a won battle: damage, ownership and the combat callback are atomic.
bool CvTacticalAI::DelaySPCityEntry(CvUnit& unit, CvCity& city, bool path)
{
	// With war armies on, the army has already judged the storm. With
	// them off, a hunt for a king still uses the ordinary entry check.
	if(CvCivArmies::IsCommanded(unit) && m_pPlayer && m_pPlayer->GetMilitaryAI()->UsesWarArmies())
		return false;
	if(!SPEntryApplies(m_pPlayer, unit, city))
		return false;
	if(SPEntryOrder(*this, unit, city, path ? SPCityEntry::PATH : SPCityEntry::ATTACK, false) != SPCityEntry::ENTER)
		return true;

	// Charge a close assault only after the final gate, even for a
	// direct order outside the tactical attack queue.
	const int left = max(1, city.GetMaxHitPoints() - city.getDamage());
	if(SPSite(*this, &city, true)->Launch(GC.getGame().getGameTurn(), left, city.GetMaxHitPoints(), true))
		SPLogCampaign(*this, "Renew", city.plot(), unit.GetID(), left, SPPressure(m_pPlayer, &city));
	return false;
}

/// Set up for a turn of tactical moves
void CvTacticalAI::DoTurn()
{
}

// Resolve short attacks before zone assignment disperses the battery.
// Only use units already under tactical control, with a legal shot or
// adjacent attack this turn. No path estimates are counted as damage.
void CvTacticalAI::TryBarbarianBreakthrough()
{
	if (!m_pPlayer->GetMilitaryAI() || !m_pPlayer->GetMilitaryAI()->UsesTribeCampaign()) return;
	const TeamTypes team = m_pPlayer->getTeam();
	CvPlayer& barbs = GET_PLAYER(BARBARIAN_PLAYER);
	if (!GET_TEAM(team).isAtWar(barbs.getTeam()) || !barbs.getNumCities()) return;
	// Keep only plot IDs across combat. A surrender can transfer several
	// cities, remove an entire tribe and free the original defender.
	std::vector<std::pair<int,int> > goals;
	int loop;
	// A king is worth a decisive strike, but distant sightings must not
	// pull the garrison away. Other targets must threaten a nearby city.
	for (CvUnit* enemy = barbs.firstUnit(&loop); enemy; enemy = barbs.nextUnit(&loop))
	{
		CvPlot* plot = enemy->plot();
		if (!plot || plot->isCity() || enemy->isDelayedDeath() || !enemy->IsCombatUnit() ||
			!plot->isVisible(team) || enemy->isInvisible(team, false) ||
			plot->getVisibleEnemyDefender(m_pPlayer->GetID()) != enemy) continue;
		const bool king = CvBarbarianTribes::IsKing(enemy);
		int priority = king ? 3000 : 0;
		int homeLoop;
		for (CvCity* home = m_pPlayer->firstCity(&homeLoop); home; home = m_pPlayer->nextCity(&homeLoop))
		{
			const int distance = plotDistance(home->getX(), home->getY(), plot->getX(), plot->getY());
			if (distance > 3) continue;
			const bool occupier = enemy->IsCanAttackWithMove() && CvBarbarianTribes::CanCapture(*enemy);
			const bool firing = enemy->IsCanAttackRanged() && distance <= enemy->GetRange();
			if (distance > 1 && !firing && (!occupier || distance > enemy->baseMoves())) continue;
			const int urgency = 500 + (3 - distance) * 150 + (home->isCapital() ? 100 : 0) +
				(occupier && distance == 1 ? 500 : 0) + (firing ? 200 : 0) +
				500 * home->getDamage() / std::max(1, home->GetMaxHitPoints());
			priority = std::max(priority, urgency);
		}
		if (priority)
		{
			const int wounds = 100 * enemy->getDamage() / std::max(1, enemy->GetMaxHitPoints());
			goals.push_back(std::make_pair(-priority - wounds, plot->GetPlotIndex()));
		}
	}
	for (CvCity* city = barbs.firstCity(&loop); city; city = barbs.nextCity(&loop))
	{
		if (!city->plot()->isVisible(team)) continue;
		const int damage = 100 * city->getDamage() / std::max(1, city->GetMaxHitPoints());
		goals.push_back(std::make_pair(-damage, city->plot()->GetPlotIndex()));
	}
	std::sort(goals.begin(), goals.end());
	for (size_t g = 0; g < goals.size(); ++g)
	{
		CvPlot* plot = GC.getMap().plotByIndexUnchecked(goals[g].second);
		if (!plot || !plot->isVisible(team) || PlotAlreadyTargeted(plot) != -1) continue;
		CvCity* city = plot->getPlotCity();
		CvUnit* defender = city ? NULL : plot->getVisibleEnemyDefender(m_pPlayer->GetID());
		if (city ? !city->isBarbarian() : (!defender || !defender->isBarbarian() || defender->isDelayedDeath())) continue;
		const bool king = defender && CvBarbarianTribes::IsKing(defender);
		const int x = plot->getX(), y = plot->getY();
		const int hp = city ? city->GetMaxHitPoints() - city->getDamage() : defender->GetCurrHitPoints();
		if (hp <= 0) continue;
		m_CurrentMoveUnits.clear();
		m_CurrentMoveCities.clear();
#if defined(MOD_AI_SMART_V3)
		m_CurrentAirUnits.clear();
#endif
		for (list<int>::const_iterator it = m_CurrentTurnUnits.begin(); it != m_CurrentTurnUnits.end(); ++it)
		{
			CvUnit* unit = m_pPlayer->getUnit(*it);
			if (!unit || !unit->canMove() || unit->isOutOfAttacks() || unit->isDelayedDeath() ||
				unit->TurnProcessed() || !unit->IsCombatUnit() || unit->isEmbarked() || unit->isCargo() ||
				unit->getDomainType() == DOMAIN_AIR || CvCivArmies::IsCommanded(*unit) || unit->HasProvinceOrder() || unit->GetProvinceLevy() >= 0) continue;
			const int range = plotDistance(x, y, unit->getX(), unit->getY());
			if (unit->IsCanAttackRanged())
			{
				if (range > unit->GetRange() || (city && hp <= 1) || (!city && unit->IsCityAttackOnly())) continue;
				if (!unit->canRangeStrikeAt(x, y) && !(unit->canSetUpForRangedAttack(NULL) &&
					unit->getMoves() > GC.getMOVE_DENOMINATOR() && unit->canEverRangeStrikeAt(x, y))) continue;
			}
			else if (range != 1 || unit->isOnlyDefensive() || unit->plot()->isCity() ||
				(city && unit->isNoCapture()) || !unit->canMoveInto(*plot, CvUnit::MOVEFLAG_ATTACK | CvUnit::MOVEFLAG_DESTINATION))
				continue;
			CvTacticalUnit candidate;
			candidate.SetID(*it);
			candidate.SetHealthPercent(unit->GetCurrHitPoints(), unit->GetMaxHitPoints());
			candidate.SetAttackStrength(unit->GetPower());
			m_CurrentMoveUnits.push_back(candidate);
		}
		if (defender) FindCitiesWithinStrikingDistance(plot);
		if (m_CurrentMoveUnits.empty() && m_CurrentMoveCities.empty()) continue;
		CvTacticalTarget target;
		target.Clear();
		target.SetTargetType(city ? AI_TACTICAL_TARGET_CITY : AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT);
		target.SetTargetPlayer(BARBARIAN_PLAYER);
		target.SetTargetX(x);
		target.SetTargetY(y);
		target.SetAuxData(city ? (void*)city : (void*)defender);
		target.SetAuxIntData(hp);
		ComputeTotalExpectedDamage(&target, plot);
		int fire = defender ? ComputeTotalExpectedBombardDamage(UnitHandle(defender)) : 0;
		int melee = 0, best = 0, shooters = 0;
		std::vector<CvTacticalUnit> use;
		for (size_t i = 0; i < m_CurrentMoveUnits.size(); ++i)
		{
			CvTacticalUnit& attack = m_CurrentMoveUnits[i];
			CvUnit* unit = m_pPlayer->getUnit(attack.GetID());
			const int hit = attack.GetExpectedTargetDamage();
			if (!unit || hit <= 0) continue;
			if (unit->IsCanAttackRanged())
			{
				if (city && hit <= std::max(1, city->GetMaxHitPoints() / 50)) continue;
				fire += hit;
				++shooters;
			}
			else
			{
				const int loss = attack.GetExpectedSelfDamage();
				if (loss >= unit->GetCurrHitPoints()) continue;
				if (!king && !city && (hit < loss || unit->GetCurrHitPoints() - loss < unit->GetMaxHitPoints() / 3)) continue;
				melee += hit;
				best = std::max(best, hit);
			}
			use.push_back(attack);
		}
		// Require a viable finisher. A king can be killed by city fire
		// alone, but an exposed city always needs a surviving occupier.
		if (city && (!best || (fire + best < hp && (shooters < 2 ||
			fire <= city->GetHealingPerTurn() || fire + melee < hp)))) continue;
		// Do not send a wave of melee defenders into a losing fight.
		// For a normal raider at most one safe finisher is justified.
		if (defender && fire + (king ? melee : best) < hp) continue;
		bool needMelee = city || fire < hp;
		std::stable_sort(use.begin(), use.end(), [](const CvTacticalUnit& a, const CvTacticalUnit& b)
		{
			return a.GetExpectedTargetDamage() - a.GetExpectedSelfDamage() >
				b.GetExpectedTargetDamage() - b.GetExpectedSelfDamage();
		});
		m_CurrentMoveUnits.clear();
		for (size_t i = 0; i < use.size(); ++i)
		{
			CvUnit* unit = m_pPlayer->getUnit(use[i].GetID());
			if (!unit) continue;
			if (!unit->IsCanAttackRanged())
			{
				if (!needMelee) continue;
				if (defender && !king)
				{
					if (fire + use[i].GetExpectedTargetDamage() < hp) continue;
					needMelee = false;
				}
			}
			m_CurrentMoveUnits.push_back(use[i]);
		}
		ExecuteAttack(&target, plot, false, true);
	}
	m_CurrentMoveCities.clear();
	m_CurrentMoveUnits.clear();
}

/// Update the AI for units
void CvTacticalAI::Update()
{
	AI_PERF_FORMAT("AI-perf.csv", ("Tactical AI, Turn %03d, %s", GC.getGame().getElapsedGameTurns(), m_pPlayer->getCivilizationShortDescription()) );

	if (m_pPlayer && !m_pPlayer->isHuman() && m_pPlayer->GetNationalMilitaryDispatcher())
		m_pPlayer->GetNationalMilitaryDispatcher()->StageSiegeApproach(m_CurrentTurnUnits);

	// Smart war already coordinates attacks against tribal cities.
	if (!UseSPTactics(m_pPlayer)) TryBarbarianBreakthrough();
	if(UseSPTactics(m_pPlayer))
	{
		SPReviewSieges(*this);
		SPDefendFronts(*this);
		SPRotateWounded(*this);
		ReassembleSPAssault();
		SPRebuildSieges(*this);
		SPCoverBatteries(*this);
	}

	FindTacticalTargets();

	// Loop through each dominance zone assigning moves
	ProcessDominanceZones();
}

// TEMPORARY DOMINANCE ZONES

/// Retrieve first temporary dominance zone (follow with calls to GetNextTemporaryZone())
CvTemporaryZone* CvTacticalAI::GetFirstTemporaryZone()
{
	CvTemporaryZone* pRtnValue = NULL;

	m_iCurrentTempZoneIndex = 0;
	if((int)m_TempZones.size() > m_iCurrentTempZoneIndex)
	{
		pRtnValue = &m_TempZones[m_iCurrentTempZoneIndex];
	}

	return pRtnValue;
}

/// Retrieve next temporary dominance zone, NULL if no more (should follow a call to GetFirstTemporaryZone())
CvTemporaryZone* CvTacticalAI::GetNextTemporaryZone()
{
	CvTemporaryZone* pRtnValue = NULL;

	m_iCurrentTempZoneIndex++;
	if((int)m_TempZones.size() > m_iCurrentTempZoneIndex)
	{
		pRtnValue = &m_TempZones[m_iCurrentTempZoneIndex];
	}

	return pRtnValue;
}

/// Add a temporary dominance zone around a short-term target
void CvTacticalAI::AddTemporaryZone(CvTemporaryZone zone)
{
	m_TempZones.push_back(zone);
}

/// Remove a temporary dominance zone we no longer need to track
void CvTacticalAI::DeleteTemporaryZone(CvPlot* pPlot)
{
	FStaticVector<CvTemporaryZone, SAFE_ESTIMATE_NUM_TEMP_ZONES, true, c_eCiv5GameplayDLL, 0> zonesCopy;

	// Copy zones over
	zonesCopy = m_TempZones;

	m_TempZones.clear();

	// Copy back to original vector any whose coords don't match
	for(unsigned int iI = 0; iI < zonesCopy.size(); iI++)
	{
		if(zonesCopy[iI].GetX() != pPlot->getX() ||
		        zonesCopy[iI].GetY() != pPlot->getY())
		{
			m_TempZones.push_back(zonesCopy[iI]);
		}
	}
}

/// Remove temporary zones that have expired
void CvTacticalAI::DropObsoleteZones()
{
	FStaticVector<CvTemporaryZone, SAFE_ESTIMATE_NUM_TEMP_ZONES, true, c_eCiv5GameplayDLL, 0> zonesCopy;

	// Copy zones over
	zonesCopy = m_TempZones;

	m_TempZones.clear();

	// Copy back to original vector any that haven't expired
	for(unsigned int iI = 0; iI < zonesCopy.size(); iI++)
	{
		if(zonesCopy[iI].GetLastTurn() >= GC.getGame().getGameTurn())
		{
			m_TempZones.push_back(zonesCopy[iI]);
		}
	}
}

/// Is this a city that an operation just deployed in front of?
bool CvTacticalAI::IsTemporaryZoneCity(CvCity* pCity)
{
	for(unsigned int iI = 0; iI < m_TempZones.size(); iI++)
	{
		if(m_TempZones[iI].GetX() == pCity->getX() &&
		        m_TempZones[iI].GetY() == pCity->getY() &&
		        m_TempZones[iI].GetTargetType() == AI_TACTICAL_TARGET_CITY)
		{
			return true;
		}
	}
	return false;
}

/// Reset all data on queued attacks for a new turn
void CvTacticalAI::InitializeQueuedAttacks()
{
	m_QueuedAttacks.clear();
	m_iCurrentSeriesID = 0;
}

namespace
{
bool SPUnitTarget(CvTacticalTarget& target)
{
	const AITacticalTargetType type = target.GetTargetType();
	return type == AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT || type == AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT ||
		type == AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT;
}

// Mirror Attack(), AttackRanged()/AttackAir() and CvCity::rangeStrike(). A plot's
// first visible unit need not be its defender, even for two attacks in the same turn.
CvUnit* SPStrikeDefender(CvPlayer* player, CvPlot* plot, CvUnit* unit, CvCity* city, bool ranged)
{
	if(!plot || plot->isCity() || !plot->isVisible(player->getTeam(), false))
		return NULL;
	CvUnit* defender = city ? city->rangedStrikeTarget(plot) :
		ranged ? unit->airStrikeTarget(*plot, true) :
		plot->getBestDefender(NO_PLAYER, player->GetID(), unit, true).pointer();
	if(!defender || defender->isDelayedDeath() || defender->IsDead() || !defender->IsCanDefend() ||
		!GET_TEAM(player->getTeam()).isAtWar(defender->getTeam()))
		return NULL;
	return defender;
}

bool SPApproachOpen(CvUnit* unit, CvPlot* post)
{
	return post && post->isVisible(unit->getTeam(), false) && unit->canMoveInto(*post, CvUnit::MOVEFLAG_DESTINATION) &&
		TurnsToReachTarget(UnitHandle(unit), post, false, false, false, 0) == 0;
}

// Estimate the first *visible* defensive shot in combat's direction order.
// The combat resolver may search fogged tiles and invoke Lua permission hooks.
// A forecast must do neither. A stack mate may be the actual recipient.
int SPVisibleSupportDamage(CvUnit* attacker, CvUnit* defender)
{
	CvPlot* from = attacker->plot();
	if(GC.getFIRE_SUPPORT_DISABLED() == 1 || from->isCity())
		return 0;
	for(int d = 0; d < NUM_DIRECTION_TYPES; ++d)
	{
		CvPlot* post = plotDirection(defender->getX(), defender->getY(), (DirectionTypes)d);
		if(!post || !post->isVisible(attacker->getTeam(), false))
			continue;
		for(int i = 0; i < post->getNumUnits(); ++i)
		{
			CvUnit* gun = post->getUnitByIndex(i);
			if(!gun || gun->isInvisible(attacker->getTeam(), false) || gun->getOwner() != defender->getOwner() ||
				gun->isDelayedDeath() || !gun->canRangeStrike() || !gun->canEverRangeStrikeAt(from->getX(), from->getY()))
				continue;
			CvUnit* recipient = gun->airStrikeTarget(*from, true);
			if(!recipient)
				continue;
#if defined(MOD_API_UNIT_CANNOT_BE_RANGED_ATTACKED)
			if(recipient->IsCannotBeRangedAttacked())
				continue;
#endif
			return recipient == attacker ? gun->GetRangeCombatDamage(attacker, NULL, false) : 0;
		}
	}
	return 0;
}

struct SPStrike
{
	CvUnit* defender;
	int attack, defense, damage, loss, enemySupport, ownSupport;
};

// No random rolls. After staging the units and again at dispatch, recompute
// from the actual hex, including river, flank and defender-specific promotions.
bool SPPreviewStrike(CvPlayer* player, CvPlot* plot, CvUnit* unit, CvCity* city, bool ranged,
	CvPlot* from, SPStrike& hit)
{
	if(!city && (!unit || unit->isDelayedDeath() || unit->isOutOfAttacks() || !unit->canMove() || unit->IsCityAttackOnly()))
		return false;
	CvUnit* defender = SPStrikeDefender(player, plot, unit, city, ranged);
	if(!defender)
		return false;
	hit.defender = defender;
	if(ranged && !city && unit->getDomainType() == DOMAIN_AIR)
	{
		// Base air strike only. Interception is resolved separately.
		hit.damage = unit->GetAirCombatDamage(defender, NULL, false);
		hit.loss = defender->GetAirStrikeDefenseDamage(unit, false);
		return hit.damage > 0;
	}
	if(city || ranged)
	{
		hit.damage = city ? city->rangeCombatDamage(defender, NULL, false) : unit->GetRangeCombatDamage(defender, NULL, false);
		return hit.damage > 0;
	}
	if(!from || SPDistance(from, plot) != 1 || !unit->IsCanAttackWithMove())
		return false;
	if(from == unit->plot() && (!unit->IsCanAttackWithMoveNow() || !unit->canMoveInto(*plot, CvUnit::MOVEFLAG_ATTACK)))
		return false;

	hit.attack = unit->GetMaxAttackStrength(from, plot, defender);
	hit.defense = defender->GetMaxDefenseStrength(plot, unit);
	if(unit->isRangedSupportFire() && unit->airStrikeTarget(*plot, true) == defender)
	{
		hit.ownSupport = unit->GetRangeCombatDamage(defender, NULL, false, 0, true);
		if(hit.ownSupport >= defender->GetCurrHitPoints())
		{
			hit.damage = hit.ownSupport;
			return true;
		}
	}
	if(from == unit->plot())
	{
		hit.enemySupport = SPVisibleSupportDamage(unit, defender);
		if(hit.enemySupport >= unit->GetCurrHitPoints())
			return false;
	}
	// Quick combat generates the melee roll before defensive fire. Animated
	// combat queues a fresh melee attack after that shot has resolved.
	const int wounds = unit->getDamage() + (CvPreGame::quickCombat() ? 0 : hit.enemySupport);
	hit.damage = hit.ownSupport + unit->getCombatDamage(hit.attack, hit.defense, wounds, false, false, false);
	hit.loss = hit.enemySupport + defender->getCombatDamage(hit.defense, hit.attack, defender->getDamage() + hit.ownSupport, false, false, false);
	return hit.damage > 0;
}

bool SPReadyStrike(CvPlayer* player, CvTacticalTarget& target, CvPlot* plot, CvUnit* unit, CvCity* city,
	bool ranged, SPStrike& hit)
{
	if(!SPPreviewStrike(player, plot, unit, city, ranged, city ? city->plot() : unit->plot(), hit) ||
		hit.defender->GetIDInfo() != target.GetSPFocus())
		return false;
	if(city)
		return city->canRangeStrikeAt(plot->getX(), plot->getY());
	if(ranged && !unit->canRangeStrikeAt(plot->getX(), plot->getY()))
		return false;
	return (!target.SPMustSurvive() || hit.loss < unit->GetCurrHitPoints()) &&
		(!target.SPMustTradeEvenly() || hit.damage >= hit.loss);
}

// Safe and protected bombardments build their own queue outside ExecuteAttack.
// Lock its focus to the first shot and re-evaluate it in LaunchAttack too.
bool SPBindBombard(CvPlayer* player, CvTacticalTarget& target, CvPlot* plot, CvUnit* unit)
{
	if(!UseSPTactics(player) || !SPUnitTarget(target))
		return true;
	CvUnit* defender = SPStrikeDefender(player, plot, unit, NULL, true);
	if(!defender)
		return false;
	if(target.GetSPFocus().isInvalid())
		target.SetSPFocus(defender->GetIDInfo());
	return defender->GetIDInfo() == target.GetSPFocus();
}

void SPLogStrike(CvPlayer* player, CvPlot* plot, CvUnit* unit, CvCity* city, bool ranged, bool first, const SPStrike& hit)
{
	if(!GC.getLogging() || !GC.getAILogging())
		return;
	CvUnit* head = plot->getVisibleEnemyDefender(player->GetID());
	CvPlot* from = city ? city->plot() : unit->plot();
	const int oldStrength = ranged || city ? 0 : unit->GetMaxAttackStrength(NULL, plot, NULL);
	// turn, attacker, site, old defender, actual pairing, city/ranged/initial,
	// origin, old/new attack strength, defense, damage, loss, enemy/own support.
	FILogFile* log = LOGFILEMGR.GetLog("SPUnitPreview.csv", FILogFile::kDontTimeStamp);
	log->Msg("%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d",
		GC.getGame().getGameTurn(), player->GetID(), city ? city->GetID() : unit->GetID(), plot->getX(), plot->getY(),
		head ? head->getOwner() : NO_PLAYER, head ? head->GetID() : -1, hit.defender->getOwner(), hit.defender->GetID(),
		(int)(city != NULL), (int)ranged, (int)first, from->getX(), from->getY(), oldStrength, hit.attack, hit.defense,
		hit.damage, hit.loss, hit.enemySupport, hit.ownSupport);
}
}

/// Queue up the attack - return TRUE if first attack on this target
bool CvTacticalAI::QueueAttack(void* pAttacker, CvTacticalTarget* pTarget, bool bRanged, bool bCityAttack)
{
	bool bRtnValue = true;
	CvQueuedAttack attack;
	int iSeriesID;
	CvPlot* pTargetPlot = GC.getMap().plot(pTarget->GetTargetX(), pTarget->GetTargetY());
	CvPlot* pFromPlot;

	// Can we find this target in the queue, if so what is its series ID
	int iTempSeriesID = PlotAlreadyTargeted(pTargetPlot);

	if(iTempSeriesID == -1)
	{
		m_iCurrentSeriesID++;
		iSeriesID = m_iCurrentSeriesID;
	}
	else
	{
		iSeriesID = iTempSeriesID;
		bRtnValue = false;
	}

	attack.SetAttacker(pAttacker);
	attack.SetTarget(pTarget);
	attack.SetSeriesID(iSeriesID);
	attack.SetRanged(bRanged);
	attack.SetCityAttack(bCityAttack);
	m_QueuedAttacks.push_back(attack);

	if(GC.getLogging() && GC.getAILogging())
	{
		CvString strMsg;
		CvString strTemp;
		if(bCityAttack)
		{
			strTemp = ((CvCity*)pAttacker)->getName();
			pFromPlot = ((CvCity*)pAttacker)->plot();
		}
		else
		{
			CvUnit* pkAttackingUnit = static_cast<CvUnit*>(pAttacker);
			strTemp = pkAttackingUnit->getUnitInfo().GetDescription();
			pFromPlot = ((CvUnit*)pAttacker)->plot();
		}
		strMsg.Format("Queued attack with %s, To X: %d, To Y: %d, From X: %d, From Y: %d", strTemp.GetCString(), pTarget->GetTargetX(), pTarget->GetTargetY(), pFromPlot->getX(), pFromPlot->getY());
		LogTacticalMessage(strMsg);
	}

	return bRtnValue;
}

/// Pushes the mission to launch an attack and logs this activity
void CvTacticalAI::LaunchAttack(void* pAttacker, CvTacticalTarget* pTarget, bool bFirstAttack, bool bRanged, bool bCityAttack)
{
	CvCity* pCity = NULL;
	UnitHandle pUnit;

	if(bCityAttack)
	{
		pCity = (CvCity*)pAttacker;
	}
	else
	{
		pUnit = UnitHandle((CvUnit*)pAttacker);
	}

	if(UseSPTactics(m_pPlayer) && SPUnitTarget(*pTarget))
	{
		CvPlot* plot = GC.getMap().plot(pTarget->GetTargetX(), pTarget->GetTargetY());
		SPStrike hit = {};
		if(!SPReadyStrike(m_pPlayer, *pTarget, plot, pUnit.pointer(), pCity, bRanged, hit))
		{
			// Damage can change the best defender. Release this attacker and
			// give the next one its own check against the original focus.
			CombatResolved(pAttacker, false, bCityAttack);
			return;
		}
		SPLogStrike(m_pPlayer, plot, pUnit.pointer(), pCity, bRanged, bFirstAttack, hit);
	}

	if(!bCityAttack && pTarget->GetTargetType() == AI_TACTICAL_TARGET_CITY && UseSPTactics(m_pPlayer))
	{
		CvPlot* plot = GC.getMap().plot(pTarget->GetTargetX(), pTarget->GetTargetY());
		const bool stillHostile = IsSPEnemyCity(m_pPlayer, *pTarget, plot);
		const bool spent = pUnit->isDelayedDeath() || !pUnit->canMove() || pUnit->isOutOfAttacks();
		const bool atMinimum = stillHostile && plot->getPlotCity()->getDamage() + 1 >= plot->getPlotCity()->GetMaxHitPoints();
		bool hold = false;
		if(stillHostile && !spent && !bRanged && pUnit->getDomainType() != DOMAIN_AIR)
		{
			CvCity* city = plot->getPlotCity();
			const SPFront front = SPInspectFront(m_pPlayer, city, pUnit->GetID());
			const int hp = city->GetMaxHitPoints();
			const int post = max(1, hp - hp * GC.getCITY_CAPTURE_DAMAGE_PERCENT() / 100);
			const int health = 100 * pUnit->GetCurrHitPoints() / max(1, pUnit->GetMaxHitPoints());
			hold = SPCheckEntry(*this, city, front, pUnit->GetID(), health, post, SPCityEntry::DISPATCH) != SPCityEntry::ENTER;
		}
		if(!stillHostile || spent || (bRanged && atMinimum) || hold)
		{
			if(!spent)
				pUnit->SetTurnProcessed(false);
			CombatResolved(pAttacker, !stillHostile, false);
			return;
		}
	}

	if(GC.getLogging() && GC.getAILogging())
	{
		CvString strMsg;
		CvString strTemp;
		int iX, iY;

		if(bCityAttack)
		{
			strTemp = pCity->getName();
			iX = pCity->getX();
			iY = pCity->getY();
		}
		else
		{
			strTemp = pUnit->getUnitInfo().GetDescription();
			iX = pUnit->getX();
			iY = pUnit->getY();
		}

		if(bRanged)
		{
			if(bFirstAttack)
			{
				strMsg.Format("Made initial ranged attack with %s, at X: %d, Y: %d, vs. target at X: %d, Y: %d", strTemp.GetCString(), iX, iY, pTarget->GetTargetX(), pTarget->GetTargetY());
			}
			else
			{
				strMsg.Format("Made follow-on ranged attack with %s, at X: %d, Y: %d, vs. target at X: %d, Y: %d", strTemp.GetCString(), iX, iY, pTarget->GetTargetX(), pTarget->GetTargetY());
			}
		}
		else
		{
			if(bFirstAttack)
			{
				strMsg.Format("Made initial attack with %s, at X: %d, Y: %d, vs. target at X: %d, Y: %d", strTemp.GetCString(), iX, iY, pTarget->GetTargetX(), pTarget->GetTargetY());
			}
			else
			{
				strMsg.Format("Made follow-on attack with %s, at X: %d, Y: %d, vs. target at X: %d, Y: %d", strTemp.GetCString(), iX, iY, pTarget->GetTargetX(), pTarget->GetTargetY());
			}
		}

		LogTacticalMessage(strMsg);
	}

	// Attack AFTER logging since our attacker could die
	if(bCityAttack)
	{
		pCity->doTask(TASK_RANGED_ATTACK, pTarget->GetTargetX(), pTarget->GetTargetY(), 0);
	}
	else
	{
		CvAssertMsg(pUnit->getMoves() > 0, "Tactical AI is going to push a mission on the queue to attack, but the unit is out of moves.");
		CvAssertMsg(!pUnit->isOutOfAttacks(), "Tactical AI is going to push a mission on the queue to attack, but the unit is out of attacks.");

		const int attackerID = pUnit->GetID();
		bool bSendAttack = pUnit->getMoves() > 0 && !pUnit->isOutOfAttacks();
		if(bSendAttack)
		{
			auto x = pTarget->GetTargetX();
			auto y = pTarget->GetTargetY();
			auto* pPlot = GC.getMap().plot(x, y);
			if((bRanged || pUnit->getDomainType() == DOMAIN_AIR) && UseSPTactics(m_pPlayer) &&
				pTarget->GetTargetType() == AI_TACTICAL_TARGET_CITY && IsSPEnemyCity(m_pPlayer, *pTarget, pPlot) && IsSPRivalCity(*pPlot->getPlotCity()))
			{
				CvCity* city = pPlot->getPlotCity();
				const int hp = max(1, city->GetMaxHitPoints() - city->getDamage());
				SPSiegeRecord* record = SPSite(*this, city, true);
				record->Launch(GC.getGame().getGameTurn(), hp, city->GetMaxHitPoints(), false);
			}
			if(bRanged && pUnit->getDomainType() != DOMAIN_AIR)	// Air attack is ranged, but it goes through the 'move to' mission.
			{
				bool bRangedUnitShouldMeleeAttack = false;
				if(MOD_SP_SMART_AI && pPlot && !pUnit->isOnlyDefensive())
				{
					//if we can capture this city
					if (pPlot->isCity() && pPlot->getPlotCity() != nullptr)
					{
						CvCity* dCity = pPlot->getPlotCity();
						//the city is already very weak(simplified calculation)
						if(dCity != nullptr && (1 + dCity->getDamage() >= dCity->GetMaxHitPoints()))
						{
							bRangedUnitShouldMeleeAttack = true;
						}
					}
				}
				if (bRangedUnitShouldMeleeAttack)
				{
					pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), pTarget->GetTargetX(), pTarget->GetTargetY());
				}
				else
				{
					pUnit->PushMission(CvTypes::getMISSION_RANGE_ATTACK(), pTarget->GetTargetX(), pTarget->GetTargetY());
				}
			}
			//else if (pUnit->canNuke(NULL)) // NUKE tactical attack (ouch)
			//{
			//	pUnit->PushMission(CvTypes::getMISSION_NUKE(), pTarget->GetTargetX(), pTarget->GetTargetY());
			//}
			else
			{
				pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), pTarget->GetTargetX(), pTarget->GetTargetY());
			}
		}

		// Make sure we did make an attack, if not we should take out this unit from the queue
		// A mission can resolve combat and remove the attacker synchronously.
		if(SP_SMART_WAR_AI_ON)
		{
			pUnit = m_pPlayer->getUnit(attackerID);
			if(!pUnit || pUnit->isDelayedDeath())
				return;
		}
		if(!bSendAttack || (!pUnit->isOutOfAttacks() && !pUnit->isFighting()))
		{
			pUnit->SetTurnProcessed(false);
			CombatResolved(pAttacker, false, bCityAttack);
		}
	}
}

static bool IsLiveQueuedUnit(CvPlayer* player, void* attacker)
{
	int index;
	for(CvUnit* unit = player->firstUnit(&index); unit; unit = player->nextUnit(&index))
		if(unit == attacker)
			return !unit->isDelayedDeath();
	return false;
}

/// Handles notification that an attack has been resolved (so can queue another)
void CvTacticalAI::CombatResolved(void* pAttacker, bool bVictorious, bool bCityAttack, bool bRangedResult)
{
	int iSeriesID = 0;
	bool bFoundIt = false;

	CvCity* pCity = NULL;
	UnitHandle pUnit;

	if(bCityAttack)
	{
		pCity = (CvCity*)pAttacker;
	}
	else
	{
		pUnit = UnitHandle((CvUnit*)pAttacker);
	}

	if(m_QueuedAttacks.size() > 0)
	{
		std::list<CvQueuedAttack>::iterator nextToErase, nextInList;
		nextToErase = m_QueuedAttacks.begin();

		// Find first attack with this unit/city
		while(nextToErase != m_QueuedAttacks.end())
		{
			if(nextToErase->GetAttacker() == pAttacker)
			{
				iSeriesID = nextToErase->GetSeriesID();
				bFoundIt = true;
				break;
			}
			nextToErase++;
		}

		// Couldn't find it ... could have been an accidental attack moving to deploy near a target
		// So safe to ignore these
		if(!bFoundIt)
		{
			return;
		}

		// A musket's opening shot and melee are a single queued attack.
		// Advancing on the shot can launch the next unit recursively before
		// melee even starts. A lethal opening shot has no melee callback.
		if(bRangedResult && !bVictorious && !bCityAttack && !nextToErase->IsRanged() &&
			UseSPTactics(m_pPlayer) && SPUnitTarget(*nextToErase->GetTarget()) && pUnit->isRangedSupportFire())
			return;

		// If this attacker gets multiple attacks, release him to be processed again
		if(!bCityAttack && (pUnit->canMoveAfterAttacking() || !pUnit->isOutOfAttacks()) && pUnit->getMoves() > 0)
		{
			pUnit->SetTurnProcessed(false);
		}

		// If victorious, dump follow-up attacks
		if(bVictorious)
		{
			bool bFirst = true;
			while(nextToErase != m_QueuedAttacks.end() && nextToErase->GetSeriesID() == iSeriesID)
			{
				// Only the first unit being erased is done for the turn
				if(!bFirst && !nextToErase->IsCityAttack() &&
					(!UseSPTactics(m_pPlayer) || IsLiveQueuedUnit(m_pPlayer, nextToErase->GetAttacker())))
				{
					UnitHandle pAbortUnit((CvUnit*)nextToErase->GetAttacker());
					pAbortUnit->SetTurnProcessed(false);
				}
				nextToErase = m_QueuedAttacks.erase(nextToErase);
				bFirst = false;
			}
		}

		// Otherwise look for a follow-up attack
		else
		{
			nextInList = nextToErase;
			nextInList++;
			// A previous strike can remove another unit in the same series.
			while(nextInList != m_QueuedAttacks.end() && nextInList->GetSeriesID() == iSeriesID &&
				!nextInList->IsCityAttack() && UseSPTactics(m_pPlayer) && !IsLiveQueuedUnit(m_pPlayer, nextInList->GetAttacker()))
				nextInList = m_QueuedAttacks.erase(nextInList);

			// Matching IDs, we have a follow-up attack
			if(nextInList != m_QueuedAttacks.end() && nextInList->GetSeriesID() == nextToErase->GetSeriesID())
			{
				// Calling LaunchAttack can be recursive if the launched combat is resolved immediately.
				// We'll make a copy of the iterator's contents before erasing.  This is not technically needed because
				// the current queue is a std::list and iterators don't invalidate on erase, but we'll be safe, in case
				// the container type changes.
				CvQueuedAttack kAttack(*nextInList);
				m_QueuedAttacks.erase(nextToErase);
				LaunchAttack(kAttack.GetAttacker(), kAttack.GetTarget(), false /*bFirst*/, kAttack.IsRanged(), kAttack.IsCityAttack());
			}
			else
			{
				m_QueuedAttacks.erase(nextToErase);
			}
		}
	}

	return;
}

/// Do we already have a queued attack running on this plot? Return series ID if yes, -1 if no.
int CvTacticalAI::PlotAlreadyTargeted(CvPlot* pPlot)
{
	if(m_QueuedAttacks.size() > 0)
	{
		std::list<CvQueuedAttack>::iterator it;
		for(it = m_QueuedAttacks.begin(); it != m_QueuedAttacks.end(); it++)
		{
			if(it->GetTarget()->GetTargetX() == pPlot->getX() &&
			        it->GetTarget()->GetTargetY() == pPlot->getY())
			{
				return it->GetSeriesID();
			}
		}
	}
	return -1;
}

/// Is this unit waiting to get its turn to attack?
bool CvTacticalAI::IsInQueuedAttack(const CvUnit* pUnit)
{
	if(m_QueuedAttacks.size() > 0)
	{
		std::list<CvQueuedAttack>::iterator it;
		for(it = m_QueuedAttacks.begin(); it != m_QueuedAttacks.end(); it++)
		{
			if(it->GetAttacker() == pUnit)
			{
				return true;
			}
		}
	}
	return false;
}

/// Is this unit waiting to get its turn to attack?
bool CvTacticalAI::IsCityInQueuedAttack(const CvCity* pAttackCity)
{
	if(m_QueuedAttacks.size() > 0)
	{
		std::list<CvQueuedAttack>::iterator it;
		for(it = m_QueuedAttacks.begin(); it != m_QueuedAttacks.end(); it++)
		{
			if(it->IsCityAttack() && it->GetAttacker() == (void*)pAttackCity)
			{
				return true;
			}
		}
	}
	return false;
}

/// Is this unit waiting to get its turn to attack?
int CvTacticalAI::NearXQueuedAttacks(const CvPlot* pPlot, const int iRange)
{
	int iNearbyAttacks = 0;

	if(m_QueuedAttacks.size() > 0)
	{
		std::list<CvQueuedAttack>::iterator it;
		for(it = m_QueuedAttacks.begin(); it != m_QueuedAttacks.end(); it++)
		{
			int iDistance;
			iDistance = plotDistance(pPlot->getX(), pPlot->getY(), it->GetTarget()->GetTargetX(), it->GetTarget()->GetTargetY());
			if(iDistance <= iRange)
			{
				iNearbyAttacks++;
			}
		}
	}
	return iNearbyAttacks;
}

// PRIVATE METHODS

/// Establish postures for each dominance zone (taking into account last posture)
void CvTacticalAI::UpdatePostures()
{
	CvTacticalDominanceZone* pZone;
	AITacticalPosture eLastPosture, eNewPosture;

	m_NewPostures.clear();

	// Loop through all the zones we have this turn
	for(int iI = 0; iI < m_pMap->GetNumZones(); iI++)
	{
		pZone = m_pMap->GetZone(iI);

		// Check to make sure we want to use this zone
		if(UseThisDominanceZone(pZone))
		{
			int iCityID = -1;
			if(pZone->GetClosestCity() != NULL)
			{
				iCityID = pZone->GetClosestCity()->GetID();
			}

			eLastPosture = FindPosture(pZone);
			eNewPosture = SelectPosture(pZone, eLastPosture);
			m_NewPostures.push_back(CvTacticalPosture(pZone->GetOwner(), pZone->IsWater(), iCityID, eNewPosture));

			if(GC.getLogging() && GC.getAILogging() && eNewPosture != AI_TACTICAL_POSTURE_NONE)
			{
				CvString szPostureMsg;
				szPostureMsg.Format("Zone ID: %d, ", pZone->GetDominanceZoneID());
				switch(eNewPosture)
				{
				case AI_TACTICAL_POSTURE_SIT_AND_BOMBARD:
					szPostureMsg += "Sit and Bombard";
					break;
				case AI_TACTICAL_POSTURE_ATTRIT_FROM_RANGE:
					szPostureMsg += "Attrit from Range";
					break;
				case AI_TACTICAL_POSTURE_EXPLOIT_FLANKS:
					szPostureMsg += "Exploit Flanks";
					break;
				case AI_TACTICAL_POSTURE_STEAMROLL:
					szPostureMsg += "Steamroll";
					break;
				case AI_TACTICAL_POSTURE_SURGICAL_CITY_STRIKE:
					szPostureMsg += "Surgical City Strike";
					break;
				case AI_TACTICAL_POSTURE_HEDGEHOG:
					szPostureMsg += "Hedgehog";
					break;
				case AI_TACTICAL_POSTURE_COUNTERATTACK:
					szPostureMsg += "Counterattack";
					break;
				case AI_TACTICAL_POSTURE_WITHDRAW:
					szPostureMsg += "Withdraw";
					break;
				case AI_TACTICAL_POSTURE_SHORE_BOMBARDMENT:
					szPostureMsg += "Shore Bombardment";
					break;
				}
				LogTacticalMessage(szPostureMsg);
			}
		}
	}

	// New postures become current ones
	m_Postures.clear();
	m_Postures = m_NewPostures;
}

/// Select a posture for a specific zone
AITacticalPosture CvTacticalAI::SelectPosture(CvTacticalDominanceZone* pZone, AITacticalPosture eLastPosture)
{
	AITacticalPosture eChosenPosture = AI_TACTICAL_POSTURE_NONE;
	int iDominancePercentage = GC.getGame().GetTacticalAnalysisMap()->GetDominancePercentage();
	eTacticalDominanceFlags eRangedDominance = TACTICAL_DOMINANCE_EVEN;
	eTacticalDominanceFlags eUnitCountDominance = TACTICAL_DOMINANCE_EVEN;
	int iRatio;

	// Compute who is dominant in various areas
	//   Ranged strength
	if(pZone->GetEnemyRangedStrength() <= 0)
	{
		eRangedDominance = TACTICAL_DOMINANCE_FRIENDLY;
	}
	else
	{
		iRatio = (pZone->GetFriendlyRangedStrength() * 100) / pZone->GetEnemyRangedStrength();
		if(iRatio > 100 + iDominancePercentage)
		{
			eRangedDominance = TACTICAL_DOMINANCE_FRIENDLY;
		}
		else if(iRatio < 100 - iDominancePercentage)
		{
			eRangedDominance = TACTICAL_DOMINANCE_ENEMY;
		}
	}

	//   Number of units
	if(pZone->GetEnemyUnitCount() <= 0)
	{
		eUnitCountDominance = TACTICAL_DOMINANCE_FRIENDLY;
	}
	else
	{
		iRatio = (pZone->GetFriendlyUnitCount()  * 100) / pZone->GetEnemyUnitCount();
		if(iRatio > 100 + iDominancePercentage)
		{
			eUnitCountDominance = TACTICAL_DOMINANCE_FRIENDLY;
		}
		else if(iRatio < 100 - iDominancePercentage)
		{
			eUnitCountDominance = TACTICAL_DOMINANCE_ENEMY;
		}
	}

	// Choice based on whose territory this is
	switch(pZone->GetTerritoryType())
	{
	case TACTICAL_TERRITORY_ENEMY:
	{
		bool bTemporaryZone = false;
		CvCity *pClosestCity = pZone->GetClosestCity();

		// Always push again for a few turns after each operation reaches destination
		if (pClosestCity)
		{
			bTemporaryZone = m_pPlayer->GetTacticalAI()->IsTemporaryZoneCity(pClosestCity);
		}

		// Withdraw if enemy dominant overall or we have nothing but ranged left
		if(!bTemporaryZone && (pZone->GetDominanceFlag() == TACTICAL_DOMINANCE_ENEMY || pZone->GetFriendlyRangedUnitCount() == pZone->GetFriendlyUnitCount()))
		{
			eChosenPosture = AI_TACTICAL_POSTURE_WITHDRAW;
		}

		// Temporary zone: want Steamroll of Surgical Strike so we close in on city
		else if (bTemporaryZone)
		{
			if (pZone->GetDominanceFlag() != TACTICAL_DOMINANCE_ENEMY)
			{
				eChosenPosture = AI_TACTICAL_POSTURE_STEAMROLL;
			}
			else
			{
				eChosenPosture = AI_TACTICAL_POSTURE_SURGICAL_CITY_STRIKE;
			}
		}

		// Destroy units then assault - for first time need dominance in total strength but not enemy dominance in ranged units OR just double total strength
		else if(pZone->GetEnemyUnitCount() > 0 && pZone->GetDominanceFlag() == TACTICAL_DOMINANCE_FRIENDLY &&
		        (eRangedDominance != TACTICAL_DOMINANCE_ENEMY || pZone->GetFriendlyStrength() > pZone->GetEnemyStrength() * 2))
		{
			eChosenPosture = AI_TACTICAL_POSTURE_STEAMROLL;
		}

		//                 - less stringent if continuing this from a previous turn
		else if(eLastPosture == AI_TACTICAL_POSTURE_STEAMROLL && pZone->GetDominanceFlag() == TACTICAL_DOMINANCE_FRIENDLY && pZone->GetEnemyUnitCount() > 0)
		{
			eChosenPosture = AI_TACTICAL_POSTURE_STEAMROLL;
		}

		// Sit and bombard - for first time need dominance in ranged strength and total unit count
		else if(eRangedDominance == TACTICAL_DOMINANCE_FRIENDLY && eUnitCountDominance != TACTICAL_DOMINANCE_ENEMY)
		{
			eChosenPosture = AI_TACTICAL_POSTURE_SIT_AND_BOMBARD;
		}

		//                 - less stringent if continuing this from a previous turn
		else if(eLastPosture == AI_TACTICAL_POSTURE_SIT_AND_BOMBARD && eRangedDominance != TACTICAL_DOMINANCE_ENEMY && eUnitCountDominance != TACTICAL_DOMINANCE_ENEMY)
		{
			eChosenPosture = AI_TACTICAL_POSTURE_SIT_AND_BOMBARD;
		}

		// Go right after the city - need tactical dominance
		else if(pZone->GetDominanceFlag() == TACTICAL_DOMINANCE_FRIENDLY)
		{
			eChosenPosture = AI_TACTICAL_POSTURE_SURGICAL_CITY_STRIKE;
		}

		// Exploit flanks - for first time need dominance in unit count
		else if(eUnitCountDominance == TACTICAL_DOMINANCE_FRIENDLY && pZone->GetEnemyUnitCount() > 1)
		{
			eChosenPosture = AI_TACTICAL_POSTURE_EXPLOIT_FLANKS;
		}

		//                 - less stringent if continuing this from a previous turn
		else if(eLastPosture == AI_TACTICAL_POSTURE_EXPLOIT_FLANKS && eUnitCountDominance != TACTICAL_DOMINANCE_ENEMY && pZone->GetEnemyUnitCount() > 1)
		{
			eChosenPosture = AI_TACTICAL_POSTURE_EXPLOIT_FLANKS;
		}

		// Default for this zone
		else
		{
			eChosenPosture = AI_TACTICAL_POSTURE_SURGICAL_CITY_STRIKE;
		}
		break;
	}

	case TACTICAL_TERRITORY_NEUTRAL:
	case TACTICAL_TERRITORY_NO_OWNER:
	{
		if(eRangedDominance == TACTICAL_DOMINANCE_FRIENDLY && eUnitCountDominance != TACTICAL_DOMINANCE_ENEMY)
		{
			eChosenPosture = AI_TACTICAL_POSTURE_ATTRIT_FROM_RANGE;
		}

		//                 - less stringent if continuing this from a previous turn
		else if(eLastPosture == AI_TACTICAL_POSTURE_ATTRIT_FROM_RANGE && eRangedDominance != TACTICAL_DOMINANCE_ENEMY)
		{
			eChosenPosture = AI_TACTICAL_POSTURE_ATTRIT_FROM_RANGE;
		}

		// Exploit flanks - for first time need dominance in unit count
		else if(eUnitCountDominance == TACTICAL_DOMINANCE_FRIENDLY && pZone->GetEnemyUnitCount() > 0)
		{
			eChosenPosture = AI_TACTICAL_POSTURE_EXPLOIT_FLANKS;
		}

		//                 - less stringent if continuing this from a previous turn
		else if(eLastPosture == AI_TACTICAL_POSTURE_EXPLOIT_FLANKS && eUnitCountDominance != TACTICAL_DOMINANCE_ENEMY && pZone->GetEnemyUnitCount() > 0)
		{
			eChosenPosture = AI_TACTICAL_POSTURE_EXPLOIT_FLANKS;
		}

		// Default for this zone
		else
		{
			eChosenPosture = AI_TACTICAL_POSTURE_EXPLOIT_FLANKS;
		}
		break;

		break;
	}
	case TACTICAL_TERRITORY_FRIENDLY:
	{
		if(eRangedDominance == TACTICAL_DOMINANCE_FRIENDLY && pZone->GetFriendlyRangedUnitCount() > 1)
		{
			eChosenPosture = AI_TACTICAL_POSTURE_ATTRIT_FROM_RANGE;
		}

		//                 - less stringent if continuing this from a previous turn
		else if(eLastPosture == AI_TACTICAL_POSTURE_ATTRIT_FROM_RANGE && pZone->GetFriendlyRangedUnitCount() > 1 && eRangedDominance != TACTICAL_DOMINANCE_ENEMY)
		{
			eChosenPosture = AI_TACTICAL_POSTURE_ATTRIT_FROM_RANGE;
		}

		// Exploit flanks - for first time need dominance in unit count
		else if(eUnitCountDominance == TACTICAL_DOMINANCE_FRIENDLY && pZone->GetEnemyUnitCount() > 0)
		{
			eChosenPosture = AI_TACTICAL_POSTURE_EXPLOIT_FLANKS;
		}

		//                 - less stringent if continuing this from a previous turn
		else if(eLastPosture == AI_TACTICAL_POSTURE_EXPLOIT_FLANKS && eUnitCountDominance != TACTICAL_DOMINANCE_ENEMY && pZone->GetEnemyUnitCount() > 0)
		{
			eChosenPosture = AI_TACTICAL_POSTURE_EXPLOIT_FLANKS;
		}

		// Counterattack - for first time must be stronger or even with enemy having a ranged advantage
		else if(pZone->GetDominanceFlag() == TACTICAL_DOMINANCE_FRIENDLY ||
		        pZone->GetDominanceFlag() == TACTICAL_DOMINANCE_EVEN && eRangedDominance == TACTICAL_DOMINANCE_ENEMY)
		{
			eChosenPosture = AI_TACTICAL_POSTURE_COUNTERATTACK;
		}

		//                 - less stringent if continuing this from a previous turn
		else if(eLastPosture == AI_TACTICAL_POSTURE_COUNTERATTACK && pZone->GetDominanceFlag() != TACTICAL_DOMINANCE_ENEMY)
		{
			eChosenPosture = AI_TACTICAL_POSTURE_COUNTERATTACK;
		}

		// Default for this zone
		else
		{
			eChosenPosture = AI_TACTICAL_POSTURE_HEDGEHOG;
		}
		break;
	}
	case TACTICAL_TERRITORY_TEMP_ZONE:
	{
		// Land or water?
		if(pZone->IsWater())
		{
			eChosenPosture = AI_TACTICAL_POSTURE_SHORE_BOMBARDMENT;
		}
		else
		{
			// Should be a barbarian camp
			eChosenPosture = AI_TACTICAL_POSTURE_EXPLOIT_FLANKS;
		}
	}
	}

	return eChosenPosture;
}

/// Find last posture for a specific zone
AITacticalPosture CvTacticalAI::FindPosture(CvTacticalDominanceZone* pZone)
{
	if(pZone != NULL)
	{
		for(unsigned int iI = 0; iI < m_Postures.size(); iI++)
		{
			if(m_Postures[iI].GetPlayer() == pZone->GetOwner() &&
			        m_Postures[iI].IsWater() == pZone->IsWater())
			{
				int iCityID = -1;
				if(pZone->GetClosestCity() != NULL)
				{
					iCityID = pZone->GetClosestCity()->GetID();
				}
				if(m_Postures[iI].GetCityID() == iCityID)
				{
					return m_Postures[iI].GetPosture();
				}
			}
		}
	}

	return AI_TACTICAL_POSTURE_NONE;
}

/// Choose which tactics to emphasize this turn
void CvTacticalAI::EstablishTacticalPriorities()
{
	CvTacticalMove move;

	m_MovePriorityList.clear();

	// Loop through each possible tactical move
	for(int iI = 0; iI < GC.getNumTacticalMoveInfos(); iI++)
	{
		const TacticalAIMoveTypes eTacticalAIMove = static_cast<TacticalAIMoveTypes>(iI);
		CvTacticalMoveXMLEntry* pkTacticalMoveInfo = GC.getTacticalMoveInfo(eTacticalAIMove);
		if(pkTacticalMoveInfo)
		{
			move.m_eMoveType = eTacticalAIMove;
			move.m_iPriority = pkTacticalMoveInfo->GetPriority();

			if(move.m_iPriority >= 0)
			{
				m_MovePriorityList.push_back(move);
			}
		}
	}

	// Now sort the moves in priority order
	std::stable_sort(m_MovePriorityList.begin(), m_MovePriorityList.end());
}


/// Choose which tactics the barbarians should emphasize this turn
void CvTacticalAI::EstablishBarbarianPriorities()
{
	int iPriority = 0;

	// Only establish priorities once per turn
	if(GC.getGame().getGameTurn() <= m_MovePriorityTurn)
	{
		return;
	}

	m_MovePriorityList.clear();
	m_MovePriorityTurn = GC.getGame().getGameTurn();

	// Loop through each possible tactical move (other than "none" or "unassigned")
	for(int iI = 0; iI < NUM_AI_BARBARIAN_MOVES; iI++)
	{
		// Set base value
		switch((AIBarbarianTacticalMove)iI)
		{
		case AI_TACTICAL_BARBARIAN_CAPTURE_CITY:
			iPriority = GC.getAI_TACTICAL_BARBARIAN_PRIORITY_CAPTURE_CITY();
			break;
		case AI_TACTICAL_BARBARIAN_DAMAGE_CITY:
			iPriority = GC.getAI_TACTICAL_BARBARIAN_PRIORITY_DAMAGE_CITY();
			break;
		case AI_TACTICAL_BARBARIAN_DESTROY_HIGH_PRIORITY_UNIT:
			iPriority = GC.getAI_TACTICAL_BARBARIAN_PRIORITY_DESTROY_HIGH_UNIT();
			break;
		case AI_TACTICAL_BARBARIAN_DESTROY_MEDIUM_PRIORITY_UNIT:
			iPriority = GC.getAI_TACTICAL_BARBARIAN_PRIORITY_DESTROY_MEDIUM_UNIT();
			break;
		case AI_TACTICAL_BARBARIAN_DESTROY_LOW_PRIORITY_UNIT:
			iPriority = GC.getAI_TACTICAL_BARBARIAN_PRIORITY_DESTROY_LOW_UNIT();
			break;
		case AI_TACTICAL_BARBARIAN_MOVE_TO_SAFETY:
			iPriority = GC.getAI_TACTICAL_BARBARIAN_PRIORITY_TO_SAFETY();
			break;
		case AI_TACTICAL_BARBARIAN_ATTRIT_HIGH_PRIORITY_UNIT:
			iPriority = GC.getAI_TACTICAL_BARBARIAN_PRIORITY_ATTRIT_HIGH_UNIT();
			break;
		case AI_TACTICAL_BARBARIAN_ATTRIT_MEDIUM_PRIORITY_UNIT:
			iPriority = GC.getAI_TACTICAL_BARBARIAN_PRIORITY_ATTRIT_MEDIUM_UNIT();
			break;
		case AI_TACTICAL_BARBARIAN_ATTRIT_LOW_PRIORITY_UNIT:
			iPriority = GC.getAI_TACTICAL_BARBARIAN_PRIORITY_ATTRIT_LOW_UNIT();
			break;
		case AI_TACTICAL_BARBARIAN_PILLAGE:
			iPriority = GC.getAI_TACTICAL_BARBARIAN_PRIORITY_PILLAGE();
			break;
		case AI_TACTICAL_BARBARIAN_PILLAGE_CITADEL:
			iPriority = GC.getAI_TACTICAL_BARBARIAN_PRIORITY_PILLAGE_CITADEL();
			break;
		case AI_TACTICAL_BARBARIAN_PILLAGE_NEXT_TURN:
			iPriority = GC.getAI_TACTICAL_BARBARIAN_PRIORITY_PILLAGE_NEXT_TURN();
			break;
		case AI_TACTICAL_BARBARIAN_PRIORITY_BLOCKADE_RESOURCE:
			iPriority = GC.getAI_TACTICAL_BARBARIAN_PRIORITY_BLOCKADE_RESOURCE();
			break;
		case AI_TACTICAL_BARBARIAN_CIVILIAN_ATTACK:
			iPriority = GC.getAI_TACTICAL_BARBARIAN_PRIORITY_CIVILIAN_ATTACK();
			break;
		case AI_TACTICAL_BARBARIAN_AGGRESSIVE_MOVE:
			iPriority = GC.getAI_TACTICAL_BARBARIAN_PRIORITY_AGGRESSIVE_MOVE();
			break;
		case AI_TACTICAL_BARBARIAN_PASSIVE_MOVE:
			iPriority = GC.getAI_TACTICAL_BARBARIAN_PRIORITY_PASSIVE_MOVE();
			break;
		case AI_TACTICAL_BARBARIAN_CAMP_DEFENSE:
			iPriority = GC.getAI_TACTICAL_BARBARIAN_PRIORITY_CAMP_DEFENSE();
			break;
		case AI_TACTICAL_BARBARIAN_DESPERATE_ATTACK:
			iPriority = GC.getAI_TACTICAL_BARBARIAN_PRIORITY_DESPERATE_ATTACK();
			break;
		case AI_TACTICAL_BARBARIAN_ESCORT_CIVILIAN:
			iPriority = GC.getAI_TACTICAL_BARBARIAN_PRIORITY_ESCORT_CIVILIAN();
			break;
		case AI_TACTICAL_BARBARIAN_PLUNDER_TRADE_UNIT:
			iPriority = GC.getAI_TACTICAL_BARBARIAN_PRIORITY_PLUNDER_TRADE_UNIT();
			break;
		}

		// Make sure base priority is not negative
		if(iPriority >= 0)
		{
			// Finally, add a random die roll to each priority
			iPriority += GC.getGame().getJonRandNum(GC.getAI_TACTICAL_MOVE_PRIORITY_RANDOMNESS(), "Tactical AI Move Priority");

			// Store off this move and priority
			CvTacticalMove move;
			move.m_eMoveType = (TacticalAIMoveTypes)iI;
			move.m_iPriority = iPriority;
			m_MovePriorityList.push_back(move);
		}
	}

	// Now sort the moves in priority order
	std::stable_sort(m_MovePriorityList.begin(), m_MovePriorityList.end());
}


/// Make lists of everything we might want to target with the tactical AI this turn
void CvTacticalAI::FindTacticalTargets()
{
	int iI;
	CvPlot* pLoopPlot;
	CvTacticalTarget newTarget;
	bool bValidPlot;
	bool bEnemyDominatedPlot;
	CvPlayerTrade* pPlayerTrade = m_pPlayer->GetTrade();

	// Clear out target list since we rebuild it each turn
	m_AllTargets.clear();

	bool bBarbsAllowedYet = GC.getGame().getGameTurn() >= GC.getGame().GetBarbarianReleaseTurn();

	// Look at every tile on map
	for(iI = 0; iI < GC.getMap().numPlots(); iI++)
	{
		pLoopPlot = GC.getMap().plotByIndexUnchecked(iI);
		bValidPlot = false;

		if(pLoopPlot->isVisible(m_pPlayer->getTeam()))
		{
			// Make sure I am not a barbarian who can not move into owned territory this early in the game
			if(!m_pPlayer->isBarbarian() || bBarbsAllowedYet)
			{
				bValidPlot = true;
			}
			else
			{
				if(!pLoopPlot->isOwned())
				{
					bValidPlot = true;
				}
			}
			if(bValidPlot)
			{
				if(PlotAlreadyTargeted(pLoopPlot) != -1)
				{
					bValidPlot = false;
				}
			}
		}

		if(bValidPlot)
		{
			newTarget.Clear();
			newTarget.SetTargetX(pLoopPlot->getX());
			newTarget.SetTargetY(pLoopPlot->getY());
			newTarget.SetDominanceZone(GC.getGame().GetTacticalAnalysisMap()->GetCell(iI)->GetDominanceZone());

			bEnemyDominatedPlot = GC.getGame().GetTacticalAnalysisMap()->IsInEnemyDominatedZone(pLoopPlot);

			// Have a ...
			// ... friendly city?
			CvCity* pCity = pLoopPlot->getPlotCity();
			if(pCity != NULL)
			{
				if(m_pPlayer->GetID() == pCity->getOwner())
				{
					newTarget.SetTargetType(AI_TACTICAL_TARGET_CITY_TO_DEFEND);
					newTarget.SetAuxData((void*)pCity);
					newTarget.SetAuxIntData(pCity->getThreatValue());
					m_AllTargets.push_back(newTarget);
				}

				// ... enemy city
				else if(atWar(m_pPlayer->getTeam(), pCity->getTeam()))
				{
					newTarget.SetTargetType(AI_TACTICAL_TARGET_CITY);
					newTarget.SetTargetPlayer(pCity->getOwner());
					newTarget.SetAuxData((void*)pCity);
					m_AllTargets.push_back(newTarget);
				}
			}
			else
			{
				// ... enemy unit?
				CvUnit* pUnit = pLoopPlot->getVisibleEnemyDefender(m_pPlayer->GetID());
				if(pUnit != NULL)
				{
					newTarget.SetTargetType(AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT);
					newTarget.SetTargetPlayer(pUnit->getOwner());
					newTarget.SetAuxData((void*)pUnit);
					newTarget.SetAuxIntData(pUnit->getDamage());
					m_AllTargets.push_back(newTarget);
				}

				// ... undefended camp?
				else if(pLoopPlot->getImprovementType() == GC.getBARBARIAN_CAMP_IMPROVEMENT())
				{
					newTarget.SetTargetType(AI_TACTICAL_TARGET_BARBARIAN_CAMP);
					newTarget.SetTargetPlayer(BARBARIAN_PLAYER);
					newTarget.SetAuxData((void*)pLoopPlot);
					m_AllTargets.push_back(newTarget);
				}

				// ... goody hut?
				else if(!m_pPlayer->isMinorCiv() && pLoopPlot->isGoody())
				{
					newTarget.SetTargetType(AI_TACTICAL_TARGET_ANCIENT_RUINS);
					newTarget.SetAuxData((void*)pLoopPlot);
					m_AllTargets.push_back(newTarget);
				}

				// Or citadels!
				else if(atWar(m_pPlayer->getTeam(), pLoopPlot->getTeam()) &&
					pLoopPlot->getImprovementType() != NO_IMPROVEMENT &&
					GC.getImprovementInfo(pLoopPlot->getImprovementType())->GetNearbyEnemyDamage() > 0)
				{
					newTarget.SetTargetType(AI_TACTICAL_TARGET_CITADEL);
					newTarget.SetTargetPlayer(pLoopPlot->getOwner());
					newTarget.SetAuxData((void*)pLoopPlot);
					m_AllTargets.push_back(newTarget);
				}

				// ... enemy improvement?
				else if(atWar(m_pPlayer->getTeam(), pLoopPlot->getTeam()) &&
				        pLoopPlot->getImprovementType() != NO_IMPROVEMENT &&
				        !pLoopPlot->IsImprovementPillaged())
				{
					ResourceUsageTypes eRUT = (ResourceUsageTypes)-1;
					ResourceTypes eResource = pLoopPlot->getResourceType();
					if (eResource != NO_RESOURCE)
					{
						eRUT = GC.getResourceInfo(eResource)->getResourceUsage();
					}

					// On land, civs prioritize improvements built on resources
					if (eRUT == RESOURCEUSAGE_STRATEGIC || eRUT == RESOURCEUSAGE_LUXURY || pLoopPlot->isWater() || m_pPlayer->isBarbarian())
					{
						// Barbarians can't target naval improvements
						if(m_pPlayer->isBarbarian() && pLoopPlot->isWater())
						{
							continue;
						}
						else
						{
							newTarget.SetTargetType(AI_TACTICAL_TARGET_IMPROVEMENT_RESOURCE);
							newTarget.SetTargetPlayer(pLoopPlot->getOwner());
							newTarget.SetAuxData((void*)pLoopPlot);
							m_AllTargets.push_back(newTarget);
						}
					}
					else
					{
						newTarget.SetTargetType(AI_TACTICAL_TARGET_IMPROVEMENT);
						newTarget.SetTargetPlayer(pLoopPlot->getOwner());
						newTarget.SetAuxData((void*)pLoopPlot);
						m_AllTargets.push_back(newTarget);
					}
				}

				// ... enemy trade route?
				else if(atWar(m_pPlayer->getTeam(), pLoopPlot->getTeam()) &&
				        pLoopPlot->getRouteType() != NO_ROUTE && !pLoopPlot->IsRoutePillaged() && pLoopPlot->IsTradeRoute()/* && !bEnemyDominatedPlot*/)
				{
					newTarget.SetTargetType(AI_TACTICAL_TARGET_IMPROVEMENT);
					newTarget.SetTargetPlayer(pLoopPlot->getOwner());
					newTarget.SetAuxData((void*)pLoopPlot);
					m_AllTargets.push_back(newTarget);
				}

				// ... enemy civilian (or embarked) unit?
				else if(pLoopPlot->isVisibleOtherUnit(m_pPlayer->GetID()))
				{
					CvUnit* pTargetUnit = pLoopPlot->getUnitByIndex(0);
					if(!pTargetUnit->isDelayedDeath() && atWar(m_pPlayer->getTeam(), pTargetUnit->getTeam()) && !pTargetUnit->IsCanDefend())
					{
						newTarget.SetTargetType(AI_TACTICAL_TARGET_LOW_PRIORITY_CIVILIAN);
						newTarget.SetTargetPlayer(pTargetUnit->getOwner());
						newTarget.SetAuxData((void*)pTargetUnit);

						if(pTargetUnit->isEmbarked())
						{
							if(pTargetUnit->IsCombatUnit())
							{
								newTarget.SetTargetType(AI_TACTICAL_TARGET_EMBARKED_MILITARY_UNIT);
							}
							else
							{
								newTarget.SetTargetType(AI_TACTICAL_TARGET_EMBARKED_CIVILIAN);
							}
						}
						else
						{
							if(IsVeryHighPriorityCivilianTarget(&newTarget))
							{
								newTarget.SetTargetType(AI_TACTICAL_TARGET_VERY_HIGH_PRIORITY_CIVILIAN);
							}
							else if(IsHighPriorityCivilianTarget(&newTarget))
							{
								newTarget.SetTargetType(AI_TACTICAL_TARGET_HIGH_PRIORITY_CIVILIAN);
							}
							else if(IsMediumPriorityCivilianTarget(&newTarget))
							{
								newTarget.SetTargetType(AI_TACTICAL_TARGET_MEDIUM_PRIORITY_CIVILIAN);
							}
						}
						m_AllTargets.push_back(newTarget);
					}
				}

				// ... trade unit
				else if (pPlayerTrade->ContainsEnemyTradeUnit(pLoopPlot))
				{
					if (pLoopPlot->isWater())
					{
						newTarget.SetTargetType(AI_TACTICAL_TARGET_TRADE_UNIT_SEA);
					}
					else
					{
						newTarget.SetTargetType(AI_TACTICAL_TARGET_TRADE_UNIT_LAND);
					}

					newTarget.SetAuxData((void*)pLoopPlot);
					m_AllTargets.push_back(newTarget);
				}

				// ... defensive bastion?
				else if(m_pPlayer->GetID() == pLoopPlot->getOwner() &&
				        pLoopPlot->defenseModifier(m_pPlayer->getTeam(), true) > 0 &&
				        m_pPlayer->GetPlotDanger(*pLoopPlot) > 0)
				{
					CvCity* pDefenseCity = pLoopPlot->GetAdjacentFriendlyCity(m_pPlayer->getTeam(), true/*bLandOnly*/);
					if(pDefenseCity)
					{
						newTarget.SetTargetType(AI_TACTICAL_TARGET_DEFENSIVE_BASTION);
						newTarget.SetAuxData((void*)pLoopPlot);
						newTarget.SetAuxIntData(pDefenseCity->getThreatValue() + m_pPlayer->GetPlotDanger(*pLoopPlot));
						m_AllTargets.push_back(newTarget);
					}
				}

				// ... friendly improvement?
				else if(m_pPlayer->GetID() == pLoopPlot->getOwner() &&
				        pLoopPlot->getImprovementType() != NO_IMPROVEMENT &&
				        !pLoopPlot->IsImprovementPillaged() && !pLoopPlot->isGoody())
				{
					newTarget.SetTargetType(AI_TACTICAL_TARGET_IMPROVEMENT_TO_DEFEND);
					newTarget.SetAuxData((void*)pLoopPlot);
					m_AllTargets.push_back(newTarget);
				}

				// ... trade plot (for getting units to park on trade routes to try to get them to plunder enemy trade routes)
				else if (pLoopPlot->isVisible(m_pPlayer->getTeam()) && 
						 pPlayerTrade->ContainsEnemyTradePlot(pLoopPlot))
				{
					if (pLoopPlot->isWater())
					{
						newTarget.SetTargetType(AI_TACTICAL_TARGET_TRADE_UNIT_SEA_PLOT);
					}
					else
					{
						newTarget.SetTargetType(AI_TACTICAL_TARGET_TRADE_UNIT_LAND_PLOT);
					}

					newTarget.SetAuxData((void*)pLoopPlot);
					m_AllTargets.push_back(newTarget);
				}
			}
		}
	}

	// POST-PROCESSING ON TARGETS

	// Mark enemy units threatening our cities (or camps) as priority targets
	if(m_pPlayer->isBarbarian())
	{
		IdentifyPriorityBarbarianTargets();
	}
	else
	{
		IdentifyPriorityTargets();
	}

	// Also add some priority targets that we'd like to hit just because of their unit type (e.g. catapults)
	IdentifyPriorityTargetsByType();

	// Remove extra targets
	EliminateNearbyBlockadePoints();

	// Sort remaining targets by aux data (if used for that target type)
	std::stable_sort(m_AllTargets.begin(), m_AllTargets.end());

	// Target list changed, so the per-zone index cache is stale
	m_ZoneTargetIndexCache.clear();
	m_ZoneTargetIndexCacheValid.clear();
}

// Classification of the dominance zone move names. Comparing this integer once
// per move is much cheaper than comparing the move type string against seven
// literals for every move/zone pair.
enum TacticalMoveNameKind
{
	TACTICAL_NAME_KIND_OTHER = 0,
	TACTICAL_NAME_KIND_CLOSE_ON_TARGET,
	TACTICAL_NAME_KIND_POSTURE_WITHDRAW,
	TACTICAL_NAME_KIND_POSTURE_HEDGEHOG,
	TACTICAL_NAME_KIND_POSTURE_SHORE_BOMBARDMENT,
	TACTICAL_NAME_KIND_EMERGENCY_PURCHASES,
	TACTICAL_NAME_KIND_DEFENSIVE_AIRLIFT,
	TACTICAL_NAME_KIND_OFFENSIVE_POSTURE_MOVES
};

static TacticalMoveNameKind GetTacticalMoveNameKind(const CvString& strMoveName)
{
	if(strMoveName == "TACTICAL_CLOSE_ON_TARGET")
	{
		return TACTICAL_NAME_KIND_CLOSE_ON_TARGET;
	}
	if(strMoveName == "TACTICAL_POSTURE_WITHDRAW")
	{
		return TACTICAL_NAME_KIND_POSTURE_WITHDRAW;
	}
	if(strMoveName == "TACTICAL_POSTURE_HEDGEHOG")
	{
		return TACTICAL_NAME_KIND_POSTURE_HEDGEHOG;
	}
	if(strMoveName == "TACTICAL_POSTURE_SHORE_BOMBARDMENT")
	{
		return TACTICAL_NAME_KIND_POSTURE_SHORE_BOMBARDMENT;
	}
	if(strMoveName == "TACTICAL_EMERGENCY_PURCHASES")
	{
		return TACTICAL_NAME_KIND_EMERGENCY_PURCHASES;
	}
	if(strMoveName == "TACTICAL_DEFENSIVE_AIRLIFT")
	{
		return TACTICAL_NAME_KIND_DEFENSIVE_AIRLIFT;
	}
	if(strMoveName == "TACTICAL_OFFENSIVE_POSTURE_MOVES")
	{
		return TACTICAL_NAME_KIND_OFFENSIVE_POSTURE_MOVES;
	}

	return TACTICAL_NAME_KIND_OTHER;
}

void CvTacticalAI::ProcessDominanceZones()
{
	CvTacticalDominanceZone* pZone;
	FStaticVector<CvTacticalMove, 256, true, c_eCiv5GameplayDLL >::iterator it;

	// Barbarian processing is straightforward -- just one big list of priorites and everything is considered at once
	if(m_pPlayer->isBarbarian())
	{
		EstablishBarbarianPriorities();
		ExtractTargetsForZone(NULL);
		AssignBarbarianMoves();
	}

	else
	{
		EstablishTacticalPriorities();
		UpdatePostures();

		// Neither the zone count nor the zone postures change while the moves below
		// are assigned, so gather both once instead of re-reading the map and walking
		// the posture table for every move/zone pair. m_pMap is the same
		// GC.getGame().GetTacticalAnalysisMap() object the zone list comes from.
		const int iNumZones = m_pMap->GetNumZones();
		std::vector<AITacticalPosture> vZonePosture;
		vZonePosture.reserve(iNumZones);
		for(int iZone = 0; iZone < iNumZones; iZone++)
		{
			vZonePosture.push_back(FindPosture(m_pMap->GetZone(iZone)));
		}

		// Proceed in priority order
		for(it = m_MovePriorityList.begin(); it != m_MovePriorityList.end(); it++)
		{
			CvTacticalMove move = *it;

			if(move.m_iPriority >= 0)
			{
				CvTacticalMoveXMLEntry* pkTacticalMoveInfo = GC.getTacticalMoveInfo(move.m_eMoveType);
				if(pkTacticalMoveInfo && pkTacticalMoveInfo->IsDominanceZoneMove())
				{
					// Classify the move name once; the zone loop below used to rebuild
					// the string and compare it with seven literals per zone.
					const CvString strMoveName = (CvString)pkTacticalMoveInfo->GetType();
					const TacticalMoveNameKind eMoveName = GetTacticalMoveNameKind(strMoveName);

					for(int iI = 0; iI < iNumZones; iI++)
					{
						m_iCurrentZoneIndex = iI;
						pZone = m_pMap->GetZone(iI);
						AITacticalPosture ePosture = vZonePosture[iI];
						CvTacticalMove moveToPassOn = move;

						// Is this move of the right type for this zone?
						bool bMatch = false;
						if(eMoveName == TACTICAL_NAME_KIND_CLOSE_ON_TARGET)    // This one okay for all zones
						{
							bMatch = true;
						}
						else if(ePosture == AI_TACTICAL_POSTURE_WITHDRAW && eMoveName == TACTICAL_NAME_KIND_POSTURE_WITHDRAW)
						{
							bMatch = true;
						}
						else if(ePosture == AI_TACTICAL_POSTURE_HEDGEHOG && eMoveName == TACTICAL_NAME_KIND_POSTURE_HEDGEHOG)
						{
							bMatch = true;
						}
						else if(ePosture == AI_TACTICAL_POSTURE_SHORE_BOMBARDMENT && eMoveName == TACTICAL_NAME_KIND_POSTURE_SHORE_BOMBARDMENT)
						{
							bMatch = true;
						}
						else if(pZone->GetDominanceFlag() != TACTICAL_DOMINANCE_FRIENDLY && pZone->GetTerritoryType() == TACTICAL_TERRITORY_FRIENDLY && eMoveName == TACTICAL_NAME_KIND_EMERGENCY_PURCHASES)
						{
							bMatch = true;
						}
						else if(pZone->GetDominanceFlag() != TACTICAL_DOMINANCE_FRIENDLY && pZone->GetTerritoryType() == TACTICAL_TERRITORY_FRIENDLY && eMoveName == TACTICAL_NAME_KIND_DEFENSIVE_AIRLIFT)
						{
							bMatch = true;
						}
						else if (eMoveName == TACTICAL_NAME_KIND_OFFENSIVE_POSTURE_MOVES)
						{
							// If this is an offensive posture move, map us to the detailed move type.  Why?  Well we want these offensive moves
							// processed in order of zone priority. This allows us to set them all to the same priority but then break them out
							// into individual move types that get passed into AssignTacticalMove()
							bMatch = true;
							
							switch (ePosture)
							{
							case AI_TACTICAL_POSTURE_SIT_AND_BOMBARD:
								moveToPassOn.m_eMoveType = (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_POSTURE_SIT_AND_BOMBARD];
								break;
							case AI_TACTICAL_POSTURE_ATTRIT_FROM_RANGE:
								moveToPassOn.m_eMoveType = (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_POSTURE_ATTRIT_FROM_RANGE];
								break;
							case AI_TACTICAL_POSTURE_EXPLOIT_FLANKS:
								moveToPassOn.m_eMoveType = (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_POSTURE_EXPLOIT_FLANKS];
								break;
							case AI_TACTICAL_POSTURE_STEAMROLL:
								moveToPassOn.m_eMoveType = (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_POSTURE_STEAMROLL];
								break;
							case AI_TACTICAL_POSTURE_SURGICAL_CITY_STRIKE:
								moveToPassOn.m_eMoveType = (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_POSTURE_SURGICAL_CITY_STRIKE];
								break;
							case AI_TACTICAL_POSTURE_COUNTERATTACK:
								moveToPassOn.m_eMoveType = (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_POSTURE_COUNTERATTACK];
								break;
							default:
								bMatch = false;
								break;
							}
						}

						if(bMatch)
						{
							if(!UseThisDominanceZone(pZone))
							{
								continue;
							}

							ExtractTargetsForZone(pZone);

							// Must have some moves to continue or it must be land around an enemy city (which we always want to process because
							// we might have an operation targeting it)
							if(m_ZoneTargets.size() <= 0 && pZone->GetTerritoryType() != TACTICAL_TERRITORY_TEMP_ZONE && (pZone->GetTerritoryType() != TACTICAL_TERRITORY_ENEMY || pZone->IsWater()))
							{
								continue;
							}

							AssignTacticalMove(moveToPassOn);
						}
					}
				}
				else
				{
					ExtractTargetsForZone(NULL);
					AssignTacticalMove(move);
				}
			}
		}

		// Also cover captures from general field orders, outside the siege queue,
		// before the homeland AI gets the units that are left.
		if(UseSPTactics(m_pPlayer))
			SPDefendFronts(*this, true);
	}
}

/// Choose which tactics to run and assign units to it
void CvTacticalAI::AssignTacticalMove(CvTacticalMove move)
{
#pragma warning ( push )
#pragma warning ( disable : 6011 ) // Dereferencing NULL pointer
	AI_PERF_FORMAT("AI-perf-tact.csv", ("Move Type: %s (%d), Turn %03d, %s", GC.getTacticalMoveInfo(move.m_eMoveType)->GetType(), (int)move.m_eMoveType, GC.getGame().getElapsedGameTurns(), m_pPlayer->getCivilizationShortDescription()) );
#pragma warning ( pop )

	if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_MOVE_NONCOMBATANTS_TO_SAFETY])
	{
		PlotMovesToSafety(false /*bCombatUnits*/);
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_CAPTURE_CITY])
	{
		PlotCaptureCityMoves();
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_DAMAGE_CITY])
	{
		PlotDamageCityMoves();
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_DESTROY_HIGH_UNIT])
	{
		PlotDestroyUnitMoves(AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT, true);
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_DESTROY_MEDIUM_UNIT])
	{
		PlotDestroyUnitMoves(AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT, true);
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_DESTROY_LOW_UNIT])
	{
		PlotDestroyUnitMoves(AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT, true);
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_TO_SAFETY])
	{
		PlotMovesToSafety(true /*bCombatUnits*/);
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_ATTRIT_HIGH_UNIT])
	{
		PlotDestroyUnitMoves(AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT, false);
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_ATTRIT_MEDIUM_UNIT])
	{
		PlotDestroyUnitMoves(AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT, false);
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_ATTRIT_LOW_UNIT])
	{
		PlotDestroyUnitMoves(AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT, false);
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_REPOSITION])
	{
		PlotRepositionMoves();
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_BARBARIAN_CAMP])
	{
		PlotBarbarianCampMoves();
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_PILLAGE_CITADEL])
	{
		PlotPillageMoves(AI_TACTICAL_TARGET_CITADEL, true /*bFirstPass*/);
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_PILLAGE_RESOURCE])
	{
		PlotPillageMoves(AI_TACTICAL_TARGET_IMPROVEMENT_RESOURCE, true /*bFirstPass*/);
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_PILLAGE])
	{
		PlotPillageMoves(AI_TACTICAL_TARGET_IMPROVEMENT, true /*bFirstPass*/);
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_PILLAGE_CITADEL_NEXT_TURN])
	{
		PlotPillageMoves(AI_TACTICAL_TARGET_CITADEL, false /*bFirstPass*/);
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_PILLAGE_RESOURCE_NEXT_TURN])
	{
		PlotPillageMoves(AI_TACTICAL_TARGET_IMPROVEMENT_RESOURCE, false /*bFirstPass*/);
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_PILLAGE_NEXT_TURN])
	{
		PlotPillageMoves(AI_TACTICAL_TARGET_IMPROVEMENT, false /*bFirstPass*/);
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_PLUNDER_TRADE_UNIT])
	{
		PlotPlunderTradeUnitMoves(DOMAIN_LAND);
		PlotPlunderTradeUnitMoves(DOMAIN_SEA);
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_PARK_ON_TRADE_ROUTE])
	{
		PlotPlunderTradePlotMoves(DOMAIN_LAND);
		PlotPlunderTradePlotMoves(DOMAIN_SEA);
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_ATTACK_VERY_HIGH_PRIORITY_CIVILIAN])
	{
		PlotCivilianAttackMoves(AI_TACTICAL_TARGET_VERY_HIGH_PRIORITY_CIVILIAN);
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_ATTACK_HIGH_PRIORITY_CIVILIAN])
	{
		PlotCivilianAttackMoves(AI_TACTICAL_TARGET_HIGH_PRIORITY_CIVILIAN);
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_ATTACK_MEDIUM_PRIORITY_CIVILIAN])
	{
		PlotCivilianAttackMoves(AI_TACTICAL_TARGET_MEDIUM_PRIORITY_CIVILIAN);
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_ATTACK_LOW_PRIORITY_CIVILIAN])
	{
		PlotCivilianAttackMoves(AI_TACTICAL_TARGET_LOW_PRIORITY_CIVILIAN);
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_SAFE_BOMBARDS])
	{
		PlotSafeBombardMoves();
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_HEAL])
	{
		PlotHealMoves();
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_ANCIENT_RUINS])
	{
		PlotAncientRuinMoves(1);
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_GARRISON_TO_ALLOW_BOMBARD])
	{
		PlotGarrisonMoves(1, true /*bMustAllowRangedAttack*/);
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_GARRISON_ALREADY_THERE])
	{
		PlotGarrisonMoves(0);
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_BASTION_ALREADY_THERE])
	{
		PlotBastionMoves(0);
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_GUARD_IMPROVEMENT_ALREADY_THERE])
	{
		PlotGuardImprovementMoves(0);
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_GARRISON_1_TURN])
	{
		PlotGarrisonMoves(1);
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_BASTION_1_TURN])
	{
		PlotBastionMoves(1);
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_GUARD_IMPROVEMENT_1_TURN])
	{
		PlotGuardImprovementMoves(1);
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_AIR_INTERCEPT])
	{
		PlotAirInterceptMoves();
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_AIR_SWEEP])
	{
#if defined(MOD_AI_SMART_V3)
		if (!MOD_AI_SMART_V3)
#endif
		PlotAirSweepMoves();
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_POSTURE_SIT_AND_BOMBARD])
	{
		PlotSitAndBombardMoves();
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_POSTURE_ATTRIT_FROM_RANGE])
	{
		PlotAttritFromRangeMoves();
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_POSTURE_EXPLOIT_FLANKS])
	{
		PlotExploitFlanksMoves();
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_POSTURE_STEAMROLL])
	{
		PlotSteamrollMoves();
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_POSTURE_SURGICAL_CITY_STRIKE])
	{
		PlotSurgicalCityStrikeMoves();
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_POSTURE_HEDGEHOG])
	{
		PlotHedgehogMoves();
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_POSTURE_COUNTERATTACK])
	{
		PlotCounterattackMoves();
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_POSTURE_WITHDRAW])
	{
		PlotWithdrawMoves();
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_POSTURE_SHORE_BOMBARDMENT])
	{
		PlotShoreBombardmentMoves();
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_CLOSE_ON_TARGET])
	{
		PlotCloseOnTarget(true /*bCheckDominance*/);
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_MOVE_OPERATIONS])
	{
		PlotOperationalArmyMoves();
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_EMERGENCY_PURCHASES])
	{
		PlotEmergencyPurchases();
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_DEFENSIVE_AIRLIFT])
	{
		PlotDefensiveAirlifts();
	}
	else if(move.m_eMoveType == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_ESCORT_EMBARKED_UNIT])
	{
		PlotEscortEmbarkedMoves();
	}
}

/// Choose which tactics to run and assign units to it (barbarian version)
void CvTacticalAI::AssignBarbarianMoves()
{
	FStaticVector<CvTacticalMove, 256, true, c_eCiv5GameplayDLL >::iterator it;

	// Proceed in priority order
	for(it = m_MovePriorityList.begin(); it != m_MovePriorityList.end(); it++)
	{
		CvTacticalMove move = *it;

		AI_PERF_FORMAT("AI-perf-tact.csv", ("Barb Move: %d, Turn %03d, %s", (int)move.m_eMoveType, GC.getGame().getElapsedGameTurns(), m_pPlayer->getCivilizationShortDescription()) );

		switch(move.m_eMoveType)
		{
		case AI_TACTICAL_BARBARIAN_CAPTURE_CITY:
			PlotCaptureCityMoves();
			break;
		case AI_TACTICAL_BARBARIAN_DAMAGE_CITY:
			PlotDamageCityMoves();
			break;
		case AI_TACTICAL_BARBARIAN_DESTROY_HIGH_PRIORITY_UNIT:
			PlotDestroyUnitMoves(AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT, true);
			break;
		case AI_TACTICAL_BARBARIAN_DESTROY_MEDIUM_PRIORITY_UNIT:
			PlotDestroyUnitMoves(AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT, true);
			break;
		case AI_TACTICAL_BARBARIAN_DESTROY_LOW_PRIORITY_UNIT:
			PlotDestroyUnitMoves(AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT, true);
			break;
		case AI_TACTICAL_BARBARIAN_MOVE_TO_SAFETY:
			PlotMovesToSafety(true /*bCombatUnits*/);
			break;
		case AI_TACTICAL_BARBARIAN_ATTRIT_HIGH_PRIORITY_UNIT:
			PlotDestroyUnitMoves(AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT, false);
			break;
		case AI_TACTICAL_BARBARIAN_ATTRIT_MEDIUM_PRIORITY_UNIT:
			PlotDestroyUnitMoves(AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT, false);
			break;
		case AI_TACTICAL_BARBARIAN_ATTRIT_LOW_PRIORITY_UNIT:
			PlotDestroyUnitMoves(AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT, false);
			break;
		case AI_TACTICAL_BARBARIAN_PILLAGE:
			PlotPillageMoves(AI_TACTICAL_TARGET_IMPROVEMENT_RESOURCE, true/*bFirstPass*/);
			break;
		case AI_TACTICAL_BARBARIAN_PILLAGE_CITADEL:
			PlotPillageMoves(AI_TACTICAL_TARGET_CITADEL, true/*bFirstPass*/);
			break;
		case AI_TACTICAL_BARBARIAN_PILLAGE_NEXT_TURN:
			PlotPillageMoves(AI_TACTICAL_TARGET_CITADEL, false/*bFirstPass*/);
			PlotPillageMoves(AI_TACTICAL_TARGET_IMPROVEMENT_RESOURCE, false/*bFirstPass*/);
			break;
		case AI_TACTICAL_BARBARIAN_PRIORITY_BLOCKADE_RESOURCE:
//			PlotBlockadeImprovementMoves();
			break;
		case AI_TACTICAL_BARBARIAN_CIVILIAN_ATTACK:
			PlotCivilianAttackMoves(AI_TACTICAL_TARGET_VERY_HIGH_PRIORITY_CIVILIAN);
			PlotCivilianAttackMoves(AI_TACTICAL_TARGET_HIGH_PRIORITY_CIVILIAN);
			PlotCivilianAttackMoves(AI_TACTICAL_TARGET_MEDIUM_PRIORITY_CIVILIAN);
			PlotCivilianAttackMoves(AI_TACTICAL_TARGET_LOW_PRIORITY_CIVILIAN);
			break;
		case AI_TACTICAL_BARBARIAN_CAMP_DEFENSE:
			PlotCampDefenseMoves();
			break;
		case AI_TACTICAL_BARBARIAN_AGGRESSIVE_MOVE:
			PlotBarbarianMove(true /*bAggressive*/);
			break;
		case AI_TACTICAL_BARBARIAN_PASSIVE_MOVE:
			PlotBarbarianMove(false /*bAggressive*/);
			break;
		case AI_TACTICAL_BARBARIAN_DESPERATE_ATTACK:
			PlotDestroyUnitMoves(AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT, false, true);
			break;
		case AI_TACTICAL_BARBARIAN_ESCORT_CIVILIAN:
			PlotBarbarianCivilianEscortMove();
			break;
		case AI_TACTICAL_BARBARIAN_PLUNDER_TRADE_UNIT:
			PlotBarbarianPlunderTradeUnitMove(DOMAIN_LAND);
			PlotBarbarianPlunderTradeUnitMove(DOMAIN_SEA);
			break;
		}
	}

	ReviewUnassignedUnits();
}

/// Assign a group of units to take down each city we can capture
bool CvTacticalAI::PlotCaptureCityMoves()
{
	int iRequiredDamage;
	bool bAttackMade = false;
	bool bLog = GC.getLogging() && GC.getAILogging();

	// See how many moves of this type we can execute
	CvTacticalTarget* pTarget;
	pTarget = GetFirstZoneTarget(AI_TACTICAL_TARGET_CITY);
	while(pTarget != NULL)
	{
		// See what units we have who can reach target this turn
		CvPlot* pPlot = GC.getMap().plot(pTarget->GetTargetX(), pTarget->GetTargetY());
		if(pPlot != NULL && (!UseSPTactics(m_pPlayer) || IsSPEnemyCity(m_pPlayer, *pTarget, pPlot)))
		{
			m_CurrentMoveCities.clear();

#if defined(MOD_AI_SMART_V3)
#endif
			CvCity* pCity = pPlot->getPlotCity();
		
			if(pCity != NULL)
			{
				const bool canCapture = FindUnitsWithinStrikingDistance(pPlot, 1, 0, true, false, false, true);
				const bool regroup = SPRegroupNearCity(*this, pCity);
				if(!canCapture && !regroup)
				{
					if(bLog)
					{
						CvString strLogString;
						strLogString = "PlotCaptureCityMoves: Not attacking city because are no units able to take city near."; 
						LogTacticalMessage(strLogString);
					}
					if(UseSPTactics(m_pPlayer))
					{
						pTarget = GetNextZoneTarget();
						continue;
					}
					return bAttackMade;
				}

				// Do we have enough firepower to destroy it?
				iRequiredDamage = pCity->GetMaxHitPoints() - pCity->getDamage();
				pTarget->SetAuxIntData(iRequiredDamage);
				//AMS: If we have the city already down to minimum, don't use ranged... Only try to capture.
				bool bSelectNoRanged = (iRequiredDamage <= 1);	

				if(bLog && bSelectNoRanged)
				{
					CvString strLogString;
					strLogString.Format("City is at 1HP at X: %d, Y: %d", pPlot->getX(), pPlot->getY());
					LogTacticalMessage(strLogString);
				}

				if(FindUnitsWithinStrikingDistance(pPlot, 1, 0, bSelectNoRanged /*bNoRangedUnits*/, false /*bNavalOnly*/, false /*bMustMoveThrough*/, true /*bIncludeBlockedUnits*/) || regroup)
				{
					int expected = ComputeTotalExpectedDamage(pTarget, pPlot);
					const bool regroupOnly = !canCapture || expected < iRequiredDamage / 2;
					if(!regroupOnly || regroup)
					{
						if(UseSPTactics(m_pPlayer) && SPPrepareAssault(*this, *pTarget, pPlot, iRequiredDamage, expected, regroupOnly))
						{
							pTarget = GetNextZoneTarget();
							continue;
						}

						// Combat and movement callbacks can replace city objects.
						pCity = pPlot->getPlotCity();
						// Log result
						if(bLog)
						{
							CvString strPlayerName, strCityName, strLogString, strTemp;
							strPlayerName = GET_PLAYER(pCity->getOwner()).getCivilizationShortDescription();
							strCityName = pCity->getName();
							strLogString.Format("Attacking city of ");
							strLogString += strCityName;
							strTemp.Format(" to capture, X: %d, Y: %d,", pCity->getX(), pCity->getY());
							strLogString += strTemp + strPlayerName;
							LogTacticalMessage(strLogString);
						}

						// If so, execute enough moves to take it
						ExecuteAttack(pTarget, pPlot, false, UseSPTactics(m_pPlayer) && expected < iRequiredDamage);
						bAttackMade = true;

						// Did it work?  If so, don't need a temporary dominance zone if had one here
						if(pPlot->getOwner() == m_pPlayer->GetID())
						{
							if(UseSPTactics(m_pPlayer) && pPlot->getPlotCity())
							{
								// The old zone list still describes an enemy city. Defend it now
								// against the most vulnerable adjacent counterattacker.
								CvUnit* counter = NULL;
								for(int dir = 0; dir < NUM_DIRECTION_TYPES; ++dir)
								{
									CvPlot* nearPlot = plotDirection(pPlot->getX(), pPlot->getY(), (DirectionTypes)dir);
									if(!nearPlot || nearPlot->isCity() || !nearPlot->isVisible(m_pPlayer->getTeam(), false) || PlotAlreadyTargeted(nearPlot) != -1)
										continue;
									CvUnit* enemy = nearPlot->getVisibleEnemyDefender(m_pPlayer->GetID());
									if(enemy && !enemy->isDelayedDeath() && enemy->IsCanAttackWithMove() && !enemy->isNoCapture() &&
										(!counter || enemy->GetCurrHitPoints() < counter->GetCurrHitPoints()))
										counter = enemy;
								}
								if(counter)
								{
									CvPlot* threatPlot = counter->plot();
									CvTacticalTarget threat;
									threat.SetTargetType(AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT);
									threat.SetTargetPlayer(counter->getOwner());
									threat.SetTargetX(threatPlot->getX());
									threat.SetTargetY(threatPlot->getY());
									threat.SetAuxIntData(counter->GetCurrHitPoints());
									m_CurrentMoveCities.clear();
									const int forecast = FindUnitsWithinStrikingDistance(threatPlot, 1, 0, false) ?
										ComputeTotalExpectedDamage(&threat, threatPlot) : 0;
									if(forecast >= threat.GetAuxIntData() && threat.GetSPFocus() == counter->GetIDInfo())
									{
										if(bLog)
										{
											CvString message = "SP: Covering captured city against adjacent counterattack.";
											LogTacticalMessage(message);
										}
										ExecuteAttack(&threat, threatPlot, false, true);
									}
								}
							}
							if(UseSPTactics(m_pPlayer))
								SPDefendCity(*this, pPlot->getPlotCity(), true);
							DeleteTemporaryZone(pPlot);
						}
					}
				}
			}
		}
		pTarget = GetNextZoneTarget();
	}
	return bAttackMade;
}

/// Assign a group of units to take down each city we can capture
bool CvTacticalAI::PlotDamageCityMoves()
{
	int iRequiredDamage;
	bool bAttackMade = false;
	bool bLog = GC.getLogging() && GC.getAILogging();

	// See how many moves of this type we can execute
	CvTacticalTarget* pTarget;
	pTarget = GetFirstZoneTarget(AI_TACTICAL_TARGET_CITY);
	while(pTarget != NULL)
	{
		// See what units we have who can reach target this turn
		CvPlot* pPlot = GC.getMap().plot(pTarget->GetTargetX(), pTarget->GetTargetY());
		if(pPlot != NULL && (!UseSPTactics(m_pPlayer) || IsSPEnemyCity(m_pPlayer, *pTarget, pPlot)))
		{
			m_CurrentMoveCities.clear();

#if defined(MOD_AI_SMART_V3)
#endif
			CvCity* pCity = pPlot->getPlotCity();

			if(pCity != NULL)
			{
				//If don't have units nearby to actually conquer, and bad dominance flag, get out.
				if(!FindUnitsWithinStrikingDistance(pPlot, 2, 0, true /*bNoRangedUnits*/, false /*bNavalOnly*/, false /*bMustMoveThrough*/, true /*bIncludeBlockedUnits*/))
				{
					CvTacticalDominanceZone* pZone = m_pMap->GetZoneByCity(pCity, false);
					const bool bBadDominance = !pZone || pZone->GetDominanceFlag() == TACTICAL_DOMINANCE_ENEMY;
					if(bBadDominance && !UseSPTactics(m_pPlayer))
						return bAttackMade;
					if(bLog)
					{
						CvString strLogString;
						strLogString = "PlotDamageCityMoves: Not damaging city because Bad dominance and no units able to take city near."; 
						LogTacticalMessage(strLogString);
					}
					if(bBadDominance)
					{
						pTarget = GetNextZoneTarget();
						continue;
					}
				}

				iRequiredDamage = pCity->GetMaxHitPoints() - pCity->getDamage();
				pTarget->SetAuxIntData(iRequiredDamage);
				//AMS: If we have the city already down to minimum, don't use ranged... Only try to capture.
				bool bSelectNoRanged = (iRequiredDamage <= 1);

				if(bLog)
				{
					CvString strLogString;
					strLogString.Format("City is at 1HP at X: %d, Y: %d", pPlot->getX(), pPlot->getY());
					LogTacticalMessage(strLogString);
				}

				if(FindUnitsWithinStrikingDistance(pPlot, 1, 0, bSelectNoRanged /*bNoRangedUnits*/, false /*bNavalOnly*/, false /*bMustMoveThrough*/, true /*bIncludeBlockedUnits*/))
				{
					// Don't want to hammer away to try and take down a city for more than 8 turns
					int expected = ComputeTotalExpectedDamage(pTarget, pPlot);
					if(expected > (iRequiredDamage / 8))
					{
						if(UseSPTactics(m_pPlayer) && expected >= (iRequiredDamage / 2) && SPPrepareAssault(*this, *pTarget, pPlot, iRequiredDamage, expected))
						{
							pTarget = GetNextZoneTarget();
							continue;
						}

						// Combat and movement callbacks can replace city objects.
						pCity = pPlot->getPlotCity();
						// Log result
						if(bLog)
						{
							CvString strPlayerName, strCityName, strLogString, strTemp;
							strPlayerName = GET_PLAYER(pCity->getOwner()).getCivilizationShortDescription();
							strCityName = pCity->getName();
							strLogString.Format("Attacking city of ");
							strLogString += strCityName;
							strTemp.Format(" to damage, X: %d, Y: %d,", pCity->getX(), pCity->getY());
							strLogString += strTemp + strPlayerName;
							LogTacticalMessage(strLogString);
						}

						// If so, execute enough moves to take it
						ExecuteAttack(pTarget, pPlot, false, true);
						bAttackMade = true;
						if(UseSPTactics(m_pPlayer) && pPlot->getOwner() == m_pPlayer->GetID())
						{
							SPDefendCity(*this, pPlot->getPlotCity(), true);
							DeleteTemporaryZone(pPlot);
						}
					}
				}
			}
		}
		pTarget = GetNextZoneTarget();
	}
	return bAttackMade;
}

/// Assign a unit to capture an undefended barbarian camp
void CvTacticalAI::PlotBarbarianCampMoves()
{
	bool bLog = GC.getLogging() && GC.getAILogging();
	CvTacticalTarget* pTarget;
	pTarget = GetFirstZoneTarget(AI_TACTICAL_TARGET_BARBARIAN_CAMP);
	while(pTarget != NULL)
	{
		// See what units we have who can reach target this turn
		CvPlot* pPlot = GC.getMap().plot(pTarget->GetTargetX(), pTarget->GetTargetY());
		if(FindUnitsWithinStrikingDistance(pPlot, 1, 0, false /* bNoRangedUnits */, false /*bNavalOnly*/, false /*bMustMoveThrough*/, false /*bIncludeBlockedUnits*/, false /*bWillPillage*/, true /*bTargetUndefended*/))
		{
			// Queue best one up to capture it
			ExecuteBarbarianCampMove(pPlot);
			if(bLog)
			{
				CvString strLogString;
				strLogString.Format("Removing barbarian camp, X: %d, Y: %d", pPlot->getX(), pPlot->getY());
				LogTacticalMessage(strLogString);
			}
			DeleteTemporaryZone(pPlot);
		}
		pTarget = GetNextZoneTarget();
	}
}

/// Assign a group of units to attack each unit we think we can destroy
void CvTacticalAI::PlotDestroyUnitMoves(AITacticalTargetType targetType, bool bMustBeAbleToKill, bool bAttackAtPoorOdds)
{
	int iRequiredDamage;
	int iExpectedDamage;

	// See how many moves of this type we can execute
	CvTacticalTarget* pTarget = GetFirstZoneTarget(targetType);
	while(pTarget != NULL)
	{
		bool bUnitCanAttack = false;
		bool bCityCanAttack = false;

		// See what units we have who can reach targets this turn
		CvPlot* pPlot = GC.getMap().plot(pTarget->GetTargetX(), pTarget->GetTargetY());
		UnitHandle pDefender = pPlot->getVisibleEnemyDefender(m_pPlayer->GetID());
		if(pDefender)
		{
			bUnitCanAttack = FindUnitsWithinStrikingDistance(pPlot, 1, 0, false /* bNoRangedUnits */);
			bCityCanAttack = FindCitiesWithinStrikingDistance(pPlot);
			if(bUnitCanAttack || bCityCanAttack)
			{
				iExpectedDamage = ComputeTotalExpectedDamage(pTarget, pPlot);
				if(UseSPTactics(m_pPlayer))
				{
					// SPPlanVolley has already included cities that hit this defender.
					pDefender = getUnit(pTarget->GetSPFocus());
					if(!pDefender)
					{
						pTarget = GetNextZoneTarget();
						continue;
					}
				}
				else
					iExpectedDamage += ComputeTotalExpectedBombardDamage(pDefender);
				iRequiredDamage = pDefender->GetCurrHitPoints();
				pTarget->SetAuxIntData(iRequiredDamage);

				if(!bMustBeAbleToKill)
				{
					// Put in any attacks where we'll inflict at least equal damage
					if(GC.getLogging() && GC.getAILogging())
					{
						CvString strLogString;

						CvString strPlayerName = GET_PLAYER(pDefender->getOwner()).getCivilizationShortDescription();

						CvUnitEntry* pkUnitInfo = GC.getUnitInfo(pDefender->getUnitType());
						CvString strTemp = (pkUnitInfo != NULL)? pkUnitInfo->GetDescription() : "Unknown Unit Type";

						switch(targetType)
						{
						case AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT:
							strLogString.Format("Looking at damaging high priority %s, X: %d, Y: %d,", strTemp.GetCString(),
							                    pDefender->getX(), pDefender->getY());
							break;
						case AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT:
							strLogString.Format("Looking at damaging medium priority %s, X: %d, Y: %d,", strTemp.GetCString(),
							                    pDefender->getX(), pDefender->getY());
							break;
						case AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT:
							strLogString.Format("Looking at damaging low priority %s, X: %d, Y: %d,", strTemp.GetCString(),
							                    pDefender->getX(), pDefender->getY());
							break;
						}
						strLogString += strPlayerName;
						LogTacticalMessage(strLogString);
					}

					// Attack no matter what
					if(bAttackAtPoorOdds)
					{
						ExecuteAttack(pTarget, pPlot, false, false);
					}
					// If we can at least knock the defender to 40% strength with our combined efforts, go ahead even if each individual attack isn't favorable
					else
					{
						bool bMustInflictWhatWeTake = true;
						if (iExpectedDamage >= (iRequiredDamage * 40) / 100)
						{
							bMustInflictWhatWeTake = false;
						}
						ExecuteAttack(pTarget, pPlot, bMustInflictWhatWeTake, true);
					}
				}

				// Do we have enough firepower to destroy it?
				else
				{
					if(iExpectedDamage > iRequiredDamage)
					{
						// If so, execute enough moves to destroy it
						if(GC.getLogging() && GC.getAILogging())
						{
							CvString strLogString, strTemp, strPlayerName;
							strPlayerName = GET_PLAYER(pDefender->getOwner()).getCivilizationShortDescription();
							strTemp = GC.getUnitInfo(pDefender->getUnitType())->GetDescription();
							switch(targetType)
							{
							case AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT:
								strLogString.Format("Looking at killing high priority %s, X: %d, Y: %d,", strTemp.GetCString(),
								                    pDefender->getX(), pDefender->getY());
								break;
							case AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT:
								strLogString.Format("Looking at killing medium priority %s, X: %d, Y: %d,", strTemp.GetCString(),
								                    pDefender->getX(), pDefender->getY());
								break;
							case AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT:
								strLogString.Format("Looking at killing low priority %s, X: %d, Y: %d,", strTemp.GetCString(),
								                    pDefender->getX(), pDefender->getY());
								break;
							}
							strLogString += strPlayerName;
							LogTacticalMessage(strLogString);
						}
						ExecuteAttack(pTarget, pPlot, false, (targetType != AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT));
					}
				}
			}
		}
		pTarget = GetNextZoneTarget();
	}
}

/// Moved endangered units to safe hexes
void CvTacticalAI::PlotMovesToSafety(bool bCombatUnits)
{
	int iDangerLevel;

	list<int>::iterator it;
	m_CurrentMoveUnits.clear();

	// Loop through all recruited units
	for(it = m_CurrentTurnUnits.begin(); it != m_CurrentTurnUnits.end(); it++)
	{
		UnitHandle pUnit = m_pPlayer->getUnit(*it);
		if(pUnit)
		{
			// Danger value of plot must be greater than 0
			CvPlot* pPlot = pUnit->plot();

			iDangerLevel = m_pPlayer->GetPlotDanger(*pPlot);
			if(iDangerLevel > 0)
			{
				bool bAddUnit = false;
				if(bCombatUnits)
				{
					// If under 100% health, might flee to safety
					if(pUnit->GetCurrHitPoints() < pUnit->GetMaxHitPoints())
					{
#if defined(MOD_AI_SMART_V3)
						// Everyone else flees at more than 70% damage
						bool bFlee = MOD_AI_SMART_V3 ? ((pUnit->getDamage()*100)/pUnit->GetMaxHitPoints())>70 : pUnit->IsUnderEnemyRangedAttack() || pUnit->GetBaseCombatStrengthConsideringDamage() * 2 <= pUnit->GetBaseCombatStrength();
#endif

						if(pUnit->isBarbarian())
						{
							// Barbarian combat units - only naval units flee (but they flee if have taken ANY damage)
							if(pUnit->getDomainType() == DOMAIN_SEA)
							{
								bAddUnit = true;
							}
						}

#if defined(MOD_AI_SMART_V3)
						else if(bFlee)
#else
						// Everyone else flees if under enemy fire or if at less than or equal to 50% combat strength
						else if (pUnit->IsUnderEnemyRangedAttack() || pUnit->GetBaseCombatStrengthConsideringDamage() * 2 <= pUnit->GetBaseCombatStrength())
#endif
						{
							bAddUnit = true;
						}
						
#if defined(MOD_AI_SMART_V3)
						if (MOD_AI_SMART_V3)
						{
							//But not if we're in a safty city!
							if(pUnit->plot()->isCity() && !pUnit->plot()->isDangerCity(*pUnit))
							{
								bAddUnit = false;
							}
							if(pUnit->getArmyID() != -1)
							{
								bAddUnit = false;
							}
						}
#endif
					}

					// Also flee if danger is really high in current plot (but not if we're barbarian)
					else if(!pUnit->isBarbarian())
					{
						int iAcceptableDanger;
						iAcceptableDanger = pUnit->GetBaseCombatStrengthConsideringDamage() * 100;
						if(iDangerLevel > iAcceptableDanger)
						{
							bAddUnit = true;
						}
					}
				}
				else
				{
					// Civilian (or embarked) units always flee from danger
					if(!pUnit->IsCanDefend())
					{
						bAddUnit = true;
					}
#if defined(MOD_AI_SMART_V3)
					//GGs and GAs need to stay in the DANGER ZONE, but only if there are units near it to support it.
					if(MOD_AI_SMART_V3 && (pUnit->IsGreatAdmiral() || pUnit->IsGreatGeneral()))
					{
						if(pUnit->plot()->isCity())
						{
							bAddUnit = false;
						}
						else if(pUnit->plot()->getNumDefenders(pUnit->getOwner()) > 0)
						{
							CvUnit* pUnit2 = pUnit->plot()->getUnitByIndex(0);
							//Are we under a relatively healthy unit? Alright, let's drill down and see what's around us.
							if(pUnit2 != NULL && pUnit2->GetCurrHitPoints() > (pUnit2->GetMaxHitPoints() * 2 / 3))
							{
								// If there a hex adjacent to city they can airlift to?
								for (int iI = 0; iI < NUM_DIRECTION_TYPES; iI++)
								{
									CvPlot *pLoopPlot = plotDirection(pUnit->getX(), pUnit->getY(), ((DirectionTypes)iI));
									if (pLoopPlot != NULL)
									{
										if(pLoopPlot->getNumDefenders(pUnit->getOwner()) > 0)
										{
											bAddUnit = false;
											break;
										}
									}
								}
							}
						}
					}
#endif
				}

				if(bAddUnit)
				{
					// Just one unit involved in this move to execute
					CvTacticalUnit unit;
					unit.SetID(pUnit->GetID());
					m_CurrentMoveUnits.push_back(unit);
				}
			}
		}
	}

	if(m_CurrentMoveUnits.size() > 0)
	{
		ExecuteMovesToSafestPlot();
	}
}

/// Move units to a better location
void CvTacticalAI::PlotRepositionMoves()
{
	list<int>::iterator it;
	CvTacticalUnit unit;

	m_CurrentMoveUnits.clear();

	// Loop through all recruited units
	for(it = m_CurrentTurnUnits.begin(); it != m_CurrentTurnUnits.end(); it++)
	{
		UnitHandle pUnit = m_pPlayer->getUnit(*it);
		if(pUnit)
		{
			// Never use this (default) move for Great Admirals or Generals
			if (pUnit->IsGreatGeneral() || pUnit->IsGreatAdmiral())
			{
				continue;
			}

			unit.SetID(pUnit->GetID());
			m_CurrentMoveUnits.push_back(unit);
		}
	}

	if(m_CurrentMoveUnits.size() > 0)
	{
		ExecuteRepositionMoves();
	}
}

/// Move barbarians across the map
void CvTacticalAI::PlotBarbarianMove(bool bAggressive)
{
	list<int>::iterator it;
	CvTacticalUnit unit;

	if(m_pPlayer->isBarbarian())
	{
		m_CurrentMoveUnits.clear();

		// Loop through all recruited units
		for(it = m_CurrentTurnUnits.begin(); it != m_CurrentTurnUnits.end(); it++)
		{
			UnitHandle pUnit = m_pPlayer->getUnit(*it);
			if(pUnit)
			{
				unit.SetID(pUnit->GetID());
				m_CurrentMoveUnits.push_back(unit);
			}
		}

		if(m_CurrentMoveUnits.size() > 0)
		{
			ExecuteBarbarianMoves(bAggressive);
		}
	}
}

/// Escort captured civilians back to barbarian camps
void CvTacticalAI::PlotBarbarianCivilianEscortMove()
{
	list<int>::iterator it;
	CvTacticalUnit unit;

	if(m_pPlayer->isBarbarian())
	{
		m_CurrentMoveUnits.clear();

		for(it = m_CurrentTurnUnits.begin(); it != m_CurrentTurnUnits.end(); it++)
		{
			UnitHandle pUnit = m_pPlayer->getUnit(*it);

			// Find any civilians we may have "acquired" from the civs
			if(!pUnit->IsCanAttack())
			{
				unit.SetID(pUnit->GetID());
				m_CurrentMoveUnits.push_back(unit);
			}
		}

		if(m_CurrentMoveUnits.size() > 0)
		{
			ExecuteBarbarianCivilianEscortMove();
		}
	}
}

/// Plunder trade routes
void CvTacticalAI::PlotBarbarianPlunderTradeUnitMove(DomainTypes eDomain)
{
	AITacticalTargetType eTargetType = AI_TACTICAL_TARGET_NONE;
	bool bNavalOnly = false;
	if (eDomain == DOMAIN_LAND)
	{
		eTargetType = AI_TACTICAL_TARGET_TRADE_UNIT_LAND;
	}
	else if (eDomain == DOMAIN_SEA)
	{
		eTargetType = AI_TACTICAL_TARGET_TRADE_UNIT_SEA;
		bNavalOnly = true;
	}

	CvAssertMsg(eTargetType != AI_TACTICAL_TARGET_NONE, "Undefined domain type for target");
	if (eTargetType == AI_TACTICAL_TARGET_NONE)
	{
		return;
	}

	CvTacticalTarget* pTarget;
	pTarget = GetFirstZoneTarget(eTargetType);
	while(pTarget != NULL)
	{
		// See what units we have who can reach target this turn
		CvPlot* pPlot = GC.getMap().plot(pTarget->GetTargetX(), pTarget->GetTargetY());

		if (FindUnitsWithinStrikingDistance(pPlot, 0, 0, false /* bNoRangedUnits */, bNavalOnly, true /*bMustMoveThrough*/, false /*bIncludeBlockedUnits*/, false /*bWillPillage*/))
		{
			// Queue best one up to capture it
			ExecutePlunderTradeUnit(pPlot);

			if(GC.getLogging() && GC.getAILogging())
			{
				CvString strLogString;
				strLogString.Format("Plundering trade unit, X: %d, Y: %d", pTarget->GetTargetX(), pTarget->GetTargetY());
				LogTacticalMessage(strLogString);
			}
		}

		pTarget = GetNextZoneTarget();
	}
}

/// Process units that we recruited out of operational moves.  Haven't used them, so let them go ahead with those moves
void CvTacticalAI::PlotOperationalArmyMoves()
{
	list<int>::iterator it;

	// Update all operations (moved down - previously was in the PlayerAI object)
	CvAIOperation* nextOp = NULL;
	nextOp = m_pPlayer->getFirstAIOperation();
	while(nextOp != NULL)
	{
		if(nextOp->GetLastTurnMoved() < GC.getGame().getGameTurn())
		{
			switch(nextOp->GetMoveType())
			{
			case AI_OPERATION_MOVETYPE_SINGLE_HEX:
				PlotSingleHexOperationMoves((CvAIEscortedOperation*)nextOp);
				break;

			case AI_OPERATION_MOVETYPE_ENEMY_TERRITORY:
				PlotEnemyTerritoryOperationMoves((CvAIEnemyTerritoryOperation*)nextOp);
				break;

			case AI_OPERATION_MOVETYPE_NAVAL_ESCORT:
				PlotNavalEscortOperationMoves((CvAINavalEscortedOperation*)nextOp);
				break;

			case AI_OPERATION_MOVETYPE_FREEFORM_NAVAL:
				PlotFreeformNavalOperationMoves((CvAINavalOperation*)nextOp);
				break;
			}

			nextOp->SetLastTurnMoved(GC.getGame().getGameTurn());
			nextOp->CheckOnTarget();
		}


		nextOp = m_pPlayer->getNextAIOperation();
	}

	bool bKilledSomething;
	do
	{
		bKilledSomething = false;
		nextOp = m_pPlayer->getFirstAIOperation();
		while(nextOp != NULL)
		{
			if(nextOp->DoDelayedDeath())
			{
				bKilledSomething = true;
				break;
			}
			nextOp = m_pPlayer->getNextAIOperation();
		}
		// hack
	}
	while(bKilledSomething);
}

/// Assigns units to pillage enemy improvements
void CvTacticalAI::PlotPillageMoves(AITacticalTargetType eTarget, bool bFirstPass)
{
	int iPillageHeal = GC.getPILLAGE_HEAL_AMOUNT();

	CvString szTargetName = "";
	if(GC.getLogging() && GC.getAILogging())
	{
		if (eTarget == AI_TACTICAL_TARGET_CITADEL)
		{
			szTargetName = "Citadel";
		}
		else if (eTarget == AI_TACTICAL_TARGET_IMPROVEMENT_RESOURCE)
		{
			szTargetName = "Improved Resource";
		}
		else
		{
			szTargetName = "Improvement";
		}
	}

	CvTacticalTarget* pTarget;
	pTarget = GetFirstZoneTarget(eTarget);
	while(pTarget != NULL)
	{
		// See what units we have who can reach target this turn
		CvPlot* pPlot = GC.getMap().plot(pTarget->GetTargetX(), pTarget->GetTargetY());

		// try paratroopers first, not because they are more effective, just because it looks cooler...
		if (bFirstPass && FindParatroopersWithinStrikingDistance(pPlot))
		{
			// Queue best one up to capture it
			ExecuteParadropPillage(pPlot);

			if(GC.getLogging() && GC.getAILogging())
			{
				CvString strLogString;
				strLogString.Format("Paratrooping in to pillage %s, X: %d, Y: %d", szTargetName.GetCString(), pTarget->GetTargetX(), pTarget->GetTargetY());
				LogTacticalMessage(strLogString);
			}

		}

		else if (bFirstPass && FindUnitsWithinStrikingDistance(pPlot, 0, iPillageHeal, false /* bNoRangedUnits */, false /*bNavalOnly*/, true /*bMustMoveThrough*/, false /*bIncludeBlockedUnits*/, true /*bWillPillage*/))
		{
			// Queue best one up to capture it
			ExecutePillage(pPlot);

			if(GC.getLogging() && GC.getAILogging())
			{
				CvString strLogString;
				strLogString.Format("Pillaging %s, X: %d, Y: %d", szTargetName.GetCString(), pTarget->GetTargetX(), pTarget->GetTargetY());
				LogTacticalMessage(strLogString);
			}
		}

		// No one can reach it this turn, what about next turn?
		else if(!bFirstPass && FindUnitsWithinStrikingDistance(pPlot, 2, iPillageHeal, false /* bNoRangedUnits */, false /*bNavalOnly*/, false /*bMustMoveThrough*/, false /*bIncludeBlockedUnits*/, true /*bWillPillage*/))
		{
			ExecuteMoveToTarget(pPlot);

			if(GC.getLogging() && GC.getAILogging())
			{
				CvString strLogString;
				strLogString.Format("Moving toward %s for pillage, X: %d, Y: %d", szTargetName.GetCString(), pTarget->GetTargetX(), pTarget->GetTargetY());
				LogTacticalMessage(strLogString);
			}
		}

		pTarget = GetNextZoneTarget();
	}
}

/// Assigns units to sit on trade routes it knows about and wait for enemy trade units
void CvTacticalAI::PlotPlunderTradePlotMoves (DomainTypes eDomain)
{
	AITacticalTargetType eTargetType = AI_TACTICAL_TARGET_NONE;
	bool bNavalOnly = false;
	if (eDomain == DOMAIN_LAND)
	{
		eTargetType = AI_TACTICAL_TARGET_TRADE_UNIT_LAND_PLOT;
	}
	else if (eDomain == DOMAIN_SEA)
	{
		eTargetType = AI_TACTICAL_TARGET_TRADE_UNIT_SEA_PLOT;
		bNavalOnly = true;
	}

	CvAssertMsg(eTargetType != AI_TACTICAL_TARGET_NONE, "Undefined domain type for target");
	if (eTargetType == AI_TACTICAL_TARGET_NONE)
	{
		return;
	}

	for (uint ui = 0; ui < m_CurrentMoveUnits.size(); ui++)
	{
		UnitHandle pUnit = m_pPlayer->getUnit(m_CurrentMoveUnits[ui].GetID());
		if (!pUnit)
		{
			continue;
		}

		if (pUnit->getDomainType() != eDomain)
		{
			continue;
		}

		int iClosestTarget = MAX_INT;
		CvPlot* pClosestPlot = NULL;
		CvTacticalTarget* pChosenTarget = NULL;
		CvTacticalTarget* pTarget = GetFirstZoneTarget(eTargetType);
		while(pTarget != NULL)
		{
			if (pTarget->GetAuxIntData() == 0)
			{
				int iDistance = plotDistance(pUnit->getX(), pUnit->getY(), pTarget->GetTargetX(), pTarget->GetTargetY());
				if(iDistance < iClosestTarget)
				{
					pClosestPlot = GC.getMap().plot(pTarget->GetTargetX(), pTarget->GetTargetY());
					iClosestTarget = iDistance;
					pChosenTarget = pTarget;
				}
			}

			pTarget = GetNextZoneTarget();
		}

		if (pClosestPlot)
		{
			pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), pClosestPlot->getX(), pClosestPlot->getY());
			pUnit->finishMoves();
			
			// Delete this unit from those we have to move
			UnitProcessed(m_CurrentMoveUnits[ui].GetID());

			// flag target as used
			pChosenTarget->SetAuxIntData(1);
		}
	}
}

/// Assigns units to plunder trade units it sees 
void CvTacticalAI::PlotPlunderTradeUnitMoves (DomainTypes eDomain)
{
	AITacticalTargetType eTargetType = AI_TACTICAL_TARGET_NONE;
	bool bNavalOnly = false;
	if (eDomain == DOMAIN_LAND)
	{
		eTargetType = AI_TACTICAL_TARGET_TRADE_UNIT_LAND;
	}
	else if (eDomain == DOMAIN_SEA)
	{
		eTargetType = AI_TACTICAL_TARGET_TRADE_UNIT_SEA;
		bNavalOnly = true;
	}

	CvAssertMsg(eTargetType != AI_TACTICAL_TARGET_NONE, "Undefined domain type for target");
	if (eTargetType == AI_TACTICAL_TARGET_NONE)
	{
		return;
	}

	CvTacticalTarget* pTarget;
	pTarget = GetFirstZoneTarget(eTargetType);
	while(pTarget != NULL)
	{
		// See what units we have who can reach target this turn
		CvPlot* pPlot = GC.getMap().plot(pTarget->GetTargetX(), pTarget->GetTargetY());

		if (FindUnitsWithinStrikingDistance(pPlot, 0, 0, false /* bNoRangedUnits */, bNavalOnly, true /*bMustMoveThrough*/, false /*bIncludeBlockedUnits*/, false /*bWillPillage*/))
		{
			// Queue best one up to capture it
			ExecutePlunderTradeUnit(pPlot);

			if(GC.getLogging() && GC.getAILogging())
			{
				CvString strLogString;
				strLogString.Format("Plundering trade unit, X: %d, Y: %d", pTarget->GetTargetX(), pTarget->GetTargetY());
				LogTacticalMessage(strLogString);
			}
		}

		pTarget = GetNextZoneTarget();
	}
}

/// Move barbarian ships to disrupt usage of water improvements
void CvTacticalAI::PlotBlockadeImprovementMoves()
{
	CvTacticalTarget* pTarget;
	pTarget = GetFirstZoneTarget(AI_TACTICAL_TARGET_BLOCKADE_RESOURCE_POINT);
	while(pTarget != NULL)
	{
		// See what units we have who can reach target this turn
		CvPlot* pPlot = GC.getMap().plot(pTarget->GetTargetX(), pTarget->GetTargetY());
		if(FindUnitsWithinStrikingDistance(pPlot, 2, 0, false /* bNoRangedUnits */, true /* bNavalOnly */, false /*bMustMoveThrough*/))
		{
			// Queue best one up to capture it
			ExecuteNavalBlockadeMove(pPlot);

			if(GC.getLogging() && GC.getAILogging())
			{
				CvString strLogString;
				strLogString.Format("Blockading naval resource(s) with move to, X: %d, Y: %d", pTarget->GetTargetX(), pTarget->GetTargetY());
				LogTacticalMessage(strLogString);
			}
		}
		pTarget = GetNextZoneTarget();
	}
}

/// Assigns units to capture undefended civilians
void CvTacticalAI::PlotCivilianAttackMoves(AITacticalTargetType eTargetType)
{
	CvTacticalTarget* pTarget;
	pTarget = GetFirstZoneTarget(eTargetType);
	while(pTarget != NULL)
	{
		// See what units we have who can reach target this turn
		CvPlot* pPlot = GC.getMap().plot(pTarget->GetTargetX(), pTarget->GetTargetY());
		if(FindUnitsWithinStrikingDistance(pPlot, 1, 0, false /* bNoRangedUnits */, false /*bNavalOnly*/, false /*bMustMoveThrough*/, false /*bIncludeBlockedUnits*/, false /*bWillPillage*/, true /*bTargetUndefended*/))
		{
			// Queue best one up to capture it
			ExecuteCivilianCapture(pPlot);

			if(GC.getLogging() && GC.getAILogging())
			{
				CvString strLogString;
				switch(eTargetType)
				{
				case AI_TACTICAL_TARGET_VERY_HIGH_PRIORITY_CIVILIAN:
					strLogString.Format("Attacking very high priority civilian, X: %d, Y: %d", pTarget->GetTargetX(),
					                    pTarget->GetTargetY());
					break;
				case AI_TACTICAL_TARGET_HIGH_PRIORITY_CIVILIAN:
					strLogString.Format("Attacking high priority civilian, X: %d, Y: %d", pTarget->GetTargetX(),
					                    pTarget->GetTargetY());
					break;
				case AI_TACTICAL_TARGET_MEDIUM_PRIORITY_CIVILIAN:
					strLogString.Format("Attacking medium priority civilian, X: %d, Y: %d", pTarget->GetTargetX(),
					                    pTarget->GetTargetY());
					break;
				case AI_TACTICAL_TARGET_LOW_PRIORITY_CIVILIAN:
					strLogString.Format("Attacking low priority civilian, X: %d, Y: %d", pTarget->GetTargetX(),
					                    pTarget->GetTargetY());
					break;
				}
				LogTacticalMessage(strLogString);
			}
		}
		pTarget = GetNextZoneTarget();
	}
}

/// Find all targets that we can bombard easily
void CvTacticalAI::PlotSafeBombardMoves()
{
	const AITacticalTargetType priorities[] = { AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT,
		AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT, AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT,
		AI_TACTICAL_TARGET_EMBARKED_MILITARY_UNIT };
	const bool sp = UseSPTactics(m_pPlayer);
	for(size_t i = 0; i < sizeof(priorities) / sizeof(priorities[0]); ++i)
	{
		for(CvTacticalTarget* target = GetFirstZoneTarget(priorities[i]); target; target = GetNextZoneTarget())
		{
			CvPlot* plot = GC.getMap().plot(target->GetTargetX(), target->GetTargetY());
			if(!sp && !target->IsTargetStillAlive(m_pPlayer->GetID()))
				break;
			if(sp && (!plot || !plot->isVisible(m_pPlayer->getTeam(), false) || !plot->getVisibleEnemyDefender(m_pPlayer->GetID())))
				continue;
			m_pMap->ClearDynamicFlags();
			m_pMap->SetTargetBombardCells(plot, m_pMap->GetBestFriendlyRange(), m_pMap->CanIgnoreLOS());
			ExecuteSafeBombards(*target);
		}
	}
}

/// Assigns units to heal
void CvTacticalAI::PlotHealMoves()
{
	list<int>::iterator it;
	m_CurrentMoveUnits.clear();
	CvTacticalUnit unit;

	// Loop through all recruited units
	for(it = m_CurrentTurnUnits.begin(); it != m_CurrentTurnUnits.end(); it++)
	{
		UnitHandle pUnit = m_pPlayer->getUnit(*it);
		if(pUnit)
		{
			// Am I under 100% health and not embarked or already in a city?
			if(pUnit->GetCurrHitPoints() < pUnit->GetMaxHitPoints() && !pUnit->isEmbarked() && !pUnit->plot()->isCity())
			{
				// If I'm a naval unit I need to be in friendly territory
				if(pUnit->getDomainType() != DOMAIN_SEA || pUnit->plot()->IsFriendlyTerritory(m_pPlayer->GetID()))
				{
					if (!pUnit->IsUnderEnemyRangedAttack())
					{
						unit.SetID(pUnit->GetID());
						m_CurrentMoveUnits.push_back(unit);

						if(GC.getLogging() && GC.getAILogging())
						{
							CvString strLogString;
							strLogString.Format("Healing at, X: %d, Y: %d", pUnit->getX(), pUnit->getY());
							LogTacticalMessage(strLogString);
						}
					}
				}
			}
		}
	}

	if(m_CurrentMoveUnits.size() > 0)
	{
		ExecuteHeals();
	}
}

/// Assigns a barbarian to go protect an undefended camp
void CvTacticalAI::PlotCampDefenseMoves()
{
	CvTacticalTarget* pTarget;
	pTarget = GetFirstZoneTarget(AI_TACTICAL_TARGET_BARBARIAN_CAMP);
	while(pTarget != NULL)
	{
		CvPlot* pPlot = GC.getMap().plot(pTarget->GetTargetX(), pTarget->GetTargetY());
		if(FindUnitsWithinStrikingDistance(pPlot, 1, 0, true /* bNoRangedUnits */, false /*bNavalOnly*/, false /*bMustMoveThrough*/, false, false, false, true /*bIsDefenseCamp*/))
		{
			ExecuteMoveToPlot(pPlot);

			if(GC.getLogging() && GC.getAILogging())
			{
				CvString strLogString;
				strLogString.Format("Moving to protect camp, X: %d, Y: %d", pTarget->GetTargetX(), pTarget->GetTargetY());
				LogTacticalMessage(strLogString);
			}
		}
		pTarget = GetNextZoneTarget();
	}
}

/// Make a defensive move to garrison a city
void CvTacticalAI::PlotGarrisonMoves(int iNumTurnsAway, bool bMustAllowRangedAttack)
{
	CvTacticalTarget* pTarget;
	pTarget = GetFirstZoneTarget(AI_TACTICAL_TARGET_CITY_TO_DEFEND);
	while(pTarget != NULL)
	{
		CvPlot* pPlot = GC.getMap().plot(pTarget->GetTargetX(), pTarget->GetTargetY());
		CvCity* pCity = pPlot->getPlotCity();

		if(pCity && pCity->GetLastTurnGarrisonAssigned() < GC.getGame().getGameTurn())
		{
			// Grab units that make sense for this move type
			FindUnitsForThisMove((TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_GARRISON_ALREADY_THERE], pPlot, iNumTurnsAway, bMustAllowRangedAttack);

			if(m_CurrentMoveHighPriorityUnits.size() + m_CurrentMoveUnits.size() > 0)
			{
				ExecuteMoveToTarget(pPlot);
				if(GC.getLogging() && GC.getAILogging())
				{
					CvString strLogString;
					strLogString.Format("Garrison, X: %d, Y: %d, Priority: %d, Turns Away: %d", pTarget->GetTargetX(), pTarget->GetTargetY(), pTarget->GetAuxIntData(), iNumTurnsAway);
					if(bMustAllowRangedAttack)
					{
						strLogString += ", Allows bombard";
					}
					LogTacticalMessage(strLogString);
				}
				pCity->SetLastTurnGarrisonAssigned(GC.getGame().getGameTurn());
			}
		}
		pTarget = GetNextZoneTarget();
	}
}

/// Establish a defensive bastion adjacent to a city
void CvTacticalAI::PlotBastionMoves(int iNumTurnsAway)
{
	CvTacticalTarget* pTarget;
	pTarget = GetFirstZoneTarget(AI_TACTICAL_TARGET_DEFENSIVE_BASTION);
	while(pTarget != NULL)
	{
		// Grab units that make sense for this move type
		CvPlot* pPlot = GC.getMap().plot(pTarget->GetTargetX(), pTarget->GetTargetY());
		FindUnitsForThisMove((TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_BASTION_ALREADY_THERE], pPlot, iNumTurnsAway);

		if(m_CurrentMoveHighPriorityUnits.size() + m_CurrentMoveUnits.size() > 0)
		{
			ExecuteMoveToTarget(pPlot);
			if(GC.getLogging() && GC.getAILogging())
			{
				CvString strLogString;
				strLogString.Format("Bastion, X: %d, Y: %d, Priority: %d, Turns Away: %d", pTarget->GetTargetX(), pTarget->GetTargetY(), pTarget->GetAuxIntData(), iNumTurnsAway);
				LogTacticalMessage(strLogString);
			}
		}
		pTarget = GetNextZoneTarget();
	}
}

/// Make a defensive move to guard an improvement
void CvTacticalAI::PlotGuardImprovementMoves(int iNumTurnsAway)
{
	CvTacticalTarget* pTarget;
	pTarget = GetFirstZoneTarget(AI_TACTICAL_TARGET_IMPROVEMENT_TO_DEFEND);
	while(pTarget != NULL)
	{
		// Grab units that make sense for this move type
		CvPlot* pPlot = GC.getMap().plot(pTarget->GetTargetX(), pTarget->GetTargetY());
		FindUnitsForThisMove((TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_BASTION_ALREADY_THERE], pPlot, iNumTurnsAway);

		if(m_CurrentMoveHighPriorityUnits.size() + m_CurrentMoveUnits.size() > 0)
		{
			ExecuteMoveToTarget(pPlot);
			if(GC.getLogging() && GC.getAILogging())
			{
				CvString strLogString;
				strLogString.Format("Guard Improvement, X: %d, Y: %d, Turns Away: %d", pTarget->GetTargetX(), pTarget->GetTargetY(), iNumTurnsAway);
				LogTacticalMessage(strLogString);
			}
		}
		pTarget = GetNextZoneTarget();
	}
}

/// Pop goody huts nearby
void CvTacticalAI::PlotAncientRuinMoves(int iNumTurnsAway)
{
	CvTacticalTarget* pTarget;
	pTarget = GetFirstZoneTarget(AI_TACTICAL_TARGET_ANCIENT_RUINS);
	while(pTarget != NULL)
	{
		// Grab units that make sense for this move type
		CvPlot* pPlot = GC.getMap().plot(pTarget->GetTargetX(), pTarget->GetTargetY());
		FindUnitsForThisMove((TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_ANCIENT_RUINS], pPlot, iNumTurnsAway);

		if(m_CurrentMoveHighPriorityUnits.size() + m_CurrentMoveUnits.size() > 0)
		{
			ExecuteMoveToTarget(pPlot);

			if(GC.getLogging() && GC.getAILogging())
			{
				CvString strLogString;
				strLogString.Format("Moving to goody hut, X: %d, Y: %d, Turns Away: %d", pTarget->GetTargetX(), pTarget->GetTargetY(), iNumTurnsAway);
				LogTacticalMessage(strLogString);
			}
		}
		pTarget = GetNextZoneTarget();
	}
}

/// Set fighters to intercept
void CvTacticalAI::PlotAirInterceptMoves()
{
	list<int>::iterator it;
	m_CurrentMoveUnits.clear();
	CvTacticalUnit unit;
#if defined(MOD_AI_SMART_V3)
	std::vector<CvPlot*> checkedPlotList;
#endif
	CvTacticalDominanceZone *pZone;

	// Loop through all recruited units
	for(it = m_CurrentTurnUnits.begin(); it != m_CurrentTurnUnits.end(); it++)
	{
		UnitHandle pUnit = m_pPlayer->getUnit(*it);
		if(pUnit)
		{
			// Am I eligible to intercept?
#if defined(MOD_AI_SMART_V3)
			if (MOD_AI_SMART_V3)
			{
				// we only commandeered units which won't be rebased
				if(pUnit->canAirPatrol(NULL) && !m_pPlayer->GetMilitaryAI()->WillAirUnitRebase(pUnit.pointer()))
				{
					CvPlot* pUnitPlot = pUnit->plot();
					int iNumNearbyBombers = m_pPlayer->GetMilitaryAI()->GetNumEnemyAirUnitsInRange(pUnitPlot, pUnit->GetRange(), false/*bCountFighters*/, true/*bCountBombers*/);
					int iNumNearbyFighters = m_pPlayer->GetMilitaryAI()->GetNumEnemyAirUnitsInRange(pUnitPlot, pUnit->GetRange(), true/*bCountFighters*/, false/*bCountBombers*/);
					int iNumPlotNumAlreadySet = SamePlotFound(checkedPlotList, pUnitPlot);

					if (iNumNearbyBombers == 1)
					{
						// To at least intercept once if only one bomber found.
						iNumNearbyBombers++;
					}
					int maxInterceptorsWanted = ((iNumNearbyBombers / 2) + (iNumNearbyFighters / 4));

					if (iNumPlotNumAlreadySet < maxInterceptorsWanted)
					{
						checkedPlotList.push_back(pUnitPlot);
						unit.SetID(pUnit->GetID());
						m_CurrentMoveUnits.push_back(unit);

						if(GC.getLogging() && GC.getAILogging())
						{
							CvString strLogString;
							strLogString.Format("Ready to intercept enemy air units at, X: %d, Y: %d", pUnit->getX(), pUnit->getY());
							LogTacticalMessage(strLogString);
						}
					}
					else
					{
						CvCity* pCity = pUnitPlot->getPlotCity();
						pZone = NULL;

						if (pCity)
						{
							pZone = m_pMap->GetZoneByCity(pCity, false);
						}
						int iNumNearbyBombers = m_pPlayer->GetMilitaryAI()->GetNumEnemyAirUnitsInRange(pUnitPlot, m_iRecruitRange, false/*bCountFighters*/, true/*bCountBombers*/);

						// On a carrier or in a city where we are not dominant and near some enemy bombers?
						if (!pCity || !pZone || pZone->GetDominanceFlag() != TACTICAL_DOMINANCE_FRIENDLY)
						{
							if (iNumNearbyBombers > 0)
							{
								unit.SetID(pUnit->GetID());
								m_CurrentMoveUnits.push_back(unit);

								if(GC.getLogging() && GC.getAILogging())
								{
									CvString strLogString;
									strLogString.Format("Ready to intercept enemy air units at, X: %d, Y: %d", pUnit->getX(), pUnit->getY());
									LogTacticalMessage(strLogString);
								}
							}
						}
					}
				}
			}
			else
			{
#endif
			if(pUnit->canAirPatrol(NULL) && !m_pPlayer->GetMilitaryAI()->WillAirUnitRebase(pUnit.pointer()))
			{
				CvPlot* pUnitPlot = pUnit->plot();
					CvCity* pCity = pUnitPlot->getPlotCity();
					pZone = NULL;

					if (pCity)
					{
						pZone = m_pMap->GetZoneByCity(pCity, false);
					}
					int iNumNearbyBombers = m_pPlayer->GetMilitaryAI()->GetNumEnemyAirUnitsInRange(pUnitPlot, m_iRecruitRange, false/*bCountFighters*/, true/*bCountBombers*/);

					// On a carrier or in a city where we are not dominant and near some enemy bombers?
					if (!pCity || !pZone || pZone->GetDominanceFlag() != TACTICAL_DOMINANCE_FRIENDLY)
					{
						if (iNumNearbyBombers > 0)
						{
							unit.SetID(pUnit->GetID());
							m_CurrentMoveUnits.push_back(unit);

							if(GC.getLogging() && GC.getAILogging())
							{
								CvString strLogString;
								strLogString.Format("Ready to intercept enemy air units at, X: %d, Y: %d", pUnit->getX(), pUnit->getY());
								LogTacticalMessage(strLogString);
							}
						}
					}
			}
#if defined(MOD_AI_SMART_V3)
			}
#endif
		}
	}

	if(m_CurrentMoveUnits.size() > 0)
	{
		ExecuteAirInterceptMoves();
	}
}

/// Set fighters to air sweep
void CvTacticalAI::PlotAirSweepMoves()
{
	list<int>::iterator it;
	m_CurrentMoveUnits.clear();
	CvTacticalUnit unit;
	CvTacticalDominanceZone *pZone;

	// Loop through all recruited units
	for(it = m_CurrentTurnUnits.begin(); it != m_CurrentTurnUnits.end(); it++)
	{
		UnitHandle pUnit = m_pPlayer->getUnit(*it);
#if defined(MOD_UNITS_MAX_HP)
		if(pUnit && (pUnit->getDamage() * 2) < pUnit->GetMaxHitPoints())
#else
		if(pUnit && (pUnit->getDamage() * 2) < GC.getMAX_HIT_POINTS())
#endif
		{
			// Am I eligible to air sweep and have a target?
			if(pUnit->canAirSweep() && !m_pPlayer->GetMilitaryAI()->WillAirUnitRebase(pUnit.pointer()) && m_pPlayer->GetMilitaryAI()->GetBestAirSweepTarget(pUnit.pointer()) != NULL)
			{
				CvPlot* pUnitPlot = pUnit->plot();
				CvCity* pCity = pUnitPlot->getPlotCity();
				pZone = NULL;

				// On a carrier or in a city where we are dominant?
				if (pCity)
				{
					pZone = m_pMap->GetZoneByCity(pCity, false);
				}
				if (!pCity || !pZone || pZone->GetDominanceFlag() == TACTICAL_DOMINANCE_FRIENDLY)
				{
					unit.SetID(pUnit->GetID());
					m_CurrentMoveUnits.push_back(unit);

					if(GC.getLogging() && GC.getAILogging())
					{
						CvString strLogString;
						strLogString.Format("Ready to air sweep enemy air units at, X: %d, Y: %d", pUnit->getX(), pUnit->getY());
						LogTacticalMessage(strLogString);
					}
				}
			}
		}
	}

	if(m_CurrentMoveUnits.size() > 0)
	{
		ExecuteAirSweepMoves();
	}
}

/// Spend money to buy defenses
void CvTacticalAI::PlotEmergencyPurchases()
{
	CvCity* pCity;
	UnitHandle pCityDefender;
	CvUnit* pUnit;

	if(m_pPlayer->isMinorCiv())
	{
		return;
	}

	// Is this a dominance zone where we're defending a city?
	CvTacticalDominanceZone* pZone = GC.getGame().GetTacticalAnalysisMap()->GetZone(m_iCurrentZoneIndex);
	pCity = pZone->GetClosestCity();
	if(pCity && pCity->getOwner() == m_pPlayer->GetID() && pZone->GetTerritoryType() == TACTICAL_TERRITORY_FRIENDLY && pZone->GetEnemyUnitCount() > 0)
	{
		// Make sure the city isn't about to fall.  Test by seeing if there are high priority unit targets
		for(unsigned int iI = 0; iI < m_ZoneTargets.size() && !pCity->isCapital(); iI++)
		{
			if(m_ZoneTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT)
			{
				return;   // Abandon hope for this city; save our money to use elsewhere
			}
		}

		m_pPlayer->GetMilitaryAI()->BuyEmergencyBuilding(pCity);

		// If two defenders, assume already have land and sea and skip this city
		if (pCity->plot()->getNumDefenders(m_pPlayer->GetID()) < 2)
		{
			bool bBuyNavalUnit = false;
			bool bBuyLandUnit = false;

			pCityDefender = pCity->plot()->getBestDefender(m_pPlayer->GetID());
			if (!pCityDefender)
			{
				bBuyLandUnit = true;
				if (pCity->isCoastal())
				{
					bBuyNavalUnit = true;
				}
			}
			else
			{
				if (pCityDefender->getDomainType() == DOMAIN_LAND)
				{
					if (pCity->isCoastal())
					{
						bBuyNavalUnit = true;
					}
				}
				else
				{
					bBuyLandUnit = true;
				}
			}

			if (bBuyLandUnit)
			{
				pUnit = m_pPlayer->GetMilitaryAI()->BuyEmergencyUnit(UNITAI_CITY_BOMBARD, pCity);
				if(!pUnit)
				{
					pUnit = m_pPlayer->GetMilitaryAI()->BuyEmergencyUnit(UNITAI_RANGED, pCity);
				}
			}

			if (bBuyNavalUnit)
			{
				pUnit = m_pPlayer->GetMilitaryAI()->BuyEmergencyUnit(UNITAI_ASSAULT_SEA, pCity);
				if (pUnit)
				{
					// Bought one, don't need to buy melee naval later
					bBuyNavalUnit = false;
				}
			}

			// Always can try to buy air units
			pUnit = m_pPlayer->GetMilitaryAI()->BuyEmergencyUnit(UNITAI_ATTACK_AIR, pCity);
			if (!pUnit)
			{
				pUnit = m_pPlayer->GetMilitaryAI()->BuyEmergencyUnit(UNITAI_DEFENSE_AIR, pCity);
			}

			// Melee naval if didn't buy Ranged naval, (or not)
			//if (bBuyNavalUnit)
			//{
			//	pUnit = m_pPlayer->GetMilitaryAI()->BuyEmergencyUnit(UNITAI_ATTACK_SEA, pCity);
			//}
		}
	}
}

/// Spend money to buy defenses
void CvTacticalAI::PlotDefensiveAirlifts()
{
	vector<int> aProcessedUnits;
	list<int>::iterator it;
	CvTacticalUnit unit;
	CvCity* pCity;

	if(m_pPlayer->isMinorCiv())
	{
		return;
	}

	// Is this a dominance zone where we're defending a city and that city has an airport?
	CvTacticalDominanceZone* pZone = GC.getGame().GetTacticalAnalysisMap()->GetZone(m_iCurrentZoneIndex);
	// TODO - WH - relocation - should also check for an AllowsAirliftTo improvement
	pCity = pZone->GetClosestCity();
	if(pCity && pCity->getOwner() == m_pPlayer->GetID() && pZone->GetTerritoryType() == TACTICAL_TERRITORY_FRIENDLY && pCity->CanAirlift()&& pZone->GetEnemyUnitCount() > 0)
	{
		// Loop through all recruited units
		for (it = m_CurrentTurnUnits.begin(); it != m_CurrentTurnUnits.end(); it++)
		{
			UnitHandle pUnit = m_pPlayer->getUnit(*it);
			if(pUnit)
			{
				// If there a hex adjacent to city they can airlift to?
				for (int iI = 0; iI < NUM_DIRECTION_TYPES; iI++)
				{
					CvPlot *pLoopPlot = plotDirection(pCity->getX(), pCity->getY(), ((DirectionTypes)iI));
					if (pLoopPlot != NULL)
					{
						if (pUnit->canAirliftAt(pUnit->plot(), pLoopPlot->getX(), pLoopPlot->getY()))
						{
							pUnit->airlift(pLoopPlot->getX(), pLoopPlot->getY());

							aProcessedUnits.push_back(pUnit->GetID());

							if(GC.getLogging() && GC.getAILogging())
							{
								CvString strLogString;
								strLogString.Format("Airlifting %s to city of %s, Current X: %d, Current Y: %d", pUnit->getName().GetCString(), pCity->getName().GetCString(), pUnit->getX(), pUnit->getY());
								LogTacticalMessage(strLogString, false);
							}

							break;
						}
					}
				}
			}
		}
	}

	// Mark units processed
	vector<int>::const_iterator unitIt;
	for (unitIt = aProcessedUnits.begin(); unitIt != aProcessedUnits.end(); unitIt++)
	{
		UnitProcessed(*unitIt);
	}
}

/// Move naval units over top of unprotected embarked units
void CvTacticalAI::PlotEscortEmbarkedMoves()
{
	list<int>::iterator it;
	m_CurrentMoveUnits.clear();
	CvTacticalUnit unit;

	// Loop through all recruited units
	for(it = m_CurrentTurnUnits.begin(); it != m_CurrentTurnUnits.end(); it++)
	{
		UnitHandle pUnit = m_pPlayer->getUnit(*it);
		if(pUnit)
		{
			// Am I a naval combat unit?
			if(pUnit->getDomainType() == DOMAIN_SEA && pUnit->IsCombatUnit())
			{
				unit.SetID(pUnit->GetID());
				m_CurrentMoveUnits.push_back(unit);
			}
		}
	}

	if(m_CurrentMoveUnits.size() > 0)
	{
		ExecuteEscortEmbarkedMoves();
	}
}

// PLOT MOVES FOR ZONE TACTICAL POSTURES

/// Win an attrition campaign with bombardments
void CvTacticalAI::PlotSitAndBombardMoves()
{
	// Find primary target for zone (i.e. enemy city)
	CvTacticalTarget target;
	CvPlot* pTarget;
	bool bAttackUnderway;
	bool bAttackMade;

	CvTacticalDominanceZone* pZone = GC.getGame().GetTacticalAnalysisMap()->GetZone(m_iCurrentZoneIndex);
	if(pZone->GetClosestCity() != NULL)
	{
		// Turn off moves we don't want to mix with this posture
		TurnOffMove((TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_DAMAGE_CITY]);

		target.SetTargetType(AI_TACTICAL_TARGET_CITY);
		target.SetTargetPlayer(pZone->GetClosestCity()->getOwner());
		target.SetTargetX(pZone->GetClosestCity()->plot()->getX());
		target.SetTargetY(pZone->GetClosestCity()->plot()->getY());
		target.SetDominanceZone(pZone->GetDominanceZoneID());

		m_pMap->ClearDynamicFlags();
		pTarget = GC.getMap().plot(target.GetTargetX(), target.GetTargetY());
		m_pMap->SetTargetBombardCells(pTarget, m_pMap->GetBestFriendlyRange(), m_pMap->CanIgnoreLOS());

		// Attack primary target (city)
		bAttackUnderway = ExecuteSafeBombards(target);
		if(target.IsTargetStillAlive(m_pPlayer->GetID()))
		{
			bAttackMade = PlotCaptureCityMoves();
			if(bAttackMade)
			{
				bAttackUnderway = true;
			}
			if(target.IsTargetStillAlive(m_pPlayer->GetID()))
			{
				bAttackMade = ExecuteProtectedBombards(target, bAttackUnderway);
				if(bAttackMade)
				{
					bAttackUnderway = true;
				}
				if(target.IsTargetStillAlive(m_pPlayer->GetID()))
				{
					PlotCaptureCityMoves();
				}
			}
		}

		// Attack ancillary target (nearby units)
		for(unsigned int iI = 0; iI < m_ZoneTargets.size(); iI++)
		{
			// Is the target of an appropriate type?
			if(m_ZoneTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT ||
			        m_ZoneTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT ||
			        m_ZoneTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT)
			{
				if(m_ZoneTargets[iI].IsTargetStillAlive(m_pPlayer->GetID()))
				{
					m_pMap->ClearDynamicFlags();
					pTarget = GC.getMap().plot(m_ZoneTargets[iI].GetTargetX(), m_ZoneTargets[iI].GetTargetY());
					m_pMap->SetTargetBombardCells(pTarget, m_pMap->GetBestFriendlyRange(), m_pMap->CanIgnoreLOS());

					bAttackUnderway = ExecuteSafeBombards(m_ZoneTargets[iI]);
					if(m_ZoneTargets[iI].IsTargetStillAlive(m_pPlayer->GetID()))
					{
						ExecuteProtectedBombards(m_ZoneTargets[iI], bAttackUnderway);
					}
				}
			}
		}

		PlotCloseOnTarget(true /*bCheckDominance*/);
	}
}

/// Win an attrition campaign with bombardments
void CvTacticalAI::PlotAttritFromRangeMoves()
{
	CvPlot* pTarget;
	bool bAttackUnderway;

	// Find unit targets
	for(unsigned int iI = 0; iI < m_ZoneTargets.size(); iI++)
	{
		// Is the target of an appropriate type?
		if(m_ZoneTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT ||
		        m_ZoneTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT ||
		        m_ZoneTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT)
		{
			if(m_ZoneTargets[iI].IsTargetStillAlive(m_pPlayer->GetID()))
			{
				m_pMap->ClearDynamicFlags();
				pTarget = GC.getMap().plot(m_ZoneTargets[iI].GetTargetX(), m_ZoneTargets[iI].GetTargetY());
				m_pMap->SetTargetBombardCells(pTarget, m_pMap->GetBestFriendlyRange(), m_pMap->CanIgnoreLOS());

				bAttackUnderway = ExecuteSafeBombards(m_ZoneTargets[iI]);
				if(m_ZoneTargets[iI].IsTargetStillAlive(m_pPlayer->GetID()))
				{
					ExecuteProtectedBombards(m_ZoneTargets[iI], bAttackUnderway);
				}
			}
		}
	}
}

/// Defeat enemy units by using our advantage in numbers
void CvTacticalAI::PlotExploitFlanksMoves()
{
	CvPlot* pTarget;
	bool bAttackUnderway = false;
	bool bAttackMade;

	m_TempTargets.clear();

	// Loop through unit targets finding attack for this turn
	for(unsigned int iI = 0; iI < m_ZoneTargets.size(); iI++)
	{
		if(m_ZoneTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT ||
		        m_ZoneTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT ||
		        m_ZoneTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT)
		{
			m_pMap->ClearDynamicFlags();
			pTarget = GC.getMap().plot(m_ZoneTargets[iI].GetTargetX(), m_ZoneTargets[iI].GetTargetY());
			m_pMap->SetTargetFlankBonusCells(pTarget);

			bAttackMade = ExecuteFlankAttack(m_ZoneTargets[iI]);
			if(bAttackMade)
			{
				bAttackUnderway = true;
			}

			// No attack, see if we can set one up on this target later
			else
			{
				m_TempTargets.push_back(m_ZoneTargets[iI]);
			}
		}
	}
}

/// We have more overall strength than enemy, defeat his army first
void CvTacticalAI::PlotSteamrollMoves()
{
	m_TempTargets.clear();
	bool bAttackMade;

	// Loop through unit targets finding advantageous attacks for this turn
	for(unsigned int iI = 0; iI < m_ZoneTargets.size(); iI++)
	{
		if(m_ZoneTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT ||
		        m_ZoneTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT ||
		        m_ZoneTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT)
		{
			if(m_ZoneTargets[iI].IsTargetStillAlive(m_pPlayer->GetID()))
			{
				ExecutePriorityAttacksOnUnitTarget(m_ZoneTargets[iI]);
			}
		}
	}

	// See if there are any other anti-unit attacks we can make.
	PlotDestroyUnitMoves(AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT, true);
	PlotDestroyUnitMoves(AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT, true);
	PlotDestroyUnitMoves(AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT, true);

	// See if it is time to go after the city
	bAttackMade = PlotCaptureCityMoves();

	PlotDestroyUnitMoves(AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT, false);
	PlotDestroyUnitMoves(AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT, false);
	PlotDestroyUnitMoves(AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT, false, true);

	if(!bAttackMade)
	{
		PlotDamageCityMoves();
	}

	PlotCloseOnTarget(false /*bCheckDominance*/);
}

/// We should be strong enough to take out the city before the enemy can whittle us down with ranged attacks
void CvTacticalAI::PlotSurgicalCityStrikeMoves()
{
	CvTacticalTarget target;
	bool bAttackUnderway;

	CvTacticalDominanceZone* pZone = m_pMap->GetZone(m_iCurrentZoneIndex);
	if(pZone->GetClosestCity() != NULL)
	{
		target.SetTargetType(AI_TACTICAL_TARGET_CITY);
		target.SetTargetPlayer(pZone->GetClosestCity()->getOwner());
		target.SetTargetX(pZone->GetClosestCity()->plot()->getX());
		target.SetTargetY(pZone->GetClosestCity()->plot()->getY());
		target.SetDominanceZone(pZone->GetDominanceZoneID());
		bAttackUnderway = PlotCaptureCityMoves();

		// Any unit targets adjacent to city?
		for(unsigned int iI = 0; iI < m_ZoneTargets.size(); iI++)
		{
			if(m_ZoneTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT ||
			        m_ZoneTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT ||
			        m_ZoneTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT)
			{
				if(plotDistance(m_ZoneTargets[iI].GetTargetX(), m_ZoneTargets[iI].GetTargetY(), target.GetTargetX(), target.GetTargetY()) == 1)
				{
					if(m_ZoneTargets[iI].IsTargetStillAlive(m_pPlayer->GetID()))
					{
						ExecutePriorityAttacksOnUnitTarget(m_ZoneTargets[iI]);
					}
				}
			}
		}

		if(target.IsTargetStillAlive(m_pPlayer->GetID()))
		{
			PlotDamageCityMoves();
		}

		// Take any other really good attacks we've set up
		PlotDestroyUnitMoves(AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT, true);
		PlotDestroyUnitMoves(AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT, true);
		PlotDestroyUnitMoves(AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT, true);

		PlotCloseOnTarget(false /*bCheckDominance*/);
	}
}

/// Build a defensive shell around this city
void CvTacticalAI::PlotHedgehogMoves()
{
	// Attack priority unit targets
	for(unsigned int iI = 0; iI < m_ZoneTargets.size(); iI++)
	{
		if(m_ZoneTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT ||
		        m_ZoneTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT)
		{
			if(m_ZoneTargets[iI].IsTargetStillAlive(m_pPlayer->GetID()))
			{
				ExecutePriorityAttacksOnUnitTarget(m_ZoneTargets[iI]);
			}
		}
	}

	PlotDestroyUnitMoves(AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT, true);
	PlotDestroyUnitMoves(AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT, true);

	// But after best attacks are exhausted, go right to playing defense
	CvTacticalDominanceZone* pZone = m_pMap->GetZone(m_iCurrentZoneIndex);
	if(pZone->GetClosestCity() != NULL)
	{
		CvTacticalTarget target;
		target.SetTargetType(AI_TACTICAL_TARGET_CITY);
		target.SetTargetPlayer(pZone->GetClosestCity()->getOwner());
		target.SetTargetX(pZone->GetClosestCity()->plot()->getX());
		target.SetTargetY(pZone->GetClosestCity()->plot()->getY());
		target.SetDominanceZone(pZone->GetDominanceZoneID());
		ExecuteHedgehogDefense(target, pZone);
	}
}

/// Try to push back the invader
void CvTacticalAI::PlotCounterattackMoves()
{
	// Attack priority unit targets
	for(unsigned int iI = 0; iI < m_ZoneTargets.size(); iI++)
	{
		if(m_ZoneTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT ||
		        m_ZoneTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT)
		{
			if(m_ZoneTargets[iI].IsTargetStillAlive(m_pPlayer->GetID()))
			{
				ExecutePriorityAttacksOnUnitTarget(m_ZoneTargets[iI]);
			}
		}
	}
	PlotDestroyUnitMoves(AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT, true);
	PlotDestroyUnitMoves(AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT, true);

	// Now low priority targets
	for(unsigned int iI = 0; iI < m_ZoneTargets.size(); iI++)
	{
		if(m_ZoneTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT)
		{
			if(m_ZoneTargets[iI].IsTargetStillAlive(m_pPlayer->GetID()))
			{
				ExecutePriorityAttacksOnUnitTarget(m_ZoneTargets[iI]);
			}
		}
	}
	PlotDestroyUnitMoves(AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT, true);

	// Now targets we can't destroy
	PlotDestroyUnitMoves(AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT, false);
	PlotDestroyUnitMoves(AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT, false);
	PlotDestroyUnitMoves(AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT, false);
}

/// Withdraw out of current dominance zone
void CvTacticalAI::PlotWithdrawMoves()
{
	list<int>::iterator it;
	m_CurrentMoveUnits.clear();
	CvTacticalUnit unit;

	CvTacticalDominanceZone* pZone = m_pMap->GetZone(m_iCurrentZoneIndex);

	// Loop through all recruited units
	for(it = m_CurrentTurnUnits.begin(); it != m_CurrentTurnUnits.end(); it++)
	{
		UnitHandle pUnit = m_pPlayer->getUnit(*it);
		if(pUnit)
		{
			// Proper domain of unit?
			if(pZone->IsWater() && pUnit->getDomainType() == DOMAIN_SEA || !pZone->IsWater() && pUnit->getDomainType() == DOMAIN_LAND)
			{
				// Am I in the current dominance zone?
				int iPlotIndex = GC.getMap().plotNum(pUnit->getX(), pUnit->getY());
				if(m_pMap->GetCell(iPlotIndex)->GetDominanceZone() == m_pMap->GetZone(m_iCurrentZoneIndex)->GetDominanceZoneID())
				{
					unit.SetID(pUnit->GetID());
					m_CurrentMoveUnits.push_back(unit);
				}

				// Or am I within tactical recruit range of center of zone and in danger and not in friendly territory?
				else if(pZone->GetClosestCity() != NULL)
				{
					if(plotDistance(pZone->GetClosestCity()->getX(), pZone->GetClosestCity()->getY(), pUnit->getX(), pUnit->getY()) <= m_iRecruitRange)
					{
						CvPlot* pPlot = pUnit->plot();
						if(m_pPlayer->GetPlotDanger(*pPlot) > 0)
						{
							if(pUnit->plot()->getOwner() != pUnit->getOwner())
							{
								unit.SetID(pUnit->GetID());
								m_CurrentMoveUnits.push_back(unit);
							}
						}
					}
				}

				// Or we are withdrawing from unowned lands zone and this is a plot in danger
				else if(pZone->GetTerritoryType() == TACTICAL_TERRITORY_NO_OWNER)
				{
					CvPlot* pPlot = pUnit->plot();
					if(m_pPlayer->GetPlotDanger(*pPlot) > 0)
					{
						if(pUnit->plot()->getOwner() != pUnit->getOwner())
						{
							unit.SetID(pUnit->GetID());
							m_CurrentMoveUnits.push_back(unit);
						}
					}
				}
			}
		}
	}

	if(m_CurrentMoveUnits.size() > 0)
	{
		ExecuteWithdrawMoves();
	}
}

/// Bombard any enemy targets we can get to on shore
void CvTacticalAI::PlotShoreBombardmentMoves()
{
	CvPlot* pTarget;

	for(unsigned int iI = 0; iI < m_ZoneTargets.size(); iI++)
	{
		// Is the target of an appropriate type?
		if(m_ZoneTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT ||
		        m_ZoneTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT ||
		        m_ZoneTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT)
		{
			if(m_ZoneTargets[iI].IsTargetStillAlive(m_pPlayer->GetID()))
			{
				m_pMap->ClearDynamicFlags();
				pTarget = GC.getMap().plot(m_ZoneTargets[iI].GetTargetX(), m_ZoneTargets[iI].GetTargetY());
				m_pMap->SetTargetBombardCells(pTarget, m_pMap->GetBestFriendlyRange(), m_pMap->CanIgnoreLOS());

				ExecuteSafeBombards(m_ZoneTargets[iI]);
			}
		}
	}
	for(unsigned int iI = 0; iI < m_ZoneTargets.size(); iI++)
	{
		if(m_ZoneTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_CITY)
		{
			if(m_ZoneTargets[iI].IsTargetStillAlive(m_pPlayer->GetID()))
			{
				m_pMap->ClearDynamicFlags();
				pTarget = GC.getMap().plot(m_ZoneTargets[iI].GetTargetX(), m_ZoneTargets[iI].GetTargetY());
				m_pMap->SetTargetBombardCells(pTarget, m_pMap->GetBestFriendlyRange(), m_pMap->CanIgnoreLOS());

				ExecuteSafeBombards(m_ZoneTargets[iI]);
			}
		}
	}
}

/// Close units in on primary target of this dominance zone
void CvTacticalAI::PlotCloseOnTarget(bool bCheckDominance)
{
	CvTacticalDominanceZone* pZone = GC.getGame().GetTacticalAnalysisMap()->GetZone(m_iCurrentZoneIndex);
	if (bCheckDominance && pZone->GetDominanceFlag() == TACTICAL_DOMINANCE_ENEMY)
	{
		return;
	}

	// Flank attacks done; if in an enemy zone, close in on target
	CvTacticalTarget target;
	if(pZone->GetTerritoryType() == TACTICAL_TERRITORY_TEMP_ZONE)
	{
		target.SetTargetType(AI_TACTICAL_TARGET_BARBARIAN_CAMP);
		target.SetTargetPlayer(BARBARIAN_PLAYER);
		target.SetTargetX(pZone->GetTempZoneCenter()->getX());
		target.SetTargetY(pZone->GetTempZoneCenter()->getY());
		target.SetDominanceZone(pZone->GetDominanceZoneID());

		ExecuteCloseOnTarget(target, pZone);
	}
	else if(pZone->GetTerritoryType() == TACTICAL_TERRITORY_ENEMY && pZone->GetClosestCity() != NULL)
	{
		bool bCanSeeCity = pZone->GetClosestCity()->plot()->isVisible(m_pPlayer->getTeam());

		// If we can't see the city, be careful advancing on it.  We want to be sure we're not heavily outnumbered
		if(!bCanSeeCity || pZone->GetFriendlyStrength() > (pZone->GetEnemyStrength() / 2))
		{
			target.SetTargetType(AI_TACTICAL_TARGET_CITY);
			target.SetTargetPlayer(pZone->GetClosestCity()->getOwner());
			target.SetTargetX(pZone->GetClosestCity()->plot()->getX());
			target.SetTargetY(pZone->GetClosestCity()->plot()->getY());
			target.SetDominanceZone(pZone->GetDominanceZoneID());

			ExecuteCloseOnTarget(target, pZone);
		}
	}
}

/// Log that we couldn't find assignments for some units
void CvTacticalAI::ReviewUnassignedUnits()
{
	list<int>::iterator it;

	// Loop through all remaining units
	for(it = m_CurrentTurnUnits.begin(); it != m_CurrentTurnUnits.end(); it++)
	{
		UnitHandle pUnit = m_pPlayer->getUnit(*it);
		if(pUnit)
		{
			// Barbarians and air units aren't handled by the operational or homeland AIs
			if(pUnit->isBarbarian() || pUnit->getDomainType() == DOMAIN_AIR)
			{
				pUnit->PushMission(CvTypes::getMISSION_SKIP());
				pUnit->SetTurnProcessed(true);

				if(GC.getLogging() && GC.getAILogging())
				{
					CvString strLogString;
					CvString strTemp;
					strTemp = pUnit->getUnitInfo().GetDescription();
					strLogString.Format("Unassigned %s at, X: %d, Y: %d", strTemp.GetCString(), pUnit->getX(), pUnit->getY());
					LogTacticalMessage(strLogString);
				}
			}
		}
	}
}

// OPERATIONAL AI SUPPORT FUNCTIONS

/// Move a single stack (civilian plus escort) to its destination
void CvTacticalAI::PlotSingleHexOperationMoves(CvAIEscortedOperation* pOperation)
{
	int iUnitID;
	UnitHandle pCivilian;
	UnitHandle pEscort;
	CvPlot* pCivilianMove;
	CvPlot* pEscortMove;
	bool bSaveMoves = false;

	// Simplification - assume only 1 army per operation now
	if(pOperation->GetFirstArmyID() == -1)
	{
		return;
	}
	CvArmyAI* pThisArmy = m_pPlayer->getArmyAI(pOperation->GetFirstArmyID());
	iUnitID = pThisArmy->GetFirstUnitID();
	if(iUnitID != -1)
	{
		pCivilian = m_pPlayer->getUnit(iUnitID);
	}

	if(!pCivilian)
	{
		return;
	}

	// ESCORT AND CIVILIAN MEETING UP
	if(pThisArmy->GetArmyAIState() == ARMYAISTATE_WAITING_FOR_UNITS_TO_REINFORCE ||
	        pThisArmy->GetArmyAIState() == ARMYAISTATE_WAITING_FOR_UNITS_TO_CATCH_UP)
	{
		pEscort = m_pPlayer->getUnit(pThisArmy->GetNextUnitID());
		if(!pEscort || pEscort->TurnProcessed())
		{
			// Escort died or was poached for other tactical action, operation will clean itself up when call CheckOnTarget()
			return;
		}

		// Check to make sure escort can get to civilian
		if(pEscort->GeneratePath(pCivilian->plot()))
		{
			// He can, so have civilian remain in place
			ExecuteMoveToPlot(pCivilian, pCivilian->plot());

			if(pThisArmy->GetNumSlotsFilled() > 1)
			{
				if(pEscort)
				{
					// Move escort over
					ExecuteMoveToPlot(pEscort, pCivilian->plot());
					if(GC.getLogging() && GC.getAILogging())
					{
						CvString strTemp;
						CvString strLogString;
						strTemp = GC.getUnitInfo(pEscort->getUnitType())->GetDescription();
						strLogString.Format("Moving escorting %s to civilian for operation, Civilian X: %d, Civilian Y: %d, X: %d, Y: %d", strTemp.GetCString(), pCivilian->plot()->getX(), pCivilian->plot()->getY(), pEscort->getX(), pEscort->getY());
						LogTacticalMessage(strLogString);
					}
				}
			}
		}

		// Find a new place to meet up, look at all hexes adjacent to civilian
		else
		{
			for(int iI = 0; iI < NUM_DIRECTION_TYPES; iI++)
			{
				CvPlot* pPlot = plotDirection(pCivilian->getX(), pCivilian->getY(), ((DirectionTypes)iI));
				if(pPlot != NULL)
				{
					// Has to be somewhere we can move and be empty of other units
					if(pEscort->canEnterTerrain(*pPlot) && pEscort->canEnterTerritory(pPlot->getTeam(), false /*bIgnoreRightOfPassage*/, false /*bIsCity*/, false /*bIsDeclareWarMove*/, pPlot->getOwner()))
					{
						if(pPlot->getNumUnits() == 0)
						{
							if(pEscort->GeneratePath(pPlot) && pCivilian->GeneratePath(pPlot))
							{
								ExecuteMoveToPlot(pEscort, pPlot);
								ExecuteMoveToPlot(pCivilian, pPlot);
								if(GC.getLogging() && GC.getAILogging())
								{
									CvString strTemp;
									CvString strLogString;
									strTemp = GC.getUnitInfo(pEscort->getUnitType())->GetDescription();
									strLogString.Format("Moving escorting %s to open hex, Open hex X: %d, Open hex Y: %d, X: %d, Y: %d", strTemp.GetCString(), pPlot->getX(), pPlot->getY(), pEscort->getX(), pEscort->getY());
									LogTacticalMessage(strLogString);
									strTemp = GC.getUnitInfo(pCivilian->getUnitType())->GetDescription();
									strLogString.Format("Moving %s to open hex, Open hex X: %d, Open hex Y: %d, X: %d, Y: %d", strTemp.GetCString(), pPlot->getX(), pPlot->getY(), pCivilian->getX(), pCivilian->getY());
									LogTacticalMessage(strLogString);
								}
								return;
							}
						}
					}
				}
			}

			// Didn't find an alternative, must abort operation
			pOperation->RetargetCivilian(pCivilian.pointer(), pThisArmy);
			pCivilian->finishMoves();
			pEscort->finishMoves();
			if(GC.getLogging() && GC.getAILogging())
			{
				CvString strTemp;
				CvString strLogString;
				strLogString.Format("Retargeting civilian escort operation. No empty tile adjacent to civilian to meet.");
				LogTacticalMessage(strLogString);
			}
		}
	}

	// MOVING TO TARGET
	else
	{
		// If we're not there yet, we have work to do (otherwise CheckOnTarget() will finish operation for us)
		if(pCivilian->plot() != pOperation->GetTargetPlot())
		{
			// Look at where we'd move this turn taking units into consideration
			int iFlags = 0;
			if(pThisArmy->GetNumSlotsFilled() > 1)
			{
				iFlags = MOVE_UNITS_IGNORE_DANGER;
			}

			// Handle case of no path found at all for civilian
			if(!pCivilian->GeneratePath(pOperation->GetTargetPlot(), iFlags, false /*bReuse*/))
			{
				pOperation->RetargetCivilian(pCivilian.pointer(), pThisArmy);
				pCivilian->finishMoves();
				pEscort = m_pPlayer->getUnit(pThisArmy->GetNextUnitID());
				if(pEscort)
				{
					pEscort->finishMoves();
				}
				if(GC.getLogging() && GC.getAILogging())
				{
					CvString strLogString;
					strLogString.Format("Retargeting civilian escort operation (path lost to target), X: %d, Y: %d", pOperation->GetTargetPlot()->getX(), pOperation->GetTargetPlot()->getY());
					LogTacticalMessage(strLogString);
				}
			}

			else
			{
				pCivilianMove = pCivilian->GetPathEndTurnPlot();
				bSaveMoves = (pCivilianMove == pOperation->GetTargetPlot());
				if(pThisArmy->GetNumSlotsFilled() == 1)
				{
					ExecuteMoveToPlot(pCivilian, pCivilianMove, bSaveMoves);
					if(GC.getLogging() && GC.getAILogging())
					{
						CvString strLogString;
						CvString strTemp;
						strTemp = pCivilian->getUnitInfo().GetDescription();
						strLogString.Format("Moving %s without escort to target, X: %d, Y: %d", strTemp.GetCString(), pCivilian->plot()->getX(), pCivilian->plot()->getY());
						LogTacticalMessage(strLogString);
					}
				}

				else
				{
					pEscort = m_pPlayer->getUnit(pThisArmy->GetNextUnitID());

					// See if escort can move to the same location in one turn
					if(TurnsToReachTarget(pEscort, pCivilianMove, false /*bReusePaths*/, false /*bIgnoreUnits*/, false /*bIgnoreStacking*/, 1) <= 1)
					{
						ExecuteMoveToPlot(pCivilian, pCivilianMove, bSaveMoves);
						ExecuteMoveToPlot(pEscort, pCivilianMove);
						if(GC.getLogging() && GC.getAILogging())
						{
							CvString strLogString;
							CvString strTemp;
							strTemp = pCivilian->getUnitInfo().GetDescription();
							strLogString.Format("Moving %s to target, X: %d, Y: %d", strTemp.GetCString(), pCivilian->getX(), pCivilian->getY());
							LogTacticalMessage(strLogString);
							strTemp = pEscort->getUnitInfo().GetDescription();
							strLogString.Format("Moving escorting %s to target, X: %d, Y: %d", strTemp.GetCString(), pEscort->getX(), pEscort->getY());
							LogTacticalMessage(strLogString);
						}
					}

					else
					{
						CvTacticalAnalysisCell* pCell = GC.getGame().GetTacticalAnalysisMap()->GetCell(pCivilianMove->GetPlotIndex());
						UnitHandle pBlockingUnit = pCivilianMove->getBestDefender(m_pPlayer->GetID());

						// See if friendly blocking unit is ending the turn there, or if no blocking unit (which indicates this is somewhere civilian
						// can move that escort can't -- like minor civ territory), then find a new path based on moving the escort
						if(pCell->IsFriendlyTurnEndTile() || !pBlockingUnit)
						{
#ifdef MOD_TRAITS_CAN_FOUND_MOUNTAIN_CITY
							if(!pEscort->GeneratePath(pOperation->GetTargetPlot(), 0, false /*bReuse*/) && !pOperation->GetTargetPlot()->isMountain())
#else
							if(!pEscort->GeneratePath(pOperation->GetTargetPlot(), 0, false /*bReuse*/))
#endif
							{
								pOperation->RetargetCivilian(pCivilian.pointer(), pThisArmy);
								pCivilian->finishMoves();
								pEscort->finishMoves();
								if(GC.getLogging() && GC.getAILogging())
								{
									CvString strLogString;
									strLogString.Format("Retargeting civilian escort operation (path lost to target), X: %d, Y: %d", pOperation->GetTargetPlot()->getX(), pOperation->GetTargetPlot()->getY());
									LogTacticalMessage(strLogString);
								}
							}
							else
							{
								pEscortMove = pCivilian->GetPathEndTurnPlot();
								bSaveMoves = (pEscortMove == pOperation->GetTargetPlot());

								// See if civilian can move to the same location in one turn
								if(TurnsToReachTarget(pCivilian, pEscortMove, false /*bReusePaths*/, false /*bIgnoreUnits*/, false /*bIgnoreStacking*/, 1) <= 1)
								{
									ExecuteMoveToPlot(pEscort, pEscortMove);
									ExecuteMoveToPlot(pCivilian, pEscortMove, bSaveMoves);
									if(GC.getLogging() && GC.getAILogging())
									{
										CvString strLogString;
										CvString strTemp;
										strTemp = pEscort->getUnitInfo().GetDescription();
										strLogString.Format("Moving escorting %s to target, X: %d, Y: %d", strTemp.GetCString(), pEscort->getX(), pEscort->getY());
										LogTacticalMessage(strLogString);
										strTemp = pCivilian->getUnitInfo().GetDescription();
										strLogString.Format("Moving %s to target, X: %d, Y: %d", strTemp.GetCString(), pCivilian->getX(), pCivilian->getY());
										LogTacticalMessage(strLogString);
									}
								}
#ifdef MOD_TRAITS_CAN_FOUND_MOUNTAIN_CITY
								else if(MOD_TRAITS_CAN_FOUND_MOUNTAIN_CITY && pEscortMove->isMountain())
								{
									ExecuteMoveToPlot(pCivilian, pEscortMove, true);
									pEscort->finishMoves();
									if(GC.getLogging() && GC.getAILogging())
									{
										CvString strLogString;
										CvString strTemp;
										strTemp = pCivilian->getUnitInfo().GetDescription();
										strLogString.Format("Moving %s to target mountain, X: %d, Y: %d, Escort stand", strTemp.GetCString(), pCivilian->getX(), pCivilian->getY());
										LogTacticalMessage(strLogString);
									}
								}
#endif
								else
								{
									// Didn't find an alternative, retarget operation
									pOperation->RetargetCivilian(pCivilian.pointer(), pThisArmy);
									pCivilian->finishMoves();
									pEscort->finishMoves();
									if(GC.getLogging() && GC.getAILogging())
									{
										CvString strLogString;
										strLogString.Format("Retargeting civilian escort operation. Too many blocking units.");
										LogTacticalMessage(strLogString);
									}
								}
							}
						}

						// Looks like we should be able to move the blocking unit out of the way
						else
						{
							if(ExecuteMoveOfBlockingUnit(pBlockingUnit))
							{
								ExecuteMoveToPlot(pEscort, pCivilianMove);
								ExecuteMoveToPlot(pCivilian, pCivilianMove, bSaveMoves);
								if(GC.getLogging() && GC.getAILogging())
								{
									CvString strLogString;
									CvString strTemp;
									strTemp = pEscort->getUnitInfo().GetDescription();
									strLogString.Format("Moving escorting %s to target, X: %d, Y: %d", strTemp.GetCString(), pEscort->getX(), pEscort->getY());
									LogTacticalMessage(strLogString);
									strTemp = pCivilian->getUnitInfo().GetDescription();
									strLogString.Format("Moving %s to target, X: %d, Y: %d", strTemp.GetCString(), pCivilian->getX(), pCivilian->getY());
									LogTacticalMessage(strLogString);
								}
							}
							else
							{

								// Didn't find an alternative, try retargeting operation
								pOperation->RetargetCivilian(pCivilian.pointer(), pThisArmy);
								pCivilian->finishMoves();
								pEscort->finishMoves();
								if(GC.getLogging() && GC.getAILogging())
								{
									CvString strLogString;
									strLogString.Format("Retargeting civilian escort operation. Could not move blocking unit.");
									LogTacticalMessage(strLogString);
								}
							}
						}
					}
				}
			}
		}
	}
}

/// Move a large army to its destination against an enemy target
void CvTacticalAI::PlotEnemyTerritoryOperationMoves(CvAIEnemyTerritoryOperation* pOperation)
{
	// Simplification - assume only 1 army per operation now
	if(pOperation->GetFirstArmyID() == -1)
	{
		return;
	}
	CvArmyAI* pThisArmy = m_pPlayer->getArmyAI(pOperation->GetFirstArmyID());

	m_OperationUnits.clear();
	m_GeneralsToMove.clear();
	m_ParatroopersToMove.clear();
	pThisArmy->UpdateCheckpointTurns();

	// RECRUITING
	if(pThisArmy->GetArmyAIState() == ARMYAISTATE_WAITING_FOR_UNITS_TO_REINFORCE)
	{
		// If no estimate for when recruiting will end, let the rest of the AI use these units
		if(pThisArmy->GetTurnAtNextCheckpoint() == ARMYSLOT_UNKNOWN_TURN_AT_CHECKPOINT)
		{
			return;
		}
		else
		{
			for(int iI = 0; iI < pThisArmy->GetNumFormationEntries(); iI++)
			{
				CvArmyFormationSlot* pSlot = pThisArmy->GetFormationSlot(iI);
				if(pSlot->GetUnitID() != NO_UNIT)
				{
					// See if we are just able to get to muster point in time.  If so, time for us to head over there
					UnitHandle pUnit = m_pPlayer->getUnit(pSlot->GetUnitID());
					if(pUnit && !pUnit->TurnProcessed())
					{
						// Great general?
						if(pUnit->IsGreatGeneral() || pUnit->IsGreatAdmiral())
						{
							if(pUnit->getMoves() > 0)
							{
								CvOperationUnit operationUnit;
								operationUnit.SetUnitID(pUnit->GetID());
								operationUnit.SetPosition((MultiunitPositionTypes)m_CachedInfoTypes[eMUPOSITION_CIVILIAN_SUPPORT]);
								m_GeneralsToMove.push_back(operationUnit);
							}
						}

						else
						{
							CvMultiUnitFormationInfo* pkMultiUnitFormationInfo = GC.getMultiUnitFormationInfo(pThisArmy->GetFormationIndex());
							if(pkMultiUnitFormationInfo)
							{
								const CvFormationSlotEntry& thisSlotEntry = pkMultiUnitFormationInfo->getFormationSlotEntry(iI);

								// Continue moving to target
								if(pSlot->HasStartedOnOperation())
								{
									MoveWithFormation(pUnit, thisSlotEntry.m_ePositionType);
								}

								else
								{
									// See if we are just able to get to muster point in time.  If so, time for us to head over there
									int iTurns = TurnsToReachTarget(pUnit, pOperation->GetMusterPlot(), true /*bReusePaths*/, true, true);
									if(iTurns + GC.getGame().getGameTurn() >= pThisArmy->GetTurnAtNextCheckpoint())
									{
										pSlot->SetStartedOnOperation(true);
										MoveWithFormation(pUnit, thisSlotEntry.m_ePositionType);
									}
								}
							}
						}
					}
				}
			}
			ExecuteGatherMoves(pThisArmy);
		}
	}

	// GATHERING FORCES
	else if(pThisArmy->GetArmyAIState() == ARMYAISTATE_WAITING_FOR_UNITS_TO_CATCH_UP)
	{
		ClearEnemiesNearArmy(pThisArmy);

		// Request moves for all units
		for(int iI = 0; iI < pThisArmy->GetNumFormationEntries(); iI++)
		{
			CvArmyFormationSlot* pSlot = pThisArmy->GetFormationSlot(iI);
			if(pSlot->GetUnitID() != NO_UNIT)
			{
				UnitHandle pUnit = m_pPlayer->getUnit(pSlot->GetUnitID());
				if(pUnit && !pUnit->TurnProcessed())
				{
					// Great general or admiral?
					if(pUnit->IsGreatGeneral() || pUnit->IsGreatAdmiral())
					{
						if(pUnit->getMoves() > 0)
						{
							CvOperationUnit operationUnit;
							operationUnit.SetUnitID(pUnit->GetID());
							operationUnit.SetPosition((MultiunitPositionTypes)m_CachedInfoTypes[eMUPOSITION_CIVILIAN_SUPPORT]);
							m_GeneralsToMove.push_back(operationUnit);
						}
					}

					else
					{
						pSlot->SetStartedOnOperation(true);
						CvMultiUnitFormationInfo* pkMultiUnitFormationInfo = GC.getMultiUnitFormationInfo(pThisArmy->GetFormationIndex());
						if(pkMultiUnitFormationInfo)
						{
							const CvFormationSlotEntry& thisSlotEntry = pkMultiUnitFormationInfo->getFormationSlotEntry(iI);
							MoveWithFormation(pUnit, thisSlotEntry.m_ePositionType);
						}
					}
				}
			}
		}
			ExecuteGatherMoves(pThisArmy);
	}

	// MOVING TO TARGET
	else if(pThisArmy->GetArmyAIState() == ARMYAISTATE_MOVING_TO_DESTINATION)
	{
		// Update army's current location
		CvPlot* pThisTurnTarget;
		CvPlot* pClosestCurrentCOMonPath = NULL;
		pThisTurnTarget = pOperation->ComputeCenterOfMassForTurn(pThisArmy, &pClosestCurrentCOMonPath);
		if(pThisTurnTarget == NULL)
		{
			pOperation->SetToAbort(AI_ABORT_LOST_PATH);
			return;
		}

		pThisArmy->SetXY(pThisTurnTarget->getX(), pThisTurnTarget->getY());
		ClearEnemiesNearArmy(pThisArmy);

		// Request moves for all units
		for(int iI = 0; iI < pThisArmy->GetNumFormationEntries(); iI++)
		{
			CvArmyFormationSlot* pSlot = pThisArmy->GetFormationSlot(iI);
			if(pSlot->GetUnitID() != NO_UNIT)
			{
				UnitHandle pUnit = m_pPlayer->getUnit(pSlot->GetUnitID());
				if(pUnit && !pUnit->TurnProcessed())
				{
					// Great general?
					if(pUnit->IsGreatGeneral() || pUnit->IsGreatAdmiral())
					{
						if(pUnit->getMoves() > 0)
						{
							CvOperationUnit operationUnit;
							operationUnit.SetUnitID(pUnit->GetID());
							operationUnit.SetPosition((MultiunitPositionTypes)m_CachedInfoTypes[eMUPOSITION_CIVILIAN_SUPPORT]);
							m_GeneralsToMove.push_back(operationUnit);
						}
					}
					else
					{
						CvMultiUnitFormationInfo* pkMultiUnitFormationInfo = GC.getMultiUnitFormationInfo(pThisArmy->GetFormationIndex());
						if(pkMultiUnitFormationInfo)
						{
							const CvFormationSlotEntry& thisSlotEntry = pkMultiUnitFormationInfo->getFormationSlotEntry(iI);
							MoveWithFormation(pUnit, thisSlotEntry.m_ePositionType);
						}
					}
				}
			}
		}
		ExecuteFormationMoves(pThisArmy, pClosestCurrentCOMonPath);
	}

	if(m_ParatroopersToMove.size() > 0)
	{
		//MoveParatroopers(pThisArmy);
	}

	if(m_GeneralsToMove.size() > 0)
	{
		MoveGreatGeneral(pThisArmy);
	}
}

/// Move a large army to its destination against an enemy target
void CvTacticalAI::PlotNavalEscortOperationMoves(CvAINavalEscortedOperation* pOperation)
{
	CvUnit* pCivilian = 0, *pEscort = 0;
	int iUnitID;

	// Simplification - assume only 1 army per operation now
	if(pOperation->GetFirstArmyID() == -1)
	{
		return;
	}
	CvArmyAI* pThisArmy = m_pPlayer->getArmyAI(pOperation->GetFirstArmyID());
	iUnitID = pThisArmy->GetFirstUnitID();
	if(iUnitID != -1)
	{
		pCivilian = m_pPlayer->getUnit(iUnitID);

		iUnitID = pThisArmy->GetNextUnitID();
		if(iUnitID != -1)
		{
			pEscort = m_pPlayer->getUnit(iUnitID);
			if(pEscort != NULL && pEscort->getDomainType() != DOMAIN_LAND)
			{
				pEscort = NULL;   // Second unit wasn't the escort
			}
		}
	}

	if(!pCivilian && pOperation->IsCivilianRequired())
	{
		return;
	}

	m_OperationUnits.clear();
	pThisArmy->UpdateCheckpointTurns();

	// RECRUITING
	if(pThisArmy->GetArmyAIState() == ARMYAISTATE_WAITING_FOR_UNITS_TO_REINFORCE)
	{
		// If no estimate for when recruiting will end, let the rest of the AI use these units
		if(pThisArmy->GetTurnAtNextCheckpoint() == ARMYSLOT_UNKNOWN_TURN_AT_CHECKPOINT)
		{
			return;
		}
		else
		{
			for(int iI = 0; iI < pThisArmy->GetNumFormationEntries(); iI++)
			{
				CvArmyFormationSlot* pSlot = pThisArmy->GetFormationSlot(iI);
				if(pSlot->GetUnitID() != NO_UNIT)
				{
					// See if we are just able to get to muster point in time.  If so, time for us to head over there
					UnitHandle pUnit = m_pPlayer->getUnit(pSlot->GetUnitID());
					if(pUnit && !pUnit->TurnProcessed())
					{
						CvMultiUnitFormationInfo* pkUnitFormationInfo = GC.getMultiUnitFormationInfo(pThisArmy->GetFormationIndex());
						if (pkUnitFormationInfo)
						{
							const CvFormationSlotEntry& thisSlotEntry = pkUnitFormationInfo->getFormationSlotEntry(iI);

							// Continue moving to target
							if(pSlot->HasStartedOnOperation())
							{
								MoveWithFormation(pUnit, thisSlotEntry.m_ePositionType);
							}

							else
							{
								// See if we are just able to get to muster point in time.  If so, time for us to head over there
								int iTurns = TurnsToReachTarget(pUnit, pOperation->GetMusterPlot(), true /*bReusePaths*/, true, true);
								if(iTurns + GC.getGame().getGameTurn() >= pThisArmy->GetTurnAtNextCheckpoint())
								{
									pSlot->SetStartedOnOperation(true);
									MoveWithFormation(pUnit, thisSlotEntry.m_ePositionType);
								}
							}
						}
					}
				}
			}
			ExecuteNavalFormationMoves(pThisArmy, pOperation->GetMusterPlot());
		}
	}

	// GATHERING FORCES
	else if(pThisArmy->GetArmyAIState() == ARMYAISTATE_WAITING_FOR_UNITS_TO_CATCH_UP)
	{
		ExecuteFleetMoveToTarget(pThisArmy, pOperation->GetMusterPlot());
	}

	// MOVING TO TARGET with a civilian
	else if(pThisArmy->GetArmyAIState() == ARMYAISTATE_MOVING_TO_DESTINATION && pOperation->IsCivilianRequired())
	{
		// Update army's current location
		CvPlot* pThisTurnTarget;
		pThisTurnTarget = pThisArmy->GetCenterOfMass(DOMAIN_SEA);
		if(pThisTurnTarget != NULL)
		{
			pThisArmy->SetXY(pThisTurnTarget->getX(), pThisTurnTarget->getY());
		}

		// Settler at the target?
		if(!pCivilian->plot()->isWater() && pCivilian->plot() == pThisArmy->GetGoalPlot())
		{
			if(pCivilian->canFound(pCivilian->plot()))
			{
				pCivilian->PushMission(CvTypes::getMISSION_FOUND());
				if(GC.getLogging() && GC.getAILogging())
				{
					CvString strMsg;
					strMsg.Format("City founded, At X=%d, At Y=%d", pCivilian->plot()->getX(), pCivilian->plot()->getY());
					pOperation->LogOperationSpecialMessage(strMsg);
				}
				pOperation->SetToAbort(AI_ABORT_SUCCESS);
			}
		}

		// Is our settler and his escort both one move from the destination?  If so, targeted moves to finish up
		else if(TurnsToReachTarget(pCivilian, pOperation->GetTargetPlot()) <= 1 &&
		        (!pEscort || TurnsToReachTarget(pEscort, pOperation->GetTargetPlot()) <= 1))
		{
			ExecuteMoveToPlot(pCivilian, pOperation->GetTargetPlot(), true);
			if(GC.getLogging() && GC.getAILogging())
			{
				CvString strTemp;
				CvString strLogString;
				strTemp = GC.getUnitInfo(pCivilian->getUnitType())->GetDescription();
				strLogString.Format("Moving %s to target, X: %d, Y: %d", strTemp.GetCString(), pCivilian->getX(), pCivilian->getY());
				LogTacticalMessage(strLogString);
			}

			if(pEscort)
			{
				ExecuteMoveToPlot(pEscort, pOperation->GetTargetPlot(), false);
				if(GC.getLogging() && GC.getAILogging())
				{
					CvString strTemp;
					CvString strLogString;
					strTemp = GC.getUnitInfo(pEscort->getUnitType())->GetDescription();
					strLogString.Format("Moving %s to target, X: %d, Y: %d", strTemp.GetCString(), pEscort->getX(), pEscort->getY());
					LogTacticalMessage(strLogString);
				}
			}

			// Move naval escorts in close
			for(int iI = 2; iI < pThisArmy->GetNumFormationEntries(); iI++)
			{
				CvArmyFormationSlot* pSlot = pThisArmy->GetFormationSlot(iI);
				if(pSlot->GetUnitID() != NO_UNIT)
				{
					UnitHandle pUnit = m_pPlayer->getUnit(pSlot->GetUnitID());
					if(pUnit && !pUnit->TurnProcessed())
					{
						MoveToEmptySpaceNearTarget(pUnit, pOperation->GetTargetPlot(), false /*bLand */);
						if(GC.getLogging() && GC.getAILogging())
						{
							CvString strTemp;
							CvString strLogString;
							strTemp = GC.getUnitInfo(pUnit->getUnitType())->GetDescription();
							strLogString.Format("Moving %s near target, Now at X: %d, Y: %d", strTemp.GetCString(), pCivilian->getX(), pCivilian->getY());
							LogTacticalMessage(strLogString);
						}
					}
				}
			}
		}

		// Still further away, move as formation
		else
		{
			int iBestDistance = MAX_INT;
			CvPlot* pBestPlot = NULL;

			// Request moves for all units
			for(int iI = 0; iI < pThisArmy->GetNumFormationEntries(); iI++)
			{
				CvArmyFormationSlot* pSlot = pThisArmy->GetFormationSlot(iI);
				if(pSlot->GetUnitID() != NO_UNIT)
				{
					UnitHandle pUnit = m_pPlayer->getUnit(pSlot->GetUnitID());
					if(pUnit && !pUnit->TurnProcessed())
					{
						const CvFormationSlotEntry& thisSlotEntry = GC.getMultiUnitFormationInfo(pThisArmy->GetFormationIndex())->getFormationSlotEntry(iI);
						MoveWithFormation(pUnit, thisSlotEntry.m_ePositionType);
					}
				}
			}

			// Plot one turn of movement for the first unit in the army we find out in the water
			UnitHandle pUnitAtSea = pThisArmy->GetFirstUnitInDomain(DOMAIN_SEA);
			if(!pUnitAtSea)
			{
				pOperation->RetargetCivilian(pCivilian, pThisArmy);
				for(int iI = 0; iI < pThisArmy->GetNumFormationEntries(); iI++)
				{
					CvArmyFormationSlot* pSlot = pThisArmy->GetFormationSlot(iI);
					if(pSlot->GetUnitID() != NO_UNIT)
					{
						UnitHandle pUnit = m_pPlayer->getUnit(pSlot->GetUnitID());
						if(pUnit)
						{
							pUnit->finishMoves();
						}
					}
				}
				if(GC.getLogging() && GC.getAILogging())
				{
					CvString strLogString;
					strLogString.Format("Retargeting naval escort operation (no unit in water!), X: %d, Y: %d", pOperation->GetTargetPlot()->getX(), pOperation->GetTargetPlot()->getY());
					LogTacticalMessage(strLogString);
				}
			}
			else
			{
				int iFlags;
				if(pThisArmy->GetUnitsOfType((MultiunitPositionTypes)m_CachedInfoTypes[eMUPOSITION_NAVAL_ESCORT]) > 0)
				{
					iFlags = MOVE_UNITS_IGNORE_DANGER;
				}

				// Goal should be a water tile one hex shy of our target
				for(int iI = 0; iI < NUM_DIRECTION_TYPES; iI++)
				{
					CvPlot* pAdjacentPlot = plotDirection(pThisArmy->GetGoalX(), pThisArmy->GetGoalY(), ((DirectionTypes)iI));
					if(pAdjacentPlot != NULL && pAdjacentPlot->isWater())
					{
						if(pUnitAtSea->plot() == pAdjacentPlot)
						{
							pBestPlot = pAdjacentPlot;
							break;
						}
						else
						{
							// Using step finder could get tripped up by ocean hexes (since they are in the area but not valid movement targets for coastal vessels.  Watch this!
							int iDistance = GC.getStepFinder().GetStepDistanceBetweenPoints(m_pPlayer->GetID(), pOperation->GetEnemy(), pUnitAtSea->plot(), pAdjacentPlot);
							if(iDistance > 0 && iDistance < iBestDistance)
							{
								iBestDistance = iDistance;
								int iDistanceToMove = min(4, iDistance);
								PlayerTypes eEnemy = pOperation->GetEnemy();
								pBestPlot = GC.getStepFinder().GetXPlotsFromEnd(m_pPlayer->GetID(), eEnemy, pUnitAtSea->plot(), pAdjacentPlot, (iDistance - iDistanceToMove), false);
							}
						}
					}
				}

				if(pBestPlot == NULL)
				{
					pOperation->RetargetCivilian(pCivilian, pThisArmy);
					for(int iI = 0; iI < pThisArmy->GetNumFormationEntries(); iI++)
					{
						CvArmyFormationSlot* pSlot = pThisArmy->GetFormationSlot(iI);
						if(pSlot->GetUnitID() != NO_UNIT)
						{
							UnitHandle pUnit = m_pPlayer->getUnit(pSlot->GetUnitID());
							if(pUnit)
							{
								pUnit->finishMoves();
							}
						}
					}
					if(GC.getLogging() && GC.getAILogging())
					{
						CvString strLogString;
						strLogString.Format("Retargeting naval escort operation (path lost to target), X: %d, Y: %d", pOperation->GetTargetPlot()->getX(), pOperation->GetTargetPlot()->getY());
						LogTacticalMessage(strLogString);
					}
				}
				else
				{
					ExecuteNavalFormationMoves(pThisArmy, pBestPlot);
				}
			}
		}
	}

	// MOVING TO TARGET as an army
	else if(pThisArmy->GetArmyAIState() == ARMYAISTATE_MOVING_TO_DESTINATION && !pOperation->IsCivilianRequired())
	{
		int iBestDistance = MAX_INT;
		int iDistance;
		CvPlot *pBestPlot = NULL;
		int iSlowestMovementRate = MAX_INT;
		UnitHandle pClosestUnitAtSea;
		pBestPlot = m_pPlayer->GetMilitaryAI()->GetCoastalPlotAdjacentToTarget(pThisArmy->GetGoalPlot(), pThisArmy);

		// Error handling: couldn't find path to plot next to target
		if (pBestPlot == NULL)
		{
			pOperation->RetargetCivilian(pCivilian, pThisArmy);
			for (int iI = 0; iI < pThisArmy->GetNumFormationEntries(); iI++)
			{
				CvArmyFormationSlot *pSlot = pThisArmy->GetFormationSlot(iI);
				if (pSlot->GetUnitID() != NO_UNIT)
				{
					UnitHandle pUnit = m_pPlayer->getUnit(pSlot->GetUnitID());
					if (pUnit) 
					{
						pUnit->finishMoves();
					}
				}
			}
			if (GC.getLogging() && GC.getAILogging())
			{
				CvString strLogString;
				strLogString.Format("Retargeting naval escort operation (path lost to target), X: %d, Y: %d", pOperation->GetTargetPlot()->getX(), pOperation->GetTargetPlot()->getY());
				LogTacticalMessage(strLogString);
			}
		}

		else
		{
			// Request moves for all units, getting the slowest movement rate and the closest unit
			iBestDistance = MAX_INT;
			for (int iI = 0; iI < pThisArmy->GetNumFormationEntries(); iI++)
			{
				CvArmyFormationSlot *pSlot = pThisArmy->GetFormationSlot(iI);
				if (pSlot->GetUnitID() != NO_UNIT)
				{
					UnitHandle pUnit = m_pPlayer->getUnit(pSlot->GetUnitID());
					if (pUnit && !pUnit->TurnProcessed())
					{
						CvMultiUnitFormationInfo* pMultiUnitFormationInfo = GC.getMultiUnitFormationInfo(pThisArmy->GetFormationIndex());
						if (pMultiUnitFormationInfo)
						{
							const CvFormationSlotEntry& thisSlotEntry = pMultiUnitFormationInfo->getFormationSlotEntry(iI);
							MoveWithFormation(pUnit, thisSlotEntry.m_ePositionType);

							int iMoves = pUnit->getMoves() / GC.getMOVE_DENOMINATOR();
							if (iMoves < iSlowestMovementRate)
							{
								iSlowestMovementRate = iMoves;
							}

							// At sea?
							iDistance = GC.getStepFinder().GetStepDistanceBetweenPoints(m_pPlayer->GetID(), pOperation->GetEnemy(), pUnit->plot(), pBestPlot);
							if (iDistance > 0 && iDistance < iBestDistance)
							{
								iBestDistance = iDistance;
								pClosestUnitAtSea = pUnit;
							}
						}
					}
				}
			}	

			// Error handling: no one at sea, retarget
			if (!pClosestUnitAtSea)
			{
				pOperation->RetargetCivilian(pCivilian, pThisArmy);
				for (int iI = 0; iI < pThisArmy->GetNumFormationEntries(); iI++)
				{
					CvArmyFormationSlot *pSlot = pThisArmy->GetFormationSlot(iI);
					if (pSlot->GetUnitID() != NO_UNIT)
					{
						UnitHandle pUnit = m_pPlayer->getUnit(pSlot->GetUnitID());
						if (pUnit) 
						{
							pUnit->finishMoves();
						}
					}
				}
				if (GC.getLogging() && GC.getAILogging())
				{
					CvString strLogString;
					strLogString.Format("Retargeting naval escort operation (no unit in water!), X: %d, Y: %d", pOperation->GetTargetPlot()->getX(), pOperation->GetTargetPlot()->getY());
					LogTacticalMessage(strLogString);
				}
			}
			else
			{
				// If not close yet, find best plot for this turn's movement along path to ultimate best plot
				if (iBestDistance > iSlowestMovementRate)
				{
					pBestPlot = GC.getStepFinder().GetXPlotsFromEnd(m_pPlayer->GetID(), pOperation->GetEnemy(), pClosestUnitAtSea->plot(), pBestPlot, (iBestDistance - iSlowestMovementRate), true);					
				}
				if (pBestPlot)
				{
					pThisArmy->SetXY(pBestPlot->getX(), pBestPlot->getY());
					ExecuteNavalFormationMoves(pThisArmy, pBestPlot);
				}
				else
				{
					CvAssertMsg (false, "Naval operation logic error.");
				}
			}
		}
	}
}

/// Move a naval force that is roaming for targets
void CvTacticalAI::PlotFreeformNavalOperationMoves(CvAINavalOperation* pOperation)
{
	// Simplification - assume only 1 army per operation now
	if(pOperation->GetFirstArmyID() == -1)
	{
		return;
	}
	CvArmyAI* pThisArmy = m_pPlayer->getArmyAI(pOperation->GetFirstArmyID());

	m_OperationUnits.clear();
	pThisArmy->UpdateCheckpointTurns();

	// RECRUITING
	if(pThisArmy->GetArmyAIState() == ARMYAISTATE_WAITING_FOR_UNITS_TO_REINFORCE)
	{
		// If no estimate for when recruiting will end, let the rest of the AI use these units
		if(pThisArmy->GetTurnAtNextCheckpoint() == ARMYSLOT_UNKNOWN_TURN_AT_CHECKPOINT)
		{
			return;
		}
		else
		{
			for(int iI = 0; iI < pThisArmy->GetNumFormationEntries(); iI++)
			{
				CvArmyFormationSlot* pSlot = pThisArmy->GetFormationSlot(iI);
				if(pSlot->GetUnitID() != NO_UNIT)
				{
					// See if we are just able to get to muster point in time.  If so, time for us to head over there
					UnitHandle pUnit = m_pPlayer->getUnit(pSlot->GetUnitID());
					if(pUnit && !pUnit->TurnProcessed())
					{
						CvMultiUnitFormationInfo* pkMultiUnitFormationInfo = GC.getMultiUnitFormationInfo(pThisArmy->GetFormationIndex());
						if(pkMultiUnitFormationInfo)
						{
							const CvFormationSlotEntry& thisSlotEntry = pkMultiUnitFormationInfo->getFormationSlotEntry(iI);

							// Continue moving to target
							if(pSlot->HasStartedOnOperation())
							{
								MoveWithFormation(pUnit, thisSlotEntry.m_ePositionType);
							}
							else
							{
								// See if we are just able to get to muster point in time.  If so, time for us to head over there
								int iTurns = TurnsToReachTarget(pUnit, pOperation->GetMusterPlot(), true /*bReusePaths*/, true, true);
								if(iTurns + GC.getGame().getGameTurn() >= pThisArmy->GetTurnAtNextCheckpoint())
								{
									pSlot->SetStartedOnOperation(true);
									MoveWithFormation(pUnit, thisSlotEntry.m_ePositionType);
								}
							}
						}
					}
				}
			}
			ExecuteNavalFormationMoves(pThisArmy, pOperation->GetMusterPlot());
		}
	}

	// GATHERING FORCES
	else if(pThisArmy->GetArmyAIState() == ARMYAISTATE_WAITING_FOR_UNITS_TO_CATCH_UP)
	{
		// Get them moving to target without delay
		pOperation->ArmyInPosition(pThisArmy);
		ExecuteFleetMoveToTarget(pThisArmy, pOperation->GetTargetPlot());
	}

	// MOVING TO TARGET
	else if(pThisArmy->GetArmyAIState() == ARMYAISTATE_MOVING_TO_DESTINATION)
	{
		// Get them moving to target without delay
		pOperation->ArmyInPosition(pThisArmy);
		ExecuteFleetMoveToTarget(pThisArmy, pOperation->GetTargetPlot());
	}
}

/// Queues up attacks on enemy units on or adjacent to army's desired center
void CvTacticalAI::ClearEnemiesNearArmy(CvArmyAI* pArmy)
{
	bool bEnemyNear = false;
	CvPlot* pPlot;
	int iRange = 1;
	bool bAttackUnderway;
	bool bAttackMade = false;
	UnitHandle pUnit;

	// Loop through all appropriate targets to see if any is of concern
	for(unsigned int iI = 0; iI < m_AllTargets.size(); iI++)
	{
		// Is the target of an appropriate type?
		if(m_AllTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT ||
		        m_AllTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT ||
		        m_AllTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT)
		{
			// Is this unit near enough?
			if(plotDistance(pArmy->GetX(), pArmy->GetY(), m_AllTargets[iI].GetTargetX(), m_AllTargets[iI].GetTargetY()) <= iRange)
			{
				bEnemyNear = true;
				break;
			}
		}
	}

	if(bEnemyNear)
	{
		// Add units from army to tactical AI for this turn
		pUnit = pArmy->GetFirstUnit();
		while(pUnit)
		{
			if(!pUnit->TurnProcessed() && !pUnit->isDelayedDeath() && pUnit->canMove())
			{
				if(std::find(m_CurrentTurnUnits.begin(), m_CurrentTurnUnits.end(), pUnit->GetID()) == m_CurrentTurnUnits.end())
				{
					m_CurrentTurnUnits.push_back(pUnit->GetID());
				}
			}
			pUnit = pArmy->GetNextUnit();
		}

		// Now attack these targets
		for(unsigned int iI = 0; iI < m_AllTargets.size(); iI++)
		{
			// Is the target of an appropriate type?
			if(m_AllTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT ||
			        m_AllTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT ||
			        m_AllTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT)
			{
				if(m_AllTargets[iI].IsTargetStillAlive(m_pPlayer->GetID()))
				{
					// Is this unit near enough?
					if(plotDistance(pArmy->GetX(), pArmy->GetY(), m_AllTargets[iI].GetTargetX(), m_AllTargets[iI].GetTargetY()) <= iRange)
					{
						pPlot = GC.getMap().plot(m_AllTargets[iI].GetTargetX(), m_AllTargets[iI].GetTargetY());

						m_pMap->ClearDynamicFlags();
						m_pMap->SetTargetBombardCells(pPlot, m_pMap->GetBestFriendlyRange(), m_pMap->CanIgnoreLOS());

						bAttackUnderway = ExecuteSafeBombards(m_AllTargets[iI]);
						if(m_AllTargets[iI].IsTargetStillAlive(m_pPlayer->GetID()))
						{
							bAttackMade = ExecuteProtectedBombards(m_AllTargets[iI], bAttackUnderway);
						}
						if(bAttackMade)
						{
							bAttackUnderway = true;
						}
						if(m_AllTargets[iI].IsTargetStillAlive(m_pPlayer->GetID()))
						{
							UnitHandle pDefender = pPlot->getVisibleEnemyDefender(m_pPlayer->GetID());
							if(pDefender)
							{
								m_AllTargets[iI].SetAuxIntData(pDefender->GetCurrHitPoints());
								m_CurrentMoveCities.clear();
								if(FindUnitsWithinStrikingDistance(pPlot, 1, 0, false /* bNoRangedUnits */))
								{
									ComputeTotalExpectedDamage(&m_AllTargets[iI], pPlot);
									ExecuteAttack(&m_AllTargets[iI], pPlot, true /*bInflictWhatWeTake*/, true /*bMustSurviveAttack*/);
								}
							}
						}
					}
				}
			}
		}
	}
}

/// Store off a new unit that needs to move as part of an operational AI formation
void CvTacticalAI::MoveWithFormation(UnitHandle pUnit, MultiunitPositionTypes ePosition)
{
	if(pUnit->getMoves() > 0)
	{
		CvOperationUnit operationUnit;
		operationUnit.SetUnitID(pUnit->GetID());
		operationUnit.SetPosition(ePosition);
		m_OperationUnits.push_back(operationUnit);
	}
}

/// Gather all units requested through calls to MoveWithFormation() to army's location
void CvTacticalAI::ExecuteGatherMoves(CvArmyAI* pArmy)
{
	CvPlot* pTarget;
	UnitHandle pUnit;
	int iUnits;
	AITacticalTargetType eTargetType;
	CvPlot* pLoopPlot;

	if(m_OperationUnits.size() == 0)
	{
		return;
	}

	pTarget = pArmy->Plot();

	// Gathering - treat everyone as a melee unit; don't need ranged in the rear yet
	iUnits = m_OperationUnits.size();

	// Range around target based on number of units we need to place
	int iRange = OperationalAIHelpers::GetGatherRangeForXUnits(iUnits);

	// Try one time with computed range
	bool bFoundEnoughDeploymentPlots = false;
	if (ScoreDeploymentPlots(pTarget, pArmy, iUnits, 0, iRange))
	{
		// Did we get twice as many possible plots as units?
		if (m_TempTargets.size() >= (unsigned)(iUnits * 2))
		{
			bFoundEnoughDeploymentPlots = true;
		}
		else
		{
			m_TempTargets.clear();
			iRange = 3;
		}
	}

	if (!bFoundEnoughDeploymentPlots)
	{
		if (!ScoreDeploymentPlots(pTarget, pArmy, iUnits, 0, iRange))
		{
			if(GC.getLogging() && GC.getAILogging())
			{
				CvString strLogString;
				strLogString.Format("Operation aborting. Army ID: %d. Not enough spaces to deploy near target", pArmy->GetID());
				LogTacticalMessage(strLogString);
			}
			m_pPlayer->getAIOperation(pArmy->GetOperationID())->SetToAbort(AI_ABORT_NO_ROOM_DEPLOY);
			return;
		}
	}

	// Compute the moves to get the best deployment
	std::stable_sort(m_TempTargets.begin(), m_TempTargets.end());
	m_PotentialBlocks.clear();
	bool bDone = false;

	int iUnitsToPlace = iUnits;

	for(unsigned int iI = 0; iI < m_TempTargets.size() && !bDone; iI++)
	{
		eTargetType = m_TempTargets[iI].GetTargetType();

		pLoopPlot = GC.getMap().plot(m_TempTargets[iI].GetTargetX(), m_TempTargets[iI].GetTargetY());
		
		// Don't use if there's already a unit not in the army here
		UnitHandle pUnitAlreadyThere = pLoopPlot->getBestDefender(NO_PLAYER);
		if (!pUnitAlreadyThere || pUnitAlreadyThere->getArmyID() == pArmy->GetID())
		{
			if(FindClosestOperationUnit(pLoopPlot, true /*bSafeForRanged*/, false /*bMustBeRangedUnit*/))
			{
				for(unsigned int jJ = 0; jJ < m_CurrentMoveUnits.size(); jJ++)
				{
					CvBlockingUnit block;
					block.SetUnitID(m_CurrentMoveUnits[jJ].GetID());
					block.SetPlot(pLoopPlot);
					block.SetNumChoices((int)m_CurrentMoveUnits.size());
					block.SetDistanceToTarget(m_CurrentMoveUnits[jJ].GetMovesToTarget());
					m_PotentialBlocks.push_back(block);
				}
				iUnitsToPlace--;
				if(iUnitsToPlace == 0)
				{
					bDone = true;
				}	
			}
		}
	}

	// Now ready to make the assignments
	AssignDeployingUnits(iUnits - iUnitsToPlace);

	PerformChosenMoves();

	// Log if someone in army didn't get a move assigned (how do we address this in the future?)
	if(m_ChosenBlocks.size() < (unsigned int)(iUnits))
	{
		if(GC.getLogging() && GC.getAILogging())
		{
			CvString strMsg;
			strMsg.Format("No gather move for %d units", iUnits - m_ChosenBlocks.size());
			LogTacticalMessage(strMsg);
		}
	}
}

/// Complete moves for all units requested through calls to MoveWithFormation()
void CvTacticalAI::ExecuteFormationMoves(CvArmyAI* pArmy, CvPlot *pClosestCurrentCOMonPath)
{
	CvPlot* pTarget;
	UnitHandle pUnit;
	AITacticalTargetType eTargetType;
	CvPlot* pLoopPlot;
	FStaticVector<CvOperationUnit, SAFE_ESTIMATE_NUM_MULTIUNITFORMATION_ENTRIES, true, c_eCiv5GameplayDLL, 0>::iterator it;

	if(m_OperationUnits.size() == 0)
	{
		return;
	}

	pTarget = pArmy->Plot();

	int iMeleeUnits = 0;
	int iRangedUnits = 0;
	for(it = m_OperationUnits.begin(); it != m_OperationUnits.end(); it++)
	{
		CvUnit *pOpUnit = m_pPlayer->getUnit(it->GetUnitID());
		if (pOpUnit == NULL)
		{
			continue;
		}
		if (pOpUnit->IsCanAttackRanged())
		{
			iRangedUnits++;
		}
		else
		{
			iMeleeUnits++;
		}
	}

	// See if we have enough places to put everyone
	if(!ScoreFormationPlots(pArmy, pTarget, pClosestCurrentCOMonPath, iMeleeUnits + iRangedUnits))
	{
		if(GC.getLogging() && GC.getAILogging())
		{
			CvString strLogString;
			strLogString.Format("Operation aborting. Army ID: %d. Not enough spaces to deploy along formation's path", pArmy->GetID());
			LogTacticalMessage(strLogString);
		}
		m_pPlayer->getAIOperation(pArmy->GetOperationID())->SetToAbort(AI_ABORT_NO_ROOM_DEPLOY);
	}

	// Compute the moves to get the best deployment
	else
	{
		std::stable_sort(m_TempTargets.begin(), m_TempTargets.end());

		// First loop for melee units who should be out front
		int iMeleeUnitsToPlace = iMeleeUnits;
		bool bDone = false;
		for(unsigned int iI = 0; iI < m_TempTargets.size() && !bDone; iI++)
		{
			eTargetType = m_TempTargets[iI].GetTargetType();

			pLoopPlot = GC.getMap().plot(m_TempTargets[iI].GetTargetX(), m_TempTargets[iI].GetTargetY());

			// Don't use if there's already someone here
			if (!pLoopPlot->getBestDefender(NO_PLAYER))
			{
				if(FindClosestOperationUnit(pLoopPlot, false /*bSafeForRanged*/, false /*bMustBeRangedUnit*/))
				{
					UnitHandle pInnerUnit = m_pPlayer->getUnit(m_CurrentMoveUnits[0].GetID());
					bool bMoveWasSafe;
					MoveToUsingSafeEmbark(pInnerUnit, pLoopPlot, bMoveWasSafe);
					pInnerUnit->finishMoves();
					if(GC.getLogging() && GC.getAILogging())
					{
						CvString strMsg;
						strMsg.Format("Deploying melee unit, %s, To X: %d, To Y: %d, At X: %d, At Y: %d", pInnerUnit->getName().GetCString(), pLoopPlot->getX(), pLoopPlot->getY(), pInnerUnit->getX(), pInnerUnit->getY());
						LogTacticalMessage(strMsg);
					}
					iMeleeUnitsToPlace--;
				}
			}
			if (iMeleeUnitsToPlace == 0)
			{
				bDone = true;
			}
		}

		// Log if someone in army didn't get a move assigned
		if (iMeleeUnitsToPlace > 0)
		{
			if(GC.getLogging() && GC.getAILogging())
			{
				CvString strMsg;
				strMsg.Format("No army deployment move for %d melee units", iMeleeUnitsToPlace);
				LogTacticalMessage(strMsg);
			}
		}

		// Second loop for ranged units
		int iRangedUnitsToPlace = iRangedUnits;
		bDone = false;
		for(unsigned int iI = 0; iI < m_TempTargets.size() && !bDone; iI++)
		{
			eTargetType = m_TempTargets[iI].GetTargetType();

			pLoopPlot = GC.getMap().plot(m_TempTargets[iI].GetTargetX(), m_TempTargets[iI].GetTargetY());
			if (eTargetType == AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT)
			{
				// Don't use if there's already someone here
				if (!pLoopPlot->getBestDefender(NO_PLAYER))
				{
					if(FindClosestOperationUnit(pLoopPlot, true /*bSafeForRanged*/, true /*bMustBeRangedUnit*/))
					{
						UnitHandle pInnerUnit = m_pPlayer->getUnit(m_CurrentMoveUnits[0].GetID());
						bool bMoveWasSafe;
						MoveToUsingSafeEmbark(pInnerUnit, pLoopPlot, bMoveWasSafe);
						pInnerUnit->finishMoves();
						if(GC.getLogging() && GC.getAILogging())
						{
							CvString strMsg;
							strMsg.Format("Deploying ranged unit, %s, To X: %d, To Y: %d, At X: %d, At Y: %d", pInnerUnit->getName().GetCString(), pLoopPlot->getX(), pLoopPlot->getY(), pInnerUnit->getX(), pInnerUnit->getY());
							LogTacticalMessage(strMsg);
						}
						iRangedUnitsToPlace--;
					}
				}
			}
			if (iRangedUnitsToPlace == 0)
			{
				bDone = true;
			}
		}

		// Third loop for ranged units we couldn't put in an ideal spot
		for(unsigned int iI = 0; iI < m_TempTargets.size() && !bDone; iI++)
		{
			eTargetType = m_TempTargets[iI].GetTargetType();

			pLoopPlot = GC.getMap().plot(m_TempTargets[iI].GetTargetX(), m_TempTargets[iI].GetTargetY());

			// Don't use if there's already someone here
			if (!pLoopPlot->getBestDefender(NO_PLAYER))
			{
				if(FindClosestOperationUnit(pLoopPlot, true /*bSafeForRanged*/, true /*bMustBeRangedUnit*/))
				{
					UnitHandle pInnerUnit = m_pPlayer->getUnit(m_CurrentMoveUnits[0].GetID());
					bool bMoveWasSafe;
					MoveToUsingSafeEmbark(pInnerUnit, pLoopPlot, bMoveWasSafe);
					pInnerUnit->finishMoves();
					if(GC.getLogging() && GC.getAILogging())
					{
						CvString strMsg;
						strMsg.Format("Deploying ranged unit (Pass 2), %s, To X: %d, To Y: %d, At X: %d, At Y: %d", pInnerUnit->getName().GetCString(), pLoopPlot->getX(), pLoopPlot->getY(), pInnerUnit->getX(), pInnerUnit->getY());
						LogTacticalMessage(strMsg);
					}
					iRangedUnitsToPlace--;
				}
			}
			if (iRangedUnitsToPlace == 0)
			{
				bDone = true;
			}
		}

		// Log if someone in army didn't get a move assigned
		if (iRangedUnitsToPlace > 0)
		{
			if(GC.getLogging() && GC.getAILogging())
			{
				CvString strMsg;
				strMsg.Format("No army deployment move for %d ranged units", iRangedUnitsToPlace);
				LogTacticalMessage(strMsg);
			}
		}
	}
}

/// Pick best hexes for deploying our army (based on safety, terrain, and keeping a tight formation). Returns false if insufficient free plots.
bool CvTacticalAI::ScoreDeploymentPlots(CvPlot* pTarget, CvArmyAI* pArmy, int iNumMeleeUnits, int iNumRangedUnits, int iRange)
{
	int iDX, iDY;
	int iScore;
	CvPlot* pPlot;
	CvTacticalAnalysisCell* pCell;
	bool bSafeForDeployment;
	bool bForcedToUseWater;
	int iNumSafePlotsFound = 0;
	int iNumDeployPlotsFound = 0;
	CvTacticalTarget target;

	// We'll store the hexes we've found here
	m_TempTargets.clear();

	for(iDX = -(iRange); iDX <= iRange; iDX++)
	{
		for(iDY = -(iRange); iDY <= iRange; iDY++)
		{
			pPlot = plotXY(pTarget->getX(), pTarget->getY(), iDX, iDY);
			if(pPlot != NULL)
			{
				bSafeForDeployment = true;
				bForcedToUseWater = false;

				int iPlotDistance = plotDistance(pPlot->getX(), pPlot->getY(), pTarget->getX(), pTarget->getY());
				if(iPlotDistance <= iRange)
				{
					int iPlotIndex = GC.getMap().plotNum(pPlot->getX(), pPlot->getY());
					pCell = m_pMap->GetCell(iPlotIndex);
					CvAIOperation* pOperation = m_pPlayer->getAIOperation(pArmy->GetOperationID());

					bool bValid = false;
					if(pOperation->IsMixedLandNavalOperation() && pCell->CanUseForOperationGatheringCheckWater(true /*bWater*/))
					{
						bValid = true;
					}

					else if(pOperation->IsAllNavalOperation() && pCell->CanUseForOperationGatheringCheckWater(true /*bWater*/))
					{
						bValid = true;
					}

					else if((!pOperation->IsAllNavalOperation() && !pOperation->IsMixedLandNavalOperation()) && (pCell->CanUseForOperationGatheringCheckWater(false /*bWater*/) || GC.getMap().GetAIMapHint() & 1))
					{
						bValid = true;
						if (pCell->IsWater())
						{
							bForcedToUseWater = true;
						}
					}

					if(pOperation->IsMixedLandNavalOperation() || pOperation->IsAllNavalOperation())
					{
						if(!pArmy->IsAllOceanGoing() && pCell->IsOcean())
						{
							bValid = false;
						}
					}

					if(bValid)
					{
						// Skip this plot if friendly unit that isn't in this army
						// x64: the cell caches CvUnit* from Build; a unit deleted later this turn leaves
						// it dangling (getArmyID then reads freed memory). Walk the plot's live list.
						CvUnit* pFriendlyUnit = NULL;
						for(int iUnitLoop = 0; iUnitLoop < pPlot->getNumUnits(); iUnitLoop++)
						{
							CvUnit* pLoopUnit = pPlot->getUnitByIndex(iUnitLoop);
							if(pLoopUnit != NULL && pLoopUnit->getOwner() == m_pPlayer->GetID() && pLoopUnit->IsCombatUnit())
							{
								pFriendlyUnit = pLoopUnit;
								break;
							}
						}
						if(pFriendlyUnit != NULL)
						{
							if(pFriendlyUnit->getArmyID() != pArmy->GetID())
							{
								continue;
							}
						}

						iNumDeployPlotsFound++;
						iScore = 600 - (iPlotDistance * 100);
						if(pCell->IsSubjectToAttack())
						{
							iScore -= 100;
							bSafeForDeployment = false;
						}
						else
						{
							iNumSafePlotsFound++;
						}
						if(pCell->IsEnemyCanMovePast())
						{
							iScore -= 100;
						}
						if(pPlot->isCity() && pPlot->getOwner() == m_pPlayer->GetID())
						{
							iScore += 100;
						}
						else
						{
							iScore += pCell->GetDefenseModifier() * 2;
						}
						if (bForcedToUseWater)
						{
							iScore = 10;
						}

						pCell->SetSafeForDeployment(bSafeForDeployment);
						pCell->SetDeploymentScore(iScore);

						// Save this in our list of potential targets
						target.SetTargetX(pPlot->getX());
						target.SetTargetY(pPlot->getY());
						target.SetAuxIntData(iScore);

						// A bit of a hack -- use high priority targets to indicate safe plots for ranged units
						if(bSafeForDeployment)
						{
							target.SetTargetType(AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT);
						}
						else
						{
							target.SetTargetType(AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT);
						}

						m_TempTargets.push_back(target);
					}
				}
			}
		}
	}

	// Make sure we found enough
	if(iNumSafePlotsFound < iNumRangedUnits || iNumDeployPlotsFound < (iNumMeleeUnits + iNumRangedUnits))
	{
		return false;
	}

	return true;
}

/// Pick best hexes for deploying our army (mostly based on keeping a tight formation that is moving toward the target). Returns false if insufficient free plots.
bool CvTacticalAI::ScoreFormationPlots(CvArmyAI* pArmy, CvPlot* pForwardTarget, CvPlot *pCurrentCOM, int iNumUnits)
{
	int iDX, iDY;
	int iScore;
	CvPlot* pPlot;
	CvTacticalAnalysisCell* pCell;
	int iNumDeployPlotsFound = 0;
	CvTacticalTarget target;
	bool bForcedToUseWater;

	// We'll store the hexes we've found here
	m_TempTargets.clear();

	int iRange = 3;
	for(iDX = -(iRange); iDX <= iRange; iDX++)
	{
		for(iDY = -(iRange); iDY <= iRange; iDY++)
		{
			pPlot = plotXY(pForwardTarget->getX(), pForwardTarget->getY(), iDX, iDY);
			if(pPlot != NULL)
			{
				bForcedToUseWater = false;

				int iPlotDistance = plotDistance(pPlot->getX(), pPlot->getY(), pForwardTarget->getX(), pForwardTarget->getY());
				if(iPlotDistance <= iRange)
				{
					int iPlotIndex = GC.getMap().plotNum(pPlot->getX(), pPlot->getY());
					pCell = m_pMap->GetCell(iPlotIndex);
					CvAIOperation* pOperation = m_pPlayer->getAIOperation(pArmy->GetOperationID());

					bool bValid = false;
					if(pOperation->IsMixedLandNavalOperation() && pCell->CanUseForOperationGatheringCheckWater(true /*bWater*/))
					{
						bValid = true;
					}

					else if(pOperation->IsAllNavalOperation() && pCell->CanUseForOperationGatheringCheckWater(true /*bWater*/))
					{
						bValid = true;
					}

					else if((!pOperation->IsAllNavalOperation() && !pOperation->IsMixedLandNavalOperation()) && (pCell->CanUseForOperationGatheringCheckWater(false /*bWater*/) || GC.getMap().GetAIMapHint() & 1))
					{
						bValid = true;
						if (pCell->IsWater())
						{
							bForcedToUseWater = true;
						}
					}

					if(pOperation->IsMixedLandNavalOperation() || pOperation->IsAllNavalOperation())
					{
						if(!pArmy->IsAllOceanGoing() && pCell->IsOcean())
						{
							bValid = false;
						}
					}

					if(bValid)
					{
						// Skip this plot if friendly unit that isn't in this army
						// x64: the cell caches CvUnit* from Build; a unit deleted later this turn leaves
						// it dangling (getArmyID then reads freed memory). Walk the plot's live list.
						CvUnit* pFriendlyUnit = NULL;
						for(int iUnitLoop = 0; iUnitLoop < pPlot->getNumUnits(); iUnitLoop++)
						{
							CvUnit* pLoopUnit = pPlot->getUnitByIndex(iUnitLoop);
							if(pLoopUnit != NULL && pLoopUnit->getOwner() == m_pPlayer->GetID() && pLoopUnit->IsCombatUnit())
							{
								pFriendlyUnit = pLoopUnit;
								break;
							}
						}
						if(pFriendlyUnit != NULL)
						{
							if(pFriendlyUnit->getArmyID() != pArmy->GetID())
							{
								continue;
							}
						}

						iNumDeployPlotsFound++;

						// Score plots close to COM and turn target highest
						int iPlotDistanceFromCOM;
						if (pForwardTarget == pCurrentCOM)
						{
							iPlotDistanceFromCOM = iPlotDistance;
						}
						else
						{
							iPlotDistanceFromCOM = plotDistance(pPlot->getX(), pPlot->getY(), pCurrentCOM->getX(), pCurrentCOM->getY());
						}

						iScore = 800 - (iPlotDistance * 100) - (iPlotDistanceFromCOM * 100);

						if(pPlot->isCity() && pPlot->getOwner() == m_pPlayer->GetID())
						{
							iScore += 100;
						}
						else
						{
							iScore += pCell->GetDefenseModifier() * 2;
						}
						if (bForcedToUseWater)
						{
							iScore = 10;
						}

						// Safe if closer to rear, or if forward target and COM are the same
						bool bSafeForDeployment = iPlotDistanceFromCOM < iPlotDistance || pForwardTarget == pCurrentCOM;
						pCell->SetSafeForDeployment(bSafeForDeployment);

						// Reduce score if safe for ranged (so these don't get picked first)
						if (bSafeForDeployment)
						{
							iScore -= 200;
						}

						pCell->SetDeploymentScore(iScore);

						// Save this in our list of potential targets
						target.SetTargetX(pPlot->getX());
						target.SetTargetY(pPlot->getY());
						target.SetAuxIntData(iScore);
						// A bit of a hack -- use high priority targets to indicate safe plots for ranged units
						if(bSafeForDeployment)
						{
							target.SetTargetType(AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT);
						}
						else
						{
							target.SetTargetType(AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT);
						}
						m_TempTargets.push_back(target);
					}
				}
			}
		}
	}

	// Make sure we found enough
	if(iNumDeployPlotsFound < iNumUnits)
	{
		return false;
	}

	return true;
}

/// Complete moves for all units requested through calls to MoveWithFormation()
void CvTacticalAI::ExecuteNavalFormationMoves(CvArmyAI* pArmy, CvPlot* pTurnTarget)
{
	UnitHandle pUnit;
	int iMostUnits;
	int iLeastUnits;
	CvPlot* pLoopPlot;
	bool bMoreEscorted = true;
	FStaticVector<CvOperationUnit, SAFE_ESTIMATE_NUM_MULTIUNITFORMATION_ENTRIES, true, c_eCiv5GameplayDLL, 0>::iterator it;

	if(m_OperationUnits.size() == 0)
	{
		return;
	}

	int iNavalUnits = 0;
	int iEscortedUnits = 0;
	for(it = m_OperationUnits.begin(); it != m_OperationUnits.end(); it++)
	{
		CvUnit *pOpUnit = m_pPlayer->getUnit(it->GetUnitID());
		if (pOpUnit)
		{
			if (pOpUnit->getDomainType() == DOMAIN_LAND)
			{
				iEscortedUnits++;
			}
			else
			{
				if (pOpUnit->IsGreatAdmiral())
				{
					iEscortedUnits++;
				}
				else
				{
					iNavalUnits++;
				}
			}
		}
	}

	iMostUnits = max(iNavalUnits, iEscortedUnits);
	iLeastUnits = min(iNavalUnits, iEscortedUnits);
	if(iNavalUnits > iEscortedUnits)
	{
		bMoreEscorted = false;
	}

	// Range around turn target based on number of units we need to place
	int iRange = OperationalAIHelpers::GetGatherRangeForXUnits(iMostUnits);

	// See if we have enough places to put everyone
	if(!ScoreDeploymentPlots(pTurnTarget, pArmy, iMostUnits, 0, iRange) &&
	        !ScoreDeploymentPlots(pTurnTarget, pArmy, iMostUnits, 0, 3))
	{
		if(GC.getLogging() && GC.getAILogging())
		{
			CvString strLogString;
			strLogString.Format("Operation aborting. Army ID: %d. Not enough spaces to deploy near turn target", pArmy->GetID());
			LogTacticalMessage(strLogString);
		}
		m_pPlayer->getAIOperation(pArmy->GetOperationID())->SetToAbort(AI_ABORT_NO_ROOM_DEPLOY);
	}

	// Compute moves for whomever has more units first
	else
	{
		std::stable_sort(m_TempTargets.begin(), m_TempTargets.end());
		m_PotentialBlocks.clear();
		bool bDone = false;
		int iMostUnitsToPlace = iMostUnits;

		for(unsigned int iI = 0; iI < m_TempTargets.size() && !bDone; iI++)
		{
			pLoopPlot = GC.getMap().plot(m_TempTargets[iI].GetTargetX(), m_TempTargets[iI].GetTargetY());
			if(FindClosestNavalOperationUnit(pLoopPlot, bMoreEscorted))
			{
				for(unsigned int jJ = 0; jJ < m_CurrentMoveUnits.size(); jJ++)
				{
					CvBlockingUnit block;
					block.SetUnitID(m_CurrentMoveUnits[jJ].GetID());
					block.SetPlot(pLoopPlot);
					block.SetNumChoices((int)m_CurrentMoveUnits.size());
					block.SetDistanceToTarget(m_CurrentMoveUnits[jJ].GetMovesToTarget());
					m_PotentialBlocks.push_back(block);
				}
				iMostUnitsToPlace--;
				if(iMostUnitsToPlace == 0)
				{
					bDone = true;
				}
			}
		}

		// Now ready to make the assignments
		AssignDeployingUnits(iMostUnits - iMostUnitsToPlace);
		PerformChosenMoves(2);

		// Log if someone in army didn't get a move assigned (how do we address this in the future?)
		if(m_ChosenBlocks.size() < (unsigned int)iMostUnits)
		{
			if(GC.getLogging() && GC.getAILogging())
			{
				CvString strMsg;
				strMsg.Format("No naval deployment move for %d units in first pass", iMostUnits - m_ChosenBlocks.size());
				LogTacticalMessage(strMsg);
			}
		}
		
		if(iLeastUnits > 0)
		{
			// Now repeat for the other type of units, using the same target plots
			m_TempTargets.clear();
			CvTacticalTarget temp;

			for(unsigned int iI = 0; iI < m_ChosenBlocks.size(); iI++)
			{
				temp.SetTargetX(m_ChosenBlocks[iI].GetPlot()->getX());
				temp.SetTargetY(m_ChosenBlocks[iI].GetPlot()->getY());
				m_TempTargets.push_back(temp);
			}

			m_PotentialBlocks.clear();
			bDone = false;
			int iLeastUnitsToPlace = iLeastUnits;

			for(unsigned int iI = 0; iI < m_TempTargets.size() && !bDone; iI++)
			{
				pLoopPlot = GC.getMap().plot(m_TempTargets[iI].GetTargetX(), m_TempTargets[iI].GetTargetY());
				if(FindClosestNavalOperationUnit(pLoopPlot, !bMoreEscorted))
				{
					for(unsigned int jJ = 0; jJ < m_CurrentMoveUnits.size(); jJ++)
					{
						CvBlockingUnit block;
						block.SetUnitID(m_CurrentMoveUnits[jJ].GetID());
						block.SetPlot(pLoopPlot);
						block.SetNumChoices((int)m_CurrentMoveUnits.size());
						block.SetDistanceToTarget(m_CurrentMoveUnits[jJ].GetMovesToTarget());
						m_PotentialBlocks.push_back(block);
					}
					iLeastUnitsToPlace--;
					if(iLeastUnitsToPlace == 0)
					{
						bDone = true;
					}
				}
			}

			// Now ready to make the assignments
			AssignDeployingUnits(iLeastUnits - iLeastUnitsToPlace);
			PerformChosenMoves(2);

			if(m_ChosenBlocks.size() < (unsigned int)iLeastUnits)
			{
				if(GC.getLogging() && GC.getAILogging())
				{
					CvString strMsg;
					strMsg.Format("No naval deployment move for %d units in second pass", iLeastUnits - m_ChosenBlocks.size());
					LogTacticalMessage(strMsg);
				}
			}
		}
	}
}

/// Help protect a nearby naval operation (returns true if found one to support)
bool CvTacticalAI::PlotEscortNavalOperationMoves(CvArmyAI* pArmy)
{
	CvPlot* pTarget = NULL;
	int iOperationID;
	int iArmyID;
	CvArmyAI* pArmyToEscort;

	// Only one colonization operation at a time, so don't have to search for more than one
	if(m_pPlayer->haveAIOperationOfType(AI_OPERATION_COLONIZE, &iOperationID))
	{
		CvAIOperation* pOperation = m_pPlayer->getAIOperation(iOperationID);
		iArmyID = pOperation->GetFirstArmyID();
		if(iArmyID != -1)
		{
			pArmyToEscort = m_pPlayer->getArmyAI(iArmyID);
			if(pArmyToEscort)
			{
				pTarget = pArmyToEscort->GetCenterOfMass(DOMAIN_SEA);
			}
		}
	}

	if(pTarget)
	{
		ExecuteFleetMoveToTarget(pArmy, pTarget);
		return true;
	}

	return false;
}

/// Move a squadron of naval units to a target
void CvTacticalAI::ExecuteFleetMoveToTarget(CvArmyAI* pArmy, CvPlot* pTarget)
{
	// Request moves for all units
	for(int iI = 0; iI < pArmy->GetNumFormationEntries(); iI++)
	{
		CvArmyFormationSlot* pSlot = pArmy->GetFormationSlot(iI);
		if(pSlot->GetUnitID() != NO_UNIT)
		{
			UnitHandle pUnit = m_pPlayer->getUnit(pSlot->GetUnitID());
			if(pUnit && !pUnit->TurnProcessed())
			{
				pSlot->SetStartedOnOperation(true);

				CvMultiUnitFormationInfo* pkMultiUnitFormation = GC.getMultiUnitFormationInfo(pArmy->GetFormationIndex());
				if(pkMultiUnitFormation)
				{
					const CvFormationSlotEntry& thisSlotEntry = pkMultiUnitFormation->getFormationSlotEntry(iI);
					MoveWithFormation(pUnit, thisSlotEntry.m_ePositionType);
				}
			}
		}
	}
	ExecuteNavalFormationMoves(pArmy, pTarget);
}

// ROUTINES TO PROCESS AND SORT TARGETS

/// Mark units that can damage key items as priority targets
void CvTacticalAI::IdentifyPriorityTargets()
{
	CvCity* pLoopCity;
	int iCityLoop;
	FFastVector<CvTacticalTarget> possibleAttackers;
	int iExpectedDamage;
	int iExpectedTotalDamage;

	// Loop through each of our cities
	for(pLoopCity = m_pPlayer->firstCity(&iCityLoop); pLoopCity != NULL; pLoopCity = m_pPlayer->nextCity(&iCityLoop))
	{
		// Compile a list of units that can attack it this turn and what their expected damage is
		possibleAttackers.clear();
		iExpectedTotalDamage = 0;

		CvTacticalTarget* pTarget;
		pTarget = GetFirstUnitTarget();
		while(pTarget != NULL)
		{
			CvPlot* pPlot = GC.getMap().plot(pTarget->GetTargetX(), pTarget->GetTargetY());
			UnitHandle pEnemyUnit = pPlot->getVisibleEnemyDefender(m_pPlayer->GetID());
			if(pEnemyUnit)
			{
				iExpectedDamage = 0;

				if(pEnemyUnit->IsCanAttackRanged() && pEnemyUnit->GetMaxRangedCombatStrength(NULL, /*pCity*/ NULL, true, true) > pEnemyUnit->GetMaxAttackStrength(NULL, pLoopCity->plot(), NULL))
				{
					if(plotDistance(pEnemyUnit->getX(), pEnemyUnit->getY(), pLoopCity->getX(), pLoopCity->getY()) <= pEnemyUnit->GetRange())
					{
						if(pEnemyUnit->canEverRangeStrikeAt(pLoopCity->getX(), pLoopCity->getY()))
						{
							iExpectedDamage = pEnemyUnit->GetRangeCombatDamage(NULL, pLoopCity, false);
						}
					}
				}
				else if(CanReachInXTurns(pEnemyUnit, pLoopCity->plot(), 1))
				{
					int iAttackerStrength = pEnemyUnit->GetMaxAttackStrength(NULL, pLoopCity->plot(), NULL);
					int iDefenderStrength = pLoopCity->getStrengthValue();
					CvUnit* pFireSupportUnit = CvUnitCombat::GetFireSupportUnit(pLoopCity->getOwner(), pLoopCity->getX(), pLoopCity->getY(), pEnemyUnit->getX(), pEnemyUnit->getY());
					int iDefenderFireSupportCombatDamage = 0;
					if(pFireSupportUnit != NULL)
					{
						iDefenderFireSupportCombatDamage = pFireSupportUnit->GetRangeCombatDamage(pEnemyUnit.pointer(), NULL, false);
					}
					iExpectedDamage = pEnemyUnit->getCombatDamage(iAttackerStrength, iDefenderStrength, pEnemyUnit->getDamage() + iDefenderFireSupportCombatDamage, /*bIncludeRand*/ false, /*bAttackerIsCity*/ false, /*bDefenderIsCity*/ true);
				}
				if(iExpectedDamage > 0)
				{
					iExpectedTotalDamage += iExpectedDamage;
					possibleAttackers.push_back(*pTarget);
				}
			}
			pTarget = GetNextUnitTarget();
		}

		// If they can take the city down and they are a melee unit, then they are a high priority target
		if(iExpectedTotalDamage > (pLoopCity->GetMaxHitPoints() - pLoopCity->getDamage()))
		{
			unsigned int iAttackerIndex = 0;

			// Loop until we've found all the attackers in the unit target list
			pTarget = GetFirstUnitTarget();
			while(iAttackerIndex < possibleAttackers.size() && pTarget != NULL)
			{
				// Match based on X, Y
				if(pTarget->GetTargetX() == possibleAttackers[iAttackerIndex].GetTargetX() &&
				        pTarget->GetTargetY() == possibleAttackers[iAttackerIndex].GetTargetY())
				{
					CvPlot* pPlot = GC.getMap().plot(pTarget->GetTargetX(), pTarget->GetTargetY());
					UnitHandle pEnemyUnit = pPlot->getVisibleEnemyDefender(m_pPlayer->GetID());
					if(pEnemyUnit && pEnemyUnit->IsCanAttackRanged())
					{
						pTarget->SetTargetType(AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT);
					}
					else
					{
						pTarget->SetTargetType(AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT);
					}
					iAttackerIndex++;
				}
				pTarget = GetNextUnitTarget();
			}
		}

		// If they can damage a city they are a medium priority target
		else if(possibleAttackers.size() > 0)
		{
			unsigned int iAttackerIndex = 0;

			// Loop until we've found all the attackers in the unit target list
			pTarget = GetFirstUnitTarget();
			while(iAttackerIndex < possibleAttackers.size() && pTarget != NULL)
			{
				// Match based on X, Y
				if(pTarget->GetTargetX() == possibleAttackers[iAttackerIndex].GetTargetX() &&
				        pTarget->GetTargetY() == possibleAttackers[iAttackerIndex].GetTargetY())
				{
					if(pTarget->GetTargetType() != AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT)
					{
						pTarget->SetTargetType(AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT);
					}
					iAttackerIndex++;
				}
				pTarget = GetNextUnitTarget();
			}
		}
	}
}

/// Mark units that can damage our barbarian camps as priority targets
void CvTacticalAI::IdentifyPriorityBarbarianTargets()
{
	CvPlot* pLoopPlot;
	CvTacticalTarget* pTarget;

	for(int iI = 0; iI < GC.getMap().numPlots(); iI++)
	{
		pLoopPlot = GC.getMap().plotByIndexUnchecked(iI);
		if(pLoopPlot->getImprovementType() == GC.getBARBARIAN_CAMP_IMPROVEMENT())
		{
			pTarget = GetFirstUnitTarget();
			while(pTarget != NULL)
			{
				bool bPriorityTarget = false;

				// Skip if already a priority target (because was able to strike another camp)
				if(pTarget->GetTargetType() != AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT)
				{
					CvPlot* pPlot = GC.getMap().plot(pTarget->GetTargetX(), pTarget->GetTargetY());
					UnitHandle pEnemyUnit = pPlot->getVisibleEnemyDefender(m_pPlayer->GetID());
					if(pEnemyUnit->IsCanAttackRanged() && pEnemyUnit->GetMaxRangedCombatStrength(NULL, /*pCity*/ NULL, true, true) > pEnemyUnit->GetMaxAttackStrength(NULL, pLoopPlot, NULL))
					{
						if(plotDistance(pEnemyUnit->getX(), pEnemyUnit->getY(), pLoopPlot->getX(), pLoopPlot->getY()) <= pEnemyUnit->GetRange())
						{
							if(pEnemyUnit->canEverRangeStrikeAt(pLoopPlot->getX(), pLoopPlot->getY()))
							{
								bPriorityTarget = true;
							}
						}
					}
					else if(CanReachInXTurns(pEnemyUnit, pLoopPlot, 1))
					{
						bPriorityTarget = true;
					}
					if(bPriorityTarget)
					{
						pTarget->SetTargetType(AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT);
					}
				}
				pTarget = GetNextUnitTarget();
			}
		}
	}
}

/// Mark units that we'd like to make opportunity attacks on because of their unit type (e.g. catapults)
void CvTacticalAI::IdentifyPriorityTargetsByType()
{
	// Look through all the enemies we can see
	for(unsigned int iI = 0; iI < m_AllTargets.size(); iI++)
	{
		// Don't consider units that are already medium priority
		if(m_AllTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT ||
		        m_AllTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT)
		{
			// Ranged units will always be medium priority targets
			CvUnit* pUnit = (CvUnit*)m_AllTargets[iI].GetAuxData();
			if(pUnit->IsCanAttackRanged())
			{
				m_AllTargets[iI].SetTargetType(AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT);
			}
		}

		// Don't consider units that are already high priority
		if(m_AllTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT ||
		        m_AllTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT)
		{
			// Units defending citadels will always be high priority targets
			CvUnit* pUnit = (CvUnit*)m_AllTargets[iI].GetAuxData();
			ImprovementTypes eImprovement = pUnit->plot()->getImprovementType();
			if(pUnit->plot()->getOwner() == pUnit->getOwner() &&
			        eImprovement != NO_IMPROVEMENT && GC.getImprovementInfo(eImprovement)->GetNearbyEnemyDamage() > 0)
			{
				m_AllTargets[iI].SetTargetType(AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT);
			}
		}
	}
}

/// Don't allow tiles within 2 to both be blockade points
void CvTacticalAI::EliminateNearbyBlockadePoints()
{
	// First, sort the sentry points by priority
	std::stable_sort(m_NavalResourceBlockadePoints.begin(), m_NavalResourceBlockadePoints.end());

	// Create temporary copy of list
	TacticalList tempPoints;
	tempPoints = m_NavalResourceBlockadePoints;

	// Clear out main list
	m_NavalResourceBlockadePoints.clear();

	// Loop through all points in copy
	TacticalList::iterator it, it2;
	for(it = tempPoints.begin(); it != tempPoints.end(); ++it)
	{
		bool bFoundAdjacent = false;

		// Is it adjacent to a point in the main list?
		for(it2 = m_NavalResourceBlockadePoints.begin(); it2 != m_NavalResourceBlockadePoints.end(); ++it2)
		{
			if(plotDistance(it->GetTargetX(), it->GetTargetY(), it2->GetTargetX(), it2->GetTargetY()) <= 2)
			{
				bFoundAdjacent = true;
				break;
			}
		}

		if(!bFoundAdjacent)
		{
			m_NavalResourceBlockadePoints.push_back(*it);
		}
	}

	// Now copy all points into main target list
	for(it = m_NavalResourceBlockadePoints.begin(); it != m_NavalResourceBlockadePoints.end(); ++it)
	{
		m_AllTargets.push_back(*it);
	}
}

/// Sift through the target list and find just those that apply to the dominance zone we are currently looking at
void CvTacticalAI::ExtractTargetsForZone(CvTacticalDominanceZone* pZone /* Pass in NULL for all zones */)
{
	TacticalList::iterator it;

	m_ZoneTargets.clear();
	if(pZone == NULL)
	{
		m_ZoneTargets = m_AllTargets;
		return;
	}

	DomainTypes eDomain = DOMAIN_LAND;
	if(pZone->IsWater())
	{
		eDomain = DOMAIN_SEA;
	}

	const int iZoneID = pZone->GetDominanceZoneID();
	if(iZoneID >= (int)m_ZoneTargetIndexCache.size())
	{
		m_ZoneTargetIndexCache.resize(iZoneID + 1);
		m_ZoneTargetIndexCacheValid.resize(iZoneID + 1, 0);
	}

	std::vector<int>& zoneIndices = m_ZoneTargetIndexCache[iZoneID];

	// Cache miss: collect the indices of the targets that belong to this zone once
	if(!m_ZoneTargetIndexCacheValid[iZoneID])
	{
		CvCity* pCity = pZone->GetClosestCity();
		int iIndex = 0;
		for(it = m_AllTargets.begin(); it != m_AllTargets.end(); ++it, ++iIndex)
		{
			if(!it->IsTargetValidInThisDomain(eDomain))
			{
				continue;
			}

			if(it->GetDominanceZone() == iZoneID)
			{
				zoneIndices.push_back(iIndex);
			}

			// Not obviously in this zone, but if within 2 of city we want them anyway
			else if(pCity != NULL && plotDistance(pCity->getX(), pCity->getY(), it->GetTargetX(), it->GetTargetY()) <= 2)
			{
				zoneIndices.push_back(iIndex);
			}
		}
		m_ZoneTargetIndexCacheValid[iZoneID] = 1;
	}

	// Copy the targets by value (these are still copies of m_AllTargets entries)
	for(size_t i = 0; i < zoneIndices.size(); ++i)
	{
		m_ZoneTargets.push_back(m_AllTargets[zoneIndices[i]]);
	}
}

/// Find the first target of a requested type in current dominance zone (call after ExtractTargetsForZone())
CvTacticalTarget* CvTacticalAI::GetFirstZoneTarget(AITacticalTargetType eType)
{
	m_eCurrentTargetType = eType;
	m_iCurrentTargetIndex = 0;

	while(m_iCurrentTargetIndex < (int)m_ZoneTargets.size())
	{
		if(m_eCurrentTargetType == AI_TACTICAL_TARGET_NONE || m_ZoneTargets[m_iCurrentTargetIndex].GetTargetType() == m_eCurrentTargetType)
		{
			return &m_ZoneTargets[m_iCurrentTargetIndex];
		}
		m_iCurrentTargetIndex++;
	}

	return NULL;
}

/// Find the next target of a requested type in current dominance zone (call after GetFirstZoneTarget())
CvTacticalTarget* CvTacticalAI::GetNextZoneTarget()
{
	m_iCurrentTargetIndex++;

	while(m_iCurrentTargetIndex < (int)m_ZoneTargets.size())
	{
		if(m_eCurrentTargetType == AI_TACTICAL_TARGET_NONE || m_ZoneTargets[m_iCurrentTargetIndex].GetTargetType() == m_eCurrentTargetType)
		{
			return &m_ZoneTargets[m_iCurrentTargetIndex];
		}
		m_iCurrentTargetIndex++;
	}

	return NULL;
}

/// Find the first unit target (in full list of targets -- NOT by zone)
CvTacticalTarget* CvTacticalAI::GetFirstUnitTarget()
{
	m_iCurrentUnitTargetIndex = 0;

	while(m_iCurrentUnitTargetIndex < (int)m_AllTargets.size())
	{
		if(m_AllTargets[m_iCurrentUnitTargetIndex].GetTargetType() == AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT ||
		        m_AllTargets[m_iCurrentUnitTargetIndex].GetTargetType() == AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT ||
		        m_AllTargets[m_iCurrentUnitTargetIndex].GetTargetType() == AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT)
		{
			return &m_AllTargets[m_iCurrentUnitTargetIndex];
		}
		m_iCurrentUnitTargetIndex++;
	}

	return NULL;
}

/// Find the next unit target (call after GetFirstUnitTarget())
CvTacticalTarget* CvTacticalAI::GetNextUnitTarget()
{
	m_iCurrentUnitTargetIndex++;

	while(m_iCurrentUnitTargetIndex < (int)m_AllTargets.size())
	{
		if(m_AllTargets[m_iCurrentUnitTargetIndex].GetTargetType() == AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT ||
		        m_AllTargets[m_iCurrentUnitTargetIndex].GetTargetType() == AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT ||
		        m_AllTargets[m_iCurrentUnitTargetIndex].GetTargetType() == AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT)
		{
			return &m_AllTargets[m_iCurrentUnitTargetIndex];
		}
		m_iCurrentUnitTargetIndex++;
	}

	return NULL;
}

// ROUTINES TO EXECUTE A MISSION

/// Capture the gold from a barbarian camp
void CvTacticalAI::ExecuteBarbarianCampMove(CvPlot* pTargetPlot)
{
	// Move first one to target
	UnitHandle pUnit = m_pPlayer->getUnit(m_CurrentMoveUnits[0].GetID());
	if(pUnit)
	{
		pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), pTargetPlot->getX(), pTargetPlot->getY());
		pUnit->finishMoves();

		// Delete this unit from those we have to move
		UnitProcessed(m_CurrentMoveUnits[0].GetID());
	}
}

/// Capture an undefended civilian
void CvTacticalAI::ExecuteCivilianCapture(CvPlot* pTargetPlot)
{
	// Move first one to target
	UnitHandle pUnit = m_pPlayer->getUnit(m_CurrentMoveUnits[0].GetID());
	if(pUnit)
	{
		pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), pTargetPlot->getX(), pTargetPlot->getY());
		pUnit->finishMoves();

		// Delete this unit from those we have to move
		UnitProcessed(m_CurrentMoveUnits[0].GetID());

		pUnit->SetTacticalAIPlot(NULL);
	}
}

/// Pillage an undefended improvement
void CvTacticalAI::ExecutePillage(CvPlot* pTargetPlot)
{
	// Move first one to target
	UnitHandle pUnit = m_pPlayer->getUnit(m_CurrentMoveUnits[0].GetID());
	if(pUnit)
	{
		pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), pTargetPlot->getX(), pTargetPlot->getY());
		pUnit->PushMission(CvTypes::getMISSION_PILLAGE());
		pUnit->finishMoves();

		// Delete this unit from those we have to move
		UnitProcessed(m_CurrentMoveUnits[0].GetID());
	}
}

/// Pillage an undefended improvement
void CvTacticalAI::ExecutePlunderTradeUnit(CvPlot* pTargetPlot)
{
	// Move first one to target
	UnitHandle pUnit = m_pPlayer->getUnit(m_CurrentMoveUnits[0].GetID());
	if(pUnit)
	{
		pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), pTargetPlot->getX(), pTargetPlot->getY());
		pUnit->PushMission(CvTypes::getMISSION_PLUNDER_TRADE_ROUTE());
		pUnit->finishMoves();

		// Delete this unit from those we have to move
		UnitProcessed(m_CurrentMoveUnits[0].GetID());
	}
}

/// Paradrop in to pillage an undefended improvement
void CvTacticalAI::ExecuteParadropPillage(CvPlot* pTargetPlot)
{
	// Move first one to target
	UnitHandle pUnit = m_pPlayer->getUnit(m_CurrentMoveUnits[0].GetID());
	if(pUnit)
	{
		pUnit->PushMission(CvTypes::getMISSION_PARADROP(), pTargetPlot->getX(), pTargetPlot->getY());
		pUnit->PushMission(CvTypes::getMISSION_PILLAGE());
		pUnit->finishMoves();

		// Delete this unit from those we have to move
		UnitProcessed(m_CurrentMoveUnits[0].GetID());
	}
}

/// Attack a defended space
void CvTacticalAI::ExecuteAttack(CvTacticalTarget* pTarget, CvPlot* pTargetPlot, bool bInflictWhatWeTake, bool bMustSurviveAttack, bool bBombardOnly)
{
	void* pFirstAttacker = NULL;
	bool bFirstAttackRanged = false;
	bool bFirstAttackCity = false;

	if(PlotAlreadyTargeted(pTargetPlot) != -1)
	{
		return;
	}

	// How much damage do we still need to inflict?
	const bool spUnit = UseSPTactics(m_pPlayer) && SPUnitTarget(*pTarget);
	if(spUnit)
	{
		if(pTarget->GetSPFocus().isInvalid())
			return;
		pTarget->SetSPFocus(pTarget->GetSPFocus(), bMustSurviveAttack, bInflictWhatWeTake);
	}
	const bool spSiege = pTarget->GetTargetType() == AI_TACTICAL_TARGET_CITY && UseSPTactics(m_pPlayer);
	if(spSiege && !IsSPEnemyCity(m_pPlayer, *pTarget, pTargetPlot))
		return;
	const bool captureOnly = spSiege && pTarget->GetAuxIntData() <= 1;
	int capturer = spSiege ? ChooseSPCapturer(m_pPlayer, pTargetPlot, m_CurrentMoveUnits) : -1;
	const bool contain = spSiege && (bBombardOnly || SPContainSiege(*this, pTargetPlot->getPlotCity(), capturer,
		SPInspectFront(m_pPlayer, pTargetPlot->getPlotCity(), capturer)));
	if(contain)
	{
		if(captureOnly)
			return;
		// A released hybrid now contributes a shot rather than its melee estimate.
		for(size_t i = 0; capturer != -1 && i < m_CurrentMoveUnits.size(); ++i)
		{
			if(m_CurrentMoveUnits[i].GetID() != capturer)
				continue;
			CvUnit* unit = m_pPlayer->getUnit(capturer);
			if(unit && unit->IsCanAttackRanged())
			{
				m_CurrentMoveUnits[i].SetExpectedSelfDamage(0);
				m_CurrentMoveUnits[i].SetExpectedTargetDamage(unit->GetRangeCombatDamage(NULL, pTargetPlot->getPlotCity(), false));
			}
			break;
		}
		capturer = -1;
	}
	int iDamageRemaining = (pTarget->GetAuxIntData() * (100 + GC.getAI_TACTICAL_OVERKILL_PERCENT())) / 100;
	// A hostile city at zero displayed HP still needs a legal occupier.
	if(captureOnly)
		iDamageRemaining = max(1, iDamageRemaining);

#if defined(MOD_AI_SMART_V3)
	if (MOD_AI_SMART_V3)
	{
		// Start by sending possible air sweeps
		for(unsigned int iI = 0; iI < m_CurrentAirUnits.size(); iI++)
		{
			UnitHandle pUnit = m_pPlayer->getUnit(m_CurrentAirUnits[iI].GetID());

			if(pUnit && !pUnit->TurnProcessed())
			{
				if(pUnit->canAirSweep())
				{
					if (pTarget)
					{
						pUnit->PushMission(CvTypes::getMISSION_AIR_SWEEP(), pTargetPlot->getX(), pTargetPlot->getY());
						if(!SPStillThere(m_pPlayer, m_CurrentAirUnits[iI].GetID()))
							continue;
						UnitProcessed(m_CurrentAirUnits[iI].GetID(), false /*bMarkTacticalMap*/);

						if(GC.getLogging() && GC.getAILogging())
						{
							CvString strMsg;
							strMsg.Format("Sending %s to air sweep prior to attack to Target X: %d, Y: %d", pUnit->getName().GetCString(), pTargetPlot->getX(), pTargetPlot->getY());
							LogTacticalMessage(strMsg);
						}
					}
				}
			}
		}
	}
#endif

	// Start by applying damage from city bombards
	for(unsigned int iI = 0; iI < m_CurrentMoveCities.size() && iDamageRemaining > 0; iI++)
	{
		CvCity* pCity = m_pPlayer->getCity(m_CurrentMoveCities[iI].GetID());
		if(pCity != NULL)
		{
			if(spUnit)
			{
				SPStrike hit = {};
				if(!SPReadyStrike(m_pPlayer, *pTarget, pTargetPlot, NULL, pCity, true, hit))
					continue;
				m_CurrentMoveCities[iI].SetExpectedTargetDamage(hit.damage);
			}
			if(QueueAttack(pCity, pTarget, true /*bRanged*/, true /*bCity*/))
			{
				pFirstAttacker = (void*)pCity;
				bFirstAttackRanged = true;
				bFirstAttackCity = true;
			}

			// Subtract off expected damage
			iDamageRemaining -= m_CurrentMoveCities[iI].GetExpectedTargetDamage();
		}
	}

	SPAssaultWave wave = {};
	if(spSiege)
	{
		iDamageRemaining = max(0, pTarget->GetAuxIntData() - 1);
		// A sweep may have changed the target. No occupancy check can be
		// made with a stale city pointer.
		if(!contain && IsSPEnemyCity(m_pPlayer, *pTarget, pTargetPlot) && IsSPRivalCity(*pTargetPlot->getPlotCity()))
		{
			CvCity* city = pTargetPlot->getPlotCity();
			if(city->getOriginalOwner() != m_pPlayer->GetID() && !pTargetPlot->IsFriendlyTerritory(m_pPlayer->GetID()))
			{
				wave.pressure = m_pPlayer->GetMilitaryAI()->GetSPBudgetPressure(city->getOwner());
				wave.stretch = m_pPlayer->GetMilitaryAI()->GetSPFrontStretch(pTargetPlot);
				const SPSiegeRecord* history = SPSite(*this, city);
				wave.sent = history && history->lastAttack == GC.getGame().getGameTurn() && history->melee;
			}
		}
	}

#if defined(MOD_AI_SMART_V3)
	if (MOD_AI_SMART_V3)
	{
		// Make a list of adjacent plots
		std::vector<CvPlot *> plotList;
		for(int iDirectionLoop = 0; iDirectionLoop < NUM_DIRECTION_TYPES; ++iDirectionLoop)
		{
			CvPlot* pAdjacentPlot = plotDirection(pTargetPlot->getX(), pTargetPlot->getY(), ((DirectionTypes)iDirectionLoop));
			if (pAdjacentPlot)
			{
				int iPlotIndex = GC.getMap().plotNum(pAdjacentPlot->getX(), pAdjacentPlot->getY());
				CvTacticalAnalysisCell *pCell = m_pMap->GetCell(iPlotIndex);
				if(pAdjacentPlot != NULL && pAdjacentPlot->getNumDefenders(pTarget->GetTargetPlayer()) == 0 && !pCell->IsEnemyCity())
				{
					plotList.push_back(pAdjacentPlot);
				}
			}
		}

		// First loop for melee units just to reposition.
		for(unsigned int iI = 0; !contain && iI < m_CurrentMoveUnits.size(); iI++)
		{
			if(!bInflictWhatWeTake || m_CurrentMoveUnits[iI].GetExpectedTargetDamage() >= m_CurrentMoveUnits[iI].GetExpectedSelfDamage())
			{
				UnitHandle pUnit = m_pPlayer->getUnit(m_CurrentMoveUnits[iI].GetID());

				if(pUnit)
				{
					if(pUnit->getMoves() > 0 && (!bMustSurviveAttack || ((m_CurrentMoveUnits[iI].GetExpectedSelfDamage() + pUnit->getDamage()) < pUnit->GetMaxHitPoints())))
					{
						// Are we a melee unit
						if(!pUnit->IsCanAttackRanged() || captureOnly)
						{
							bool unitHasMoved = false;

							// Not adjacent
							if (plotDistance(pUnit->getX(), pUnit->getY(), pTargetPlot->getX(), pTargetPlot->getY()) > 1)
							{
								// Find spaces adjacent to target we can move into with MP left
								// Do not crowd an undefended final approach with the rest of the army.
								if(captureOnly && capturer != -1)
									continue;
								if(wave.Limited() && !captureOnly)
								{
									const int health = 100 * pUnit->GetCurrHitPoints() / max(1, pUnit->GetMaxHitPoints());
									if(!wave.Advance(health, capturer != -1))
									{
										SPLogWave(*this, "Hold", wave, pTargetPlot, pUnit->GetID(), health);
										continue;
									}
								}
								std::vector<CvPlot*>::iterator it;

								for (it = plotList.begin(); it != plotList.end(); it++)
								{
									if (spUnit ? SPApproachOpen(pUnit.pointer(), *it) : TurnsToReachTarget(pUnit, *it, false, false, true, 0) == 0)
									{
										// Move up there
										pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), (*it)->getX(), (*it)->getY());
										plotList.erase(it);
										++wave.staged;
										unitHasMoved = true;
										break;
									}
								}

								// Didn't find an open hex
								if (!unitHasMoved)
								{
									if(GC.getLogging() && GC.getAILogging())
									{
										CvString strMsg;
										strMsg.Format("Not enough free hexes next for all melee units to attack, Target X: %d, Y: %d", pTargetPlot->getX(), pTargetPlot->getY());
										LogTacticalMessage(strMsg);
									}

									// Move up if we can
									if (MoveToEmptySpaceNearTarget(pUnit, pTargetPlot, (pUnit->getDomainType() == DOMAIN_LAND)))
									{
										++wave.staged;
										if(GC.getLogging() && GC.getAILogging())
										{
											CvString strMsg;
											strMsg.Format("Moving adjacent for attack next turn, Now at X: %d, Y: %d", pUnit->getX(), pUnit->getY());
											LogTacticalMessage(strMsg);
										}
									}
								}
							}
						}
					}
				}
			}
			else
			{
				if(GC.getLogging() && GC.getAILogging())
				{
					CvString strMsg;
					strMsg.Format("Not attacking with unit. Can't generate a good damage ratio.");
					LogTacticalMessage(strMsg);
				}
			}
		}
	}
#endif

	// First loop is ranged units only
	for(unsigned int iI = 0; iI < m_CurrentMoveUnits.size() && iDamageRemaining > 0; iI++)
	{
		if(!bInflictWhatWeTake || m_CurrentMoveUnits[iI].GetExpectedTargetDamage() >= m_CurrentMoveUnits[iI].GetExpectedSelfDamage())
		{
			UnitHandle pUnit = m_pPlayer->getUnit(m_CurrentMoveUnits[iI].GetID());
			if(pUnit)
			{
				if(pUnit->getMoves() > 0)
				{
#if defined(MOD_AI_SMART_V3)
					if (MOD_AI_SMART_V3)
					{
						// Are we a ranged unit
						if(spSiege && (captureOnly || pUnit->GetID() == capturer))
							continue;
						if(pUnit->IsCanAttackRanged())
						{
							bool bQueueTryRangedAttack = false;

							// Are we in range and do we have LOS to the target?
							if((plotDistance(pUnit->getX(), pUnit->getY(), pTargetPlot->getX(), pTargetPlot->getY()) <= pUnit->GetRange()) && (pUnit->canEverRangeStrikeAt(pTargetPlot->getX(), pTargetPlot->getY())))
							{
								bQueueTryRangedAttack = true;
							}
							else
							{
								// Not in range/ not LOS: then lets try to reposition unit.
								CvPlot* repositionPlot = GetBestRepositionPlot(pUnit, pTargetPlot);

								if (repositionPlot != NULL)
								{
									if(GC.getLogging() && GC.getAILogging())
									{
										CvString strMsg;
										strMsg.Format("Repositioning ranged unit from X: %d, Y: %d to X: %d, Y: %d", pUnit->getX(), pUnit->getY(), repositionPlot->getX(), repositionPlot->getY());
										LogTacticalMessage(strMsg);
									}

									pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), repositionPlot->getX(), repositionPlot->getY());
									if(!SPStillThere(m_pPlayer, m_CurrentMoveUnits[iI].GetID()))
										continue;
									bQueueTryRangedAttack = true;
								}
							}

							if (bQueueTryRangedAttack)
							{
								// Do we have LOS to the target?
								if(pUnit->canEverRangeStrikeAt(pTargetPlot->getX(), pTargetPlot->getY()))
								{
									// Do we need to set up to make a ranged attack?
									if(pUnit->canSetUpForRangedAttack(NULL))
									{
										pUnit->setSetUpForRangedAttack(true);
										if(GC.getLogging() && GC.getAILogging())
										{
											CvString strTemp;
											CvString strMsg;
											strTemp = GC.getUnitInfo(pUnit->getUnitType())->GetDescription();
											strMsg.Format("Set up %s for ranged attack", strTemp.GetCString());
											LogTacticalMessage(strMsg);
										}
										if(!pUnit->canMove())
										{
											pUnit->SetTacticalAIPlot(NULL);
											UnitProcessed(pUnit->GetID());
										}
									}

									// Can we hit it with a ranged attack?  If so, that gets first priority
									if(pUnit->canMove() && pUnit->canRangeStrikeAt(pTargetPlot->getX(), pTargetPlot->getY()))
									{
										// Queue up this attack
										if(spUnit)
										{
											SPStrike hit = {};
											if(!SPReadyStrike(m_pPlayer, *pTarget, pTargetPlot, pUnit.pointer(), NULL, true, hit))
												continue;
											m_CurrentMoveUnits[iI].SetExpectedTargetDamage(hit.damage);
										}
										if(QueueAttack((void*)pUnit.pointer(), pTarget, true /*bRanged*/, false /*bCity*/))
										{
											pFirstAttacker = (void*)pUnit.pointer();
											bFirstAttackRanged = true;
										}
										pUnit->SetTacticalAIPlot(NULL);
										UnitProcessed(m_CurrentMoveUnits[iI].GetID());

										// Subtract off expected damage
										iDamageRemaining -= m_CurrentMoveUnits[iI].GetExpectedTargetDamage();
									}
								}
							}
						}
					}
					else
					{
#endif
						if(!bMustSurviveAttack || ((m_CurrentMoveUnits[iI].GetExpectedSelfDamage() + pUnit->getDamage()) < pUnit->GetMaxHitPoints()))
						{
							// Are we a ranged unit
							if(pUnit->IsCanAttackRanged())
							{
								// Are we in range?
								if(plotDistance(pUnit->getX(), pUnit->getY(), pTargetPlot->getX(), pTargetPlot->getY()) <= pUnit->GetRange())
								{
									// Do we have LOS to the target?
									if(pUnit->canEverRangeStrikeAt(pTargetPlot->getX(), pTargetPlot->getY()))
									{
										// Do we need to set up to make a ranged attack?
										if(pUnit->canSetUpForRangedAttack(NULL))
										{
											pUnit->setSetUpForRangedAttack(true);
											if(GC.getLogging() && GC.getAILogging())
											{
												CvString strTemp;
												CvString strMsg;
												strTemp = GC.getUnitInfo(pUnit->getUnitType())->GetDescription();
												strMsg.Format("Set up %s for ranged attack", strTemp.GetCString());
												LogTacticalMessage(strMsg);
											}
											if(!pUnit->canMove())
											{
												pUnit->SetTacticalAIPlot(NULL);
												UnitProcessed(pUnit->GetID());
											}
										}

										// Can we hit it with a ranged attack?  If so, that gets first priority
										if(pUnit->canMove() && pUnit->canRangeStrikeAt(pTargetPlot->getX(), pTargetPlot->getY()))
										{
											// Queue up this attack
											if(spUnit)
											{
												SPStrike hit = {};
												if(!SPReadyStrike(m_pPlayer, *pTarget, pTargetPlot, pUnit.pointer(), NULL, true, hit))
													continue;
												m_CurrentMoveUnits[iI].SetExpectedTargetDamage(hit.damage);
											}
											if(QueueAttack((void*)pUnit.pointer(), pTarget, true /*bRanged*/, false /*bCity*/))
											{
												pFirstAttacker = (void*)pUnit.pointer();
												bFirstAttackRanged = true;
											}
											pUnit->SetTacticalAIPlot(NULL);
											UnitProcessed(m_CurrentMoveUnits[iI].GetID());

											// Subtract off expected damage
											iDamageRemaining -= m_CurrentMoveUnits[iI].GetExpectedTargetDamage();
										}
									}
								}
							}
						}
						else
						{
							if(GC.getLogging() && GC.getAILogging())
							{
								CvString strMsg;
								strMsg.Format("Not attacking with unit. We'll destroy ourself, %s, X: %d, Y: %d", pUnit->getName().GetCString(), pUnit->getX(), pUnit->getY());
								LogTacticalMessage(strMsg);
							}
						}
#if defined(MOD_AI_SMART_V3)
					}
#endif
				}
			}
		}
		else
		{
			if(GC.getLogging() && GC.getAILogging())
			{
				CvString strMsg;
				strMsg.Format("Not attacking with unit. Can't generate a good damage ratio.");
				LogTacticalMessage(strMsg);
			}
		}
	}

	// If target is city, want to get in one melee attack, so set damage remaining to 1
	if(spSiege)
	{
		++iDamageRemaining;
		// The bombardment phase is complete. Give the selected occupier first
		// choice of the melee attack without disrupting the other units' order.
		for(size_t i = 0; i < m_CurrentMoveUnits.size(); ++i)
		{
			if(m_CurrentMoveUnits[i].GetID() == capturer)
			{
				std::rotate(m_CurrentMoveUnits.begin(), m_CurrentMoveUnits.begin() + i, m_CurrentMoveUnits.begin() + i + 1);
				break;
			}
		}
	}

	if(pTarget->GetTargetType() == AI_TACTICAL_TARGET_CITY && iDamageRemaining < 1)
	{
		iDamageRemaining = 1;
	}

	// Make a list of adjacent plots
	std::vector<CvPlot *> plotList;
#if defined(MOD_AI_SMART_V3)
	if (!MOD_AI_SMART_V3)
	{
#endif
	for(int iDirectionLoop = 0; iDirectionLoop < NUM_DIRECTION_TYPES; ++iDirectionLoop)
	{
		CvPlot* pAdjacentPlot = plotDirection(pTargetPlot->getX(), pTargetPlot->getY(), ((DirectionTypes)iDirectionLoop));
		if (pAdjacentPlot)
		{
			int iPlotIndex = GC.getMap().plotNum(pAdjacentPlot->getX(), pAdjacentPlot->getY());
			CvTacticalAnalysisCell *pCell = m_pMap->GetCell(iPlotIndex);
			if(pAdjacentPlot != NULL && pAdjacentPlot->getNumDefenders(pTarget->GetTargetPlayer()) == 0 && !pCell->IsEnemyCity())
			{
				plotList.push_back(pAdjacentPlot);
			}
		}
	}
#if defined(MOD_AI_SMART_V3)
	}
#endif

	// Second loop are only melee units
	for(unsigned int iI = 0; !contain && iI < m_CurrentMoveUnits.size() && iDamageRemaining > 0; iI++)
	{
		if(!bInflictWhatWeTake || m_CurrentMoveUnits[iI].GetExpectedTargetDamage() >= m_CurrentMoveUnits[iI].GetExpectedSelfDamage())
		{
			UnitHandle pUnit = m_pPlayer->getUnit(m_CurrentMoveUnits[iI].GetID());
			if(pUnit)
			{
				if(pUnit->getMoves() > 0 && (!bMustSurviveAttack || ((m_CurrentMoveUnits[iI].GetExpectedSelfDamage() + pUnit->getDamage()) < pUnit->GetMaxHitPoints())))
				{
					// Are we a melee unit
					// SP hybrids may already be in the ranged wave. A queue entry is
					// keyed by attacker, so never reserve a second strike with that unit.
					if(UseSPTactics(m_pPlayer) && (pUnit->isDelayedDeath() || pUnit->isOutOfAttacks() || IsInQueuedAttack(pUnit.pointer())))
						continue;
					// Never fall back to melee with a forecast for a ranged shot.
					if(spUnit && pUnit->IsCanAttackRanged())
						continue;
					if(spSiege && ((!captureOnly && pUnit->IsCanAttackRanged() && pUnit->GetID() != capturer) ||
						!CanTakeSPCity(pUnit.pointer()) || !pUnit->canMoveInto(*pTargetPlot, CvUnit::MOVEFLAG_ATTACK)))
						continue;
					if(!(pUnit->IsCanAttackRanged() && pUnit->isOnlyDefensive()))
					{
#if defined(MOD_AI_SMART_V3)
						if (MOD_AI_SMART_V3)
						{
							// Already adjacent?
							if (plotDistance(pUnit->getX(), pUnit->getY(), pTargetPlot->getX(), pTargetPlot->getY()) <= 1)
							{
								// A newly adjacent attacker can have different health and cover.
								if(spSiege && (!IsSPEnemyCity(m_pPlayer, *pTarget, pTargetPlot) ||
									(pUnit->GetID() != capturer && SPContainSiege(*this, pTargetPlot->getPlotCity(), pUnit->GetID(),
										SPInspectFront(m_pPlayer, pTargetPlot->getPlotCity(), pUnit->GetID())))))
									continue;
								// The ranged queue and earlier melee assignments have
								// already reduced the remaining damage. Leave unneeded
								// troops free for a different action or next turn.
								if(wave.Limited())
								{
									const int health = 100 * max(0, pUnit->GetCurrHitPoints() - m_CurrentMoveUnits[iI].GetExpectedSelfDamage()) /
										max(1, pUnit->GetMaxHitPoints());
									if(!wave.Commit(health, m_CurrentMoveUnits[iI].GetExpectedTargetDamage(), iDamageRemaining))
									{
										SPLogWave(*this, "Reserve", wave, pTargetPlot, pUnit->GetID(), health);
										continue;
									}
									++wave.queued;
									SPLogWave(*this, "Assault", wave, pTargetPlot, pUnit->GetID(), health);
								}
								// Queue up this attack
								if(spUnit)
								{
									SPStrike hit = {};
									if(!SPStillThere(m_pPlayer, m_CurrentMoveUnits[iI].GetID()) ||
										!SPReadyStrike(m_pPlayer, *pTarget, pTargetPlot, pUnit.pointer(), NULL, false, hit))
										continue;
									m_CurrentMoveUnits[iI].SetExpectedTargetDamage(hit.damage);
								}
								if(QueueAttack((void*)pUnit.pointer(), pTarget, false /*bRanged*/, false /*bCity*/))
								{
									pFirstAttacker = (void*)pUnit.pointer();
								}
								pUnit->SetTacticalAIPlot(NULL);
								UnitProcessed(m_CurrentMoveUnits[iI].GetID(), false /*bMarkTacticalMap*/);

								// Subtract off expected damage
								iDamageRemaining -= m_CurrentMoveUnits[iI].GetExpectedTargetDamage();
							}
						}
						else
						{
#endif
						bool bQueueAttackNow = false;
						
						// Already adjacent?
							if (plotDistance(pUnit->getX(), pUnit->getY(), pTargetPlot->getX(), pTargetPlot->getY()) <= 1)
							{
								bQueueAttackNow = true;
							}
							else
							{
								// Find spaces adjacent to target we can move into with MP left
								std::vector<CvPlot *>::iterator it;
								for (it = plotList.begin(); it != plotList.end(); it++)
								{
									if (spUnit ? SPApproachOpen(pUnit.pointer(), *it) : TurnsToReachTarget(pUnit, *it, false, false, true, 0) == 0)
									{
										// Move up there
										pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), (*it)->getX(), (*it)->getY());
										bQueueAttackNow = true;

										plotList.erase(it);
										break;
									}
								}

								// Didn't find an open hex
								if (!bQueueAttackNow)
								{
									if(GC.getLogging() && GC.getAILogging())
									{
										CvString strMsg;
										strMsg.Format("Not enough free hexes next for all melee units to attack, Target X: %d, Y: %d", pTargetPlot->getX(), pTargetPlot->getY());
										LogTacticalMessage(strMsg);
									}
								
									// Move up if we can
									if (MoveToEmptySpaceNearTarget(pUnit, pTargetPlot, (pUnit->getDomainType() == DOMAIN_LAND)))
									{
										if(GC.getLogging() && GC.getAILogging())
										{
											CvString strMsg;
											strMsg.Format("Moving adjacent for attack next turn, Now at X: %d, Y: %d", pUnit->getX(), pUnit->getY());
											LogTacticalMessage(strMsg);
										}
									}
								}
							}

						if (bQueueAttackNow)
						{
							// Queue up this attack
							if(spUnit)
							{
								SPStrike hit = {};
								if(!SPStillThere(m_pPlayer, m_CurrentMoveUnits[iI].GetID()) ||
									!SPReadyStrike(m_pPlayer, *pTarget, pTargetPlot, pUnit.pointer(), NULL, false, hit))
									continue;
								m_CurrentMoveUnits[iI].SetExpectedTargetDamage(hit.damage);
							}
							if(QueueAttack((void*)pUnit.pointer(), pTarget, false /*bRanged*/, false /*bCity*/))
							{
								pFirstAttacker = (void*)pUnit.pointer();
							}
							pUnit->SetTacticalAIPlot(NULL);
							UnitProcessed(m_CurrentMoveUnits[iI].GetID(), false /*bMarkTacticalMap*/);

							// Subtract off expected damage
							iDamageRemaining -= m_CurrentMoveUnits[iI].GetExpectedTargetDamage();
						}
#if defined(MOD_AI_SMART_V3)
						}
#endif
					}
				}
				else
				{
					if(GC.getLogging() && GC.getAILogging())
					{
						CvString strMsg;
						strMsg.Format("Not attacking with unit. We'll destroy ourself, %s, X: %d, Y: %d", pUnit->getName().GetCString(), pUnit->getX(), pUnit->getY());
						LogTacticalMessage(strMsg);
					}
				}
			}
		}
		else
		{
			if(GC.getLogging() && GC.getAILogging())
			{
				CvString strMsg;
				strMsg.Format("Not attacking with unit. Can't generate a good damage ratio.");
				LogTacticalMessage(strMsg);
			}
		}
	}

	// Wait for melee assignments before keeping any free guards at the new
	// firing positions. A queued attacker must still take its turn.
	if(pFirstAttacker && UseSPTactics(m_pPlayer))
	{
		for(size_t i = 0; i < m_CurrentMoveUnits.size(); ++i)
		{
			CvUnit* gun = m_pPlayer->getUnit(m_CurrentMoveUnits[i].GetID());
			if(SPTacticalGun(gun) && IsInQueuedAttack(gun) && !gun->plot()->isCity())
				SPKeepGunGuard(*this, gun);
		}
	}

	// Start up first attack
	if(pFirstAttacker)
	{
		LaunchAttack(pFirstAttacker, pTarget, true /*bFirst*/, bFirstAttackRanged, bFirstAttackCity);
	}
}

/// Execute moving units to a better location
void CvTacticalAI::ExecuteRepositionMoves()
{
	CvPlot* pBestPlot = NULL;
	CvString strTemp;

	for(unsigned int iI = 0; iI < m_CurrentMoveUnits.size(); iI++)
	{
		UnitHandle pUnit = m_pPlayer->getUnit(m_CurrentMoveUnits[iI].GetID());
		if(pUnit)
		{
			strTemp = pUnit->getUnitInfo().GetDescription();

			// LAND MOVES
			if(pUnit->getDomainType() == DOMAIN_LAND)
			{
				pBestPlot = FindNearbyTarget(pUnit, m_iRepositionRange);

				if(pBestPlot)
				{
					if(MoveToEmptySpaceNearTarget(pUnit, pBestPlot, (pUnit->getDomainType()==DOMAIN_LAND)))
					{
						pUnit->finishMoves();
						UnitProcessed(m_CurrentMoveUnits[iI].GetID(), pUnit->IsCombatUnit());
						if(GC.getLogging() && GC.getAILogging())
						{
							CvString strLogString;
							strLogString.Format("%s moved to empty space near target, X: %d, Y: %d, Current X: %d, Current Y: %d", strTemp.GetCString(),
							                    pBestPlot->getX(), pBestPlot->getY(), pUnit->getX(), pUnit->getY());
							LogTacticalMessage(strLogString);
						}
					}
				}
			}
		}
	}
}

#define PATH_PLAN_LAST
#if defined(PATH_PLAN_LAST)
typedef CvWeightedVector<CvPlot*, 1, true> WeightedPlotVector;
//	---------------------------------------------------------------------------
//	Return the first reachable plot in the weighted plot list.
//	It is assumed that the list has yet to be sorted and will do so.
static CvPlot* GetReachablePlot(UnitHandle pUnit, WeightedPlotVector& aPlots, int iTurns)
{
	uint uiListSize;
	if ((uiListSize = aPlots.size()) > 0)
	{
		aPlots.SortItems();
		for (uint i = uiListSize; i--; )		// Go backward, the CvWeightedVector sorts highest to lowest and we want the least dangerous location
		{
			CvPlot* pPlot = aPlots.GetElement(i);
			if(CanReachInXTurns(pUnit, pPlot, iTurns))
			{
				return pPlot;
			}
		}
	}
	return NULL;
}
#endif

/// Moves units to the hex with the lowest danger
void CvTacticalAI::ExecuteMovesToSafestPlot()
{
	int iDanger;

#if defined(PATH_PLAN_LAST)
	// Maybe make these part of the class and just reuse?
	WeightedPlotVector aCityList;
	aCityList.reserve(10);
	WeightedPlotVector aZeroDangerList;
	aZeroDangerList.reserve(100);
	WeightedPlotVector aCoverList;
	aCoverList.reserve(100);
	WeightedPlotVector aDangerList;
	aDangerList.reserve(100);
#endif

	TeamTypes ePlayerTeam = m_pPlayer->getTeam();
	PlayerTypes ePlayerID = m_pPlayer->GetID();

	for(unsigned int iI = 0; iI < m_CurrentMoveUnits.size(); iI++)
	{
		UnitHandle pUnit = m_pPlayer->getUnit(m_CurrentMoveUnits[iI].GetID());
		if(pUnit)
		{
#if defined(PATH_PLAN_LAST)
			aCityList.clear();
			aZeroDangerList.clear();
			aCoverList.clear();
			aDangerList.clear();
#endif
			CvPlot* pBestPlot = NULL;

			int iRange = pUnit->getUnitInfo().GetMoves();
#if !defined(PATH_PLAN_LAST)
			int iLowestDanger = MAX_INT;
			bool bResultHasZeroDangerMove = false;
			bool bResultInTerritory = false;
			bool bResultInCity = false;
			bool bResultInCover = false;
#endif

			CvMap& kMap = GC.getMap();
			int iUnitX = pUnit->getX();
			int iUnitY = pUnit->getY();
			DomainTypes eUnitDomain = pUnit->getDomainType();
			bool bIsSeaUnit = eUnitDomain == DOMAIN_SEA;

			// For each plot within movement range of the fleeing unit
			for(int iX = -iRange; iX <= iRange; iX++)
			{
				for(int iY = -iRange; iY <= iRange; iY++)
				{
					int iAbsRange = iRange < 0 ? -iRange : iRange;
					CvPlot* pPlot = kMap.plot(iUnitX + iX, iUnitY + iY);
					// An empty hostile city is an attack, never a refuge.
					if(pPlot == NULL || (pPlot->isCity() && UseSPTactics(m_pPlayer) &&
						pPlot->isVisible(pUnit->getTeam(), false) && pPlot->isEnemyCity(*pUnit)))
					{
						continue;
					}

					// Can't be a plot with another player's unit in it or another of our unit of same type
					if(pPlot->getNumUnits() > 0)
					{
						IDInfo* pUnitNode = pPlot->headUnitNode();
						if(pUnitNode)
						{
							CvUnit* pFirstUnit = ::getUnit(*pUnitNode);
							if(pFirstUnit)
							{
								if(pFirstUnit->getOwner() != pUnit->getOwner())
								{
									continue;
								}

								else if(pUnit->AreUnitsOfSameType(*pFirstUnit))
								{
									continue;
								}
							}
						}
					}

					// Also filter out sea units targeting land plots
					if (bIsSeaUnit && !pPlot->isWater())
					{
						continue;
					}

#if !defined(PATH_PLAN_LAST)
					if(!CanReachInXTurns(pUnit, pPlot, 1))
					{
						continue;
					}
#endif
					//   prefer being in a city with the lowest danger value
					//   prefer being in a plot with no danger value
					//   prefer being under a unit with the lowest danger value
					//   prefer being in your own territory with the lowest danger value
					//   prefer the lowest danger value

					iDanger = m_pPlayer->GetPlotDanger(*pPlot);
					bool bIsZeroDanger = (iDanger <= 0);
					bool bIsInCity = false;
					bool bIsInCover = false;
					bool bIsInTerritory = false;
					//for SP, give up danger city
					if(!MOD_SP_SMART_AI || !pPlot->isDangerCity(*pUnit))
					{
						bIsInCity = pPlot->isFriendlyCity(*pUnit, false);
						bIsInCover = (pPlot->getNumDefenders(ePlayerID) > 0) && !pUnit->IsCanDefend(pPlot); // only move to cover if I'm defenseless here
						bIsInTerritory = (pPlot->getTeam() == ePlayerTeam);
					}
#if defined(MOD_AI_SMART_V3)					
					bool bNeedEmbark = ((eUnitDomain == DOMAIN_LAND) && (!pUnit->plot()->isWater()) && (pPlot->isWater()));
#endif

#if defined(PATH_PLAN_LAST)
#if defined(MOD_AI_SMART_V3)					
					// AMS: Enormous danger on water plot, embarking as last option.
					if(MOD_AI_SMART_V3 && bNeedEmbark && !bIsInCover)
					{
						int combatMod = pUnit->GetBaseCombatStrength() == 0 ? 100 : pUnit->GetBaseCombatStrength();
						iDanger = min(combatMod * 900, 99999);
						aDangerList.push_back(pPlot, iDanger);
					}
					else
#endif
					if(bIsInCity)
					{
						aCityList.push_back(pPlot, iDanger);
					}
					else if(bIsZeroDanger)
					{
						//add range so we can get nearest
						int iValue = iAbsRange + (bIsInTerritory?0:1);
						aZeroDangerList.push_back(pPlot, iValue);
					}
					else if(bIsInCover)
					{
						aCoverList.push_back(pPlot, iDanger);
					}
					else
					{
						aDangerList.push_back(pPlot, iDanger);
					}
#endif

#if !defined(PATH_PLAN_LAST)
					bool bUpdateBestValue = false;

					if(bIsInCity)
					{
						if(!bResultInCity || iDanger < iLowestDanger)
						{
							bUpdateBestValue = true;
						}
					}
					else if(bIsZeroDanger)
					{
						if(!bResultInCity)
						{
							if(bResultHasZeroDangerMove)
							{
								if(bIsInTerritory && !bResultInTerritory)
								{
									bUpdateBestValue = true;
								}
							}
							else
							{
								bUpdateBestValue = true;
							}
						}
					}
					else if(bIsInCover)
					{
						if(!bResultInCity && !bResultHasZeroDangerMove)
						{
							if(!bResultInCover || iDanger < iLowestDanger)
							{
								bUpdateBestValue = true;
							}
						}
					}
					else if(bIsInTerritory)
					{
						if(!bResultInCity && !bResultInCover && !bResultHasZeroDangerMove)
						{
							if(!bResultInTerritory || iDanger < iLowestDanger)
							{
								bUpdateBestValue = true;
							}
						}
					}
					// if we have no good home, head to the lowest danger value
					else if(!bResultInCity && !bResultInCover && !bResultInTerritory && !bResultHasZeroDangerMove)
					{
						if(iDanger < iLowestDanger)
						{
							bUpdateBestValue = true;
						}
					}

					if(bUpdateBestValue)
					{
						pBestPlot = pPlot;
						iLowestDanger = iDanger;

						bResultInTerritory = bIsInTerritory;
						bResultInCity      = bIsInCity;
						bResultInCover     = bIsInCover;
						bResultHasZeroDangerMove = bIsZeroDanger;
					}
#endif
				}
			}

#if defined(PATH_PLAN_LAST)
			// Now that we've gathered up our lists of destinations, go through them in order and pick the first one we can reach.
			// This minimizes accessing the pathfinder.
			if ((pBestPlot = GetReachablePlot(pUnit, aCityList, 1)) == NULL)
				if ((pBestPlot = GetReachablePlot(pUnit, aZeroDangerList, 1)) == NULL)
					if ((pBestPlot = GetReachablePlot(pUnit, aCoverList, 1)) == NULL)
						pBestPlot = GetReachablePlot(pUnit, aDangerList, 1);
#endif

			if(pBestPlot != NULL)
			{
				// Move to the lowest danger value found
				pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), pBestPlot->getX(), pBestPlot->getY(), MOVE_UNITS_IGNORE_DANGER);
				pUnit->finishMoves();
				UnitProcessed(pUnit->GetID(), pUnit->IsCombatUnit());

				if(GC.getLogging() && GC.getAILogging())
				{
					CvString strLogString;
					CvString strTemp;
					strTemp = GC.getUnitInfo(pUnit->getUnitType())->GetDescription();
					strLogString.Format("Moving %s to safety, To X: %d, Y: %d, From X: %d, Y: %d", strTemp.GetCString(), pBestPlot->getX(), pBestPlot->getY(), pUnit->getX(), pUnit->getY());
					LogTacticalMessage(strLogString);
				}
			}
			else
			{
				if(GC.getLogging() && GC.getAILogging())
				{
					CvString strLogString;
					CvString strTemp;
					strTemp = GC.getUnitInfo(pUnit->getUnitType())->GetDescription();
					strLogString.Format("Failed to find destination moving %s to safety from, X: %d, Y: %d", strTemp.GetCString(), pUnit->getX(), pUnit->getY());
					LogTacticalMessage(strLogString);
				}
			}
		}
	}
}

/// Heal chosen units
void CvTacticalAI::ExecuteHeals()
{
	for(unsigned int iI = 0; iI < m_CurrentMoveUnits.size(); iI++)
	{
		UnitHandle pUnit = m_pPlayer->getUnit(m_CurrentMoveUnits[iI].GetID());
		if(pUnit)
		{
			if(pUnit->isFortifyable())
			{
				pUnit->PushMission(CvTypes::getMISSION_FORTIFY());
				pUnit->SetFortifiedThisTurn(true);
			}
			else
			{
				pUnit->PushMission(CvTypes::getMISSION_SKIP());
			}
			UnitProcessed(m_CurrentMoveUnits[iI].GetID());
		}
	}
}

/// Move barbarian to a new location
void CvTacticalAI::ExecuteBarbarianMoves(bool bAggressive)
{
	CvPlot* pBestPlot = NULL;
	CvPlot* pCurrentDestination;
	CvString strTemp;

	for(unsigned int iI = 0; iI < m_CurrentMoveUnits.size(); iI++)
	{
		UnitHandle pUnit = m_pPlayer->getUnit(m_CurrentMoveUnits[iI].GetID());
		if(pUnit)
		{
			if(pUnit->isBarbarian())
			{
				strTemp = pUnit->getUnitInfo().GetDescription();

				// LAND MOVES
				if(pUnit->getDomainType() == DOMAIN_LAND)
				{
					AI_PERF_FORMAT("AI-perf-tact.csv", ("Barb Land Move, Turn %03d, %s", GC.getGame().getElapsedGameTurns(), m_pPlayer->getCivilizationShortDescription()) );

					if(bAggressive)
					{
						pBestPlot = FindBestBarbarianLandMove(pUnit);
					}
					else
					{
						pBestPlot = FindPassiveBarbarianLandMove(pUnit);
					}

					if(pBestPlot && MoveToEmptySpaceNearTarget(pUnit, pBestPlot))
					{
						pUnit->finishMoves();
						UnitProcessed(m_CurrentMoveUnits[iI].GetID());
						if(GC.getLogging() && GC.getAILogging())
						{
							CvString strLogString;
							strLogString.Format("%s moved to empty space near target, X: %d, Y: %d, Current X: %d, Current Y: %d", strTemp.GetCString(),
							                    pBestPlot->getX(), pBestPlot->getY(), pUnit->getX(), pUnit->getY());
							LogTacticalMessage(strLogString);
						}
					}
					else
					{
						pUnit->finishMoves();
						UnitProcessed(m_CurrentMoveUnits[iI].GetID());
						if(GC.getLogging() && GC.getAILogging())
						{
							CvString strLogString;
							strLogString.Format("No target for %s at position, Current X: %d, Current Y: %d", strTemp.GetCString(), pUnit->getX(), pUnit->getY());
							LogTacticalMessage(strLogString);
						}
					}
				}

				// NAVAL MOVES
				else
				{

					AI_PERF_FORMAT("AI-perf-tact.csv", ("Barb Naval Move, Turn %03d, %s", GC.getGame().getElapsedGameTurns(), m_pPlayer->getCivilizationShortDescription()) );

					// Do I still have a destination from a previous turn?
					pCurrentDestination = pUnit->GetTacticalAIPlot();

					// Compute a new destination if I don't have one or am already there
					if(pCurrentDestination == NULL ||
					        pCurrentDestination == pUnit->plot())
					{
						pBestPlot = FindBestBarbarianSeaMove(pUnit);
					}

					// Otherwise just keep moving there (assuming a path is available)
					else
					{
						if(TurnsToReachTarget(pUnit, pCurrentDestination, true /*bReusePaths*/) != MAX_INT)
						{
							pBestPlot = pCurrentDestination;
						}
						else
						{
							pBestPlot = FindBestBarbarianSeaMove(pUnit);
						}
					}

					if(pBestPlot != NULL)
					{
						pUnit->SetTacticalAIPlot(pBestPlot);
						pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), pBestPlot->getX(), pBestPlot->getY());
						pUnit->finishMoves();
						UnitProcessed(m_CurrentMoveUnits[iI].GetID());

						if(GC.getLogging() && GC.getAILogging())
						{
							CvString strLogString;
							strLogString.Format("Moving %s to new position, X: %d, Y: %d, Current X: %d, Current Y: %d", strTemp.GetCString(),
							                    pBestPlot->getX(), pBestPlot->getY(), pUnit->getX(), pUnit->getY());
							LogTacticalMessage(strLogString);
						}
					}
					else
					{
						pUnit->SetTacticalAIPlot(NULL);
						pUnit->finishMoves();
						UnitProcessed(m_CurrentMoveUnits[iI].GetID());

						if(GC.getLogging() && GC.getAILogging())
						{
							CvString strLogString;
							strLogString.Format("No target for %s at position, Current X: %d, Current Y: %d", strTemp.GetCString(), pUnit->getX(), pUnit->getY());
							LogTacticalMessage(strLogString);
						}
					}
				}
			}
		}
	}
}

/// Move Barbarian civilian to a camp (with escort if possible)
void CvTacticalAI::ExecuteBarbarianCivilianEscortMove()
{
	UnitHandle pCivilian;
	UnitHandle pEscort;
	CvPlot* pTarget;
	CvPlot* pCurrent;
	CvPlot* pCivilianMove;
	CvPlot* pEscortMove;
	CvUnit* pLoopUnit;

	for(unsigned int iI = 0; iI < m_CurrentMoveUnits.size(); iI++)
	{
		pCivilian = m_pPlayer->getUnit(m_CurrentMoveUnits[iI].GetID());
		if(pCivilian)
		{
			pTarget = FindNearbyTarget(pCivilian, MAX_INT, AI_TACTICAL_TARGET_BARBARIAN_CAMP, pCivilian.pointer());
			if(pTarget)
			{
				// If we're not there yet, we have work to do
				pCurrent = pCivilian->plot();
				if(pCurrent == pTarget)
				{
					pCivilian->finishMoves();
					UnitProcessed(pCivilian->GetID());
				}
				else
				{
					if(pCurrent->getNumUnits() > 1)
					{
						for(int iJ = 0; iJ < pCurrent->getNumUnits(); iJ++)
						{
							pLoopUnit = pCurrent->getUnitByIndex(iJ);
							if(pLoopUnit->GetID() != pCivilian->GetID() &&
							        pLoopUnit->getOwner() == pCivilian->getOwner())
							{
								pEscort = UnitHandle(pLoopUnit);
								break;
							}
						}
					}

					// Look at where we'd move this turn taking units into consideration
					int iFlags = 0;
					if(pEscort)
					{
						iFlags = MOVE_UNITS_IGNORE_DANGER;
					}

					// Handle case of no path found at all for civilian
					if(!pCivilian->GeneratePath(pTarget, iFlags, false /*bReuse*/))
					{
						pCivilian->finishMoves();
						if(pEscort)
						{
							pEscort->finishMoves();
						}
						if(GC.getLogging() && GC.getAILogging())
						{
							CvString strLogString;
							strLogString.Format("Retargeting civilian escort operation (path lost to target), X: %d, Y: %d", pTarget->getX(), pTarget->getY());
							LogTacticalMessage(strLogString);
						}
					}

					else
					{
						pCivilianMove = pCivilian->GetPathEndTurnPlot();

						// Can we reach our target this turn?
						if(pCivilianMove == pTarget)
						{
							// See which defender is stronger
							UnitHandle pCampDefender = pCivilianMove->getBestDefender(m_pPlayer->GetID());
							if(!pCampDefender || (pEscort && pEscort->GetPower() > pCampDefender->GetPower()))
							{
								if(pEscort && (!pCampDefender || ExecuteMoveOfBlockingUnit(pCampDefender)))
								{
									ExecuteMoveToPlot(pEscort, pCivilianMove);
									ExecuteMoveToPlot(pCivilian, pCivilianMove);
									if(GC.getLogging() && GC.getAILogging())
									{
										CvString strTemp;
										CvString strLogString;
										strTemp = pEscort->getUnitInfo().GetDescription();
										strLogString.Format("Moving escorting %s to take over camp defense, X: %d, Y: %d", strTemp.GetCString(), pEscort->getX(), pEscort->getY());
										LogTacticalMessage(strLogString);
										strTemp = pCivilian->getUnitInfo().GetDescription();
										strLogString.Format("Moving %s to camp, X: %d, Y: %d", strTemp.GetCString(), pCivilian->getX(), pCivilian->getY());
										LogTacticalMessage(strLogString);
									}
								}
								else
								{
									ExecuteMoveToPlot(pCivilian, pCivilianMove);
									if(GC.getLogging() && GC.getAILogging())
									{
										CvString strTemp;
										CvString strLogString;
										strTemp = pCivilian->getUnitInfo().GetDescription();
										strLogString.Format("Moving %s to camp, X: %d, Y: %d", strTemp.GetCString(), pCivilian->getX(), pCivilian->getY());
										LogTacticalMessage(strLogString);
									}
								}
							}
							else
							{
								ExecuteMoveToPlot(pCivilian, pCivilianMove);
								if(GC.getLogging() && GC.getAILogging())
								{
									CvString strTemp;
									CvString strLogString;
									strTemp = pCivilian->getUnitInfo().GetDescription();
									strLogString.Format("Moving %s to camp, X: %d, Y: %d", strTemp.GetCString(), pCivilian->getX(), pCivilian->getY());
									LogTacticalMessage(strLogString);
								}
							}
						}

						// Can't reach target and don't have escort...
						else if(!pEscort)
						{
							ExecuteMoveToPlot(pCivilian, pCivilianMove);
							if(GC.getLogging() && GC.getAILogging())
							{
								CvString strTemp;
								CvString strLogString;
								strTemp = pCivilian->getUnitInfo().GetDescription();
								strLogString.Format("Moving %s without escort to target, X: %d, Y: %d", strTemp.GetCString(), pCivilian->plot()->getX(), pCivilian->plot()->getY());
								LogTacticalMessage(strLogString);
							}
						}

						// Can't reach target and DO have escort...
						else
						{
							// See if escort can move to the same location in one turn
							if(TurnsToReachTarget(pEscort, pCivilianMove) <= 1)
							{
								ExecuteMoveToPlot(pEscort, pCivilianMove);
								ExecuteMoveToPlot(pCivilian, pCivilianMove);
								if(GC.getLogging() && GC.getAILogging())
								{
									CvString strTemp;
									CvString strLogString;
									strTemp = pEscort->getUnitInfo().GetDescription();
									strLogString.Format("Moving escorting %s to target, X: %d, Y: %d", strTemp.GetCString(), pEscort->getX(), pEscort->getY());
									LogTacticalMessage(strLogString);
									strTemp = pCivilian->getUnitInfo().GetDescription();
									strLogString.Format("Moving %s to target, X: %d, Y: %d", strTemp.GetCString(), pCivilian->getX(), pCivilian->getY());
									LogTacticalMessage(strLogString);
								}
							}

							else
							{
								UnitHandle pBlockingUnit = pCivilianMove->getBestDefender(m_pPlayer->GetID());

								// See if friendly blocking unit is ending the turn there, or if no blocking unit (which indicates this is somewhere civilian
								// can move that escort can't), then find a new path based on moving the escort
								if(!pBlockingUnit || pBlockingUnit->getMoves() == 0)
								{
									if(!pEscort->GeneratePath(pTarget, 0, false /*bReuse*/))
									{
										pCivilian->finishMoves();
										pEscort->finishMoves();
										if(GC.getLogging() && GC.getAILogging())
										{
											CvString strLogString;
											strLogString.Format("Retargeting civilian escort operation (path lost to target), X: %d, Y: %d", pTarget->getX(), pTarget->getY());
											LogTacticalMessage(strLogString);
										}
									}
									else
									{
										pEscortMove = pCivilian->GetPathEndTurnPlot();

										// See if civilian can move to the same location in one turn
										if(TurnsToReachTarget(pCivilian, pEscortMove) <= 1)
										{
											ExecuteMoveToPlot(pEscort, pEscortMove);
											ExecuteMoveToPlot(pCivilian, pEscortMove);
											if(GC.getLogging() && GC.getAILogging())
											{
												CvString strTemp;
												CvString strLogString;
												strTemp = pEscort->getUnitInfo().GetDescription();
												strLogString.Format("Moving escorting %s to target, X: %d, Y: %d", strTemp.GetCString(), pEscort->getX(), pEscort->getY());
												LogTacticalMessage(strLogString);
												strTemp = pCivilian->getUnitInfo().GetDescription();
												strLogString.Format("Moving %s to target, X: %d, Y: %d", strTemp.GetCString(), pCivilian->getX(), pCivilian->getY());
												LogTacticalMessage(strLogString);
											}
										}
										else
										{
											pCivilian->finishMoves();
											pEscort->finishMoves();
											if(GC.getLogging() && GC.getAILogging())
											{
												CvString strLogString;
												strLogString.Format("Retargeting civilian escort operation. Too many blocking units.");
												LogTacticalMessage(strLogString);
											}
										}
									}
								}

								// Looks like we should be able to move the blocking unit out of the way
								else
								{
									if(ExecuteMoveOfBlockingUnit(pBlockingUnit))
									{
										ExecuteMoveToPlot(pEscort, pCivilianMove);
										ExecuteMoveToPlot(pCivilian, pCivilianMove);
										if(GC.getLogging() && GC.getAILogging())
										{
											CvString strTemp;
											CvString strLogString;
											strTemp = pEscort->getUnitInfo().GetDescription();
											strLogString.Format("Moving escorting %s to target, X: %d, Y: %d", strTemp.GetCString(), pEscort->getX(), pEscort->getY());
											LogTacticalMessage(strLogString);
											strTemp = pCivilian->getUnitInfo().GetDescription();
											strLogString.Format("Moving %s to target, X: %d, Y: %d", strTemp.GetCString(), pCivilian->getX(), pCivilian->getY());
											LogTacticalMessage(strLogString);
										}
									}
									else
									{
										pCivilian->finishMoves();
										pEscort->finishMoves();
										if(GC.getLogging() && GC.getAILogging())
										{
											CvString strLogString;
											strLogString.Format("Retargeting civilian escort operation. Could not move blocking unit.");
											LogTacticalMessage(strLogString);
										}
									}
								}
							}
						}
					}
				}
			}
		}
	}
}

/// Move unit to protect a specific tile (retrieve unit from first entry in m_CurrentMoveUnits)
void CvTacticalAI::ExecuteMoveToPlot(CvPlot* pTarget, bool bSaveMoves)
{
	// Move first one to target
	UnitHandle pUnit = m_pPlayer->getUnit(m_CurrentMoveUnits[0].GetID());
	if(pUnit)
	{
		ExecuteMoveToPlot(pUnit, pTarget, bSaveMoves);
	}
}

/// Move unit to protect a specific tile (retrieve unit from first entry in m_CurrentMoveUnits)
void CvTacticalAI::ExecuteMoveToPlot(UnitHandle pUnit, CvPlot* pTarget, bool bSaveMoves)
{
	// Unit already at target plot?
	if(pTarget == pUnit->plot())
	{
		// Fortify if possible
		if(pUnit->canFortify(pUnit->plot()))
		{
			pUnit->PushMission(CvTypes::getMISSION_FORTIFY());
			pUnit->SetFortifiedThisTurn(true);
		}
		else
		{
			pUnit->PushMission(CvTypes::getMISSION_SKIP());
			if(!bSaveMoves)
			{
				pUnit->finishMoves();
			}
		}
	}

	else
	{
		pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), pTarget->getX(), pTarget->getY(), MOVE_UNITS_IGNORE_DANGER);
		if(!bSaveMoves)
		{
			pUnit->finishMoves();
		}
	}

#if defined(MOD_AI_SMART_V3)
	if (!MOD_AI_SMART_V3 || !bSaveMoves)
#endif
	UnitProcessed(pUnit->GetID(), pUnit->IsCombatUnit());
}

/// Find an adjacent hex to move a blocking unit to
bool CvTacticalAI::ExecuteMoveOfBlockingUnit(UnitHandle pBlockingUnit)
{
	// A unit of a field army that stands still keeps its moves so that it heals. It is not free to be pushed away
	if(!pBlockingUnit->canMove() || CvCivArmies::IsCommanded(*pBlockingUnit) || IsInQueuedAttack(pBlockingUnit.pointer()))
	{
		return false;
	}

	CvPlot* pOldPlot = pBlockingUnit->plot();

	for(int iI = 0; iI < NUM_DIRECTION_TYPES; iI++)
	{
		CvPlot* pPlot = plotDirection(pBlockingUnit->getX(), pBlockingUnit->getY(), ((DirectionTypes)iI));
		if(pPlot != NULL)
		{
			// Don't embark for one of these moves
			if (!pOldPlot->isWater() && pPlot->isWater() && pBlockingUnit->getDomainType() == DOMAIN_LAND)
			{
				continue;
			}

			// Has to be somewhere we can move and be empty of other units/enemy cities
			if(!pPlot->getVisibleEnemyDefender(m_pPlayer->GetID()) && !pPlot->isEnemyCity(*pBlockingUnit.pointer()) && pBlockingUnit->GeneratePath(pPlot))
			{
#if defined(MOD_AI_SMART_V3)
				ExecuteMoveToPlot(pBlockingUnit, pPlot, MOD_AI_SMART_V3);
#else
				ExecuteMoveToPlot(pBlockingUnit, pPlot);
#endif
				if(GC.getLogging() && GC.getAILogging())
				{
					CvString strTemp, strLogString;
					strTemp = pBlockingUnit->getUnitInfo().GetDescription();
					strLogString.Format("Moving blocking %s out of way, Leaving X: %d, Y: %d, Now At X: %d, Y: %d", strTemp.GetCString(), pOldPlot->getX(), pOldPlot->getY(), pBlockingUnit->getX(), pBlockingUnit->getY());
					LogTacticalMessage(strLogString);
				}
				return true;
			}
		}
	}
	return false;
}

/// Move unit to protect a specific tile
void CvTacticalAI::ExecuteNavalBlockadeMove(CvPlot* pTarget)
{
	// Move first one to target
	UnitHandle pUnit = m_pPlayer->getUnit(m_CurrentMoveUnits[0].GetID());
	if(pUnit)
	{
		pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), pTarget->getX(), pTarget->getY());
		pUnit->finishMoves();
		UnitProcessed(m_CurrentMoveUnits[0].GetID());
		pUnit->SetTacticalAIPlot(NULL);
	}
}

/// Find one unit to move to target, starting with high priority list
void CvTacticalAI::ExecuteMoveToTarget(CvPlot* pTarget)
{
	std::vector<CvTacticalUnit>::iterator it;

	// Start with high priority list
	for(it = m_CurrentMoveHighPriorityUnits.begin(); it != m_CurrentMoveHighPriorityUnits.end(); ++it)
	{
		UnitHandle pUnit = m_pPlayer->getUnit(it->GetID());

		// Don't move high priority unit if regular priority unit is closer
		if(m_CurrentMoveUnits.size() > 0 && m_CurrentMoveUnits.begin()->GetMovesToTarget() < it->GetMovesToTarget())
		{
			break;
		}

		if(pUnit->plot() == pTarget && pUnit->canFortify(pUnit->plot()))
		{
			pUnit->PushMission(CvTypes::getMISSION_FORTIFY());
			pUnit->SetFortifiedThisTurn(true);
			UnitProcessed(it->GetID());
			return;
		}

		else if(pUnit && it->GetMovesToTarget() < MAX_INT)
		{
			pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), pTarget->getX(), pTarget->getY());
			pUnit->finishMoves();
			UnitProcessed(it->GetID());
			return;
		}
	}

	// Then regular priority
	for(it = m_CurrentMoveUnits.begin(); it != m_CurrentMoveUnits.end(); ++it)
	{
		UnitHandle pUnit = m_pPlayer->getUnit(it->GetID());

		if(pUnit->plot() == pTarget && pUnit->canFortify(pUnit->plot()))
		{
			pUnit->PushMission(CvTypes::getMISSION_FORTIFY());
			pUnit->SetFortifiedThisTurn(true);
			UnitProcessed(it->GetID());
			return;
		}

		else if(pUnit && it->GetMovesToTarget() < MAX_INT)
		{
			pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), pTarget->getX(), pTarget->getY());
			pUnit->finishMoves();
			UnitProcessed(it->GetID());
			return;
		}
	}
}

/// Set up fighters to intercept enemy air units
void CvTacticalAI::ExecuteAirInterceptMoves()
{
	for(unsigned int iI = 0; iI < m_CurrentMoveUnits.size(); iI++)
	{
		UnitHandle pUnit = m_pPlayer->getUnit(m_CurrentMoveUnits[iI].GetID());
		if(pUnit)
		{
			if(pUnit->canAirPatrol(NULL))
			{
				pUnit->PushMission(CvTypes::getMISSION_AIRPATROL());
				UnitProcessed(m_CurrentMoveUnits[iI].GetID(), false /*bMarkTacticalMap*/);
			}
		}
	}
}

/// Set up fighters to air sweep to suppress enemy air units/AA
void CvTacticalAI::ExecuteAirSweepMoves()
{
	for(unsigned int iI = 0; iI < m_CurrentMoveUnits.size(); iI++)
	{
		UnitHandle pUnit = m_pPlayer->getUnit(m_CurrentMoveUnits[iI].GetID());
		if(pUnit)
		{
			if(pUnit->canAirSweep())
			{
				CvPlot *pTarget = m_pPlayer->GetMilitaryAI()->GetBestAirSweepTarget(pUnit.pointer());
				if (pTarget)
				{
					pUnit->PushMission(CvTypes::getMISSION_AIR_SWEEP(), pTarget->getX(), pTarget->getY());
					UnitProcessed(m_CurrentMoveUnits[iI].GetID(), false /*bMarkTacticalMap*/);
				}
			}
		}
	}
}

/// Bombard enemy units from plots they can't reach (return true if some attack made)
bool CvTacticalAI::ExecuteSafeBombards(CvTacticalTarget& kTarget)
{
	CvTacticalUnit unit;
	void* pFirstAttacker = NULL;
	UnitHandle pDefender;
	int iRequiredDamage = 0;
	bool bCityCanAttack = false;
	bool bFirstAttackCity = false;

	CvPlot* pTargetPlot = GC.getMap().plot(kTarget.GetTargetX(), kTarget.GetTargetY());
	if(kTarget.GetTargetType() == AI_TACTICAL_TARGET_CITY && UseSPTactics(m_pPlayer) &&
		!IsSPEnemyCity(m_pPlayer, kTarget, pTargetPlot))
		return false;
	if(PlotAlreadyTargeted(pTargetPlot) != -1)
	{
		return false;
	}

	const bool spUnit = UseSPTactics(m_pPlayer) && SPUnitTarget(kTarget);
	if(spUnit)
	{
		kTarget.SetSPFocus(IDInfo());
		if(!pTargetPlot || pTargetPlot->isCity() || !pTargetPlot->isVisible(m_pPlayer->getTeam(), false))
			return false;
	}
	// Get required damage on unit target
	pDefender = pTargetPlot->getVisibleEnemyDefender(m_pPlayer->GetID());
#if defined(MOD_AI_SMART_V3)
	if(pDefender && (!MOD_AI_SMART_V3 || !pTargetPlot->getPlotCity()))
#else
	if(pDefender)
#endif
	{
		iRequiredDamage = pDefender->GetCurrHitPoints();

		// If this is a unit target we might also be able to hit it with a city
		bCityCanAttack = FindCitiesWithinStrikingDistance(pTargetPlot);
		if(bCityCanAttack)
		{
			if(spUnit)
			{
				m_CurrentMoveUnits.clear();
				if(ComputeTotalExpectedDamage(&kTarget, pTargetPlot) > 0)
					iRequiredDamage = kTarget.GetAuxIntData();
			}
			else
				ComputeTotalExpectedBombardDamage(pDefender);

			// Start by applying damage from city bombards
			for(unsigned int iI = 0; iI < m_CurrentMoveCities.size() && iRequiredDamage > 0; iI++)
			{
				CvCity* pCity = m_pPlayer->getCity(m_CurrentMoveCities[iI].GetID());
				if(pCity != NULL)
				{
					if(QueueAttack(pCity, &kTarget, true /*bRanged*/, true /*bCity*/))
					{
						pFirstAttacker = (void*)pCity;
						bFirstAttackCity = true;
					}

					// Subtract off expected damage
					iRequiredDamage -= m_CurrentMoveCities[iI].GetExpectedTargetDamage();
				}
			}
		}
	}

	// Get required damage on city target
	else
	{
		CvCity* pCity = pTargetPlot->getPlotCity();
		if(pCity != NULL)
		{
			iRequiredDamage = pCity->GetMaxHitPoints() - pCity->getDamage();

			// Can't eliminate a city with ranged fire, so don't target one if that low on health
			if(iRequiredDamage <= 1)
			{
				return false;
			}
		}
	}

	// Need to keep hitting target?
	if(iRequiredDamage <= 0)
	{
		// The queued city volley alone is expected to kill. Actually fire it.
		if(pFirstAttacker && UseSPTactics(m_pPlayer))
		{
			LaunchAttack(pFirstAttacker, &kTarget, true, true, bFirstAttackCity);
			return true;
		}
		return false;
	}

	// For each of our ranged units, see if they are already in a plot that can bombard that can't be attacked.
	// If so, bombs away!
	m_CurrentMoveUnits.clear();
	list<int>::iterator it;
	for(it = m_CurrentTurnUnits.begin(); it != m_CurrentTurnUnits.end(); it++)
	{
		UnitHandle pUnit = m_pPlayer->getUnit(*it);
		if(pUnit && pUnit->IsCanAttackRanged() && !pUnit->isOutOfAttacks())
		{
			int iPlotIndex = GC.getMap().plotNum(pUnit->getX(), pUnit->getY());
			CvTacticalAnalysisCell* pCell = GC.getGame().GetTacticalAnalysisMap()->GetCell(iPlotIndex);
			if(pCell->IsWithinRangeOfTarget() && !pCell->IsSubjectToAttack() && IsExpectedToDamageWithRangedAttack(pUnit, pTargetPlot))
			{
				if(pUnit->canSetUpForRangedAttack(NULL))
				{
					pUnit->setSetUpForRangedAttack(true);
					if(GC.getLogging() && GC.getAILogging())
					{
						CvString strMsg;
						strMsg.Format("Set up %s for ranged attack", pUnit->getName().GetCString());
						LogTacticalMessage(strMsg, false);
					}
				}

				if(pUnit->canMove() && pUnit->canRangeStrikeAt(kTarget.GetTargetX(), kTarget.GetTargetY()) &&
					SPBindBombard(m_pPlayer, kTarget, pTargetPlot, pUnit.pointer()))
				{
					if(GC.getLogging() && GC.getAILogging())
					{
						CvString strMsg;
						strMsg.Format("Making a safe bombard (no move) with %s, Target X: %d, Target Y: %d, At X: %d, At Y: %d", pUnit->getName().GetCString(),
						              kTarget.GetTargetX(), kTarget.GetTargetY(), pUnit->getX(), pUnit->getY());
						LogTacticalMessage(strMsg, false);
					}

					if(QueueAttack((void*)pUnit.pointer(), &kTarget, true /*bRanged*/, false /*bCity*/))
					{
						pFirstAttacker = (void*)pUnit.pointer();
					}

					// Save off ID so can be cleared from list to process for turn
					unit.SetID(pUnit->GetID());
					m_CurrentMoveUnits.push_back(unit);
				}
			}
		}
	}

	// Clear out the units we just processed from the list for this turn
	std::vector<CvTacticalUnit>::iterator currMoveIt;
	for(currMoveIt = m_CurrentMoveUnits.begin(); currMoveIt != m_CurrentMoveUnits.end(); ++currMoveIt)
	{
		UnitProcessed(currMoveIt->GetID());
	}

	// For each plot that we can bombard from that the enemy can't attack, try and move a ranged unit there.
	// If so, make that move and mark that tile as blocked with our unit.  If unit has movement left, queue up an attack
	int iDX, iDY;
	CvPlot* pLoopPlot;
	int iPlotIndex;
	CvTacticalAnalysisCell* pCell;

	for(int iTurnsToReach = 0; iTurnsToReach <= 2; iTurnsToReach++)
	{
		int iRange = m_pMap->GetBestFriendlyRange();

		for(iDX = -(iRange); iDX <= iRange; iDX++)
		{
			for(iDY = -(iRange); iDY <= iRange; iDY++)
			{
				pLoopPlot = plotXY(kTarget.GetTargetX(), kTarget.GetTargetY(), iDX, iDY);
				if(pLoopPlot != NULL)
				{
					int iDistance = plotDistance(pLoopPlot->getX(), pLoopPlot->getY(), kTarget.GetTargetX(), kTarget.GetTargetY());
					if(iDistance > 0 && iDistance <= iRange)
					{
						iPlotIndex = GC.getMap().plotNum(pLoopPlot->getX(), pLoopPlot->getY());
						pCell = m_pMap->GetCell(iPlotIndex);
						if(pCell->IsRevealed() && pCell->CanUseForOperationGathering(UseSPTactics(m_pPlayer)))
						{
							if(pCell->IsWithinRangeOfTarget() && !pCell->IsSubjectToAttack())
							{
								bool bHaveLOS = pLoopPlot->canSeePlot(pTargetPlot, m_pPlayer->getTeam(), iRange, NO_DIRECTION);
								if(FindClosestUnit(pLoopPlot, iTurnsToReach, false/*bMustHaveHalfHP*/, true/*bMustBeRangedUnit*/, iDistance, !bHaveLOS, false/*bMustBeMeleeUnit*/, true/*bIgnoreUnits*/, pTargetPlot))
								{
									UnitHandle pUnit = m_pPlayer->getUnit(m_CurrentMoveUnits[0].GetID());
									if(pUnit)
									{
										// Check for presence of unmovable friendly units
										UnitHandle pBlockingUnit = pLoopPlot->getBestDefender(m_pPlayer->GetID());
										const bool share = UseSPTactics(m_pPlayer) && SPCanShareGunPost(pUnit.pointer(), pLoopPlot);
										if(!pBlockingUnit || share || ExecuteMoveOfBlockingUnit(pBlockingUnit))
										{
											if(!share || pUnit->plot() != pLoopPlot)
												pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), pLoopPlot->getX(), pLoopPlot->getY());
											if(!SPStillThere(m_pPlayer, m_CurrentMoveUnits[0].GetID()))
												continue;
											if(share && pUnit->plot() == pLoopPlot)
												SPKeepGunGuard(*this, pUnit.pointer());

											if(GC.getLogging() && GC.getAILogging())
											{
												CvString strMsg;
												strMsg.Format("Moving closer for safe bombard with %s, Target X: %d, Y: %d, Bombard From X: %d, Y: %d, Now At X: %d, Y: %d", pUnit->getName().GetCString(),
												              kTarget.GetTargetX(), kTarget.GetTargetY(), pLoopPlot->getX(), pLoopPlot->getY(), pUnit->getX(), pUnit->getY());
												LogTacticalMessage(strMsg, false);
											}

											UnitProcessed(m_CurrentMoveUnits[0].GetID());

											if(pUnit->canSetUpForRangedAttack(NULL))
											{
												pUnit->setSetUpForRangedAttack(true);
												if(GC.getLogging() && GC.getAILogging())
												{
													CvString strMsg;
													strMsg.Format("Set up %s for ranged attack", pUnit->getName().GetCString());
													LogTacticalMessage(strMsg, false);
												}
											}

											if(pUnit->canMove() && !pUnit->isOutOfAttacks() && pUnit->canRangeStrikeAt(kTarget.GetTargetX(), kTarget.GetTargetY()) &&
												SPBindBombard(m_pPlayer, kTarget, pTargetPlot, pUnit.pointer()))
											{
												if(GC.getLogging() && GC.getAILogging())
												{
													CvString strMsg;
													strMsg.Format("Making a safe bombard (half move) with %s, Target X: %d, Target Y: %d, At X: %d, At Y: %d", pUnit->getName().GetCString(),
													              kTarget.GetTargetX(), kTarget.GetTargetY(), pUnit->getX(), pUnit->getY());
													LogTacticalMessage(strMsg, false);
												}

												if(QueueAttack((void*)pUnit.pointer(), &kTarget, true /*bRanged*/, false /*bCityAttack*/))
												{
													pFirstAttacker = (void*)pUnit.pointer();
												}
											}
										}
									}
								}
							}
						}
					}
				}
			}
		}
	}

	// Launch the initial attack plotted
	if(pFirstAttacker)
	{
		LaunchAttack(pFirstAttacker, &kTarget, true /*bFirst*/, true /*bFirstAttackRanged*/, bFirstAttackCity);
		return true;
	}
	return false;
}

/// Bombard an enemy target from plots we can protect from enemy attack (return true if some attack made)
bool CvTacticalAI::ExecuteProtectedBombards(CvTacticalTarget& kTarget, bool bAttackUnderway)
{
	bool bAttackMade = true;
	bool bAtLeastOneAttackInitiated = false;

	while(bAttackMade && kTarget.IsTargetStillAlive(m_pPlayer->GetID()))
	{
		bAttackMade = ExecuteOneProtectedBombard(kTarget);
		if(bAttackMade)
		{
			bAttackUnderway = true;
			bAtLeastOneAttackInitiated = true;
		}
	}
	return bAtLeastOneAttackInitiated;
}

/// Bombard an enemy target from a single plot we can protect from enemy attack (return true if some attack made)
bool CvTacticalAI::ExecuteOneProtectedBombard(CvTacticalTarget& kTarget)
{
	UnitHandle pFirstAttacker;
	int iDX, iDY;
	CvPlot* pAttackPlot;
	int iPlotIndex;
	CvTacticalAnalysisCell* pCell;
	int iPriority;
	int iNumTurns;
	int iNumUnitsRequiredToCover;

	CvPlot* pTargetPlot = GC.getMap().plot(kTarget.GetTargetX(), kTarget.GetTargetY());
	if(kTarget.GetTargetType() == AI_TACTICAL_TARGET_CITY && UseSPTactics(m_pPlayer) &&
		!IsSPEnemyCity(m_pPlayer, kTarget, pTargetPlot))
		return false;
	if(PlotAlreadyTargeted(pTargetPlot) != -1)
	{
		return false;
	}

	if(UseSPTactics(m_pPlayer) && SPUnitTarget(kTarget))
	{
		kTarget.SetSPFocus(IDInfo());
		if(!pTargetPlot || pTargetPlot->isCity() || !pTargetPlot->isVisible(m_pPlayer->getTeam(), false))
			return false;
	}
	CvCity* pCity = pTargetPlot->getPlotCity();
	if(pCity != NULL)
	{
		int iRequiredDamage = pCity->GetMaxHitPoints() - pCity->getDamage();

		// Can't eliminate a city with ranged fire, so don't target one if that low on health
		if(iRequiredDamage <= 1)
		{
			return false;
		}
	}

	int iRange = m_pMap->GetBestFriendlyRange();
	m_TempTargets.clear();

	// Build a list of all plots that have LOS to target where no enemy unit is adjacent
	for(iDX = -(iRange); iDX <= iRange; iDX++)
	{
		for(iDY = -(iRange); iDY <= iRange; iDY++)
		{
			pAttackPlot = plotXY(kTarget.GetTargetX(), kTarget.GetTargetY(), iDX, iDY);
			if(pAttackPlot != NULL)
			{
				int iPlotDistance = plotDistance(pAttackPlot->getX(), pAttackPlot->getY(), kTarget.GetTargetX(), kTarget.GetTargetY());
				if(iPlotDistance > 0 && iPlotDistance <= iRange)
				{
					iPlotIndex = GC.getMap().plotNum(pAttackPlot->getX(), pAttackPlot->getY());
					pCell = m_pMap->GetCell(iPlotIndex);
					if(pCell->IsRevealed() && pCell->CanUseForOperationGathering(UseSPTactics(m_pPlayer)))
					{
						if(pCell->IsWithinRangeOfTarget())
						{
							// Check for adjacent enemy unit
							CvPlot* pLoopPlot;
							bool bNoEnemyAdjacent = true;
							for(int iI = 0; iI < NUM_DIRECTION_TYPES && bNoEnemyAdjacent; iI++)
							{
								pLoopPlot = plotDirection(pAttackPlot->getX(), pAttackPlot->getY(), ((DirectionTypes)iI));
								if(pLoopPlot != NULL)
								{
									iPlotIndex = GC.getMap().plotNum(pLoopPlot->getX(), pLoopPlot->getY());
									if(m_pMap->GetCell(iPlotIndex)->GetEnemyMilitaryUnit() != NULL)
									{
										bNoEnemyAdjacent = false;
									}
								}
							}

							if(bNoEnemyAdjacent)
							{
								// Do we have a unit that can get off a bombard from here THIS turn
								iNumTurns = -1;
								bool bHaveLOS = pAttackPlot->canSeePlot(pTargetPlot, m_pPlayer->getTeam(), iRange, NO_DIRECTION);
								if(FindClosestUnit(pAttackPlot, 0, false/*bMustHaveHalfHP*/, true /*bMustBeRangedUnit*/, iPlotDistance, !bHaveLOS, false/*bMustBeMeleeUnit*/,  false/*bIgnoreUnits*/, pTargetPlot))
								{
									iNumTurns = 0;
								}
								// What about next turn?
								else if(FindClosestUnit(pAttackPlot, 1, false/*bMustHaveHalfHP*/, true /*bMustBeRangedUnit*/, iPlotDistance, !bHaveLOS, false/*bMustBeMeleeUnit*/,  false/*bIgnoreUnits*/,  pTargetPlot))
								{
									iNumTurns = 1;
								}

								// If found a unit that could get here, see if we can cover the hex from enemy attack
								if(iNumTurns >= 0)
								{
									if(CanCoverFromEnemy(pAttackPlot, iNumUnitsRequiredToCover, m_CurrentMoveUnits[0].GetID()))
									{
										CvTacticalTarget target;
										target.SetTargetX(pAttackPlot->getX());
										target.SetTargetY(pAttackPlot->getY());

										// How desirable is this move?
										// Set up math so having to allocate 3 extra units to defend is worse than waiting a turn to attack
										iPriority = 300 - (iNumTurns * 100);
										iPriority -= 40 * iNumUnitsRequiredToCover;
										target.SetAuxIntData(iPriority);
										m_TempTargets.push_back(target);
									}
								}
							}
						}
					}
				}
			}
		}
	}

	// No plots to shoot from?
	if(m_TempTargets.size() == 0)
	{
		return false;
	}

	// Sort potential spots
	std::stable_sort(m_TempTargets.begin(), m_TempTargets.end());

	// Have to rebuild blocking position info for this specific spot
	pAttackPlot = GC.getMap().plot(m_TempTargets[0].GetTargetX(), m_TempTargets[0].GetTargetY());
	int iPlotDistance = plotDistance(pAttackPlot->getX(), pAttackPlot->getY(), kTarget.GetTargetX(), kTarget.GetTargetY());
	bool bHaveLOS = pAttackPlot->canSeePlot(pTargetPlot, m_pPlayer->getTeam(), iRange, NO_DIRECTION);
	if(FindClosestUnit(pAttackPlot, 0, false/*bMustHaveHalfHP*/, true /*bMustBeRangedUnit*/, iPlotDistance, !bHaveLOS, false/*bMustBeMeleeUnit*/,  false/*bIgnoreUnits*/, pTargetPlot) ||
	        FindClosestUnit(pAttackPlot, 1, false/*bMustHaveHalfHP*/, true /*bMustBeRangedUnit*/, iPlotDistance, !bHaveLOS, false/*bMustBeMeleeUnit*/,  false/*bIgnoreUnits*/, pTargetPlot))
	{
		int iAttackingUnitID = m_CurrentMoveUnits[0].GetID();
		if(pAttackPlot && CanCoverFromEnemy(pAttackPlot, iNumUnitsRequiredToCover, iAttackingUnitID))
		{
			// Make each blocking move
			for(unsigned int iI = 0; iI < m_ChosenBlocks.size(); iI++)
			{
				CvUnit* pChosenUnit = m_pPlayer->getUnit(m_ChosenBlocks[iI].GetUnitID());
				if(pChosenUnit)
				{
					if (pChosenUnit->plot() != m_ChosenBlocks[iI].GetPlot())
					{
						if(GC.getLogging() && GC.getAILogging())
						{
							CvString strMsg;
							strMsg.Format("Moving to cover a protected bombard with %s, X: %d, Y: %d", pChosenUnit->getName().GetCString(),
								m_ChosenBlocks[iI].GetPlot()->getX(), m_ChosenBlocks[iI].GetPlot()->getY());
							LogTacticalMessage(strMsg, false);
						}
						pChosenUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), m_ChosenBlocks[iI].GetPlot()->getX(), m_ChosenBlocks[iI].GetPlot()->getY());
						if(!SPStillThere(m_pPlayer, m_ChosenBlocks[iI].GetUnitID()))
							continue;
					}
					else if (pChosenUnit->canPillage(pChosenUnit->plot()) && pChosenUnit->getDamage() > 0)
					{
						pChosenUnit->PushMission(CvTypes::getMISSION_PILLAGE());
						if(!SPStillThere(m_pPlayer, m_ChosenBlocks[iI].GetUnitID()))
							continue;
						if(GC.getLogging() && GC.getAILogging())
						{
							CvString strMsg;
							strMsg.Format("Pillaging during a protected bombard with %s, X: %d, Y: %d", pChosenUnit->getName().GetCString(),
								m_ChosenBlocks[iI].GetPlot()->getX(), m_ChosenBlocks[iI].GetPlot()->getY());
							LogTacticalMessage(strMsg, false);
						}
					}
					else if(pChosenUnit->canFortify(pChosenUnit->plot()))
					{
						pChosenUnit->PushMission(CvTypes::getMISSION_FORTIFY());
						if(!SPStillThere(m_pPlayer, m_ChosenBlocks[iI].GetUnitID()))
							continue;
						if(GC.getLogging() && GC.getAILogging())
						{
							CvString strMsg;
							strMsg.Format("Fortifying during a protected bombard with %s, X: %d, Y: %d", pChosenUnit->getName().GetCString(),
								m_ChosenBlocks[iI].GetPlot()->getX(), m_ChosenBlocks[iI].GetPlot()->getY());
							LogTacticalMessage(strMsg, false);
						}
					}
					else
					{
						if(GC.getLogging() && GC.getAILogging())
						{
							CvString strMsg;
							strMsg.Format("Sitting during a protected bombard with %s, X: %d, Y: %d", pChosenUnit->getName().GetCString(),
								m_ChosenBlocks[iI].GetPlot()->getX(), m_ChosenBlocks[iI].GetPlot()->getY());
							LogTacticalMessage(strMsg, false);
						}
					}
					pChosenUnit->finishMoves();
					UnitProcessed(pChosenUnit->GetID());
				}
			}

			// Then move the attacking unit
			CvUnit* pUnit = m_pPlayer->getUnit(iAttackingUnitID);
			if(pUnit)
			{
				if(pAttackPlot != pUnit->plot())
				{
					if(UseSPTactics(m_pPlayer) && SPTacticalGun(pUnit) && !pUnit->canMoveInto(*pAttackPlot, CvUnit::MOVEFLAG_DESTINATION))
						return false;
					pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), pAttackPlot->getX(), pAttackPlot->getY());
					if(!SPStillThere(m_pPlayer, iAttackingUnitID))
						return false;

					if(GC.getLogging() && GC.getAILogging())
					{
						CvString strMsg;
						strMsg.Format("Moving closer for protected bombard with %s, Target X: %d, Target Y: %d, At X: %d, At Y: %d", pUnit->getName().GetCString(),
						              pAttackPlot->getX(), pAttackPlot->getY(), pUnit->getX(), pUnit->getY());
						LogTacticalMessage(strMsg, false);
					}
				}

				if(UseSPTactics(m_pPlayer) && pUnit->plot() == pAttackPlot && SPTacticalGun(pUnit) && !pAttackPlot->isCity())
					SPKeepGunGuard(*this, pUnit);
#if defined(MOD_AI_SMART_V3)
				if (!MOD_AI_SMART_V3)
#endif
				UnitProcessed(iAttackingUnitID);

				if(pUnit->canSetUpForRangedAttack(NULL))
				{
					pUnit->setSetUpForRangedAttack(true);
					if(GC.getLogging() && GC.getAILogging())
					{
						CvString strMsg;
						strMsg.Format("Set up %s for ranged attack", pUnit->getName().GetCString());
						LogTacticalMessage(strMsg, false);
					}
				}

				if(pUnit->canMove() && !pUnit->isOutOfAttacks() && pUnit->canRangeStrikeAt(kTarget.GetTargetX(), kTarget.GetTargetY()) &&
					SPBindBombard(m_pPlayer, kTarget, pTargetPlot, pUnit))
				{
					if(GC.getLogging() && GC.getAILogging())
					{
						CvString strMsg;
						strMsg.Format("Making a protected bombard with %s, Target X: %d, Target Y: %d, At X: %d, At Y: %d", pUnit->getName().GetCString(),
						              kTarget.GetTargetX(), kTarget.GetTargetY(), pUnit->getX(), pUnit->getY());
						LogTacticalMessage(strMsg, false);
					}

					if(QueueAttack((void*)pUnit, &kTarget, true /*bRanged*/, false /*bCityAttack*/))
					{
						pFirstAttacker = pUnit;
					}
				}
				
#if defined(MOD_AI_SMART_V3)
				if (MOD_AI_SMART_V3)
				UnitProcessed(iAttackingUnitID);
#endif
			}
		}

		if(pFirstAttacker)
		{
			LaunchAttack((void*)pFirstAttacker.pointer(), &kTarget, true /*bFirst*/, true /*bFirstAttackRanged*/, false /*bCityAttack*/);
			return true;
		}
	}

	return false;
}

/// Take a multi-hex attack on an enemy unit this turn
bool CvTacticalAI::ExecuteFlankAttack(CvTacticalTarget& kTarget)
{
#if defined(MOD_AI_SMART_V3)
	if (MOD_AI_SMART_V3)
	{
	CvPlot* pLoopPlot;
	int iPlotIndex;
	vector<int> movedUnits;
	CvTacticalAnalysisCell* pCell;
	vector<CvTacticalTarget*> flankPlots;
	m_TempTargets.clear();

	//Check all target plots.
	for(int iI = 0; iI < NUM_DIRECTION_TYPES; iI++)
	{
		pLoopPlot = plotDirection(kTarget.GetTargetX(), kTarget.GetTargetY(), ((DirectionTypes)iI));
		if (pLoopPlot)
		{
			iPlotIndex = GC.getMap().plotNum(pLoopPlot->getX(), pLoopPlot->getY());
			pCell = m_pMap->GetCell(iPlotIndex);
			if(pCell->IsHelpsProvidesFlankBonus())
			{
				FindClosestUnit(pLoopPlot, 1, true/*bMustHaveHalfHP*/, false /*bMustBeRangedUnit*/, 0 /*iRangeRequired*/, false /*bNeedsIgnoreLOS*/, true /*bMustBeMeleeUnit*/);
				if (!m_CurrentMoveUnits.empty())
				{
					// Store the plot and a score, less units found, higher the score
					CvTacticalTarget target;
					target.SetTargetX(pLoopPlot->getX());
					target.SetTargetY(pLoopPlot->getY());
					target.SetAuxIntData(1000 - m_CurrentMoveUnits.size());
					m_TempTargets.push_back(target);
					CvString strMsg0;
					strMsg0.Format("Found %d units to flank at X: %d, Y: %d",  m_CurrentMoveUnits.size(), pLoopPlot->getX(), pLoopPlot->getY());
					LogTacticalMessage(strMsg0, false);

				}
			}
		}
	}

	if (!m_TempTargets.empty())
	{
		// Sort by the score to maximice efficiency moving units to flank targets
		std::stable_sort(m_TempTargets.begin(), m_TempTargets.end());
		for(unsigned int iI = 0; iI < m_TempTargets.size(); iI++)
		{
			UnitHandle pUnit;
			CvPlot* targetPlot = GC.getMap().plot(m_TempTargets[iI].GetTargetX(), m_TempTargets[iI].GetTargetY());
			FindClosestUnit(targetPlot, 1, true/*bMustHaveHalfHP*/, false /*bMustBeRangedUnit*/, 0 /*iRangeRequired*/, false /*bNeedsIgnoreLOS*/, true /*bMustBeMeleeUnit*/);
			// We need to check if the unit has already moved into a flanking position.
			for(unsigned int it = 0; it < m_CurrentMoveUnits.size(); it++)
			{
				if(UseSPTactics(m_pPlayer))
				{
					const int id = m_CurrentMoveUnits[it].GetID();
					if(std::find(movedUnits.begin(), movedUnits.end(), id) != movedUnits.end())
						continue;
					UnitHandle candidate = m_pPlayer->getUnit(id);
					if(!candidate || candidate->isDelayedDeath() || !candidate->canMove() || candidate->isOutOfAttacks() ||
						!candidate->IsCanAttackWithMoveNow() || IsInQueuedAttack(candidate.pointer()))
						continue;
					if(candidate->plot() != targetPlot && (targetPlot->isVisibleEnemyUnit(candidate.pointer()) ||
						TurnsToReachTarget(candidate, targetPlot, false, false, false) != 0))
						continue;
					pUnit = candidate;
					movedUnits.push_back(id);
					break;
				}
				bool validUnit = false;
				std::vector<int>::iterator intIt;
				for (intIt = movedUnits.begin(); intIt != movedUnits.end(); intIt++)
				{
					if (*intIt != m_CurrentMoveUnits[it].GetID())
					{
						validUnit = true;
						break;
					}
				}
				if (validUnit)
				{
					pUnit = m_pPlayer->getUnit(m_CurrentMoveUnits[it].GetID());
					movedUnits.push_back(m_CurrentMoveUnits[it].GetID());
					break;
				}
			}
			if (pUnit)
			{
				const int flankID = pUnit->GetID();
				if(SP_SMART_WAR_AI_ON && pUnit->plot() == targetPlot)
					continue;
				pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), targetPlot->getX(), targetPlot->getY());
				if(!SPStillThere(m_pPlayer, flankID))
					continue;
				if(GC.getLogging() && GC.getAILogging())
				{
					CvString strMsg;
					strMsg.Format("Moving into a flanking position with %s, X: %d, Y: %d", pUnit->getName().GetCString(),
									targetPlot->getX(), targetPlot->getY());
					LogTacticalMessage(strMsg, false);
				}

				if(!pUnit->canMove())
				{
					UnitProcessed(pUnit->GetID());
				}			
			}
		}
	}

	// Make the attacks anyways
	CvPlot* pTargetPlot = GC.getMap().plot(kTarget.GetTargetX(), kTarget.GetTargetY());
	UnitHandle pDefender = pTargetPlot->getVisibleEnemyDefender(m_pPlayer->GetID());
	if(pDefender)
	{
		kTarget.SetAuxIntData(pDefender->GetCurrHitPoints());
		m_CurrentMoveCities.clear();
		if(FindUnitsWithinStrikingDistance(pTargetPlot, 1, 0, false /* bNoRangedUnits */))
		{
			ComputeTotalExpectedDamage(&kTarget, pTargetPlot);
			ExecuteAttack(&kTarget, pTargetPlot, false/*bInflictWhatWeTake*/, true/*bMustSurviveAttack*/);
		}
	}

	}
	else
	{
#endif
	CvTacticalAnalysisCell* pCell;
	CvPlot* pLoopPlot;
	int iPlotIndex;
	int iPossibleFlankHexes = 0;
	CvTacticalTarget target;

	// Count number of possible flank attack spaces around target
	for(int iI = 0; iI < NUM_DIRECTION_TYPES; iI++)
	{
		pLoopPlot = plotDirection(kTarget.GetTargetX(), kTarget.GetTargetY(), ((DirectionTypes)iI));
		if(pLoopPlot != NULL)
		{
			iPlotIndex = GC.getMap().plotNum(pLoopPlot->getX(), pLoopPlot->getY());
			pCell = m_pMap->GetCell(iPlotIndex);
			if(pCell->IsHelpsProvidesFlankBonus())
			{
				iPossibleFlankHexes++;
			}
		}
	}

	// If more than 1, find how many we can fill with units
	if(iPossibleFlankHexes > 1)
	{
		int iFillableHexes = 0;
		int iNumAttackers = 0;
		m_TempTargets.clear();
		for(int iI = 0; iI < NUM_DIRECTION_TYPES; iI++)
		{
			pLoopPlot = plotDirection(kTarget.GetTargetX(), kTarget.GetTargetY(), ((DirectionTypes)iI));
			if(pLoopPlot != NULL)
			{
				iPlotIndex = GC.getMap().plotNum(pLoopPlot->getX(), pLoopPlot->getY());
				pCell = m_pMap->GetCell(iPlotIndex);
				if(pCell->IsHelpsProvidesFlankBonus())
				{
					if(FindClosestUnit(pLoopPlot, 0, true/*bMustHaveHalfHP*/, false /*bMustBeRangedUnit*/, 0 /*iRangeRequired*/, false /*bNeedsIgnoreLOS*/, true /*bMustBeMeleeUnit*/))
					{
						iFillableHexes++;
						iNumAttackers++;
						target.SetTargetX(pLoopPlot->getX());
						target.SetTargetY(pLoopPlot->getY());
						m_TempTargets.push_back(target);
					}
					// What about next turn?
					else if(FindClosestUnit(pLoopPlot, 1, false/*bMustHaveHalfHP*/, false /*bMustBeRangedUnit*/, 0 /*iRangeRequired*/, false /*bNeedsIgnoreLOS*/, true /*bMustBeMeleeUnit*/))
					{
						iFillableHexes++;
						target.SetTargetX(pLoopPlot->getX());
						target.SetTargetY(pLoopPlot->getY());
						m_TempTargets.push_back(target);
					}
				}
			}
		}

		// As long as we either get three hexes filled with one attacker, or two we can attack from, then this multi-hex attack is worth considering
		if((iNumAttackers >= 1 && iFillableHexes >= 3) || iNumAttackers >= 2)
		{
			// Compute best way to fill the hexes
			m_PotentialBlocks.clear();
			for(unsigned int iI = 0; iI < m_TempTargets.size(); iI++)
			{
				pLoopPlot = GC.getMap().plot(m_TempTargets[iI].GetTargetX(), m_TempTargets[iI].GetTargetY());
				if(!FindClosestUnit(pLoopPlot, 1, false/*bMustHaveHalfHP*/, false /*bMustBeRangedUnit*/, 0 /*iRangeRequired*/, false /*bNeedsIgnoreLOS*/, true /*bMustBeMeleeUnit*/))
				{
					iFillableHexes--;
					if(iFillableHexes < 2)
					{
						return false;
					}
				}
				else
				{
					// Save off the units that could get here
					for(unsigned int jJ = 0; jJ < m_CurrentMoveUnits.size(); jJ++)
					{
						CvBlockingUnit block;
						block.SetUnitID(m_CurrentMoveUnits[jJ].GetID());
						block.SetPlot(pLoopPlot);
						block.SetNumChoices((int)m_CurrentMoveUnits.size());
						block.SetDistanceToTarget(m_CurrentMoveUnits[jJ].GetMovesToTarget());
						m_PotentialBlocks.push_back(block);
					}
				}
			}

			if(AssignFlankingUnits(iFillableHexes))
			{
				// Make moves up into hexes
				for(unsigned int iI = 0; iI < m_ChosenBlocks.size(); iI++)
				{
					CvUnit* pUnit = m_pPlayer->getUnit(m_ChosenBlocks[iI].GetUnitID());
					if(pUnit)
					{
						if(pUnit->plot() == m_ChosenBlocks[iI].GetPlot())
						{
							if(GC.getLogging() && GC.getAILogging())
							{
								CvString strMsg;
								strMsg.Format("Already in a flanking position with %s, X: %d, Y: %d", pUnit->getName().GetCString(),
								              m_ChosenBlocks[iI].GetPlot()->getX(), m_ChosenBlocks[iI].GetPlot()->getY());
								LogTacticalMessage(strMsg, false);
							}
						}
						else
						{
							pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), m_ChosenBlocks[iI].GetPlot()->getX(), m_ChosenBlocks[iI].GetPlot()->getY());
							if(GC.getLogging() && GC.getAILogging())
							{
								CvString strMsg;
								strMsg.Format("Moving into a flanking position with %s, X: %d, Y: %d", pUnit->getName().GetCString(),
								              m_ChosenBlocks[iI].GetPlot()->getX(), m_ChosenBlocks[iI].GetPlot()->getY());
								LogTacticalMessage(strMsg, false);
							}

							if(pUnit->getMoves() <= 0)
							{
								UnitProcessed(pUnit->GetID());
							}
						}
					}
				}

				// Make attacks
				CvPlot* pTargetPlot = GC.getMap().plot(kTarget.GetTargetX(), kTarget.GetTargetY());
				UnitHandle pDefender = pTargetPlot->getVisibleEnemyDefender(m_pPlayer->GetID());
				if(pDefender)
				{
					kTarget.SetAuxIntData(pDefender->GetCurrHitPoints());
					m_CurrentMoveCities.clear();
					if(FindUnitsWithinStrikingDistance(pTargetPlot, 1, 0, false /* bNoRangedUnits */))
					{
						ComputeTotalExpectedDamage(&kTarget, pTargetPlot);
						ExecuteAttack(&kTarget, pTargetPlot, false/*bInflictWhatWeTake*/, true/*bMustSurviveAttack*/);
					}
				}
			}
		}
	}
#if defined(MOD_AI_SMART_V3)
	}
#endif

	return false;
}

/// Move forces in toward our target
void CvTacticalAI::ExecuteCloseOnTarget(CvTacticalTarget& kTarget, CvTacticalDominanceZone* pZone)
{
	CvOperationUnit unit;
	int iDistance;
	CvPlot* pTargetPlot;
	int iRangedUnits = 0;
	int iMeleeUnits = 0;
	int iGenerals = 0;
	list<int>::iterator it;
	int iTacticalRadius = GC.getGame().GetTacticalAnalysisMap()->GetTacticalRange();

	pTargetPlot = GC.getMap().plot(kTarget.GetTargetX(), kTarget.GetTargetY());
	m_OperationUnits.clear();
	m_GeneralsToMove.clear();

	for(it = m_CurrentTurnUnits.begin(); it != m_CurrentTurnUnits.end(); it++)
	{
		UnitHandle pUnit = m_pPlayer->getUnit(*it);
		if(pUnit)
		{
			// If not naval invasion, proper domain of unit?
			if(pZone->IsNavalInvasion() ||
			        (pZone->IsWater() && pUnit->getDomainType() == DOMAIN_SEA || !pZone->IsWater() && pUnit->getDomainType() == DOMAIN_LAND))
			{
				// Find units really close to target or somewhat close that just came out of an operation
				iDistance = plotDistance(pUnit->getX(), pUnit->getY(), kTarget.GetTargetX(), kTarget.GetTargetY());
				if(iDistance <= iTacticalRadius || (iDistance <= (GC.getAI_OPERATIONAL_CITY_ATTACK_DEPLOY_RANGE() * 3) && pUnit->GetDeployFromOperationTurn() + GC.getAI_TACTICAL_MAP_TEMP_ZONE_TURNS() >= GC.getGame().getGameTurn()))
				{
					unit.SetUnitID(pUnit->GetID());

					if(pUnit->IsCanAttackRanged())
					{
						if(MOD_AI_SMART_V3 && pUnit->GetRange() <= 1)
						{
							unit.SetPosition((MultiunitPositionTypes)m_CachedInfoTypes[eMUPOSITION_FRONT_LINE]);
							iMeleeUnits++;
						}
						else
						{
							unit.SetPosition((MultiunitPositionTypes)m_CachedInfoTypes[eMUPOSITION_BOMBARD]);
							iRangedUnits++;
						}
						m_OperationUnits.push_back(unit);

					}
					else if(pUnit->IsGreatGeneral() || pUnit->IsGreatAdmiral())
					{
						unit.SetPosition((MultiunitPositionTypes)m_CachedInfoTypes[eMUPOSITION_CIVILIAN_SUPPORT]);
						iGenerals++;
						m_GeneralsToMove.push_back(unit);
					}
					else
					{
						unit.SetPosition((MultiunitPositionTypes)m_CachedInfoTypes[eMUPOSITION_FRONT_LINE]);
						iMeleeUnits++;
						m_OperationUnits.push_back(unit);
					}
				}
			}
		}
	}

	// If have any units to move...
	if(m_OperationUnits.size() > 0)
	{
		/* Land only unless invasion or no enemy naval presence */
		bool bLandOnly = true;
		if (pZone->IsNavalInvasion() || pZone->GetEnemyNavalUnitCount() == 0)
		{
			bLandOnly = false;
		}
		ScoreCloseOnPlots(pTargetPlot, bLandOnly);

		// Compute the moves to get the best deployment
		std::stable_sort(m_TempTargets.begin(), m_TempTargets.end());
		m_PotentialBlocks.clear();

		int iRangedUnitsToPlace = iRangedUnits;
		int iMeleeUnitsToPlace = iMeleeUnits;

		// First loop for ranged unit spots
		bool bDone = false;
		for(unsigned int iI = 0; iI < m_TempTargets.size() && !bDone; iI++)
		{
			AITacticalTargetType eTargetType = m_TempTargets[iI].GetTargetType();
			if (eTargetType == AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT)
			{
				CvPlot* pLoopPlot = GC.getMap().plot(m_TempTargets[iI].GetTargetX(), m_TempTargets[iI].GetTargetY());
				if(FindClosestOperationUnit(pLoopPlot, true /*bSafeForRanged*/, true /*bMustBeRangedUnit*/))
				{
					for(unsigned int jJ = 0; jJ < m_CurrentMoveUnits.size(); jJ++)
					{
						CvBlockingUnit block;
						block.SetUnitID(m_CurrentMoveUnits[jJ].GetID());
						block.SetPlot(pLoopPlot);
						block.SetNumChoices((int)m_CurrentMoveUnits.size());
						block.SetDistanceToTarget(m_CurrentMoveUnits[jJ].GetMovesToTarget());
						m_PotentialBlocks.push_back(block);
					}

					iRangedUnitsToPlace--;
					if(iRangedUnitsToPlace == 0)
					{
						bDone = true;
					}
				}
			}
		}
		AssignDeployingUnits(iRangedUnits - iRangedUnitsToPlace);
		PerformChosenMoves();

		// Second loop for everyone else (including remaining ranged units)
		m_PotentialBlocks.clear();
		iMeleeUnits += iRangedUnitsToPlace;
		iMeleeUnitsToPlace += iRangedUnitsToPlace;
		bDone = false;
		for(unsigned int iI = 0; iI < m_TempTargets.size() && !bDone; iI++)
		{
			AITacticalTargetType eTargetType = m_TempTargets[iI].GetTargetType();
			if (eTargetType != AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT)
			{
				CvPlot* pLoopPlot = GC.getMap().plot(m_TempTargets[iI].GetTargetX(), m_TempTargets[iI].GetTargetY());
				if(FindClosestOperationUnit(pLoopPlot, true /*bSafeForRanged*/, false /*bMustBeRangedUnit*/))
				{
					for(unsigned int jJ = 0; jJ < m_CurrentMoveUnits.size(); jJ++)
					{
						CvBlockingUnit block;
						block.SetUnitID(m_CurrentMoveUnits[jJ].GetID());
						block.SetPlot(pLoopPlot);
						block.SetNumChoices((int)m_CurrentMoveUnits.size());
						block.SetDistanceToTarget(m_CurrentMoveUnits[jJ].GetMovesToTarget());
						m_PotentialBlocks.push_back(block);
					}

					iMeleeUnitsToPlace--;
					if(iMeleeUnitsToPlace == 0)
					{
						bDone = true;
					}
				}
			}
		}
		AssignDeployingUnits(iMeleeUnits - iMeleeUnitsToPlace);
		PerformChosenMoves();
	}

	if(m_GeneralsToMove.size() > 0)
	{
		MoveGreatGeneral();
	}
}

/// Deploy defensive forces around a friendly city
void CvTacticalAI::ExecuteHedgehogDefense(CvTacticalTarget& kTarget, CvTacticalDominanceZone* pZone)
{
	CvOperationUnit unit;
	int iDistance;
	CvPlot* pTargetPlot;
	int iRangedUnits = 0;
	int iMeleeUnits = 0;
	list<int>::iterator it;
	int iTacticalRadius = GC.getGame().GetTacticalAnalysisMap()->GetTacticalRange();

	pTargetPlot = GC.getMap().plot(kTarget.GetTargetX(), kTarget.GetTargetY());
	m_OperationUnits.clear();
	m_GeneralsToMove.clear();

	for(it = m_CurrentTurnUnits.begin(); it != m_CurrentTurnUnits.end(); it++)
	{
		UnitHandle pUnit = m_pPlayer->getUnit(*it);
		if(pUnit)
		{
			// Proper domain of unit?
			if(pZone->IsWater() && pUnit->getDomainType() == DOMAIN_SEA || !pZone->IsWater() && pUnit->getDomainType() == DOMAIN_LAND)
			{
				// Find units really close to target or somewhat close that just came out of an operation
				iDistance = plotDistance(pUnit->getX(), pUnit->getY(), kTarget.GetTargetX(), kTarget.GetTargetY());
				if(iDistance <= iTacticalRadius)
				{
					unit.SetUnitID(pUnit->GetID());

					if (pUnit->IsGreatGeneral())
					{
						if(pUnit->getMoves() > 0)
						{
							CvOperationUnit operationUnit;
							operationUnit.SetUnitID(pUnit->GetID());
							operationUnit.SetPosition((MultiunitPositionTypes)m_CachedInfoTypes[eMUPOSITION_CIVILIAN_SUPPORT]);
							m_GeneralsToMove.push_back(operationUnit);
						}
					}
					else if (pUnit->IsCanAttackRanged())
					{
						unit.SetPosition((MultiunitPositionTypes)m_CachedInfoTypes[eMUPOSITION_BOMBARD]);
						iRangedUnits++;
						m_OperationUnits.push_back(unit);
					}
					else
					{
						unit.SetPosition((MultiunitPositionTypes)m_CachedInfoTypes[eMUPOSITION_FRONT_LINE]);
						iMeleeUnits++;
						m_OperationUnits.push_back(unit);
					}
				}
			}
		}
	}

	// If have any units to move...
	if(m_OperationUnits.size() > 0)
	{
		ScoreHedgehogPlots(pTargetPlot);

		// Compute the moves to get the best deployment
		std::stable_sort(m_TempTargets.begin(), m_TempTargets.end());
		m_PotentialBlocks.clear();

		int iRangedUnitsToPlace = iRangedUnits;
		int iMeleeUnitsToPlace = iMeleeUnits;

		// First loop for ranged unit spots
		bool bDone = false;
		for(unsigned int iI = 0; iI < m_TempTargets.size() && !bDone; iI++)
		{
			AITacticalTargetType eTargetType = m_TempTargets[iI].GetTargetType();
			if (eTargetType == AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT)
			{
				CvPlot* pLoopPlot = GC.getMap().plot(m_TempTargets[iI].GetTargetX(), m_TempTargets[iI].GetTargetY());
				if(FindClosestOperationUnit(pLoopPlot, true /*bSafeForRanged*/, true /*bMustBeRangedUnit*/))
				{
					for(unsigned int jJ = 0; jJ < m_CurrentMoveUnits.size(); jJ++)
					{
						CvBlockingUnit block;
						block.SetUnitID(m_CurrentMoveUnits[jJ].GetID());
						block.SetPlot(pLoopPlot);
						block.SetNumChoices((int)m_CurrentMoveUnits.size());
						block.SetDistanceToTarget(m_CurrentMoveUnits[jJ].GetMovesToTarget());
						m_PotentialBlocks.push_back(block);
					}

					iRangedUnitsToPlace--;
					if(iRangedUnitsToPlace == 0)
					{
						bDone = true;
					}
				}
			}
		}
		AssignDeployingUnits(iRangedUnits - iRangedUnitsToPlace);
		PerformChosenMoves();

		// Second loop for everyone else (including remaining ranged units)
		m_PotentialBlocks.clear();
		iMeleeUnits += iRangedUnitsToPlace;
		iMeleeUnitsToPlace += iRangedUnitsToPlace;
		bDone = false;
		for(unsigned int iI = 0; iI < m_TempTargets.size() && !bDone; iI++)
		{
			AITacticalTargetType eTargetType = m_TempTargets[iI].GetTargetType();
			if (eTargetType != AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT)
			{
				CvPlot* pLoopPlot = GC.getMap().plot(m_TempTargets[iI].GetTargetX(), m_TempTargets[iI].GetTargetY());
				if(FindClosestOperationUnit(pLoopPlot, true /*bSafeForRanged*/, false /*bMustBeRangedUnit*/))
				{
					for(unsigned int jJ = 0; jJ < m_CurrentMoveUnits.size(); jJ++)
					{
						CvBlockingUnit block;
						block.SetUnitID(m_CurrentMoveUnits[jJ].GetID());
						block.SetPlot(pLoopPlot);
						block.SetNumChoices((int)m_CurrentMoveUnits.size());
						block.SetDistanceToTarget(m_CurrentMoveUnits[jJ].GetMovesToTarget());
						m_PotentialBlocks.push_back(block);
					}

					iMeleeUnitsToPlace--;
					if(iMeleeUnitsToPlace == 0)
					{
						bDone = true;
					}
				}
			}
		}
		AssignDeployingUnits(iMeleeUnits - iMeleeUnitsToPlace);
		PerformChosenMoves();
	}

	if(m_GeneralsToMove.size() > 0)
	{
		MoveGreatGeneral();
	}
}

/// Bombard and flank attacks (whatever is applicable) against a unit target
void CvTacticalAI::ExecutePriorityAttacksOnUnitTarget(CvTacticalTarget& kTarget)
{
	bool bAttackUnderway = false;
	bool bAttackMade = false;
	CvPlot* pTarget;

	pTarget = GC.getMap().plot(kTarget.GetTargetX(), kTarget.GetTargetY());

	// Try to find a bombard first
	m_pMap->ClearDynamicFlags();
	m_pMap->SetTargetBombardCells(pTarget, m_pMap->GetBestFriendlyRange(), m_pMap->CanIgnoreLOS());

	if(kTarget.IsTargetStillAlive(m_pPlayer->GetID()))
	{
		bAttackUnderway = ExecuteSafeBombards(kTarget);
	}

	if(kTarget.IsTargetStillAlive(m_pPlayer->GetID()))
	{
		ExecuteProtectedBombards(kTarget, bAttackUnderway);
	}

	// Then try for a flank attack
	if(kTarget.IsTargetStillAlive(m_pPlayer->GetID()))
	{
		m_pMap->ClearDynamicFlags();
		m_pMap->SetTargetFlankBonusCells(pTarget);

		bAttackMade = ExecuteFlankAttack(kTarget);
		if(bAttackMade)
		{
			bAttackUnderway = true;
		}
	}
}

/// Move units out of current dominance zone
void CvTacticalAI::ExecuteWithdrawMoves()
{
	CvCity* pNearestCity;
	int iTurnsToReachTarget;

	for(unsigned int iI = 0; iI < m_CurrentMoveUnits.size(); iI++)
	{
		UnitHandle pUnit = m_pPlayer->getUnit(m_CurrentMoveUnits[iI].GetID());
		if(pUnit)
		{
			// Compute moves to nearest city and use as sort criteria
			pNearestCity = GC.getMap().findCity(pUnit->getX(), pUnit->getY(), m_pPlayer->GetID(), NO_TEAM, true /* bSameArea */);
			if(pNearestCity != NULL)
			{
				iTurnsToReachTarget = TurnsToReachTarget(pUnit, pNearestCity->plot());
				m_CurrentMoveUnits[iI].SetMovesToTarget(iTurnsToReachTarget);
				m_CurrentMoveUnits[iI].SetAttackStrength(1000-iTurnsToReachTarget);
				m_CurrentMoveUnits[iI].SetHealthPercent(10,10);
			}
		}
	}

	// Sort units by distance to city so closest ones move first
	std::stable_sort(m_CurrentMoveUnits.begin(), m_CurrentMoveUnits.end());

	// Execute the moves
	for(unsigned int iI = 0; iI < m_CurrentMoveUnits.size(); iI++)
	{
		UnitHandle pUnit = m_pPlayer->getUnit(m_CurrentMoveUnits[iI].GetID());
		if(pUnit)
		{
			// Compute moves to nearest city and use as sort criteria
			pNearestCity = GC.getMap().findCity(pUnit->getX(), pUnit->getY(), m_pPlayer->GetID(), NO_TEAM, true /* bSameArea */);
			if(pNearestCity != NULL)
			{
				MoveToEmptySpaceNearTarget(pUnit, pNearestCity->plot(), (pUnit->getDomainType()==DOMAIN_LAND));

				pUnit->finishMoves();
				UnitProcessed(m_CurrentMoveUnits[iI].GetID(), pUnit->IsCombatUnit());

				if(GC.getLogging() && GC.getAILogging())
				{
					CvString strLogString;
					strLogString.Format("%s withdrew toward %s, Current X: %d, Current Y: %d", pUnit->getName().GetCString(), pNearestCity->getName().GetCString(),
					                    pUnit->getX(), pUnit->getY());
					LogTacticalMessage(strLogString, false);
				}
			}
		}
	}
}

/// Move naval units on top of embarked units in danger
void CvTacticalAI::ExecuteEscortEmbarkedMoves()
{
	for(unsigned int iI = 0; iI < m_CurrentMoveUnits.size(); iI++)
	{
		UnitHandle pUnit = m_pPlayer->getUnit(m_CurrentMoveUnits[iI].GetID());
		if(pUnit)
		{
			CvPlot *pBestTarget = NULL;
			int iHighestDanger = -1;
			int iMovementRate = pUnit->getMoves() / GC.getMOVE_DENOMINATOR();

			// Loop through all my embarked units that are: alone, have already moved this turn, within range
			UnitHandle pLoopUnit;
			int iLoop;
			for(pLoopUnit = m_pPlayer->firstUnit(&iLoop); pLoopUnit; pLoopUnit = m_pPlayer->nextUnit(&iLoop))
			{
				if (pLoopUnit->getDomainType() != DOMAIN_LAND)
				{
					continue;
				}
				else if (!pLoopUnit->isEmbarked())
				{
					continue;
				}
				else if (pLoopUnit->plot()->getNumUnits() > 1)
				{
					continue;
				}
				else if (pLoopUnit->canMove())
				{
					continue;
				}
				else if (plotDistance(pUnit->getX(), pUnit->getY(), pLoopUnit->getX(), pLoopUnit->getY()) > iMovementRate)
				{
					continue;
				}

				// Can this unit get to the embarked unit in one move?
				CvPlot *pTarget = pLoopUnit->plot();
				if (TurnsToReachTarget(pUnit, pTarget, false /*bReusePaths*/, false /*bIgnoreUnits*/, false /*bIgnoreStacking*/, 1) <= 1)
				{
					int iDanger = m_pPlayer->GetPlotDanger(*pTarget);
					if (iDanger > iHighestDanger)
					{
						iHighestDanger = iDanger;
						pBestTarget = pTarget;
					}
				}
			}

			if (pBestTarget)
			{
				ExecuteMoveToPlot(pUnit, pBestTarget);
				UnitProcessed(m_CurrentMoveUnits[iI].GetID());

				if(GC.getLogging() && GC.getAILogging())
				{
					CvString strLogString;
					strLogString.Format("%s escorted embarked unit at, Current X: %d, Current Y: %d", pUnit->getName().GetCString(), pUnit->getX(), pUnit->getY());
					LogTacticalMessage(strLogString, false);
				}
			}
		}
	}
}

#if defined(MOD_AI_SMART_V3)
//AMS: helper function to iterate vector that is of CvPlot Type.
int CvTacticalAI::SamePlotFound(vector<CvPlot*> plotData, CvPlot* plotXy)
{
	int methodResult = 0;
	std::vector<CvPlot*>::iterator it;

	for (it = plotData.begin(); it != plotData.end(); it++)
	{
		if (((*it)->getX() == plotXy->getX()) && ((*it)->getY() == plotXy->getY()))
		{
			methodResult++;
		}
	}

	return methodResult;
}

//AMS: Iterate through available plots and get the best one to later move at.
void CvTacticalAI::GetBestPlot(CvPlot*& outputPlot, vector<CvPlot*> plotsToCheck)
{
	int minDanger = 0;
	std::vector<CvPlot*>::iterator it;

	for (it = plotsToCheck.begin(); it != plotsToCheck.end(); it++)
	{
		CvPlot* pPlot = (*it);
		int currentDanger = m_pPlayer->GetPlotDanger(*pPlot);

		if ((UseSPTactics(m_pPlayer) ? outputPlot == NULL : minDanger == 0) || (currentDanger < minDanger))
		{
			outputPlot = pPlot;
			minDanger = currentDanger;
		}
	}
}

//AMS: Get best plot of the array of possible plots, based on plot danger.
CvPlot* CvTacticalAI::GetBestRepositionPlot(UnitHandle unitH, CvPlot* plotTarget, bool log)
{
	CvPlot* pBestRepositionPlot = NULL;
	std::vector<CvPlot*> movePlotList;
	const bool gun = UseSPTactics(m_pPlayer) && SPTacticalGun(unitH.pointer());
	unitH->GetMovablePlotListOpt(movePlotList, plotTarget, false, gun);
	if(gun)
	{
		// The initial scan ignores stacking. Only admit occupied positions
		// with a real path leaving movement for a shot. Prefer cover on ties.
		std::vector<CvPlot*> legal;
		for(size_t i = 0; i < movePlotList.size(); ++i)
		{
			CvPlot* post = movePlotList[i];
			if(post->isUnit() && SPGunCanJoin(unitH.pointer(), post))
				legal.push_back(post);
		}
		for(size_t i = 0; i < movePlotList.size(); ++i)
			if(!movePlotList[i]->isUnit())
				legal.push_back(movePlotList[i]);
		movePlotList.swap(legal);
	}

	if(movePlotList.size() >= 1)
	{
		if(log && GC.getLogging() && GC.getAILogging())
		{
			CvString strMsg;
			strMsg.Format("Ranged unit out of range to target has found %d, alternate tiles to move and fire", movePlotList.size());
			LogTacticalMessage(strMsg);
		}

		GetBestPlot(pBestRepositionPlot, movePlotList);
	}

	return pBestRepositionPlot;
}
#endif

/// Disable a move (probably because it is incompatible with a posture chosen)
void CvTacticalAI::TurnOffMove(TacticalAIMoveTypes eType)
{
	FStaticVector<CvTacticalMove, 256, true, c_eCiv5GameplayDLL >::iterator it;

	for(it = m_MovePriorityList.begin(); it != m_MovePriorityList.end(); it++)
	{
		if(it->m_eMoveType == eType)
		{
			it->m_iPriority = -1;
			return;
		}
	}
}

/// Finds both high and normal priority units we can use for this move (returns true if at least 1 unit found)
bool CvTacticalAI::FindUnitsForThisMove(TacticalAIMoveTypes eMove, CvPlot* pTarget, int iNumTurnsAway /* = -1 if any distance okay */, bool bRangedOnly)
{
	UnitHandle pLoopUnit;
	bool rtnValue = false;

	list<int>::iterator it;
	m_CurrentMoveUnits.clear();
	m_CurrentMoveHighPriorityUnits.clear();

	// Loop through all units available to tactical AI this turn
	for(it = m_CurrentTurnUnits.begin(); it != m_CurrentTurnUnits.end(); it++)
	{
		pLoopUnit = m_pPlayer->getUnit(*it);
		if(pLoopUnit && pLoopUnit->getDomainType() != DOMAIN_AIR && pLoopUnit->IsCombatUnit())
		{
			// Make sure domain matches
			if(pLoopUnit->getDomainType() == DOMAIN_SEA && !pTarget->isWater() ||
			        pLoopUnit->getDomainType() == DOMAIN_LAND && pTarget->isWater())
			{
				continue;
			}

			bool bSuitableUnit = false;
			bool bHighPriority = false;

			if(eMove == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_GARRISON_ALREADY_THERE] ||
			        eMove == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_GARRISON_1_TURN])
			{
				// Want to put ranged units in cities to give them a ranged attack
				if(pLoopUnit->isRanged())
				{
					bSuitableUnit = true;
					bHighPriority = true;
				}

				else if(bRangedOnly)
				{
					continue;
				}

				// For SP, we want all unit except Militia Units 
				if(MOD_SP_SMART_AI)
				{
					if(!pLoopUnit->getUnitCombatType() == (UnitCombatTypes)GC.getInfoTypeForString("UNITCOMBAT_RECON", true))
					{
						bSuitableUnit = true;
					}
				}
				else
				{
					// Don't put units with a combat strength boosted from promotions in cities, these boosts are ignored
					if(pLoopUnit->getDefenseModifier() == 0 &&
							pLoopUnit->getAttackModifier() == 0 &&
							pLoopUnit->getExtraCombatPercent() == 0)
					{
						bSuitableUnit = true;
					}
				}
			}

			else if(eMove == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_GUARD_IMPROVEMENT_ALREADY_THERE] ||
			        eMove == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_GUARD_IMPROVEMENT_1_TURN] ||
			        eMove == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_BASTION_ALREADY_THERE] ||
			        eMove == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_BASTION_1_TURN])
			{
				// No ranged units or units without defensive bonuses as plot defenders
				if(!pLoopUnit->isRanged() && !pLoopUnit->noDefensiveBonus())
				{
					bSuitableUnit = true;

					// Units with defensive promotions are especially valuable
					if(pLoopUnit->getDefenseModifier() > 0 || pLoopUnit->getExtraCombatPercent() > 0)
					{
						bHighPriority = true;
					}
				}
			}

			else if(eMove == (TacticalAIMoveTypes)m_CachedInfoTypes[eTACTICAL_ANCIENT_RUINS])
			{
				// Fast movers are top priority
				if(pLoopUnit->getUnitInfo().GetUnitAIType(UNITAI_FAST_ATTACK))
				{
					bSuitableUnit = true;
					bHighPriority = true;
				}
				else if(pLoopUnit->IsCanAttack())
				{
					bSuitableUnit = true;
				}
			}

			if(bSuitableUnit)
			{
				// Is it even possible for the unit to reach in the number of requested turns (ignoring roads and RR)
				int iDistance = plotDistance(pLoopUnit->getX(), pLoopUnit->getY(), pTarget->getX(), pTarget->getY());
				if(pLoopUnit->maxMoves() > 0)
				{
					int iMovesPerTurn = pLoopUnit->maxMoves() / GC.getMOVE_DENOMINATOR();
					int iLeastTurns = (iDistance + iMovesPerTurn - 1) / iMovesPerTurn;
					if(iNumTurnsAway == -1 || iLeastTurns <= iNumTurnsAway)
					{
						// If unit was suitable, and close enough, add it to the proper list
						int iMoves = TurnsToReachTarget(pLoopUnit, pTarget, false, false, false, iNumTurnsAway < 0 ? MAX_INT : iNumTurnsAway);
						if(iMoves != MAX_INT && (iNumTurnsAway == -1 ||
						                         (iNumTurnsAway == 0 && pLoopUnit->plot() == pTarget) || iMoves <= iNumTurnsAway))
						{
							CvTacticalUnit unit;
							unit.SetID(pLoopUnit->GetID());
							unit.SetHealthPercent(pLoopUnit->GetCurrHitPoints(), pLoopUnit->GetMaxHitPoints());
							unit.SetMovesToTarget(iMoves);

							if(bHighPriority)
							{
								m_CurrentMoveHighPriorityUnits.push_back(unit);
							}
							else
							{
								m_CurrentMoveUnits.push_back(unit);
							}
							rtnValue = true;
						}
					}
				}
			}
		}
	}

	return rtnValue;
}

/// Fills m_CurrentMoveUnits with all units within X turns of a target (returns TRUE if 1 or more found)
bool CvTacticalAI::FindUnitsWithinStrikingDistance(CvPlot* pTarget, int iNumTurnsAway, int iPreferredDamageLevel, bool bNoRangedUnits, bool bNavalOnly, bool bMustMoveThrough, bool bIncludeBlockedUnits, bool bWillPillage, bool bTargetUndefended, bool bIsDefenseCamp)
{
	list<int>::iterator it;
	UnitHandle pLoopUnit;

	bool rtnValue = false;
	m_CurrentMoveUnits.clear();

	bool bIsCityTarget = pTarget->getPlotCity() != NULL;
#if defined(MOD_AI_SMART_V3)
	bool bAirUnitsAdded = false;
#endif

	// Loop through all units available to tactical AI this turn
	for(it = m_CurrentTurnUnits.begin(); it != m_CurrentTurnUnits.end(); it++)
	{
		pLoopUnit = m_pPlayer->getUnit(*it);
		if(pLoopUnit)
		{
			if(!bNavalOnly || pLoopUnit->getDomainType() == DOMAIN_SEA)
			{
				// don't use non-combat units
				if(!pLoopUnit->IsCanAttack())
				{
					continue;
				}

				if(pLoopUnit->isOutOfAttacks())
				{
					continue;
				}

				if (!bIsCityTarget && pLoopUnit->IsCityAttackOnly())
				{
					continue;
				}

				if (bWillPillage && !pLoopUnit->canPillage(pTarget))
				{
					continue;
				}
				
#if defined(MOD_AI_SMART_V3)
				//Don't pull melee units out of camps to attack.
				//QY: don't skip when Barbarians defanse camp
				if(!bIsDefenseCamp)
				{
					if(MOD_AI_SMART_V3 && pLoopUnit->isBarbarian() && !pLoopUnit->isRanged() && (pLoopUnit->plot()->getImprovementType() == GC.getBARBARIAN_CAMP_IMPROVEMENT()))
					{
						continue;
					}
					//AMS: To effectively skip all ranged units...
					//QY: only skip unit cannot do melee attack
					if(bIsCityTarget && UseSPTactics(m_pPlayer) && (bNoRangedUnits || !pLoopUnit->IsCanAttackRanged()) &&
						!CanTakeSPCity(pLoopUnit.pointer()))
						continue;
					if (MOD_AI_SMART_V3 && bNoRangedUnits && pLoopUnit->isOnlyDefensive() /*&& pLoopUnit->IsCanAttackRanged()*/)
					{
						continue;
					}
				}
#endif

				int iAttackStrength = pLoopUnit->GetMaxAttackStrength(NULL, NULL, NULL);

				// Looking for damaged units?  If so, recalculate attack strength
				if (iPreferredDamageLevel > 0)
				{
					int iDamage = pLoopUnit->getDamage();
					if (iDamage > iPreferredDamageLevel)
					{
						iAttackStrength *= 3;
					}
				}

				int iTurnsCalculated = -1;	// If CanReachInXTurns does an actual pathfind, save the result so we don't just do the same one again.
				if (bTargetUndefended && CanReachInXTurns(pLoopUnit, pTarget, iNumTurnsAway, false /*bIgnoreUnits*/, &iTurnsCalculated))
				{
					CvTacticalUnit unit;
					unit.SetID(pLoopUnit->GetID());
					unit.SetAttackStrength(iAttackStrength / 2);
					unit.SetHealthPercent(pLoopUnit->GetCurrHitPoints(), pLoopUnit->GetMaxHitPoints());
					m_CurrentMoveUnits.push_back(unit);
					rtnValue = true;
				}

				else if(!bNoRangedUnits && !bWillPillage && pLoopUnit->IsCanAttackRanged())
				{
					// Don't use air units for air strikes if at or below half health
#if defined(MOD_UNITS_MAX_HP)
					if (pLoopUnit->getDomainType() != DOMAIN_AIR || (pLoopUnit->getDamage() * 2) < pLoopUnit->GetMaxHitPoints())
#else
					if (pLoopUnit->getDomainType() != DOMAIN_AIR || (pLoopUnit->getDamage() * 2) < GC.getMAX_HIT_POINTS())
#endif
					{
#if defined(MOD_AI_SMART_V3)
						if (MOD_AI_SMART_V3)
						{
							// AMS: Are we in range or could be in range with movement?
							int getDistance = plotDistance(pLoopUnit->getX(), pLoopUnit->getY(), pTarget->getX(), pTarget->getY());
							if(getDistance < pLoopUnit-> GetRangePlusMoveToshot())
							{
								// Will we do any damage
								if(IsExpectedToDamageWithRangedAttack(pLoopUnit, pTarget))
								{
									CvTacticalUnit unit;
									unit.SetID(pLoopUnit->GetID());
									unit.SetAttackStrength(100 * pLoopUnit->GetMaxRangedCombatStrength(NULL, /*pCity*/ NULL, true, true));
									unit.SetHealthPercent(100, 100);  // Don't take damage from bombarding, so show as fully healthy
									m_CurrentMoveUnits.push_back(unit);
									rtnValue = true;

									if (pLoopUnit->getDomainType() == DOMAIN_AIR)
									{
										bAirUnitsAdded = true;
									}
								}
							}
						}
						else
						{
#endif
							// Are we in range?
							if(plotDistance(pLoopUnit->getX(), pLoopUnit->getY(), pTarget->getX(), pTarget->getY()) <= pLoopUnit->GetRange())
							{
								// Do we have LOS to the target?
								if(pLoopUnit->canEverRangeStrikeAt(pTarget->getX(), pTarget->getY()))
								{
									// Will we do any damage
									if(IsExpectedToDamageWithRangedAttack(pLoopUnit, pTarget))
									{
										CvTacticalUnit unit;
										unit.SetID(pLoopUnit->GetID());

										// Want ranged units to attack first, so inflate this
										unit.SetAttackStrength(100 * pLoopUnit->GetMaxRangedCombatStrength(NULL, /*pCity*/ NULL, true, true));
										unit.SetHealthPercent(100, 100);  // Don't take damage from bombarding, so show as fully healthy
										m_CurrentMoveUnits.push_back(unit);
										rtnValue = true;
									}
								}
							}
#if defined(MOD_AI_SMART_V3)
						}
#endif
					}
				}
				else
				{
					if (bMustMoveThrough && (iTurnsCalculated == 0 || (iTurnsCalculated == -1 && CanReachInXTurns(pLoopUnit, pTarget, 0, false /*bIgnoreUnits*/, &iTurnsCalculated))))
					{
						CvTacticalUnit unit;
						unit.SetID(pLoopUnit->GetID());
						unit.SetAttackStrength(iAttackStrength);
						unit.SetHealthPercent(pLoopUnit->GetCurrHitPoints(), pLoopUnit->GetMaxHitPoints());
						m_CurrentMoveUnits.push_back(unit);
						rtnValue = true;
					}

					else if ( (iTurnsCalculated != -1 && iTurnsCalculated <= iNumTurnsAway) || (iTurnsCalculated == -1 && CanReachInXTurns(pLoopUnit, pTarget, iNumTurnsAway, false /*bIgnoreUnits*/)) )
					{
						CvTacticalUnit unit;
						unit.SetID(pLoopUnit->GetID());
						unit.SetAttackStrength(iAttackStrength);
						unit.SetHealthPercent(pLoopUnit->GetCurrHitPoints(), pLoopUnit->GetMaxHitPoints());
						m_CurrentMoveUnits.push_back(unit);
						rtnValue = true;
					}

					// Units that can make it when others get out of the way are also potentially useful, but give them half priority so they bring up the rear
					else if (bIncludeBlockedUnits && CanReachInXTurns(pLoopUnit, pTarget, iNumTurnsAway, true /*bIgnoreUnits*/))
					{
						CvTacticalUnit unit;
						unit.SetID(pLoopUnit->GetID());
						unit.SetAttackStrength(iAttackStrength / 2);
						unit.SetHealthPercent(pLoopUnit->GetCurrHitPoints(), pLoopUnit->GetMaxHitPoints());
						m_CurrentMoveUnits.push_back(unit);
						rtnValue = true;
					}
				}
			}
		}
	}

#if defined(MOD_AI_SMART_V3)
	if (MOD_AI_SMART_V3)
	{
		//AMS: As we have air units on the attack targets we should also check possible air sweeps
		if (bAirUnitsAdded)
			FindAirUnitsToAirSweep(pTarget);
		else
			m_CurrentAirUnits.clear();
	}
#endif

	// Now sort them in the order we'd like them to attack
	std::stable_sort(m_CurrentMoveUnits.begin(), m_CurrentMoveUnits.end());

	return rtnValue;
}

/// Fills m_CurrentMoveCities with all cities within bombard range of a target (returns TRUE if 1 or more found)
bool CvTacticalAI::FindCitiesWithinStrikingDistance(CvPlot* pTargetPlot)
{
	list<int>::iterator it;
	CvCity* pLoopCity;
	int iLoop;

	bool rtnValue = false;
	m_CurrentMoveCities.clear();

	// Loop through all of our cities
	for(pLoopCity = m_pPlayer->firstCity(&iLoop); pLoopCity != NULL; pLoopCity = m_pPlayer->nextCity(&iLoop))
	{
		if(pLoopCity->canRangeStrikeAt(pTargetPlot->getX(), pTargetPlot->getY()) && !IsCityInQueuedAttack(pLoopCity))
		{
			CvTacticalCity city;
			city.SetID(pLoopCity->GetID());
			m_CurrentMoveCities.push_back(city);
			rtnValue = true;
		}
	}

	// Now sort them in the order we'd like them to attack
	std::stable_sort(m_CurrentMoveCities.begin(), m_CurrentMoveCities.end());

	return rtnValue;
}


/// Fills m_CurrentMoveUnits with all paratrooper units (available to jump) to the target (returns TRUE if 1 or more found)
bool CvTacticalAI::FindParatroopersWithinStrikingDistance(CvPlot* pTarget)
{
	list<int>::iterator it;
	UnitHandle pLoopUnit;

	bool rtnValue = false;
	m_CurrentMoveUnits.clear();

	// Loop through all units available to tactical AI this turn
	for(it = m_CurrentTurnUnits.begin(); it != m_CurrentTurnUnits.end(); it++)
	{
		pLoopUnit = m_pPlayer->getUnit(*it);
		if(pLoopUnit && pLoopUnit->canParadropAt(pLoopUnit->plot(), pTarget->getX(), pTarget->getY()))
		{
			CvTacticalUnit unit;
			unit.SetID(pLoopUnit->GetID());
			unit.SetAttackStrength(pLoopUnit->GetMaxAttackStrength(NULL, NULL, NULL));
			unit.SetHealthPercent(pLoopUnit->GetCurrHitPoints(), pLoopUnit->GetMaxHitPoints());
			m_CurrentMoveUnits.push_back(unit);
			rtnValue = true;
		}
	}

	// Now sort them in the order we'd like them to attack
	std::stable_sort(m_CurrentMoveUnits.begin(), m_CurrentMoveUnits.end());

	return rtnValue;
}


/// Fills m_CurrentMoveUnits with all units within X turns of a target (returns TRUE if 1 or more found)
bool CvTacticalAI::FindClosestUnit(CvPlot* pTarget, int iNumTurnsAway, bool bMustHaveHalfHP, bool bMustBeRangedUnit, int iRangeRequired, bool bNeedsIgnoreLOS, bool bMustBeMeleeUnit, bool bIgnoreUnits, CvPlot* pRangedAttackTarget)
{
	list<int>::iterator it;
	UnitHandle pLoopUnit;

	// Only a legal siege/guard pair can reuse a friendly end tile. Other
	// moves, including ordinary archer fire, keep the gathering exclusion.
	const bool bombard = bMustBeRangedUnit && pRangedAttackTarget && UseSPTactics(m_pPlayer);
	const bool reserved = bombard && m_pMap->GetCell(pTarget->GetPlotIndex())->IsFriendlyTurnEndTile();
	const bool occupied = bombard && pTarget->isUnit();
	bool rtnValue = false;
	m_CurrentMoveUnits.clear();
	if(reserved && (!occupied || pTarget->isCity() || pTarget->isWater()))
		return false;

	// Loop through all units available to tactical AI this turn
	for(it = m_CurrentTurnUnits.begin(); it != m_CurrentTurnUnits.end(); it++)
	{
		pLoopUnit = m_pPlayer->getUnit(*it);
		if(pLoopUnit)
		{
			const bool share = occupied && SPCanShareGunPost(pLoopUnit.pointer(), pTarget);
			if(reserved && !share)
				continue;
			bool bValidUnit = true;

			// don't use non-combat units (but consider embarked for now)
			if(pLoopUnit->getUnitInfo().GetCombat() == 0)
			{
				bValidUnit = false;
			}

#if defined(MOD_UNITS_MAX_HP)
			else if (bMustHaveHalfHP && (pLoopUnit->getDamage() * 2 > pLoopUnit->GetMaxHitPoints()))
#else
			else if (bMustHaveHalfHP && (pLoopUnit->getDamage() * 2 > GC.getMAX_HIT_POINTS()))
#endif
			{
				bValidUnit = false;
			}

			else if(bMustBeRangedUnit && ((pTarget->isWater() && pLoopUnit->getDomainType() == DOMAIN_LAND) ||
			                              (!pTarget->isWater() && !pTarget->isCity() && pLoopUnit->getDomainType() == DOMAIN_SEA)))
			{
				bValidUnit = false;
			}

			else if(bMustBeRangedUnit && !pLoopUnit->IsCanAttackRanged())
			{
				bValidUnit = false;
			}

			else if(bMustBeRangedUnit && pLoopUnit->GetRange() < iRangeRequired)
			{
				bValidUnit = false;
			}

#if defined(MOD_AI_SMART_V3)
			else if(bMustBeRangedUnit && !pLoopUnit->canEverRangeStrikeAt(pRangedAttackTarget->getX(), pRangedAttackTarget->getY(), share ? pTarget : NULL))
#else
			else if(bMustBeRangedUnit && !pLoopUnit->canEverRangeStrikeAt(pRangedAttackTarget->getX(), pRangedAttackTarget->getY()))
#endif
			{
				bValidUnit = false;
			}

			else if(bMustBeRangedUnit && pLoopUnit->isOutOfAttacks())
			{
				bValidUnit = false;
			}

			else if(pRangedAttackTarget != NULL && bMustBeRangedUnit && !IsExpectedToDamageWithRangedAttack(pLoopUnit, pRangedAttackTarget))
			{
				bValidUnit = false;
			}

			else if(bNeedsIgnoreLOS && !pLoopUnit->IsRangeAttackIgnoreLOS())
			{
				bValidUnit = false;
			}

			else if(bMustBeMeleeUnit && pLoopUnit->IsCanAttackRanged())
			{
				bValidUnit = false;
			}

			int iDistance = plotDistance(pLoopUnit->getX(), pLoopUnit->getY(), pTarget->getX(), pTarget->getY());
			if((iNumTurnsAway == 0 && iDistance > (m_iRecruitRange / 2)) || (iNumTurnsAway == 1 && iDistance > m_iRecruitRange))
			{
				bValidUnit = false;
			}

			if(bValidUnit)
			{
				int iTurns = TurnsToReachTarget(pLoopUnit, pTarget, false /*bReusePaths*/, bIgnoreUnits && !share, (iNumTurnsAway==0) && !share, iNumTurnsAway);
				if(iTurns <= iNumTurnsAway)
				{
					CvTacticalUnit unit;
					unit.SetID(pLoopUnit->GetID());
#if defined(MOD_AI_SMART_V3)
					// Simple trick to sort also by plot distance if is the same turn.
					int plDistance = plotDistance(pLoopUnit->getX(), pLoopUnit->getY(), pTarget->getX(), pTarget->getY());
					int iAttachStrength = MOD_AI_SMART_V3 ? (1000 - (iTurns * 20)) - plDistance : 1000-iTurns;
					unit.SetAttackStrength(iAttachStrength);
					unit.SetHealthPercent(10,10);
					unit.SetMovesToTarget(plDistance);
#else
					unit.SetAttackStrength(1000-iTurns);
					unit.SetHealthPercent(10,10);
					unit.SetMovesToTarget(plotDistance(pLoopUnit->getX(), pLoopUnit->getY(), pTarget->getX(), pTarget->getY()));
#endif
					m_CurrentMoveUnits.push_back(unit);
					rtnValue = true;
				}
			}
		}
	}

	// Now sort them by turns to reach
	std::stable_sort(m_CurrentMoveUnits.begin(), m_CurrentMoveUnits.end());

	return rtnValue;
}

/// Fills m_CurrentMoveUnits with all units in operation that can get to target (returns TRUE if 1 or more found)
bool CvTacticalAI::FindClosestOperationUnit(CvPlot* pTarget, bool bSafeForRanged, bool bMustBeRangedUnit)
{
	FStaticVector<CvOperationUnit, SAFE_ESTIMATE_NUM_MULTIUNITFORMATION_ENTRIES, true, c_eCiv5GameplayDLL, 0>::iterator it;
	UnitHandle pLoopUnit;

	bool rtnValue = false;
	m_CurrentMoveUnits.clear();

	// Loop through all units available to operation
	for(it = m_OperationUnits.begin(); it != m_OperationUnits.end(); it++)
	{
		pLoopUnit = m_pPlayer->getUnit(it->GetUnitID());
		if(pLoopUnit)
		{
			bool bValidUnit = true;

			if (pLoopUnit->hasMoved())
			{
				bValidUnit = false;
			}

			else if(!bSafeForRanged && pLoopUnit->IsCanAttackRanged())
			{
				bValidUnit = false;
			}

			else if (bMustBeRangedUnit && !pLoopUnit->IsCanAttackRanged())
			{
				bValidUnit = false;
			}

			if(bValidUnit)
			{
				int iTurns = 0;
				int iDistance = plotDistance(pLoopUnit->getX(), pLoopUnit->getY(), pTarget->getX(), pTarget->getY());
				if(MOD_SP_FASTER_AI && iDistance > m_iRecruitRange)
				{
					iTurns = iDistance / pLoopUnit->maxMoves();
				}
				else iTurns = TurnsToReachTarget(pLoopUnit, pTarget, false /*bReusePaths*/, false /*bIgnoreUnits*/);

				if(iTurns != MAX_INT)
				{
					CvTacticalUnit unit;
					unit.SetID(pLoopUnit->GetID());
					unit.SetAttackStrength(1000-iTurns);
					unit.SetHealthPercent(10,10);
					unit.SetMovesToTarget(iDistance);
					m_CurrentMoveUnits.push_back(unit);
					rtnValue = true;
				}
			}
		}
	}

	// Now sort them by turns to reach
	std::stable_sort(m_CurrentMoveUnits.begin(), m_CurrentMoveUnits.end());

	return rtnValue;
}

/// Fills m_CurrentMoveUnits with all units in naval operation that can get to target (returns TRUE if 1 or more found)
bool CvTacticalAI::FindClosestNavalOperationUnit(CvPlot* pTarget, bool bEscortedUnits)
{
	FStaticVector<CvOperationUnit, SAFE_ESTIMATE_NUM_MULTIUNITFORMATION_ENTRIES, true, c_eCiv5GameplayDLL, 0>::iterator it;
	UnitHandle pLoopUnit;

	bool rtnValue = false;
	m_CurrentMoveUnits.clear();

	// Loop through all units available to operation
	for(it = m_OperationUnits.begin(); it != m_OperationUnits.end(); it++)
	{
		pLoopUnit = m_pPlayer->getUnit(it->GetUnitID());
		if(pLoopUnit)
		{
			bool bValidUnit = true;

			if(bEscortedUnits && (!pLoopUnit->IsGreatAdmiral() && pLoopUnit->getDomainType() != DOMAIN_LAND))
			{
				bValidUnit = false;
			}

			if(!bEscortedUnits && (pLoopUnit->getDomainType() != DOMAIN_SEA || pLoopUnit->IsGreatAdmiral()))
			{
				bValidUnit = false;
			}

			if(bValidUnit)
			{
				int iTurns = 0;
				int iDistance = plotDistance(pLoopUnit->getX(), pLoopUnit->getY(), pTarget->getX(), pTarget->getY());
				if(MOD_SP_FASTER_AI && iDistance > m_iRecruitRange)
				{
					iTurns = iDistance / pLoopUnit->maxMoves();
				}
				else iTurns = TurnsToReachTarget(pLoopUnit, pTarget, false /*bReusePaths*/, false /*bIgnoreUnits*/);

				if(iTurns != MAX_INT)
				{
					CvTacticalUnit unit;
					unit.SetID(pLoopUnit->GetID());
					unit.SetAttackStrength(1000-iTurns);
					unit.SetHealthPercent(10,10);
					unit.SetMovesToTarget(iDistance);
					m_CurrentMoveUnits.push_back(unit);
					rtnValue = true;
				}
			}
		}
	}

	// Now sort them by turns to reach
	std::stable_sort(m_CurrentMoveUnits.begin(), m_CurrentMoveUnits.end());

	return rtnValue;
}

#if defined(MOD_AI_SMART_V3)
//AMS: Fills m_CurrentAirUnits with all units able to sweep at target plot.
void CvTacticalAI::FindAirUnitsToAirSweep(CvPlot* pTarget)
{
	list<int>::iterator it;
	UnitHandle pLoopUnit;
	m_CurrentAirUnits.clear();
	int interceptionsOnPlot = m_pPlayer->GetMilitaryAI()->GetMaxPossibleInterceptions(pTarget, true);

	// Loop through all units available to tactical AI this turn
	for (it = m_CurrentTurnUnits.begin(); it != m_CurrentTurnUnits.end() && interceptionsOnPlot > 0; ++it)
	{
		pLoopUnit = m_pPlayer->getUnit(*it);

		if (pLoopUnit)
		{
			// Is an air unit.
			if (pLoopUnit->getDomainType() == DOMAIN_AIR && pLoopUnit->canMove())
			{
				// Is able to sweep at target
				if (pLoopUnit->canAirSweepAt(pTarget->getX(), pTarget->getY()))
				{

					int iAttackStrength = pLoopUnit->GetMaxAttackStrength(NULL, NULL, NULL);
					// Mod to air sweep strength
					iAttackStrength *= (100 + pLoopUnit->GetAirSweepCombatModifier());
					iAttackStrength /= 100;
					CvTacticalUnit unit;
					unit.SetID(pLoopUnit->GetID());
					unit.SetAttackStrength(iAttackStrength);
					unit.SetHealthPercent(pLoopUnit->GetCurrHitPoints(), pLoopUnit->GetMaxHitPoints());
					m_CurrentAirUnits.push_back(unit);

					interceptionsOnPlot--;

					// We also remove the unit from m_CurrentMoveUnits
					std::vector<CvTacticalUnit>::iterator itM;

					for (itM = m_CurrentMoveUnits.begin(); itM != m_CurrentMoveUnits.end(); itM++)
					{
						if ((*itM).GetID() == pLoopUnit->GetID())
						{
							m_CurrentMoveUnits.erase(itM);
							break;
						}
					}
				}
			}
		}
	}

	std::stable_sort(m_CurrentAirUnits.begin(), m_CurrentAirUnits.end());
}
#endif

namespace
{
struct SPUnitVolley
{
	CvUnit* defender;
	int damage;
	std::vector<CvTacticalUnit> units;
	std::vector<CvTacticalCity> cities;
	std::vector<CvPlot*> approaches;
	explicit SPUnitVolley(CvUnit* enemy) : defender(enemy), damage(0) {}
};

SPUnitVolley& SPUnitVolleyFor(std::vector<SPUnitVolley>& volleys, CvUnit* defender)
{
	for(size_t i = 0; i < volleys.size(); ++i)
		if(volleys[i].defender == defender)
			return volleys[i];
	volleys.push_back(SPUnitVolley(defender));
	return volleys.back();
}

// Budget one defender at a time. A different member of a stack is a new
// decision, never extra damage credited to this one.
int SPPlanVolley(CvTacticalAI& ai, CvTacticalTarget& target, CvPlot* plot)
{
	CvPlayer* player = ai.m_pPlayer;
	target.SetSPFocus(IDInfo());
	if(!plot || plot->isCity() || !plot->isVisible(player->getTeam(), false))
	{
		ai.m_CurrentMoveUnits.clear();
		ai.m_CurrentMoveCities.clear();
		return 0;
	}
	std::vector<SPUnitVolley> volleys;
	for(size_t i = 0; i < ai.m_CurrentMoveCities.size(); ++i)
	{
		CvTacticalCity candidate = ai.m_CurrentMoveCities[i];
		CvCity* city = player->getCity(candidate.GetID());
		SPStrike hit = {};
		if(!city || ai.IsCityInQueuedAttack(city) || !SPPreviewStrike(player, plot, NULL, city, true, city->plot(), hit) ||
			!city->canRangeStrikeAt(plot->getX(), plot->getY()))
			continue;
		SPUnitVolley& volley = SPUnitVolleyFor(volleys, hit.defender);
		candidate.SetExpectedTargetDamage(hit.damage);
		volley.cities.push_back(candidate);
		volley.damage += hit.damage;
	}
	for(size_t i = 0; i < ai.m_CurrentMoveUnits.size(); ++i)
	{
		CvTacticalUnit candidate = ai.m_CurrentMoveUnits[i];
		CvUnit* unit = player->getUnit(candidate.GetID());
		if(!unit || unit->isDelayedDeath() || unit->isOutOfAttacks() || !unit->canMove() || ai.IsInQueuedAttack(unit))
			continue;
		const bool ranged = unit->IsCanAttackRanged();
		CvPlot* from = unit->plot();
		if(ranged && !unit->canEverRangeStrikeAt(plot->getX(), plot->getY()))
		{
#if defined(MOD_AI_SMART_V3)
			if(!MOD_AI_SMART_V3 || unit->getDomainType() == DOMAIN_AIR ||
				!ai.GetBestRepositionPlot(UnitHandle(unit), plot, false))
#endif
				continue;
		}
		else if(ranged && !unit->canRangeStrike() &&
			(!unit->canSetUpForRangedAttack(NULL) || unit->getMoves() <= GC.getMOVE_DENOMINATOR() * unit->GetSetUpCostModifier() / 100))
			continue;
		if(!ranged && SPDistance(from, plot) != 1)
		{
			CvUnit* defender = SPStrikeDefender(player, plot, unit, NULL, false);
			if(!defender)
				continue;
			SPUnitVolley& volley = SPUnitVolleyFor(volleys, defender);
			from = NULL;
			for(int d = 0; d < NUM_DIRECTION_TYPES; ++d)
			{
				CvPlot* post = plotDirection(plot->getX(), plot->getY(), (DirectionTypes)d);
				if(std::find(volley.approaches.begin(), volley.approaches.end(), post) == volley.approaches.end() &&
					SPApproachOpen(unit, post))
				{
					from = post;
					break;
				}
			}
			if(!from)
				continue;
		}
		SPStrike hit = {};
		if(!SPPreviewStrike(player, plot, unit, NULL, ranged, from, hit))
			continue;
#if defined(MOD_AI_SMART_V3)
		if(MOD_AI_SMART_V3 && ranged && SPDistance(from, plot) > unit->GetRange())
			hit.damage /= 2;
#endif
		SPUnitVolley& volley = SPUnitVolleyFor(volleys, hit.defender);
		if(from != unit->plot())
			volley.approaches.push_back(from);
		candidate.SetExpectedTargetDamage(hit.damage);
		candidate.SetExpectedSelfDamage(hit.loss);
		volley.units.push_back(candidate);
		volley.damage += hit.damage;
	}

	SPUnitVolley* best = NULL;
	for(size_t i = 0; i < volleys.size(); ++i)
	{
		SPUnitVolley& v = volleys[i];
		if(v.damage > 0 && (!best || (long long)v.damage * best->defender->GetCurrHitPoints() >
			(long long)best->damage * v.defender->GetCurrHitPoints()))
			best = &v;
	}
	ai.m_CurrentMoveUnits.clear();
	ai.m_CurrentMoveCities.clear();
	if(!best)
		return 0;
	ai.m_CurrentMoveUnits.swap(best->units);
	ai.m_CurrentMoveCities.swap(best->cities);
	target.SetSPFocus(best->defender->GetIDInfo());
	target.SetAuxIntData(best->defender->GetCurrHitPoints());
	return best->damage;
}
}

/// Estimates the damage we can apply to a target
int CvTacticalAI::ComputeTotalExpectedDamage(CvTacticalTarget* pTarget, CvPlot* pTargetPlot)
{
	if(UseSPTactics(m_pPlayer) && SPUnitTarget(*pTarget))
		return SPPlanVolley(*this, *pTarget, pTargetPlot);

	int rtnValue = 0;
	int iExpectedDamage;
	int iExpectedSelfDamage;

	const bool spSiege = pTarget->GetTargetType() == AI_TACTICAL_TARGET_CITY && UseSPTactics(m_pPlayer);
	if(spSiege && !IsSPEnemyCity(m_pPlayer, *pTarget, pTargetPlot))
		return 0;
	const bool captureOnly = spSiege && pTarget->GetAuxIntData() <= 1;
	const int capturer = spSiege ? ChooseSPCapturer(m_pPlayer, pTargetPlot, m_CurrentMoveUnits) : -1;
	// Loop through all units who can reach the target
	for(unsigned int iI = 0; iI < m_CurrentMoveUnits.size(); iI++)
	{
		UnitHandle pAttacker = m_pPlayer->getUnit(m_CurrentMoveUnits[iI].GetID());
		if(SP_SMART_WAR_AI_ON && (!pAttacker || pAttacker->isDelayedDeath()))
			continue;
#if defined(MOD_AI_SMART_V3)
		// If the unit is out of initial range, may not reach successfully to target (we still not know), so value is halved.
		int farAwayUnitDivisor = MOD_AI_SMART_V3 ? ((plotDistance(pAttacker->getX(), pAttacker->getY(), pTargetPlot->getX(), pTargetPlot->getY()) > pAttacker-> GetRange()) ? 2 : 1) : 1;
#endif

		// Is target a unit?
		switch(pTarget->GetTargetType())
		{
		case AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT:
		case AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT:
		case AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT:
		{
			UnitHandle pDefender = pTargetPlot->getVisibleEnemyDefender(m_pPlayer->GetID());
			if(pDefender)
			{
				if(pAttacker->IsCanAttackRanged())
				{
#if defined(MOD_AI_SMART_V3)
					iExpectedDamage = pAttacker->GetRangeCombatDamage(pDefender.pointer(), NULL, false) / farAwayUnitDivisor;
#else
					iExpectedDamage = pAttacker->GetRangeCombatDamage(pDefender.pointer(), NULL, false);
#endif
					iExpectedSelfDamage = 0;
				}
				else
				{
					int iAttackerStrength = pAttacker->GetMaxAttackStrength(NULL, pTargetPlot, NULL);
					int iDefenderStrength = pDefender->GetMaxDefenseStrength(pTargetPlot, pAttacker.pointer());
					UnitHandle pFireSupportUnit = CvUnitCombat::GetFireSupportUnit(pDefender->getOwner(), pTargetPlot->getX(), pTargetPlot->getY(), pAttacker->getX(), pAttacker->getY());
					int iDefenderFireSupportCombatDamage = 0;
					if(pFireSupportUnit)
					{
						iDefenderFireSupportCombatDamage = pFireSupportUnit->GetRangeCombatDamage(pAttacker.pointer(), NULL, false);
					}
					iExpectedDamage = pAttacker->getCombatDamage(iAttackerStrength, iDefenderStrength, pAttacker->getDamage() + iDefenderFireSupportCombatDamage, /*bIncludeRand*/ false, /*bAttackerIsCity*/ false, /*bDefenderIsCity*/ false);
					iExpectedSelfDamage = pDefender->getCombatDamage(iDefenderStrength, iAttackerStrength, pDefender->getDamage(), /*bIncludeRand*/ false, /*bAttackerIsCity*/ false, /*bDefenderIsCity*/ false);
				}
				m_CurrentMoveUnits[iI].SetExpectedTargetDamage(iExpectedDamage);
				m_CurrentMoveUnits[iI].SetExpectedSelfDamage(iExpectedSelfDamage);
				rtnValue += iExpectedDamage;
			}
		}
		break;

		case AI_TACTICAL_TARGET_CITY:
		{
			CvCity* pCity = pTargetPlot->getPlotCity();
			if(pCity != NULL)
			{
				const bool useRanged = pAttacker->IsCanAttackRanged() && (spSiege ? (!captureOnly && pAttacker->GetID() != capturer) :
					pAttacker->GetMaxRangedCombatStrength(NULL, NULL, true, true) > pAttacker->GetMaxAttackStrength(NULL, pTargetPlot, NULL));
				if(useRanged)
				{
#if defined(MOD_AI_SMART_V3)
					iExpectedDamage = pAttacker->GetRangeCombatDamage(NULL, pCity, false) / farAwayUnitDivisor;
#else
					iExpectedDamage = pAttacker->GetRangeCombatDamage(NULL, pCity, false);
#endif
					iExpectedSelfDamage = 0;
				}
				else
				{
					int iAttackerStrength = pAttacker->GetMaxAttackStrength(NULL, pTargetPlot, NULL);
					int iDefenderStrength = pCity->getStrengthValue();
					iExpectedDamage = EstimateCityAssaultDamage(pAttacker.pointer(), pTargetPlot, iAttackerStrength);
					iExpectedSelfDamage = pAttacker->getCombatDamage(iDefenderStrength, iAttackerStrength, pCity->getDamage(), /*bIncludeRand*/ false, /*bAttackerIsCity*/ true, /*bDefenderIsCity*/ false);
				}
				m_CurrentMoveUnits[iI].SetExpectedTargetDamage(iExpectedDamage);
				m_CurrentMoveUnits[iI].SetExpectedSelfDamage(iExpectedSelfDamage);
				rtnValue += iExpectedDamage;
			}
		}
		break;
		}
	}

	return rtnValue;
}

/// Estimates the bombard damage we can apply to a target
int CvTacticalAI::ComputeTotalExpectedBombardDamage(UnitHandle pTarget)
{
	int rtnValue = 0;
	int iExpectedDamage;

	// Now loop through all the cities that can bombard it
	for(unsigned int iI = 0; iI < m_CurrentMoveCities.size(); iI++)
	{
		CvCity* pAttackingCity = m_pPlayer->getCity(m_CurrentMoveCities[iI].GetID());
		iExpectedDamage = pAttackingCity->rangeCombatDamage(pTarget.pointer(), NULL, false);
		m_CurrentMoveCities[iI].SetExpectedTargetDamage(iExpectedDamage);
		rtnValue += iExpectedDamage;
	}

	return rtnValue;
}

bool CvTacticalAI::IsExpectedToDamageWithRangedAttack(UnitHandle pAttacker, CvPlot* pTargetPlot)
{
	int iExpectedDamage = 0;

	if(pTargetPlot->isCity())
	{
		CvCity* pCity = pTargetPlot->getPlotCity();
		iExpectedDamage = pAttacker->GetRangeCombatDamage(NULL, pCity, /*bIncludeRand*/ false);
	}
	else
	{
		UnitHandle pDefender;
		if(UseSPTactics(m_pPlayer))
			pDefender = SPStrikeDefender(m_pPlayer, pTargetPlot, pAttacker.pointer(), NULL, true);
		else
			pDefender = pTargetPlot->getBestDefender(NO_PLAYER, m_pPlayer->GetID());
		if(pDefender)
		{
			iExpectedDamage = UseSPTactics(m_pPlayer) && pAttacker->getDomainType() == DOMAIN_AIR ?
				pAttacker->GetAirCombatDamage(pDefender.pointer(), NULL, false) :
				pAttacker->GetRangeCombatDamage(pDefender.pointer(), NULL, false);
		}
	}

	return iExpectedDamage > 0;
}


/// Move up to our target avoiding our own units if possible
bool CvTacticalAI::MoveToEmptySpaceNearTarget(UnitHandle pUnit, CvPlot* pTarget, bool bLand)
{
#if defined(MOD_AI_SMART_V3)
	if (MOD_AI_SMART_V3 && pUnit->IsCanAttackRanged() && (pUnit->GetRange() > 1))
	{
		return MoveToEmptySpaceTwoFromTarget(pUnit, pTarget, bLand);
	}

	if (MOD_AI_SMART_V3 && plotDistance(pUnit->getX(), pUnit->getY(), pTarget->getX(), pTarget->getY()) == 1 && pUnit->plot()->isWater() != bLand)
	{
		return true;
	}
#endif

#if defined(MOD_AI_SMART_V3)
	CvWeightedVector<CvPlot*> pPossiblePlots;
	int iTurnsNeeded;
#endif
	CvPlot* pLoopPlot;

	// Look at spaces adjacent to target
	for(int iI = 0; iI < NUM_DIRECTION_TYPES; iI++)
	{
		pLoopPlot = plotDirection(pTarget->getX(), pTarget->getY(), ((DirectionTypes)iI));
		if(pLoopPlot != NULL && pLoopPlot->isWater() != bLand)
		{
			// Must be currently empty of friendly combat units
			if(!pLoopPlot->getBestDefender(m_pPlayer->GetID()))
			{
				// Enemies too
				if(!pLoopPlot->getBestDefender(NO_PLAYER, m_pPlayer->GetID()))
				{
					// And if it is a city, make sure we are friends with them, else we will automatically attack
					if(pLoopPlot->getPlotCity() == NULL || pLoopPlot->isFriendlyCity(*pUnit, false))
					{
						// Find a path to this space
#if defined(MOD_AI_SMART_V3)
						iTurnsNeeded = MAX_INT;
						bool bPathFound = MOD_AI_SMART_V3 ? pUnit->GeneratePath(pLoopPlot, MOVE_UNITS_IGNORE_DANGER, false, &iTurnsNeeded) : pUnit->GeneratePath(pLoopPlot);
						if(bPathFound)
#else
						if(pUnit->GeneratePath(pLoopPlot))
#endif
						{
							// Go ahead with mission
#if defined(MOD_AI_SMART_V3)
							if (MOD_AI_SMART_V3)
							{
								pPossiblePlots.push_back(pLoopPlot, iTurnsNeeded);
							}
							else
							{
#endif
								bool bMoveWasSafe;
								MoveToUsingSafeEmbark(pUnit, pLoopPlot, bMoveWasSafe);
								return true;
#if defined(MOD_AI_SMART_V3)
							}
#endif
						}
					}
				}
			}
		}
	}
	
#if defined(MOD_AI_SMART_V3)
	if (MOD_AI_SMART_V3 && pPossiblePlots.size() > 0)
	{
		iTurnsNeeded = pPossiblePlots.GetWeight(0);
		pPossiblePlots.SortItems();
		pLoopPlot = pPossiblePlots.GetElement(0);
		for (int iI = 1; iI < pPossiblePlots.size(); iI++)
		{
			if (pPossiblePlots.GetWeight(iI) == iTurnsNeeded)
			{
				if (m_pPlayer->GetPlotDanger(*pLoopPlot) > m_pPlayer->GetPlotDanger(*pPossiblePlots.GetElement(iI)))
				{
					pLoopPlot = pPossiblePlots.GetElement(iI);
				}
			}
			else
				break;
		}

		// Go ahead with mission
		bool bMoveWasSafe;
		MoveToUsingSafeEmbark(pUnit, pLoopPlot, bMoveWasSafe);
		return true;
	}
#endif

	return false;
}

/// Move up to our target (this time within 2 spaces) avoiding our own units if possible
bool CvTacticalAI::MoveToEmptySpaceTwoFromTarget(UnitHandle pUnit, CvPlot* pTarget, bool bLand)
{
#if defined(MOD_AI_SMART_V3)
	if (MOD_AI_SMART_V3 && plotDistance(pUnit->getX(), pUnit->getY(), pTarget->getX(), pTarget->getY()) == 2 && pUnit->plot()->isWater() != bLand)
	{
		return true;
	}
#endif

#if defined(MOD_AI_SMART_V3)
	CvWeightedVector<CvPlot*> pPossiblePlots;
	int iTurnsNeeded;
#endif
	CvPlot* pLoopPlot;

	// Look at spaces adjacent to target
#if defined(MOD_GLOBAL_CITY_WORKING)
	for(int iI = 0; iI < AVG_CITY_PLOTS; iI++)
#else
	for(int iI = 0; iI < NUM_CITY_PLOTS; iI++)
#endif
	{
		pLoopPlot = plotCity(pTarget->getX(), pTarget->getY(), iI);
		if(pLoopPlot != NULL && pLoopPlot->isWater() != bLand && plotDistance(pLoopPlot->getX(), pLoopPlot->getY(), pTarget->getX(), pTarget->getY() == 2))
		{
			// Must be currently empty of friendly combat units
			if(!pLoopPlot->getBestDefender(m_pPlayer->GetID()))
			{
				// Enemies too
				if(!pLoopPlot->getBestDefender(NO_PLAYER, m_pPlayer->GetID()))
				{
					// And if it is a city, make sure we are friends with them, else we will automatically attack
					if(pLoopPlot->getPlotCity() == NULL || pLoopPlot->isFriendlyCity(*pUnit, false))
					{
						// Find a path to this space
#if defined(MOD_AI_SMART_V3)
						iTurnsNeeded = MAX_INT;
						bool bFoundPlot = MOD_AI_SMART_V3 ? pUnit->GeneratePath(pLoopPlot, MOVE_UNITS_IGNORE_DANGER, false, &iTurnsNeeded) : pUnit->GeneratePath(pLoopPlot);
						if (bFoundPlot)
#else
						if(pUnit->GeneratePath(pLoopPlot))
#endif
						{
							// Go ahead with mission
#if defined(MOD_AI_SMART_V3)
							if (MOD_AI_SMART_V3)
							{
								pPossiblePlots.push_back(pLoopPlot, iTurnsNeeded);
							}
							else
							{
#endif
								bool bMoveWasSafe;
								MoveToUsingSafeEmbark(pUnit, pLoopPlot, bMoveWasSafe);
								return true;
#if defined(MOD_AI_SMART_V3)
							}
#endif
						}
					}
				}
			}
		}
	}
	
#if defined(MOD_AI_SMART_V3)
	if (MOD_AI_SMART_V3 && pPossiblePlots.size() > 0)
	{
		iTurnsNeeded = pPossiblePlots.GetWeight(0);
		pPossiblePlots.SortItems();
		pLoopPlot = pPossiblePlots.GetElement(0);
		for (int iI = 1; iI < pPossiblePlots.size(); iI++)
		{
			if (pPossiblePlots.GetWeight(iI) == iTurnsNeeded)
			{
				if (m_pPlayer->GetPlotDanger(*pLoopPlot) > m_pPlayer->GetPlotDanger(*pPossiblePlots.GetElement(iI)))
				{
					pLoopPlot = pPossiblePlots.GetElement(iI);
				}
			}
			else
				break;
		}

		// Go ahead with mission
		bool bMoveWasSafe;
		MoveToUsingSafeEmbark(pUnit, pLoopPlot, bMoveWasSafe);
		return true;
	}
#endif

	return false;
}

/// Low-level wrapper on CvUnit::PushMission() for move to missions that avoids embarking if dangerous. Returns true if any move made
bool CvTacticalAI::MoveToUsingSafeEmbark(UnitHandle pUnit, CvPlot* pTargetPlot, bool &bMoveWasSafe)
{
	bMoveWasSafe = true;

	// Move right away if not a land unit
	if (pUnit->getDomainType() != DOMAIN_LAND)
	{
		pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), pTargetPlot->getX(), pTargetPlot->getY());
		return true;
	}

	// A siege over land does not take a short cut over water
	const CvArmyAI* pArmy = (pUnit->getArmyID() != FFreeList::INVALID_INDEX) ? m_pPlayer->getArmyAI(pUnit->getArmyID()) : NULL;
	const CvAIOperation* pOperation = (pArmy != NULL) ? m_pPlayer->getAIOperation(pArmy->GetOperationID()) : NULL;
	if(pOperation != NULL && pOperation->IsSiegeOnFoot() && !pUnit->isEmbarked() && pUnit->GeneratePath(pTargetPlot, CvUnit::MOVEFLAG_STAY_ON_LAND))
	{
		pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), pTargetPlot->getX(), pTargetPlot->getY(), CvUnit::MOVEFLAG_STAY_ON_LAND);
		return true;
	}

	// If a land unit, get path to target
	if(!pUnit->GeneratePath(pTargetPlot))
	{
		// No path this may happen if a unit has moved up and blocked our path to our target plot
		// If calling routine is moving a bunch of units like this it should retry these units
		bMoveWasSafe = false;
		return false;
	}

	else
	{
		CvPlot *pMovePlot = pUnit->GetPathEndTurnPlot();
		
		// On land?  If so go ahead and move there
		if (!pMovePlot->isWater())
		{
			pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), pTargetPlot->getX(), pTargetPlot->getY());
			return true;
		}

		// How dangerous is this plot?
		else
		{
			bool bDangerous = false;

#if defined(MOD_AI_SMART_V3)
			CvPlot* pTacticalPlot = MOD_AI_SMART_V3 ? pMovePlot : pTargetPlot;
			int iPlotIndex = GC.getMap().plotNum(pTacticalPlot->getX(), pTacticalPlot->getY());
#else
			int iPlotIndex = GC.getMap().plotNum(pTargetPlot->getX(), pTargetPlot->getY());
#endif
			CvTacticalAnalysisCell *pCell = m_pMap->GetCell(iPlotIndex);
			if (pCell->IsSubjectToAttack())
			{
				// Enemy naval unit can definitely attack this plot
				bDangerous = true;
			}

			else
			{
#if defined(MOD_AI_SMART_V3)
				if (GC.getGame().GetTacticalAnalysisMap()->IsInEnemyDominatedZone(pTacticalPlot))
#else
				if (GC.getGame().GetTacticalAnalysisMap()->IsInEnemyDominatedZone(pTargetPlot))
#endif
				{
					// Also dangerous in an enemy dominated naval zone
					bDangerous = true;
				}
			}

			// Not dangerous, proceed
			if (!bDangerous)
			{
				pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), pTargetPlot->getX(), pTargetPlot->getY());
				return true;	
			}

			// Dangerous - try to move just on land
			else
			{
				if(!pUnit->GeneratePath(pTargetPlot, CvUnit::MOVEFLAG_STAY_ON_LAND))
				{
					// No land path so just risk move to sea
					pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), pTargetPlot->getX(), pTargetPlot->getY());

					// Hopefully the calling routine might be able to pull escort over to stack with this unit
					bMoveWasSafe = false;
					return true;	
				}
				else
				{
					pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), pTargetPlot->getX(), pTargetPlot->getY(), CvUnit::MOVEFLAG_STAY_ON_LAND);
					return true;	
				}
			}
		}
	}
}

/// Find a multi-turn target for a land barbarian to wander towards
CvPlot* CvTacticalAI::FindBestBarbarianLandMove(UnitHandle pUnit)
{
	CvPlot* pBestMovePlot = FindNearbyTarget(pUnit, m_iLandBarbarianRange);
	
	// move toward trade routes
	if (pBestMovePlot == NULL)
	{
		pBestMovePlot = FindBarbarianGankTradeRouteTarget(pUnit);
	}

	// explore wander
	if(pBestMovePlot == NULL)
	{
		pBestMovePlot = FindBarbarianExploreTarget(pUnit);
	}

	return pBestMovePlot;
}

/// Find a multi-turn target for a land barbarian to wander towards
CvPlot* CvTacticalAI::FindPassiveBarbarianLandMove(UnitHandle pUnit)
{
	CvPlot* pBestMovePlot = NULL;
	int iBestValue;
	int iValue;

	iBestValue = MAX_INT;
	pBestMovePlot = NULL;

	for(unsigned int iI = 0; iI < m_AllTargets.size(); iI++)
	{
		// Is this target a camp?
		if(m_AllTargets[iI].GetTargetType()==AI_TACTICAL_TARGET_BARBARIAN_CAMP)
		{
			iValue = plotDistance(pUnit->getX(), pUnit->getY(), m_AllTargets[iI].GetTargetX(), m_AllTargets[iI].GetTargetY());
			if(iValue < iBestValue)
			{
				iBestValue = iValue;
				pBestMovePlot = GC.getMap().plot(m_AllTargets[iI].GetTargetX(), m_AllTargets[iI].GetTargetY());
			}
		}
	}

	if(pBestMovePlot == NULL)
	{
		pBestMovePlot = FindBarbarianExploreTarget(pUnit);
	}

	return pBestMovePlot;
}

/// Find a multi-turn target for a sea barbarian to wander towards
CvPlot* CvTacticalAI::FindBestBarbarianSeaMove(UnitHandle pUnit)
{
	CvPlot* pBestMovePlot = NULL;
	int iBestValue;
	int iValue;
	CvPlot* pPlot;
	CvTacticalTarget* pTarget;
	int iMovementRate;

	iMovementRate = pUnit->baseMoves();
	iBestValue = MAX_INT;
	pBestMovePlot = NULL;

	// Loop through all unit targets to find the closest
	pTarget = GetFirstUnitTarget();
	while(pTarget != NULL)
	{
		// Is this unit nearby enough?
		if(plotDistance(pUnit->getX(), pUnit->getY(), pTarget->GetTargetX(), pTarget->GetTargetY()) < m_iSeaBarbarianRange)
		{
			pPlot = GC.getMap().plot(pTarget->GetTargetX(), pTarget->GetTargetY());
#if defined(MOD_BUGFIX_MINOR)
			if(pPlot && pUnit->getArea() == pPlot->getArea())
#else
			if(pUnit->getArea() == pPlot->getArea())
#endif
			{
				iValue = TurnsToReachTarget(pUnit, pPlot, true /*bReusePaths*/);
				if(iValue < iBestValue)
				{
					iBestValue = iValue;
					pBestMovePlot = pPlot;
				}
			}
		}
		pTarget = GetNextUnitTarget();
	}

	// move toward trade routes
	if (pBestMovePlot == NULL)
	{
		pBestMovePlot = FindBarbarianGankTradeRouteTarget(pUnit);
	}

	// No units to pick on, so sail to a tile adjacent to the second closest barbarian camp
	if(pBestMovePlot == NULL)
	{
		CvPlot* pNearestCamp = NULL;
		int iBestCampDistance = MAX_INT;

		// Start by finding the very nearest camp
		pTarget = GetFirstZoneTarget(AI_TACTICAL_TARGET_BARBARIAN_CAMP);
		while(pTarget != NULL)
		{
			int iDistance = plotDistance(pUnit->getX(), pUnit->getY(), pTarget->GetTargetX(), pTarget->GetTargetY());
			if(iDistance < iBestCampDistance)
			{
				pNearestCamp = GC.getMap().plot(pTarget->GetTargetX(), pTarget->GetTargetY());
				iBestCampDistance = iDistance;
			}
			pTarget = GetNextZoneTarget();
		}

		// The obvious way to do this next part is to plot moves to each naval tile adjacent to each camp ...
		// starting with the first camp and then proceeding to the final one.  But our optimization (to drop out
		// targets that are further from the closest we've found so far) might in worst case not help at all if we
		// check the closest camp last.  So instead we'll loop by DIRECTIONS first which should mean we pick up some plot
		// from a close camp early (and the optimization will help)
		for(int jJ = 0; jJ < NUM_DIRECTION_TYPES; jJ++)
		{
			pTarget = GetFirstZoneTarget(AI_TACTICAL_TARGET_BARBARIAN_CAMP);
			while(pTarget != NULL)
			{
				CvPlot* pCamp = GC.getMap().plot(pTarget->GetTargetX(), pTarget->GetTargetY());
				if(pCamp != pNearestCamp)
				{
					pPlot = plotDirection(pCamp->getX(), pCamp->getY(), ((DirectionTypes)jJ));
					if(pPlot && pPlot->isWater())
					{
						int iDistance = plotDistance(pUnit->getX(), pUnit->getY(), pPlot->getX(), pPlot->getY());

						// Optimization
						if(iDistance < iMovementRate * iBestValue && iDistance < (m_iSeaBarbarianRange * 3))
						{
							iValue = TurnsToReachTarget(pUnit, pPlot, true /*bReusePaths*/);
							if(iValue < iBestValue)
							{
								iBestValue = iValue;
								pBestMovePlot = pPlot;
							}
						}
					}
				}
				pTarget = GetNextZoneTarget();
			}
		}
	}

	// No obvious target, let's scan nearby tiles for the best choice, borrowing some of the code from the explore AI
	if(pBestMovePlot == NULL)
	{
		// Now looking for BEST score
		iBestValue = 0;
		int iMovementRange = pUnit->movesLeft() / GC.getMOVE_DENOMINATOR();
		for(int iX = -iMovementRange; iX <= iMovementRange; iX++)
		{
			for(int iY = -iMovementRange; iY <= iMovementRange; iY++)
			{
				CvPlot* pConsiderPlot = plotXYWithRangeCheck(pUnit->getX(), pUnit->getY(), iX, iY, iMovementRange);
				if(!pConsiderPlot)
				{
					continue;
				}

				if(pUnit->atPlot(*pConsiderPlot))
				{
					continue;
				}

				if(!pConsiderPlot->isRevealed(pUnit->getTeam()))
				{
					continue;
				}

				if(pConsiderPlot->area() != pUnit->area())
				{
					continue;
				}

				if(!CanReachInXTurns(pUnit, pConsiderPlot, 1))
				{
					continue;
				}

				// Value them based on their explore value
				DomainTypes eDomain = pUnit->getDomainType();
				iValue = CvEconomicAI::ScoreExplorePlot(pConsiderPlot, pUnit->getTeam(), pUnit->getUnitInfo().GetBaseSightRange(), eDomain);

				// Add special value for being near enemy lands
				if(pConsiderPlot->isAdjacentOwned())
				{
					iValue += 100;
				}
				else if(pConsiderPlot->isOwned())
				{
					iValue += 200;
				}

				// If still have no value, score equal to distance from my current plot
				if(iValue == 0)
				{
					iValue = plotDistance(pUnit->getX(), pUnit->getY(), pConsiderPlot->getX(), pConsiderPlot->getY());
				}

				if(iValue > iBestValue)
				{
					pBestMovePlot = pConsiderPlot;
					iBestValue = iValue;
				}
			}
		}
	}

	return pBestMovePlot;
}

/// Scan nearby tiles for the best choice, borrowing code from the explore AI
CvPlot* CvTacticalAI::FindBarbarianExploreTarget(UnitHandle pUnit)
{
	CvPlot* pBestMovePlot = NULL;
	int iBestValue;
	int iValue;

	// Now looking for BEST score
	iBestValue = 0;
	int iMovementRange = pUnit->movesLeft() / GC.getMOVE_DENOMINATOR();
	for(int iX = -iMovementRange; iX <= iMovementRange; iX++)
	{
		for(int iY = -iMovementRange; iY <= iMovementRange; iY++)
		{
			CvPlot* pPlot = plotXYWithRangeCheck(pUnit->getX(), pUnit->getY(), iX, iY, iMovementRange);
			if(!pPlot)
			{
				continue;
			}

			if(pUnit->atPlot(*pPlot))
			{
				continue;
			}

			if(!pPlot->isRevealed(pUnit->getTeam()))
			{
				continue;
			}

			if(pPlot->area() != pUnit->area())
			{
				continue;
			}

			if(!CanReachInXTurns(pUnit, pPlot, 1))
			{
				continue;
			}

			// Value them based on their explore value
			DomainTypes eDomain = pUnit->getDomainType();
			iValue = CvEconomicAI::ScoreExplorePlot(pPlot, pUnit->getTeam(), pUnit->getUnitInfo().GetBaseSightRange(), eDomain);

			// Add special value for popping up on hills or near enemy lands
			if(pPlot->isAdjacentOwned())
			{
				iValue += 100;
			}
			else if(pPlot->isOwned())
			{
				iValue += 200;
			}

			// If still have no value, score equal to distance from my current plot
			if(iValue == 0)
			{
				iValue = plotDistance(pUnit->getX(), pUnit->getY(), pPlot->getX(), pPlot->getY());
			}

			if(iValue > iBestValue)
			{
				pBestMovePlot = pPlot;
				iBestValue = iValue;
			}
		}
	}
	return pBestMovePlot;
}

/// Scan nearby tiles for a trade route to sit and gank from
CvPlot* CvTacticalAI::FindBarbarianGankTradeRouteTarget(UnitHandle pUnit)
{
	CvPlot* pBestMovePlot = NULL;
	int iBestValue;
	int iValue;

	// Now looking for BEST score
	iBestValue = 0;
	int iMovementRange = pUnit->movesLeft() / GC.getMOVE_DENOMINATOR();
	for(int iX = -iMovementRange; iX <= iMovementRange; iX++)
	{
		for(int iY = -iMovementRange; iY <= iMovementRange; iY++)
		{
			CvPlot* pPlot = plotXYWithRangeCheck(pUnit->getX(), pUnit->getY(), iX, iY, iMovementRange);
			if(!pPlot)
			{
				continue;
			}

			if(pUnit->atPlot(*pPlot))
			{
				continue;
			}

			if(!pPlot->isRevealed(pUnit->getTeam()))
			{
				continue;
			}

			if(pPlot->area() != pUnit->area())
			{
				continue;
			}

			if(!CanReachInXTurns(pUnit, pPlot, 1))
			{
				continue;
			}

			iValue = GC.getGame().GetGameTrade()->GetNumTradeRoutesInPlot(pPlot);

			if(iValue > iBestValue)
			{
				pBestMovePlot = pPlot;
				iBestValue = iValue;
			}
		}
	}
	return pBestMovePlot;
}


/// Find a multi-turn target for a land unit to wander towards
CvPlot* CvTacticalAI::FindNearbyTarget(UnitHandle pUnit, int iRange, AITacticalTargetType eType, CvUnit* pNoLikeUnit)
{
	CvPlot* pBestMovePlot = NULL;
	int iBestValue;
	int iValue;
	CvPlot* pPlot;

	iBestValue = MAX_INT;
	pBestMovePlot = NULL;

	// Loop through all appropriate targets to find the closest
	for(unsigned int iI = 0; iI < m_ZoneTargets.size(); iI++)
	{
		// Is the target of an appropriate type?
		bool bTypeMatch = false;
		if(eType == AI_TACTICAL_TARGET_NONE)
		{
			if(m_ZoneTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT ||
			        m_ZoneTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_MEDIUM_PRIORITY_UNIT ||
			        m_ZoneTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT ||
			        m_ZoneTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_CITY ||
			        m_ZoneTargets[iI].GetTargetType() == AI_TACTICAL_TARGET_IMPROVEMENT)
			{
				bTypeMatch = true;
			}
		}
		else if(m_ZoneTargets[iI].GetTargetType() ==  eType)
		{
			bTypeMatch = true;
		}

		// Is this unit near enough?
		if(bTypeMatch)
		{
			pPlot = GC.getMap().plot(m_ZoneTargets[iI].GetTargetX(), m_ZoneTargets[iI].GetTargetY());
			int iDistance = plotDistance(pUnit->getX(), pUnit->getY(), m_ZoneTargets[iI].GetTargetX(), m_ZoneTargets[iI].GetTargetY());
			if(iDistance == 0)
			{
				return pPlot;
			}
			else if(iDistance < iRange)
			{
				if(pUnit->getArea() == pPlot->getArea())
				{
					if(!pNoLikeUnit || pPlot->getNumFriendlyUnitsOfType(pNoLikeUnit) == 0)
					{
						iValue = TurnsToReachTarget(pUnit, pPlot, true /*bReusePaths*/);
						if(iValue < iBestValue)
						{
							pBestMovePlot = pPlot;
							iBestValue = iValue;
						}
					}
				}
			}
		}
	}

	return pBestMovePlot;
}


/// Am I within range of an enemy?
bool CvTacticalAI::NearVisibleEnemy(UnitHandle pUnit, int iRange)
{
	UnitHandle pLoopUnit;
	CvCity* pLoopCity = NULL;
	int iLoop;

	// Loop through enemies
	for(int iI = 0; iI < MAX_PLAYERS; iI++)
	{
		CvPlayerAI& kPlayer = GET_PLAYER((PlayerTypes)iI);
		if(kPlayer.isAlive() && atWar(kPlayer.getTeam(), m_pPlayer->getTeam()))
		{
			// Loop through their units
			for(pLoopUnit = kPlayer.firstUnit(&iLoop); pLoopUnit; pLoopUnit = kPlayer.nextUnit(&iLoop))
			{
				// Make sure this tile is visible to us
				if(pLoopUnit->plot()->isVisible(m_pPlayer->getTeam()))
				{
					// Check distance
					if(plotDistance(pLoopUnit->getX(), pLoopUnit->getY(), pUnit->getX(), pUnit->getY()) <= iRange)
					{
						return true;
					}
				}
			}

			// Loop through their cities
			for(pLoopCity = kPlayer.firstCity(&iLoop); pLoopCity != NULL; pLoopCity = kPlayer.nextCity(&iLoop))
			{
				// Make sure this tile is visible to us
				if(pLoopCity->plot()->isVisible(m_pPlayer->getTeam()))
				{
					// Check distance
					if(plotDistance(pLoopCity->getX(), pLoopCity->getY(), pUnit->getX(), pUnit->getY()) <= iRange)
					{
						return true;
					}
				}
			}
		}
	}
	return false;
}

// BLOCKING POSITION FUNCTIONS

/// Do I have available friendly units that can stop this hex from being attacked?
bool CvTacticalAI::CanCoverFromEnemy(CvPlot* pPlot, int& iNumUnitsRequiredToCover, int iAttackingUnitID)
{
	CvPlot* pLoopPlot;
	int iPlotIndex;

	iNumUnitsRequiredToCover = 0;

	// Can't melee attack at sea so those hexes are always covered
	if(pPlot->isWater())
	{
		return true;
	}

	// Find all the hexes we need to cover
	for(int iI = 0; iI < NUM_DIRECTION_TYPES; iI++)
	{
		pLoopPlot = plotDirection(pPlot->getX(), pPlot->getY(), ((DirectionTypes)iI));

		// Don't need to cover a water hex
		if(pLoopPlot != NULL && !pLoopPlot->isWater())
		{
			iPlotIndex = GC.getMap().plotNum(pLoopPlot->getX(), pLoopPlot->getY());
			if(m_pMap->GetCell(iPlotIndex)->IsEnemyCanMovePast() && !m_pMap->GetCell(iPlotIndex)->IsFriendlyTurnEndTile())
			{
				iNumUnitsRequiredToCover++;
			}
		}
	}

	if(iNumUnitsRequiredToCover == 0)
	{
		m_ChosenBlocks.clear();
		return true;
	}
	else
	{
		if(iNumUnitsRequiredToCover > (int)m_CurrentTurnUnits.size())
		{
			return false;
		}

		// A melee guard at the firing position should not be sent off to
		// an adjacent blocking position while the gun moves in.
		int guardID = -1;
		if(UseSPTactics(m_pPlayer) && SPCanShareGunPost(m_pPlayer->getUnit(iAttackingUnitID), pPlot))
			guardID = pPlot->getBestDefender(m_pPlayer->GetID())->GetID();
		m_PotentialBlocks.clear();
		for(int iI = 0; iI < NUM_DIRECTION_TYPES; iI++)
		{
			pLoopPlot = plotDirection(pPlot->getX(), pPlot->getY(), ((DirectionTypes)iI));
			if(pLoopPlot != NULL && !pLoopPlot->isWater())
			{
				iPlotIndex = GC.getMap().plotNum(pLoopPlot->getX(), pLoopPlot->getY());
				if(m_pMap->GetCell(iPlotIndex)->IsEnemyCanMovePast() && !m_pMap->GetCell(iPlotIndex)->IsFriendlyTurnEndTile())
				{
					if(!FindClosestUnit(pLoopPlot, 1, false/*bMustHaveHalfHP*/, false /*bMustBeRangedUnit*/, 2 /*iRangeRequired*/, false /*bNeedsIgnoreLOS*/, true /*bMustBeMeleeUnit*/))
					{
						return false;
					}
					else
					{
						// Each plot's choice count is the stride used by ChooseRemainingAssignments.
						const size_t first = m_PotentialBlocks.size();
						for(size_t iJ = 0; iJ < m_CurrentMoveUnits.size(); ++iJ)
						{
							const int id = m_CurrentMoveUnits[iJ].GetID();
							if(id == iAttackingUnitID || id == guardID)
								continue;
							CvBlockingUnit block;
							block.SetUnitID(id);
							block.SetPlot(pLoopPlot);
							block.SetDistanceToTarget(m_CurrentMoveUnits[iJ].GetMovesToTarget());
							m_PotentialBlocks.push_back(block);
						}
						const int choices = (int)(m_PotentialBlocks.size() - first);
						if(!choices)
							return false;
						for(size_t iJ = first; iJ < m_PotentialBlocks.size(); ++iJ)
							m_PotentialBlocks[iJ].SetNumChoices(choices);
					}
				}
			}
		}
	}

	// Now select exact covering units, making sure we didn't over commit a unit to covering more than one hex
	return AssignCoveringUnits(iNumUnitsRequiredToCover);
}

/// Uses information from m_PotentialBlocks to make final assignments to block a hex (returns false if not possible)
bool CvTacticalAI::AssignCoveringUnits(int iNumUnitsRequiredToCover)
{
	bool bChoseOne = true;

	m_TemporaryBlocks.clear();
	m_ChosenBlocks.clear();

	while(bChoseOne)
	{
		bChoseOne = false;
		m_NewlyChosen.clear();

		// Loop through potential blocks looking for assignments we MUST make (only one possibility)
		for(unsigned int iI = 0; iI < m_PotentialBlocks.size(); iI++)
		{
			CvBlockingUnit temp = m_PotentialBlocks[iI];

			if(temp.GetNumChoices() == 1)
			{
				m_NewlyChosen.push_back(temp);
				bChoseOne = true;
			}
		}

		if(bChoseOne)
		{
			// Do we have the same unit in m_NewlyChosen twice?
			if(HaveDuplicateUnit())
			{
				return false;   // Not going to work
			}
			else
			{
				// Copy to final list
				for(unsigned int jJ = 0; jJ < m_NewlyChosen.size(); jJ++)
				{
					m_ChosenBlocks.push_back(m_NewlyChosen[jJ]);
				}

				RemoveChosenUnits();

				// Do we have enough units left to cover everything?
				if(NumUniqueUnitsLeft() < (iNumUnitsRequiredToCover - (int)m_ChosenBlocks.size()))
				{
					return false;
				}
			}
		}
	}

	return ChooseRemainingAssignments(iNumUnitsRequiredToCover, iNumUnitsRequiredToCover);
}

/// Uses information from m_PotentialBlocks to make final assignments to put flanking unit around a target
bool CvTacticalAI::AssignFlankingUnits(int iNumUnitsRequiredToFlank)
{
	m_TemporaryBlocks.clear();
	m_ChosenBlocks.clear();

	return ChooseRemainingAssignments(iNumUnitsRequiredToFlank, 2/*iNumUnitsAcceptable*/);
}

/// Uses information from m_PotentialBlocks to make final assignments to put deploying unit on target
bool CvTacticalAI::AssignDeployingUnits(int iNumUnitsRequiredToDeploy)
{
	bool bChoseOne = true;
	bool bRtnValue = true;

	m_TemporaryBlocks.clear();
	m_ChosenBlocks.clear();

	// Loop through potential blocks looking for assignments we MUST make (only one possibility)
	while(bChoseOne)
	{
		bChoseOne = false;
		m_NewlyChosen.clear();

		for(unsigned int iI = 0; iI < m_PotentialBlocks.size(); iI++)
		{
			if(m_PotentialBlocks[iI].GetNumChoices() == 1)
			{
				m_NewlyChosen.push_back(m_PotentialBlocks[iI]);
				bChoseOne = true;
			}
		}

		if(bChoseOne)
		{
			// Do we have the same unit in m_NewlyChosen twice?
			if(HaveDuplicateUnit())
			{
				return false;   // Not going to work
			}
			else
			{
				// Copy to final list
				for(unsigned int jJ = 0; jJ < m_NewlyChosen.size(); jJ++)
				{
					m_ChosenBlocks.push_back(m_NewlyChosen[jJ]);
				}

				RemoveChosenUnits();

				// Do we have enough units left to cover everything?
				if(NumUniqueUnitsLeft() < (iNumUnitsRequiredToDeploy - (int)m_ChosenBlocks.size()))
				{
					return false;
				}
			}
		}
	}

	// Pick closest unit for highest priority assignment until all processed
	while(m_PotentialBlocks.size() > 0)
	{
		bChoseOne = false;
		m_NewlyChosen.clear();

		m_NewlyChosen.push_back(m_PotentialBlocks[0]);
		m_ChosenBlocks.push_back(m_PotentialBlocks[0]);

		// Don't copy the other entries for this hex so pass in the number of choices here
		RemoveChosenUnits(m_PotentialBlocks[0].GetNumChoices());

		// Do we have enough units left to cover everything?
		if(NumUniqueUnitsLeft() < (iNumUnitsRequiredToDeploy - (int)m_ChosenBlocks.size()))
		{
			// Used to abort here, but better if we get the moves in we can
			bRtnValue = false;
		}
	}

	return bRtnValue;
}

/// Make and log selected movements
void CvTacticalAI::PerformChosenMoves(int iFallbackMoveRange)
{
	// Make moves up into hexes, starting with units already close to their final destination
	std::stable_sort(m_ChosenBlocks.begin(), m_ChosenBlocks.end(), TacticalAIHelpers::CvBlockingUnitDistanceSort);

	// First loop through is for units that have a unit moving into their hex.  They need to leave first!
	for(unsigned int iI = 0; iI < m_ChosenBlocks.size(); iI++)
	{
		CvUnit* pUnit = m_pPlayer->getUnit(m_ChosenBlocks[iI].GetUnitID());
		if(pUnit)
		{
			if(pUnit->plot() != m_ChosenBlocks[iI].GetPlot() && IsInChosenMoves(pUnit->plot()) && m_ChosenBlocks[iI].GetPlot()->getNumFriendlyUnitsOfType(pUnit) == 0)
			{
				bool bMoveWasSafe;
				MoveToUsingSafeEmbark(pUnit, m_ChosenBlocks[iI].GetPlot(), bMoveWasSafe);

				if(GC.getLogging() && GC.getAILogging())
				{
					CvString strMsg;
					strMsg.Format("Deploying %s (to get out of way), To X: %d, To Y: %d, At X: %d, At Y: %d, Distance Before Move: %d",
					              pUnit->getName().GetCString(), m_ChosenBlocks[iI].GetPlot()->getX(), m_ChosenBlocks[iI].GetPlot()->getY(),
					              pUnit->getX(), pUnit->getY(), m_ChosenBlocks[iI].GetDistanceToTarget());
					LogTacticalMessage(strMsg);
				}

				// Use number of choices field to indicate already moved
				m_ChosenBlocks[iI].SetNumChoices(-1);
			}
		}
	}

	// Second loop is for units moving into their chosen spot normally
	for(unsigned int iI = 0; iI < m_ChosenBlocks.size(); iI++)
	{
		CvUnit* pUnit = m_pPlayer->getUnit(m_ChosenBlocks[iI].GetUnitID());
		if(pUnit)
		{
			if(pUnit->plot() == m_ChosenBlocks[iI].GetPlot())
			{
				m_ChosenBlocks[iI].SetNumChoices(-1);
			}
			else
			{
				// Someone we didn't move above?
				if(m_ChosenBlocks[iI].GetNumChoices() != -1)
				{
					CvPlot* pPlotBeforeMove = pUnit->plot();
					bool bMoveWasSafe;
					MoveToUsingSafeEmbark(pUnit, m_ChosenBlocks[iI].GetPlot(), bMoveWasSafe);

					if(GC.getLogging() && GC.getAILogging())
					{
						CvString strMsg;
						strMsg.Format("Deploying %s, To X: %d, To Y: %d, At X: %d, At Y: %d, Distance Before Move: %d",
						              pUnit->getName().GetCString(), m_ChosenBlocks[iI].GetPlot()->getX(), m_ChosenBlocks[iI].GetPlot()->getY(),
						              pUnit->getX(), pUnit->getY(), m_ChosenBlocks[iI].GetDistanceToTarget());
						LogTacticalMessage(strMsg);
					}

					// Use number of choices field to indicate already moved
					if(pPlotBeforeMove != pUnit->plot())
					{
						m_ChosenBlocks[iI].SetNumChoices(-1);
					}
				}
			}
		}
	}

	// Third loop is for units we still haven't been able to move (other units must be blocking their target for this turn)
	if (iFallbackMoveRange > 0)
	{
		for(unsigned int iI = 0; iI < m_ChosenBlocks.size(); iI++)
		{
			CvUnit* pUnit = m_pPlayer->getUnit(m_ChosenBlocks[iI].GetUnitID());
			if(pUnit)
			{
				// Someone we didn't move above?
				if(m_ChosenBlocks[iI].GetNumChoices() != -1)
				{
					CvPlot* pPlotBeforeMove = pUnit->plot();
					if(MoveToEmptySpaceNearTarget(UnitHandle(pUnit), m_ChosenBlocks[iI].GetPlot(), (pUnit->getDomainType()==DOMAIN_LAND)))
					{
						if(GC.getLogging() && GC.getAILogging())
						{
							CvString strMsg;
							strMsg.Format("Deploying %s to space near target, Target X: %d, Target Y: %d, At X: %d, At Y: %d, Distance Before Move: %d",
								pUnit->getName().GetCString(), m_ChosenBlocks[iI].GetPlot()->getX(), m_ChosenBlocks[iI].GetPlot()->getY(),
								pUnit->getX(), pUnit->getY(), m_ChosenBlocks[iI].GetDistanceToTarget());
							LogTacticalMessage(strMsg);
						}

						if(pPlotBeforeMove != pUnit->plot())
						{
							m_ChosenBlocks[iI].SetNumChoices(-1);
						}
					}
				}
			}
		}
	}

	// Fourth loop let's unit end within 2 of target
	if (iFallbackMoveRange > 1)
	{
		for(unsigned int iI = 0; iI < m_ChosenBlocks.size(); iI++)
		{
			CvUnit* pUnit = m_pPlayer->getUnit(m_ChosenBlocks[iI].GetUnitID());
			if(pUnit)
			{
				// Someone we didn't move above?
				if(m_ChosenBlocks[iI].GetNumChoices() != -1)
				{
					if (MoveToEmptySpaceTwoFromTarget(UnitHandle(pUnit), m_ChosenBlocks[iI].GetPlot(), (pUnit->getDomainType()==DOMAIN_LAND)))
					{
						if(GC.getLogging() && GC.getAILogging())
						{
							CvString strMsg;
							strMsg.Format("Deploying %s to space within 2 of target, Target X: %d, Target Y: %d, At X: %d, At Y: %d, Distance Before Move: %d",
								pUnit->getName().GetCString(), m_ChosenBlocks[iI].GetPlot()->getX(), m_ChosenBlocks[iI].GetPlot()->getY(),
								pUnit->getX(), pUnit->getY(), m_ChosenBlocks[iI].GetDistanceToTarget());
							LogTacticalMessage(strMsg);
						}
					}
				}
			}
		}
	}

	// Finish moves for all units
	for(unsigned int iI = 0; iI < m_ChosenBlocks.size(); iI++)
	{
		CvUnit* pUnit = m_pPlayer->getUnit(m_ChosenBlocks[iI].GetUnitID());
		if(pUnit == NULL)
		{
			// The unit is gone for good; drop its id so a later unit that reuses it is not treated
			// as already processed for the rest of the turn.
			UnitProcessed(m_ChosenBlocks[iI].GetUnitID());
			continue;
		}

		if(!pUnit->isDelayedDeath())
		{
			if (pUnit->getMoves() > 0)
			{
				if (pUnit->canPillage(pUnit->plot()) && pUnit->getDamage() > 0)
				{
					pUnit->PushMission(CvTypes::getMISSION_PILLAGE());
					if(GC.getLogging() && GC.getAILogging())
					{
						CvString strMsg;
						strMsg.Format("Already in position, will pillage with %s, X: %d, Y: %d", pUnit->getName().GetCString(),
							m_ChosenBlocks[iI].GetPlot()->getX(), m_ChosenBlocks[iI].GetPlot()->getY());
						LogTacticalMessage(strMsg);
					}

				}
				else if(pUnit->canFortify(pUnit->plot()))
				{
					pUnit->PushMission(CvTypes::getMISSION_FORTIFY());
					if(GC.getLogging() && GC.getAILogging())
					{
						CvString strMsg;
						strMsg.Format("Already in position, will fortify with %s, X: %d, Y: %d", pUnit->getName().GetCString(),
							m_ChosenBlocks[iI].GetPlot()->getX(), m_ChosenBlocks[iI].GetPlot()->getY());
						LogTacticalMessage(strMsg);
					}
				}
				else
				{
					if(GC.getLogging() && GC.getAILogging())
					{
						CvString strMsg;
						strMsg.Format("Already in position, no move for %s, X: %d, Y: %d", pUnit->getName().GetCString(),
							m_ChosenBlocks[iI].GetPlot()->getX(), m_ChosenBlocks[iI].GetPlot()->getY());
						LogTacticalMessage(strMsg);
					}
				}
				pUnit->finishMoves();
			}
			UnitProcessed(pUnit->GetID());
		}
	}
}

/// Move a great general with an operation
void CvTacticalAI::MoveGreatGeneral(CvArmyAI* pArmyAI)
{
	UnitHandle pGeneral;
	int iRange;

	for (unsigned int iI = 0; iI < m_GeneralsToMove.size(); iI++)
	{
		CvPlot* pBestPlot = NULL;
		int iBestScore = -1;
		pGeneral = m_pPlayer->getUnit(m_GeneralsToMove[iI].GetUnitID());

		if(pGeneral)
		{
			iRange = (pGeneral->maxMoves() * 3) / GC.getMOVE_DENOMINATOR();  // Enough to make a decent road move
			for(int iX = -iRange; iX <= iRange; iX++)
			{
				for(int iY = -iRange; iY <= iRange; iY++)
				{
					CvPlot* pEvalPlot = NULL;
					pEvalPlot = plotXYWithRangeCheck(pGeneral->getX(), pGeneral->getY(), iX, iY, iRange);
					if(!pEvalPlot)
					{
						continue;
					}

					if(CanReachInXTurns(pGeneral, pEvalPlot, 1))
					{
						int iScore = ScoreGreatGeneralPlot(pGeneral, pEvalPlot, pArmyAI);

						if(iScore > iBestScore && iScore > 0)
						{
							iBestScore = iScore;
							pBestPlot = pEvalPlot;
						}
					}

				}
			}

			if(pBestPlot != NULL)
			{
				ExecuteMoveToPlot(pGeneral, pBestPlot);

				if(GC.getLogging() && GC.getAILogging())
				{
					int iDistToOperationCenter = -1;

					if(pArmyAI)
					{
						CvPlot* pCOM = pArmyAI->GetCenterOfMass(NO_DOMAIN);
						if(pCOM)
						{
							iDistToOperationCenter = plotDistance(pBestPlot->getX(), pBestPlot->getY(), pCOM->getX(), pCOM->getY());
						}
					}

					CvString strMsg;
					strMsg.Format("Deploying %s, To X: %d, To Y: %d, At X: %d, At Y: %d, Plot Score: %d, Dist from COM: %d",
					              pGeneral->getName().GetCString(), pBestPlot->getX(), pBestPlot->getY(),
					              pGeneral->getX(), pGeneral->getY(), iBestScore, iDistToOperationCenter);
					LogTacticalMessage(strMsg);
				}
			}
		}
	}

	return;
}

// Is one of the chosen moves to this plot?
bool CvTacticalAI::IsInChosenMoves(CvPlot* pPlot)
{
	for(unsigned int iI = 0; iI < m_ChosenBlocks.size(); iI++)
	{
		if(m_ChosenBlocks[iI].GetPlot() == pPlot)
		{
			return true;
		}
	}

	return false;
}

/// Were we forced to select the same unit to block twice?
bool CvTacticalAI::HaveDuplicateUnit()
{
	for(unsigned int iI = 0; iI < m_NewlyChosen.size()- 1; iI++)
	{
		for(unsigned int jJ = iI + 1; jJ < m_NewlyChosen.size(); jJ++)
		{
			if(m_NewlyChosen[iI].GetUnitID() == m_NewlyChosen[jJ].GetUnitID())
			{
				return true;
			}
		}
	}
	return false;
}

/// Pull the units we just assigned out of the list of potential assignments
void CvTacticalAI::RemoveChosenUnits(int iStartIndex)
{
	m_TemporaryBlocks.clear();
	m_TemporaryBlocks = m_PotentialBlocks;
	m_PotentialBlocks.clear();

	for(unsigned int iI = iStartIndex; iI < m_TemporaryBlocks.size(); iI++)
	{
		bool bCopyIt = true;

		CvBlockingUnit block = m_TemporaryBlocks[iI];

		// Loop through chosen array looking for occurrences of this unit
		for(unsigned int jJ = 0; jJ < m_NewlyChosen.size() && bCopyIt; jJ++)
		{
			if(block.GetUnitID() == m_NewlyChosen[jJ].GetUnitID())
			{
				bCopyIt = false;
			}
		}

		if(bCopyIt)
		{
			m_PotentialBlocks.push_back(block);
		}
	}

	// Rebuild number of choices
	for(unsigned int iI = 0; iI < m_PotentialBlocks.size(); iI++)
	{
		int iNumFound = 0;
		CvPlot* pPlot = m_PotentialBlocks[iI].GetPlot();

		for(unsigned int jJ = 0; jJ < m_PotentialBlocks.size(); jJ++)
		{
			if(pPlot == m_PotentialBlocks[jJ].GetPlot())
			{
				iNumFound++;
			}
		}
		m_PotentialBlocks[iI].SetNumChoices(iNumFound);
	}
}

/// How many units are left unassigned for a blocking position?
int CvTacticalAI::NumUniqueUnitsLeft()
{
	int iRtnValue = 1;
	int iCurrentID;

	if(m_PotentialBlocks.size() < 2)
	{
		return m_PotentialBlocks.size();
	}

	// Copy data over and sort it so in unit ID order
	m_TemporaryBlocks.clear();
	m_TemporaryBlocks = m_PotentialBlocks;
	std::stable_sort(m_TemporaryBlocks.begin(), m_TemporaryBlocks.end());

	iCurrentID = m_TemporaryBlocks[0].GetUnitID();
	for(unsigned int iI = 1; iI < m_TemporaryBlocks.size(); iI++)
	{
		if(m_TemporaryBlocks[iI].GetUnitID() != iCurrentID)
		{
			iRtnValue++;
			iCurrentID = m_TemporaryBlocks[iI].GetUnitID();
		}
	}

	return iRtnValue;
}

/// No clear cut blocking assignments left, have to make search possibilities and score most preferred
bool CvTacticalAI::ChooseRemainingAssignments(int iNumUnitsDesired, int iNumUnitsAcceptable)
{
	int iBestScore = 0;
	int iScore;
	int iCurrent[NUM_DIRECTION_TYPES];
	int iFirst[NUM_DIRECTION_TYPES];
	int iLast[NUM_DIRECTION_TYPES];

	int iBlocksToCreate = iNumUnitsDesired - (int)m_ChosenBlocks.size();

	if(iBlocksToCreate == 0)
	{
		return true;
	}

	FAssertMsg(iBlocksToCreate <= NUM_DIRECTION_TYPES, "More than NUM_DIRECTION_TYPES hexes to block. Will cause array overflows and performance issues!");

	if(iBlocksToCreate > 0 && iBlocksToCreate < NUM_DIRECTION_TYPES)
	{
		m_NewlyChosen.clear();

		// Set up indexes pointing to the possible choices
		int iLevel = 0;
		int iCurIndex = 0;
		while(iLevel < iBlocksToCreate)
		{
			iFirst[iLevel] = iCurIndex;
			int iNumChoices = m_PotentialBlocks[iCurIndex].GetNumChoices();

			FAssertMsg(iNumChoices > 0, "Invalid number of tactical AI move choices. Will cause array overflows and performance issues!");
			FAssertMsg(iNumChoices + iCurIndex <= (int)m_PotentialBlocks.size(), "Invalid number of tactical AI move choices. Will cause array overflows and performance issues!");

			iLast[iLevel] = iCurIndex + iNumChoices - 1;
			iCurIndex = iLast[iLevel] + 1;
			iLevel++;
		}

		for(int iI = 0; iI < iBlocksToCreate; iI++)
		{
			iCurrent[iI] = iFirst[iI];
		}

		// Loop through each possibility
		bool bDone = false;
		while(!bDone)
		{
			m_TemporaryBlocks.clear();

			// Create this choice
			for(int iI = 0; iI < iBlocksToCreate; iI++)
			{
				if(iI >= (int)m_PotentialBlocks.size())
				{
					FAssertMsg(false, "Invalid fast vector index - show Ed");
				}
				m_TemporaryBlocks.push_back(m_PotentialBlocks[iCurrent[iI]]);
			}

			iScore = ScoreAssignments(iNumUnitsDesired != iNumUnitsAcceptable /*bCanLeaveOpenings*/);

			// If best so far, save it off
			if(iScore > iBestScore)
			{
				m_NewlyChosen.clear();
				for(unsigned int iI = 0; iI < m_TemporaryBlocks.size(); iI++)
				{
					if(m_TemporaryBlocks[iI].GetDistanceToTarget() != MAX_INT)
					{
						m_NewlyChosen.push_back(m_TemporaryBlocks[iI]);
					}
				}
				iBestScore = iScore;
			}

			// Increment proper index
			bool bIncrementDone = false;
			for(int iLevelIndex = iBlocksToCreate - 1; !bIncrementDone && iLevelIndex >= 0 && iLevelIndex < NUM_DIRECTION_TYPES; iLevelIndex--)
			{
				// See if at end of line for this index
				if(iCurrent[iLevelIndex] + 1 > iLast[iLevelIndex])
				{
					// Reset to first one and keep iterating
					iCurrent[iLevelIndex] = iFirst[iLevelIndex];
				}

				else
				{
					iCurrent[iLevelIndex]++;
					bIncrementDone = true;
				}
			}

			if(!bIncrementDone)
			{
				bDone = true;
			}
		}

		// Copy final choices into output
		for(unsigned int iI = 0; iI < m_NewlyChosen.size(); iI++)
		{
			m_ChosenBlocks.push_back(m_NewlyChosen[iI]);
		}

		return (int)m_ChosenBlocks.size() >= iNumUnitsAcceptable;
	}

	return false;
}

/// Score for this set of chosen blocks in m_TemporaryBlocks (-1 if illegal)
int CvTacticalAI::ScoreAssignments(bool bCanLeaveOpenings)
{
	int iScore = 0;

	// Any assignment appear twice?
	for(unsigned int iI = 0; iI < m_TemporaryBlocks.size(); iI++)
	{
		for(unsigned int jJ = iI + 1; jJ < m_TemporaryBlocks.size(); jJ++)
		{
			if(m_TemporaryBlocks[iI].GetUnitID() == m_TemporaryBlocks[jJ].GetUnitID())
			{
				if(!bCanLeaveOpenings)
				{
					return -1;
				}
				else
				{
					// "Clear" the move with greater distance by setting it to MAX_INT distance
					if(m_TemporaryBlocks[iI].GetDistanceToTarget() < m_TemporaryBlocks[jJ].GetDistanceToTarget())
					{
						m_TemporaryBlocks[jJ].SetDistanceToTarget(MAX_INT);
					}
					else
					{
						m_TemporaryBlocks[iI].SetDistanceToTarget(MAX_INT);
					}
				}
			}
		}
	}

	// Legal, so let's score it
	for(unsigned int iI = 0; iI < m_TemporaryBlocks.size(); iI++)
	{
		if(m_TemporaryBlocks[iI].GetDistanceToTarget() != MAX_INT)
		{
			iScore += (10000 - (m_TemporaryBlocks[iI].GetDistanceToTarget() * 1000));
			iScore += m_pPlayer->getUnit(m_TemporaryBlocks[iI].GetUnitID())->GetPower();
		}
	}

	return iScore;
}

/// Pick best hexes for closing in on an enemy city. Returns number of ranged unit plots found
int CvTacticalAI::ScoreCloseOnPlots(CvPlot* pTarget, bool bLandOnly)
{
	int iScore;
	CvPlot* pPlot;
	CvTacticalAnalysisCell* pCell;
	bool bChoiceBombardSpot;
	bool bSafeFromAttack;
	CvTacticalTarget target;
	int iRtnValue = 0;

	// We'll store the hexes we've found here
	m_TempTargets.clear();

#if defined(MOD_GLOBAL_CITY_WORKING)
	for(int jJ = 0; jJ < AVG_CITY_PLOTS; jJ++)
#else
	for(int jJ = 0; jJ < NUM_CITY_PLOTS; jJ++)
#endif
	{
		pPlot = plotCity(pTarget->getX(), pTarget->getY(), jJ);

		if(pPlot != NULL)
		{
			bChoiceBombardSpot = false;
			bSafeFromAttack = true;

			int iPlotDistance = plotDistance(pPlot->getX(), pPlot->getY(), pTarget->getX(), pTarget->getY());
			int iPlotIndex = GC.getMap().plotNum(pPlot->getX(), pPlot->getY());
			pCell = m_pMap->GetCell(iPlotIndex);

			if((bLandOnly && pCell->CanUseForOperationGatheringCheckWater(false /*bWater*/)) || (!bLandOnly && pCell->CanUseForOperationGathering()))
			{
				bool bCloseEnough = false;
				for(unsigned int iI = 0; iI < m_OperationUnits.size() && !bCloseEnough; iI++)
				{
					UnitHandle pUnit = m_pPlayer->getUnit(m_OperationUnits[iI].GetUnitID());
					if(pUnit)
					{
						if(plotDistance(pPlot->getX(), pPlot->getY(), pUnit->getX(), pUnit->getY()) <= m_iDeployRadius)
						{
							bCloseEnough = true;
						}
					}
				}

				if(bCloseEnough)
				{
					iScore = 600 - (iPlotDistance * 100);

					// Top priority is hexes to bombard from (within range but not adjacent)
					if(pCell->IsWithinRangeOfTarget() && iPlotDistance > 1)
					{
						bChoiceBombardSpot = true;
						iRtnValue++;
					}

					if(pCell->IsSubjectToAttack())
					{
						iScore -= 30;
						bSafeFromAttack = false;
					}

					if(pCell->IsEnemyCanMovePast())
					{
						iScore -= 30;
					}
					if(pPlot->isCity() && pPlot->getOwner() == m_pPlayer->GetID())
					{
						iScore += 100;
					}
					else
					{
						iScore += pCell->GetDefenseModifier();
					}

					pCell->SetSafeForDeployment(bChoiceBombardSpot || bSafeFromAttack);
					pCell->SetDeploymentScore(iScore);

					// Save this in our list of potential targets
					target.SetTargetX(pPlot->getX());
					target.SetTargetY(pPlot->getY());
					target.SetAuxIntData(iScore);

					// A bit of a hack -- use high priority targets to indicate good plots for ranged units
					if(bChoiceBombardSpot)
					{
						target.SetTargetType(AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT);
					}
					else
					{
						target.SetTargetType(AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT);
					}

					m_TempTargets.push_back(target);
				}
			}
		}
	}
	return iRtnValue;
}

/// Pick best hexes for defending a friendly city. Returns false if insufficient free plots.
void CvTacticalAI::ScoreHedgehogPlots(CvPlot* pTarget)
{
	int iScore;
	CvPlot* pPlot;
	CvTacticalAnalysisCell* pCell;
	bool bChoiceBombardSpot;
	bool bSafeFromAttack;
	CvTacticalTarget target;

	// We'll store the hexes we've found here
	m_TempTargets.clear();

#if defined(MOD_GLOBAL_CITY_WORKING)
	for(int jJ = 0; jJ < AVG_CITY_PLOTS; jJ++)
#else
	for(int jJ = 0; jJ < NUM_CITY_PLOTS; jJ++)
#endif
	{
		pPlot = plotCity(pTarget->getX(), pTarget->getY(), jJ);

		if(pPlot != NULL)
		{
			bChoiceBombardSpot = false;
			bSafeFromAttack = true;

			int iPlotDistance = plotDistance(pPlot->getX(), pPlot->getY(), pTarget->getX(), pTarget->getY());
			int iPlotIndex = GC.getMap().plotNum(pPlot->getX(), pPlot->getY());
			pCell = m_pMap->GetCell(iPlotIndex);

			if(pCell->CanUseForOperationGatheringCheckWater(false /*bWater*/))
			{
				iScore = 600 - (iPlotDistance * 150);

				if(pCell->IsSubjectToAttack())
				{
					iScore += 100;
					bSafeFromAttack = false;
				}
				if(pCell->IsEnemyCanMovePast())
				{
					iScore += 50;
				}
				if(pPlot->isCity() && pPlot->getOwner() == m_pPlayer->GetID())
				{
					iScore += 100;
				}
				else
				{
					iScore += pCell->GetDefenseModifier() * 4;
				}

				pCell->SetSafeForDeployment(bSafeFromAttack);
				pCell->SetDeploymentScore(iScore);

				// Save this in our list of potential targets
				target.SetTargetX(pPlot->getX());
				target.SetTargetY(pPlot->getY());
				target.SetAuxIntData(iScore);

				// A bit of a hack -- use high priority targets to indicate good plots for ranged units
				if(bSafeFromAttack)
				{
					target.SetTargetType(AI_TACTICAL_TARGET_HIGH_PRIORITY_UNIT);
				}
				else
				{
					target.SetTargetType(AI_TACTICAL_TARGET_LOW_PRIORITY_UNIT);
				}

				m_TempTargets.push_back(target);
			}
		}
	}
}

/// Support function to pick best hex for a great general to move to
int CvTacticalAI::ScoreGreatGeneralPlot(UnitHandle pGeneral, CvPlot* pTarget, CvArmyAI* pArmyAI)
{
	// Returned value
	int iScore = 0;

	UnitHandle pBestDefender;
	PlayerTypes ePlayer = m_pPlayer->GetID();

	// Variables going into score
	bool bFriendlyCity = false;
	int iNearbyQueuedAttacks = 0;
	int iDangerValue = 0;
	int iDangerDivisor = 1;
	int iDistToOperationCenter = MAX_INT;
	int iFriendlyUnitBasePower = 0;
	int iFriendlyUnitFinalPower = 0;
	int iFriendlyCityStrength = 0;

	// GATHER DATA

	// Non-friendly city here?
	if(pTarget->isCity() && pTarget->getOwner() != ePlayer)
	{
		return 0;
	}

	// Another player's unit here?
	CvUnit* pUnit = pTarget->getUnitByIndex(0);
	if(pUnit && pUnit->getOwner() != ePlayer)
	{
		return 0;
	}

	// Another civilian of mine that has finished its moves?
	else if (pUnit && pUnit->GetID() != pGeneral->GetID() && !pUnit->IsCanAttack() && pUnit->hasMoved())
	{
		return 0;
	}

	// Danger value
	iDangerValue = m_pPlayer->GetPlotDanger(*pTarget);
	pBestDefender = pTarget->getBestDefender(m_pPlayer->GetID());

	// Friendly city here?
	if(pTarget->isCity())
	{
		bFriendlyCity = true;
		CvCity* pCity = pTarget->getPlotCity();

		iFriendlyCityStrength = pCity->getStrengthValue() * 100;
		iFriendlyCityStrength *= (pCity->GetMaxHitPoints() - pCity->getDamage());
		iFriendlyCityStrength /= pCity->GetMaxHitPoints();

		if(iDangerValue > (iFriendlyCityStrength * 2))
		{
			iDangerDivisor = 5;
		}
		else if(iDangerValue > iFriendlyCityStrength)
		{
			iDangerDivisor = 3;
		}
		else if(iDangerValue > (iFriendlyCityStrength / 2))
		{
			iDangerDivisor = 2;
		}
	}

	// Friendly unit here?
	else if(pBestDefender && pBestDefender->GetID() != pGeneral->GetID())
	{
		iFriendlyUnitBasePower = pBestDefender->GetBaseCombatStrengthConsideringDamage() * 250;

		if(iDangerValue > (iFriendlyUnitBasePower * 2))
		{
			iDangerDivisor = 5;
		}
		else if(iDangerValue > iFriendlyUnitBasePower)
		{
			iDangerDivisor = 3;
		}
		else if(iDangerValue > (iFriendlyUnitBasePower / 2))
		{
			iDangerDivisor = 2;
		}

		iFriendlyUnitFinalPower = iFriendlyUnitBasePower;

		// Deemphasize if hasn't finished moves yet
		if(IsInQueuedAttack(pBestDefender.pointer()) && !pBestDefender->isRanged())
		{
			// Melee unit: might take losses attacking, so reduce the desirability
			iFriendlyUnitFinalPower /= 3;
		}

		else if(pBestDefender->getMoves() > 0)
		{
			// Could move anywhere, not a good place to go
			iFriendlyUnitFinalPower /= 25;
		}

		// Emphasize member of this operation
		if(pArmyAI && (pBestDefender->getArmyID() != -1) &&(pBestDefender->getArmyID() == pArmyAI->GetID()))
		{
			iFriendlyUnitFinalPower *= 5;
		}
	}

	// No friendly city or unit
	else
	{	
		iDangerDivisor = 1000;
	}

	// Distance to center of army (if still under operational AI)
	if(pArmyAI)
	{
		CvPlot* pCOM = pArmyAI->GetCenterOfMass(NO_DOMAIN);
		if(pCOM)
		{
			iDistToOperationCenter = plotDistance(pTarget->getX(), pTarget->getY(), pCOM->getX(), pCOM->getY());
		}
	}

	// Near an attack we already have planned?
	iNearbyQueuedAttacks = NearXQueuedAttacks(pTarget, 2);

	// COMPUTE SCORE
	//  Entering a city
	if(bFriendlyCity)
	{
		iScore = iFriendlyCityStrength;

		// If part of an army moving to target, don't hide in a city
		if(pArmyAI)
		{
			iScore = 1000;
		}
	}
	// Stacking with a unit
	else if(iFriendlyUnitFinalPower > 0)
	{
		iScore = iFriendlyUnitFinalPower;
	}
	// Moving to an empty tile
	else
	{
		iScore = 10;
	}

	if(iNearbyQueuedAttacks > 0)
	{
		iScore *= (5 * iNearbyQueuedAttacks);
	}

	if(iDistToOperationCenter < 20 && (iFriendlyUnitFinalPower > 0 || bFriendlyCity || iDangerValue == 0))
	{
		// Anywhere near center is really good
		if(iDistToOperationCenter <= 3)
		{
			iScore += 5000000;
		}

		// Sliding scale further off
		else
		{
			iScore += (250000 * (20 - iDistToOperationCenter));
		}
	}

	if(iDangerValue > 0)
	{
		iScore /= iDangerDivisor;
	}

	return iScore;
}

/// Remove a unit that we've allocated from list of units to move this turn
void CvTacticalAI::UnitProcessed(int iID, bool bMarkTacticalMap)
{
	UnitHandle pUnit;
	int iPlotIndex;
	CvTacticalAnalysisCell* pCell;

	m_CurrentTurnUnits.remove(iID);
	pUnit = m_pPlayer->getUnit(iID);

	if(SP_SMART_WAR_AI_ON && (!pUnit || pUnit->isDelayedDeath()))
		return;
	CvAssert(pUnit);
	pUnit->SetTurnProcessed(true);

	if(bMarkTacticalMap)
	{
		CvTacticalAnalysisMap* pMap = GC.getGame().GetTacticalAnalysisMap();
		if(pMap->IsBuilt())
		{
			iPlotIndex = GC.getMap().plotNum(pUnit->getX(), pUnit->getY());
			pCell = pMap->GetCell(iPlotIndex);
			pCell->SetFriendlyTurnEndTile(true);
		}
	}
}

/// Do we want to process moves for this dominance zone?
bool CvTacticalAI::UseThisDominanceZone(CvTacticalDominanceZone* pZone)
{
	bool bIsOurCapital = false;
	bool bTempZone = false;
	int iCityID = -1;
	if(pZone->GetClosestCity() != NULL)
	{
		iCityID = pZone->GetClosestCity()->GetID();
		bIsOurCapital = (pZone->GetClosestCity() == m_pPlayer->getCapitalCity());
		bTempZone = IsTemporaryZoneCity(pZone->GetClosestCity());
	}
	bool bWeHaveUnitsNearEnemy = pZone->GetFriendlyUnitCount() > 0 && pZone->GetTerritoryType() == TACTICAL_TERRITORY_ENEMY;
	bool bTheyHaveUnitsNearUs = pZone->GetDominanceFlag() != TACTICAL_DOMINANCE_NO_UNITS_VISIBLE && pZone->GetTerritoryType() == TACTICAL_TERRITORY_FRIENDLY;
	bool bBothHaveUnits = pZone->GetFriendlyUnitCount() > 0 && pZone->GetEnemyUnitCount() > 0;

	return (bTempZone || bIsOurCapital || bWeHaveUnitsNearEnemy || bTheyHaveUnitsNearUs || bBothHaveUnits);
}


/// Is this civilian target of the highest priority?
bool CvTacticalAI::IsVeryHighPriorityCivilianTarget(CvTacticalTarget* pTarget)
{
	bool bRtnValue = false;
	CvUnit* pUnit = (CvUnit*)pTarget->GetAuxData();
	if(pUnit)
	{
		if(pUnit->AI_getUnitAIType() == UNITAI_GENERAL || pUnit->AI_getUnitAIType() == UNITAI_ADMIRAL)
		{
			bRtnValue = true;
		}
	}
	return bRtnValue;
}

/// Is this civilian target of high priority?
bool CvTacticalAI::IsHighPriorityCivilianTarget(CvTacticalTarget* pTarget)
{
	bool bRtnValue = false;
	CvUnit* pUnit = (CvUnit*)pTarget->GetAuxData();
	if(pUnit)
	{
		CvUnitEntry* pkUnitInfo = GC.getUnitInfo(pUnit->getUnitType());
		int iEstimatedEndTurn = GC.getGame().getEstimateEndTurn();
		if(pkUnitInfo)
		{
			// Priorities defined in XML
			if(pkUnitInfo->GetCivilianAttackPriority() == CIVILIAN_ATTACK_PRIORITY_HIGH)
			{
				bRtnValue = true;
			}
			else if(pkUnitInfo->GetCivilianAttackPriority() == CIVILIAN_ATTACK_PRIORITY_HIGH_EARLY_GAME_ONLY)
			{
				if(GC.getGame().getGameTurn() < (iEstimatedEndTurn / 3))
				{
					bRtnValue =  true;
				}
			}
			if(!bRtnValue && pUnit->AI_getUnitAIType() == UNITAI_SETTLE)
			{
				//Settlers
				if(GET_PLAYER(pUnit->getOwner()).getNumCities() < 5)  //small player?
				{
					bRtnValue = true;
				}
				else if(GC.getGame().getGameTurn() < (iEstimatedEndTurn / 3))  //early game?
				{
					bRtnValue =  true;
				}
				else if(GET_PLAYER(pUnit->getOwner()).IsCramped())  //player really needs to expand?
				{
					bRtnValue = true;
				}
			}
			if(!bRtnValue && m_pPlayer->isBarbarian())
			{
				bRtnValue = true; //always high priority for barbs
			}
		}
	}
	return bRtnValue;
}

/// Is this civilian target of medium priority?
bool CvTacticalAI::IsMediumPriorityCivilianTarget(CvTacticalTarget* pTarget)
{
	bool bRtnValue = false;
	CvUnit* pUnit = (CvUnit*)pTarget->GetAuxData();
	if(pUnit)
	{
		int iEstimatedEndTurn = GC.getGame().getEstimateEndTurn();
		if(pUnit->isEmbarked() && !pUnit->IsCombatUnit())  //embarked civilians
		{
			bRtnValue = true;
		}
		else if(pUnit->AI_getUnitAIType() == UNITAI_SETTLE)
		{
			if(GC.getGame().getGameTurn() >= (iEstimatedEndTurn / 3))
			{
				bRtnValue =  true;
			}
		}
		else if(pUnit->AI_getUnitAIType() == UNITAI_WORKER)
		{
			if(GC.getGame().getGameTurn() < (iEstimatedEndTurn / 3))  //early game?
			{
				bRtnValue =  true;
			}
		}
	}
	return bRtnValue;
}

/// Log current status of the operation
void CvTacticalAI::LogTacticalMessage(CvString& strMsg, bool bSkipLogDominanceZone)
{
	if(GC.getLogging() && GC.getAILogging())
	{
		CvString strOutBuf;
		CvString strBaseString;
		CvString strPlayerName;
		CvString strTemp;
		FILogFile* pLog;

		strPlayerName = m_pPlayer->getCivilizationShortDescription();
		pLog = LOGFILEMGR.GetLog(GetLogFileName(strPlayerName), FILogFile::kDontTimeStamp);

		// Get the leading info for this line
		strBaseString.Format("%03d, ", GC.getGame().getElapsedGameTurns());
		strBaseString += strPlayerName + ", ";
		strTemp = "no zone, ";
		if(!bSkipLogDominanceZone)
		{
			CvTacticalDominanceZone* pZone = GC.getGame().GetTacticalAnalysisMap()->GetZone(m_iCurrentZoneIndex);
			if(pZone != NULL)
			{
				strTemp.Format("Zone ID: %d, ", pZone->GetDominanceZoneID());
			}
		}
		strBaseString += strTemp;
		strOutBuf = strBaseString + strMsg;

		pLog->Msg(strOutBuf);
	}
}

/// Build log filename
CvString CvTacticalAI::GetLogFileName(CvString& playerName) const
{
	CvString strLogName;

	// Open the log file
	if(GC.getPlayerAndCityAILogSplit())
	{
		strLogName = "PlayerTacticalAILog_" + playerName + ".csv";
	}
	else
	{
		strLogName = "PlayerTacticalAILog.csv";
	}

	return strLogName;
}

/// Build log filename
CvString CvTacticalAI::GetTacticalMissionName(AITacticalMission eMission) const
{
	CvString strMissionName;

	// Open the log file
	switch(eMission)
	{
	case AI_TACTICAL_MISSION_NONE:
		strMissionName = "No Tactic";
		break;
	case AI_TACTICAL_MISSION_ATTACK_STATIONARY_TARGET:
		strMissionName = "Attack Stationary Target";
		break;
	case AI_TACTICAL_MISSION_PILLAGE_ENEMY_IMPROVEMENTS:
		strMissionName = "Pillage Enemy Improvements";
	}

	return strMissionName;
}

FDataStream& operator<<(FDataStream& saveTo, const AITacticalMission& readFrom)
{
	int v = static_cast<int>(readFrom);
	saveTo << v;
	return saveTo;
}

FDataStream& operator>>(FDataStream& loadFrom, AITacticalMission& writeTo)
{
	int v;
	loadFrom >> v;
	writeTo = static_cast<AITacticalMission>(v);
	return loadFrom;
}

// HELPER FUNCTIONS

/// Sort CvBlockingUnit by a non-standard criteria
bool TacticalAIHelpers::CvBlockingUnitDistanceSort(CvBlockingUnit obj1, CvBlockingUnit obj2)
{
	return obj1.GetDistanceToTarget() < obj2.GetDistanceToTarget();
}
