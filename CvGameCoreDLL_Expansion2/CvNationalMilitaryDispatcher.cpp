/*	-------------------------------------------------------------------------------------------------------
	© 1991-2012 Take-Two Interactive Software and its subsidiaries.  Developed by Firaxis Games.
	Sid Meier's Civilization V, Civ, Civilization, 2K Games, Firaxis Games, Take-Two Interactive Software
	and their respective logos are all trademarks of Take-Two interactive Software, Inc.
	All other marks and trademarks are the property of their respective owners.
	All rights reserved.
	------------------------------------------------------------------------------------------------------- */

#include "CvGameCoreDLLPCH.h"
#include "CvNationalMilitaryDispatcher.h"
#include "CvPlayer.h"
#include "CvCity.h"
#include "CvTeam.h"
#include "CvUnit.h"
#include "CvPlot.h"
#include "CvCivArmies.h"
#include "CvMap.h"
#include "CvGameCoreUtils.h"
#include "CvTypes.h"
#include "CvAStar.h"

// include this last to avoid macro conflicts
#include "LintFree.h"

//=====================================
// CvNationalMilitaryDispatcher
//=====================================

CvNationalMilitaryDispatcher::CvNationalMilitaryDispatcher(void)
	: m_pPlayer(NULL)
{
}

CvNationalMilitaryDispatcher::~CvNationalMilitaryDispatcher(void)
{
	Uninit();
}

void CvNationalMilitaryDispatcher::Init(CvPlayer* pPlayer)
{
	m_pPlayer = pPlayer;
	m_vIdleUnits.clear();
	m_vIdleShips.clear();
	m_vTasks.clear();
}

void CvNationalMilitaryDispatcher::Uninit(void)
{
	m_vIdleUnits.clear();
	m_vIdleShips.clear();
	m_vTasks.clear();
	m_pPlayer = NULL;
}

namespace
{
	bool HomeGround(const CvPlayer& owner, const CvPlot* plot);

	// Compare live order slots, including the original city identity. A
	// replacement city on a fogged plot must not link two expeditions.
	typedef std::map<int, int> SiegeSlots;
	// Temporary military responsibility only. Never assign a civil province.
	typedef std::map<int, std::set<int> > CampaignPosts;
	void HoldCampaignGains(CvPlayer& owner, const CampaignPosts& posts);

	SiegeSlots ActiveCityOrders(CvPlayer& owner, bool review)
	{
		SiegeSlots active;
		for (int p = 0; p < owner.GetProvinceCount(); ++p)
		{
			if (owner.IsCapitalProvince(p) || owner.GetProvinceAutonomy(p) != 2) continue;
			for (int j = 0; j < owner.GetProvinceMissionCount(p); ++j)
			{
				const int type = owner.GetProvinceMissionFieldAt(p,j,0);
				if (type != 2 && type != 3) continue;
				if (review && type == 3) owner.ContinueProvinceCampaign(p,j);
				const int state = owner.GetProvinceMissionFieldAt(p,j,4);
				const int enemy = owner.GetProvinceMissionFieldAt(p,j,6) - 1;
				if (state == 2 || state == 3 || !owner.GetProvinceMissionFieldAt(p,j,5) ||
					owner.GetProvinceMissionFieldAt(p,j,3) < GC.getGame().getGameTurn() ||
					enemy < 0 || enemy >= MAX_MAJOR_CIVS ||
					!GET_TEAM(owner.getTeam()).isAtWar(GET_PLAYER((PlayerTypes)enemy).getTeam())) continue;
				CvPlot* tile = GC.getMap().plot(owner.GetProvinceMissionFieldAt(p,j,1),
					owner.GetProvinceMissionFieldAt(p,j,2));
				if (!tile) continue;
				if (tile->isVisible(owner.getTeam()))
				{
					CvCity* city = tile->getPlotCity();
					if (!city || city->getOwner() != enemy || city->GetID() != owner.GetProvinceMissionFieldAt(p,j,7))
						continue;
				}
				active[p] = j;
			}
		}
		return active;
	}

	bool SharedFront(CvPlayer& owner, const SiegeSlots& active, int here, int home)
	{
		if (home < 0 || here == home) return false;
		const SiegeSlots::const_iterator a = active.find(here), b = active.find(home);
		if (a == active.end() || b == active.end()) return false;
		return owner.GetProvinceMissionFieldAt(here,a->second,6) == owner.GetProvinceMissionFieldAt(home,b->second,6) &&
			owner.GetProvinceMissionFieldAt(here,a->second,7) == owner.GetProvinceMissionFieldAt(home,b->second,7) &&
			owner.GetProvinceMissionFieldAt(here,a->second,1) == owner.GetProvinceMissionFieldAt(home,b->second,1) &&
			owner.GetProvinceMissionFieldAt(here,a->second,2) == owner.GetProvinceMissionFieldAt(home,b->second,2);
	}
}

// Main entry point - called each turn in CvPlayer::DoProvinceTurn()
void CvNationalMilitaryDispatcher::DoTurn(void)
{
	if (m_pPlayer == NULL) return;
	if (!m_pPlayer->isAlive()) return;
	if (!MOD_GLOBAL_SUZERAIN) return;

	// Step 0: units that finished their queued orders are no longer busy
	ReleaseFinishedTasks();

	CampaignPosts posts;
	// A human skip expires in CvUnit::doTurn, after province dispatch.
	// Wake only last turn's temporary holds in an authorized district.
	// Manual orders, fortification, sentries and healing remain untouched.
	if (m_pPlayer->isHuman() && m_pPlayer->IsProvinceSiegeEnabled())
	{
		const SiegeSlots active = ActiveCityOrders(*m_pPlayer,true);
		// After a campaign takes its final objective, a temporary skip
		// must not silence home defense on the next synchronized turn.
		// Never put a completed order back into the offensive target map.
		std::set<int> relief;
		const int now = GC.getGame().getGameTurn();
		for (int p = 0; p < m_pPlayer->GetProvinceCount(); ++p)
		{
			if (active.count(p) || m_pPlayer->IsCapitalProvince(p) || m_pPlayer->GetProvinceAutonomy(p) != 2 ||
				m_pPlayer->GetProvinceCityCount(p) <= 0) continue;
			for (int s = 0; s < m_pPlayer->GetProvinceMissionCount(p); ++s)
			{
				if (m_pPlayer->GetProvinceMissionFieldAt(p,s,0) != 3 ||
					m_pPlayer->GetProvinceMissionFieldAt(p,s,4) != 2 ||
					m_pPlayer->GetProvinceMissionFieldAt(p,s,3) < now) continue;
				const int enemy = m_pPlayer->GetProvinceMissionFieldAt(p,s,6) - 1;
				if (enemy < 0 || enemy >= MAX_MAJOR_CIVS || !m_pPlayer->GetProvinceMissionFieldAt(p,s,5)) continue;
				CvPlot* base = GC.getMap().plot(m_pPlayer->GetProvinceMissionFieldAt(p,s,1),
					m_pPlayer->GetProvinceMissionFieldAt(p,s,2));
				if (!base) continue;
				// A lost final objective must not strand the remaining garrisons.
				// Only inspect our own cities. The order may survive loss of sight.
				int cityLoop = 0;
				for (CvCity* city = m_pPlayer->firstCity(&cityLoop); city; city = m_pPlayer->nextCity(&cityLoop))
				{
					if (city->getPreviousOwner() != enemy || !city->plot()->isVisible(m_pPlayer->getTeam()) ||
						city->getGameTurnAcquired() < m_pPlayer->GetProvinceMissionFieldAt(p,s,3) - 60 ||
						plotDistance(city->getX(),city->getY(),base->getX(),base->getY()) > 15) continue;
					relief.insert(p);
					if (!city->isCapital() && m_pPlayer->GetCityProvince(city->GetID()) < 0)
						posts[city->GetID()].insert(p);
				}
			}
		}
		if (!active.empty() || !relief.empty())
		{
			int loop = 0;
			for (CvUnit* unit = m_pPlayer->firstUnit(&loop); unit; unit = m_pPlayer->nextUnit(&loop))
			{
				if (unit->GetActivityType() != ACTIVITY_HOLD || unit->GetProvinceTask() != PROVINCE_TASK_NONE ||
					!IsUnitAvailable(unit) || unit->isDelayedDeath() || unit->IsBusy() || unit->IsBatchMark() ||
					unit->getArmyID() != -1 || unit->isCargo() || unit->isEmbarked() || unit->IsDoingPartialMove() ||
					unit->isFighting() || !unit->plot() || unit->getMoves() < unit->maxMoves()) continue;
				CvCity* home = m_pPlayer->findClosestCity(*unit->plot());
				if (!home) continue;
				const int p = m_pPlayer->GetCityProvince(home->GetID());
				const int origin = unit->GetHomeProvince();
				const CampaignPosts::const_iterator post = posts.find(home->GetID());
				if (p < 0 && origin >= 0 && post != posts.end() && post->second.count(origin) &&
					HomeGround(*m_pPlayer,unit->plot()) && unit->GetCurrHitPoints() * 2 > unit->GetMaxHitPoints() &&
					plotDistance(unit->getX(),unit->getY(),home->getX(),home->getY()) <= 4)
				{
					unit->SetActivityType(ACTIVITY_AWAKE);
					continue;
				}
				if (!active.count(p))
				{
					if (relief.count(p) && (origin < 0 || origin == p) && HomeGround(*m_pPlayer,unit->plot()) &&
						plotDistance(unit->getX(),unit->getY(),home->getX(),home->getY()) <= 4)
						unit->SetActivityType(ACTIVITY_AWAKE);
					continue;
				}
				if (origin >= 0 && origin != p)
				{
					if (!SharedFront(*m_pPlayer,active,p,origin) || unit->GetCurrHitPoints() * 2 <= unit->GetMaxHitPoints() ||
						!HomeGround(*m_pPlayer,unit->plot())) continue;
					// Keep under-equipped relief infantry on hold in the open.
					// Both local city defense and the objective screen still need it.
					if (!unit->IsCanAttackRanged() && unit->GetStrategicResourceCombatPenalty() < 0 &&
						plotDistance(unit->getX(),unit->getY(),home->getX(),home->getY()) > 2)
					{
						const int slot = active.find(p)->second;
						if (plotDistance(unit->getX(),unit->getY(),m_pPlayer->GetProvinceMissionFieldAt(p,slot,1),
							m_pPlayer->GetProvinceMissionFieldAt(p,slot,2)) > 3) continue;
					}
				}
				unit->SetActivityType(ACTIVITY_AWAKE);
			}
		}
	}

	// Step 1: Collect all idle garrison units
	CollectIdleGarrison();
	CollectIdleShips();

	// Step 2: Evaluate threats across all provinces
	EvaluateNationalThreats();

	// These orders are issued from the synchronized player turn, like
	// DoProvinceUnitOrders. Restore the caller's state after returning units.
	const bool tactics = m_pPlayer->IsProvinceTacticsEnabled();
	const bool previous = CvUnit::dispatchingNetMessage();
	if (tactics)
	{
		CvUnit::dispatchingNetMessage(true);
		DispatchTacticalDefense();
		if (!posts.empty()) HoldCampaignGains(*m_pPlayer,posts);
	}
	else DispatchByPriority();
	if (m_pPlayer->GetProvinceCount() > 0)
	{
		DispatchCityMissions();
		// The tactical and homeland passes run later this turn. Only reserve
		// units that still belong to a valid provincial column.
		if (!m_pPlayer->isHuman() && m_pPlayer->IsProvinceSiegeEnabled())
		{
			int loop = 0;
			for (CvUnit* u = m_pPlayer->firstUnit(&loop); u; u = m_pPlayer->nextUnit(&loop))
				if (u->GetProvinceTask() == PROVINCE_TASK_ORDER_CITY && u->getArmyID() == -1)
					u->SetTurnProcessed(true);
		}
	}
	ReturnIdleGarrison();
	if (tactics) CvUnit::dispatchingNetMessage(previous);
}

// Collect all idle garrison units (no active missions)
void CvNationalMilitaryDispatcher::CollectIdleGarrison(void)
{
	m_vIdleUnits.clear();

	int iLoop = 0;
	for (CvUnit* pUnit = m_pPlayer->firstUnit(&iLoop); pUnit != NULL; pUnit = m_pPlayer->nextUnit(&iLoop))
	{
		if (!IsUnitAvailable(pUnit))
			continue;

		m_vIdleUnits.push_back(pUnit);
	}
}

// Check if unit is available for assignment
bool CvNationalMilitaryDispatcher::IsUnitAvailable(CvUnit* pUnit) const
{
	if (pUnit == NULL) return false;
	if (pUnit->IsDead()) return false;
	if (CvCivArmies::IsCommanded(*pUnit)) return false;
	if (pUnit->HasProvinceOrder()) return false;
	if (!pUnit->IsCombatUnit()) return false;
	if (pUnit->getDomainType() != DOMAIN_LAND) return false;
	if (!pUnit->canMove()) return false;

	// Don't touch automated units
	if (pUnit->IsAutomated()) return false;

	// Don't interrupt player-controlled tasks
	int iCurrentTask = GetUnitCurrentTask(pUnit);
	if (iCurrentTask == PROVINCE_TASK_PLAYER) return false;

	// Levied units are the player's standing reserve; never pull them away.
	if (pUnit->GetProvinceLevy() >= 0) return false;

	// Don't interrupt units with mission queues (they're already doing something)
	if (pUnit->GetLengthMissionQueue() > 0) return false;

	return true;
}

// Check if a naval unit is available for assignment
bool CvNationalMilitaryDispatcher::IsShipAvailable(CvUnit* pUnit) const
{
	if (pUnit == NULL) return false;
	if (pUnit->IsDead()) return false;
	if (CvCivArmies::IsCommanded(*pUnit)) return false;
	if (pUnit->HasProvinceOrder()) return false;
	if (!pUnit->IsCombatUnit()) return false;
	if (pUnit->getDomainType() != DOMAIN_SEA) return false;
	if (!pUnit->canMove()) return false;
	if (pUnit->IsAutomated()) return false;

	int iCurrentTask = GetUnitCurrentTask(pUnit);
	if (iCurrentTask == PROVINCE_TASK_PLAYER) return false;

	// Levied units are the player's standing reserve; never pull them away.
	if (pUnit->GetProvinceLevy() >= 0) return false;

	if (pUnit->GetLengthMissionQueue() > 0) return false;

	return true;
}

// True when the task is executed by naval units
bool CvNationalMilitaryDispatcher::IsNavalTask(int iType)
{
	return iType == PROVINCE_TASK_DEFEND_SEA;
}

// Collect all idle naval units
void CvNationalMilitaryDispatcher::CollectIdleShips(void)
{
	m_vIdleShips.clear();

	int iLoop = 0;
	for (CvUnit* pUnit = m_pPlayer->firstUnit(&iLoop); pUnit != NULL; pUnit = m_pPlayer->nextUnit(&iLoop))
	{
		if (IsShipAvailable(pUnit))
			m_vIdleShips.push_back(pUnit);
	}
}

// Evaluate threats across all provinces
void CvNationalMilitaryDispatcher::EvaluateNationalThreats(void)
{
	m_vTasks.clear();

	int iProvinceCount = m_pPlayer->GetProvinceCount();
	for (int iProv = 0; iProv < iProvinceCount; iProv++)
	{
		if (m_pPlayer->IsProvinceTacticsEnabled())
		{
			CollectVisibleThreats(iProv, false);
			CollectVisibleThreats(iProv, true);
			continue;
		}
		// Evaluate enemy threats (highest priority)
		EvaluateEnemyThreats(iProv);

		// Evaluate enemy naval threats near coastal cities
		EvaluateNavalThreats(iProv);

		// Barbarian raids belong to the province mission system
		// (DoAIProvinceMissionTurn + DoProvinceMissionTurn). The dispatcher
		// must not raise a second set of raid tasks for the same province.
	}

	// Sort tasks by priority (highest first)
	if (m_pPlayer->IsProvinceTacticsEnabled())
	{
		std::sort(m_vTasks.begin(), m_vTasks.end(), [](const MilitaryTask& a, const MilitaryTask& b) {
			if (a.iPriority != b.iPriority) return a.iPriority > b.iPriority;
			if (a.iThreat != b.iThreat) return a.iThreat > b.iThreat;
			if (a.iProvince != b.iProvince) return a.iProvince < b.iProvince;
			return a.pTarget->GetPlotIndex() < b.pTarget->GetPlotIndex();
		});
	}
	else std::sort(m_vTasks.begin(), m_vTasks.end(), TaskPriorityComparator);

	// One enemy stack may sit within the radius of several provinces. Keep the
	// highest-priority task per target plot and merge the demand, so two
	// provinces do not send two fleets after the same squadron.
	for (size_t i = 0; i < m_vTasks.size(); i++)
	{
		if (m_vTasks[i].pTarget == NULL || m_vTasks[i].iUnitsNeeded <= 0) continue;
		for (size_t j = i + 1; j < m_vTasks.size(); )
		{
			if (m_vTasks[j].pTarget == m_vTasks[i].pTarget)
			{
				if (m_vTasks[j].iUnitsNeeded > m_vTasks[i].iUnitsNeeded)
					m_vTasks[i].iUnitsNeeded = m_vTasks[j].iUnitsNeeded;
				if (m_pPlayer->IsProvinceTacticsEnabled())
				{
					// Keep the local defenders and report owner of each
					// overlapping front, but share one demand per target.
					m_vTasks[j++].iUnitsNeeded = 0;
				}
				else m_vTasks.erase(m_vTasks.begin() + j);
			}
			else
			{
				j++;
			}
		}
	}
}

// Threat demand counts combat units only: civilians, workers, missionaries and
// cargo do not need a soldier each.
static int CountCombatUnitsOnPlot(CvPlot* pPlot)
{
	if (pPlot == NULL) return 0;
	int iCount = 0;
	for (int i = 0; i < pPlot->getNumUnits(); i++)
	{
		CvUnit* pUnit = pPlot->getUnitByIndex(i);
		if (pUnit != NULL && !pUnit->IsDead() && pUnit->IsCombatUnit())
			iCount++;
	}
	return iCount;
}

// Helper: evaluate enemy land threats in a province. Water plots are skipped so
// land garrisons are never ordered into the sea; ships are handled separately.
// The dispatcher prioritizes the province's own garrison before requesting aid
// from other provinces, so provincial units engage local threats first.
void CvNationalMilitaryDispatcher::EvaluateEnemyThreats(int iProv)
{
	// The capital may opt out of automatic defence; by default it is defended
	// like any other province.
	if (m_pPlayer->IsCapitalProvince(iProv)
		&& GC.getDefineINT("SUZERAIN_PROVINCE_AUTO_DEFEND_CAPITAL", false) <= 0)
		return;

	// Defensive dispatch applies to directly ruled provinces too: the player
	// may run a frontline province by hand, but its garrison still answers an
	// invasion automatically.
	if (m_pPlayer->GetProvinceWar(iProv) == 0) return;

	int iDefenseRadius = GC.getDefineINT("SUZERAIN_PROVINCE_DEFENSE_RADIUS", false);
	if (iDefenseRadius <= 0) return;

	// 0 (default) means one task per enemy stack, with no cap.
	int iMaxTasks = GC.getDefineINT("SUZERAIN_DISPATCH_MAX_TASKS_PER_PROVINCE", false);

	int iMinUnits = GC.getDefineINT("SUZERAIN_DISPATCH_DEFEND_MIN_UNITS", false);
	int iPerEnemy = GC.getDefineINT("SUZERAIN_DISPATCH_DEFEND_UNITS_PER_ENEMY", false);
	int iPriority = GC.getDefineINT("SUZERAIN_DISPATCH_DEFEND_PRIORITY", false);
	if (iMinUnits <= 0 || iPerEnemy <= 0 || iPriority <= 0)
		return; // not configured = no land dispatch

	// Strategic weighting: the capital first, then border provinces, then the
	// interior, so a nearby village does not outrank the heartland.
	int iPriorityBonus = 0;
	if (m_pPlayer->IsCapitalProvince(iProv)) iPriorityBonus = 3;
	else if (m_pPlayer->GetProvinceBorder(iProv) > 0) iPriorityBonus = 1;

	// Gather distinct land plots holding a visible enemy near a province city.
	struct ThreatPlot
	{
		CvPlot* pPlot;
		int iDistance;
		int iCount;
	};
	std::vector<ThreatPlot> vThreats;

	int iCityLoop = 0;
	for (CvCity* pCity = m_pPlayer->firstCity(&iCityLoop); pCity != NULL; pCity = m_pPlayer->nextCity(&iCityLoop))
	{
		if (m_pPlayer->GetCityProvince(pCity->GetID()) != iProv)
			continue;

		int iCityX = pCity->getX();
		int iCityY = pCity->getY();

		for (int dx = -iDefenseRadius; dx <= iDefenseRadius; dx++)
		{
			for (int dy = -iDefenseRadius; dy <= iDefenseRadius; dy++)
			{
				CvPlot* pPlot = GC.getMap().plot(iCityX + dx, iCityY + dy);
				if (pPlot == NULL) continue;

				// Land garrisons cannot engage ships; naval threats are separate.
				if (pPlot->isWater()) continue;

				if (pPlot->getVisibleEnemyDefender(m_pPlayer->GetID()) == NULL) continue;

				bool bKnown = false;
				for (size_t t = 0; t < vThreats.size(); t++)
				{
					if (vThreats[t].pPlot == pPlot)
					{
						bKnown = true;
						break;
					}
				}
				if (bKnown) continue;

				ThreatPlot kThreat;
				kThreat.pPlot = pPlot;
				kThreat.iDistance = plotDistance(pCity->getX(), pCity->getY(), pPlot->getX(), pPlot->getY());
				kThreat.iCount = CountCombatUnitsOnPlot(pPlot);
				vThreats.push_back(kThreat);
			}
		}
	}

	// Nearest threats first, capped by the configured task count.
	std::sort(vThreats.begin(), vThreats.end(),
		[](const ThreatPlot& a, const ThreatPlot& b) { return a.iDistance < b.iDistance; });

	int iTasksMade = 0;
	for (size_t t = 0; t < vThreats.size() && (iMaxTasks <= 0 || iTasksMade < iMaxTasks); t++)
	{
		MilitaryTask task;
		task.iType = PROVINCE_TASK_DEFEND;
		task.iPriority = iPriority + iPriorityBonus;
		task.iProvince = iProv;
		task.pTarget = vThreats[t].pPlot;
		task.iX = vThreats[t].pPlot->getX();
		task.iY = vThreats[t].pPlot->getY();
		task.iUnitsNeeded = std::max(iMinUnits, vThreats[t].iCount * iPerEnemy);
		task.iThreat = vThreats[t].iCount;

		m_vTasks.push_back(task);
		iTasksMade++;
	}
}

// Helper: evaluate enemy naval threats near a province's coastal cities.
void CvNationalMilitaryDispatcher::EvaluateNavalThreats(int iProv)
{
	if (m_pPlayer->IsCapitalProvince(iProv)
		&& GC.getDefineINT("SUZERAIN_PROVINCE_AUTO_DEFEND_CAPITAL", false) <= 0)
		return;

	// Naval defence also covers directly ruled coastal provinces.
	if (m_pPlayer->GetProvinceWar(iProv) == 0) return;

	int iRadius = GC.getDefineINT("SUZERAIN_NAVAL_DEFENSE_RADIUS", false);
	if (iRadius <= 0) return; // not configured = no naval defence

	// 0 (default) means one task per enemy stack, with no cap.
	int iMaxTasks = GC.getDefineINT("SUZERAIN_DISPATCH_MAX_TASKS_PER_PROVINCE", false);

	int iMinUnits = GC.getDefineINT("SUZERAIN_DISPATCH_DEFEND_MIN_UNITS", false);
	int iPerEnemy = GC.getDefineINT("SUZERAIN_DISPATCH_DEFEND_UNITS_PER_ENEMY", false);
	int iPriority = GC.getDefineINT("SUZERAIN_NAVAL_DISPATCH_PRIORITY", false);
	if (iMinUnits <= 0 || iPerEnemy <= 0 || iPriority <= 0)
		return; // not configured = no naval dispatch

	int iPriorityBonus = 0;
	if (m_pPlayer->IsCapitalProvince(iProv)) iPriorityBonus = 3;
	else if (m_pPlayer->GetProvinceBorder(iProv) > 0) iPriorityBonus = 1;

	struct SeaThreat
	{
		CvPlot* pPlot;
		int iDistance;
		int iCount;
	};
	std::vector<SeaThreat> vThreats;

	int iCityLoop = 0;
	for (CvCity* pCity = m_pPlayer->firstCity(&iCityLoop); pCity != NULL; pCity = m_pPlayer->nextCity(&iCityLoop))
	{
		if (m_pPlayer->GetCityProvince(pCity->GetID()) != iProv)
			continue;
		if (!pCity->isCoastal()) continue;

		for (int dx = -iRadius; dx <= iRadius; dx++)
		{
			for (int dy = -iRadius; dy <= iRadius; dy++)
			{
				CvPlot* pPlot = GC.getMap().plot(pCity->getX() + dx, pCity->getY() + dy);
				if (pPlot == NULL) continue;
				if (!pPlot->isWater()) continue;

				CvUnit* pEnemy = pPlot->getVisibleEnemyDefender(m_pPlayer->GetID());
				if (pEnemy == NULL) continue;

				bool bKnown = false;
				for (size_t t = 0; t < vThreats.size(); t++)
				{
					if (vThreats[t].pPlot == pPlot)
					{
						bKnown = true;
						break;
					}
				}
				if (bKnown) continue;

				SeaThreat kThreat;
				kThreat.pPlot = pPlot;
				kThreat.iDistance = plotDistance(pCity->getX(), pCity->getY(), pPlot->getX(), pPlot->getY());
				kThreat.iCount = CountCombatUnitsOnPlot(pPlot);
				vThreats.push_back(kThreat);
			}
		}
	}

	std::sort(vThreats.begin(), vThreats.end(),
		[](const SeaThreat& a, const SeaThreat& b) { return a.iDistance < b.iDistance; });

	int iTasksMade = 0;
	for (size_t t = 0; t < vThreats.size() && (iMaxTasks <= 0 || iTasksMade < iMaxTasks); t++)
	{
		MilitaryTask task;
		task.iType = PROVINCE_TASK_DEFEND_SEA;
		task.iPriority = iPriority + iPriorityBonus;
		task.iProvince = iProv;
		task.pTarget = vThreats[t].pPlot;
		task.iX = vThreats[t].pPlot->getX();
		task.iY = vThreats[t].pPlot->getY();
		task.iUnitsNeeded = std::max(iMinUnits, vThreats[t].iCount * iPerEnemy);
		task.iThreat = vThreats[t].iCount;

		m_vTasks.push_back(task);
		iTasksMade++;
	}
}

// Helper: evaluate barbarian threats in a province
void CvNationalMilitaryDispatcher::EvaluateBarbarianThreats(int iProv)
{
	if (m_pPlayer->IsCapitalProvince(iProv)) return;
	if (m_pPlayer->GetProvinceAutonomy(iProv) < 1) return;

	// Check if province has an active raid mission
	int iMissionType = m_pPlayer->GetProvinceMissionField(iProv, 0);
	if (iMissionType != 1) return;  // Not a raid mission

	int iState = m_pPlayer->GetProvinceMissionField(iProv, 4);
	if (iState == 2 || iState == 3) return;  // Already complete or failed

	int iX = m_pPlayer->GetProvinceMissionField(iProv, 1);
	int iY = m_pPlayer->GetProvinceMissionField(iProv, 2);
	int iRadius = GC.getDefineINT("SUZERAIN_PROVINCE_RAID_RADIUS", false);
	if (iRadius <= 0) return;

	// Find nearest barbarian unit or camp
	CvPlot* pTarget = NULL;
	int iBestDistance = INT_MAX;

	CvPlayer& kBarb = GET_PLAYER(BARBARIAN_PLAYER);
	int iBarbLoop = 0;
	for (CvUnit* pBarbUnit = kBarb.firstUnit(&iBarbLoop); pBarbUnit != NULL; pBarbUnit = kBarb.nextUnit(&iBarbLoop))
	{
		if (pBarbUnit->IsDead()) continue;
		int iDistance = plotDistance(iX, iY, pBarbUnit->getX(), pBarbUnit->getY());
		if (iDistance <= iRadius && iDistance < iBestDistance)
		{
			iBestDistance = iDistance;
			pTarget = pBarbUnit->plot();
		}
	}

	// If no barbarian units, look for camps
	if (pTarget == NULL)
	{
		for (int dx = -iRadius; dx <= iRadius && pTarget == NULL; dx++)
		{
			for (int dy = -iRadius; dy <= iRadius; dy++)
			{
				CvPlot* pPlot = GC.getMap().plot(iX + dx, iY + dy);
				if (pPlot == NULL) continue;
				if (pPlot->HasBarbarianCamp())
				{
					pTarget = pPlot;
					break;
				}
			}
		}
	}

	if (pTarget != NULL)
	{
		int iMinUnits = GC.getDefineINT("SUZERAIN_PROVINCE_RAID_MIN_UNITS", false);
		int iPriority = GC.getDefineINT("SUZERAIN_DISPATCH_RAID_PRIORITY", false);
		if (iMinUnits <= 0 || iPriority <= 0)
			return; // not configured = no raid dispatch

		MilitaryTask task;
		task.iType = PROVINCE_TASK_RAID;
		task.iPriority = iPriority;
		task.iProvince = iProv;
		task.pTarget = pTarget;
		task.iX = pTarget->getX();
		task.iY = pTarget->getY();
		task.iUnitsNeeded = iMinUnits;
		task.iThreat = iPriority;

		m_vTasks.push_back(task);
	}
	else
	{
		// No barbarians found - mission complete
		m_pPlayer->SetProvinceMissionState(iProv, 2);
		m_pPlayer->AddProvinceReport(iProv,
			CvPlayer::SuzerainReportType("SUZERAIN_REPORT_RAID_DONE", 5), 0, 0);
	}
}

// Dispatch units to tasks by priority. Provincial garrisons engage local threats
// first; cross-province reinforcements only arrive when the local pool runs dry.
void CvNationalMilitaryDispatcher::DispatchByPriority(void)
{
	const int iMinKeepPercent = GC.getDefineINT("SUZERAIN_DISPATCH_MIN_GARRISON_PERCENT", false);
	const int iMinPerCity = GC.getDefineINT("SUZERAIN_DISPATCH_MIN_GARRISON_PER_CITY", false);
	const int iLocalKeepPerCity = GC.getDefineINT("SUZERAIN_PROVINCE_DEFEND_MIN_PER_CITY", false);
	const int iCommitPercent = GC.getDefineINT("SUZERAIN_DISPATCH_MAX_COMMIT_PERCENT", false);
	const int iProvCount = m_pPlayer->GetProvinceCount();
	std::vector<int> vDrawn(iProvCount, 0);

	int iLandBudget = (iCommitPercent > 0 && iCommitPercent < 100)
		? (int)m_vIdleUnits.size() * iCommitPercent / 100
		: (int)m_vIdleUnits.size();
	int iSeaBudget = (iCommitPercent > 0 && iCommitPercent < 100)
		? (int)m_vIdleShips.size() * iCommitPercent / 100
		: (int)m_vIdleShips.size();

	struct Candidate
	{
		CvUnit* pUnit;
		int iProvince;
	};

	// A province keeps a per-city garrison floor before any unit may be drawn
	// away. An optional percentage-of-target floor can be added on top, but it
	// is off by default because a peacetime garrison can sit exactly on that
	// percentage and then never release a single unit.
	auto CanDraw = [&](int iProv) -> bool
	{
		if (iProv < 0 || iProv >= iProvCount) return true;

		const int iCities = m_pPlayer->GetProvinceCityCount(iProv);
		int iFloor = iCities * iMinPerCity;
		if (iMinKeepPercent > 0)
		{
			const int iPctFloor = m_pPlayer->GetProvinceGarrisonTarget(iProv) * iMinKeepPercent / 100;
			if (iPctFloor > iFloor) iFloor = iPctFloor;
		}
		if (iFloor <= 0) return true;

		const int iCurrent = m_pPlayer->GetProvinceGarrisonCount(iProv, true) - vDrawn[iProv];
		return iCurrent > iFloor;
	};

	auto FindBestIndex = [&](const std::vector<Candidate>& vUnits, int iX, int iY, bool bCheckFloor) -> int
	{
		int iBest = -1;
		int iBestDistance = INT_MAX;
		for (size_t k = 0; k < vUnits.size(); k++)
		{
			CvUnit* pUnit = vUnits[k].pUnit;
			if (pUnit == NULL) continue;
			if (bCheckFloor && !CanDraw(vUnits[k].iProvince)) continue;
			const int iDistance = plotDistance(pUnit->getX(), pUnit->getY(), iX, iY);
			if (iDistance < iBestDistance)
			{
				iBestDistance = iDistance;
				iBest = (int)k;
			}
		}
		return iBest;
	};

	for (size_t i = 0; i < m_vTasks.size(); i++)
	{
		const MilitaryTask& task = m_vTasks[i];

		bool bNaval = IsNavalTask(task.iType);
		const bool bDefensiveTask = (task.iType == PROVINCE_TASK_DEFEND
			|| task.iType == PROVINCE_TASK_DEFEND_SEA);
		std::vector<CvUnit*>* pPool = bNaval ? &m_vIdleShips : &m_vIdleUnits;
		int& iBudget = bNaval ? iSeaBudget : iLandBudget;

		// Split the pool into the province's own garrison and outside units.
		std::vector<Candidate> vLocal;
		std::vector<Candidate> vRemote;
		for (size_t j = 0; j < pPool->size(); j++)
		{
			CvUnit* pUnit = (*pPool)[j];
			if (pUnit == NULL) continue;

			int iUnitProvince = -1;
			CvPlot* pPlot = pUnit->plot();
			if (pPlot != NULL)
			{
				CvCity* pNearest = m_pPlayer->findClosestCity(*pPlot);
				if (pNearest != NULL)
					iUnitProvince = m_pPlayer->GetCityProvince(pNearest->GetID());
			}

			Candidate kCandidate;
			kCandidate.pUnit = pUnit;
			kCandidate.iProvince = iUnitProvince;
			// Land and naval defence both use the threatened province's own
			// garrison first.
			if (bDefensiveTask && iUnitProvince == task.iProvince)
			{
				vLocal.push_back(kCandidate);
			}
			else if (bNaval && iUnitProvince >= 0
				&& m_pPlayer->GetProvinceWar(iUnitProvince) > 0)
			{
				// A province at war keeps its fleet at home: with several naval
				// provinces under attack, the first task must not strip the
				// second province's squadron before its own task runs.
				continue;
			}
			else
			{
				vRemote.push_back(kCandidate);
			}
		}

		std::vector<CvUnit*> vAssigned;
		int iNeeded = task.iUnitsNeeded;
		int iLocalAvailable = (int)vLocal.size();
		// The province sends its surplus, never its last defenders: every city
		// keeps SUZERAIN_PROVINCE_DEFEND_MIN_PER_CITY units at home. A naval
		// task may sortie its whole local squadron.
		const int cities = m_pPlayer->GetProvinceCityCount(task.iProvince);
		// A unit allowed to leave the province can also defend its own home.
		const int iLocalKeep = bNaval ? 0 : cities * std::min(iLocalKeepPerCity, iMinPerCity);

		// The province's own garrison defends it without a floor check, but the
		// local keep is still honored.
		while (iNeeded > 0 && iLocalAvailable > iLocalKeep && !vLocal.empty())
		{
			const int k = FindBestIndex(vLocal, task.iX, task.iY, false);
			if (k < 0) break;
			CvUnit* pUnit = vLocal[k].pUnit;
			vLocal.erase(vLocal.begin() + k);
			iLocalAvailable--;

			AssignUnitToTask(pUnit, task);
			vAssigned.push_back(pUnit);
			pPool->erase(std::remove(pPool->begin(), pPool->end(), pUnit), pPool->end());
			// Local defence is not blocked by the budget, but it consumes it:
			// otherwise several provinces defending at once could spend the
			// whole pool locally and still let the remote loop draw 80% of the
			// original pool, leaving no reserve.
			if (iBudget > 0) iBudget--;
			iNeeded--;
		}

		// Outside units respect the source province floor and the national
		// commit budget, so a second front still has a reserve. Naval sorties
		// skip the land-garrison floor: fleet strength is not city garrison.
		while (iNeeded > 0 && !vRemote.empty() && iBudget > 0)
		{
			const int k = FindBestIndex(vRemote, task.iX, task.iY, !bNaval);
			if (k < 0) break;
			CvUnit* pUnit = vRemote[k].pUnit;
			const int iSource = vRemote[k].iProvince;
			vRemote.erase(vRemote.begin() + k);

			AssignUnitToTask(pUnit, task);
			vAssigned.push_back(pUnit);
			pPool->erase(std::remove(pPool->begin(), pPool->end(), pUnit), pPool->end());
			if (iSource >= 0 && iSource < iProvCount) vDrawn[iSource]++;
			iBudget--;
			iNeeded--;
		}

		// Log dispatch only when units actually moved, so the report log does
		// not fill with empty decisions.
		if (!vAssigned.empty())
		{
			int iLogType;
			if (bNaval)
				iLogType = CvPlayer::SuzerainReportType("SUZERAIN_REPORT_DISPATCH_SEA", 16);
			else if (task.iType == PROVINCE_TASK_DEFEND)
				iLogType = CvPlayer::SuzerainReportType("SUZERAIN_REPORT_DISPATCH_DEFEND", 10);
			else
				iLogType = CvPlayer::SuzerainReportType("SUZERAIN_REPORT_DISPATCH_RAID", 11);
			m_pPlayer->AddProvinceReport(task.iProvince, iLogType, task.iThreat, (int)vAssigned.size());

			if (task.iType == PROVINCE_TASK_RAID)
			{
				m_pPlayer->SetProvinceMissionState(task.iProvince, 1);  // Mission in progress
			}
		}
	}
}

// Find nearest available unit to a target
CvUnit* CvNationalMilitaryDispatcher::FindNearestUnit(const std::vector<CvUnit*>& vUnits, CvPlot* pTarget) const
{
	if (pTarget == NULL) return NULL;
	return FindNearestUnit(vUnits, pTarget->getX(), pTarget->getY());
}

CvUnit* CvNationalMilitaryDispatcher::FindNearestUnit(const std::vector<CvUnit*>& vUnits, int iX, int iY) const
{
	CvUnit* pBest = NULL;
	int iBestDistance = INT_MAX;

	for (size_t i = 0; i < vUnits.size(); i++)
	{
		CvUnit* pUnit = vUnits[i];
		if (pUnit == NULL) continue;

		int iDistance = plotDistance(pUnit->getX(), pUnit->getY(), iX, iY);
		if (iDistance < iBestDistance)
		{
			iBestDistance = iDistance;
			pBest = pUnit;
		}
	}

	return pBest;
}

// Assign a unit to a task
void CvNationalMilitaryDispatcher::AssignUnitToTask(CvUnit* pUnit, const MilitaryTask& task)
{
	if (pUnit == NULL) return;

	// Remember where this unit came from so it can return after the task.
	if (pUnit->GetHomeProvince() < 0)
	{
		CvPlot* pPlot = pUnit->plot();
		if (pPlot != NULL)
		{
			CvCity* pNearest = m_pPlayer->findClosestCity(*pPlot);
			if (pNearest != NULL)
			{
				int iHome = m_pPlayer->GetCityProvince(pNearest->GetID());
				if (iHome >= 0) pUnit->SetHomeProvince(iHome);
			}
		}
	}

	// Set task metadata
	SetUnitCurrentTask(pUnit, task.iType);
	SetUnitTaskProvince(pUnit, task.iProvince);
	SetUnitTaskPriority(pUnit, task.iPriority);

	// Push mission
	pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), task.iX, task.iY);
}

// Clear task tags of units whose queued orders have finished, so they can be
// reassigned and later return home instead of staying tagged forever.
void CvNationalMilitaryDispatcher::ReleaseFinishedTasks(void)
{
	if (m_pPlayer == NULL) return;

	int iLoop = 0;
	for (CvUnit* pUnit = m_pPlayer->firstUnit(&iLoop); pUnit != NULL; pUnit = m_pPlayer->nextUnit(&iLoop))
	{
		if (pUnit->IsDead()) continue;
		if (pUnit->HasProvinceOrder()) continue;

		int iTask = GetUnitCurrentTask(pUnit);
		if (iTask == PROVINCE_TASK_NONE || iTask == PROVINCE_TASK_PLAYER) continue;

		// A queued order means the unit is still executing the task.
		if (pUnit->GetLengthMissionQueue() > 0) continue;

		SetUnitCurrentTask(pUnit, PROVINCE_TASK_NONE);
		SetUnitTaskProvince(pUnit, -1);
		SetUnitTaskPriority(pUnit, 0);
	}
}

namespace
{
	bool AvailableGuard(CvUnit* unit);
	bool DefenseRoute(CvPlayer& owner, CvUnit* unit, CvPlot* goal, int limit, CvPlot*& stop, int& turns, PlayerTypes opponent = NO_PLAYER,
		CvPlot* objective = NULL, int minRange = 0);
}

// Send idle garrisons back toward their home province when they are far away.
void CvNationalMilitaryDispatcher::ReturnIdleGarrison(void)
{
	if (m_pPlayer == NULL) return;

	int iThreshold = GC.getDefineINT("SUZERAIN_RETURN_DISTANCE", false);
	if (iThreshold <= 0) return; // not configured = units stay where they are

	// During a war, finishing a defensive task must not send the unit home:
	// the front may still need it, and the next turn would march it right back.
	if (GC.getDefineINT("SUZERAIN_RETURN_DURING_WAR", false) <= 0
		&& GET_TEAM(m_pPlayer->getTeam()).getAtWarCount(true) > 0)
		return;

	int iLoop = 0;
	for (CvUnit* pUnit = m_pPlayer->firstUnit(&iLoop); pUnit != NULL; pUnit = m_pPlayer->nextUnit(&iLoop))
	{
		if (pUnit->IsDead()) continue;
		if (CvCivArmies::IsCommanded(*pUnit)) continue;
		if (pUnit->HasProvinceOrder()) continue;
		if (!pUnit->IsCombatUnit()) continue;

		int iDomain = pUnit->getDomainType();
		if (iDomain != DOMAIN_LAND && iDomain != DOMAIN_SEA) continue;
		bool bNaval = (iDomain == DOMAIN_SEA);

		if (!pUnit->canMove()) continue;
		if (pUnit->IsAutomated()) continue;
		if (pUnit->GetProvinceLevy() >= 0) continue;
		if (pUnit->GetLengthMissionQueue() > 0) continue;

		int iTask = GetUnitCurrentTask(pUnit);
		if (iTask != PROVINCE_TASK_NONE) continue;

		int iHome = pUnit->GetHomeProvince();
		if (iHome < 0) continue;

		// Home city: most populous city of the home province; ships need a
		// coastal one.
		CvCity* pHomeCity = NULL;
		int iBestPop = -1;
		int iCityLoop = 0;
		for (CvCity* pCity = m_pPlayer->firstCity(&iCityLoop); pCity != NULL; pCity = m_pPlayer->nextCity(&iCityLoop))
		{
			if (m_pPlayer->GetCityProvince(pCity->GetID()) != iHome) continue;
			if (bNaval && !pCity->isCoastal()) continue;
			if (pCity->getPopulation() > iBestPop)
			{
				iBestPop = pCity->getPopulation();
				pHomeCity = pCity;
			}
		}
		if (pHomeCity == NULL) continue;

		if (plotDistance(pUnit->getX(), pUnit->getY(), pHomeCity->getX(), pHomeCity->getY()) <= iThreshold)
			continue;

		if (m_pPlayer->IsProvinceTacticsEnabled())
		{
			if (!AvailableGuard(pUnit) || pUnit->GetCurrHitPoints() * 2 <= pUnit->GetMaxHitPoints()) continue;
			CvCity* nearCity = m_pPlayer->findClosestCity(*pUnit->plot());
			const int source = nearCity ? m_pPlayer->GetCityProvince(nearCity->GetID()) : -1;
			if (source < 0 || source == iHome || m_pPlayer->GetProvinceWar(source)) continue;
			bool busy = false;
			for (size_t t = 0; t < m_vTasks.size(); ++t)
				if (m_vTasks[t].iProvince == source) busy = true;
			if (busy) continue;
			CvPlot* stop = NULL;
			int turns = 0;
			if (!DefenseRoute(*m_pPlayer, pUnit, pHomeCity->plot(), INT_MAX, stop, turns)) continue;
			pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), stop->getX(), stop->getY(),
				bNaval ? 0 : CvUnit::MOVEFLAG_STAY_ON_LAND);
			continue;
		}
		pUnit->PushMission(CvTypes::getMISSION_MOVE_TO(), pHomeCity->getX(), pHomeCity->getY());
	}
}

// Cancel unit's current task
void CvNationalMilitaryDispatcher::CancelUnitTask(CvUnit* pUnit)
{
	if (pUnit == NULL) return;

	SetUnitCurrentTask(pUnit, PROVINCE_TASK_NONE);
	SetUnitTaskProvince(pUnit, -1);
	SetUnitTaskPriority(pUnit, 0);

	pUnit->ClearMissionQueue();
	pUnit->SetActivityType(ACTIVITY_AWAKE);
}

// Get/Set unit task data
int CvNationalMilitaryDispatcher::GetUnitCurrentTask(CvUnit* pUnit) const
{
	if (pUnit == NULL) return PROVINCE_TASK_NONE;
	return pUnit->GetProvinceTask();
}

void CvNationalMilitaryDispatcher::SetUnitCurrentTask(CvUnit* pUnit, int iTask)
{
	if (pUnit == NULL) return;
	pUnit->SetProvinceTask(iTask);
}

int CvNationalMilitaryDispatcher::GetUnitTaskProvince(CvUnit* pUnit) const
{
	if (pUnit == NULL) return -1;
	return pUnit->GetTaskProvince();
}

void CvNationalMilitaryDispatcher::SetUnitTaskProvince(CvUnit* pUnit, int iProv)
{
	if (pUnit == NULL) return;
	pUnit->SetTaskProvince(iProv);
}

int CvNationalMilitaryDispatcher::GetUnitTaskPriority(CvUnit* pUnit) const
{
	if (pUnit == NULL) return 0;
	return pUnit->GetTaskPriority();
}

void CvNationalMilitaryDispatcher::SetUnitTaskPriority(CvUnit* pUnit, int iPriority)
{
	if (pUnit == NULL) return;
	pUnit->SetTaskPriority(iPriority);
}

// Static comparator: higher priority first, then the bigger threat first so
// a large enemy stack is reinforced before a lone scout.
bool CvNationalMilitaryDispatcher::TaskPriorityComparator(const MilitaryTask& a, const MilitaryTask& b)
{
	if (a.iPriority != b.iPriority)
		return a.iPriority > b.iPriority;
	return a.iThreat > b.iThreat;
}

namespace
{
	int DefenseDistance(const CvPlot* a, const CvPlot* b)
	{
		return plotDistance(a->getX(), a->getY(), b->getX(), b->getY());
	}

	bool HomeGround(const CvPlayer& owner, const CvPlot* plot)
	{
		return plot && (plot->getOwner() == NO_PLAYER || plot->getOwner() == owner.GetID());
	}

	// A visible defender is not enough: getVisibleEnemyDefender alone
	// checks invisibility but does not require current sight of the tile.
	int VisibleInvaders(const CvPlayer& owner, CvPlot* target)
	{
		if (!target || !target->isVisible(owner.getTeam()) || !HomeGround(owner, target) || target->isCity()) return 0;
		int count = 0;
		for (int i = 0; i < target->getNumUnits(); ++i)
		{
			CvUnit* unit = target->getUnitByIndex(i);
			if (unit && !unit->IsDead() && !unit->isDelayedDeath() && !unit->isCargo() &&
				unit->IsCombatUnit() && unit->isEnemy(owner.getTeam(), target) &&
				!unit->isInvisible(owner.getTeam(), false)) ++count;
		}
		return count;
	}

	bool AvailableGuard(CvUnit* unit)
	{
		return unit && !unit->IsDead() && !unit->isDelayedDeath() && !unit->isFighting() &&
			!unit->isCargo() && !unit->isEmbarked() && !unit->IsBatchMark() && !unit->IsBusy() && !unit->IsDoingPartialMove() &&
			unit->GetActivityType() == ACTIVITY_AWAKE && unit->getArmyID() == -1 &&
			unit->GetProvinceTask() == PROVINCE_TASK_NONE && unit->GetProvinceLevy() < 0 &&
			!unit->IsAutomated() && !unit->GetLengthMissionQueue() && unit->canMove() &&
			unit->plot() && HomeGround(GET_PLAYER(unit->getOwner()), unit->plot());
	}
}

// Respect the configured hex radius, including across a wrapping map edge.
// A visible barbarian landing can trigger defence without a major-civ war.
void CvNationalMilitaryDispatcher::CollectVisibleThreats(int province, bool naval)
{
	CvPlayer& owner = *m_pPlayer;
	const bool capital = owner.IsCapitalProvince(province);
	if (capital && GC.getDefineINT("SUZERAIN_PROVINCE_AUTO_DEFEND_CAPITAL", false) <= 0) return;
	const int radius = GC.getDefineINT(naval ? "SUZERAIN_NAVAL_DEFENSE_RADIUS" : "SUZERAIN_PROVINCE_DEFENSE_RADIUS", false);
	const int priority = GC.getDefineINT(naval ? "SUZERAIN_NAVAL_DISPATCH_PRIORITY" : "SUZERAIN_DISPATCH_DEFEND_PRIORITY", false);
	const int minimum = GC.getDefineINT("SUZERAIN_DISPATCH_DEFEND_MIN_UNITS", false);
	const int perEnemy = GC.getDefineINT("SUZERAIN_DISPATCH_DEFEND_UNITS_PER_ENEMY", false);
	const int limit = GC.getDefineINT("SUZERAIN_DISPATCH_MAX_TASKS_PER_PROVINCE", false);
	if (radius <= 0 || priority <= 0 || minimum <= 0 || perEnemy <= 0) return;
	std::map<int, MilitaryTask> threats;
	int loop = 0;
	for (CvCity* city = owner.firstCity(&loop); city; city = owner.nextCity(&loop))
	{
		if (owner.GetCityProvince(city->GetID()) != province || (naval && !city->isCoastal())) continue;
		for (int x = -radius; x <= radius; ++x)
		for (int y = -radius; y <= radius; ++y)
		{
			CvPlot* plot = plotXYWithRangeCheck(city->getX(), city->getY(), x, y, radius);
			if (!plot || plot->isWater() != naval) continue;
			const int count = VisibleInvaders(owner, plot);
			if (!count) continue;
			MilitaryTask& task = threats[plot->GetPlotIndex()];
			const int distance = DefenseDistance(city->plot(), plot);
			const int urgency = priority + (capital ? 3 : owner.GetProvinceBorder(province) ? 1 : 0) +
				(distance <= 1 ? 5 : distance <= 2 ? 2 : 0);
			if (task.pTarget && task.iPriority >= urgency) continue;
			task.iPriority = urgency;
			task.iType = naval ? PROVINCE_TASK_DEFEND_SEA : PROVINCE_TASK_DEFEND;
			task.iProvince = province;
			task.pTarget = plot;
			task.iX = plot->getX();
			task.iY = plot->getY();
			task.iThreat = count;
			task.iUnitsNeeded = std::max(minimum, count * perEnemy);
		}
	}
	std::vector<MilitaryTask> tasks;
	for (std::map<int, MilitaryTask>::const_iterator it = threats.begin(); it != threats.end(); ++it)
		tasks.push_back(it->second);
	std::stable_sort(tasks.begin(), tasks.end(), TaskPriorityComparator);
	for (size_t i = 0; i < tasks.size() && (limit <= 0 || (int)i < limit); ++i)
		m_vTasks.push_back(tasks[i]);
}

namespace
{
	// Inspect the real unit path without replacing its mission or cached
	// destination. Commit only the first turn, then reacquire next turn.
	bool DefenseRoute(CvPlayer& owner, CvUnit* unit, CvPlot* goal, int limit, CvPlot*& stop, int& turns, PlayerTypes opponent,
		CvPlot* objective, int minRange)
	{
		const int flags = unit->getDomainType() == DOMAIN_LAND ? CvUnit::MOVEFLAG_STAY_ON_LAND : 0;
		CvTwoLayerPathFinder& finder = GC.getPathFinder();
		if (!finder.GenerateUnitPath(unit, unit->getX(), unit->getY(), goal->getX(), goal->getY(), flags, false))
			return false;
		const CvAStarNode* node = finder.GetLastNode();
		if (!node || node->m_iData2 > limit || node->m_iData2 <= 0) return false;
		turns = node->m_iData2;
		stop = NULL;
		CvPlot* shortStop = NULL;
		for (; node && node->m_pParent; node = node->m_pParent)
		{
			CvPlot* step = GC.getMap().plot(node->m_iX, node->m_iY);
			if (!step || (flags && step->isWater())) return false;
			if (opponent == NO_PLAYER)
			{
				if (!step->isVisible(owner.getTeam()) || !HomeGround(owner,step)) return false;
			}
			else
			{
				if (!step->isRevealed(owner.getTeam())) return false;
				const PlayerTypes known = step->getRevealedOwner(owner.getTeam());
				if (known != NO_PLAYER && known != owner.GetID() && known != opponent) return false;
			}
			if (step->isVisible(owner.getTeam()) && step->isVisibleEnemyUnit(unit)) return false;
			// Stop short on the same route if the escort would outrun the guns.
			if (node->m_iData2 == 1)
			{
				if (!stop) stop = step;
				if (objective && !shortStop && DefenseDistance(step,objective) >= minRange &&
					step->isVisible(owner.getTeam()) && !step->isCity() &&
					unit->canMoveInto(*step,CvUnit::MOVEFLAG_DESTINATION)) shortStop = step;
			}
		}
		if (objective && stop && DefenseDistance(stop,objective) < minRange)
		{
			if (!stop->isVisible(owner.getTeam()) || stop->isCity() ||
				!unit->canMoveInto(*stop,CvUnit::MOVEFLAG_DESTINATION)) return false;
			stop = shortStop;
		}
		return stop && stop != unit->plot() && unit->canMoveInto(*stop, CvUnit::MOVEFLAG_DESTINATION);
	}

	enum GuardAction { GUARD_MOVE, GUARD_MELEE, GUARD_SETUP, GUARD_SHOT };
	struct GuardPlan
	{
		int unitID;
		int source;
		int score;
		int turns;
		GuardAction action;
		CvPlot* stop;
		CvPlot* goal;
		GuardPlan() : unitID(-1), source(-1), score(INT_MIN), turns(0), action(GUARD_MOVE), stop(NULL), goal(NULL) {}
		void Consider(CvUnit* unit, int province, int value, int eta, GuardAction kind, CvPlot* next, CvPlot* dest)
		{
			if (value < score || (value == score && unit->GetID() >= unitID)) return;
			unitID = unit->GetID();
			source = province;
			score = value;
			turns = eta;
			action = kind;
			stop = next;
			goal = dest;
		}
	};

	// Fire before committing a melee unit. Refuse a losing exchange unless
	// it finishes the defender and leaves the attacker above one third HP.
	void ConsiderStrike(CvUnit* unit, int source, CvPlot* target, GuardPlan& plan)
	{
		if (unit->isOutOfAttacks() || target->isFighting()) return;
		CvUnit* enemy = target->getBestDefender(NO_PLAYER, unit->getOwner(), unit, true).pointer();
		if (!enemy || enemy->isDelayedDeath() || enemy->isInvisible(unit->getTeam(), false)) return;
		const int x = target->getX(), y = target->getY();
		if (unit->IsCanAttackRanged())
		{
			if (unit->canRangeStrikeAt(x, y, true, false))
			{
				const int damage = unit->GetRangeCombatDamage(enemy, NULL, false);
				if (damage > 0) plan.Consider(unit, source, 40000 + damage, 0, GUARD_SHOT, unit->plot(), unit->plot());
			}
			else if (unit->isMustSetUpToRangedAttack() && !unit->isSetUpForRangedAttack() &&
				unit->canSetUpForRangedAttack(unit->plot()) && unit->canEverRangeStrikeAt(x, y))
				plan.Consider(unit, source, 20000, 0, GUARD_SETUP, unit->plot(), unit->plot());
			return;
		}
		if (DefenseDistance(unit->plot(), target) != 1 || !unit->IsCanAttackWithMoveNow() ||
			!unit->canMoveInto(*target, CvUnit::MOVEFLAG_ATTACK | CvUnit::MOVEFLAG_DESTINATION)) return;
		const int attack = std::max(1, unit->GetMaxAttackStrength(unit->plot(), target, enemy));
		const int defense = std::max(1, enemy->GetMaxDefenseStrength(target, unit));
		const int dealt = unit->getCombatDamage(attack, defense, unit->getDamage(), false, false, false);
		const int taken = enemy->getCombatDamage(defense, attack, enemy->getDamage(), false, false, false);
		if (unit->GetCurrHitPoints() - taken <= unit->GetMaxHitPoints() / 3) return;
		if (dealt < taken && dealt < enemy->GetCurrHitPoints()) return;
		plan.Consider(unit, source, 30000 + dealt - taken, 0, GUARD_MELEE, target, target);
	}

	bool CanCover(CvUnit* unit, CvPlot* tile, CvPlot* target)
	{
		if (!unit->IsCanAttackRanged()) return DefenseDistance(tile, target) == 1;
#if defined(MOD_AI_SMART_V3)
		return unit->canEverRangeStrikeAt(target->getX(), target->getY(), tile);
#else
		return DefenseDistance(tile, target) <= unit->GetRange() && (unit->IsRangeAttackIgnoreLOS() ||
			tile->canSeePlot(target, unit->getTeam(), unit->GetRange(), unit->getFacingDirection(true), unit->getDomainType()));
#endif
	}

	// Rank legal firing or screening positions. Prefer distance from the
	// enemy for ranged units, use actual path turns to compare arrivals.
	void ConsiderPosition(CvPlayer& owner, CvUnit* unit, int source, CvPlot* target, int limit,
		const std::set<int>& reserved, int& searches, GuardPlan& plan)
	{
		const bool ranged = unit->IsCanAttackRanged();
		const int radius = ranged ? std::min(4, unit->GetRange()) : 1;
		if (CanCover(unit, unit->plot(), target)) return;
		const bool protect = ranged && radius > 1 && unit->getDomainType() == DOMAIN_LAND &&
			owner.isHuman() && owner.IsProvinceSiegeEnabled() && !owner.IsCapitalProvince(source) &&
			owner.GetProvinceAutonomy(source) == 2;
		typedef std::pair<int, int> Spot;
		std::vector<Spot> spots;
		for (int x = -radius; x <= radius; ++x)
		for (int y = -radius; y <= radius; ++y)
		{
			CvPlot* tile = plotXYWithRangeCheck(target->getX(), target->getY(), x, y, radius);
			if (!tile || tile == target || !tile->isVisible(owner.getTeam()) || !HomeGround(owner, tile) ||
				reserved.count(tile->GetPlotIndex()) || tile->isWater() != (unit->getDomainType() == DOMAIN_SEA) ||
				tile->isVisibleEnemyUnit(unit) || !unit->canMoveInto(*tile, CvUnit::MOVEFLAG_DESTINATION) ||
				!CanCover(unit, tile, target)) continue;
			const int exposure = ranged && DefenseDistance(tile, target) == 1 ? 100 : 0;
			spots.push_back(Spot(exposure + DefenseDistance(unit->plot(), tile), tile->GetPlotIndex()));
		}
		std::sort(spots.begin(), spots.end());
		for (size_t i = 0; i < spots.size() && i < 4 && searches > 0; ++i)
		{
			CvPlot* goal = GC.getMap().plotByIndex(spots[i].second);
			CvPlot* stop = NULL;
			int turns = 0;
			--searches;
			if (!DefenseRoute(owner, unit, goal, limit, stop, turns) || reserved.count(stop->GetPlotIndex())) continue;
			// A short route is not a safe route. Do not deploy artillery
			// next to visible hostiles without a defender on its stopping tile.
			if (protect && !stop->isCity() && !stop->getNumDefenders(owner.GetID()))
			{
				bool exposed = false;
				for (int dir = 0; dir < NUM_DIRECTION_TYPES; ++dir)
				{
					CvPlot* adjacent = plotDirection(stop->getX(),stop->getY(),(DirectionTypes)dir);
					if (adjacent && adjacent->isVisible(owner.getTeam()) && adjacent->isVisibleEnemyUnit(unit))
					{ exposed = true; break; }
				}
				if (exposed) continue;
			}
			const int danger = std::max(owner.GetPlotDanger(*stop), owner.GetPlotDanger(*goal));
			const int strength = std::max(1, unit->GetBaseCombatStrengthConsideringDamage());
			const int risk = std::min(500, std::max(0, danger) / strength);
			const int exposed = ranged && DefenseDistance(goal, target) == 1 ? 1200 : 0;
			const int health = 100 * unit->GetCurrHitPoints() / std::max(1, unit->GetMaxHitPoints());
			const int score = 10000 - 1000 * turns - risk - exposed + health + std::min(100, strength);
			plan.Consider(unit, source, score, turns, GUARD_MOVE, stop, goal);
			if (turns == 1 && !exposed && !risk) break;
		}
	}

	// Setup through the normal unit setter charges the configured movement
	// cost without a human mission timer blocking a legal same-turn shot.
	bool PrepareBattery(CvUnit* unit)
	{
		if (!unit->CanStartMission(CvTypes::getMISSION_SET_UP_FOR_RANGED_ATTACK(), -1, -1, unit->plot()))
			return false;
		unit->setSetUpForRangedAttack(true);
		return true;
	}

	// Revalidate after PushMission. Combat and Lua events may have removed
	// the original unit synchronously. Do not claim a failed push.
	bool IssueGuardPlan(CvPlayer& owner, const GuardPlan& plan, const MilitaryTask& task)
	{
		CvUnit* unit = owner.getUnit(plan.unitID);
		if (!AvailableGuard(unit) || !VisibleInvaders(owner, task.pTarget) || task.pTarget->isFighting()) return false;
		const int moves = unit->getMoves();
		const int attacks = unit->getNumAttacksMadeThisTurn();
		CvPlot* start = unit->plot();
		if (plan.action == GUARD_SHOT)
			unit->PushMission(CvTypes::getMISSION_RANGE_ATTACK(), task.iX, task.iY);
		else if (plan.action == GUARD_SETUP)
		{
			if (owner.isHuman() && owner.IsProvinceSiegeEnabled() && !owner.IsCapitalProvince(plan.source) &&
				owner.GetProvinceAutonomy(plan.source) == 2 && unit->getDomainType() == DOMAIN_LAND && PrepareBattery(unit))
			{
				if (AvailableGuard(unit) && unit->canRangeStrikeAt(task.iX,task.iY,true,false))
					unit->PushMission(CvTypes::getMISSION_RANGE_ATTACK(), task.iX, task.iY);
			}
			else unit->PushMission(CvTypes::getMISSION_SET_UP_FOR_RANGED_ATTACK());
		}
		else
		{
			const int flags = unit->getDomainType() == DOMAIN_LAND ? CvUnit::MOVEFLAG_STAY_ON_LAND : 0;
			unit->PushMission(CvTypes::getMISSION_MOVE_TO(), plan.stop->getX(), plan.stop->getY(), flags);
		}
		unit = owner.getUnit(plan.unitID);
		if (!unit || unit->IsDead() || unit->isDelayedDeath()) return false;
		if (!unit->GetLengthMissionQueue() && !unit->isFighting() && start == unit->plot() &&
			moves == unit->getMoves() && attacks == unit->getNumAttacksMadeThisTurn() && !(plan.action == GUARD_SETUP && unit->isSetUpForRangedAttack())) return false;
		if (unit->GetProvinceTask() == PROVINCE_TASK_NONE)
		{
			if (unit->GetHomeProvince() < 0) unit->SetHomeProvince(plan.source);
			unit->SetProvinceTask(task.iType);
			unit->SetTaskProvince(task.iProvince);
			unit->SetTaskPriority(task.iPriority);
		}
		return true;
	}
	// An unassigned town has no entry in the provincial threat table.
	// Use only survivors already based here, after ordinary home defense.
	void HoldCampaignGains(CvPlayer& owner, const CampaignPosts& posts)
	{
		const int radius = std::min(4, GC.getDefineINT("SUZERAIN_PROVINCE_DEFENSE_RADIUS", false));
		const int limit = std::min(3, GC.getDefineINT("SUZERAIN_DISPATCH_TURN_LIMIT", false));
		if (radius <= 0 || limit <= 0 || GC.getDefineINT("SUZERAIN_DISPATCH_DEFEND_PRIORITY", false) <= 0 ||
			GC.getDefineINT("SUZERAIN_DISPATCH_DEFEND_MIN_UNITS", false) <= 0 ||
			GC.getDefineINT("SUZERAIN_DISPATCH_DEFEND_UNITS_PER_ENEMY", false) <= 0) return;
		std::map<int, std::vector<int> > local;
		int loop = 0;
		for (CvUnit* unit = owner.firstUnit(&loop); unit; unit = owner.nextUnit(&loop))
		{
			if (unit->getDomainType() != DOMAIN_LAND || !unit->IsCombatUnit() || !AvailableGuard(unit) ||
				unit->GetCurrHitPoints() * 2 <= unit->GetMaxHitPoints() || unit->GetHomeProvince() < 0) continue;
			CvCity* home = owner.findClosestCity(*unit->plot());
			if (!home || DefenseDistance(home->plot(),unit->plot()) > 4) continue;
			CampaignPosts::const_iterator it = posts.find(home->GetID());
			if (it != posts.end() && it->second.count(unit->GetHomeProvince()))
				local[home->GetID()].push_back(unit->GetID());
		}
		std::set<int> reservedSeats;
		for (CampaignPosts::const_iterator it = posts.begin(); it != posts.end(); ++it)
		{
			CvCity* city = owner.getCity(it->first);
			const std::vector<int>& pool = local[it->first];
			if (!city || city->GetID() != it->first || pool.empty() || owner.GetCityProvince(it->first) >= 0) continue;
			CvPlot* town = city->plot();
			// Fill one vacant garrison. Prefer a ranged defender that can
			// keep firing without having to leave the city.
			if (!town->getNumDefenders(owner.GetID()))
			{
				GuardPlan seat;
				for (size_t k = 0; k < pool.size(); ++k)
				{
					CvUnit* u = owner.getUnit(pool[k]);
					if (!AvailableGuard(u) || u->plot()->isCity()) continue;
					CvPlot* stop = NULL;
					int turns = 0;
					if (!DefenseRoute(owner,u,town,limit,stop,turns)) continue;
					if (stop != town && (owner.GetPlotDanger(*stop) > 0 || reservedSeats.count(stop->GetPlotIndex()))) continue;
					const int score = (u->IsCanAttackRanged() ? 150 : 0) - 200 * turns - u->getDamage();
					seat.Consider(u,u->GetHomeProvince(),score,turns,GUARD_MOVE,stop,town);
				}
				CvUnit* u = seat.unitID < 0 ? NULL : owner.getUnit(seat.unitID);
				if (AvailableGuard(u))
				{
					u->PushMission(CvTypes::getMISSION_MOVE_TO(),seat.stop->getX(),seat.stop->getY(),CvUnit::MOVEFLAG_STAY_ON_LAND);
					u = owner.getUnit(seat.unitID);
					if (u && u->plot() == seat.stop) reservedSeats.insert(seat.stop->GetPlotIndex());
				}
			}
			typedef std::pair<int,int> Contact;
			std::vector<Contact> targets;
			for (int x = -radius; x <= radius; ++x)
			for (int y = -radius; y <= radius; ++y)
			{
				CvPlot* tile = plotXYWithRangeCheck(town->getX(),town->getY(),x,y,radius);
				if (tile && tile->isVisible(owner.getTeam()) && !tile->isWater() && VisibleInvaders(owner,tile))
					targets.push_back(Contact(DefenseDistance(town,tile),tile->GetPlotIndex()));
			}
			std::sort(targets.begin(),targets.end());
			std::set<int> reserved;
			int searches = 24;
			// First spend available shots, then counterattack or reposition.
			for (int pass = 0; pass < 3; ++pass)
			for (size_t k = 0; k < pool.size(); ++k)
			{
				CvUnit* u = owner.getUnit(pool[k]);
				if (!AvailableGuard(u) || u->isOutOfAttacks() || (pass < 2 && u->IsCanAttackRanged() != (pass == 0))) continue;
				if (pass == 2 && reservedSeats.count(u->plot()->GetPlotIndex())) continue;
				if (u->plot()->isCity() && (!u->IsCanAttackRanged() || pass == 2)) continue;
				GuardPlan plan;
				MilitaryTask task;
				for (size_t j = 0; j < targets.size(); ++j)
				{
					CvPlot* tile = GC.getMap().plotByIndex(targets[j].second);
					if (tile->isFighting() || !VisibleInvaders(owner,tile)) continue;
					if (pass < 2) ConsiderStrike(u,u->GetHomeProvince(),tile,plan);
					else if (targets[j].first <= 2)
						ConsiderPosition(owner,u,u->GetHomeProvince(),tile,limit,reserved,searches,plan);
					if (plan.unitID < 0) continue;
					if (pass == 2 && (DefenseDistance(town,plan.stop) > 4 || DefenseDistance(town,plan.goal) > 4))
					{
						plan = GuardPlan();
						continue;
					}
					task.pTarget = tile;
					task.iX = tile->getX();
					task.iY = tile->getY();
					task.iType = PROVINCE_TASK_DEFEND;
					task.iProvince = u->GetHomeProvince();
					task.iPriority = GC.getDefineINT("SUZERAIN_DISPATCH_DEFEND_PRIORITY", false);
					break;
				}
				if (plan.unitID >= 0 && IssueGuardPlan(owner,plan,task))
				{
					reserved.insert(plan.goal->GetPlotIndex());
					reserved.insert(plan.stop->GetPlotIndex());
				}
			}
		}
	}

}

namespace
{
	// On a thin front, preserve a screen around our own cities while
	// the campaign waits for a viable mixed column. Count only local
	// combatants, never inspect the opponent's army outside our sight.
	std::set<int> MusterDefense(CvPlayer& owner)
	{
		std::set<int> provinces;
		if (!owner.isHuman() || !owner.IsProvinceSiegeEnabled()) return provinces;
		const SiegeSlots active = ActiveCityOrders(owner,false);
		for (SiegeSlots::const_iterator it = active.begin(); it != active.end(); ++it)
		{
			const int p = it->first, s = it->second;
			const int state = owner.GetProvinceMissionFieldAt(p,s,4);
			if (owner.GetProvinceMissionFieldAt(p,s,0) != 3 || (state != 0 && state != 4) ||
				owner.GetProvinceCityCount(p) <= 0) continue;
			bool advancing = false;
			for (SiegeSlots::const_iterator other = active.begin(); other != active.end(); ++other)
				if (owner.GetProvinceMissionFieldAt(other->first,other->second,4) == 1 &&
					SharedFront(owner,active,p,other->first)) advancing = true;
			// Leave a large expedition to the normal deployment planner.
			if (!advancing && owner.GetProvinceGarrisonCount(p,true,true) <= 5 * owner.GetProvinceCityCount(p))
				provinces.insert(p);
		}
		return provinces;
	}

	// Avoid walking into a crossfire just to get one hex closer to a
	// distant contact. Use only visible enemies in local defensive tasks.
	int ScreenRisk(const std::vector<CvPlot*>& contacts, CvPlot* at)
	{
		int risk = 0;
		for (size_t i = 0; i < contacts.size(); ++i)
		{
			const int d = DefenseDistance(contacts[i],at);
			risk += d == 1 ? 9 : d == 2 ? 4 : d == 3 ? 1 : 0;
		}
		return at->isCity() ? 0 : risk;
	}

	bool RegroupGuard(CvPlayer& owner, CvUnit* u, CvCity* home, int province,
		const std::vector<CvPlot*>& contacts, std::set<int>& reserved)
	{
		if (!home || u->plot()->isCity() || contacts.empty()) return false;
		CvPlot* start = u->plot();
		CvPlot* town = home->plot();
		const int d = DefenseDistance(start,town);
		if (d > 5 || start->getArea() != town->getArea()) return false;
		const int risk = ScreenRisk(contacts,start);
		const bool hurt = u->GetCurrHitPoints() * 2 <= u->GetMaxHitPoints();
		const bool ranged = u->IsCanAttackRanged();
		if (hurt && !risk) return false;
		// Fit infantry must keep the ring between city and attacker.
		if (!hurt && !ranged && d <= 2) return false;
		if (!hurt && ranged && d <= 2 && risk < 9 && town->getNumDefenders(owner.GetID())) return false;
		CvPlot* best = NULL;
		int score = (hurt ? 12 : 3) * risk + 14 * d;
		for (int x = -2; x <= 2; ++x)
		for (int y = -2; y <= 2; ++y)
		{
			CvPlot* tile = plotXYWithRangeCheck(u->getX(),u->getY(),x,y,2);
			if (!tile || tile == start || !tile->isVisible(owner.getTeam()) || !HomeGround(owner,tile) ||
				tile->isWater() || reserved.count(tile->GetPlotIndex()) || tile->isVisibleEnemyUnit(u) ||
				(tile->isCity() && tile != town) || !u->canMoveInto(*tile,CvUnit::MOVEFLAG_DESTINATION)) continue;
			const int gap = DefenseDistance(tile,town);
			if (gap > d || (gap > 2 && gap == d)) continue;
			if (!hurt && !ranged && (!gap || gap > 2)) continue;
			const int exposure = ScreenRisk(contacts,tile);
			const int value = (hurt ? 12 : 3) * exposure + 14 * gap - (tile == town ? 100 : 0);
			if (value >= score || (hurt && exposure >= risk && tile != town)) continue;
			int turns = 0;
			CvPlot* stop = NULL;
			if (!DefenseRoute(owner,u,tile,1,stop,turns) || stop != tile) continue;
			score = value;
			best = stop;
		}
		if (!best) return false;
		const int id = u->GetID();
		u->PushMission(CvTypes::getMISSION_MOVE_TO(),best->getX(),best->getY(),CvUnit::MOVEFLAG_STAY_ON_LAND);
		u = owner.getUnit(id);
		if (!u || u->IsDead() || u->isDelayedDeath() || (u->plot() == start && !u->GetLengthMissionQueue())) return false;
		reserved.insert(best->GetPlotIndex());
		if (u->GetProvinceTask() == PROVINCE_TASK_NONE)
		{
			if (u->GetHomeProvince() < 0) u->SetHomeProvince(province);
			u->SetProvinceTask(PROVINCE_TASK_DEFEND);
			u->SetTaskProvince(province);
			u->SetTaskPriority(GC.getDefineINT("SUZERAIN_DISPATCH_DEFEND_PRIORITY", false));
		}
		return true;
	}
}

// Run only after the engine has reset the cities' attack flags. Calling
// this before CvCity::doTurn would let a city fire twice in one turn.
void CvNationalMilitaryDispatcher::DefendCampaignCities()
{
	if (!m_pPlayer || !m_pPlayer->isHuman() || !m_pPlayer->IsProvinceSiegeEnabled()) return;
	CvPlayer& owner = *m_pPlayer;
	const int radius = std::min(4, GC.getDefineINT("SUZERAIN_PROVINCE_DEFENSE_RADIUS", false));
	if (radius <= 0 || GC.getDefineINT("SUZERAIN_DISPATCH_DEFEND_PRIORITY", false) <= 0) return;
	const int now = GC.getGame().getGameTurn();
	std::set<int> authorized = MusterDefense(owner);
	for (int p = 0; p < owner.GetProvinceCount(); ++p)
	{
		if (owner.IsCapitalProvince(p) || owner.GetProvinceAutonomy(p) != 2) continue;
		for (int s = 0; s < owner.GetProvinceMissionCount(p); ++s)
		{
			const int state = owner.GetProvinceMissionFieldAt(p,s,4);
			if (owner.GetProvinceMissionFieldAt(p,s,0) != 3 || state != 2 ||
				!owner.GetProvinceMissionFieldAt(p,s,5) || owner.GetProvinceMissionFieldAt(p,s,3) < now) continue;
			const int enemy = owner.GetProvinceMissionFieldAt(p,s,6) - 1;
			if (enemy < 0 || enemy >= MAX_MAJOR_CIVS) continue;
			authorized.insert(p);
		}
	}
	if (authorized.empty()) return;
	std::vector<int> towns;
	int loop = 0;
	for (CvCity* c = owner.firstCity(&loop); c; c = owner.nextCity(&loop))
		if (authorized.count(owner.GetCityProvince(c->GetID()))) towns.push_back(c->GetID());
	const bool previous = CvUnit::dispatchingNetMessage();
	CvUnit::dispatchingNetMessage(true);
	for (size_t i = 0; i < towns.size(); ++i)
	{
		CvCity* city = owner.getCity(towns[i]);
		if (!city || city->GetID() != towns[i] || city->isFighting() || !city->canRangeStrike()) continue;
		const int range = std::min(radius,city->getBombardRange());
		CvPlot* aim = NULL;
		int best = INT_MIN;
		for (int x = -range; x <= range; ++x)
		for (int y = -range; y <= range; ++y)
		{
			CvPlot* tile = plotXYWithRangeCheck(city->getX(),city->getY(),x,y,range);
			if (!VisibleInvaders(owner,tile) || tile->isWater() || tile->isFighting() ||
				!city->canRangeStrikeAt(tile->getX(),tile->getY())) continue;
			CvUnit* target = city->rangedStrikeTarget(tile);
			if (!target || target->isDelayedDeath() || target->isCargo() || !target->IsCombatUnit() ||
				!target->isEnemy(owner.getTeam(),tile) || target->isInvisible(owner.getTeam(),false)) continue;
			const int hit = city->rangeCombatDamage(target,NULL,false);
			if (hit <= 0) continue;
			const bool breach = DefenseDistance(city->plot(),tile) == 1 && target->IsCanAttackWithMove() && !target->isNoCapture();
			const int score = (hit >= target->GetCurrHitPoints() ? 6000 : 0) + (breach ? 4000 : 0) +
				(target->IsCanAttackRanged() ? 750 : 0) + target->getDamage() * 4 + std::min(hit,200);
			if (score > best) { aim = tile; best = score; }
		}
		if (aim) city->rangeStrike(aim->getX(),aim->getY());
	}
	CvUnit::dispatchingNetMessage(previous);
}

void CvNationalMilitaryDispatcher::DispatchTacticalDefense()
{
	if (m_vTasks.empty()) return;
	CvPlayer& owner = *m_pPlayer;
	const int count = owner.GetProvinceCount();
	const int limit = std::min(12, GC.getDefineINT("SUZERAIN_DISPATCH_TURN_LIMIT", false));
	const int keep = std::max(0, GC.getDefineINT("SUZERAIN_DISPATCH_MIN_GARRISON_PER_CITY", false));
	const int pct = std::min(100, std::max(0, GC.getDefineINT("SUZERAIN_DISPATCH_MIN_GARRISON_PERCENT", false)));
	const int commit = GC.getDefineINT("SUZERAIN_DISPATCH_MAX_COMMIT_PERCENT", false);
	struct Guard { int id; int source; bool naval; };
	const std::set<int> muster = MusterDefense(owner);
	std::vector<Guard> guards;
	std::vector<int> land(count, 0), ships(count, 0), floor(count, 0), threatened(count, 0);
	int budget[2] = {0, 0};
	// A shared target is local to every province that spotted it. Keep
	// their guards eligible here while blocking exports to other fronts.
	typedef std::map<int, size_t> LocalTasks;
	std::map<int, LocalTasks> fronts;
	for (size_t i = 0; i < m_vTasks.size(); ++i)
	{
		const MilitaryTask& task = m_vTasks[i];
		threatened[task.iProvince] = 1;
		fronts[task.pTarget->GetPlotIndex()][task.iProvince] = i;
	}
	for (int p = 0; p < count; ++p)
	{
		floor[p] = std::max(keep * owner.GetProvinceCityCount(p), owner.GetProvinceGarrisonTarget(p) * pct / 100);
		if (owner.GetProvinceWar(p)) threatened[p] = 1;
	}
	for (int sea = 0; sea < 2; ++sea)
	{
		const std::vector<CvUnit*>& pool = sea ? m_vIdleShips : m_vIdleUnits;
		for (size_t i = 0; i < pool.size(); ++i)
		{
			CvUnit* unit = pool[i];
			if (!AvailableGuard(unit) || unit->GetCurrHitPoints() * 2 <= unit->GetMaxHitPoints()) continue;
			CvCity* nearest = owner.findClosestCity(*unit->plot());
			const int source = nearest ? owner.GetCityProvince(nearest->GetID()) : -1;
			if (source < 0 || source >= count) continue;
			if (owner.IsCapitalProvince(source) && GC.getDefineINT("SUZERAIN_PROVINCE_AUTO_DEFEND_CAPITAL", false) <= 0) continue;
			const Guard guard = {unit->GetID(), source, sea != 0};
			guards.push_back(guard);
			++(sea ? ships : land)[source];
			++budget[sea];
		}
		if (commit > 0 && commit < 100) budget[sea] = budget[sea] * commit / 100;
	}

	// Protect the second wave from distant patrols until the column forms.
	// An advancing column only needs the three-tile screen.
	std::vector<CvPlot*> objectives(count, NULL);
	std::vector<int> approach(count, 3);
	bool hasObjective = false;
	if (!owner.isHuman() && owner.IsProvincePlanningEnabled() && owner.IsProvinceSiegeEnabled())
	{
		const SiegeSlots active = ActiveCityOrders(owner,false);
		for (SiegeSlots::const_iterator it = active.begin(); it != active.end(); ++it)
		{
			const int p = it->first, slot = it->second;
			const int cities = owner.GetProvinceCityCount(p);
			if (cities <= 0) continue;
			CvPlot* goal = GC.getMap().plot(owner.GetProvinceMissionFieldAt(p,slot,1),
				owner.GetProvinceMissionFieldAt(p,slot,2));
			if (goal && goal->isVisible(owner.getTeam()))
			{
				objectives[p] = goal;
				if (owner.GetProvinceMissionFieldAt(p,slot,4) != 1)
				{
					if (SP_SMART_WAR_AI_ON && owner.isMajorCiv())
					{
						// A small mixed column needs another tile of protection.
						// Below three units it cannot launch a new assault.
						const int spare = land[p] - floor[p];
						approach[p] = spare >= 3 && spare < 2 * NUM_DIRECTION_TYPES ? 6 : 5;
					}
					else if (land[p] < floor[p] + 2 * cities) approach[p] = 5;
				}
				hasObjective = true;
			}
		}
	}

	// A distant contact can use a stationary volley, but it must not
	// draw the expedition away from its axis before muster.
	std::set<int> campaigning;
	std::vector<int> batteryFloor(count, INT_MAX);
	if (owner.isHuman() && owner.IsProvinceSiegeEnabled())
	{
		const SiegeSlots orders = ActiveCityOrders(owner,false);
		for (SiegeSlots::const_iterator it = orders.begin(); it != orders.end(); ++it)
		{
			const int p = it->first;
			if (owner.GetProvinceMissionFieldAt(p,it->second,0) != 3) continue;
			campaigning.insert(p);
			batteryFloor[p] = floor[p] + 2 * owner.GetProvinceCityCount(p);
		}
	}
	// Only a delegated campaign can reserve a siege gun. Recheck the
	// idle surplus as each local sortie takes units out of the pool.
	const auto reserveGun = [&land, &batteryFloor](CvUnit* unit, int p)
	{
		return land[p] >= batteryFloor[p] && unit->GetCurrHitPoints() * 4 >= unit->GetMaxHitPoints() * 3 &&
			unit->IsCanAttackRanged() && unit->isMustSetUpToRangedAttack() && !unit->plot()->isCity();
	};
	std::set<int> used, reserved;
	std::vector<int> sent(m_vTasks.size(), 0), remote(m_vTasks.size(), 0), latest(m_vTasks.size(), 0);
	std::vector<int> committed(m_vTasks.size(), 0), probes(m_vTasks.size(), 96);
	// Use local fire before pathfinding. Otherwise an early movement order
	// for one stack can spend the only shot covering another approach.
	if (owner.isHuman() && owner.IsProvinceSiegeEnabled())
	{
		typedef std::pair<int, size_t> Battery;
		typedef std::vector<size_t> Targets;
		std::vector<Targets> arcs(guards.size());
		std::vector<Battery> batteries;
		std::vector<int> distance(m_vTasks.size(), INT_MAX);
		std::vector<int> threatenedCity(m_vTasks.size(), -1);
		for (size_t i = 0; i < m_vTasks.size(); ++i)
		{
			const MilitaryTask& task = m_vTasks[i];
			if (task.iUnitsNeeded <= 0 || IsNavalTask(task.iType)) continue;
			CvCity* home = owner.findClosestCity(*task.pTarget);
			if (!home) continue;
			distance[i] = DefenseDistance(home->plot(),task.pTarget);
			if (distance[i] <= 2 && !muster.empty() && home->getDamage() * 3 >= home->GetMaxHitPoints())
			{
				const int province = owner.GetCityProvince(home->GetID());
				if (muster.count(province)) threatenedCity[i] = province;
			}
		}
		for (size_t k = 0; k < guards.size(); ++k)
		{
			const Guard& g = guards[k];
			if (g.naval || owner.IsCapitalProvince(g.source) || owner.GetProvinceAutonomy(g.source) != 2) continue;
			CvUnit* gun = owner.getUnit(g.id);
			if (!AvailableGuard(gun) || !gun->IsCanAttackRanged() || gun->isOutOfAttacks()) continue;
			for (size_t i = 0; i < m_vTasks.size(); ++i)
			{
				CvPlot* tile = m_vTasks[i].pTarget;
				if (distance[i] == INT_MAX || !fronts[tile->GetPlotIndex()].count(g.source) ||
					DefenseDistance(gun->plot(),tile) > gun->GetRange() || !CanCover(gun,gun->plot(),tile)) continue;
				if (distance[i] > 2 && tile->getOwner() != owner.GetID() && reserveGun(gun,g.source) &&
					DefenseDistance(gun->plot(),tile) > 1) continue;
				arcs[k].push_back(i);
			}
			if (!arcs[k].empty()) batteries.push_back(Battery((int)arcs[k].size(),k));
		}
		// Restricted arcs first. Resolve every shot before ranking the next
		// one: a different defender may now be exposed on a stacked tile.
		std::sort(batteries.begin(),batteries.end());
		for (size_t b = 0; b < batteries.size(); ++b)
		{
			const size_t k = batteries[b].second;
			const Guard& g = guards[k];
			CvUnit* gun = owner.getUnit(g.id);
			if (!AvailableGuard(gun) || gun->isOutOfAttacks()) continue;
			GuardPlan best;
			size_t chosen = m_vTasks.size();
			for (size_t j = 0; j < arcs[k].size(); ++j)
			{
				const size_t i = arcs[k][j];
				const MilitaryTask& task = m_vTasks[i];
				CvPlot* tile = task.pTarget;
				if (committed[i] >= task.iUnitsNeeded || tile->isFighting() || !VisibleInvaders(owner,tile)) continue;
				GuardPlan aim;
				ConsiderStrike(gun,g.source,tile,aim);
				if (aim.unitID < 0) continue;
				CvUnit* target = tile->getBestDefender(NO_PLAYER,owner.GetID(),gun,true).pointer();
				if (!target || target->IsDead() || target->isDelayedDeath() || target->isCargo() ||
					!target->IsCombatUnit() || !target->isEnemy(owner.getTeam(),tile) ||
					target->isInvisible(owner.getTeam(),false)) continue;
				const int hit = gun->GetRangeCombatDamage(target,NULL,false);
				if (hit <= 0) continue;
				const bool capture = !target->isNoCapture() && target->IsCanAttackWithMove();
				// On a damaged front, let the local battery stop a breach
				// before spending its shot on a retreating ranged unit.
				const int denial = capture && threatenedCity[i] == g.source ? (distance[i] == 1 ? 9000 : 2500) : 0;
				const int score = denial + (hit >= target->GetCurrHitPoints() ? 6000 : 0) +
					(capture && distance[i] == 1 ? 4000 : 0) + (distance[i] <= 2 ? 1000 : 0) +
					(target->IsCanAttackRanged() ? 750 : 0) + 4 * target->getDamage() +
					std::min(200,hit) - 50 * distance[i];
				if (score > best.score)
				{
					best = aim;
					best.score = score;
					chosen = i;
				}
			}
			if (chosen == m_vTasks.size()) continue;
			const size_t recipient = fronts[m_vTasks[chosen].pTarget->GetPlotIndex()].find(g.source)->second;
			if (!IssueGuardPlan(owner,best,m_vTasks[recipient])) continue;
			used.insert(g.id);
			reserved.insert(best.stop->GetPlotIndex());
			--land[g.source];
			--budget[0];
			++committed[chosen];
			++sent[recipient];
		}
	}
	if (!muster.empty())
	{
		std::map<int,std::vector<CvPlot*> > contacts;
		for (size_t i = 0; i < m_vTasks.size(); ++i)
		{
			const MilitaryTask& task = m_vTasks[i];
			if (muster.count(task.iProvince) && task.iType == PROVINCE_TASK_DEFEND && VisibleInvaders(owner,task.pTarget))
				contacts[task.iProvince].push_back(task.pTarget);
		}
		// Wounded troops get the first safe stop. Keep stationary volleys
		// ahead of this movement and never empty an existing garrison.
		std::vector<int> recover;
		int loop = 0;
		for (CvUnit* u = owner.firstUnit(&loop); u; u = owner.nextUnit(&loop))
			if (IsUnitAvailable(u) && AvailableGuard(u) &&
				!used.count(u->GetID()) && !u->plot()->isCity()) recover.push_back(u->GetID());
		for (int pass = 0; pass < 2; ++pass)
		for (size_t i = 0; i < recover.size(); ++i)
		{
			CvUnit* u = owner.getUnit(recover[i]);
			if (!IsUnitAvailable(u) || !AvailableGuard(u) || used.count(recover[i]) ||
				(u->GetCurrHitPoints() * 2 <= u->GetMaxHitPoints()) != (pass == 0)) continue;
			CvCity* home = owner.findClosestCity(*u->plot());
			const int p = home ? owner.GetCityProvince(home->GetID()) : -1;
			if (!muster.count(p) || !contacts.count(p) || (u->GetHomeProvince() >= 0 && u->GetHomeProvince() != p)) continue;
			if (pass && reserveGun(u,p) &&
				ScreenRisk(contacts[p],u->plot()) < 9 && ScreenRisk(contacts[p],home->plot()) == 0) continue;
			if (RegroupGuard(owner,u,home,p,contacts[p],reserved))
			{
				used.insert(recover[i]);
				CvUnit* moved = owner.getUnit(recover[i]);
				if (moved && moved->GetProvinceTask() == PROVINCE_TASK_DEFEND && !moved->IsDead() && !moved->isDelayedDeath() &&
					moved->canMove() && moved->IsCanAttackRanged() && !moved->isOutOfAttacks() &&
					!moved->IsBusy() && !moved->isFighting() && !moved->GetLengthMissionQueue() && moved->plot() && moved->plot()->isCity())
				{
					for (size_t j = 0; j < contacts[p].size(); ++j)
					{
						CvPlot* tile = contacts[p][j];
						if (tile->isFighting() || !VisibleInvaders(owner,tile) ||
							!moved->canRangeStrikeAt(tile->getX(),tile->getY(),true,false)) continue;
						moved->PushMission(CvTypes::getMISSION_RANGE_ATTACK(),tile->getX(),tile->getY());
						break;
					}
				}
				if (pass) { --land[p]; --budget[0]; }
			}
		}
	}
	// Local forces on all fronts act before the shared reserve is opened.
	// Give each stack one assignment per sweep, never the entire pool first.
	for (int pass = 0; pass < 2; ++pass)
	{
		bool advanced = true;
		while (advanced)
		{
			advanced = false;
			for (size_t i = 0; i < m_vTasks.size(); ++i)
			{
				const MilitaryTask& task = m_vTasks[i];
				const bool sea = IsNavalTask(task.iType);
				if (committed[i] >= task.iUnitsNeeded || (pass && budget[sea] <= 0) ||
					task.pTarget->isFighting() || !VisibleInvaders(owner, task.pTarget)) continue;

				// Keep home defense and point-blank shots. Only distant patrols
				// compete with the assault for ready guns and marching escorts.
				CvCity* home = !sea && (hasObjective || !campaigning.empty()) ? owner.findClosestCity(*task.pTarget) : NULL;
				const bool distant = home && DefenseDistance(home->plot(),task.pTarget) > 2;
				const bool patrol = distant && task.pTarget->getOwner() != owner.GetID();
				const LocalTasks& local = fronts[task.pTarget->GetPlotIndex()];
				typedef std::pair<int, int> Rank;
				std::vector<std::pair<Rank, int> > shortlist;
				GuardPlan plan;
				for (size_t k = 0; k < guards.size(); ++k)
				{
					const Guard& g = guards[k];
					if (g.naval != sea || used.count(g.id) || (local.count(g.source) == 0) != (pass != 0)) continue;
					if (pass && (threatened[g.source] || (sea ? ships[g.source] <= 1 : land[g.source] <= floor[g.source]))) continue;
					CvUnit* unit = owner.getUnit(g.id);
					if (!AvailableGuard(unit)) continue;
					if (sea && unit->plot()->isWater() && unit->plot()->getArea() != task.pTarget->getArea()) continue;
					// Keep the last city defender in place, but allow it to fire.
					const bool anchor = !sea && unit->plot()->isCity() && unit->plot()->getNumDefenders(owner.GetID()) <= 1;
					// Keep a delegated column together when the nearest city is secure.
					// Always allow adjacent attacks and relief in home territory.
					if (patrol && DefenseDistance(unit->plot(),task.pTarget) > 1 &&
						(reserveGun(unit,g.source) || (campaigning.count(g.source) &&
						!unit->plot()->isCity() && home->getDamage() == 0))) continue;
					CvPlot* goal = objectives[g.source];
					// An isolated contact outside the gates should not pull every
					// ready escort off the same approach. Keep the city garrison,
					// immediate relief and the response to a damaged city available.
					if (goal && home && approach[g.source] > 3 && !unit->plot()->isCity() &&
						home->getDamage() * 3 < home->GetMaxHitPoints())
					{
						const int range = DefenseDistance(unit->plot(),goal);
						if (range <= approach[g.source])
						{
							if (DefenseDistance(home->plot(),task.pTarget) > 1 &&
								home->getDamage() == 0 && task.pTarget->getOwner() != owner.GetID() &&
								(committed[i] >= task.iThreat || DefenseDistance(unit->plot(),task.pTarget) > 1)) continue;
							if (unit->plot()->getOwner() != owner.GetID() && DefenseDistance(unit->plot(),home->plot()) > 2 &&
								(range <= 3 || committed[i] > 0)) continue;
						}
					}
					if (!anchor || unit->IsCanAttackRanged()) ConsiderStrike(unit, g.source, task.pTarget, plan);
					if (patrol && goal && !unit->plot()->isCity() &&
						DefenseDistance(unit->plot(),goal) <= approach[g.source]) continue;
					if (anchor || unit->isOutOfAttacks()) continue;
					if (!sea && muster.count(g.source))
					{
						if (!home || distant) continue;
						// Do not leave cover to meet a distant wave in open ground.
						if (land[g.source] <= floor[g.source] && !unit->IsCanAttackRanged() &&
							DefenseDistance(unit->plot(),home->plot()) <= 2 &&
							DefenseDistance(home->plot(),task.pTarget) > 1) continue;
					}
					else if (!sea && campaigning.count(g.source))
					{
						if (distant &&
							land[g.source] > floor[g.source] && unit->GetStrategicResourceCombatPenalty() >= 0 &&
							unit->GetUnhappinessCombatPenalty() >= 0) continue;
					}
					const int distance = DefenseDistance(unit->plot(), task.pTarget);
					const int pace = std::max(1, unit->maxMoves());
					shortlist.push_back(std::make_pair(Rank(distance * 10000 / pace, g.id), (int)k));
				}
				if (plan.unitID < 0)
				{
					std::sort(shortlist.begin(), shortlist.end());
					int searches = std::min(24, probes[i]);
					const int initial = searches;
					for (size_t j = 0; j < shortlist.size() && searches > 0; ++j)
					{
						const Guard& g = guards[shortlist[j].second];
						CvUnit* unit = owner.getUnit(g.id);
						if (AvailableGuard(unit))
							ConsiderPosition(owner, unit, g.source, task.pTarget, limit, reserved, searches, plan);
					}
					probes[i] -= initial - searches;
				}
				if (plan.unitID < 0) continue;
				// A refused order is not a dispatch. Try a different guard on
				// the next sweep without consuming a seat or a reserve slot.
				used.insert(plan.unitID);
				advanced = true;
				// Charge local sorties to the province that actually responded.
				// Only reinforcements from outside the front belong to the lead.
				const size_t recipient = pass ? i : local.find(plan.source)->second;
				if (!IssueGuardPlan(owner, plan, m_vTasks[recipient])) continue;
				reserved.insert(plan.goal->GetPlotIndex());
				reserved.insert(plan.stop->GetPlotIndex());
				--(sea ? ships : land)[plan.source];
				--budget[sea];
				++committed[i];
				++sent[recipient];
				if (pass)
				{
					++remote[i];
					latest[i] = std::max(latest[i], plan.turns);
				}
			}
		}
	}
	for (size_t i = 0; i < m_vTasks.size(); ++i)
	{
		if (!sent[i]) continue;
		const MilitaryTask& task = m_vTasks[i];
		const int report = IsNavalTask(task.iType) ? CvPlayer::SuzerainReportType("SUZERAIN_REPORT_DISPATCH_SEA", 16)
			: CvPlayer::SuzerainReportType("SUZERAIN_REPORT_DISPATCH_DEFEND", 10);
		owner.AddProvinceReport(task.iProvince, report, task.iThreat, sent[i]);
		if (remote[i]) owner.AddProvinceReport(task.iProvince,
			CvPlayer::SuzerainReportType("SUZERAIN_REPORT_REINFORCED", 19), remote[i], latest[i]);
	}
}

namespace
{
	struct CityOrder
	{
		int province, slot, index;
		PlayerTypes enemy;
		CityOrder(int p, int s, int i, PlayerTypes e) : province(p), slot(s), index(i), enemy(e) {}
	};

	// Never march into a city or an unseen tile on a speculative attack.
	bool AdvanceColumn(CvPlayer& owner, CvUnit* u, CvPlot* target, PlayerTypes enemy, std::set<int>& reserved, int minRange = 0)
	{
		if (CanCover(u, u->plot(), target)) return false;
		typedef std::pair<int, int> Spot;
		std::vector<Spot> spots;
		const int radius = u->IsCanAttackRanged() ? std::min(4, u->GetRange()) : 1;
		const bool reserve = !minRange || owner.isHuman();
		const int exposurePenalty = 20; // Greater than the 16-turn search limit.
		for (int dx = -radius; dx <= radius; ++dx)
		for (int dy = -radius; dy <= radius; ++dy)
		{
			CvPlot* tile = plotXYWithRangeCheck(target->getX(), target->getY(), dx, dy, radius);
			if (!tile || tile == target || !tile->isRevealed(owner.getTeam()) || tile->isWater() ||
				tile->isMountain() || (reserve && reserved.count(tile->GetPlotIndex())) || !CanCover(u, tile, target)) continue;
			if (tile->isVisible(owner.getTeam()) && (tile->isVisibleEnemyUnit(u) ||
				!u->canMoveInto(*tile, CvUnit::MOVEFLAG_DESTINATION))) continue;
			const int exposure = radius > 1 && DefenseDistance(tile, target) == 1 ? exposurePenalty : 0;
			spots.push_back(Spot(DefenseDistance(u->plot(), tile) + exposure, tile->GetPlotIndex()));
		}
		std::sort(spots.begin(), spots.end());
		CvPlot* bestStop = NULL;
		CvPlot* bestGoal = NULL;
		int best = INT_MAX;
		for (size_t i = 0; i < spots.size() && i < 6; ++i)
		{
			CvPlot* stop = NULL;
			CvPlot* goal = GC.getMap().plotByIndex(spots[i].second);
			int eta = 0;
			if (!DefenseRoute(owner, u, goal, 16, stop, eta, enemy, minRange ? target : NULL, minRange) || !stop->isVisible(owner.getTeam()) ||
				(reserve && reserved.count(stop->GetPlotIndex())) || stop->isCity()) continue;
			// Prefer the earliest arrival. Do not shorten a
			// ranged route by exposing a gun on the city perimeter.
			const int adjacent = radius > 1 && DefenseDistance(goal,target) == 1 ? exposurePenalty : 0;
			const int score = eta + adjacent;
			if (score >= best) continue;
			best = score;
			bestStop = stop;
			bestGoal = goal;
			if (best == 1 || radius == 1) break;
		}
		if (!bestStop) return false;
		if (reserve)
		{
			reserved.insert(bestGoal->GetPlotIndex());
			reserved.insert(bestStop->GetPlotIndex());
		}
		u->PushMission(CvTypes::getMISSION_MOVE_TO(), bestStop->getX(), bestStop->getY(), CvUnit::MOVEFLAG_STAY_ON_LAND);
		return true;
	}

	// If the long route is blocked by fog or another unit, advance
	// one visible bound. Infantry reveals the route for the guns.
	bool BoundForward(CvPlayer& owner, CvUnit* unit, CvPlot* target, PlayerTypes enemy,
		const std::vector<int>& column, std::set<int>& reserved)
	{
		CvPlot* start = unit->plot();
		const int distance = DefenseDistance(start,target);
		const bool gun = unit->IsCanAttackRanged();
		if (distance <= 1 || CanCover(unit,start,target)) return false;
		typedef std::pair<int,int> Step;
		std::vector<Step> candidates;
		const int steps = std::min(3,std::max(1,unit->baseMoves()));
		for (int x = -steps; x <= steps; ++x)
		for (int y = -steps; y <= steps; ++y)
		{
			CvPlot* tile = plotXYWithRangeCheck(start->getX(),start->getY(),x,y,steps);
			if (!tile || !tile->isVisible(owner.getTeam()) || tile->isCity() || tile->isWater() ||
				tile->isMountain() || (!HomeGround(owner,tile) && tile->getOwner() != enemy) ||
				reserved.count(tile->GetPlotIndex()) || tile->isVisibleEnemyUnit(unit)) continue;
			const int next = DefenseDistance(tile,target);
			if (next >= distance || (gun && next < std::min(2,unit->GetRange())) ||
				!unit->canMoveInto(*tile,CvUnit::MOVEFLAG_DESTINATION)) continue;
			bool support = false;
			for (size_t i = 0; i < column.size(); ++i)
			{
				CvUnit* ally = owner.getUnit(column[i]);
				if (!ally || ally->IsDead() || ally->isDelayedDeath() || ally->GetProvinceTask() != PROVINCE_TASK_ORDER_CITY ||
					ally->isEmbarked() || ally->GetCurrHitPoints() * 2 <= ally->GetMaxHitPoints() ||
					ally->IsCanAttackRanged() == gun || DefenseDistance(tile,ally->plot()) > 2) continue;
				if (!gun || DefenseDistance(ally->plot(),target) <= next) { support = true; break; }
			}
			if (!support && next <= 3) continue;
			int adjacent = 0;
			for (int dir=0; dir<NUM_DIRECTION_TYPES; ++dir)
			{
				CvPlot* adj = plotDirection(tile->getX(),tile->getY(),(DirectionTypes)dir);
				if (adj && adj->isVisible(owner.getTeam()) && adj->isVisibleEnemyUnit(unit)) ++adjacent;
			}
			if (adjacent && (gun || !support || adjacent > 1)) continue;
			candidates.push_back(Step(10*next + 12*adjacent + (support ? 0 : 6),tile->GetPlotIndex()));
		}
		std::sort(candidates.begin(),candidates.end());
		for (size_t i=0; i<candidates.size() && i<6; ++i)
		{
			CvPlot* tile = GC.getMap().plotByIndex(candidates[i].second);
			CvPlot* stop = NULL;
			int eta = 0;
			if (!DefenseRoute(owner,unit,tile,1,stop,eta,enemy) || stop != tile) continue;
			reserved.insert(tile->GetPlotIndex());
			unit->PushMission(CvTypes::getMISSION_MOVE_TO(),tile->getX(),tile->getY(),CvUnit::MOVEFLAG_STAY_ON_LAND);
			return true;
		}
		return false;
	}

	bool CampaignReady(CvUnit* unit)
	{
		return unit && !unit->IsDead() && !unit->isDelayedDeath() && !unit->isFighting() &&
			!unit->IsBusy() && !unit->isCargo() && !unit->isEmbarked() && !unit->IsAutomated() &&
			!unit->IsBatchMark() && unit->GetProvinceLevy() < 0 && unit->getArmyID() == -1 &&
			!unit->GetLengthMissionQueue() && unit->canMove() && !unit->isOutOfAttacks() &&
			(unit->GetActivityType() == ACTIVITY_AWAKE || unit->GetActivityType() == ACTIVITY_HOLD);
	}

	// Give wounded members a safe step before their task is released.
	void WithdrawWounded(CvPlayer& owner, CvUnit* u, std::set<int>& reserved)
	{
		if (!CampaignReady(u) || u->getDomainType() != DOMAIN_LAND || u->IsDoingPartialMove() ||
			!u->plot() || u->plot()->isCity()) return;
		CvCity* refuge = owner.findClosestCity(*u->plot());
		if (!refuge || refuge->plot()->getArea() != u->plot()->getArea()) return;
		CvPlot* safe = NULL;
		int distance = DefenseDistance(u->plot(),refuge->plot());
		for (int dir = 0; dir < NUM_DIRECTION_TYPES; ++dir)
		{
			CvPlot* next = plotDirection(u->getX(),u->getY(),(DirectionTypes)dir);
			if (!next || next->isWater() || !next->isVisible(owner.getTeam()) ||
				next->getNumUnits() || reserved.count(next->GetPlotIndex()) ||
				owner.GetPlotDanger(*next) > 0 || !u->canMoveInto(*next,CvUnit::MOVEFLAG_DESTINATION)) continue;
			const int d = DefenseDistance(next,refuge->plot());
			if (d < distance) { safe = next; distance = d; }
		}
		if (safe)
		{
			reserved.insert(safe->GetPlotIndex());
			u->PushMission(CvTypes::getMISSION_MOVE_TO(),safe->getX(),safe->getY(),CvUnit::MOVEFLAG_STAY_ON_LAND);
		}
	}

	// When no advance is possible, a waiting battery may still
	// have a safe shot at a visible enemy blocking its approach.
	void ClearApproach(CvPlayer& owner, CvUnit* gun, CvPlot* objective, PlayerTypes enemy, bool cover = false)
	{
		const int radius = std::min(4,gun->GetRange());
		CvPlot* best = NULL;
		int score = 0;
		const int distance = DefenseDistance(gun->plot(),objective);
		const bool setup = gun->isMustSetUpToRangedAttack() && !gun->isSetUpForRangedAttack();
		if (setup && !gun->canSetUpForRangedAttack(gun->plot())) return;
		for (int dx = -radius; dx <= radius; ++dx)
		for (int dy = -radius; dy <= radius; ++dy)
		{
			CvPlot* tile = plotXYWithRangeCheck(gun->getX(),gun->getY(),dx,dy,radius);
			if (!tile || !tile->isVisible(owner.getTeam()) || tile->isCity() || tile->isWater() ||
				tile->isFighting() || (tile->getOwner() != enemy && !HomeGround(owner,tile)) ||
				!tile->isVisibleEnemyUnit(gun)) continue;
			const int approach = DefenseDistance(tile,objective);
			if (cover ? approach > 3 : approach > distance) continue;
			CvUnit* defender = tile->getBestDefender(NO_PLAYER,owner.GetID(),gun,true).pointer();
			if (!defender || defender->getOwner() != enemy || !defender->IsCombatUnit() ||
				defender->IsDead() || defender->isDelayedDeath() || defender->isCargo() ||
				defender->isInvisible(owner.getTeam(),false)) continue;
			if (setup ? !gun->canEverRangeStrikeAt(tile->getX(),tile->getY()) :
				!gun->canRangeStrikeAt(tile->getX(),tile->getY(),true,false)) continue;
			const int damage = gun->GetRangeCombatDamage(defender,NULL,false);
			if (damage <= 0) continue;
			const int value = (cover && approach == 1 && !defender->isNoCapture() ? 8000 : 0) +
				(damage >= defender->GetCurrHitPoints() ? 6000 : 0) +
				(DefenseDistance(gun->plot(),tile) == 1 ? 2000 : 0) +
				(defender->IsCanAttackRanged() ? 750 : 0) + 4 * defender->getDamage() + std::min(200,damage);
			if (value > score) { best = tile; score = value; }
		}
		if (!best || (setup && !PrepareBattery(gun))) return;
		if (CampaignReady(gun) && gun->canRangeStrikeAt(best->getX(),best->getY(),true,false))
			gun->PushMission(CvTypes::getMISSION_RANGE_ATTACK(),best->getX(),best->getY());
	}

	// The occupying unit stays in place. Other infantry may break
	// adjacent counterattacks under the same trade rules as local defense.
	void ProtectFooting(CvPlayer& owner, CvUnit* unit, CvPlot* base, PlayerTypes enemy)
	{
		if (unit->IsCanAttackRanged()) { ClearApproach(owner,unit,base,enemy,true); return; }
		if (unit->plot()->isCity()) return;
		GuardPlan plan;
		for (int dir=0; dir<NUM_DIRECTION_TYPES; ++dir)
		{
			CvPlot* tile = plotDirection(unit->getX(),unit->getY(),(DirectionTypes)dir);
			if (!tile || !tile->isVisible(owner.getTeam()) || tile->isCity() || tile->isWater() ||
				tile->isFighting() || (!HomeGround(owner,tile) && tile->getOwner() != enemy) ||
				DefenseDistance(tile,base) > 1 || !tile->isVisibleEnemyUnit(unit)) continue;
			CvUnit* foe = tile->getBestDefender(NO_PLAYER,owner.GetID(),unit,true).pointer();
			if (foe && foe->getOwner() == enemy && foe->IsCombatUnit() && !foe->IsDead() && !foe->isDelayedDeath())
				ConsiderStrike(unit,unit->GetTaskProvince(),tile,plan);
		}
		if (plan.unitID >= 0 && plan.action == GUARD_MELEE)
			unit->PushMission(CvTypes::getMISSION_MOVE_TO(),plan.stop->getX(),plan.stop->getY(),CvUnit::MOVEFLAG_STAY_ON_LAND);
	}

	// Count occupied hexes, not individual units in a stack.
	int CountCityScreen(CvPlayer& owner, CvPlot* tile, PlayerTypes enemy)
	{
		int guards = 0;
		for (int dx = -2; dx <= 2; ++dx)
		for (int dy = -2; dy <= 2; ++dy)
		{
			CvPlot* post = plotXYWithRangeCheck(tile->getX(),tile->getY(),dx,dy,2);
			if (!post || post == tile || !post->isVisible(owner.getTeam())) continue;
			for (int k = 0; k < post->getNumUnits(); ++k)
			{
				CvUnit* defender = post->getUnitByIndex(k);
				if (defender && defender->getOwner() == enemy && defender->IsCombatUnit() &&
					!defender->IsDead() && !defender->isDelayedDeath() && !defender->isCargo() &&
					!defender->isInvisible(owner.getTeam(),false) && !defender->isEmbarked() &&
					defender->getDomainType() == DOMAIN_LAND)
				{
					++guards;
					break;
				}
			}
		}
		return guards;
	}

	// Estimate only attacks that the column can actually launch this turn.
	// A coordinated breach may justify an uneven trade, never a suicide.
	// Apply the same risk limit when planning a volley and committing a
	// non-lethal melee attack. Preserve more of a delegated player's force.
	bool CanSustainBreach(CvUnit* unit, int hit, int loss, bool delegated)
	{
		return hit > 0 && unit->GetCurrHitPoints() - loss > unit->GetMaxHitPoints()/2 &&
			(!delegated || 3 * hit >= 2 * loss);
	}

	int BreachDamage(CvUnit* unit, CvCity* city, int& loss, int expectedTask)
	{
		if (!CampaignReady(unit) || unit->GetProvinceTask() != expectedTask ||
			unit->IsCanAttackRanged() || unit->isNoCapture() || unit->isOnlyDefensive() ||
			DefenseDistance(unit->plot(), city->plot()) != 1 || !unit->IsCanAttackWithMoveNow() ||
			!unit->canMoveInto(*city->plot(), CvUnit::MOVEFLAG_ATTACK | CvUnit::MOVEFLAG_DESTINATION)) return 0;
		const int attack = std::max(1,unit->GetMaxAttackStrength(unit->plot(),city->plot(),NULL));
		const int defense = std::max(1,city->getStrengthValue());
		loss = unit->getCombatDamage(defense,attack,city->getDamage(),false,true,false);
		// When both sides would die on capture the engine keeps the
		// attacker alive. Permit a legal last hit against a one-HP city.
		if (city->GetMaxHitPoints() - city->getDamage() <= 1) return 1;
		if (loss >= unit->GetCurrHitPoints()) return 0;
		return unit->getCombatDamage(attack,defense,unit->getDamage(),false,false,true);
	}
}

// Defense has first choice of idle units. Preserve the origin on each march.
// Only validated city missions may draw troops, never a barbarian raid.
void CvNationalMilitaryDispatcher::DispatchCityMissions()
{
	CvPlayer& owner = *m_pPlayer;
	const int count = owner.GetProvinceCount();
	const int now = GC.getGame().getGameTurn();
	const bool enabled = owner.IsProvinceSiegeEnabled();
	const bool smartApproach = !owner.isHuman() && owner.isMajorCiv() && SP_SMART_WAR_AI_ON;
	std::vector<CityOrder> orders;
	SiegeSlots active;
	std::map<int,CvPlot*> aid;
	std::set<int> campaign;
	std::vector<CvPlot*> urgent(count, NULL);
	std::vector<int> emergency(count, 0), pressure(count, 0), defending(count, 0);
	for (size_t k = 0; k < m_vTasks.size(); ++k)
	{
		const int p = m_vTasks[k].iProvince;
		CvPlot* threat = m_vTasks[k].pTarget;
		if (p < 0 || p >= count || !threat) continue;
		const int enemies = VisibleInvaders(owner, threat);
		if (!enemies) continue;
		// A single skirmish needs a local screen, not the whole expedition.
		int cities = 0;
		int nearest = INT_MAX;
		for (CvCity* home = owner.firstCity(&cities); home; home = owner.nextCity(&cities))
		{
			if (owner.GetCityProvince(home->GetID()) != p || DefenseDistance(home->plot(), threat) > 2) continue;
			nearest = std::min(nearest, DefenseDistance(home->plot(), threat));
			if (nearest <= 1 || home->getDamage() * 3 >= home->GetMaxHitPoints())
				emergency[p] = 1;
		}
		if (nearest <= 2) pressure[p] += enemies;
		if (pressure[p] >= 3) emergency[p] = 1;
		if (emergency[p] && nearest <= 2 && !urgent[p] && !threat->isWater()) urgent[p] = threat;
	}
	for (int p = 0; p < count; ++p)
	for (int s = 0; s < owner.GetProvinceMissionCount(p); ++s)
	{
		const int type = owner.GetProvinceMissionFieldAt(p,s,0);
		if (type != 2 && type != 3) continue;
		const int state = owner.GetProvinceMissionFieldAt(p, s, 4);
		if (state == 2 || state == 3) continue;
		CvPlot* tile = GC.getMap().plot(owner.GetProvinceMissionFieldAt(p,s,1),owner.GetProvinceMissionFieldAt(p,s,2));
		const int id = owner.GetProvinceMissionFieldAt(p,s,6) - 1;
		CvCity* seen = tile && tile->isVisible(owner.getTeam()) ? tile->getPlotCity() : NULL;
		if (tile && tile->getOwner() == owner.GetID() && seen)
		{
			// Leave the short observation window open. No extra units
			// are drawn while a campaign waits for a visible objective.
			if (state == 5 && type == 3 && enabled && !owner.IsCapitalProvince(p) &&
				owner.GetProvinceAutonomy(p) == 2 && owner.GetProvinceCityCount(p) > 0 &&
				now <= owner.GetProvinceMissionFieldAt(p,s,3)) continue;
			owner.SetProvinceMissionStateAt(p,s,2);
			continue;
		}
		if (!enabled || (!owner.isHuman() && !owner.IsProvincePlanningEnabled()) ||
			owner.IsCapitalProvince(p) || owner.GetProvinceAutonomy(p) != 2 ||
			owner.GetProvinceCityCount(p) <= 0 || !tile || id < 0 || id >= MAX_MAJOR_CIVS ||
			!GET_TEAM(owner.getTeam()).isAtWar(GET_PLAYER((PlayerTypes)id).getTeam()) ||
			now > owner.GetProvinceMissionFieldAt(p,s,3) || !owner.GetProvinceMissionFieldAt(p,s,5) ||
			(tile->isVisible(owner.getTeam()) && (!seen || seen->getOwner() != id || seen->GetID() != owner.GetProvinceMissionFieldAt(p,s,7))))
		{
			owner.SetProvinceMissionStateAt(p,s,3);
			continue;
		}
		// A computer column uses the same covered advance, but its single
		// objective cannot authorize pursuit into a second city.
		if (type == 3 || !owner.isHuman())
		{
			campaign.insert(p);
			if (urgent[p]) aid[tile->GetPlotIndex()] = urgent[p];
		}
		active[p] = s;
		orders.push_back(CityOrder(p,s,tile->GetPlotIndex(),(PlayerTypes)id));
	}

	typedef std::vector<int> UnitIDs;
	typedef std::map<int, UnitIDs> Columns;
	Columns groups;
	std::set<int> reserved;
	UnitIDs wounded;
	std::vector<UnitIDs> pool(count);
	std::vector<int> deployed(count,0);
	int loop = 0;
	for (CvUnit* u = owner.firstUnit(&loop); u; u = owner.nextUnit(&loop))
	{
		if (u->GetProvinceTask() == PROVINCE_TASK_ORDER_CITY)
		{
			const int source = u->GetTaskProvince();
			bool valid = false;
			for (size_t k = 0; k < orders.size(); ++k)
				if (orders[k].province == source && orders[k].index == u->GetTaskPriority()) { valid = true; break; }
			// A close breach recalls local reserves. Do not strand a battery
			// already screened at the objective by cancelling its escort.
			if (!valid || source < 0 || source >= count || !u->plot() ||
				(emergency[source] && HomeGround(owner,u->plot()) &&
				 DefenseDistance(u->plot(), GC.getMap().plotByIndex(u->GetTaskPriority())) > 2) ||
				u->GetProvinceLevy() >= 0 || u->IsAutomated() || u->getArmyID() != -1)
			{
				u->CancelProvinceOrder(false);
				continue;
			}
			if (u->GetCurrHitPoints() * 2 <= u->GetMaxHitPoints())
			{
				wounded.push_back(u->GetID());
				continue;
			}
			groups[u->GetTaskPriority()].push_back(u->GetID());
			++deployed[source];
			continue;
		}
		// Credit close defenders only where they are serving. An ally on
		// the same expedition keeps its home and cannot count there too.
		if (!orders.empty() && u->GetProvinceTask() == PROVINCE_TASK_DEFEND &&
			!u->IsDead() && !u->isDelayedDeath() && u->getDomainType() == DOMAIN_LAND &&
			u->GetProvinceLevy() < 0 && !u->isEmbarked() && u->GetCurrHitPoints() * 2 > u->GetMaxHitPoints())
		{
			const int p = u->GetTaskProvince();
			CvCity* home = owner.findClosestCity(*u->plot());
			if (p >= 0 && p < count && home && owner.GetCityProvince(home->GetID()) == p &&
				(u->GetHomeProvince() == p || SharedFront(owner,active,p,u->GetHomeProvince())) &&
				DefenseDistance(home->plot(), u->plot()) <= 3)
				++defending[p];
			continue;
		}
		if (!owner.isHuman() && (u->TurnProcessed() || u->AI_getUnitAIType() == UNITAI_EXPLORE)) continue;
		if (orders.empty() || !IsUnitAvailable(u) || !AvailableGuard(u) || (u->isNoCapture() && !u->IsCanAttackRanged()) ||
			u->GetCurrHitPoints() * 4 < u->GetMaxHitPoints() * 3) continue;
		CvCity* home = owner.findClosestCity(*u->plot());
		const int p = home ? owner.GetCityProvince(home->GetID()) : -1;
		if (p < 0 || p >= count || emergency[p]) continue;
		if (u->GetHomeProvince() >= 0 && u->GetHomeProvince() != p)
		{
			// Relief counts only here, under the same cap as active guards.
			// Never borrow it for a sortie or transfer its home assignment.
			if (SharedFront(owner,active,p,u->GetHomeProvince()) && DefenseDistance(home->plot(),u->plot()) <= 3)
				++defending[p];
			continue;
		}
		pool[p].push_back(u->GetID());
	}
	// Resolve by ID outside the unit iterator as movement may kill a unit.
	for (size_t i = 0; i < wounded.size(); ++i)
	{
		CvUnit* u = owner.getUnit(wounded[i]);
		if (!u || u->GetProvinceTask() != PROVINCE_TASK_ORDER_CITY) continue;
		WithdrawWounded(owner,u,reserved);
		u = owner.getUnit(wounded[i]);
		if (u && u->GetProvinceTask() == PROVINCE_TASK_ORDER_CITY)
		{
			if (!owner.isHuman() && u->hasMoved()) u->SetTurnProcessed(true);
			u->CancelProvinceOrder(false);
		}
	}
	if (orders.empty()) return;
	const int keep = std::max(1, GC.getDefineINT("SUZERAIN_DISPATCH_MIN_GARRISON_PER_CITY", false));
	const int pct = std::max(0, GC.getDefineINT("SUZERAIN_DISPATCH_MIN_GARRISON_PERCENT", false));
	const int commit = GC.getDefineINT("SUZERAIN_DISPATCH_MAX_COMMIT_PERCENT", false);
	// Calculate export limits per province, then assemble the two arms
	// across all signatories. A donor can provide just artillery or infantry.
	typedef std::pair<int, int> Candidate;
	struct Detachment
	{
		std::vector<Candidate> arm[2];
		int spare, taken, balance;
		Detachment() : spare(0), taken(0), balance(0) {}
	};
	std::vector<Detachment> detach(count);
	typedef std::map<int, UnitIDs> Participants;
	Participants participants;
	for (size_t k = 0; k < orders.size(); ++k)
	{
		const CityOrder& o = orders[k];
		const int p = o.province;
		participants[o.index].push_back(p);
		Detachment& d = detach[p];
		const int floor = std::max(keep * owner.GetProvinceCityCount(p), owner.GetProvinceGarrisonTarget(p) * pct / 100);
		// Every sortie leaves at least one idle reserve per city. A close
		// threat can increase the floor but never reduce it.
		const int guards = std::min(defending[p], std::max(0, floor - owner.GetProvinceCityCount(p)));
		const int remain = std::max(floor, 2 * pressure[p] + owner.GetProvinceCityCount(p));
		const int total = (int)pool[p].size() + deployed[p] + guards;
		d.spare = (int)pool[p].size() + guards - remain;
		if (commit > 0 && commit < 100) d.spare = std::min(d.spare, total * commit / 100 - deployed[p]);
		if (d.spare <= 0) continue;
		CvPlot* target = GC.getMap().plotByIndex(o.index);
		for (size_t i = 0; i < pool[p].size(); ++i)
		{
			CvUnit* u = owner.getUnit(pool[p][i]);
			if (!u || u->plot()->getArea() != target->getArea() || u->plot()->isCity()) continue;
			const bool ranged = u->IsCanAttackRanged();
			if (!ranged && (u->isNoCapture() || u->isOnlyDefensive())) continue;
			int bias = u->AI_getUnitAIType() == UNITAI_CITY_BOMBARD ? -20 : 0;
			if (owner.isHuman() && campaign.count(p) && d.spare < NUM_DIRECTION_TYPES)
			{
				// Favor mobile escorts and guns that can actually breach walls.
				if (ranged && u->isMustSetUpToRangedAttack()) bias = -20;
				if (!ranged) bias -= std::min(5,u->baseMoves()) + u->GetBaseCombatStrength()/5;
			}
			d.arm[ranged ? 1 : 0].push_back(Candidate(DefenseDistance(u->plot(),target) + bias,u->GetID()));
		}
		for (int a = 0; a < 2; ++a) std::sort(d.arm[a].begin(),d.arm[a].end());
	}
	for (Participants::iterator i = participants.begin(); i != participants.end(); ++i)
	{
		const UnitIDs& provinces = i->second;
		UnitIDs& column = groups[i->first];
		// Keep the smart war muster intact. Creating an empty group
		// still lets the province coordinate troops at the objective.
		// Preserve existing orders and all delegated human columns.
		if (smartApproach && column.empty()) continue;
		int arms[2] = {0,0};
		for (size_t j = 0; j < column.size(); ++j)
		{
			CvUnit* u = owner.getUnit(column[j]);
			if (!u) continue;
			const int arm = u->IsCanAttackRanged() ? 1 : 0;
			++arms[arm];
			detach[u->GetTaskProvince()].balance += arm ? -1 : 1;
		}
		std::vector<std::pair<int,int> > selected;
		// Balance contributions before distance. Prefer the less numerous
		// arm and avoid consuming the only flexible donor for the other arm.
		// A one-city order retains its original ceiling. A campaign can
		// bring a second echelon without weakening any donor floor.
		size_t capacity = 12;
		int signatories = 0;
		for (size_t j = 0; j < provinces.size(); ++j)
			if (campaign.count(provinces[j])) ++signatories;
		// Extra provinces can sustain a larger reserve behind the first wave.
		// Each donor still pays its own garrison and commitment costs above.
		if (signatories == 1) capacity = 24;
		else if (signatories >= 2) capacity = signatories == 2 ? 48 : 64;
		// A Tiandao field campaign can feed successive waves from its reserves.
		// Keep individual city orders and the donor safety checks unchanged.
		if (signatories && owner.IsProvinceSiegeEnabled() &&
			owner.getCivilizationType() == GC.getInfoTypeForString("CIVILIZATION_TIANDAOZHIGUO",true))
			capacity = signatories == 1 ? 48 : (signatories == 2 ? 96 : 120);
		while (column.size() + selected.size() < capacity)
		{
			int best = -1, arm = 0;
			for (int pass = 0; pass < 2 && best < 0; ++pass)
			{
				arm = (arms[0] <= arms[1] ? 0 : 1) ^ pass;
				int score = INT_MAX;
				for (size_t j = 0; j < provinces.size(); ++j)
				{
					const int p = provinces[j];
					const Detachment& d = detach[p];
					if (d.taken >= d.spare || d.arm[arm].empty()) continue;
					const int flexible = d.spare - d.taken == 1 && !d.arm[1-arm].empty() && !arms[1-arm] ? 1000 : 0;
					const int mixed = (arm ? d.balance : -d.balance) > 0 ? 125 : 0;
					const int rank = flexible + 100 * (deployed[p] + d.taken) - mixed + d.arm[arm].front().first;
					if (rank < score) { best = p; score = rank; }
				}
			}
			if (best < 0) break;
			Detachment& d = detach[best];
			selected.push_back(std::make_pair(best,d.arm[arm].front().second));
			++d.taken;
			d.balance += arm ? -1 : 1;
			++arms[arm];
			d.arm[arm].erase(d.arm[arm].begin());
		}
		if (column.empty() && (selected.size() < 3 || !arms[0] || !arms[1])) continue;
		for (size_t j = 0; j < selected.size(); ++j)
		{
			CvUnit* u = owner.getUnit(selected[j].second);
			if (!AvailableGuard(u)) continue;
			const int p = selected[j].first;
			u->SetHomeProvince(p);
			u->SetProvinceTask(PROVINCE_TASK_ORDER_CITY);
			u->SetTaskProvince(p);
			u->SetTaskPriority(i->first);
			column.push_back(u->GetID());
			++deployed[p];
		}
	}
	for (size_t k = 0; k < orders.size(); ++k)
	{
		const CityOrder& o = orders[k];
		owner.SetProvinceMissionStateAt(o.province,o.slot,deployed[o.province] ? 1 : 4);
	}

	for (Columns::iterator it = groups.begin(); it != groups.end(); ++it)
	{
		CvPlot* tile = GC.getMap().plotByIndex(it->first);
		UnitIDs& ids = it->second;
		// A visible objective may already have a field force outside the
		// province. Coordinate it for this turn only when no column formed.
		// Never tag it as a donor, change its home or borrow a human unit.
		const bool local = ids.empty();
		if (local)
		{
			if (owner.isHuman() || !tile || !tile->isVisible(owner.getTeam()) || !tile->getPlotCity()) continue;
			bool canOccupy = false;
			int nearby = 0;
			int unitLoop = 0;
			for (CvUnit* u = owner.firstUnit(&unitLoop); u; u = owner.nextUnit(&unitLoop))
			{
				if (!CampaignReady(u) || !IsUnitAvailable(u) || u->GetProvinceTask() != PROVINCE_TASK_NONE ||
					u->TurnProcessed() || u->IsDoingPartialMove() || u->AI_getUnitAIType() == UNITAI_EXPLORE ||
					!u->plot() || u->plot()->isCity() || u->plot()->getArea() != tile->getArea() ||
					u->GetCurrHitPoints() * 2 <= u->GetMaxHitPoints() ||
					(!u->IsCanAttackRanged() && (u->isNoCapture() || u->isOnlyDefensive()))) continue;
				const int distance = DefenseDistance(u->plot(),tile);
				const PlayerTypes territory = u->plot()->getOwner();
				if (distance > 5 || (territory != NO_PLAYER && territory != tile->getOwner())) continue;
				CvCity* home = owner.findClosestCity(*u->plot());
				if (!home || DefenseDistance(u->plot(),home->plot()) <= 2 ||
					home->getDamage() * 3 >= home->GetMaxHitPoints()) continue;
				const int p = owner.GetCityProvince(home->GetID());
				const SiegeSlots::const_iterator order = active.find(p);
				if (order == active.end() || (u->GetHomeProvince() >= 0 && u->GetHomeProvince() != p)) continue;
				if (owner.GetProvinceMissionFieldAt(p,order->second,1) != tile->getX() ||
					owner.GetProvinceMissionFieldAt(p,order->second,2) != tile->getY()) continue;
				if (distance <= 3) ++nearby;
				if (!u->IsCanAttackRanged() && distance <= 4) canOccupy = true;
				ids.push_back(u->GetID());
			}
			// Do not split a marching formation to send a lone advance
			// guard against a city. Wait for a local assault group.
			if (!canOccupy || ids.size() < 3 || (smartApproach && nearby < 3)) continue;
		}
		const int expectedTask = local ? PROVINCE_TASK_NONE : PROVINCE_TASK_ORDER_CITY;
		// Order the AI column by movement left after a direct approach.
		// This is a priority estimate. Actual moves still require a legal path.
		if (!owner.isHuman() && ids.size() > 1)
		{
			const int cost = GC.getMOVE_DENOMINATOR();
			std::stable_sort(ids.begin(),ids.end(),[&owner,tile,cost](int a, int b)
			{
				CvUnit* x = owner.getUnit(a);
				CvUnit* y = owner.getUnit(b);
				const bool validX = x && x->plot();
				const bool validY = y && y->plot();
				if (!validX || !validY) return validX && !validY;
				return x->getMoves() - cost * DefenseDistance(x->plot(),tile) >
					y->getMoves() - cost * DefenseDistance(y->plot(),tile);
			});
		}
		PlayerTypes enemy = NO_PLAYER;
		for (size_t k = 0; k < orders.size(); ++k)
			if (orders[k].index == it->first) { enemy = orders[k].enemy; break; }
		if (enemy == NO_PLAYER || !GET_TEAM(owner.getTeam()).isAtWar(GET_PLAYER(enemy).getTeam())) continue;
		// Cover a recently taken town before marching away from it.
		for (int pass = 0; !local && pass < 2; ++pass)
		for (size_t i = 0; !campaign.empty() && i < ids.size(); ++i)
		{
			CvUnit* u = owner.getUnit(ids[i]);
			if (!u || !campaign.count(u->GetTaskProvince()) || u->GetProvinceTask() != PROVINCE_TASK_ORDER_CITY ||
				!CampaignReady(u) || u->IsCanAttackRanged() != (pass == 0) || DefenseDistance(u->plot(),tile) <= 2) continue;
			CvCity* bridgehead = owner.findClosestCity(*u->plot());
			if (bridgehead && bridgehead->getPreviousOwner() == enemy && DefenseDistance(bridgehead->plot(),u->plot()) <= 3 &&
				now - bridgehead->getGameTurnAcquired() <= 6)
				ProtectFooting(owner,u,bridgehead->plot(),enemy);
		}
		bool followThrough = false;
		int screens = 0, melee = 0;
		for (size_t i = 0; i < ids.size(); ++i)
		{
			CvUnit* u = owner.getUnit(ids[i]);
			if (!u || u->IsDead() || u->isDelayedDeath() || u->IsCanAttackRanged() || u->isNoCapture() ||
				u->isOnlyDefensive() || u->GetProvinceTask() != expectedTask) continue;
			if (u->isEmbarked() || u->getDomainType() != DOMAIN_LAND ||
				u->GetCurrHitPoints() * 2 <= u->GetMaxHitPoints()) continue;
			++melee;
			if (local || campaign.count(u->GetTaskProvince())) followThrough = true;
			if (DefenseDistance(u->plot(),tile) <= 3) ++screens;
		}
		if (!melee && local) continue;
		if (!melee)
		{
			for (size_t i = 0; i < ids.size(); ++i)
			{
				CvUnit* u = owner.getUnit(ids[i]);
				if (u && u->GetProvinceTask() == PROVINCE_TASK_ORDER_CITY) u->CancelProvinceOrder(false);
			}
			for (size_t k = 0; k < orders.size(); ++k)
				if (orders[k].index == it->first) owner.SetProvinceMissionStateAt(orders[k].province,orders[k].slot,4);
			continue;
		}
		// Prepare all batteries before measuring firepower. Count each gun
		// once, then recheck the city and the shooter after each mission.
		const int x = tile->getX(), y = tile->getY();
		bool fire = false;
		// A march may open a new firing lane or reveal a legal breach.
		// Re-evaluate only the continuing campaign, with normal move,
		// setup and attack costs. Never issue a second movement order.
		for (int step = 0; step < (followThrough ? 8 : 5); ++step)
		{
			const int phase = step % 5;
			// Once the breach attempt has resolved, clear enemy field units
			// before moving the screen. Do not trade a shot for an empty move
			// into a defended approach. Only continuing orders may do this.
			if (!local && (step == 3 || step == 7) && !campaign.empty())
			{
				for (int pass = 0; pass < (step == 3 ? 2 : 1); ++pass)
				for (size_t n = 0; n < ids.size(); ++n)
				{
					if (!GET_TEAM(owner.getTeam()).isAtWar(GET_PLAYER(enemy).getTeam()) ||
						(tile->isVisible(owner.getTeam()) && (!tile->isCity() || tile->getOwner() != enemy))) break;
					CvUnit* v = owner.getUnit(ids[n]);
					if (!CampaignReady(v) || v->GetProvinceTask() != PROVINCE_TASK_ORDER_CITY ||
						!campaign.count(v->GetTaskProvince()) || v->IsCanAttackRanged() != (pass == 0)) continue;
					if (pass == 0)
					{
						if (step == 7 && CanCover(v,v->plot(),tile) && fire) continue;
						// Hold the shot for the second breach check after the escort moves.
						if (step == 3 && followThrough && owner.isHuman() && !fire && screens && v->isSetUpForRangedAttack() &&
							CanCover(v,v->plot(),tile)) continue;
						ClearApproach(owner,v,tile,enemy);
					}
					// Let mobile AI units try to advance before a local skirmish.
					// A failed advance still gets a chance to protect its position.
					else if (DefenseDistance(v->plot(),tile) > (owner.isHuman() ? 1 : std::max(2,v->baseMoves())))
						ProtectFooting(owner,v,v->plot(),enemy);
				}
			}
			if (step == 5) fire = false;
			if (step == 4 || step == 5)
			{
				screens = 0;
				for (size_t j = 0; j < ids.size(); ++j)
				{
					CvUnit* escort = owner.getUnit(ids[j]);
					if (escort && (local || step == 4 || campaign.count(escort->GetTaskProvince())) &&
						!escort->IsDead() && !escort->isDelayedDeath() &&
						escort->getDomainType() == DOMAIN_LAND && !escort->isEmbarked() &&
						escort->GetCurrHitPoints() * 2 > escort->GetMaxHitPoints() &&
						!escort->IsCanAttackRanged() && !escort->isNoCapture() && !escort->isOnlyDefensive() &&
						escort->GetProvinceTask() == expectedTask && DefenseDistance(escort->plot(),tile) <= 3) ++screens;
				}
			}
			if (phase == 1 && screens && tile->isVisible(owner.getTeam()) && !tile->isFighting() &&
				GET_TEAM(owner.getTeam()).isAtWar(GET_PLAYER(enemy).getTeam()))
			{
				CvCity* city = tile->getPlotCity();
				if (city && city->getOwner() == enemy)
				{
					int salvo = 0, breach = 0;
					const int hp = city->GetMaxHitPoints() - city->getDamage();
					for (size_t j = 0; j < ids.size(); ++j)
					{
						CvUnit* unit = owner.getUnit(ids[j]);
						if (!CampaignReady(unit) || unit->GetProvinceTask() != expectedTask ||
							(!local && step >= 5 && !campaign.count(unit->GetTaskProvince()))) continue;
						if (!unit->IsCanAttackRanged())
						{
							int loss = 0;
							const int hit = BreachDamage(unit,city,loss,expectedTask);
							if (hit <= 0) continue;
							const int left = unit->GetCurrHitPoints() - loss;
							if (CanSustainBreach(unit,hit,loss,owner.isHuman()) ||
								(hit >= loss && left > unit->GetMaxHitPoints()/3) || breach + hit >= hp)
								breach += hit;
						}
						else if (unit->canRangeStrikeAt(x,y,true,false))
						{
							const int hit = unit->GetRangeCombatDamage(NULL,city,false);
							if (hit > std::max(1,city->GetMaxHitPoints()/50)) salvo += hit;
						}
					}
					// Count safe melee hits towards net progress, including when no
					// battery can beat the healing rate on its own.
					fire = salvo + breach > city->GetHealingPerTurn() || salvo + breach >= hp;
					// Counter a field army before starting an unsupported siege.
					// Leave a likely two-turn breach focused on the objective.
					if (step == 1 && ((local && smartApproach) || (owner.isHuman() && followThrough)) &&
						hp > salvo + breach &&
						2 * (salvo + breach) <= hp + city->GetHealingPerTurn())
					{
						const int guards = CountCityScreen(owner,tile,enemy);
						if (guards >= 3 && guards + 1 >= screens)
						{
							fire = false;
							for (int pass = 0; pass < 2; ++pass)
							for (size_t j = 0; j < ids.size(); ++j)
							{
								CvUnit* v = owner.getUnit(ids[j]);
								if (!CampaignReady(v) || v->GetProvinceTask() != expectedTask ||
									v->IsCanAttackRanged() != (pass == 0)) continue;
								if (local ? (!IsUnitAvailable(v) || v->TurnProcessed()) : !campaign.count(v->GetTaskProvince())) continue;
								if (!tile->isVisible(owner.getTeam()) || tile->getOwner() != enemy ||
									!tile->isCity() || !GET_TEAM(owner.getTeam()).isAtWar(GET_PLAYER(enemy).getTeam())) break;
								if (!pass) ClearApproach(owner,v,tile,enemy,true);
								else if (DefenseDistance(v->plot(),tile) <= 3) ProtectFooting(owner,v,v->plot(),enemy);
							}
						}
					}
				}
			}
			for (size_t i = 0; i < ids.size(); ++i)
			{
				CvUnit* u = owner.getUnit(ids[i]);
				if (!CampaignReady(u) || u->GetProvinceTask() != expectedTask ||
					(!local && step >= 5 && !campaign.count(u->GetTaskProvince()))) continue;
				const bool visible = tile->isVisible(owner.getTeam());
				CvCity* city = visible ? tile->getPlotCity() : NULL;
				if (!GET_TEAM(owner.getTeam()).isAtWar(GET_PLAYER(enemy).getTeam()) ||
					(visible && (!city || city->getOwner() != enemy))) break;
				const bool ranged = u->IsCanAttackRanged();
				if (phase >= 3)
				{
					if (ranged != (phase == 4)) continue;
					const bool extended = !local && campaign.count(u->GetTaskProvince()) != 0;
					if (extended && aid.count(it->first) && HomeGround(owner,u->plot()) && DefenseDistance(u->plot(),tile) > 3)
					{
						CvPlot* alarm = aid[it->first];
						CvCity* home = owner.findClosestCity(*alarm);
						if (home && SharedFront(owner,active,owner.GetCityProvince(home->GetID()),u->GetTaskProvince()) &&
							VisibleInvaders(owner,alarm))
						{
							// Approach a threatened ally on safe ground. Return the
							// relief force to local control on the next dispatch.
							int searches = 6;
							GuardPlan plan;
							ConsiderPosition(owner,u,u->GetTaskProvince(),alarm,8,reserved,searches,plan);
							if (plan.unitID >= 0 && plan.stop)
							{
								reserved.insert(plan.stop->GetPlotIndex());
								u->PushMission(CvTypes::getMISSION_MOVE_TO(),plan.stop->getX(),plan.stop->getY(),CvUnit::MOVEFLAG_STAY_ON_LAND);
							}
							u = owner.getUnit(ids[i]);
							if (u && !u->IsDead() && !u->isDelayedDeath() && !u->GetLengthMissionQueue() &&
								u->GetProvinceTask() == PROVINCE_TASK_ORDER_CITY) u->CancelProvinceOrder(false);
							continue;
						}
					}
					const bool waitForEscort = ranged && u->getDomainType() == DOMAIN_LAND &&
						!screens && DefenseDistance(u->plot(),tile) <= 3;
					if (local && CanCover(u,u->plot(),tile)) continue;
					// Keep a small escort within reach of its supporting guns.
					int standoff = 0;
					if (extended && owner.isHuman() && !ranged && melee <= 3 && DefenseDistance(u->plot(),tile) > 1)
					{
						int gap = INT_MAX;
						for (size_t n = 0; n < ids.size(); ++n)
						{
							CvUnit* gun = owner.getUnit(ids[n]);
							if (gun && !gun->IsDead() && !gun->isDelayedDeath() && gun->plot() &&
								gun->GetProvinceTask() == expectedTask && gun->IsCanAttackRanged() &&
								campaign.count(gun->GetTaskProvince()))
								gap = std::min(gap,DefenseDistance(gun->plot(),tile) - gun->GetRange());
						}
						if (gap > 1 && gap < INT_MAX) standoff = std::min(3,gap);
					}
					if (standoff && DefenseDistance(u->plot(),tile) <= standoff)
					{
						ProtectFooting(owner,u,u->plot(),enemy);
						continue;
					}
					if (!waitForEscort && (AdvanceColumn(owner,u,tile,enemy,reserved,standoff) ||
						(extended && !standoff && BoundForward(owner,u,tile,enemy,ids,reserved)))) continue;
					if (ranged && (!extended || !CanCover(u,u->plot(),tile) || !screens))
						ClearApproach(owner,u,tile,enemy);
					else if (!ranged && extended && DefenseDistance(u->plot(),tile) > 1)
						ProtectFooting(owner,u,tile,enemy);
					continue;
				}
				if (!city || tile->isFighting() || ranged != (phase < 2)) continue;
				const int hp = city->GetMaxHitPoints() - city->getDamage();
				if (ranged)
				{
					if (hp <= 1 || !screens) continue;
					if (!phase && u->isMustSetUpToRangedAttack() && !u->isSetUpForRangedAttack() &&
						u->canSetUpForRangedAttack(u->plot()) && u->canEverRangeStrikeAt(x,y))
					{
						if (!PrepareBattery(u))
							u->PushMission(CvTypes::getMISSION_SET_UP_FOR_RANGED_ATTACK());
					}
					else if (phase == 1 && fire && u->canRangeStrikeAt(x,y,true,false) &&
						u->GetRangeCombatDamage(NULL,city,false) > std::max(1,city->GetMaxHitPoints()/50))
						u->PushMission(CvTypes::getMISSION_RANGE_ATTACK(),x,y);
					continue;
				}
				int loss = 0;
				const int dealt = BreachDamage(u,city,loss,expectedTask);
				if (dealt <= 0) continue;
				int combined = dealt;
				if (dealt < hp)
				{
					if (u->GetCurrHitPoints() - loss <= u->GetMaxHitPoints()/3) continue;
					// Count only units still to act, not earlier attacks.
					for (size_t j = i + 1; j < ids.size() && combined < hp; ++j)
					{
						int nextLoss = 0;
						CvUnit* next = owner.getUnit(ids[j]);
						if (!local && step >= 5 && (!next || !campaign.count(next->GetTaskProvince()))) continue;
						const int hit = BreachDamage(next,city,nextLoss,expectedTask);
						if (hit > 0 && (hit + combined >= hp || next->GetCurrHitPoints() - nextLoss > next->GetMaxHitPoints()/3))
							combined += hit;
					}
				}
				if (combined >= hp || dealt >= loss || (fire && CanSustainBreach(u,dealt,loss,owner.isHuman())))
					u->PushMission(CvTypes::getMISSION_MOVE_TO(),x,y,CvUnit::MOVEFLAG_STAY_ON_LAND);
			}
		}
		// The regular tactical pass may still use an idle unit. Do not
		// let it redirect a move or attack that actually went through.
		if (local)
		{
			for (size_t j = 0; j < ids.size(); ++j)
			{
				CvUnit* u = owner.getUnit(ids[j]);
				if (u && !u->isDelayedDeath() && (u->hasMoved() || u->isOutOfAttacks() || u->GetLengthMissionQueue()))
					u->SetTurnProcessed(true);
			}
		}
		if (tile->getOwner() == owner.GetID() && tile->isCity())
		{
			for (size_t k = 0; k < orders.size(); ++k)
				if (orders[k].index == it->first)
				{
					const CityOrder& o = orders[k];
					owner.SetProvinceMissionStateAt(o.province,o.slot,
						owner.GetProvinceMissionFieldAt(o.province,o.slot,0) == 3 ? 5 : 2);
				}
			if (local) continue;
			for (int pass = 0; pass < 2; ++pass)
			for (size_t i = 0; !campaign.empty() && i < ids.size(); ++i)
			{
				CvUnit* u = owner.getUnit(ids[i]);
				if (u && campaign.count(u->GetTaskProvince()) && u->GetProvinceTask() == PROVINCE_TASK_ORDER_CITY &&
					CampaignReady(u) && u->IsCanAttackRanged() == (pass == 0) && DefenseDistance(u->plot(),tile) <= 4 &&
					GET_TEAM(owner.getTeam()).isAtWar(GET_PLAYER(enemy).getTeam()))
					ProtectFooting(owner,u,tile,enemy);
			}
			for (size_t i = 0; i < ids.size(); ++i)
			{
				CvUnit* u = owner.getUnit(ids[i]);
				if (!u || u->GetProvinceTask() != PROVINCE_TASK_ORDER_CITY) continue;
				SiegeSlots::const_iterator slot = active.find(u->GetTaskProvince());
				if (slot == active.end() || owner.GetProvinceMissionFieldAt(slot->first,slot->second,4) != 5)
					u->CancelProvinceOrder(false);
			}
		}
	}
}

// Stage a mixed force before ordinary tactical assignments can give its
// batteries unrelated multi-turn moves. No provincial garrison is borrowed.
void CvNationalMilitaryDispatcher::StageSiegeApproach(std::list<int>& pool)
{
	if (!m_pPlayer || m_pPlayer->isHuman() || !m_pPlayer->IsProvinceSiegeEnabled() ||
		!m_pPlayer->IsProvincePlanningEnabled()) return;
	CvPlayer& owner = *m_pPlayer;
	const int count = owner.GetProvinceCount();
	if (count < 2 || !GET_TEAM(owner.getTeam()).getAtWarCount(true)) return;
	const SiegeSlots orders = ActiveCityOrders(owner,false);
	typedef std::pair<int,int> Entry;
	std::vector<Entry> ready;
	int loop = 0;
	for (CvUnit* u = owner.firstUnit(&loop); u; u = owner.nextUnit(&loop))
	{
		if (!CampaignReady(u) || !IsUnitAvailable(u) || u->GetProvinceTask() != PROVINCE_TASK_NONE ||
			u->TurnProcessed() || u->IsDoingPartialMove() || u->hasMoved() || u->AI_getUnitAIType() == UNITAI_EXPLORE ||
			!u->plot() || u->plot()->isCity() || u->GetHomeProvince() >= 0 ||
			u->GetCurrHitPoints() * 4 < u->GetMaxHitPoints() * 3 ||
			(!u->IsCanAttackRanged() && (u->isNoCapture() || u->isOnlyDefensive()))) continue;
		CvCity* home = owner.findClosestCity(*u->plot());
		if (!home || home->getDamage() * 3 >= home->GetMaxHitPoints()) continue;
		const int p = owner.GetCityProvince(home->GetID());
		if (p < 0 || p >= count || owner.IsCapitalProvince(p) || owner.GetProvinceAutonomy(p) != 2) continue;
		ready.push_back(Entry(u->GetID(),p));
	}
	if (ready.size() < 5) return;

	// A newly opened front may not have a city order yet. Prefer an
	// existing objective and never cross an order to attack another city.
	CvPlot* target = NULL;
	int best = INT_MIN, screen = 0, battery = 0;
	std::vector<int> column;
	for (int id = 0; id < MAX_MAJOR_CIVS; ++id)
	{
		CvPlayer& rival = GET_PLAYER((PlayerTypes)id);
		if (!rival.isAlive() || !GET_TEAM(owner.getTeam()).isAtWar(rival.getTeam())) continue;
		int cities = 0;
		for (CvCity* city = rival.firstCity(&cities); city; city = rival.nextCity(&cities))
		{
			CvPlot* tile = city->plot();
			if (!tile || !tile->isVisible(owner.getTeam()) || tile->isFighting()) continue;
			std::vector<int> ids;
			int melee = 0, guns = 0, approach = INT_MAX, lead = INT_MAX;
			bool assigned = false;
			for (size_t i = 0; i < ready.size(); ++i)
			{
				CvUnit* u = owner.getUnit(ready[i].first);
				const int range = DefenseDistance(u->plot(),tile);
				if (range > 8 || u->plot()->getArea() != tile->getArea()) continue;
				const int p = ready[i].second;
				const SiegeSlots::const_iterator order = orders.find(p);
				if (order != orders.end())
				{
					if (owner.GetProvinceMissionFieldAt(p,order->second,1) != tile->getX() ||
						owner.GetProvinceMissionFieldAt(p,order->second,2) != tile->getY()) continue;
					assigned = true;
				}
				if (!u->IsCanAttackRanged()) { ++melee; lead = std::min(lead,range); }
				else if (u->isMustSetUpToRangedAttack()) { ++guns; approach = std::min(approach,range); }
				ids.push_back(u->GetID());
			}
			// Large forces already have a full column and a second wave.
			if (lead > 5 || melee < 2 || !guns || ids.size() < 5 || ids.size() > 24 || approach <= 2) continue;
			const int score = (assigned ? 1000 : 0) + 10 * std::min(12,(int)ids.size()) - lead - approach;
			if (score <= best) continue;
			best = score;
			target = tile;
			screen = melee;
			battery = approach;
			column.swap(ids);
		}
	}
	// A full screen with reserves already has enough troops for
	// smart war to rotate the vanguard and cover the artillery.
	if (!target || (SP_SMART_WAR_AI_ON && owner.isMajorCiv() && screen > NUM_DIRECTION_TYPES)) return;

	// Move the slow batteries first. Until there is enough infantry
	// for a full ring and a reserve, keep the vanguard within two
	// tiles of the nearest battery on the approach.
	const PlayerTypes enemy = target->getOwner();
	std::set<int> reserved;
	for (int pass = 0; pass < 3; ++pass)
	for (size_t i = 0; i < column.size(); ++i)
	{
		if (!target->isVisible(owner.getTeam()) || !target->isCity() || target->getOwner() != enemy ||
			!GET_TEAM(owner.getTeam()).isAtWar(GET_PLAYER(enemy).getTeam())) return;
		CvUnit* u = owner.getUnit(column[i]);
		if (!CampaignReady(u) || !IsUnitAvailable(u) || u->TurnProcessed() || u->hasMoved() ||
			u->GetProvinceTask() != PROVINCE_TASK_NONE || u->GetHomeProvince() >= 0 || u->IsDoingPartialMove()) continue;
		const bool gun = u->IsCanAttackRanged();
		if (pass != (gun ? (u->isMustSetUpToRangedAttack() ? 0 : 1) : 2)) continue;

		const int keep = gun ? std::min(2,u->GetRange()) :
			(screen <= NUM_DIRECTION_TYPES ? std::min(4,std::max(1,battery - 2)) : 1);
		if (DefenseDistance(u->plot(),target) <= keep || !AdvanceColumn(owner,u,target,enemy,reserved,keep)) continue;
		u = owner.getUnit(column[i]);
		if (u && !u->isDelayedDeath())
		{
			if (!u->hasMoved() && !u->GetLengthMissionQueue() && u->canMove()) continue;
			u->SetTurnProcessed(true);
		}
		pool.remove(column[i]);
	}
}
