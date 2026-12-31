#include "CvGameCoreDLLPCH.h"
#include "CvCivArmies.h"
#include "CvBarbarianTribes.h"
#include "CvDiplomacyAI.h"
#include "CvGameCoreUtils.h"
#include "CvHomelandAI.h"
#include "CvMilitaryAI.h"
#include "CvNationalMilitaryDispatcher.h"
#include "CvSiegeLog.h"
#include "CvTacticalAI.h"
#include "CvTypes.h"

// include this after all other headers!
#include "LintFree.h"

//	--------------------------------------------------------------------------------
/// The army with this id that has not ended, or NULL
static CvCivArmy* FindRunning(std::vector<CvCivArmy>& vArmies, int iArmyID)
{
	for(size_t i = 0; i < vArmies.size(); i++)
	{
		if(vArmies[i].iID == iArmyID)
			return (vArmies[i].eEnded == CvCivArmy::END_NONE) ? &vArmies[i] : NULL;
	}
	return NULL;
}

//	--------------------------------------------------------------------------------
/// A unit of this player that can join a field army, or NULL. An open Scope is needed
static const CvUnit* FindRecruit(int iUnitID)
{
	const CvUnit* pUnit = FieldArmy::FindUnit(iUnitID);
	return (pUnit != NULL && CvCivArmies::IsFreeToJoin(*pUnit)) ? pUnit : NULL;
}

//	--------------------------------------------------------------------------------
/// How many of these units are alive
static int CountLiving(const CvPlayer& kPlayer, const std::vector<int>& viUnits)
{
	int iCount = 0;
	for(size_t i = 0; i < viUnits.size(); i++)
	{
		const CvUnit* pUnit = kPlayer.getUnit(viUnits[i]);
		if(pUnit != NULL && !pUnit->isDelayedDeath())
			iCount++;
	}
	return iCount;
}

//	--------------------------------------------------------------------------------
/// Strike the fallen off the list of an army, and count them. True = there were some. An open Scope is needed
static bool RemoveFallen(CvCivArmy& kArmy)
{
	const int iBefore = (int)kArmy.kPlan.viUnits.size();
	FieldArmy::RemoveFallen(kArmy.kPlan);
	const int iFallen = iBefore - (int)kArmy.kPlan.viUnits.size();
	kArmy.iLost += iFallen;
	return iFallen > 0;
}

//	--------------------------------------------------------------------------------
/// The target is no longer a city of the enemy. A city that is taken gets a new id, so its place tells whether this player holds it now
static CvCivArmy::EndReason GetWhyTargetGone(const CvCivArmy& kArmy, PlayerTypes ePlayer)
{
	const CvPlot* pPlot = GC.getMap().plotByIndex(kArmy.iTargetPlot);
	return (pPlot != NULL && pPlot->isCity() && pPlot->getOwner() == ePlayer) ? CvCivArmy::END_TAKEN : CvCivArmy::END_TARGET_GONE;
}

//	--------------------------------------------------------------------------------
/// Is the army after the city itself?
static bool IsCitySiege(const CvCivArmy& kArmy)
{
	return kArmy.eGoal == CvCivArmy::GOAL_CITY || kArmy.eGoal == CvCivArmy::GOAL_KING_CITY;
}

//	--------------------------------------------------------------------------------
/// Which ends send survivors home and give this objective a rest?
static bool WithdrawFromTarget(CvCivArmy::EndReason eWhy)
{
	return eWhy == CvCivArmy::END_LOSSES || eWhy == CvCivArmy::END_NO_WAY || eWhy == CvCivArmy::END_HOME
		|| eWhy == CvCivArmy::END_STALLED || eWhy == CvCivArmy::END_HOLD;
}

//	--------------------------------------------------------------------------------
/// The earliest turn of abandonment that still counts. Even with no wait we do not start again on the same turn
static int FirstRestingTurn()
{
	return GC.getGame().getGameTurn() - max(0, GC.getSP_ARMY_STALL_TURNS());
}

//	--------------------------------------------------------------------------------
/// Has the army been told to stay out often enough in a row to give up the siege?
static bool AtHoldLimit(const CvCivArmy& kArmy)
{
	return kArmy.iHoldTurns >= max(1, GC.getSP_ARMY_STALL_TURNS());
}

//	--------------------------------------------------------------------------------
/// Does a different commander now control this unit?
static bool HasOtherOrders(const CvUnit& kUnit)
{
	return kUnit.getArmyID() != FFreeList::INVALID_INDEX || kUnit.GetProvinceTask() != PROVINCE_TASK_NONE || kUnit.GetProvinceLevy() >= 0 ||
	        kUnit.isCargo() || kUnit.hasCargo();
}

//	--------------------------------------------------------------------------------
/// Even a soldier with movement left can have an unfinished mission
static bool HasPendingMission(const CvUnit& kUnit)
{
	return kUnit.IsBusy() || kUnit.GetLengthMissionQueue() != 0;
}

//	--------------------------------------------------------------------------------
/// The body has chosen its first striker. A substitute must also be able to reach a striking position this turn
static CvUnit* FindCapturer(int iUnitID, const CvPlot& kCity, bool bSubstitute)
{
	CvUnit* pUnit = FieldArmy::FindUnit(iUnitID);
	if(pUnit == NULL || pUnit->isNoCapture() || pUnit->isEmbarked() || pUnit->getDomainType() == DOMAIN_AIR ||
	        pUnit->IsImmobile() || FieldArmy::HealthOf(*pUnit) < GC.getSP_ARMY_RETREAT_PERCENT())
		return NULL;
	if(pUnit->TurnProcessed() || HasOtherOrders(*pUnit) || HasPendingMission(*pUnit) || !pUnit->canMove() || pUnit->isOutOfAttacks() || !pUnit->IsCanAttackWithMoveNow())
		return NULL;
	if(bSubstitute && FieldArmy::DistanceTo(*pUnit, kCity) > 1 && !FieldArmy::Reach(*pUnit).CanAttack(kCity))
		return NULL;
	return pUnit;
}

//	--------------------------------------------------------------------------------
/// Are we still willing to fight here? A single alarm at home does not turn an army back
static CvCivArmy::EndReason ReviewWar(CvCivArmy& kArmy, const CvPlayer& kPlayer, const CvCity& kCity)
{
	CvMilitaryAI& kMilitary = *kPlayer.GetMilitaryAI();
	if(kArmy.eGoal == CvCivArmy::GOAL_KING_CITY && !CvMilitaryAI::PlansBarbarianSieges())
		return CvCivArmy::END_HOME;
	const PlayerTypes eEnemy = kArmy.kPlan.eEnemy;
	if(eEnemy >= 0 && eEnemy < MAX_MAJOR_CIVS && kPlayer.GetDiplomacyAI()->GetWarGoal(eEnemy) == WAR_GOAL_PEACE)
		return CvCivArmy::END_HOME;
	// Only taking back a visible city of our own can justify pressing on during recovery
	if(kMilitary.ShouldSPRegroup(eEnemy) && (kArmy.eGoal == CvCivArmy::GOAL_RAID ||
		!kCity.plot()->isVisible(kPlayer.getTeam()) || kCity.getOriginalOwner() != kPlayer.GetID()))
		return CvCivArmy::END_LOSSES;

	// The city that it set out from has fallen: do not wait for a second alarm
	if(kArmy.iHomeCityID >= 0 && kPlayer.getCity(kArmy.iHomeCityID) == NULL)
		return CvCivArmy::END_HOME;
	if(kMilitary.IsNeededAtHome(true))
	{
		const int iTurn = GC.getGame().getGameTurn();
		if(kArmy.iLastHomeAlarm >= 0 && kArmy.iLastHomeAlarm == iTurn - 1)
			return CvCivArmy::END_HOME;
		kArmy.iLastHomeAlarm = iTurn;
	}
	else
		kArmy.iLastHomeAlarm = -1;
	return CvCivArmy::END_NONE;
}

//	--------------------------------------------------------------------------------
/// Is the ordinary tactical siege of this visible city recovering? Assess only a copy. The tactical AI keeps its own history
static bool IsSiegeRecovering(CvTacticalAI& kTactics, const CvPlayer& kPlayer, const CvCity& kCity)
{
	const SPSiegeRecord* pSite = kTactics.m_SPSieges.Find(kCity.plot()->GetPlotIndex(), kCity.getOwner(), kCity.getGameTurnAcquired(), false);
	if(pSite == NULL)
		return false;
	const int iTurn = GC.getGame().getGameTurn();
	if(pSite->Recovering(iTurn))
		return true;
	if(pSite->checked == iTurn || pSite->lastAttack < 0 || pSite->lastAttack != iTurn - 1)
		return false;
	SPSiegeRecord kSite = *pSite;
	const int iHitPoints = max(1, kCity.GetMaxHitPoints() - kCity.getDamage());
	return kSite.Assess(iTurn, iHitPoints, kCity.GetMaxHitPoints(), kPlayer.GetMilitaryAI()->GetSPWarPressure(kCity.getOwner()));
}

//	--------------------------------------------------------------------------------
/// The strength still in the column, including wounds and ignoring the dead. An open Scope is needed
static __int64 StrengthLeft(const CvFieldArmy& kPlan)
{
	__int64 iStrength = 0;
	for(size_t i = 0; i < kPlan.viUnits.size(); i++)
	{
		const CvUnit* pUnit = FieldArmy::FindUnit(kPlan.viUnits[i]);
		if(pUnit != NULL)
			iStrength += FieldArmy::StrengthOf(*pUnit);
	}
	return iStrength;
}

//	--------------------------------------------------------------------------------
/// Unlike a siege, a raid turns back at equality too
static bool RaidSpent(const CvCivArmy& kArmy)
{
	return StrengthLeft(kArmy.kPlan) * 100 <= (__int64)kArmy.iStartStrength * GC.getSP_ARMY_RAID_HOME_PERCENT();
}

//	--------------------------------------------------------------------------------
/// A raid has a deadline from departure. It only stays while it can still find loot. An open Scope is needed
bool CvCivArmies::EndRaidIfDone(const CvCivArmy& kArmy, const CvCity& kCity)
{
	if(RaidSpent(kArmy))
		End(kArmy.iID, CvCivArmy::END_LOSSES);
	else if(GC.getGame().getGameTurn() - kArmy.iStartTurn >= GC.getSP_ARMY_RAID_TURNS())
		End(kArmy.iID, CvCivArmy::END_STALLED);
	else if(FieldArmy::CountLootFor(kArmy.kPlan.viUnits, kCity) == 0)
		End(kArmy.iID, CvCivArmy::END_HOME);
	else
		return false;
	return true;
}

//	--------------------------------------------------------------------------------
/// Has the siege gone on too long, or is the army too weak to take the city? With war armies off a king hunt still answers
/// the first alarm at home. An open Scope is needed
static CvCivArmy::EndReason ReviewSiege(const CvCivArmy& kArmy, const CvPlayer& kPlayer, CvCity& kCity, const FieldArmy::Ways& kWays)
{
	const bool bWarArmies = kPlayer.GetMilitaryAI()->UsesWarArmies();
	if(!bWarArmies && kArmy.eGoal == CvCivArmy::GOAL_KING_CITY && (!CvMilitaryAI::PlansBarbarianSieges() || kPlayer.GetMilitaryAI()->IsNeededAtHome()))
		return CvCivArmy::END_HOME;
	const int iTurn = GC.getGame().getGameTurn();
	if(iTurn - kArmy.iStartTurn > GC.getSP_ARMY_MAX_TURNS())
		return CvCivArmy::END_STALLED;

	const CvFieldArmy& kPlan = kArmy.kPlan;
	if(bWarArmies && kPlan.ePhase == CvFieldArmy::PHASE_ATTACK && iTurn - kArmy.iLastGainTurn >= max(1, GC.getSP_ARMY_STALL_TURNS()))
		return CvCivArmy::END_STALLED;
	if(StrengthLeft(kPlan) * 100 < (__int64)kArmy.iStartStrength * GC.getSP_ARMY_LOSS_PERCENT())
		return CvCivArmy::END_LOSSES;
	if(kPlan.ePhase == CvFieldArmy::PHASE_ATTACK && FieldArmy::EstimateSiege(kPlan, kPlan.viUnits, kCity, kWays, 0) >= FieldArmy::NEVER)
		return CvCivArmy::END_LOSSES;
	return CvCivArmy::END_NONE;
}

//	--------------------------------------------------------------------------------
CvCivArmies::CvCivArmies()
	: m_pPlayer(NULL)
	, m_iNextID(1)
	, m_kRules()
	, m_kTurn()
	, m_bActing(false)
	, m_iOrderingUnit(-1)
	, m_iEstimates(0)
	, m_iEstimateTurn(-1)
{
}

//	--------------------------------------------------------------------------------
/// Whose armies these are. Called when a game begins and before one is loaded
void CvCivArmies::Init(CvPlayer* pPlayer)
{
	m_pPlayer = pPlayer;
	Reset();
}

//	--------------------------------------------------------------------------------
/// No armies, and none has ever been
void CvCivArmies::Reset()
{
	m_vArmies.clear();
	m_iNextID = 1;
	m_mRestingTargets.clear();
	m_mReturning.clear();
	m_viCommanded.clear();
	FieldArmy::Reset(m_kTurn);
	m_bActing = false;
	m_iOrderingUnit = -1;
	m_iEstimates = 0;
	m_iEstimateTurn = -1;
}

//	--------------------------------------------------------------------------------
/// The block of the field armies in a save. It has a version of its own: a later one adds fields to the end of a record
void CvCivArmies::Read(FDataStream& kStream)
{
	Reset();
	uint uiVersion = 0;
	int iCount = 0;
	kStream >> uiVersion >> m_iNextID >> iCount;
	CvAssertMsg(uiVersion >= 1 && uiVersion <= 5, "The field armies were saved by a newer version of the game core");
	// CvPlayer reads the military AI before its cities and units. Check living ids when they first act
	const bool bWithdraw = SP_SMART_WAR_AI_ON && GC.getSP_ARMY_WARS() > 0;
	for(int i = 0; i < iCount; i++)
	{
		CvCivArmy kArmy;
		CvFieldArmy& kPlan = kArmy.kPlan;
		int iGoal = CvCivArmy::GOAL_CITY;
		int iStrategy = CvFieldArmy::STRATEGY_GATHER;
		int iPhase = CvFieldArmy::PHASE_MARCH;
		int iEnemy = NO_PLAYER;
		int iUnits = 0;
		kStream >> kArmy.iID >> iGoal >> kArmy.iStartTurn >> kArmy.iStartUnits >> kArmy.iStartStrength >> kArmy.iLost >> kArmy.iHomeCityID;
		kStream >> kArmy.iLastGainTurn >> kArmy.iLastTargetDamage >> kArmy.iTargetPlot;
		kStream >> iStrategy >> iPhase >> iEnemy >> kPlan.iCityID >> kPlan.iLandMeeting >> kPlan.iSeaMeeting >> kPlan.iPhaseTurn >> kPlan.iMarchUntil;
		kStream >> kPlan.iMeetingTurn >> kPlan.iCommitUntil >> kPlan.iStrength >> kPlan.iNextTurn >> iUnits;
		for(int iUnit = 0; iUnit < iUnits; iUnit++)
		{
			int iUnitID = -1;
			kStream >> iUnitID;
			kPlan.viUnits.push_back(iUnitID);
		}
		if(uiVersion >= 2)
			kStream >> kArmy.iHoldTurns >> kArmy.iLastHoldTurn;
		if(uiVersion >= 4)
			kStream >> kArmy.iLastHomeAlarm >> kArmy.iBestTargetDamage;
		else
			kArmy.iBestTargetDamage = kArmy.iLastTargetDamage;
		if(uiVersion >= 5)
		{
			int iWounded = 0;
			kStream >> kArmy.iWoundedTurn >> iWounded;
			for(int j = 0; j < iWounded; j++)
			{
				int iUnitID = -1;
				kStream >> iUnitID;
				if(bWithdraw && kPlan.HasUnit(iUnitID))
					kArmy.viWounded.push_back(iUnitID);
			}
			if(kArmy.viWounded.empty())
				kArmy.iWoundedTurn = -1;
		}
		kArmy.eGoal = (CvCivArmy::Goal)iGoal;
		kPlan.eStrategy = (CvFieldArmy::Strategy)iStrategy;
		kPlan.ePhase = (CvFieldArmy::Phase)iPhase;
		kPlan.eEnemy = (PlayerTypes)iEnemy;
		// The plan alone identifies landings and fleets. Units have not been read yet
		if(kArmy.eGoal == CvCivArmy::GOAL_CITY)
		{
			if(!bWithdraw)
				continue;
			if(GC.getSP_ARMY_SHIPS() < 2 && (kPlan.iCommitUntil == CvFieldArmy::LANDING || (kPlan.iLandMeeting < 0 && kPlan.iSeaMeeting >= 0)))
				continue;
			if(GC.getSP_ARMY_SHIPS() <= 0)
				kPlan.iSeaMeeting = -1;
		}
		// Consume the whole record even when the new game settings turn raids off
		if(kArmy.eGoal == CvCivArmy::GOAL_RAID && (!bWithdraw || GC.getSP_ARMY_RAIDS() <= 0 || kPlan.eStrategy != CvFieldArmy::STRATEGY_RAID))
			continue;
		if(iEnemy >= 0 && iEnemy < MAX_PLAYERS)
			m_vArmies.push_back(kArmy);
	}
	if(uiVersion >= 3)
	{
		int iTargets = 0;
		kStream >> iTargets;
		for(int i = 0; i < iTargets; i++)
		{
			int iEnemy = NO_PLAYER, iCityID = -1, iTurn = -1;
			kStream >> iEnemy >> iCityID >> iTurn;
			if(iEnemy >= 0 && iEnemy < MAX_PLAYERS && iCityID >= 0)
				m_mRestingTargets[std::make_pair((PlayerTypes)iEnemy, iCityID)] = iTurn;
		}
	}
	if(uiVersion >= 5)
	{
		int iReturning = 0;
		kStream >> iReturning;
		for(int i = 0; i < iReturning; i++)
		{
			int iUnitID = -1;
			Return kTrip;
			kStream >> iUnitID >> kTrip.iHomeCityID >> kTrip.iStartTurn >> kTrip.iLastOrderTurn >> kTrip.iBlockedTurns;
			if(bWithdraw && iUnitID >= 0 && FindOfUnit(iUnitID) == NULL)
				m_mReturning[iUnitID] = kTrip;
		}
	}
	Rebuild();
}

//	--------------------------------------------------------------------------------
/// The player has now read the units. A lower naval setting can release individual soldiers as well as whole expeditions
void CvCivArmies::OnUnitsLoaded()
{
	const int iShips = GC.getSP_ARMY_SHIPS();
	if(iShips >= 2 || !HasWork())
		return;
	for(size_t i = m_vArmies.size(); i-- > 0;)
	{
		CvCivArmy& kArmy = m_vArmies[i];
		if(kArmy.eGoal != CvCivArmy::GOAL_CITY)
			continue;
		std::vector<int>& viUnits = kArmy.kPlan.viUnits;
		for(size_t j = viUnits.size(); j-- > 0;)
		{
			const CvUnit* pUnit = m_pPlayer->getUnit(viUnits[j]);
			if(pUnit != NULL && (pUnit->isEmbarked() || (iShips <= 0 && FieldArmy::IsShip(*pUnit))))
				Release(viUnits[j]);
		}
		if(viUnits.empty())
			m_vArmies.erase(m_vArmies.begin() + i);
	}
	for(Returning::iterator it = m_mReturning.begin(); it != m_mReturning.end();)
	{
		const CvUnit* pUnit = m_pPlayer->getUnit(it->first);
		if(pUnit == NULL || pUnit->isDelayedDeath() || pUnit->isEmbarked() || (iShips <= 0 && FieldArmy::IsShip(*pUnit)))
			m_mReturning.erase(it++);
		else
			++it;
	}
	Rebuild();
}

//	--------------------------------------------------------------------------------
void CvCivArmies::Write(FDataStream& kStream) const
{
	const uint uiVersion = 5;
	int iCount = 0;
	for(size_t i = 0; i < m_vArmies.size(); i++)
	{
		if(m_vArmies[i].eEnded == CvCivArmy::END_NONE)
			iCount++;
	}
	kStream << uiVersion << m_iNextID << iCount;
	for(size_t i = 0; i < m_vArmies.size(); i++)
	{
		const CvCivArmy& kArmy = m_vArmies[i];
		const CvFieldArmy& kPlan = kArmy.kPlan;
		if(kArmy.eEnded != CvCivArmy::END_NONE)
			continue;
		kStream << kArmy.iID << (int)kArmy.eGoal << kArmy.iStartTurn << kArmy.iStartUnits << kArmy.iStartStrength << kArmy.iLost << kArmy.iHomeCityID;
		kStream << kArmy.iLastGainTurn << kArmy.iLastTargetDamage << kArmy.iTargetPlot;
		kStream << (int)kPlan.eStrategy << (int)kPlan.ePhase << (int)kPlan.eEnemy << kPlan.iCityID << kPlan.iLandMeeting << kPlan.iSeaMeeting << kPlan.iPhaseTurn << kPlan.iMarchUntil;
		kStream << kPlan.iMeetingTurn << kPlan.iCommitUntil << kPlan.iStrength << kPlan.iNextTurn << (int)kPlan.viUnits.size();
		for(size_t iUnit = 0; iUnit < kPlan.viUnits.size(); iUnit++)
		{
			kStream << kPlan.viUnits[iUnit];
		}
		kStream << kArmy.iHoldTurns << kArmy.iLastHoldTurn;
		kStream << kArmy.iLastHomeAlarm << kArmy.iBestTargetDamage;
		kStream << kArmy.iWoundedTurn << (int)kArmy.viWounded.size();
		for(size_t j = 0; j < kArmy.viWounded.size(); j++)
		{
			kStream << kArmy.viWounded[j];
		}
	}

	// A player with no armies may have gone many turns without a review
	const int iFirst = FirstRestingTurn();
	int iTargets = 0;
	for(RestingTargets::const_iterator it = m_mRestingTargets.begin(); it != m_mRestingTargets.end(); ++it)
	{
		if(it->second >= iFirst)
			iTargets++;
	}
	kStream << iTargets;
	for(RestingTargets::const_iterator it = m_mRestingTargets.begin(); it != m_mRestingTargets.end(); ++it)
	{
		if(it->second >= iFirst)
			kStream << (int)it->first.first << it->first.second << it->second;
	}
	int iReturning = 0;
	for(Returning::const_iterator it = m_mReturning.begin(); it != m_mReturning.end(); ++it)
	{
		const CvUnit* pUnit = m_pPlayer->getUnit(it->first);
		if(pUnit != NULL && !pUnit->isDelayedDeath())
			iReturning++;
	}
	kStream << iReturning;
	for(Returning::const_iterator it = m_mReturning.begin(); it != m_mReturning.end(); ++it)
	{
		const CvUnit* pUnit = m_pPlayer->getUnit(it->first);
		if(pUnit == NULL || pUnit->isDelayedDeath())
			continue;
		const Return& kTrip = it->second;
		kStream << it->first << kTrip.iHomeCityID << kTrip.iStartTurn << kTrip.iLastOrderTurn << kTrip.iBlockedTurns;
	}
}

//	--------------------------------------------------------------------------------
/// May this player have field armies at all?
bool CvCivArmies::IsActive(const CvPlayer& kPlayer)
{
	return SP_SMART_WAR_AI_ON && kPlayer.isMajorCiv() && kPlayer.isAlive() && !kPlayer.isHuman();
}

//	--------------------------------------------------------------------------------
/// Does a field army command this unit? When a human takes the place of an AI player, the units are his
bool CvCivArmies::IsCommanded(const CvUnit& kUnit)
{
	if(!SP_SMART_WAR_AI_ON)
		return false;
	const CvPlayer& kPlayer = GET_PLAYER(kUnit.getOwner());
	const std::vector<int>& viCommanded = kPlayer.GetMilitaryAI()->GetArmies()->m_viCommanded;
	return !viCommanded.empty() && std::binary_search(viCommanded.begin(), viCommanded.end(), kUnit.GetID()) && IsActive(kPlayer);
}

//	--------------------------------------------------------------------------------
/// Could this unit join a field army of its owner? It is alive, it fights on land or at sea and is not bound to its place, and nobody else gives
/// it orders: no field army, no army of an operation and no province. Start and Reinforce take nobody else. Whether its owner may have armies at
/// all is not asked here (IsActive)
/// bOnTheMove: also a unit that has not finished its last move. It cannot join now, but it is still at home
bool CvCivArmies::IsFreeToJoin(const CvUnit& kUnit, bool bOnTheMove)
{
	if(kUnit.isDelayedDeath() || kUnit.plot() == NULL)
		return false;
	if(!kUnit.IsCombatUnit() || kUnit.IsImmobile() || (kUnit.getDomainType() != DOMAIN_LAND && kUnit.getDomainType() != DOMAIN_SEA))
		return false;
	return !IsCommanded(kUnit) && !HasOtherOrders(kUnit) && (bOnTheMove || !HasPendingMission(kUnit));
}

//	--------------------------------------------------------------------------------
/// All armies of this player plan and act. False = a fight is on screen: call again in the next update of the same turn.
/// A move can set off an event, and a script may answer it with a call for the mind. The body then still holds plans and ways, so until it is back
/// no list of armies grows or shrinks and no way is forgotten: Start, Reinforce and Estimate refuse. End, Release and OnUnitReplaced may come at any
/// time: they leave every record where it is, and the body looks for the army and the unit again after each order
bool CvCivArmies::DoTurn()
{
	if(m_bActing)
		return false;
	// Guard the shared field-army module here too, including after loading a save with Smart War off.
	if(!m_pPlayer || !IsActive(*m_pPlayer) || !HasWork())
		return true;
	m_bActing = true;
	bool bDone = FieldArmy::DoTurn(*this);
	m_iOrderingUnit = -1;
	if(bDone && !m_mReturning.empty())
	{
		const FieldArmy::Scope kScope(*this);
		bDone = ReturnHome();
		FieldArmy::ForgetWays(m_kTurn);
	}
	m_bActing = false;
	return bDone;
}

//	--------------------------------------------------------------------------------
//	FOR THE MIND
//	--------------------------------------------------------------------------------

/// Can this ship reach both the city and the common meeting place? For both kinds of meeting GetWay checks
/// the seed against the known map. A real terrain-entry check also asks about present conditions in the fog
static bool CanSupportSiege(const CvUnit& kShip, const CvCity& kCity, int iSeaMeeting)
{
	const CvPlot* pMeeting = GC.getMap().plotByIndex(iSeaMeeting);
	if(!kShip.IsCanAttack() || kShip.IsImmobile() || kShip.GetCurrHitPoints() <= 0 || kShip.isEmbarked() || kShip.isCargo() || kShip.hasCargo() ||
	        kShip.getUnitInfo().IsRangeAttackOnlyInDomain())
		return false;
	if(pMeeting == NULL || !FieldArmy::Owner().CanPass(kShip, *pMeeting) || !pMeeting->isShallowWater() ||
	        !kShip.plot()->isWater() || pMeeting->getArea() != kShip.getArea())
		return false;
	const int iHere = kShip.plot()->GetPlotIndex();
	const std::vector<int>& viCity = FieldArmy::GetWay(kShip, *kCity.plot());
	return viCity[iHere] >= 0 && viCity[iSeaMeeting] >= 0 && FieldArmy::GetWay(kShip, *pMeeting)[iHere] >= 0;
}

//	--------------------------------------------------------------------------------
/// A landing stays a landing when its first soldiers reach the far shore. The middle alone can get there before the last transport
static bool NeedsPassage(const CvFieldArmy& kPlan, const CvCity& kCity)
{
	if(FieldArmy::IsOverseas(kPlan, kCity))
		return true;
	for(size_t i = 0; i < kPlan.viUnits.size(); i++)
	{
		const CvUnit* pUnit = FieldArmy::FindUnit(kPlan.viUnits[i]);
		if(pUnit != NULL && !FieldArmy::IsShip(*pUnit) && (pUnit->isEmbarked() || pUnit->getArea() != kCity.getArea()))
			return true;
	}
	return false;
}

//	--------------------------------------------------------------------------------
/// A landing needs both ways until everybody is ashore. A fleet never borrows a land route
static bool MeasureExpedition(CvFieldArmy& kPlan, const CvCity& kCity, FieldArmy::Ways& kWays, bool bStarting)
{
	if(bStarting && FieldArmy::Rules().bNavalInvasion && kPlan.eStrategy == CvFieldArmy::STRATEGY_INVADE &&
	        kCity.getOwner() < MAX_MAJOR_CIVS && NeedsPassage(kPlan, kCity))
		kPlan.iCommitUntil = CvFieldArmy::LANDING;
	const bool bCross = kPlan.iCommitUntil == CvFieldArmy::LANDING && (bStarting || NeedsPassage(kPlan, kCity));
	FieldArmy::MeasureWaysOfArmy(kPlan, kWays, bCross);
	const int iWays = FieldArmy::GetWaysTo(kPlan, kCity, kWays);
	return bCross ? iWays == (FieldArmy::GO_BY_LAND | FieldArmy::GO_BY_SEA) : iWays != 0;
}

//	--------------------------------------------------------------------------------
/// Take an operation's or province's units out of the list before a review or the next order
static void ReleaseOtherOrders(CvCivArmies& kArmies, const CvFieldArmy& kPlan)
{
	for(size_t i = kPlan.viUnits.size(); i-- > 0;)
	{
		const CvUnit* pUnit = FieldArmy::FindUnit(kPlan.viUnits[i]);
		if(pUnit != NULL && HasOtherOrders(*pUnit))
			kArmies.Release(pUnit->GetID());
	}
}

//	--------------------------------------------------------------------------------
/// An escort only has to reach the water meeting. There need not be a single water plot next to the city
static bool CanCoverLanding(const CvUnit& kShip, int iSeaMeeting)
{
	const CvPlot* pMeeting = GC.getMap().plotByIndex(iSeaMeeting);
	return pMeeting != NULL && FieldArmy::Owner().CanPass(kShip, *pMeeting) && pMeeting->isShallowWater() &&
	        kShip.IsCanAttack() && !kShip.IsImmobile() && !kShip.isCargo() && !kShip.hasCargo() &&
	        kShip.getArea() == pMeeting->getArea() &&
	        FieldArmy::GetWay(kShip, *pMeeting)[kShip.plot()->GetPlotIndex()] >= 0;
}

//	--------------------------------------------------------------------------------
/// An army must have somebody to take the city even after a fight or a change of orders
static bool CanOccupy(const CvUnit& kUnit)
{
	return kUnit.GetCurrHitPoints() > 0 && !kUnit.IsImmobile() && !kUnit.isCargo() &&
	        kUnit.IsCanAttackWithMove() && !kUnit.isNoCapture() && FieldArmy::HealthOf(kUnit) >= GC.getSP_ARMY_RETREAT_PERCENT();
}

//	--------------------------------------------------------------------------------
/// Check both meetings against each member, including the last transport. Once ashore the soldiers can finish without ships
static bool CanContinueExpedition(const CvFieldArmy& kPlan, const CvCity& kCity, bool bStarting)
{
	const bool bLanding = kPlan.iCommitUntil == CvFieldArmy::LANDING;
	const bool bCross = bLanding && (bStarting || NeedsPassage(kPlan, kCity));
	const CvPlot* pLand = GC.getMap().plotByIndex(kPlan.iLandMeeting);
	if(bLanding && (pLand == NULL || !FieldArmy::Owner().KnowsPlot(*pLand) || pLand->isWater() || pLand->getArea() != kCity.getArea()))
		return false;

	int iLand = 0;
	bool bCapturer = false;
	int iEscorts = 0;
	for(size_t i = 0; i < kPlan.viUnits.size(); i++)
	{
		const CvUnit* pUnit = FieldArmy::FindUnit(kPlan.viUnits[i]);
		if(pUnit == NULL)
			return false;
		if(bStarting && (!CvCivArmies::IsFreeToJoin(*pUnit) || !pUnit->canMove() || pUnit->TurnProcessed() || pUnit->hasMoved() ||
		        pUnit->isOutOfAttacks() || pUnit->isEmbarked() ||
		        FieldArmy::HealthOf(*pUnit) < GC.getSP_ARMY_RETURN_PERCENT()))
			return false;
		if(FieldArmy::IsShip(*pUnit))
		{
			if(bLanding)
			{
				if(!CanCoverLanding(*pUnit, kPlan.iSeaMeeting))
					return false;
				if(FieldArmy::HealthOf(*pUnit) >= GC.getSP_ARMY_RETREAT_PERCENT())
					iEscorts++;
			}
			else
			{
				if(!CanSupportSiege(*pUnit, kCity, kPlan.iSeaMeeting))
					return false;
				bCapturer = bCapturer || CanOccupy(*pUnit);
			}
			continue;
		}
		if(!bLanding || pUnit->isCargo() || (bCross && !pUnit->CanEverEmbark()) ||
		        !FieldArmy::Owner().CanPass(*pUnit, *pLand) ||
		        FieldArmy::GetWay(*pUnit, *pLand)[pUnit->plot()->GetPlotIndex()] < 0 ||
		        FieldArmy::GetWay(*pUnit, *kCity.plot())[pLand->GetPlotIndex()] < 0)
			return false;
		iLand++;
		bCapturer = bCapturer || CanOccupy(*pUnit);
	}
	if(bCross && iEscorts < (bStarting ? CvCivArmy::EscortsNeeded(iLand) : 1))
		return false;
	return bCapturer && (!bStarting || !bLanding || iLand >= max(1, GC.getSP_ARMY_MIN_UNITS()));
}

//	--------------------------------------------------------------------------------
/// The middle of the army can have a route that another soldier cannot follow. Check the complete offer and its capturer
static bool CanMeetForSiege(const CvFieldArmy& kPlan, const CvCity& kCity, int iOffered)
{
	const CvPlot* pLand = GC.getMap().plotByIndex(kPlan.iLandMeeting);
	if((int)kPlan.viUnits.size() != iOffered)
		return false;
	if(kPlan.iCommitUntil == CvFieldArmy::LANDING || FieldArmy::Owner().IsSeaArmy(kPlan))
		return CanContinueExpedition(kPlan, kCity, true);
	if(pLand == NULL || !FieldArmy::Owner().KnowsPlot(*pLand) || pLand->isWater() || pLand->getArea() != kCity.getArea())
		return false;
	bool bCapturer = false;
	for(size_t i = 0; i < kPlan.viUnits.size(); i++)
	{
		const CvUnit* pUnit = FieldArmy::FindUnit(kPlan.viUnits[i]);
		if(pUnit == NULL)
			return false;
		if(FieldArmy::IsShip(*pUnit))
		{
			if(FieldArmy::Rules().bCoastalSupport && !CanSupportSiege(*pUnit, kCity, kPlan.iSeaMeeting))
				return false;
		}
		else
		{
			const int iHere = pUnit->plot()->GetPlotIndex();
			if(pUnit->isEmbarked() || pUnit->isCargo() || pUnit->getArea() != pLand->getArea() ||
			        !FieldArmy::Owner().CanPass(*pUnit, *pLand) ||
			        FieldArmy::GetWay(*pUnit, *pLand)[iHere] < 0)
				return false;
			const std::vector<int>& viCity = FieldArmy::GetWay(*pUnit, *kCity.plot());
			if(viCity[iHere] < 0 || viCity[kPlan.iLandMeeting] < 0)
				return false;
		}
		bCapturer = bCapturer || CanOccupy(*pUnit);
	}
	return bCapturer;
}

namespace
{
	/// An offer has its own short-lived routes. Only open it after rejecting requests nested inside an order
	struct OfferWays
	{
		CvArmyTurn& kTurn;
		explicit OfferWays(CvArmyTurn& k) : kTurn(k) { FieldArmy::ForgetWays(kTurn); }
		~OfferWays() { FieldArmy::ForgetWays(kTurn); }
	};
}

//	--------------------------------------------------------------------------------
/// These units set out for a city as one army. The id of the army, or 0 if it cannot start: one of the units is not free, the city has never
/// been seen or belongs to nobody they are at war with, no way that they know leads there, or the armies of this player are acting just now.
/// A player has no more than SP_ARMY_MAX armies under way, whatever they are after, and never two for the same city.
/// Nobody asks here whether they are strong enough
int CvCivArmies::Start(CvCivArmy::Goal eGoal, CvFieldArmy::Strategy eStrategy, CvCity& kTarget, const std::vector<int>& viUnits, int iHomeCityID)
{
	if(m_bActing || m_pPlayer == NULL || !IsActive(*m_pPlayer) || eStrategy == CvFieldArmy::STRATEGY_GATHER)
		return 0;
	if(eGoal == CvCivArmy::GOAL_RAID && eStrategy != CvFieldArmy::STRATEGY_RAID)
		return 0;
	if(!KnowsCity(kTarget) || !GET_TEAM(m_pPlayer->getTeam()).isAtWar(kTarget.getTeam()))
		return 0;
	if(CountRunning() >= GC.getSP_ARMY_MAX() || FindOfTarget(kTarget) != NULL || IsRestingTarget(kTarget))
		return 0;

	const FieldArmy::Scope kScope(*this);
	const OfferWays kOffer(m_kTurn);
	CvCivArmy kArmy;
	CvFieldArmy& kPlan = kArmy.kPlan;
	for(size_t i = 0; i < viUnits.size(); i++)
	{
		if(FindRecruit(viUnits[i]) == NULL)
			return 0;
		if(!kPlan.HasUnit(viUnits[i]))
			kPlan.viUnits.push_back(viUnits[i]);
	}
	kPlan.eStrategy = eStrategy;
	FieldArmy::Ways kWays;
	if(m_kRules.bNavalInvasion)
	{
		kPlan.eEnemy = kTarget.getOwner();
		kPlan.iCityID = kTarget.GetID();
	}
	if(!MeasureExpedition(kPlan, kTarget, kWays, eGoal == CvCivArmy::GOAL_CITY))
		return 0;
	const int iOffered = (int)kPlan.viUnits.size();
	FieldArmy::MarchTo(kPlan, kTarget, kWays);
	if(eGoal == CvCivArmy::GOAL_CITY && m_pPlayer->GetMilitaryAI()->UsesWarArmies() && !CanMeetForSiege(kPlan, kTarget, iOffered))
		return 0;
	if(kPlan.viUnits.empty())
		return 0;

	for(size_t i = 0; i < kPlan.viUnits.size(); i++)
	{
		kPlan.iStrength += FieldArmy::StrengthOf(*FieldArmy::FindUnit(kPlan.viUnits[i]));
	}
	kArmy.iID = m_iNextID++;
	kArmy.eGoal = eGoal;
	kArmy.iStartTurn = GC.getGame().getGameTurn();
	kArmy.iStartUnits = (int)kPlan.viUnits.size();
	kArmy.iStartStrength = kPlan.iStrength;
	kArmy.iHomeCityID = (m_pPlayer->getCity(iHomeCityID) != NULL) ? iHomeCityID : -1;
	kArmy.iLastGainTurn = kArmy.iStartTurn;
	kArmy.iLastTargetDamage = GetKnownDamage(kTarget);
	kArmy.iTargetPlot = kTarget.plot()->GetPlotIndex();
	EraseEnded();
	m_vArmies.push_back(kArmy);
	Rebuild();
	CvSiegeLog::Begin(CvSiegeLog::WHO_ARMY, m_pPlayer->GetID(), kArmy.iID, kTarget, kPlan.eStrategy, kArmy.iStartUnits, kPlan.iStrength);
	return kArmy.iID;
}

//	--------------------------------------------------------------------------------
/// Only a live escort of this army can take a casualty back. End may be called outside a body turn
static bool Covers(const CvUnit& kShip, const CvUnit& kTroop)
{
	return FieldArmy::IsShip(kShip) && kShip.IsCombatUnit() && kShip.IsCanAttack() && !kShip.IsImmobile() &&
	        !HasOtherOrders(kShip) && kShip.plot()->isShallowWater() && FieldArmy::HealthOf(kShip) >= GC.getSP_ARMY_RETREAT_PERCENT() &&
	        kTroop.isEmbarked() && !HasOtherOrders(kTroop) && FieldArmy::DistanceTo(kShip, *kTroop.plot()) <= 1;
}

//	--------------------------------------------------------------------------------
/// Can the ship leave with this casualty without uncovering somebody else?
static bool GuardsOthers(const CvPlayer& kPlayer, const CvFieldArmy& kPlan, const CvUnit& kShip, const CvUnit* pLeaving)
{
	for(size_t i = 0; i < kPlan.viUnits.size(); i++)
	{
		const CvUnit* pUnit = kPlayer.getUnit(kPlan.viUnits[i]);
		if(pUnit == NULL || pUnit == pLeaving || pUnit->isDelayedDeath() || pUnit->plot() == NULL || !pUnit->isEmbarked() || !Covers(kShip, *pUnit))
			continue;
		if(pLeaving == NULL)
			return true;
		bool bOther = false;
		for(size_t j = 0; j < kPlan.viUnits.size() && !bOther; j++)
		{
			const CvUnit* pOther = kPlayer.getUnit(kPlan.viUnits[j]);
			bOther = pOther != NULL && pOther != &kShip && !pOther->isDelayedDeath() && pOther->plot() != NULL && Covers(*pOther, *pUnit);
		}
		if(!bOther)
			return true;
	}
	return false;
}

//	--------------------------------------------------------------------------------
/// The army gets no orders any more. After a failed siege or a raid the survivors go home together. The record goes at the end of the turn
void CvCivArmies::End(int iArmyID, CvCivArmy::EndReason eWhy)
{
	CvCivArmy* pArmy = FindRunning(m_vArmies, iArmyID);
	if(pArmy == NULL || eWhy == CvCivArmy::END_NONE)
		return;
	pArmy->eEnded = eWhy;
	if(WithdrawFromTarget(eWhy) && m_pPlayer->GetMilitaryAI()->UsesWarArmies())
	{
		RestTarget(pArmy->kPlan);
		for(size_t i = 0; i < pArmy->kPlan.viUnits.size(); i++)
		{
			const int iUnitID = pArmy->kPlan.viUnits[i];
			const CvUnit* pUnit = m_pPlayer->getUnit(iUnitID);
			const bool bEscort = pArmy->kPlan.iCommitUntil == CvFieldArmy::LANDING && pUnit != NULL && !pUnit->isDelayedDeath() &&
			        pUnit->plot() != NULL && FieldArmy::IsShip(*pUnit) && GuardsOthers(*m_pPlayer, pArmy->kPlan, *pUnit, NULL);
			SendHome(iUnitID, pArmy->iHomeCityID, bEscort);
		}
	}
	Rebuild();
	const CvFieldArmy& kPlan = pArmy->kPlan;
	CvSiegeLog::End(CvSiegeLog::WHO_ARMY, m_pPlayer->GetID(), iArmyID, kPlan.eEnemy, kPlan.iCityID, CountLiving(*m_pPlayer, kPlan.viUnits), kPlan.iStrength, (int)eWhy);
}

//	--------------------------------------------------------------------------------
/// Keep one entry per target. Forget expired entries before adding any, even if there has been no army for a long time
void CvCivArmies::RestTarget(const CvFieldArmy& kPlan)
{
	const int iFirst = FirstRestingTurn();
	for(RestingTargets::iterator it = m_mRestingTargets.begin(); it != m_mRestingTargets.end();)
	{
		if(it->second < iFirst)
			m_mRestingTargets.erase(it++);
		else
			++it;
	}
	m_mRestingTargets[std::make_pair(kPlan.eEnemy, kPlan.iCityID)] = GC.getGame().getGameTurn();
}

//	--------------------------------------------------------------------------------
/// A withdrawal keeps us away from that enemy's city for a while, whether or not another army is acting
bool CvCivArmies::IsRestingTarget(const CvCity& kCity) const
{
	if(m_mRestingTargets.empty() || !m_pPlayer->GetMilitaryAI()->UsesWarArmies())
		return false;
	RestingTargets::const_iterator it = m_mRestingTargets.find(std::make_pair(kCity.getOwner(), kCity.GetID()));
	return it != m_mRestingTargets.end() && it->second >= FirstRestingTurn();
}

//	--------------------------------------------------------------------------------
/// Collect free units with a way to the meeting place. A group joins together or nobody joins
int CvCivArmies::Reinforce(int iArmyID, const std::vector<int>& viUnits, int iMinimum)
{
	CvCivArmy* pArmy = FindRunning(m_vArmies, iArmyID);
	if(m_bActing || pArmy == NULL || !IsCitySiege(*pArmy) || !IsActive(*m_pPlayer) || iMinimum < 1 || (int)viUnits.size() < iMinimum)
		return 0;

	const FieldArmy::Scope kScope(*this);
	FieldArmy::ForgetWays(m_kTurn);
	CvFieldArmy& kPlan = pArmy->kPlan;
	std::vector<int> viJoining;
	for(size_t i = 0; i < viUnits.size(); i++)
	{
		const CvUnit* pUnit = FindRecruit(viUnits[i]);
		if(pUnit == NULL || kPlan.HasUnit(viUnits[i]) || std::find(viJoining.begin(), viJoining.end(), viUnits[i]) != viJoining.end())
			continue;
		const CvPlot* pMeeting = GC.getMap().plotByIndex(FieldArmy::IsShip(*pUnit) ? kPlan.iSeaMeeting : kPlan.iLandMeeting);
		if(pMeeting == NULL || (m_kRules.bNavalInvasion && pArmy->eGoal == CvCivArmy::GOAL_CITY &&
		        (pUnit->isEmbarked() || pUnit->isCargo() || pUnit->getArea() != pMeeting->getArea() ||
		         (kPlan.iLandMeeting < 0 && !FieldArmy::IsShip(*pUnit)))) ||
		        FieldArmy::GetWay(*pUnit, *pMeeting)[pUnit->plot()->GetPlotIndex()] < 0)
			continue;
		viJoining.push_back(viUnits[i]);
		if(iMinimum > 1 && (int)viJoining.size() == iMinimum)
			break;
	}
	FieldArmy::ForgetWays(m_kTurn);
	if((int)viJoining.size() < iMinimum)
		return 0;
	kPlan.viUnits.insert(kPlan.viUnits.end(), viJoining.begin(), viJoining.end());
	Rebuild();
	return (int)viJoining.size();
}

//	--------------------------------------------------------------------------------
/// This unit leaves its army
void CvCivArmies::Release(int iUnitID)
{
	m_mReturning.erase(iUnitID);
	for(size_t i = 0; i < m_vArmies.size(); i++)
	{
		std::vector<int>& viUnits = m_vArmies[i].kPlan.viUnits;
		if(m_vArmies[i].eEnded == CvCivArmy::END_NONE)
		{
			viUnits.erase(std::remove(viUnits.begin(), viUnits.end(), iUnitID), viUnits.end());
			std::vector<int>& viWounded = m_vArmies[i].viWounded;
			viWounded.erase(std::remove(viWounded.begin(), viWounded.end(), iUnitID), viWounded.end());
			if(viWounded.empty())
				m_vArmies[i].iWoundedTurn = -1;
		}
	}
	Rebuild();
}

//	--------------------------------------------------------------------------------
/// The record of an army, also of one that ended in this turn, or NULL
const CvCivArmy* CvCivArmies::Find(int iArmyID) const
{
	for(size_t i = 0; i < m_vArmies.size(); i++)
	{
		if(m_vArmies[i].iID == iArmyID)
			return &m_vArmies[i];
	}
	return NULL;
}

//	--------------------------------------------------------------------------------
/// The army that commands this unit, or NULL
const CvCivArmy* CvCivArmies::FindOfUnit(int iUnitID) const
{
	for(size_t i = 0; i < m_vArmies.size(); i++)
	{
		if(m_vArmies[i].eEnded == CvCivArmy::END_NONE && m_vArmies[i].kPlan.HasUnit(iUnitID))
			return &m_vArmies[i];
	}
	return NULL;
}

//	--------------------------------------------------------------------------------
/// The army that is after this city, or NULL
const CvCivArmy* CvCivArmies::FindOfTarget(const CvCity& kCity) const
{
	for(size_t i = 0; i < m_vArmies.size(); i++)
	{
		const CvFieldArmy& kPlan = m_vArmies[i].kPlan;
		if(m_vArmies[i].eEnded == CvCivArmy::END_NONE && kPlan.eEnemy == kCity.getOwner() && kPlan.iCityID == kCity.GetID())
			return &m_vArmies[i];
	}
	return NULL;
}

//	--------------------------------------------------------------------------------
/// How many armies are under way. One that has ended does not count, though its record stays until the turn is over
int CvCivArmies::CountRunning() const
{
	int iCount = 0;
	for(size_t i = 0; i < m_vArmies.size(); i++)
	{
		if(m_vArmies[i].eEnded == CvCivArmy::END_NONE)
			iCount++;
	}
	return iCount;
}

//	--------------------------------------------------------------------------------
/// How many units are in armies
int CvCivArmies::CountUnits() const
{
	return (m_pPlayer != NULL) ? CountLiving(*m_pPlayer, m_viCommanded) : 0;
}

//	--------------------------------------------------------------------------------
/// In how many turns would these units take the city, from what this player sees? It is the body's number, and that may be more than
/// SP_ARMY_SIEGE_TURNS. Whoever is dead, foreign or no combat unit does not count. While the armies act nobody can tell: NEVER
int CvCivArmies::Estimate(const std::vector<int>& viUnits, CvCity& kTarget, int* piMarchTurns, bool* pbChecked)
{
	if(pbChecked != NULL)
		*pbChecked = false;
	if(piMarchTurns != NULL)
		*piMarchTurns = FieldArmy::NEVER;
	if(m_bActing || m_pPlayer == NULL || !IsActive(*m_pPlayer) || kTarget.getOwner() == m_pPlayer->GetID() || !KnowsCity(kTarget))
		return FieldArmy::NEVER;

	const int iTurn = GC.getGame().getGameTurn();
	if(m_iEstimateTurn != iTurn)
	{
		m_iEstimateTurn = iTurn;
		m_iEstimates = 0;
	}
	if(m_iEstimates >= GC.getSP_ARMY_MAX_ESTIMATES())
		return FieldArmy::NEVER;
	m_iEstimates++;
	if(pbChecked != NULL)
		*pbChecked = true;

	// A plan that nobody follows
	const FieldArmy::Scope kScope(*this);
	const OfferWays kOffer(m_kTurn);
	CvFieldArmy kPlan;
	kPlan.eStrategy = CvFieldArmy::STRATEGY_INVADE;
	kPlan.eEnemy = kTarget.getOwner();
	kPlan.iCityID = kTarget.GetID();
	for(size_t i = 0; i < viUnits.size(); i++)
	{
		const CvUnit* pUnit = FieldArmy::FindUnit(viUnits[i]);
		if(pUnit != NULL && pUnit->IsCombatUnit() && !kPlan.HasUnit(viUnits[i]))
			kPlan.viUnits.push_back(viUnits[i]);
	}
	FieldArmy::Ways kWays;
	if(!MeasureExpedition(kPlan, kTarget, kWays, true))
		return FieldArmy::NEVER;
	if(kTarget.getOwner() < MAX_MAJOR_CIVS && m_pPlayer->GetMilitaryAI()->UsesWarArmies())
	{
		const int iOffered = (int)kPlan.viUnits.size();
		FieldArmy::MarchTo(kPlan, kTarget, kWays);
		if(!CanMeetForSiege(kPlan, kTarget, iOffered))
			return FieldArmy::NEVER;
	}
	const int iMarchTurns = FieldArmy::GetMarchTurns(kPlan, kTarget, kWays);
	if(piMarchTurns != NULL)
		*piMarchTurns = iMarchTurns;
	return FieldArmy::EstimateSiege(kPlan, kPlan.viUnits, kTarget, kWays, iMarchTurns);
}

//	--------------------------------------------------------------------------------
/// Rank known cities by what our pillagers can see or remember. Keep only one target's ways at a time. A rich city behind
/// closed borders must not hide a poorer one we can reach. Start makes the final check from the middle of the column
void CvCivArmies::ConsiderRaid(std::vector<Target>& vTargets, const std::vector<int>& viRaiders)
{
	const int iNeeded = max(1, GC.getSP_ARMY_RAID_MIN_UNITS());
	if(m_bActing || (int)viRaiders.size() < iNeeded || CountRunning() != 0 || !m_pPlayer->GetMilitaryAI()->UsesWarArmies() || GC.getSP_ARMY_RAIDS() <= 0)
		return;

	const FieldArmy::Scope kScope(*this);
	for(size_t i = 0; i < vTargets.size(); i++)
	{
		vTargets[i].iWorth = FieldArmy::CountLootFor(viRaiders, *vTargets[i].pCity);
	}
	std::sort(vTargets.begin(), vTargets.end());
	for(size_t i = 0; i < vTargets.size() && vTargets[i].iWorth > 0; i++)
	{
		Target& kTarget = vTargets[i];
		CvCity& kCity = *kTarget.pCity;
		std::vector<std::pair<int, int> > vNear;
		for(size_t j = 0; j < viRaiders.size(); j++)
		{
			const CvUnit* pUnit = FindRecruit(viRaiders[j]);
			if(pUnit == NULL || pUnit->getArea() != kCity.getArea())
				continue;
			const int iDistance = FieldArmy::DistanceTo(*pUnit, *kCity.plot());
			if(iDistance <= GC.getSP_ARMY_RANGE())
				vNear.push_back(std::make_pair(iDistance, pUnit->GetID()));
		}
		if((int)vNear.size() < iNeeded)
			continue;
		std::sort(vNear.begin(), vNear.end());
		FieldArmy::ForgetWays(m_kTurn);
		kTarget.viUnits.clear();
		for(size_t j = 0; j < vNear.size() && (int)kTarget.viUnits.size() < iNeeded; j++)
		{
			const CvUnit* pUnit = FieldArmy::FindUnit(vNear[j].second);
			if(FieldArmy::GetWay(*pUnit, *kCity.plot())[pUnit->plot()->GetPlotIndex()] >= 0)
				kTarget.viUnits.push_back(pUnit->GetID());
		}
		FieldArmy::ForgetWays(m_kTurn);
		if((int)kTarget.viUnits.size() == iNeeded)
		{
			Start(CvCivArmy::GOAL_RAID, CvFieldArmy::STRATEGY_RAID, kCity, kTarget.viUnits, kTarget.iHomeCityID);
			return;
		}
	}
}

//	--------------------------------------------------------------------------------
/// A unit has a new id, because it was upgraded
void CvCivArmies::OnUnitReplaced(int iOldID, int iNewID)
{
	if(m_iOrderingUnit == iOldID)
		m_iOrderingUnit = iNewID;
	Returning::iterator it = m_mReturning.find(iOldID);
	if(it != m_mReturning.end() && iOldID != iNewID)
	{
		m_mReturning[iNewID] = it->second;
		m_mReturning.erase(it);
	}
	for(size_t i = 0; i < m_vArmies.size(); i++)
	{
		std::vector<int>& viUnits = m_vArmies[i].kPlan.viUnits;
		if(m_vArmies[i].eEnded == CvCivArmy::END_NONE)
		{
			std::replace(viUnits.begin(), viUnits.end(), iOldID, iNewID);
			std::vector<int>& viWounded = m_vArmies[i].viWounded;
			std::replace(viWounded.begin(), viWounded.end(), iOldID, iNewID);
		}
	}
	Rebuild();
}

//	--------------------------------------------------------------------------------
//	THE CIVILIZATION'S ANSWERS
//	They are the only eyes of its armies: they say what the player sees or has seen, and nothing else
//	--------------------------------------------------------------------------------

PlayerTypes CvCivArmies::GetPlayer() const
{
	return (m_pPlayer != NULL) ? m_pPlayer->GetID() : NO_PLAYER;
}

//	--------------------------------------------------------------------------------
/// The numbers of the civilizations. An army of theirs has no leader, so the leader's are those of the troops
const CvArmyRules& CvCivArmies::GetRules()
{
	m_kRules.iMeetingDistance = GC.getSP_ARMY_MEETING_DISTANCE();
	m_kRules.iMeetingTurns = GC.getSP_ARMY_MEETING_TURNS();
	m_kRules.iInvadeMinUnits = GC.getSP_ARMY_MIN_UNITS();
	m_kRules.iRaidMinUnits = GC.getSP_ARMY_RAID_MIN_UNITS();
	m_kRules.iSiegeTurns = GC.getSP_ARMY_SIEGE_TURNS();
	m_kRules.iDefenseRange = GC.getSP_ARMY_DEFENSE_RANGE();
	m_kRules.iMaxRange = GC.getSP_ARMY_RANGE();
	m_kRules.iRetreatPercent = GC.getSP_ARMY_RETREAT_PERCENT();
	m_kRules.iReturnPercent = GC.getSP_ARMY_RETURN_PERCENT();
	m_kRules.iLeaderRetreatPercent = m_kRules.iRetreatPercent;
	m_kRules.iLeaderReturnPercent = m_kRules.iReturnPercent;
	m_kRules.iAssaultSurplus = GC.getSP_ARMY_ASSAULT_SURPLUS();
	m_kRules.iStrikeMinPercent = GC.getSP_ARMY_STRIKE_MIN_PERCENT();
	m_kRules.bSeesAll = false;
	m_kRules.bGoesAnywhere = false;
	m_kRules.bCoastalSupport = m_pPlayer != NULL && m_pPlayer->GetMilitaryAI()->UsesWarArmies() && GC.getSP_ARMY_SHIPS() > 0;
	m_kRules.bNavalInvasion = m_kRules.bCoastalSupport && GC.getSP_ARMY_SHIPS() >= 2;
	return m_kRules;
}

//	--------------------------------------------------------------------------------
CvArmyTurn& CvCivArmies::GetTurn()
{
	return m_kTurn;
}

//	--------------------------------------------------------------------------------
void CvCivArmies::GetArmies(std::vector<int>& viArmies) const
{
	for(size_t i = 0; i < m_vArmies.size(); i++)
	{
		if(m_vArmies[i].eEnded == CvCivArmy::END_NONE)
			viArmies.push_back(m_vArmies[i].iID);
	}
}

//	--------------------------------------------------------------------------------
CvFieldArmy* CvCivArmies::FindArmy(int iArmyID, bool)
{
	CvCivArmy* pArmy = FindRunning(m_vArmies, iArmyID);
	return (pArmy != NULL) ? &pArmy->kPlan : NULL;
}

//	--------------------------------------------------------------------------------
const CvFieldArmy* CvCivArmies::FindArmyOf(const CvUnit& kUnit) const
{
	const CvCivArmy* pArmy = (kUnit.getOwner() == GetPlayer()) ? FindOfUnit(kUnit.GetID()) : NULL;
	return (pArmy != NULL) ? &pArmy->kPlan : NULL;
}

//	--------------------------------------------------------------------------------
/// A civilization's army has no leader
int CvCivArmies::GetLeader(const CvFieldArmy&) const
{
	return -1;
}

//	--------------------------------------------------------------------------------
void CvCivArmies::GetMembers(const CvFieldArmy& kArmy, std::vector<int>& viMembers) const
{
	for(size_t i = 0; i < kArmy.viUnits.size(); i++)
	{
		if(FieldArmy::FindUnit(kArmy.viUnits[i]) != NULL)
			viMembers.push_back(kArmy.viUnits[i]);
	}
}

//	--------------------------------------------------------------------------------
bool CvCivArmies::IsComrade(const CvUnit& kUnit, const CvUnit& kOther) const
{
	return kUnit.getOwner() == kOther.getOwner();
}

//	--------------------------------------------------------------------------------
/// A landing or coastal siege that lost its soldiers cannot turn into a fleet
bool CvCivArmies::IsSeaArmy(const CvFieldArmy& kArmy) const
{
	if(!m_kRules.bNavalInvasion || kArmy.eStrategy != CvFieldArmy::STRATEGY_INVADE ||
	        kArmy.iCommitUntil == CvFieldArmy::LANDING || kArmy.iLandMeeting >= 0 || kArmy.eEnemy >= MAX_MAJOR_CIVS)
		return false;
	bool bShip = false;
	for(size_t i = 0; i < kArmy.viUnits.size(); i++)
	{
		const CvUnit* pUnit = FieldArmy::FindUnit(kArmy.viUnits[i]);
		if(pUnit == NULL)
			continue;
		if(!FieldArmy::IsShip(*pUnit))
			return false;
		bShip = true;
	}
	return bShip;
}

//	--------------------------------------------------------------------------------
/// Nobody of an army stays at home. The distance is set too: a place that does not exist is far away
const CvPlot* CvCivArmies::GetHome(const CvFieldArmy&, const CvUnit&, int* piDistance) const
{
	if(piDistance != NULL)
		*piDistance = MAX_INT;
	return NULL;
}

//	--------------------------------------------------------------------------------
bool CvCivArmies::SeesUnit(const CvUnit& kUnit) const
{
	const TeamTypes eTeam = m_pPlayer->getTeam();
	return kUnit.plot()->isVisible(eTeam) && !kUnit.isInvisible(eTeam, false);
}

//	--------------------------------------------------------------------------------
bool CvCivArmies::KnowsCity(const CvCity& kCity) const
{
	return kCity.isRevealed(m_pPlayer->getTeam(), false);
}

//	--------------------------------------------------------------------------------
bool CvCivArmies::KnowsPlot(const CvPlot& kPlot) const
{
	return kPlot.isRevealed(m_pPlayer->getTeam());
}

//	--------------------------------------------------------------------------------
/// Closed borders stop an army. They are where this player saw them last: nobody tells him that a plot in the fog has a new owner
bool CvCivArmies::CanPass(const CvUnit& kUnit, const CvPlot& kPlot) const
{
	if(!KnowsPlot(kPlot))
		return false;
	const TeamTypes eTeam = m_pPlayer->getTeam();
	const PlayerTypes eOwner = kPlot.getRevealedOwner(eTeam);
	if(eOwner == NO_PLAYER)
		return true;
	const TeamTypes eOwnerTeam = GET_PLAYER(eOwner).getTeam();
	return eOwnerTeam == eTeam || GET_TEAM(eTeam).isAtWar(eOwnerTeam) || kUnit.canEnterTerritory(eOwnerTeam, false, false, false, eOwner);
}

//	--------------------------------------------------------------------------------
/// The damage of a city in sight, or what an army that is after it saw last
int CvCivArmies::GetKnownDamage(const CvCity& kCity) const
{
	if(kCity.plot()->isVisible(m_pPlayer->getTeam()))
		return kCity.getDamage();
	const CvCivArmy* pArmy = FindOfTarget(kCity);
	return (pArmy != NULL) ? pArmy->iLastTargetDamage : 0;
}

//	--------------------------------------------------------------------------------
/// Nobody knows who stands by a city out of sight, so an army expects guards as strong as the troops of its own player. How many a tribe
/// leaves by its cities is a rule of the game that everybody knows
int CvCivArmies::GetHiddenDefense(const CvCity& kCity, int iSeenDefenders) const
{
	if(kCity.plot()->isVisible(m_pPlayer->getTeam()))
		return 0;

	int iGuards = GC.getSP_ARMY_GUARDS_EXPECTED();
	if(kCity.getOwner() == BARBARIAN_PLAYER)
	{
		const std::vector<CvBarbarianTribes::Tribe>& vTribes = CvBarbarianTribes::GetTribes();
		for(size_t i = 0; i < vTribes.size(); i++)
		{
			const std::vector<int>& viHeld = vTribes[i].viHeld;
			if(vTribes[i].iCityID == kCity.GetID() || std::find(viHeld.begin(), viHeld.end(), kCity.GetID()) != viHeld.end())
				iGuards = CvBarbarianTribes::GetGuards(vTribes[i], kCity.GetID());
		}
	}

	__int64 iStrength = 0;
	int iUnits = 0;
	int iLoop = 0;
	for(const CvUnit* pUnit = m_pPlayer->firstUnit(&iLoop); pUnit != NULL; pUnit = m_pPlayer->nextUnit(&iLoop))
	{
		if(pUnit->getDomainType() == DOMAIN_LAND && pUnit->IsCanAttack() && !pUnit->isDelayedDeath())
		{
			iStrength += FieldArmy::StrengthOf(*pUnit);
			iUnits++;
		}
	}
	return (iUnits > 0) ? (int)max((__int64)0, iGuards * iStrength / iUnits - iSeenDefenders) : 0;
}

//	--------------------------------------------------------------------------------
/// A city may have changed hands or the war ended during an order, even in the middle of FOLLOW
CvCity* CvCivArmies::CheckTarget(CvCivArmy& kArmy)
{
	if(kArmy.eEnded != CvCivArmy::END_NONE)
		return NULL;
	CvCity* pCity = FieldArmy::GetTarget(kArmy.kPlan);
	if(pCity == NULL || pCity->getOwner() != kArmy.kPlan.eEnemy || pCity->plot() == NULL ||
	        pCity->plot()->GetPlotIndex() != kArmy.iTargetPlot || pCity->plot()->getPlotCity() != pCity)
		OnTargetGone(kArmy.kPlan);
	else if(!GET_TEAM(m_pPlayer->getTeam()).isAtWar(pCity->getTeam()))
		End(kArmy.iID, CvCivArmy::END_PEACE);
	else
		return pCity;
	return NULL;
}

//	--------------------------------------------------------------------------------
/// Check a returning combat update before the next order. A raid may be spent or an expedition may have lost its last escort or capturer
void CvCivArmies::BeforeOrders(int iArmyID)
{
	m_iOrderingUnit = -1;
	if(m_kTurn.iStage == FieldArmy::STAGE_PLANS)
		return;
	CvCivArmy* pArmy = FindRunning(m_vArmies, iArmyID);
	if(pArmy == NULL)
		return;
	const CvFieldArmy& kPlan = pArmy->kPlan;
	const bool bExpedition = m_kRules.bNavalInvasion && pArmy->eGoal == CvCivArmy::GOAL_CITY &&
	        (kPlan.iCommitUntil == CvFieldArmy::LANDING || kPlan.iLandMeeting < 0);
	const CvCity* pCity = CheckTarget(*pArmy);
	if(pCity == NULL)
		return;
	ReleaseOtherOrders(*this, kPlan);
	if(bExpedition)
	{
		if(RemoveFallen(*pArmy))
			Rebuild();
		const bool bLanding = kPlan.iCommitUntil == CvFieldArmy::LANDING;
		bool bCanTake = false;
		bool bEscort = false;
		bool bCross = false;
		for(size_t i = 0; i < kPlan.viUnits.size(); i++)
		{
			const CvUnit* pUnit = FieldArmy::FindUnit(kPlan.viUnits[i]);
			if(pUnit == NULL)
				continue;
			const bool bShip = FieldArmy::IsShip(*pUnit);
			if(bShip != bLanding && CanOccupy(*pUnit))
				bCanTake = true;
			if(bShip && pUnit->IsCanAttack() && FieldArmy::HealthOf(*pUnit) >= m_kRules.iRetreatPercent)
				bEscort = true;
			if(!bShip && (pUnit->isEmbarked() || pUnit->getArea() != pCity->getArea()))
				bCross = true;
		}
		if(!bCanTake || (bCross && !bEscort))
			End(iArmyID, CvCivArmy::END_LOSSES);
	}
	else if(pArmy->eGoal == CvCivArmy::GOAL_RAID && RaidSpent(*pArmy))
		End(iArmyID, CvCivArmy::END_LOSSES);
	if(m_kTurn.iUnit < m_kTurn.viUnits.size() && kPlan.HasUnit(m_kTurn.viUnits[m_kTurn.iUnit]))
		m_iOrderingUnit = m_kTurn.viUnits[m_kTurn.iUnit];
}

//	--------------------------------------------------------------------------------
/// Once per turn, before anybody of an army acts: does it go on, and does it attack?
void CvCivArmies::MakePlans(int iArmyID)
{
	CvCivArmy* pArmy = FindRunning(m_vArmies, iArmyID);
	if(pArmy == NULL)
		return;
	if(RemoveFallen(*pArmy))
		Rebuild();
	ReleaseOtherOrders(*this, pArmy->kPlan);
	CvCity* pCity = CheckTarget(*pArmy);
	if(pCity == NULL)
		return;
	const bool bRaid = pArmy->eGoal == CvCivArmy::GOAL_RAID;
	// A load can bring us here again in the turn of the last refusal. They leave only on a later turn
	const bool bWarSiege = IsCitySiege(*pArmy) && m_pPlayer->GetMilitaryAI()->UsesWarArmies();
	const bool bLeave = bWarSiege && AtHoldLimit(*pArmy) && pArmy->iLastHoldTurn < GC.getGame().getGameTurn();
	// An upgrade would change a raider's strength before the withdrawal test and cost it a turn of movement
	if(!bRaid && !bLeave && pArmy->kPlan.ePhase != CvFieldArmy::PHASE_ATTACK)
	{
		UpgradeUnits(iArmyID);
		pArmy = FindRunning(m_vArmies, iArmyID);				// an upgrade sets off events
		if(pArmy == NULL)
			return;
		if(RemoveFallen(*pArmy))
			Rebuild();
		ReleaseOtherOrders(*this, pArmy->kPlan);
		pCity = CheckTarget(*pArmy);
		if(pCity == NULL)
			return;
	}
	CvFieldArmy& kPlan = pArmy->kPlan;
	if(kPlan.viUnits.empty())
	{
		End(iArmyID, CvCivArmy::END_LOSSES);
		return;
	}
	if(bLeave)
	{
		End(iArmyID, CvCivArmy::END_HOLD);
		return;
	}
	if(bRaid && (!m_pPlayer->GetMilitaryAI()->UsesWarArmies() || GC.getSP_ARMY_RAIDS() <= 0))
	{
		End(iArmyID, CvCivArmy::END_TEST);
		return;
	}
	if(bWarSiege || bRaid)
	{
		const CvCivArmy::EndReason eWhy = ReviewWar(*pArmy, *m_pPlayer, *pCity);
		if(eWhy != CvCivArmy::END_NONE)
		{
			End(iArmyID, eWhy);
			return;
		}
		// A ship can have lost its route since departure. It goes home before either the middle of the army or its strength is measured.
		if(m_kRules.bCoastalSupport && pArmy->eGoal == CvCivArmy::GOAL_CITY)
		{
			const int iBefore = (int)kPlan.viUnits.size();
			for(size_t i = kPlan.viUnits.size(); i-- > 0;)
			{
				const CvUnit* pUnit = FieldArmy::FindUnit(kPlan.viUnits[i]);
				if(pUnit == NULL || !FieldArmy::IsShip(*pUnit))
					continue;
				const bool bFree = pUnit->GetCurrHitPoints() > 0 && !HasOtherOrders(*pUnit);
				if(bFree && (kPlan.iCommitUntil == CvFieldArmy::LANDING ? CanCoverLanding(*pUnit, kPlan.iSeaMeeting)
				        : CanSupportSiege(*pUnit, *pCity, kPlan.iSeaMeeting)))
					continue;
				if(bFree && kPlan.iCommitUntil == CvFieldArmy::LANDING && GuardsOthers(*m_pPlayer, kPlan, *pUnit, NULL))
				{
					End(iArmyID, CvCivArmy::END_NO_WAY);
					return;
				}
				if(bFree)
					SendHome(pUnit->GetID(), pArmy->iHomeCityID);
				kPlan.viUnits.erase(kPlan.viUnits.begin() + i);
			}
			if(iBefore != (int)kPlan.viUnits.size())
				Rebuild();
		}
		SendWoundedHome(*pArmy);
		if(pArmy->eEnded != CvCivArmy::END_NONE)
			return;
		if(kPlan.viUnits.empty())
		{
			End(iArmyID, CvCivArmy::END_LOSSES);
			return;
		}
	}
	if(bRaid && EndRaidIfDone(*pArmy, *pCity))
		return;
	FieldArmy::Ways kWays;
	const bool bWay = MeasureExpedition(kPlan, *pCity, kWays, false);
	// A landing still needs its beach coordinates to assemble the last soldiers on land
	if(m_kRules.bCoastalSupport && pArmy->eGoal == CvCivArmy::GOAL_CITY && kPlan.iCommitUntil != CvFieldArmy::LANDING && kWays.aviCosts[1].empty())
		kPlan.iSeaMeeting = -1;
	if(!bWay || (m_kRules.bNavalInvasion && pArmy->eGoal == CvCivArmy::GOAL_CITY && (kPlan.iCommitUntil == CvFieldArmy::LANDING || kPlan.iLandMeeting < 0) &&
	        !CanContinueExpedition(kPlan, *pCity, false)))
	{
		End(iArmyID, CvCivArmy::END_NO_WAY);
		return;
	}

	if(m_pPlayer->getCity(pArmy->iHomeCityID) == NULL)
		pArmy->iHomeCityID = -1;
	if(!bRaid)
		NoteDamage(*pArmy, *pCity);
	if(kPlan.ePhase == CvFieldArmy::PHASE_MARCH && FieldArmy::HasGathered(kPlan))
	{
		FieldArmy::SetPhase(kPlan, CvFieldArmy::PHASE_ATTACK);
		pArmy->iLastGainTurn = GC.getGame().getGameTurn();
		if(bWarSiege)
			pArmy->iBestTargetDamage = pArmy->iLastTargetDamage;
		CvSiegeLog::Attack(CvSiegeLog::WHO_ARMY, GetPlayer(), iArmyID, *pCity, (int)kPlan.viUnits.size(), kPlan.iStrength);
	}
	if(IsCitySiege(*pArmy))
		End(iArmyID, ReviewSiege(*pArmy, *m_pPlayer, *pCity, kWays));		// END_NONE ends nothing
}

//	--------------------------------------------------------------------------------
/// Could we hold the city if the army took it now? The first answer is for the whole army. Only a refusal by the tactical AI counts
ArmyStormAnswer CvCivArmies::MayStorm(const CvFieldArmy& kArmy, const CvCity& kCity, int iFirstIn)
{
	if(!m_pPlayer->GetMilitaryAI()->UsesWarArmies())
		return ARMY_STORM;
	CvCivArmy* pArmy = FindByPlan(kArmy);
	if(pArmy == NULL || pArmy->eEnded != CvCivArmy::END_NONE)
		return ARMY_SHOOT_ON;
	if(!IsCitySiege(*pArmy))
		return ARMY_STORM;

	const int iTurn = GC.getGame().getGameTurn();
	if(pArmy->iLastHoldTurn == iTurn)		// a saved refusal still stands after a load
		return AtHoldLimit(*pArmy) ? ARMY_LEAVE : ARMY_SHOOT_ON;

	CvCity* pCity = FieldArmy::GetTarget(kArmy);
	if(pCity != &kCity || pCity->plot() == NULL || !pCity->plot()->isVisible(m_pPlayer->getTeam())
		|| pCity->plot()->getPlotCity() != pCity || !GET_TEAM(m_pPlayer->getTeam()).isAtWar(pCity->getTeam()))
		return ARMY_SHOOT_ON;

	CvUnit* pUnit = kArmy.HasUnit(iFirstIn) ? FindCapturer(iFirstIn, *pCity->plot(), false) : NULL;
	for(size_t i = 0; pUnit == NULL && i < kArmy.viUnits.size(); i++)
	{
		if(kArmy.viUnits[i] != iFirstIn)
			pUnit = FindCapturer(kArmy.viUnits[i], *pCity->plot(), true);
	}
	if(pUnit == NULL)
		return ARMY_SHOOT_ON;

	CvTacticalAI& kTactics = *m_pPlayer->GetTacticalAI();
	if(IsSiegeRecovering(kTactics, *m_pPlayer, *pCity))
		return ARMY_SHOOT_ON;
	if(kTactics.SPAssessEntry(*pUnit, *pCity) == SPCityEntry::ENTER)
	{
		pArmy->iHoldTurns = 0;
		pArmy->iLastHoldTurn = -1;
		return ARMY_STORM;
	}
	pArmy->iHoldTurns = (pArmy->iLastHoldTurn == iTurn - 1) ? pArmy->iHoldTurns + 1 : 1;
	pArmy->iLastHoldTurn = iTurn;
	return AtHoldLimit(*pArmy) ? ARMY_LEAVE : ARMY_SHOOT_ON;
}

//	--------------------------------------------------------------------------------
/// The city has just fallen, or is somebody else's. An army goes for one city only, so its units are free
void CvCivArmies::OnTargetGone(CvFieldArmy& kArmy)
{
	CvCivArmy* pArmy = FindByPlan(kArmy);
	if(pArmy == NULL)
		return;
	RemoveFallen(*pArmy);
	End(pArmy->iID, GetWhyTargetGone(*pArmy, GetPlayer()));
}

//	--------------------------------------------------------------------------------
/// Nobody of an army stays at home
bool CvCivArmies::DoHomeStep(const CvFieldArmy&, CvUnit*)
{
	return false;
}

//	--------------------------------------------------------------------------------
/// Those who have not moved dig in or wait, and nobody of an army acts again in this turn. Who has not moved keeps his moves, because the game
/// heals only those who have all of them left when the turn ends (CvPlayer::DoUnitReset). He has to be told to wait, or the game takes him for
/// somebody who still needs an order (CvUnit::ReadyToMove), and in the end it takes his moves away
void CvCivArmies::EndTurn()
{
	m_iOrderingUnit = -1;
	for(size_t i = 0; i < m_vArmies.size(); i++)
	{
		CvCivArmy& kArmy = m_vArmies[i];
		if(kArmy.eEnded != CvCivArmy::END_NONE)
			continue;
		const CvCity* pCity = CheckTarget(kArmy);
		if(pCity == NULL)
			continue;
		ReleaseOtherOrders(*this, kArmy.kPlan);
		if(kArmy.eGoal == CvCivArmy::GOAL_RAID)
		{
			if(EndRaidIfDone(kArmy, *pCity))
				continue;
		}
		else
			NoteDamage(kArmy, *pCity);
		const std::vector<int> viUnits = kArmy.kPlan.viUnits;	// a copy: an order can set off an event in which somebody leaves the army
		for(size_t iUnit = 0; iUnit < viUnits.size(); iUnit++)
		{
			CvUnit* pUnit = FieldArmy::FindUnit(viUnits[iUnit]);
			if(pUnit == NULL || pUnit->TurnProcessed() || HasPendingMission(*pUnit) || FindOfUnit(viUnits[iUnit]) != &kArmy)
				continue;
			if(pUnit->hasMoved())
			{
				pUnit->finishMoves();
			}
			else if(!pUnit->isWaiting())
			{
				const bool bFortify = pUnit->canFortify(pUnit->plot());
				m_iOrderingUnit = viUnits[iUnit];
				pUnit->PushMission(bFortify ? CvTypes::getMISSION_FORTIFY() : CvTypes::getMISSION_SKIP());
				m_iOrderingUnit = -1;
				if(CheckTarget(kArmy) == NULL)
					break;
				ReleaseOtherOrders(*this, kArmy.kPlan);
				pUnit = FieldArmy::FindUnit(viUnits[iUnit]);
				if(pUnit == NULL || FindOfUnit(viUnits[iUnit]) != &kArmy)
					continue;
				if(bFortify)
					pUnit->SetFortifiedThisTurn(true);
			}
			pUnit->SetTurnProcessed(true);
		}
	}
	EraseEnded();
	Rebuild();
}

//	--------------------------------------------------------------------------------
//	THE WAY HOME
//	--------------------------------------------------------------------------------

/// A soldier in friendly territory who is well enough to serve again is free
static bool BackHome(const CvUnit& kUnit)
{
	return !kUnit.isEmbarked() && kUnit.plot()->IsFriendlyTerritory(kUnit.getOwner()) && FieldArmy::HealthOf(kUnit) >= GC.getSP_ARMY_RETURN_PERCENT();
}

//	--------------------------------------------------------------------------------
/// Take command for the trip back. The caller takes the unit out of the army and rebuilds the lists
void CvCivArmies::SendHome(int iUnitID, int iHomeCityID, bool bEscort)
{
	const CvUnit* pUnit = m_pPlayer->getUnit(iUnitID);
	if(pUnit == NULL || pUnit->isDelayedDeath() || pUnit->plot() == NULL || HasOtherOrders(*pUnit) || (!bEscort && BackHome(*pUnit)))
		return;
	Return kTrip;
	kTrip.iHomeCityID = iHomeCityID;
	kTrip.iStartTurn = GC.getGame().getGameTurn();
	// Withdrawal during a mission must not give this soldier a second order, even on a same-turn reload
	if(iUnitID == m_iOrderingUnit)
		kTrip.iLastOrderTurn = kTrip.iStartTurn;
	m_mReturning.insert(std::make_pair(iUnitID, kTrip));
}

//	--------------------------------------------------------------------------------
/// During the attack the body takes the wounded back to their meeting place. Give them a turn there before sending them home
void CvCivArmies::SendWoundedHome(CvCivArmy& kArmy)
{
	CvFieldArmy& kPlan = kArmy.kPlan;
	const int iTurn = GC.getGame().getGameTurn();
	std::vector<int> viWaiting;
	const std::vector<int> viUnits = kPlan.viUnits;		// an escort can leave out of order
	for(size_t i = viUnits.size(); i-- > 0;)
	{
		const int iUnitID = viUnits[i];
		const CvUnit* pUnit = FieldArmy::FindUnit(iUnitID);
		if(pUnit == NULL || FieldArmy::HealthOf(*pUnit) >= m_kRules.iRetreatPercent)
			continue;
		if(kPlan.ePhase == CvFieldArmy::PHASE_ATTACK)
		{
			const bool bShip = FieldArmy::IsShip(*pUnit);
			const CvPlot* pMeeting = GC.getMap().plotByIndex(bShip ? kPlan.iSeaMeeting : kPlan.iLandMeeting);
			if(pMeeting == NULL || pUnit->isEmbarked() || pUnit->plot()->isWater() != bShip || pMeeting->isWater() != bShip
				|| pUnit->plot()->getArea() != pMeeting->getArea() || FieldArmy::DistanceTo(*pUnit, *pMeeting) > 1)
				continue;
			if(kArmy.iWoundedTurn != iTurn - 1 || std::find(kArmy.viWounded.begin(), kArmy.viWounded.end(), iUnitID) == kArmy.viWounded.end())
			{
				viWaiting.push_back(iUnitID);
				continue;
			}
		}
		if(pUnit->isEmbarked() && kPlan.iCommitUntil == CvFieldArmy::LANDING)
		{
			// The same ship cannot both go home and continue the landing. If it is the last cover of another
			// transport as well, withdraw together instead of separating the ship from either soldier.
			bool bShared = false;
			for(size_t j = 0; j < kPlan.viUnits.size(); j++)
			{
				const CvUnit* pShip = FieldArmy::FindUnit(kPlan.viUnits[j]);
				if(pShip == NULL || !Covers(*pShip, *pUnit))
					continue;
				bShared = GuardsOthers(*m_pPlayer, kPlan, *pShip, pUnit);
				if(!bShared)
				{
					SendHome(pShip->GetID(), kArmy.iHomeCityID, true);
					kPlan.viUnits.erase(kPlan.viUnits.begin() + j);
					break;
				}
			}
			if(bShared)
			{
				End(kArmy.iID, CvCivArmy::END_LOSSES);
				return;
			}
		}
		SendHome(iUnitID, kArmy.iHomeCityID);
		kPlan.viUnits.erase(std::find(kPlan.viUnits.begin(), kPlan.viUnits.end(), iUnitID));
	}
	kArmy.viWounded.swap(viWaiting);
	kArmy.iWoundedTurn = kArmy.viWounded.empty() ? -1 : iTurn;
	if(kPlan.viUnits.size() != viUnits.size())
		Rebuild();
}

//	--------------------------------------------------------------------------------
/// Ships return to a port on their sea. Troops on land never set off across the sea on their own
static bool CanReturnTo(const CvUnit& kUnit, const CvCity& kCity)
{
	const int iArea = kUnit.plot()->getArea();
	return (FieldArmy::IsShip(kUnit) || kUnit.isEmbarked()) ? kCity.plot()->isAdjacentToArea(iArea) : kCity.plot()->getArea() == iArea;
}

//	--------------------------------------------------------------------------------
/// If home is gone, the nearest city of ours on the right land or sea. Lower city id on a tie
static const CvCity* FindHomeCity(const CvPlayer& kPlayer, const CvUnit& kUnit, int iHomeCityID)
{
	const CvCity* pHome = kPlayer.getCity(iHomeCityID);
	if(pHome != NULL && CanReturnTo(kUnit, *pHome))
		return pHome;
	pHome = NULL;
	int iBest = MAX_INT;
	int iLoop;
	for(const CvCity* pCity = kPlayer.firstCity(&iLoop); pCity != NULL; pCity = kPlayer.nextCity(&iLoop))
	{
		if(!CanReturnTo(kUnit, *pCity))
			continue;
		const int iDistance = FieldArmy::DistanceTo(kUnit, *pCity->plot());
		if(pHome == NULL || iDistance < iBest || (iDistance == iBest && pCity->GetID() < pHome->GetID()))
		{
			pHome = pCity;
			iBest = iDistance;
		}
	}
	return pHome;
}

//	--------------------------------------------------------------------------------
/// A return order may lead only through places in sight, on the right ground, without enemies
static bool ClearForReturn(const CvUnit& kUnit, const CvPlot& kPlot)
{
	if(!kPlot.isVisible(kUnit.getTeam()) || kPlot.isVisibleEnemyUnit(kUnit.getOwner()))
		return false;
	if(kPlot.isCity())
		return kPlot.getOwner() == kUnit.getOwner();
	if(kUnit.isEmbarked() && FieldArmy::Rules().bNavalInvasion)
		return (!kPlot.isWater() || kPlot.isShallowWater()) && FieldArmy::Owner().CanPass(kUnit, kPlot);
	return kPlot.isWater() == FieldArmy::IsShip(kUnit);
}

//	--------------------------------------------------------------------------------
/// Movement checks can call scripts. Is the same soldier still under orders and ready to move from here?
static CvUnit* ReadyToReturn(int iUnitID, int iFrom)
{
	CvUnit* pUnit = FieldArmy::FindUnit(iUnitID);
	if(pUnit == NULL || pUnit->plot()->GetPlotIndex() != iFrom || !CvCivArmies::IsCommanded(*pUnit)
		|| HasOtherOrders(*pUnit) || HasPendingMission(*pUnit)
		|| pUnit->TurnProcessed() || pUnit->hasMoved() || !pUnit->canMove() || pUnit->isInCombat() || (pUnit->isEmbarked() && !FieldArmy::Rules().bNavalInvasion))
		return NULL;
	return pUnit;
}

//	--------------------------------------------------------------------------------
/// A return order is one step. Reject a detour even if it leads to the same place this turn
static bool ClearWayHome(const CvUnit& kUnit, const CvPlot& kGoal)
{
	const CvPathNodeArray& kPath = kUnit.GetPathNodeArray();
	return kPath.size() == 2 && kPath[0].m_iX == kGoal.getX() && kPath[0].m_iY == kGoal.getY()
	    && kPath[1].m_iX == kUnit.getX() && kPath[1].m_iY == kUnit.getY()
	    && ClearForReturn(kUnit, kGoal) && FieldArmy::HasRoom(kGoal, kUnit) && !FieldArmy::IsInDanger(kUnit, kGoal);
}

//	--------------------------------------------------------------------------------
/// A friendly border does not end escort duty. Recheck the positions after the transports have acted
bool CvCivArmies::IsEscorting(const CvUnit& kShip) const
{
	if(!m_kRules.bNavalInvasion || !FieldArmy::IsShip(kShip))
		return false;
	const Returning::const_iterator itShip = m_mReturning.find(kShip.GetID());
	if(itShip == m_mReturning.end())
		return false;
	for(Returning::const_iterator it = m_mReturning.begin(); it != m_mReturning.end(); ++it)
	{
		if(it->second.iStartTurn != itShip->second.iStartTurn || it->second.iHomeCityID != itShip->second.iHomeCityID)
			continue;
		const CvUnit* pOther = FieldArmy::FindUnit(it->first);
		if(pOther != NULL && Covers(kShip, *pOther))
			return true;
	}
	return false;
}

//	--------------------------------------------------------------------------------
/// Keep the returning escort beside its transports. A soldier already afloat may step ashore alone, but cannot sail alone
bool CvCivArmies::HasReturnCover(const CvUnit& kUnit, const CvPlot& kStep) const
{
	if(!m_kRules.bNavalInvasion || (!FieldArmy::IsShip(kUnit) && !kUnit.isEmbarked()))
		return true;
	const Returning::const_iterator itTrip = m_mReturning.find(kUnit.GetID());
	if(itTrip == m_mReturning.end())
		return false;
	const bool bShip = FieldArmy::IsShip(kUnit);
	if(!bShip)
	{
		if(!kStep.isWater())
			return true;
		if(!kStep.isShallowWater())
			return false;
		for(int i = 0; i < NUM_DIRECTION_TYPES; i++)
		{
			const CvPlot* pNear = plotDirection(kStep.getX(), kStep.getY(), (DirectionTypes)i);
			if(pNear != NULL && pNear->isVisible(kUnit.getTeam()) && pNear->isWater() && pNear->isVisibleEnemyUnit(GetPlayer()))
				return false;
		}
	}
	for(Returning::const_iterator it = m_mReturning.begin(); it != m_mReturning.end(); ++it)
	{
		if(it->second.iStartTurn != itTrip->second.iStartTurn || it->second.iHomeCityID != itTrip->second.iHomeCityID)
			continue;
		const CvUnit* pOther = FieldArmy::FindUnit(it->first);
		if(pOther == NULL || HasOtherOrders(*pOther))
			continue;
		if(bShip)
		{
			if(Covers(kUnit, *pOther) && (!kStep.isShallowWater() || FieldArmy::DistanceTo(*pOther, kStep) > 1))
				return false;
		}
		else if(Covers(*pOther, kUnit) && FieldArmy::DistanceTo(*pOther, kStep) <= 1)
			return true;
	}
	return bShip;
}

//	--------------------------------------------------------------------------------
/// Choose a visible neighbour by the known way home, then by plot index. The engine can veto that step,
/// but a hidden blocker or zone of control must never choose another destination for us
const CvPlot* CvCivArmies::FindReturnStep(const CvUnit& kUnit, const CvPlot* pHome) const
{
	const bool bAfloat = kUnit.isEmbarked() && m_kRules.bNavalInvasion;
	const std::vector<int>* pCosts = pHome != NULL ? &FieldArmy::GetWay(kUnit, *pHome) : NULL;
	const int iFrom = kUnit.plot()->GetPlotIndex();
	const int iHere = pCosts != NULL ? (*pCosts)[iFrom] : -1;
	if(iHere < 0 && !bAfloat)
		return NULL;
	const CvPlot* pStep = NULL;
	int iBest = MAX_INT;
	for(int i = 0; i < NUM_DIRECTION_TYPES; i++)
	{
		const CvPlot* pPlot = plotDirection(kUnit.getX(), kUnit.getY(), (DirectionTypes)i);
		if(pPlot == NULL || !ClearForReturn(kUnit, *pPlot))
			continue;
		const int iCost = pCosts != NULL ? (*pCosts)[pPlot->GetPlotIndex()] : -1;
		const bool bCloser = iCost >= 0 && iCost < iHere;
		// Without cover or a surviving port a visible safe beach is the last resort
		const bool bShore = bAfloat && !pPlot->isWater();
		if(!bCloser && (!bShore || pPlot->isMountain() || pPlot->isImpassable()))
			continue;
		const int iScore = bShore && pPlot->IsFriendlyTerritory(GetPlayer()) ? -1 : (bCloser ? iCost : MAX_INT);
		if(pStep != NULL && (iScore > iBest || (iScore == iBest && pPlot->GetPlotIndex() >= pStep->GetPlotIndex())))
			continue;
		if(!FieldArmy::HasRoom(*pPlot, kUnit) || !HasReturnCover(kUnit, *pPlot) || FieldArmy::IsInDanger(kUnit, *pPlot))
			continue;
		pStep = pPlot;
		iBest = iScore;
	}
	if(pStep == NULL)
		return NULL;

	const int iUnitID = kUnit.GetID();
	const int iFlags = CvUnit::MOVEFLAG_DESTINATION | (bAfloat ? CvUnit::MOVEFLAG_PRETEND_CORRECT_EMBARK_STATE : 0);
	const CvUnit* pUnit = ReadyToReturn(iUnitID, iFrom);
	if(pUnit == NULL || !pUnit->canMoveInto(*pStep, iFlags))
		return NULL;
	pUnit = ReadyToReturn(iUnitID, iFrom);
	int iTurns = 0;
	if(pUnit == NULL || !pUnit->GeneratePath(pStep, FieldArmy::GetRouteFlags(*pUnit, *pStep), false, &iTurns) || iTurns != 1)
		return NULL;
	pUnit = ReadyToReturn(iUnitID, iFrom);
	return pUnit != NULL && ClearWayHome(*pUnit, *pStep) && HasReturnCover(*pUnit, *pStep) ? pStep : NULL;
}

//	--------------------------------------------------------------------------------
/// One order per returning unit in a turn, after the last army. A blocked unit goes back to ordinary control after a bounded wait
bool CvCivArmies::ReturnHome()
{
	const int iTurn = GC.getGame().getGameTurn();
	const bool bWithdraw = m_pPlayer->GetMilitaryAI()->UsesWarArmies();
	std::vector<std::pair<int, int> > vOrder, vShips;
	for(Returning::iterator it = m_mReturning.begin(); it != m_mReturning.end();)
	{
		const CvUnit* pUnit = FieldArmy::FindUnit(it->first);
		const Return& kTrip = it->second;
		const bool bNewTurn = kTrip.iLastOrderTurn != iTurn;
		// DoUnitReset never heals an embarked soldier. Even on land a positive rate is no proof of a gain.
		const bool bExpired = iTurn - kTrip.iStartTurn >= max(1, GC.getSP_ARMY_MAX_TURNS());
		if(pUnit == NULL || !bWithdraw || (!m_kRules.bCoastalSupport && FieldArmy::IsShip(*pUnit)) ||
		        HasOtherOrders(*pUnit) || (bNewTurn && bExpired))
		{
			m_mReturning.erase(it++);
			continue;
		}
		if(bNewTurn)
		{
			const bool bShip = m_kRules.bNavalInvasion && FieldArmy::IsShip(*pUnit);
			(bShip ? vShips : vOrder).push_back(std::make_pair(kTrip.iHomeCityID, it->first));
		}
		++it;
	}
	Rebuild();
	std::sort(vOrder.begin(), vOrder.end());
	// A ship with a lower id must see any disembarkation, loss or release from this update
	std::sort(vShips.begin(), vShips.end());
	vOrder.insert(vOrder.end(), vShips.begin(), vShips.end());
	int iLastHome = -1;
	for(size_t i = 0; i < vOrder.size(); i++)
	{
		const int iUnitID = vOrder[i].second;
		CvUnit* pUnit = FieldArmy::FindUnit(iUnitID);
		Returning::iterator it = m_mReturning.find(iUnitID);
		if(it == m_mReturning.end())
			continue;
		if(pUnit == NULL || HasOtherOrders(*pUnit))
		{
			Release(iUnitID);
			continue;
		}
		const bool bEscort = IsEscorting(*pUnit);
		if(!bEscort && (BackHome(*pUnit) || it->second.iBlockedTurns >= max(1, GC.getSP_ARMY_STALL_TURNS())))
		{
			Release(iUnitID);
			continue;
		}
		if(pUnit->TurnProcessed() || it->second.iLastOrderTurn == iTurn)
			continue;
		if(pUnit->isInCombat())
			return false;
		if(HasPendingMission(*pUnit))
			continue;
		it->second.iLastOrderTurn = iTurn;
		const int iFrom = pUnit->plot()->GetPlotIndex();
		const CvPlot* pStep = NULL;
		const bool bAfloat = pUnit->isEmbarked() && m_kRules.bNavalInvasion;
		if((bAfloat || bEscort || !pUnit->plot()->IsFriendlyTerritory(GetPlayer()) || pUnit->healRate(pUnit->plot()) <= 0) &&
		        pUnit->canMove() && !pUnit->hasMoved())
		{
			const CvCity* pHome = !bAfloat && pUnit->isEmbarked() ? NULL : FindHomeCity(*m_pPlayer, *pUnit, it->second.iHomeCityID);
			if(pHome != NULL || bAfloat)
			{
				if(pHome != NULL)
				{
					if(iLastHome != pHome->GetID())
						FieldArmy::ForgetWays(m_kTurn);
					iLastHome = pHome->GetID();
					// Home and departure identify a crossing in the save. A fallback port must not split it
					if(!bAfloat && !bEscort)
						it->second.iHomeCityID = iLastHome;
				}
				pStep = FindReturnStep(*pUnit, pHome != NULL ? pHome->plot() : NULL);
				pUnit = ReadyToReturn(iUnitID, iFrom);
				it = m_mReturning.find(iUnitID);
				if(it == m_mReturning.end())
					continue;
				if(pUnit == NULL)
				{
					const CvUnit* pNow = FieldArmy::FindUnit(iUnitID);
					if(pNow == NULL || HasOtherOrders(*pNow))
						Release(iUnitID);
					continue;
				}
			}
			if(bEscort && !IsEscorting(*pUnit) && BackHome(*pUnit))
			{
				Release(iUnitID);
				continue;
			}
			if(!bEscort)
				it->second.iBlockedTurns++;
		}
		if(pStep != NULL)
			pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), pStep->getX(), pStep->getY(), FieldArmy::GetRouteFlags(*pUnit, *pStep));
		else if(!pUnit->hasMoved() && !pUnit->isWaiting())
			pUnit->PushMission(CvTypes::getMISSION_SKIP());

		// An event may have released, replaced or killed the soldier
		pUnit = FieldArmy::FindUnit(iUnitID);
		it = m_mReturning.find(iUnitID);
		if(it == m_mReturning.end())
			continue;
		if(pUnit == NULL || HasOtherOrders(*pUnit))
		{
			Release(iUnitID);
			continue;
		}
		if(pUnit->plot()->GetPlotIndex() != iFrom)
			it->second.iBlockedTurns = 0;
		if(pUnit->hasMoved() || pStep != NULL)
			pUnit->finishMoves();
		pUnit->SetTurnProcessed(true);
		if(pUnit->isInCombat())
			return false;
	}
	return true;
}

//	--------------------------------------------------------------------------------
//	THE LISTS
//	--------------------------------------------------------------------------------

/// The record that holds this plan, or NULL
CvCivArmy* CvCivArmies::FindByPlan(const CvFieldArmy& kArmy)
{
	for(size_t i = 0; i < m_vArmies.size(); i++)
	{
		if(&m_vArmies[i].kPlan == &kArmy)
			return &m_vArmies[i];
	}
	return NULL;
}

//	--------------------------------------------------------------------------------
/// Who is under the command of an army. Needed after every change of a list
void CvCivArmies::Rebuild()
{
	m_viCommanded.clear();
	for(size_t i = 0; i < m_vArmies.size(); i++)
	{
		const std::vector<int>& viUnits = m_vArmies[i].kPlan.viUnits;
		if(m_vArmies[i].eEnded == CvCivArmy::END_NONE)
			m_viCommanded.insert(m_viCommanded.end(), viUnits.begin(), viUnits.end());
	}
	for(Returning::const_iterator it = m_mReturning.begin(); it != m_mReturning.end(); ++it)
	{
		m_viCommanded.push_back(it->first);
	}
	std::sort(m_viCommanded.begin(), m_viCommanded.end());
}

//	--------------------------------------------------------------------------------
/// The records of the armies that ended go
void CvCivArmies::EraseEnded()
{
	for(size_t i = m_vArmies.size(); i-- > 0;)
	{
		if(m_vArmies[i].eEnded != CvCivArmy::END_NONE)
			m_vArmies.erase(m_vArmies.begin() + i);
	}
}

//	--------------------------------------------------------------------------------
/// Upgrade every unit of an army that the homeland AI would upgrade now, the weakest type first, as it does. The homeland AI does not see the units
/// of an army. The player pays what everybody pays. CvUnit::convert puts the new unit into the army (OnUnitReplaced), so the list of the plan
/// changes with each upgrade and is not held here. An open Scope is needed
void CvCivArmies::UpgradeUnits(int iArmyID)
{
	const CvCivArmy* pArmy = Find(iArmyID);
	if(pArmy == NULL)
		return;
	const bool bWithdraw = IsCitySiege(*pArmy) && m_pPlayer->GetMilitaryAI()->UsesWarArmies();
	const std::vector<int> viUnits = pArmy->kPlan.viUnits;
	std::vector<std::pair<int, int> > vUpgrades;				// power of the type, and unit
	for(size_t i = 0; i < viUnits.size(); i++)
	{
		const CvUnit* pUnit = FieldArmy::FindUnit(viUnits[i]);
		if(pUnit != NULL && !HasOtherOrders(*pUnit) && !HasPendingMission(*pUnit) && (!bWithdraw || FieldArmy::HealthOf(*pUnit) >= m_kRules.iRetreatPercent) && CvHomelandAI::IsUpgradeAvailable(*pUnit))
			vUpgrades.push_back(std::make_pair(pUnit->getUnitInfo().GetPower(), viUnits[i]));
	}
	std::sort(vUpgrades.begin(), vUpgrades.end());
	for(size_t i = 0; i < vUpgrades.size(); i++)
	{
		// Each one costs gold and resources that the next one may need, and an event can take a unit out of the army
		CvCivArmy* pRunning = FindRunning(m_vArmies, iArmyID);
		if(pRunning == NULL || CheckTarget(*pRunning) == NULL)
			break;
		const int iUnitID = vUpgrades[i].second;
		CvUnit* pUnit = FieldArmy::FindUnit(iUnitID);
		if(pUnit == NULL || !pRunning->kPlan.HasUnit(iUnitID) || HasOtherOrders(*pUnit) || HasPendingMission(*pUnit) || !pUnit->CanUpgradeRightNow(false))
			continue;
		pUnit = FieldArmy::FindUnit(iUnitID);
		if(pUnit != NULL && CheckTarget(*pRunning) != NULL && pRunning->kPlan.HasUnit(iUnitID) && !HasOtherOrders(*pUnit) && !HasPendingMission(*pUnit))
		{
			m_iOrderingUnit = iUnitID;
			pUnit->DoUpgrade();
			m_iOrderingUnit = -1;
		}
	}
}

//	--------------------------------------------------------------------------------
/// Keep the last known damage for the body. During a siege only a new high counts as progress, even if the city heals every turn
void CvCivArmies::NoteDamage(CvCivArmy& kArmy, const CvCity& kCity) const
{
	const int iDamage = GetKnownDamage(kCity);
	if(kArmy.kPlan.ePhase == CvFieldArmy::PHASE_ATTACK && IsCitySiege(kArmy) && m_pPlayer->GetMilitaryAI()->UsesWarArmies())
	{
		if(iDamage > kArmy.iBestTargetDamage)
		{
			kArmy.iBestTargetDamage = iDamage;
			kArmy.iLastGainTurn = GC.getGame().getGameTurn();
		}
	}
	else if(iDamage > kArmy.iLastTargetDamage)
		kArmy.iLastGainTurn = GC.getGame().getGameTurn();
	kArmy.iLastTargetDamage = iDamage;
}
