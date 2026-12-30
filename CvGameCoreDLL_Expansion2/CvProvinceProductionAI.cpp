/*	-------------------------------------------------------------------------------------------------------
	© 1991-2012 Take-Two Interactive Software and its subsidiaries.  Developed by Firaxis Games.
	Sid Meier's Civilization V, Civ, Civilization, 2K Games, Firaxis Games, Take-Two Interactive Software
	and their respective logos are all trademarks of Take-Two interactive Software, Inc.
	All other marks and trademarks are the property of their respective owners.
	All rights reserved.
	------------------------------------------------------------------------------------------------------- */

#include "CvGameCoreDLLPCH.h"
#include "CvProvinceProductionAI.h"
#include "CvPlayer.h"
#include "CvCity.h"
#include "CvGameCoreUtils.h"
#include "CvBuildingClasses.h"
#include "CvUnitClasses.h"
#include "CvLaborPower.h"
#include "CvImprovementClasses.h"
#include "CvDealAI.h"
#include "CvDiplomacyAI.h"
#include "CvCentralTreasury.h"
#include <map>

#include "LintFree.h"

// Parse a comma separated list of type names from a SQL define.
static void SuzerainParseTypeList(const char* szDefine, std::vector<std::string>& vOut)
{
	vOut.clear();
	const char* szValue = GC.getDefineSTRING(szDefine, false);
	if (szValue == NULL) return;

	std::string sAll(szValue);
	size_t iStart = 0;
	while (iStart <= sAll.size())
	{
		size_t iEnd = sAll.find(',', iStart);
		if (iEnd == std::string::npos) iEnd = sAll.size();

		std::string sToken = sAll.substr(iStart, iEnd - iStart);
		size_t b = sToken.find_first_not_of(" \t\r\n");
		size_t e = sToken.find_last_not_of(" \t\r\n");
		if (b != std::string::npos)
			sToken = sToken.substr(b, e - b + 1);
		else
			sToken.clear();

		if (!sToken.empty()) vOut.push_back(sToken);
		if (iEnd == sAll.size()) break;
		iStart = iEnd + 1;
	}
}

// Reads a SQL define. Missing or non-positive values disable the feature
// rather than falling back to a value baked into the code.
static int SuzerainProdDefine(const char* szName)
{
	return GC.getDefineINT(szName, false);
}

// Parse a SQL define of the form "a:b,c:d" into pairs.
static void SuzerainParsePairList(const char* szDefine, std::vector<std::pair<std::string, std::string> >& vOut)
{
	vOut.clear();
	const char* szValue = GC.getDefineSTRING(szDefine, false);
	if (szValue == NULL) return;

	std::string sAll(szValue);
	size_t iStart = 0;
	while (iStart <= sAll.size())
	{
		size_t iEnd = sAll.find(',', iStart);
		if (iEnd == std::string::npos) iEnd = sAll.size();

		std::string sToken = sAll.substr(iStart, iEnd - iStart);
		size_t iColon = sToken.find(':');
		if (iColon != std::string::npos)
		{
			std::string sKey = sToken.substr(0, iColon);
			std::string sVal = sToken.substr(iColon + 1);
			size_t b = sKey.find_first_not_of(" \t\r\n");
			size_t e = sKey.find_last_not_of(" \t\r\n");
			if (b != std::string::npos) sKey = sKey.substr(b, e - b + 1);
			b = sVal.find_first_not_of(" \t\r\n");
			e = sVal.find_last_not_of(" \t\r\n");
			if (b != std::string::npos) sVal = sVal.substr(b, e - b + 1);
			if (!sKey.empty() && !sVal.empty())
				vOut.push_back(std::make_pair(sKey, sVal));
		}

		if (iEnd == sAll.size()) break;
		iStart = iEnd + 1;
	}
}

static BuildingTypes ProvinceBuilding(CvCity* city, const std::string& name)
{
	BuildingTypes type = (BuildingTypes)GC.getInfoTypeForString(name.c_str(), true);
	// Existing databases may still name the research lab by its old type.
	if (type == NO_BUILDING && name == "BUILDING_RESEARCH_LAB")
		type = (BuildingTypes)GC.getInfoTypeForString("BUILDING_LABORATORY", true);
	if (type == NO_BUILDING) return NO_BUILDING;
	CvBuildingEntry* entry = GC.getBuildingInfo(type);
	if (!entry) return NO_BUILDING;
	BuildingTypes replacement = GET_PLAYER(city->getOwner()).GetCivBuilding((BuildingClassTypes)entry->GetBuildingClassType());
	return replacement != NO_BUILDING ? replacement : type;
}

// Try to queue the first buildable item from a SQL type list.
static bool SuzerainTryQueueBuilding(CvCity* pCity, const char* szDefine)
{
	std::vector<std::string> vBuildings;
	SuzerainParseTypeList(szDefine, vBuildings);
	for (size_t i = 0; i < vBuildings.size(); i++)
	{
		BuildingTypes eBuilding = ProvinceBuilding(pCity, vBuildings[i]);
		if (eBuilding != NO_BUILDING && pCity->canConstruct(eBuilding))
		{
			pCity->pushOrder(ORDER_CONSTRUCT, eBuilding, -1, false, false, false);
			return true;
		}
	}
	return false;
}

CvProvinceProductionAI::CvProvinceProductionAI(void)
	: m_pPlayer(NULL)
{
}

CvProvinceProductionAI::~CvProvinceProductionAI(void)
{
	Uninit();
}

void CvProvinceProductionAI::Init(CvPlayer* pPlayer)
{
	m_pPlayer = pPlayer;
}

void CvProvinceProductionAI::Uninit(void)
{
	m_pPlayer = NULL;
}

namespace
{
	// Use a stable city id to break ties, including after a load.
	int ProvinceOrderTurns(CvCity* city, int kind, int target)
	{
		if (kind == 0 && target >= 0 && target < GC.getNumBuildingInfos())
		{
			const BuildingTypes building = (BuildingTypes)target;
			if (!city->GetCityBuildings()->GetNumBuilding(building) && city->canConstruct(building))
				return city->getProductionTurnsLeft(building, 0);
		}
		if (kind == 1 && target >= 0 && target < GC.getNumUnitInfos() && city->canTrain((UnitTypes)target))
			return city->getProductionTurnsLeft((UnitTypes)target, 0);
		if (kind == 2 && target >= 0 && target < GC.getNumProjectInfos() && city->canCreate((ProjectTypes)target))
			return city->getProductionTurnsLeft((ProjectTypes)target, 0);
		return -1;
	}

	UnitTypes ProvinceWorker(CvPlayer* owner)
	{
		const UnitClassTypes type = (UnitClassTypes)GC.getInfoTypeForString("UNITCLASS_WORKER", true);
		if (type == NO_UNITCLASS) return NO_UNIT;
		const UnitTypes worker = owner->GetCivUnit(type);
		CvUnitEntry* info = worker != NO_UNIT ? GC.getUnitInfo(worker) : NULL;
		return info && info->GetDefaultUnitAIType() == UNITAI_WORKER && info->GetDomainType() == DOMAIN_LAND ? worker : NO_UNIT;
	}

	struct ProvinceJob
	{
		CvPlot* plot;
		BuildTypes build;
		int priority;
		int days;
		bool operator<(const ProvinceJob& other) const
		{
			if (priority != other.priority) return priority < other.priority;
			if (days != other.days) return days < other.days;
			return plot->GetPlotIndex() < other.plot->GetPlotIndex();
		}
	};

	// Keep a single feasible job per tile. Never count competing improvements
	// twice, or replace a functioning improvement for a hypothetical yield.
	bool ProvinceSite(CvPlayer* owner, CvUnitEntry* worker, CvPlot* plot, bool growth, ProvinceJob& job)
	{
		const bool repair = plot->IsImprovementPillaged() || plot->IsRoutePillaged();
		const bool road = plot->GetBuilderAIScratchPadPlayer() == owner->GetID() &&
			plot->GetBuilderAIScratchPadTurn() == GC.getGame().getGameTurn() &&
			plot->GetBuilderAIScratchPadRoute() != NO_ROUTE && plot->GetBuilderAIScratchPadRoute() != plot->getRouteType();
		const ResourceTypes resource = plot->getResourceType(owner->getTeam());
		const bool worked = plot->isBeingWorked();
		const bool open = plot->getImprovementType() == NO_IMPROVEMENT;
		if (!repair && !road && !(open && (resource != NO_RESOURCE || worked || growth))) return false;
		job.plot = plot;
		job.priority = 99;
		job.build = NO_BUILD;
		for (int i = 0; i < GC.getNumBuildInfos(); ++i)
		{
			if (!worker->GetBuilds(i)) continue;
			const BuildTypes build = (BuildTypes)i;
			CvBuildInfo* info = GC.getBuildInfo(build);
			if (!info || info->isKill() || info->IsWater()) continue;
			int priority;
			if (repair && info->isRepair()) priority = 0;
			else if (road && info->getRoute() == plot->GetBuilderAIScratchPadRoute()) priority = 2;
			else if (open && info->getImprovement() != NO_IMPROVEMENT)
			{
				CvImprovementEntry* improvement = GC.getImprovementInfo((ImprovementTypes)info->getImprovement());
				if (!improvement) continue;
				if (resource != NO_RESOURCE)
				{
					if (!improvement->IsImprovementResourceTrade(resource) && !improvement->IsImprovementResourceMakesValid(resource)) continue;
					priority = 1;
				}
				else if (worked || growth) priority = worked ? 3 : 4;
				else continue;
			}
			else continue;
			if (priority > job.priority || !owner->canBuild(plot, build)) continue;
			const int left = plot->getBuildTime(build, owner->GetID()) - plot->getBuildProgress(build);
			int rate = worker->GetWorkRate() * (100 + owner->getWorkerSpeedModifier() + owner->GetPlayerTraits()->GetWorkerSpeedModifier()) / 100;
			rate = rate * (100 + owner->getBuildSpeedModifier(build)) / 100;
			if (!owner->isHuman() && !owner->IsAITeammateOfHuman())
				rate = rate * (100 + GC.getGame().getHandicapInfo().getAIWorkRateModifier()) / 100;
			if (rate <= 0 || left <= 0) continue;
			const int days = (left + rate - 1) / rate;
			if (priority == job.priority && days >= job.days) continue;
			job.priority = priority;
			job.days = days;
			job.build = build;
		}
		return job.build != NO_BUILD;
	}

	bool ProvinceSafe(CvPlayer* owner, CvPlot* plot)
	{
		return !plot->isVisibleEnemyUnit(owner->GetID()) && owner->GetPlotDanger(*plot) == 0;
	}

	// A bounded reverse search in half movement points. It is deliberately
	// local to owned land and never writes the pathfinder or a unit's orders.
	typedef std::map<int, int> ProvinceDistances;
	void ProvinceTravel(CvPlayer* owner, CvPlot* target, int limit, ProvinceDistances& cost)
	{
		std::vector<std::vector<CvPlot*> > open(limit + 1);
		open[0].push_back(target);
		cost[target->GetPlotIndex()] = 0;
		for (int dist = 0; dist < limit; ++dist)
		{
			for (size_t j = 0; j < open[dist].size(); ++j)
			{
				CvPlot* to = open[dist][j];
				if (cost[to->GetPlotIndex()] != dist) continue;
				for (int dir = 0; dir < NUM_DIRECTION_TYPES; ++dir)
				{
					CvPlot* from = plotDirection(to->getX(), to->getY(), (DirectionTypes)dir);
					if (!from || from->getOwner() != owner->GetID() || from->isWater() || from->isMountain() || from->isImpassable()) continue;
					const bool road = (to->isCity() || (to->getRouteType() != NO_ROUTE && !to->IsRoutePillaged())) &&
						(from->isCity() || (from->getRouteType() != NO_ROUTE && !from->IsRoutePillaged()));
					const int next = dist + (road ? 1 : (to->isRoughGround() ? 4 : 2));
					if (next > limit) continue;
					const int id = from->GetPlotIndex();
					ProvinceDistances::iterator old = cost.find(id);
					if (old != cost.end() && old->second <= next) continue;
					if (!ProvinceSafe(owner, from)) continue;
					cost[id] = next;
					open[next].push_back(from);
				}
			}
		}
	}

	struct ProvinceCrew
	{
		CvPlot* from;
		int ready;
		int id;
		bool recruit;
		bool coastal;
		CvPlot* assigned;
	};
}

CvCity* CvProvinceProductionAI::OrderCity(int province, int kind, int target)
{
	if (!m_pPlayer || !m_pPlayer->IsProvincePlanningEnabled()) return NULL;
	// Reserve the sole eligible city for the following order when possible.
	// An already placed order is never moved, even if a better city frees up.
	int only = -1, fits = 0, loop = 0;
	if (m_pPlayer->GetProvinceQueueCount(province) > 1 && m_pPlayer->GetProvinceQueueField(province, 0, 2) == 1)
	{
		const int nextKind = m_pPlayer->GetProvinceQueueField(province, 1, 0);
		const int nextTarget = m_pPlayer->GetProvinceQueueField(province, 1, 1);
		for (CvCity* city = m_pPlayer->firstCity(&loop); city; city = m_pPlayer->nextCity(&loop))
			if (!city->getOrderQueueLength() && m_pPlayer->CanPlanProvinceCity(province, city) && ProvinceOrderTurns(city, nextKind, nextTarget) >= 0)
			{
				only = city->GetID();
				if (++fits > 1) break;
			}
	}
	CvCity* best = NULL;
	int bestTurns = 0;
	for (CvCity* city = m_pPlayer->firstCity(&loop); city; city = m_pPlayer->nextCity(&loop))
	{
		if (city->getOrderQueueLength() || !m_pPlayer->CanPlanProvinceCity(province, city)) continue;
		const int turns = ProvinceOrderTurns(city, kind, target);
		if (turns < 0) continue;
		const bool reserved = fits == 1 && city->GetID() == only;
		const bool bestReserved = fits == 1 && best && best->GetID() == only;
		if (!best || (bestReserved != reserved ? bestReserved :
			(turns != bestTurns ? turns < bestTurns : city->GetID() < best->GetID())))
		{
			best = city;
			bestTurns = turns;
		}
	}
	return best;
}

CvProvinceProductionAI::WorkPlan CvProvinceProductionAI::AssessWork(int province, std::vector<int>* recruits)
{
	WorkPlan result = {};
	result.firstCity = result.firstArrival = -1;
	if (recruits) recruits->clear();
	CvPlayer* owner = m_pPlayer;
	if (!owner || !owner->IsProvincePlanningEnabled() || province < 0 || province >= owner->GetProvinceCount()) return result;
	const int horizon = std::min(30, SuzerainProdDefine("SUZERAIN_PROVINCE_WORK_HORIZON"));
	const UnitTypes type = ProvinceWorker(owner);
	CvUnitEntry* worker = type == NO_UNIT ? NULL : GC.getUnitInfo(type);
	if (horizon <= 0 || !worker || worker->GetMoves() <= 0) return result;
	result.horizon = horizon;
	const int moves = std::min(12, 2 * worker->GetMoves());
	std::vector<ProvinceJob> jobs;
	std::vector<ProvinceCrew> crews;
	int loop = 0;
	for (CvCity* city = owner->firstCity(&loop); city; city = owner->nextCity(&loop))
	{
		if (owner->GetCityProvince(city->GetID()) != province) continue;
		// Include queued workers only after all earlier orders can finish.
		int ready = 0;
		for (int n = 0; n < city->getOrderQueueLength(); ++n)
		{
			const OrderData* item = city->getOrderFromQueue(n);
			if (!item || !city->canContinueProduction(*item)) continue;
			int turns = horizon;
			if (item->eOrderType == ORDER_TRAIN)
				turns = city->getProductionTurnsLeft((UnitTypes)item->iData1, n);
			else if (item->eOrderType == ORDER_CONSTRUCT)
				turns = city->getProductionTurnsLeft((BuildingTypes)item->iData1, n);
			else if (item->eOrderType == ORDER_CREATE)
				turns = city->getProductionTurnsLeft((ProjectTypes)item->iData1, n);
			ready += std::min(horizon, std::max(1, turns));
			if (ready >= horizon) break;
			if (item->eOrderType != ORDER_TRAIN) continue;
			CvUnitEntry* info = GC.getUnitInfo((UnitTypes)item->iData1);
			if (!info || info->GetDomainType() != DOMAIN_LAND || info->GetDefaultUnitAIType() != UNITAI_WORKER) continue;
			ProvinceCrew crew = { city->plot(), ready, city->GetID(), false, false, NULL };
			crews.push_back(crew);
			++result.pending;
		}
		if (owner->CanPlanProvinceCity(province, city) && !city->getOrderQueueLength() && city->canTrain(type))
		{
			const int turns = city->getProductionTurnsLeft(type, 0);
			if (turns > 0 && turns < horizon)
			{
				ProvinceCrew crew = { city->plot(), turns, city->GetID(), true, city->isCoastal(), NULL };
				crews.push_back(crew);
			}
		}
		if (city->IsRazing() || city->IsResistance()) continue;
		bool growth = city->foodDifference() > 0 && city->getFoodTurnsLeft() <= horizon;
#if defined(MOD_GLOBAL_CITY_WORKING)
		const int plots = city->GetNumWorkablePlots();
#else
		const int plots = NUM_CITY_PLOTS;
#endif
		for (int i = 1; i < plots; ++i)
		{
			CvPlot* plot = plotCity(city->getX(), city->getY(), i);
			if (!plot || plot->getOwner() != owner->GetID() || plot->getWorkingCity() != city ||
				plot->isCity() || plot->isWater() || plot->isMountain() || plot->isImpassable()) continue;
			ProvinceJob job = {};
			if (!ProvinceSite(owner, worker, plot, growth, job)) continue;
			if (!ProvinceSafe(owner, plot)) { ++result.unsafe; continue; }
			if (job.priority == 4) growth = false;
			if (job.priority == 0) ++result.repairs;
			if (job.priority == 2) ++result.roads;
			jobs.push_back(job);
			++result.sites;
			result.days += job.days;
		}
	}

	for (CvUnit* unit = owner->firstUnit(&loop); unit; unit = owner->nextUnit(&loop))
	{
		if (unit->IsDead() || unit->isDelayedDeath() || unit->isCargo() || unit->isEmbarked() ||
			unit->AI_getUnitAIType() != UNITAI_WORKER || unit->getDomainType() != DOMAIN_LAND || !unit->plot()) continue;
		CvPlot* destination = unit->GetMissionAIType() == MISSIONAI_BUILD ? unit->GetMissionAIPlot() : NULL;
		CvPlot* assigned = destination ? destination : unit->plot();
		CvCity* city = assigned->getWorkingCity();
		if (!city || city->getOwner() != owner->GetID()) city = owner->findClosestCity(*assigned);
		if (!city || owner->GetCityProvince(city->GetID()) != province) continue;
		ProvinceCrew crew = { unit->plot(), 0, unit->GetID(), false, false, destination };
		crews.push_back(crew);
		++result.workers;
	}

	std::sort(jobs.begin(), jobs.end());
	for (size_t j = 0; j < jobs.size(); ++j)
	{
		const ProvinceJob& job = jobs[j];
		ProvinceDistances cost;
		ProvinceTravel(owner, job.plot, moves * horizon, cost);
		ProvinceCrew* best = NULL;
		int earliest = horizon;
		bool reachable = false;
		for (size_t k = 0; k < crews.size(); ++k)
		{
			ProvinceCrew& crew = crews[k];
			if (crew.assigned && crew.assigned != job.plot) continue;
			ProvinceDistances::const_iterator it = cost.find(crew.from->GetPlotIndex());
			if (it == cost.end()) continue;
			reachable = true;
			const int arrival = crew.ready + (it->second + moves - 1) / moves;
			if (arrival >= horizon) continue;
			// Use available capacity before proposing a new worker.
			if (!best || (crew.assigned != best->assigned ? crew.assigned != NULL : (crew.recruit != best->recruit ? !crew.recruit :
				(arrival != earliest ? arrival < earliest :
				(crew.coastal != best->coastal ? !crew.coastal : crew.id < best->id)))))
			{
				best = &crew;
				earliest = arrival;
			}
		}
		if (!best)
		{
			if (!reachable && !crews.empty()) ++result.isolated;
			continue;
		}
		if (best->recruit)
		{
			if (result.proposed == 0)
			{
				result.firstCity = best->id;
				result.firstArrival = earliest;
			}
			++result.proposed;
			if (recruits) recruits->push_back(best->id);
			best->recruit = false;
		}
		result.covered += std::min(horizon - earliest, job.days);
		best->assigned = NULL;
		best->ready = earliest + job.days;
		best->from = job.plot;
	}
	return result;
}

namespace
{
	bool ProvinceGun(const CvUnitEntry* info)
	{
		if (!info || info->GetDomainType() != DOMAIN_LAND || info->GetRangedCombat() <= 0 || info->GetRange() < 2) return false;
		return info->GetDefaultUnitAIType() == UNITAI_CITY_BOMBARD ||
			info->GetUnitClassType() == GC.getInfoTypeForString("UNITCLASS_ROCKET_ARTILLERY", true);
	}

	// Only fully delegated outer provinces may switch to the field army plan.
	bool ProvinceArms(CvPlayer* owner, int province)
	{
		return owner && owner->IsProvincePlanningEnabled() && owner->IsProvinceSiegeEnabled() &&
			!owner->IsCapitalProvince(province) && owner->GetProvinceAutonomy(province) == 2 &&
			SuzerainProdDefine("SUZERAIN_PRODUCTION_GARRISON_THRESHOLD_PERCENT") > 0;
	}

	bool ProvinceCampaign(CvPlayer* owner, int province)
	{
		for (int k = 0; k < owner->GetProvinceMissionCount(province); ++k)
		{
			const int status = owner->GetProvinceMissionFieldAt(province,k,4);
			if (owner->GetProvinceMissionFieldAt(province,k,0) == 3 &&
				(status == 0 || status == 1 || status == 4) &&
				owner->GetProvinceMissionFieldAt(province,k,3) >= GC.getGame().getGameTurn()) return true;
		}
		return false;
	}

	int ProvinceTrainingGoal(CvPlayer* owner, int province)
	{
		const int threshold = std::max(0, SuzerainProdDefine("SUZERAIN_PRODUCTION_GARRISON_THRESHOLD_PERCENT"));
		int target = owner->GetProvinceGarrisonTarget(province);
		if (!ProvinceArms(owner,province)) return target * threshold / 100;
		// An inland donor must replace its marching column too.
		if (ProvinceCampaign(owner,province))
			target = std::max(target,owner->GetProvinceCityCount(province) *
				SuzerainProdDefine("SUZERAIN_PROVINCE_MOBILIZATION_GARRISON_PER_CITY"));
		return target * std::max(100,threshold) / 100;
	}

	enum FieldRole { LINE, RIDER, RAIDER, MISSILE, BATTERY, FLEET, FIELD_ROLES };

	FieldRole ProvinceRole(const CvUnitEntry& info)
	{
		if (info.GetDomainType() == DOMAIN_SEA) return FLEET;
		if (ProvinceGun(&info)) return BATTERY;
		if (info.GetRangedCombat() > 0) return info.GetMoves() >= 3 || info.GetRange() == 1 ? RAIDER : MISSILE;
		return info.GetMoves() >= 3 ? RIDER : LINE;
	}

	struct FieldArmy
	{
		int units[FIELD_ROLES], dao, ports;
		UnitTypes horse, ship;
		bool daoRoles;
		FieldRole Role(const CvUnitEntry& info) const
		{
			const FieldRole role = ProvinceRole(info);
			if (!daoRoles || role != RIDER) return role;
			const int infantry = GC.getInfoTypeForString("UNITCOMBAT_MELEE",true);
			return infantry >= 0 && info.GetUnitCombatType() == infantry ? LINE : role;
		}
		void Add(UnitTypes type)
		{
			CvUnitEntry* entry = GC.getUnitInfo(type);
			if (!entry || (entry->GetDomainType() != DOMAIN_LAND && entry->GetDomainType() != DOMAIN_SEA) ||
				(entry->GetCombat() <= 0 && entry->GetRangedCombat() <= 0)) return;
			++units[Role(*entry)];
			if (type == horse) ++dao;
		}
	};

	// Count each existing or queued unit once, including units in the column.
	// The home garrison ledger separately decides how many replacements to train.
	bool DaoDoctrine(CvPlayer* owner);
	FieldArmy ProvinceArmy(CvPlayer* owner, int province)
	{
		FieldArmy army = {};
		army.horse = (UnitTypes)GC.getInfoTypeForString("UNIT_TIANDAO_DAO_ARMY",true);
		army.daoRoles = army.horse != NO_UNIT && DaoDoctrine(owner);
		army.ship = (UnitTypes)GC.getInfoTypeForString("UNIT_TIANDAO_WAR_GALLEY",true);
		int loop = 0;
		for (CvUnit* u = owner->firstUnit(&loop); u; u = owner->nextUnit(&loop))
		{
			if (u->IsDead() || u->isDelayedDeath() || !u->IsCombatUnit() || u->GetProvinceLevy() >= 0 || !u->plot()) continue;
			int source = u->GetHomeProvince();
			if (source < 0)
			{
				CvCity* nearCity = owner->findClosestCity(*u->plot());
				if (!nearCity) continue;
				source = owner->GetCityProvince(nearCity->GetID());
			}
			if (source == province) army.Add(u->getUnitType());
		}
		for (CvCity* city = owner->firstCity(&loop); city; city = owner->nextCity(&loop))
		{
			if (owner->GetCityProvince(city->GetID()) != province) continue;
			if (city->isCoastal(GC.getMIN_WATER_SIZE_FOR_OCEAN())) ++army.ports;
			for (int n = 0; n < city->getOrderQueueLength(); ++n)
			{
				const OrderData* item = city->getOrderFromQueue(n);
				if (item && item->eOrderType == ORDER_TRAIN && city->canContinueProduction(*item))
					army.Add((UnitTypes)item->iData1);
			}
		}
		return army;
	}


	// Mobilized Tiandao workshops share the land battery budget. Each city's
	// own surviving output and valid orders determine its signature quota.
	bool DaoDoctrine(CvPlayer* owner)
	{
		const int civ = GC.getInfoTypeForString("CIVILIZATION_TIANDAOZHIGUO",true);
		return civ >= 0 && owner->getCivilizationType() == civ;
	}

	bool ProvinceSurge(CvPlayer* owner, int province)
	{
		return ProvinceArms(owner,province) && DaoDoctrine(owner) &&
			(owner->GetProvinceMobilization() || owner->GetProvinceWar(province) || ProvinceCampaign(owner,province));
	}

	struct WorkshopMix
	{
		int total, dao, ships;
		WorkshopMix() : total(0), dao(0), ships(0) {}
	};

	struct Muster
	{
		std::map<int,WorkshopMix> shops;
		int land, guns, pending;
		UnitTypes dao, ship;

		void Count(CvCity* city, UnitTypes type, bool queued)
		{
			const CvUnitEntry* info = GC.getUnitInfo(type);
			if (!info || (info->GetDomainType() != DOMAIN_LAND && info->GetDomainType() != DOMAIN_SEA) ||
				(info->GetCombat() <= 0 && info->GetRangedCombat() <= 0) || info->IsSuicide() || info->IsFound() ||
				info->GetDefaultUnitAIType() == UNITAI_EXPLORE || info->GetDefaultUnitAIType() == UNITAI_EXPLORE_SEA) return;
			if (city)
			{
				WorkshopMix& mix = shops[city->GetID()];
				++mix.total;
				if (type == dao) ++mix.dao;
				if (type == ship) ++mix.ships;
			}
			if (info->GetDomainType() != DOMAIN_LAND) return;
			++land;
			if (ProvinceGun(info))
			{
				if (queued) ++pending;
				else ++guns;
			}
		}

		Muster() : land(0), guns(0), pending(0), dao(NO_UNIT), ship(NO_UNIT) {}

		void Read(CvPlayer* owner, int province, const FieldArmy& army)
		{
			dao = army.horse;
			ship = army.ship;
			int loop = 0;
			for (CvUnit* unit = owner->firstUnit(&loop); unit; unit = owner->nextUnit(&loop))
			{
				if (unit->IsDead() || unit->isDelayedDeath() || unit->GetProvinceLevy() >= 0) continue;
				CvCity* source = NULL;
#if defined(MOD_ROG_CORE)
				source = unit->getOriginCity();
#endif
				if (source && owner->GetCityProvince(source->GetID()) == province)
					Count(source,unit->getUnitType(),false);
				else if (unit->GetHomeProvince() == province)
					Count(NULL,unit->getUnitType(),false);
			}
			for (CvCity* city = owner->firstCity(&loop); city; city = owner->nextCity(&loop))
			{
				if (owner->GetCityProvince(city->GetID()) != province) continue;
				for (int n = 0; n < city->getOrderQueueLength(); ++n)
				{
					const OrderData* order = city->getOrderFromQueue(n);
					if (order && order->eOrderType == ORDER_TRAIN && city->canContinueProduction(*order))
						Count(city,(UnitTypes)order->iData1,true);
				}
			}
		}

		// Round to 15% of the projected land roster, with a hard 20% ceiling.
		int Needed(int projected) const
		{
			const int goal = std::min(projected / 5, (projected * 15 + 50) / 100);
			return std::max(0,goal - guns - pending);
		}

		UnitTypes Signature(CvCity* city, const FieldArmy& army)
		{
			const bool port = city->isCoastal(GC.getMIN_WATER_SIZE_FOR_OCEAN());
			const WorkshopMix& mix = shops[city->GetID()];
			const int line = army.units[LINE], riders = army.units[RIDER];
			const int fleet = army.units[FLEET];
			// A port can replace a lost flagship, but cannot starve the land screen.
			const bool wantShip = port && ship != NO_UNIT && mix.ships * 2 <= mix.total &&
				fleet < 2 * army.ports && (fleet == 0 || line >= army.ports);
			if (wantShip && fleet == 0 && city->canTrain(ship)) return ship;
			if (line < army.units[BATTERY] || line < riders) return NO_UNIT;
			if (dao != NO_UNIT && mix.dao * 2 <= mix.total && army.dao * 3 <= line + riders &&
				city->canTrain(dao)) return dao;
			return wantShip && city->canTrain(ship) ? ship : NO_UNIT;
		}
	};

	UnitTypes ProvinceBattery(CvPlayer* owner, CvCity* city)
	{
		UnitTypes best = NO_UNIT;
		int high = -1;
		for (int i = 0; i < GC.getNumUnitClassInfos(); ++i)
		{
			const UnitTypes type = owner->GetCivUnit((UnitClassTypes)i);
			if (type == NO_UNIT) continue;
			CvUnitEntry* info = GC.getUnitInfo(type);
			if (!ProvinceGun(info) || !city->canTrain(type)) continue;
			const int turns = city->getProductionTurnsLeft(type,0);
			if (turns <= 0 || turns == INT_MAX) continue;
			const int score = (info->GetRangedCombat() + 10 * info->GetRange()) * 100 / (turns + 4);
			if (score > high) { high = score; best = type; }
		}
		return best;
	}

	// Resource requirements distinguish heavy equipment from common manpower.
	// canTrain is authoritative for stocks, local infrastructure and class caps.
	// Account for queued units before assigning another workshop.
	int DaoDemand(FieldRole role, const int* n)
	{
		const int line = n[LINE], front = line + n[RIDER];
		if (!line || line < n[BATTERY] || line * 2 < front)
			return role == LINE ? 4 : (role == RIDER ? 1 : 0);
		if (front >= 2 && n[RIDER] * 3 < front)
			return role == RIDER ? 4 : (role == LINE ? 1 : 0);
		if (front >= 3 && (n[MISSILE] + n[RAIDER]) * 3 < front)
		{
			if (role == MISSILE) return 3;
			if (role == RAIDER && front >= 6 && n[RAIDER] * 6 < front) return 3;
		}
		if (role == LINE || role == RIDER)
			return (role == LINE) == (line * 5 <= front * 3) ? 2 : 1;
		return 0;
	}

	UnitTypes ProvinceRecruit(CvPlayer* owner, CvCity* city, const FieldArmy& army, bool naval, bool reserveIron = false)
	{
		const int* count = army.units;
		const int melee = count[LINE] + count[RIDER];
		const bool doctrine = !naval && army.horse != NO_UNIT && DaoDoctrine(owner);
		const int horse = doctrine ? GC.getInfoTypeForString("RESOURCE_HORSE",true) : -1;
		const int iron = doctrine ? GC.getInfoTypeForString("RESOURCE_IRON",true) : -1;
		const int infantry = doctrine ? GC.getInfoTypeForString("UNITCOMBAT_MELEE",true) : -1;
		int bestDemand = -1;
		const int manpower = GC.getInfoTypeForString("RESOURCE_MANPOWER",true);
		UnitTypes best = NO_UNIT;
		int high = INT_MIN;
		for (int i = 0; i < GC.getNumUnitClassInfos(); ++i)
		{
			const UnitTypes type = owner->GetCivUnit((UnitClassTypes)i);
			if (type == NO_UNIT) continue;
			CvUnitEntry* info = GC.getUnitInfo(type);
			if (!info || info->GetDomainType() != (naval ? DOMAIN_SEA : DOMAIN_LAND) ||
				info->GetCombat() <= 0 || info->IsSuicide() || info->IsFound() ||
				info->GetDefaultUnitAIType() == UNITAI_EXPLORE || info->GetDefaultUnitAIType() == UNITAI_EXPLORE_SEA ||
				ProvinceGun(info) || !city->canTrain(type)) continue;
			// Reserve mounts for Dao troops even in cities still building an armory.
			if (horse >= 0 && type != army.horse && info->GetResourceQuantityRequirement(horse) > 0) continue;
			const int steel = iron >= 0 ? info->GetResourceQuantityRequirement(iron) : 0;
			if (reserveIron && steel > 0 && owner->getNumResourceAvailable((ResourceTypes)iron) <= steel) continue;
			const FieldRole role = army.Role(*info);
			const int turns = city->getProductionTurnsLeft(type,0);
			if (turns <= 0 || turns == INT_MAX) continue;
			const bool heavy = steel > 0 && infantry >= 0 &&
				info->GetUnitCombatType() == infantry && info->GetRangedCombat() == 0;
			const int demand = doctrine ? DaoDemand(role,count) : 0;
			int equipment = 0;
			for (int r = 0; r < GC.getNumResourceInfos(); ++r)
				if (r != manpower && info->GetResourceQuantityRequirement(r) > 0) ++equipment;
			const int power = std::max(info->GetCombat(),info->GetRangedCombat());
			int score = power * (100 + 12 * std::min(2,equipment)) / 10 +
				15 * info->GetRange() + 5 * info->GetMoves() - 3 * std::min(60,turns);
			if (type == army.ship) score += 500;
			if (type == army.horse && army.dao * 3 <= melee) score += 350;
			// Build a screen that can take cities. Keep raiders a minority.
			if (role == LINE && count[LINE] * 3 < melee) score += 400;
			if (role == RIDER && count[RIDER] * 3 < melee) score += 400;
			if (role == RAIDER || role == MISSILE)
			{
				const bool need = role == RAIDER ? (melee >= 4 && count[RAIDER] * 6 < melee) :
					(melee >= 2 && count[MISSILE] * 4 < melee);
				if (need) score += 500;
				else score -= 2000;
			}
			if (heavy) score += 400;
			if (demand > bestDemand || (demand == bestDemand && score > high))
			{
				bestDemand = demand;
				high = score;
				best = type;
			}
		}
		return best;
	}

	// Avoid a permanent militia loop when the first armory is missing.
	// Use at most one idle, productive city and keep the other workshops free.
	void ProvinceArsenal(CvPlayer* owner, int province)
	{
		{
			// Look for an unlocked local unit that actually requires the workshop.
			const int cls = GC.getInfoTypeForString("BUILDINGCLASS_ARMORY",true);
			bool needed = false;
			for (int i = 0; i < GC.getNumUnitInfos() && !needed; ++i)
			{
				const UnitTypes type = (UnitTypes)i;
				CvUnitEntry* info = GC.getUnitInfo(type);
				if (!info || info->GetDomainType() != DOMAIN_LAND || info->GetCombat() <= 0) continue;
				for (int required : info->GetBuildingClassRequireds())
					if (required == cls && owner->canTrain(type)) { needed = true; break; }
			}
			if (!needed) return;
		}
		int loop = 0, best = INT_MAX;
		CvCity* workshop = NULL;
		BuildingTypes next = NO_BUILDING;
		for (CvCity* city = owner->firstCity(&loop); city; city = owner->nextCity(&loop))
		{
			if (owner->GetCityProvince(city->GetID()) != province || city->IsRazing() || city->IsResistance()) continue;
			const BuildingTypes armory = ProvinceBuilding(city,"BUILDING_ARMORY");
			const BuildingTypes barracks = ProvinceBuilding(city,"BUILDING_BARRACKS");
			if (armory == NO_BUILDING || barracks == NO_BUILDING) continue;
			if (city->GetNumBuildingClass((BuildingClassTypes)GC.getBuildingInfo(armory)->GetBuildingClassType()) > 0)
			{
				if (ProvinceSurge(owner,province)) continue;
				return;
			}
			for (int n = 0; n < city->getOrderQueueLength(); ++n)
			{
				const OrderData* order = city->getOrderFromQueue(n);
				if (order && order->eOrderType == ORDER_CONSTRUCT && (order->iData1 == armory ||
					order->iData1 == barracks) && city->canContinueProduction(*order)) return;
			}
			if (!owner->CanPlanProvinceCity(province,city) || city->getOrderQueueLength() ||
				city->getDamage() || city->foodDifferenceTimes100(false) < 0) continue;
			const BuildingTypes item = city->canConstruct(armory) ? armory : barracks;
			if (!city->canConstruct(item)) continue;
			const int turns = city->getProductionTurnsLeft(item,0);
			if (turns <= 0 || turns > 30) continue;
			const int rank = (item == armory ? 0 : 31) + turns;
			if (rank < best || (rank == best && workshop && city->GetID() < workshop->GetID()))
			{
				best = rank;
				workshop = city;
				next = item;
			}
		}
		if (workshop) workshop->pushOrder(ORDER_CONSTRUCT,next,-1,false,false,false);
	}

	int ProvinceDuty(const CvProvinceProductionAI::Council& state, int id)
	{
		for (size_t i = 0; i < state.cities.size(); ++i)
			if (state.cities[i].first == id) return state.cities[i].second;
		return 0;
	}
}

// All plans are ephemeral. An accepted queue order is the only reservation.
CvProvinceProductionAI::Council CvProvinceProductionAI::AssessCouncil(int province, bool production)
{
	Council state = {};
	state.gunCity = state.gunType = state.gunBuilding = -1;
	CvPlayer* owner = m_pPlayer;
	if (!owner || province < 0 || province >= owner->GetProvinceCount()) return state;
	const bool govern = owner->IsProvinceGovernanceEnabled();
	const bool siege = production && owner->IsProvinceSiegeEnabled();
	if (!govern && !siege) return state;
	int loop = 0;
	std::vector<CvCity*> cities;
	for (CvCity* city = owner->firstCity(&loop); city; city = owner->nextCity(&loop))
	{
		if (owner->GetCityProvince(city->GetID()) != province || city->IsRazing()) continue;
		cities.push_back(city);
		if (city->IsResistance()) ++state.occupied;
		else if (city->foodDifferenceTimes100(false) < 0) ++state.hungry;
		if (city->getDamage() > 0) ++state.damaged;
	}
	if (!production || cities.empty()) return state;

	const bool armed = siege && ProvinceArms(owner,province);
	const bool surge = armed && ProvinceSurge(owner,province);
	const bool war = owner->GetProvinceWar(province) || owner->GetProvinceMobilization() ||
		(armed && ProvinceCampaign(owner,province));
	const bool deficit = owner->calculateGoldRateTimes100() < 0;
	const int strategy = owner->GetNationalStrategy();
	const int garrison = owner->GetProvinceGarrisonCount(province, true, true) + CountTraining(owner, province, false);
	const int governor = owner->GetProvinceField(province, 2), inspector = owner->GetProvinceField(province, 6);
	const int marshal = owner->GetProvinceField(province, 10);
	const int lean = owner->GetProvinceField(province, 4);
	if (govern)
	{
		for (int i = 0; i < 3; ++i)
			if (!owner->GetProvinceField(province, 1 + 4*i)) ++state.vacancies;
		for (int i = 1; i <= 6; ++i)
		{
			const int ability = owner->GetOfficialField(i, 1);
			state.priorities[i] = owner->GetOfficialField(i, 4) < SuzerainProdDefine("SUZERAIN_OFFICIAL_LOW_SATISFACTION") ?
				ability / 2 : ability;
		}
		int x, y;
		const int peace = owner->GetProvinceLastEvent(province, CvPlayer::SuzerainReportType("SUZERAIN_REPORT_WAR_OFF", 2), x, y);
		const int now = GC.getGame().getGameTurn();
		if (!war && peace >= 0 && peace <= now)
			state.recovery = std::max(0, std::min(30, SuzerainProdDefine("SUZERAIN_PROVINCE_RECOVERY_TURNS")) - (now - peace));
	}

	// In a war, plan one battery nationwide for each three
	// existing assault troops. Do not count archers, embarked levies or
	// work in progress twice. Check every order, including manual queues.
	int escort = 0;
	if (siege && !surge)
	{
		for (CvUnit* unit = owner->firstUnit(&loop); unit; unit = owner->nextUnit(&loop))
		{
			if (unit->isDelayedDeath() || unit->IsDead() || unit->getDomainType() != DOMAIN_LAND ||
				unit->GetProvinceLevy() >= 0 || unit->isCargo()) continue;
			if (ProvinceGun(&unit->getUnitInfo())) ++state.guns;
			else if (!unit->isEmbarked() && unit->IsCombatUnit() && !unit->IsCanAttackRanged() && !unit->isNoCapture() && !unit->isOnlyDefensive()) ++escort;
		}
		for (CvCity* city = owner->firstCity(&loop); city; city = owner->nextCity(&loop))
			for (int n = 0; n < city->getOrderQueueLength(); ++n)
			{
				const OrderData* item = city->getOrderFromQueue(n);
				if (item && item->eOrderType == ORDER_TRAIN && ProvinceGun(GC.getUnitInfo((UnitTypes)item->iData1)) &&
					city->canContinueProduction(*item)) ++state.pendingGuns;
			}
		if (GET_TEAM(owner->getTeam()).getAtWarCount(true) > 0 || owner->GetProvinceMobilization())
			state.gunsNeeded = std::max(0, std::min(armed ? 12 : 4, escort / 3) - state.guns - state.pendingGuns);
	}

	const bool shortage = surge || garrison < ProvinceTrainingGoal(owner,province);
	const bool emergency = war && garrison < (int)cities.size() * 2;
	FieldArmy army = {};
	if (armed && ((govern && shortage) || surge)) army = ProvinceArmy(owner,province);
	if (surge)
	{
		Muster muster;
		muster.Read(owner,province,army);
		state.guns = muster.guns;
		state.pendingGuns = muster.pending;
		state.gunsNeeded = muster.Needed(muster.land + 1);
	}
	int bestGun = -1, bestCity = -1, bestGuard = -1;
	int prepCity = -1, prepTurns = 31;
	BuildingTypes prep = NO_BUILDING;
	const BuildingTypes barracks = state.gunsNeeded ? ProvinceBuilding(cities.front(), "BUILDING_BARRACKS") : NO_BUILDING;
	for (size_t i = 0; i < cities.size(); ++i)
	{
		CvCity* city = cities[i];
		const int id = city->GetID();
		if (!owner->CanPlanProvinceCity(province, city)) continue;
		const bool empty = !city->getOrderQueueLength();
		int duty = 0;
		if (govern)
		{
			if (city->foodDifferenceTimes100(false) < 0) duty = 1;
			else if (!war && (city->getDamage() > 0 || state.recovery > 0)) duty = 2;
			else if (war && city->getDamage() > 0) duty = 3;
			else
			{
				// Compare the real local base for each type of investment.
				const int pop = std::min(40, city->getPopulation());
				const int prod = std::min(50, city->getYieldRate(YIELD_PRODUCTION, false));
				const int gold = std::min(50, city->getYieldRate(YIELD_GOLD, false));
				int score[7] = {0, 0, 0, 0, 0, 0, 0};
				score[1] = city->foodDifferenceTimes100(false) < 100 ? 10 + inspector + state.priorities[5] + (lean == 1 ? 6 : 0) : 0;
				score[2] = prod + state.priorities[6] + (strategy == 0 ? 10 : 0);
				score[3] = (war ? 20 : 0) + (owner->GetProvinceBorder(province) ? 5 : 0) +
					(strategy == 1 ? 20 : 0) + marshal + state.priorities[4] + (owner->GetProvinceField(province, 12) == 3 ? 4 : 0);
				score[4] = gold + governor + state.priorities[2] + (lean == 2 ? 5 : 0) + (deficit ? 16 : 0) + (strategy == 2 ? 22 : 0);
				score[5] = 2 * pop + state.priorities[3] + (strategy == 3 ? 24 : 0);
				score[6] = 2 * pop + std::min(30, city->getYieldRate(YIELD_SCIENCE, false)) + state.priorities[3] + (strategy == 4 ? 26 : 0);
				for (int n = 1; n <= 6; ++n) if (score[n] > score[duty]) duty = n;
			}
			state.cities.push_back(std::make_pair(id,duty));
		}
		if (!empty || duty == 1 || (siege && city->foodDifferenceTimes100(false) < 0)) continue;
		const int strength = city->getYieldRate(YIELD_PRODUCTION, false);
		if (govern && shortage && (war || (!state.recovery && !city->getDamage())) &&
			(strength > bestGuard || (strength == bestGuard && id < bestCity)) &&
			(armed ? ProvinceRecruit(owner,city,army,false) : SelectBestMilitaryUnit(city,!war)) != NO_UNIT)
		{
			bestGuard = strength;
			bestCity = id;
		}
		if (!state.gunsNeeded || (!surge && (emergency || garrison < (int)cities.size())) || state.recovery > 0 || city->getDamage() > 0) continue;
		for (int u = 0; u < GC.getNumUnitInfos(); ++u)
		{
			const UnitTypes type = (UnitTypes)u;
			CvUnitEntry* info = GC.getUnitInfo(type);
			if (!ProvinceGun(info) || owner->GetCivUnit((UnitClassTypes)info->GetUnitClassType()) != type) continue;
			if (!city->canTrain(type))
			{
				// A national technology or resource shortage is not a reason
				// to build more armories. Check the actual unit requirements.
				if (bestGun >= 0 || (shortage && !armed) || !owner->canTrain(type)) continue;
				for (int required : info->GetBuildingClassRequireds())
				{
					const BuildingClassTypes cls = (BuildingClassTypes)required;
					if (city->GetNumBuildingClass(cls) > 0) continue;
					BuildingTypes next = owner->GetCivBuilding(cls);
					if (next == NO_BUILDING) continue;
					if (!city->canConstruct(next))
					{
						if (barracks == NO_BUILDING || !city->canConstruct(barracks)) continue;
						next = barracks;
					}
					const int turns = city->getProductionTurnsLeft(next, 0);
					if (turns > 0 && (turns < prepTurns || (turns == prepTurns && id < prepCity)))
					{
						prepTurns = turns;
						prep = next;
						prepCity = id;
					}
				}
				continue;
			}
			const int turns = city->getProductionTurnsLeft(type, 0);
			if (turns <= 0 || turns > 30) continue;
			const int value = (info->GetRangedCombat() + 10 * info->GetRange()) * 100 / (turns + 4);
			if (value > bestGun || (value == bestGun && id < state.gunCity))
			{
				bestGun = value;
				state.gunCity = id;
				state.gunType = u;
			}
		}
	}
	// Prefer an immediately trainable gun. Limit new infrastructure to
	// one project per province, including existing manual build queues.
	if (bestGun < 0 && prep != NO_BUILDING)
	{
		bool busy = false;
		for (CvCity* city : cities)
			for (int n = 0; n < city->getOrderQueueLength(); ++n)
			{
				const OrderData* item = city->getOrderFromQueue(n);
				if (item && item->eOrderType == ORDER_CONSTRUCT && (item->iData1 == prep ||
					item->iData1 == barracks) && city->canContinueProduction(*item)) busy = true;
			}
		if (!busy)
		{
			state.gunCity = prepCity;
			state.gunBuilding = prep;
		}
	}
	if (govern)
		for (size_t n = 0; n < state.cities.size(); ++n)
		{
			if (state.cities[n].first == state.gunCity) state.cities[n].second = 7;
			else if (state.cities[n].first == bestCity) state.cities[n].second = 8;
		}
	return state;
}

#if defined(MOD_GLOBAL_SUZERAIN)
namespace
{
	bool WarTradePartner(CvPlayer& owner, CvPlayer& seller)
	{
		CvTeam& team = GET_TEAM(owner.getTeam());
		return seller.isAlive() && !seller.isBarbarian() && seller.getTeam() != owner.getTeam() &&
			team.isHasMet(seller.getTeam()) && !team.isAtWar(seller.getTeam()) &&
			owner.IsAllowedToTradeWith(seller.GetID()) && !owner.IsTradeBlockedWith(seller.GetID()) &&
			seller.IsAllowedToTradeWith(owner.GetID()) && !seller.IsTradeBlockedWith(owner.GetID());
	}

	// Test a real deal against the seller's human-offer rules. No scratch deal,
	// lump sum, concessions, or replacement of a pending negotiation.
	bool ArmsOffer(CvPlayer& buyer, CvPlayer& seller, ResourceTypes item, int count, int gpt, bool sign)
	{
		const int turns = GC.getGame().GetDealDuration();
		CvDeal deal(buyer.GetID(),seller.GetID());
		if (turns <= 0 || !deal.IsPossibleToTradeItem(seller.GetID(),buyer.GetID(),TRADE_ITEM_RESOURCES,item,count) ||
			!deal.IsPossibleToTradeItem(buyer.GetID(),seller.GetID(),TRADE_ITEM_GOLD_PER_TURN,gpt,turns)) return false;
		deal.AddResourceTrade(seller.GetID(),item,count,turns);
		if (deal.GetNumItems() != 1) return false;
		deal.AddGoldPerTurnTrade(buyer.GetID(),gpt,turns);
		if (deal.GetNumItems() != 2) return false;
		int value = 0, give = 0, take = 0, over = 0, under = 0;
		bool mismatch = false;
		if (!seller.GetDealAI()->IsDealWithHumanAcceptable(&deal,buyer.GetID(),
			value,give,take,over,under,mismatch)) return false;
		return !sign || GC.getGame().GetGameDeals()->FinalizeDeal(deal,true);
	}

	void ImportArms(CvPlayer& buyer, ResourceTypes item, int cap, int budget)
	{
		if (item == NO_RESOURCE || budget < 1) return;
		const int available = buyer.getNumResourceAvailable(item);
		const int need = std::min(cap - buyer.getResourceImport(item),std::min(3,3 - available));
		if (need <= 0 || buyer.IsResourceEmbargoed(item)) return;
		// A negative balance already penalizes field units. Otherwise buy only
		// for equipment the civilization has unlocked and can put to use.
		if (available >= 0)
		{
			if (available >= 2) return;
			bool demand = false;
			for (int cls = 0; cls < GC.getNumUnitClassInfos() && !demand; ++cls)
			{
				const UnitTypes type = buyer.GetCivUnit((UnitClassTypes)cls);
				if (type == NO_UNIT) continue;
				CvUnitEntry* info = GC.getUnitInfo(type);
				if (!info || info->GetResourceQuantityRequirement(item) <= 0 || info->GetCombat() <= 0 ||
					(info->GetDomainType() != DOMAIN_LAND && info->GetDomainType() != DOMAIN_SEA) ||
					!buyer.canTrain(type,false,true)) continue;
				const int manpower = GC.getInfoTypeForString("RESOURCE_MANPOWER",true);
				if (manpower >= 0 && info->GetResourceQuantityRequirement(manpower) >
					buyer.getNumResourceAvailable((ResourceTypes)manpower)) continue;
				demand = true;
			}
			if (!demand) return;
		}
		CvTeam& team = GET_TEAM(buyer.getTeam());
		const TechTypes tech = (TechTypes)GC.getResourceInfo(item)->getTechCityTrade();
		if ((tech != NO_TECH && !team.GetTeamTechs()->HasTech(tech)) || team.IsResourceObsolete(item)) return;
		CvGameDeals* deals = GC.getGame().GetGameDeals();
		PlayerTypes best = NO_PLAYER;
		int units = 0, cost = 0;
		for (int i = 0; i < MAX_MAJOR_CIVS; ++i)
		{
			const PlayerTypes id = (PlayerTypes)i;
			CvPlayer& seller = GET_PLAYER(id);
			if (!seller.isAlive() || seller.isHuman() || !WarTradePartner(buyer,seller) ||
				seller.GetDiplomacyAI()->GetDealToRenew() || deals->ProposedDealExists(id,buyer.GetID()) ||
				deals->ProposedDealExists(buyer.GetID(),id)) continue;
			const int stock = seller.getNumResourceAvailable(item,false);
			for (int qty = std::min(need,stock); qty >= 1; --qty)
			{
				for (int price = 1; price <= std::min(qty * 4,budget); ++price)
				{
					if (units && (price * units > cost * qty || (price * units == cost * qty && qty <= units))) break;
					if (!ArmsOffer(buyer,seller,item,qty,price,false)) continue;
					best = id;
					units = qty;
					cost = price;
					break;
				}
			}
		}
		if (best != NO_PLAYER) ArmsOffer(buyer,GET_PLAYER(best),item,units,cost,true);
	}

	// CanCreateTradeRoute may return a cached result with no corresponding
	// last path. Rebuild the same path used by CreateTradeRoute before scoring.
	int WarRouteYield(CvPlayer& owner, CvCity* origin, CvCity* dest, DomainTypes domain)
	{
		CvPlayerTrade* trade = owner.GetTrade();
		if (!trade->CanCreateTradeRoute(origin,dest,domain,TRADE_CONNECTION_INTERNATIONAL,false)) return 0;
		TradeConnection route = {};
		route.m_iOriginX = origin->getX();
		route.m_iOriginY = origin->getY();
		route.m_iDestX = dest->getX();
		route.m_iDestY = dest->getY();
		route.m_eOriginOwner = owner.GetID();
		route.m_eDestOwner = dest->getOwner();
		route.m_eConnectionType = TRADE_CONNECTION_INTERNATIONAL;
		route.m_eDomain = domain;
		if (trade->CheckTradeConnectionWasPlundered(route)) return 0;
		CvAStar& finder = domain == DOMAIN_LAND ? GC.GetInternationalTradeRouteLandFinder() : GC.GetInternationalTradeRouteWaterFinder();
		if (!finder.GeneratePath(origin->getX(),origin->getY(),dest->getX(),dest->getY(),owner.GetID(),false) ||
			!finder.GetLastNode()) return 0;
		GC.getGame().GetGameTrade()->CopyPathIntoTradeConnection(finder.GetLastNode(),&route);
		int risk = 100;
		for (uint k = 0; k < route.m_aPlotList.size(); ++k)
		{
			const TradeConnectionPlot& pt = route.m_aPlotList[k];
			CvPlot* plot = GC.getMap().plot(pt.m_iX,pt.m_iY);
			if (!plot || plot->isVisibleEnemyUnit(owner.GetID())) return 0;
			const TeamTypes team = plot->getRevealedTeam(owner.getTeam(),false);
			if (team != NO_TEAM && GET_TEAM(owner.getTeam()).isAtWar(team)) return 0;
			risk += plot->isVisible(owner.getTeam()) ? 0 : 3;
			if (owner.GetPlotDanger(*plot) > 0) risk += 30;
		}
		const int gold = trade->GetTradeConnectionValueTimes100(route,YIELD_GOLD,true);
		const int weight = GET_PLAYER(route.m_eDestOwner).isMinorCiv() ? 100 : 110;
		return gold <= 0 ? 0 : gold * weight / risk;
	}

	CvCity* WarDestination(CvPlayer& owner, CvCity* origin, DomainTypes domain, int& score)
	{
		score = 0;
		CvCity* best = NULL;
		const int range = owner.GetTrade()->GetTradeRouteRange(domain,origin);
		for (int i = 0; i < MAX_CIV_PLAYERS; ++i)
		{
			CvPlayer& partner = GET_PLAYER((PlayerTypes)i);
			if (!WarTradePartner(owner,partner)) continue;
			int iter = 0;
			for (CvCity* city = partner.firstCity(&iter); city; city = partner.nextCity(&iter))
			{
				if (!city->plot()->isRevealed(owner.getTeam(),false) ||
					plotDistance(origin->getX(),origin->getY(),city->getX(),city->getY()) > 2 * range + 1) continue;
				const int gold = WarRouteYield(owner,origin,city,domain);
				if (gold > score) { score = gold; best = city; }
			}
		}
		return best;
	}

	bool WarWorkshop(CvPlayer& owner, CvCity* city)
	{
		if (!city || city->getOwner() != owner.GetID()) return false;
		const int province = owner.GetCityProvince(city->GetID());
		return province >= 0 && ProvinceArms(&owner,province) &&
			(owner.GetProvinceMobilization() || ProvinceCampaign(&owner,province) ||
				(DaoDoctrine(&owner) && owner.GetProvinceWar(province))) &&
			owner.CanPlanProvinceCity(province,city) && owner.GetProvinceQueueCount(province) == 0;
	}

	void LaunchWarRoutes(CvPlayer& owner)
	{
		std::vector<int> idle;
		int loop = 0;
		for (CvUnit* u = owner.firstUnit(&loop); u; u = owner.nextUnit(&loop))
			if (u->isTrade() && !u->isDelayedDeath() && !u->IsDead() && u->canMove() &&
				u->GetActivityType() == ACTIVITY_AWAKE && !u->GetLengthMissionQueue() && !u->IsAutomated() &&
				GC.getGame().GetGameTrade()->GetIndexFromUnitID(u->GetID(),owner.GetID()) < 0 &&
				u->plot() && WarWorkshop(owner,u->plot()->getPlotCity()))
				idle.push_back(u->GetID());
		// A launch replaces the original unit, invalidating live iterators.
		for (size_t n = 0; n < idle.size(); ++n)
		{
			CvUnit* unit = owner.getUnit(idle[n]);
			if (!unit || unit->isDelayedDeath() || !unit->plot()) continue;
			CvCity* city = unit->plot()->getPlotCity();
			if (!WarWorkshop(owner,city)) continue;
			int score = 0;
			CvCity* dest = WarDestination(owner,city,unit->getDomainType(),score);
			if (dest && unit->makeTradeRoute(dest->getX(),dest->getY(),TRADE_CONNECTION_INTERNATIONAL))
				unit->doDelayedDeath();
		}
	}
}

void CvProvinceProductionAI::PlanWarTrade(bool afterCities)
{
	CvPlayer& owner = *m_pPlayer;
	const int cap = std::min(24,SuzerainProdDefine("SUZERAIN_PROVINCE_ARMS_IMPORTS"));
	const bool routes = SuzerainProdDefine("SUZERAIN_PROVINCE_TRADE_ROUTES") > 0;
	if (!MOD_GLOBAL_SUZERAIN || !owner.isHuman() || (!routes && (afterCities || cap <= 0))) return;
	bool active = false, shortArmy = false;
	int loop = 0;
	for (CvCity* city = owner.firstCity(&loop); city; city = owner.nextCity(&loop))
	{
		if (!WarWorkshop(owner,city)) continue;
		active = true;
		if (ProvinceSurge(&owner,owner.GetCityProvince(city->GetID())) ||
			NeedGarrison(owner.GetCityProvince(city->GetID()),city)) { shortArmy = true; break; }
	}
	if (!active) return;
	// A newly finished caravan is awake now. Waiting until next turn would
	// let the end-turn player put it to sleep before the governor can act.
	if (routes) LaunchWarRoutes(owner);
	if (!afterCities)
	{
		if (cap > 0 && shortArmy && owner.GetCentralTreasury() && owner.GetCentralTreasury()->IsCoordinated() &&
			owner.GetTreasury()->GetGold() >= owner.GetCentralTreasury()->GetProtectedGold() &&
			!owner.GetDiplomacyAI()->GetDealToRenew())
		{
			const ResourceTypes horse = (ResourceTypes)GC.getInfoTypeForString("RESOURCE_HORSE",true);
			const ResourceTypes iron = (ResourceTypes)GC.getInfoTypeForString("RESOURCE_IRON",true);
			const int start = owner.GetTradableGoldRate();
			// Count gross payments. Income from unrelated contracts must not
			// conceal a prior import payment when applying the national ceiling.
			CvGameDeals* deals = GC.getGame().GetGameDeals();
			int budget = 12;
			const uint total = deals->GetNumCurrentDeals(owner.GetID());
			for (uint i = 0; i < total && budget > 0; ++i)
			{
				CvDeal* deal = deals->GetCurrentDeal(owner.GetID(),i);
				if (deal) budget -= std::max(0,deal->GetGoldPerTurnTrade(owner.GetID()));
			}
			budget = std::min(budget,start/2);
			// Repair an existing equipment penalty before accumulating reserves.
			const bool ironFirst = !DaoDoctrine(&owner) && horse != NO_RESOURCE && iron != NO_RESOURCE &&
				owner.getNumResourceAvailable(iron) < std::min(0,owner.getNumResourceAvailable(horse));
			ImportArms(owner,ironFirst ? iron : horse,cap,budget);
			ImportArms(owner,ironFirst ? horse : iron,cap,budget - std::max(0,start-owner.GetTradableGoldRate()));
		}
	}
	if (!routes || owner.GetTradableGoldRate() >= 12 || owner.GetTrade()->GetNumTradeRoutesRemaining(false) <= 0) return;
	// Reserve one free workshop nationwide per planning pass. Never replace an order or the
	// planned battery. A queued caravan already occupies a national route slot.
	const UnitTypes land = owner.GetSpecificUnitType("UNITCLASS_CARAVAN",true);
	const UnitTypes sea = owner.GetSpecificUnitType("UNITCLASS_CARGO_SHIP",true);
	CvCity* best = NULL;
	UnitTypes choice = NO_UNIT;
	int high = 0;
	std::map<int,int> guns;
	for (CvCity* city = owner.firstCity(&loop); city; city = owner.nextCity(&loop))
	{
		if (city->getOrderQueueLength() || !WarWorkshop(owner,city) || city->getDamage() ||
			city->foodDifferenceTimes100(false) < 0) continue;
		const int p = owner.GetCityProvince(city->GetID());
		// Protect the first wave in an exposed province. Deep deficits still
		// need an early trade route, provided the workshop itself is safe.
		if (owner.GetPlotDanger(*city->plot()) > 0) continue;
		if (owner.calculateGoldRateTimes100() > -1500 &&
			owner.GetProvinceGarrisonCount(p,true,true) + CountTraining(&owner,p,false) <
			owner.GetProvinceCityCount(p)) continue;
		for (int n = 0; n < 2; ++n)
		{
			const UnitTypes type = n ? sea : land;
			if (type == NO_UNIT || !city->canTrain(type)) continue;
			if (!guns.count(p))
			{
				const Council council = AssessCouncil(p);
				guns[p] = council.recovery || council.damaged ? -2 : council.gunCity;
			}
			if (guns[p] == -2 || guns[p] == city->GetID()) continue;
			int gold = 0;
			if (!WarDestination(owner,city,n ? DOMAIN_SEA : DOMAIN_LAND,gold)) continue;
			const int turns = city->getProductionTurnsLeft(type,0);
			if (turns <= 0 || turns == INT_MAX) continue;
			const int score = gold * 100 / turns;
			if (score > high) { high = score; best = city; choice = type; }
		}
	}
	if (best && best->canTrain(choice))
	{
		best->pushOrder(ORDER_TRAIN,choice,UNITAI_TRADE_UNIT,false,false,false);
		return;
	}

	// A large province can exhaust consumer goods before the first caravan.
	// Keep at most one economic project per province. Do not displace relief,
	// emergency defenses, the battery workshop, or orders already in progress.
	const int consumer = GC.getInfoTypeForString("RESOURCE_CONSUMER",true);
	if (consumer < 0 || land == NO_UNIT || !GC.getUnitInfo(land) ||
		owner.getNumResourceAvailable((ResourceTypes)consumer) >= GC.getUnitInfo(land)->GetResourceQuantityRequirement(consumer) ||
		owner.calculateGoldRateTimes100() >= 0) return;
	std::map<int,bool> busy;
	for (CvCity* city = owner.firstCity(&loop); city; city = owner.nextCity(&loop))
	{
		const BuildingTypes activeBuilding = city->getProductionBuilding();
		if (activeBuilding != NO_BUILDING && (activeBuilding == ProvinceBuilding(city,"BUILDING_MARKET") ||
			activeBuilding == ProvinceBuilding(city,"BUILDING_CARAVANSARY")))
			busy[owner.GetCityProvince(city->GetID())] = true;
	}
	BuildingTypes building = NO_BUILDING;
	for (CvCity* city = owner.firstCity(&loop); city; city = owner.nextCity(&loop))
	{
		if (city->getOrderQueueLength() || !WarWorkshop(owner,city) || city->getDamage() ||
			city->foodDifferenceTimes100(false) < 0 || owner.GetPlotDanger(*city->plot()) > 0) continue;
		const int p = owner.GetCityProvince(city->GetID());
		if (busy[p] || owner.GetProvinceGarrisonCount(p,true,true) < owner.GetProvinceCityCount(p)) continue;
		if (!guns.count(p))
		{
			const Council council = AssessCouncil(p);
			guns[p] = council.recovery || council.damaged ? -2 : council.gunCity;
		}
		if (guns[p] == -2 || guns[p] == city->GetID()) continue;
		const BuildingTypes market = ProvinceBuilding(city,"BUILDING_MARKET");
		const BuildingTypes inn = ProvinceBuilding(city,"BUILDING_CARAVANSARY");
		const BuildingTypes supply = market != NO_BUILDING && city->canConstruct(market) ? market : inn;
		if (supply == NO_BUILDING || !city->canConstruct(supply)) continue;
		int gold = 0;
		if (!WarDestination(owner,city,DOMAIN_LAND,gold)) continue;
		const int turns = city->getProductionTurnsLeft(supply,0);
		if (turns <= 0 || turns == INT_MAX) continue;
		const int score = gold * 100 / turns;
		if (score > high) { high = score; best = city; building = supply; }
	}
	if (best && building != NO_BUILDING && best->canConstruct(building))
		best->pushOrder(ORDER_CONSTRUCT,building,-1,false,false,false);
}
#endif

// Build the entire worker slate before the regular city AI can occupy a port
// or consume the last available slot. Only fresh governor orders may be bought.
void CvProvinceProductionAI::PlanProduction(int province, bool buy, bool refill)
{
	if (!m_pPlayer || !m_pPlayer->IsProvincePlanningEnabled()) return;
	const bool armed = ProvinceArms(m_pPlayer,province);
	const bool surge = armed && ProvinceSurge(m_pPlayer,province);
	const bool mobilized = surge || (armed && (m_pPlayer->GetProvinceMobilization() || ProvinceCampaign(m_pPlayer,province)));
	// Never let a second pass take a slot reserved for a player's provincial order.
	if (refill && (!mobilized || m_pPlayer->GetProvinceQueueCount(province) > 0)) return;
	std::vector<int> idle;
	int loop = 0;
	for (CvCity* city = m_pPlayer->firstCity(&loop); city; city = m_pPlayer->nextCity(&loop))
		if (!city->getOrderQueueLength() && m_pPlayer->CanPlanProvinceCity(province, city))
			idle.push_back(city->GetID());
	if (idle.empty()) return;
	std::sort(idle.begin(), idle.end());
	const bool front = mobilized || (armed && m_pPlayer->GetProvinceWar(province));
	const bool shortage = surge || (front && NeedGarrison(province,m_pPlayer->getCity(idle.front())));
	if (refill && !shortage) return;
	std::vector<int> recruits;
	// During mobilization the fastest workshop must remain available for
	// siege equipment. Allow one emergency repair crew only if none exists.
	if (!mobilized || !shortage) AssessWork(province, &recruits);
	else
	{
		const WorkPlan work = AssessWork(province, &recruits);
		if (!work.repairs || work.workers + work.pending > 0 || idle.size() < 2) recruits.clear();
		else if (!recruits.empty())
		{
			const Council battery = AssessCouncil(province);
			recruits.erase(std::remove(recruits.begin(),recruits.end(),battery.gunCity),recruits.end());
			if (recruits.size() > 1) recruits.resize(1);
		}
	}
	const UnitTypes worker = ProvinceWorker(m_pPlayer);
	for (size_t n = 0; n < recruits.size(); ++n)
	{
		CvCity* city = m_pPlayer->getCity(recruits[n]);
		if (city && city->GetID() == recruits[n] && !city->getOrderQueueLength() &&
			m_pPlayer->CanPlanProvinceCity(province, city) && worker != NO_UNIT && city->canTrain(worker))
			city->pushOrder(ORDER_TRAIN, worker, -1, false, false, false);
	}
	const Council council = AssessCouncil(province);
	FieldArmy army = {};
	if (armed) army = ProvinceArmy(m_pPlayer,province);
	Muster muster;
	if (surge) muster.Read(m_pPlayer,province,army);
	if (shortage && council.gunCity < 0 && !council.recovery && !council.damaged)
		ProvinceArsenal(m_pPlayer,province);
	const int screen = 2 * m_pPlayer->GetProvinceCityCount(province);
	const bool govern = m_pPlayer->IsProvinceGovernanceEnabled();
	const int threshold = SuzerainProdDefine("SUZERAIN_PROVINCE_BUY_TURNS");
	for (size_t n = 0; n < idle.size(); ++n)
	{
		CvCity* city = m_pPlayer->getCity(idle[n]);
		if (!city || city->GetID() != idle[n] || !m_pPlayer->CanPlanProvinceCity(province, city)) continue;
		if (city->getOrderQueueLength() && (city->getProductionUnit() != worker ||
			std::find(recruits.begin(), recruits.end(), idle[n]) == recruits.end())) continue;
		const int duty = ProvinceDuty(council, idle[n]);
		if (!surge && !city->getOrderQueueLength() && council.gunCity == idle[n] && council.gunType >= 0 &&
			city->canTrain((UnitTypes)council.gunType))
			city->pushOrder(ORDER_TRAIN, council.gunType, -1, false, false, false);
		if (!city->getOrderQueueLength() && council.gunCity == idle[n] && council.gunBuilding >= 0 &&
			city->canConstruct((BuildingTypes)council.gunBuilding))
			city->pushOrder(ORDER_CONSTRUCT, council.gunBuilding, -1, false, false, false);
		// Use free workshops concurrently, after urgent relief and the battery slot.
		if (surge && !city->getOrderQueueLength())
		{
			// The local defense floor is not a ceiling on wartime production.
			UnitTypes choice = muster.Signature(city,army);
			const bool battery = muster.Needed(muster.land + 1) > 0;
			if (choice == NO_UNIT && battery)
				choice = ProvinceBattery(m_pPlayer,city);
			if (choice == NO_UNIT)
				choice = ProvinceRecruit(m_pPlayer,city,army,false,battery);
			if (choice == NO_UNIT && city->isCoastal(GC.getMIN_WATER_SIZE_FOR_OCEAN()))
				choice = ProvinceRecruit(m_pPlayer,city,army,true);
			if (choice != NO_UNIT && city->canTrain(choice))
			{
				city->pushOrder(ORDER_TRAIN,choice,-1,false,false,false);
				if (city->getProductionUnit() == choice)
				{
					army.Add(choice);
					muster.Count(city,choice,true);
				}
			}
		}
		else if (armed && !city->getOrderQueueLength() && city->foodDifferenceTimes100(false) >= 0 &&
			!council.recovery && !city->getDamage() && (front || duty == 8))
		{
			const bool fleet = front && army.units[FLEET] < 2 * army.ports &&
				army.units[LINE] + army.units[RIDER] >= screen && city->isCoastal(GC.getMIN_WATER_SIZE_FOR_OCEAN());
			UnitTypes choice = fleet ? ProvinceRecruit(m_pPlayer,city,army,true) : NO_UNIT;
			if (choice == NO_UNIT && NeedGarrison(province,city))
				choice = ProvinceRecruit(m_pPlayer,city,army,false);
			if (choice != NO_UNIT)
			{
				city->pushOrder(ORDER_TRAIN, choice, -1, false, false, false);
				if (city->getProductionUnit() == choice) army.Add(choice);
			}
		}
		if (govern && !city->getOrderQueueLength())
		{
			const char* list = NULL;
			if (duty == 1) list = "SUZERAIN_PRODUCTION_RELIEF_BUILDINGS";
			if (duty == 2) list = "SUZERAIN_PRODUCTION_WORKS_BUILDINGS";
			if (duty == 3) list = "SUZERAIN_PRODUCTION_FORT_BUILDINGS";
			if (duty == 4) list = "SUZERAIN_PRODUCTION_ECONOMIC_BUILDINGS";
			if (duty == 5) list = "SUZERAIN_PRODUCTION_CULTURAL_BUILDINGS";
			if (duty == 6) list = "SUZERAIN_PRODUCTION_SCIENTIFIC_BUILDINGS";
			if (duty == 8 && NeedGarrison(province, city))
			{
				const UnitTypes guard = SelectBestMilitaryUnit(city, !IsProvinceAtWar(province));
				if (guard != NO_UNIT) city->pushOrder(ORDER_TRAIN, guard, -1, false, false, false);
			}
			if (list && (duty <= 3 || (!NeedBasicInfrastructure(city) && !NeedGarrison(province, city))))
				SuzerainTryQueueBuilding(city, list);
		}
		if (!city->getOrderQueueLength()) ChooseProduction(province, city);
		if (!buy || threshold <= 0 || m_pPlayer->GetProvinceAutonomy(province) != 2 ||
			!city->getOrderQueueLength() || city->getProductionTurnsLeft() < threshold) continue;
		int kind, target;
		const int cost = m_pPlayer->GetProvincePurchaseQuote(province, idle[n], kind, target);
		if (cost <= 0) continue;
		bool urgent = false;
		if (kind == 0)
		{
			CvBuildingEntry* info = GC.getBuildingInfo((BuildingTypes)target);
			urgent = info && (info->GetHappiness() > 0 || info->GetDefenseModifier() > 0);
		}
		else if (kind == 1)
		{
			CvUnitEntry* info = GC.getUnitInfo((UnitTypes)target);
			urgent = target == worker || (surge && info && (info->GetCombat() > 0 || info->GetRangedCombat() > 0)) ||
				(info && info->GetDomainType() == DOMAIN_LAND &&
				(info->GetCombat() > 0 || info->GetRangedCombat() > 0) &&
				m_pPlayer->GetProvinceGarrisonCount(province, true, true) + CountTraining(m_pPlayer, province, false) <=
				m_pPlayer->GetProvinceGarrisonTarget(province));
		}
		// Reserve a damaged or hungry province's cash for actual relief.
		// This restriction never applies to an explicit human approval.
		if (govern && (council.hungry || council.recovery || council.damaged))
		{
			if (kind == 0 && duty == 1 && city->foodDifferenceTimes100(false) < 0)
			{
				std::vector<std::string> food;
				SuzerainParseTypeList("SUZERAIN_PRODUCTION_RELIEF_BUILDINGS", food);
				for (size_t i = 0; i < food.size(); ++i)
					if (ProvinceBuilding(city, food[i]) == target) urgent = true;
			}
			if (kind == 1 && target != worker && !m_pPlayer->GetProvinceWar(province) &&
				!m_pPlayer->GetProvinceMobilization()) urgent = false;
		}
		if (urgent) m_pPlayer->CompleteProvincePurchase(province, idle[n], kind, target, cost);
	}
}

// Main entry point - choose what this city should produce
void CvProvinceProductionAI::ChooseProduction(int iProv, CvCity* pCity)
{
	if (m_pPlayer == NULL || pCity == NULL) return;
	if (!MOD_GLOBAL_SUZERAIN) return;

	int iNationalStrategy = m_pPlayer->GetNationalStrategy();
	bool bWar = IsProvinceAtWar(iProv);
	// Province post fields: 1 name, 2 ability, 3 character, 4 lean.
	int iGovernorAbility = m_pPlayer->GetProvinceField(iProv, 2);

	// Workload planning already allocated every worker slot.
	if (!m_pPlayer->IsProvincePlanningEnabled() && NeedWorkers(iProv, pCity))
	{
		UnitTypes eWorker = CvLaborPower::IsEnabled() ? m_pPlayer->GetLaborPower()->GetTrainingUnit() : (UnitTypes)GC.getInfoTypeForString("UNIT_WORKER");
		if (eWorker != NO_UNIT && pCity->canTrain(eWorker))
		{
			pCity->pushOrder(ORDER_TRAIN, eWorker, -1, false, false, false);
			return;
		}
	}

	// Need basic infrastructure?
	if (NeedBasicInfrastructure(pCity))
	{
		pCity->AI_chooseProduction(false);
		return;
	}

	// Military need takes priority in wartime or border provinces
	if (NeedGarrison(iProv, pCity))
	{
		bool bDefensive = !bWar; // In peace, train cheap garrison; in war, train strong units
		UnitTypes eBestUnit = SelectBestMilitaryUnit(pCity, bDefensive);
		if (eBestUnit != NO_UNIT)
		{
			pCity->pushOrder(ORDER_TRAIN, eBestUnit, -1, false, false, false);
			return;
		}
	}

	// Follow national strategy. Which list a strategy drives is configured in SQL.
	std::vector<std::pair<std::string, std::string> > vStrategyMap;
	SuzerainParsePairList("SUZERAIN_STRATEGY_LIST_MAP", vStrategyMap);

	char szStrategyIndex[16];
	sprintf_s(szStrategyIndex, "%d", iNationalStrategy);

	std::string sCategory;
	for (size_t i = 0; i < vStrategyMap.size(); i++)
	{
		if (vStrategyMap[i].first == szStrategyIndex)
		{
			sCategory = vStrategyMap[i].second;
			break;
		}
	}

	if (!sCategory.empty())
	{
		if (sCategory == "MILITARY")
		{
			const char* szMilitaryBuilding = GC.getDefineSTRING("SUZERAIN_PRODUCTION_MILITARY_BUILDING", false);
			if (szMilitaryBuilding != NULL && szMilitaryBuilding[0] != '\0')
			{
				BuildingTypes eMilitaryBuilding = ProvinceBuilding(pCity, szMilitaryBuilding);
				if (eMilitaryBuilding != NO_BUILDING && pCity->canConstruct(eMilitaryBuilding))
				{
					pCity->pushOrder(ORDER_CONSTRUCT, eMilitaryBuilding, -1, false, false, false);
					return;
				}
			}
		}
		else
		{
			const char* szListDefine = NULL;
			if (sCategory == "LONGTERM") szListDefine = "SUZERAIN_PRODUCTION_LONGTERM_BUILDINGS";
			else if (sCategory == "ECONOMIC") szListDefine = "SUZERAIN_PRODUCTION_ECONOMIC_BUILDINGS";
			else if (sCategory == "CULTURAL") szListDefine = "SUZERAIN_PRODUCTION_CULTURAL_BUILDINGS";
			else if (sCategory == "SCIENTIFIC") szListDefine = "SUZERAIN_PRODUCTION_SCIENTIFIC_BUILDINGS";

			if (szListDefine != NULL && SuzerainTryQueueBuilding(pCity, szListDefine))
				return;
		}
	}

	// Governor ability determines how far ahead the province plans
	int iHighAbility = SuzerainProdDefine("SUZERAIN_PRODUCTION_HIGH_ABILITY");
	int iLowAbility = SuzerainProdDefine("SUZERAIN_PRODUCTION_LOW_ABILITY");

	if (iHighAbility <= 0 || iLowAbility <= 0)
	{
		pCity->AI_chooseProduction(false); // tiers not configured
	}
	else if (iGovernorAbility >= iHighAbility)
	{
		ChooseLongTermBuilding(iProv, pCity);
	}
	else if (iGovernorAbility >= iLowAbility)
	{
		pCity->AI_chooseProduction(false);
	}
	else
	{
		ChooseQuickReturns(iProv, pCity);
	}
}

// Pending orders are the reservation ledger, including orders just issued by
// another city, player orders and queues restored from a save.
int CvProvinceProductionAI::CountTraining(CvPlayer* player, int province, bool workers)
{
	int pending = 0, loop = 0;
	for (CvCity* city = player->firstCity(&loop); city; city = player->nextCity(&loop))
	{
		if (player->GetCityProvince(city->GetID()) != province) continue;
		for (int i = 0; i < city->getOrderQueueLength(); ++i)
		{
			const OrderData* order = city->getOrderFromQueue(i);
			if (!order || order->eOrderType != ORDER_TRAIN || order->iData1 < 0 || order->iData1 >= GC.getNumUnitInfos()) continue;
			if (!city->canContinueProduction(*order)) continue;
			CvUnitEntry* unit = GC.getUnitInfo((UnitTypes)order->iData1);
			if (!unit || unit->GetDomainType() != DOMAIN_LAND) continue;
			if (workers ? unit->GetDefaultUnitAIType() == UNITAI_WORKER :
				(unit->GetCombat() > 0 || unit->GetRangedCombat() > 0)) ++pending;
		}
	}
	return pending;
}

// Helper: does province need more workers?
bool CvProvinceProductionAI::NeedWorkers(int iProv, CvCity* pCity)
{
	if (m_pPlayer == NULL) return false;
	if (CvLaborPower::IsEnabled())
		return SuzerainProdDefine("SUZERAIN_PROVINCE_WORKERS_PER_CITY") > 0 && m_pPlayer->GetLaborPower()->WantsTraining(pCity, false);

	int iWorkers = 0;
	int iLoop = 0;
	for (CvUnit* pUnit = m_pPlayer->firstUnit(&iLoop); pUnit != NULL; pUnit = m_pPlayer->nextUnit(&iLoop))
	{
		if (pUnit->IsDead() || pUnit->AI_getUnitAIType() != UNITAI_WORKER) continue;

		CvPlot* pUnitPlot = pUnit->plot();
		if (pUnitPlot == NULL) continue;
		CvCity* pNearest = m_pPlayer->findClosestCity(*pUnitPlot);
		if (pNearest != NULL && m_pPlayer->GetCityProvince(pNearest->GetID()) == iProv)
		{
			iWorkers++;
		}
	}

	int iPerCity = SuzerainProdDefine("SUZERAIN_PROVINCE_WORKERS_PER_CITY");
	if (iPerCity <= 0) return false; // worker target not configured

	int iCities = m_pPlayer->GetProvinceCityCount(iProv);
	int iTarget = iCities * iPerCity;

	return iWorkers + CountTraining(m_pPlayer, iProv, true) < iTarget;
}

// Helper: does province need more garrison units?
bool CvProvinceProductionAI::NeedGarrison(int iProv, CvCity* pCity)
{
	if (m_pPlayer == NULL) return false;

	int iCurrent = m_pPlayer->GetProvinceGarrisonCount(iProv, true, true) + CountTraining(m_pPlayer, iProv, false);
	return iCurrent < ProvinceTrainingGoal(m_pPlayer,iProv);
}

// Helper: is this a border province?
bool CvProvinceProductionAI::IsProvinceBorder(int iProv) const
{
	if (m_pPlayer == NULL) return false;

	int iRadius = SuzerainProdDefine("SUZERAIN_PRODUCTION_BORDER_RADIUS");
	if (iRadius <= 0) return false; // border scan not configured

	int iCityLoop = 0;
	for (CvCity* pCity = m_pPlayer->firstCity(&iCityLoop); pCity != NULL; pCity = m_pPlayer->nextCity(&iCityLoop))
	{
		if (m_pPlayer->GetCityProvince(pCity->GetID()) != iProv)
			continue;

		for (int iRange = 1; iRange <= iRadius; iRange++)
		{
			for (int dx = -iRange; dx <= iRange; dx++)
			{
				for (int dy = -iRange; dy <= iRange; dy++)
				{
					CvPlot* pPlot = GC.getMap().plot(pCity->getX() + dx, pCity->getY() + dy);
					if (pPlot == NULL) continue;

					if (pPlot->getOwner() != NO_PLAYER && pPlot->getOwner() != m_pPlayer->GetID())
					{
						return true;
					}
				}
			}
		}
	}

	return false;
}

// Helper: is province at war?
bool CvProvinceProductionAI::IsProvinceAtWar(int iProv) const
{
	if (m_pPlayer == NULL) return false;
	return m_pPlayer->GetProvinceMobilization() > 0
		|| m_pPlayer->GetProvinceWar(iProv) > 0;
}

// Helper: choose building for long-term development (high wisdom)
void CvProvinceProductionAI::ChooseLongTermBuilding(int iProv, CvCity* pCity)
{
	if (pCity == NULL) return;

	if (SuzerainTryQueueBuilding(pCity, "SUZERAIN_PRODUCTION_LONGTERM_BUILDINGS"))
		return;

	pCity->AI_chooseProduction(false);
}

// Helper: choose quick-return production (low wisdom)
void CvProvinceProductionAI::ChooseQuickReturns(int iProv, CvCity* pCity)
{
	if (pCity == NULL) return;

	if (SuzerainTryQueueBuilding(pCity, "SUZERAIN_PRODUCTION_QUICK_BUILDINGS"))
		return;

	const char* szFallbackUnit = GC.getDefineSTRING("SUZERAIN_PRODUCTION_QUICK_UNIT_FALLBACK", false);
	if (szFallbackUnit != NULL && szFallbackUnit[0] != '\0')
	{
		UnitTypes eUnit = (UnitTypes)GC.getInfoTypeForString(szFallbackUnit);
		if (eUnit != NO_UNIT && pCity->canTrain(eUnit))
		{
			pCity->pushOrder(ORDER_TRAIN, eUnit, -1, false, false, false);
			return;
		}
	}

	pCity->AI_chooseProduction(false);
}

// Helper: select best military unit for current tech level
UnitTypes CvProvinceProductionAI::SelectBestMilitaryUnit(CvCity* pCity, bool bDefensive)
{
	if (pCity == NULL) return NO_UNIT;
	const int province = m_pPlayer->GetCityProvince(pCity->GetID());
	if (province >= 0 && ProvinceArms(m_pPlayer,province))
		return ProvinceRecruit(m_pPlayer,pCity,ProvinceArmy(m_pPlayer,province),false);

	std::vector<std::string> vUnits;
	SuzerainParseTypeList(bDefensive
		? "SUZERAIN_PRODUCTION_DEFENSIVE_UNITS"
		: "SUZERAIN_PRODUCTION_OFFENSIVE_UNITS", vUnits);

	for (size_t i = 0; i < vUnits.size(); i++)
	{
		UnitTypes eUnit = (UnitTypes)GC.getInfoTypeForString(vUnits[i].c_str());
		if (eUnit != NO_UNIT && pCity->canTrain(eUnit))
		{
			return eUnit;
		}
	}

	return NO_UNIT;
}

// Helper: select best economic building
BuildingTypes CvProvinceProductionAI::SelectEconomicBuilding(CvCity* pCity)
{
	if (pCity == NULL) return NO_BUILDING;

	std::vector<std::string> vBuildings;
	SuzerainParseTypeList("SUZERAIN_PRODUCTION_ECONOMIC_BUILDINGS", vBuildings);

	for (size_t i = 0; i < vBuildings.size(); i++)
	{
		BuildingTypes eBuilding = ProvinceBuilding(pCity, vBuildings[i]);
		if (eBuilding != NO_BUILDING && pCity->canConstruct(eBuilding))
		{
			return eBuilding;
		}
	}

	return NO_BUILDING;
}

// Helper: does city need basic infrastructure?
bool CvProvinceProductionAI::NeedBasicInfrastructure(CvCity* pCity)
{
	if (pCity == NULL) return false;

	std::vector<std::string> vBuildings;
	SuzerainParseTypeList("SUZERAIN_PRODUCTION_BASIC_BUILDINGS", vBuildings);

	for (size_t i = 0; i < vBuildings.size(); i++)
	{
		BuildingTypes eBuilding = ProvinceBuilding(pCity, vBuildings[i]);
		if (eBuilding == NO_BUILDING) continue;
		if (!pCity->GetCityBuildings()->GetNumBuilding(eBuilding) && pCity->canConstruct(eBuilding))
		{
			return true;
		}
	}

	return false;
}
