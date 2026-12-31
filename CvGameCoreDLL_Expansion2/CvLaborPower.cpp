#include "CvGameCoreDLLPCH.h"
#include "CvGameCoreUtils.h"
#include "CvLaborPower.h"
#include "CvPreGame.h"
#include "CvRandom.h"
#include "CvPlayer.h"
#include "CvPlayerAI.h"
#include "CvTeam.h"
#include "CvCity.h"
#include "CvCityCitizens.h"
#include "CvUnit.h"
#include "CvPlot.h"
#include "CvMap.h"
#include "CvAStar.h"
#include "CvInfos.h"
#include "CvInfosSerializationHelper.h"
#include "CvImprovementClasses.h"
#include "CvBuilderTaskingAI.h"
#include "CvMinorCivAI.h"
#include "CvMilitaryAI.h"
#include "CvPolicyClasses.h"
#include "CvBuildingClasses.h"
#include "CvTechClasses.h"
#include "CvTraitClasses.h"
#include "CvTreasury.h"
#include <algorithm>
#include <stdexcept>

// include after all other headers
#include "LintFree.h"

namespace
{
// What one worker unit can build, from Unit_Builds
struct WorkerBuilds
{
	std::vector<bool> abBuild;
	std::vector< std::vector<BuildTypes> > aaResourceBuilds;	// builds that connect a resource, for every civilization
	BuildTypes eRepair, eFallout;		// the first that repairs, and the first that clears NUKE_FEATURE and builds nothing
};

// Data that is the same for all players, looked up once per game
struct Tables
{
	UnitClassTypes eWorkerClass;
	UnitTypes eDefaultWorker;
	std::map<UnitTypes, WorkerBuilds> kWorkers;		// every unit of the class: a civilization can have its own
};
// A positive SP priority opts a normal worker action in. Cache in SQL order,
// never by the order of an unordered container or by UI recommendation score.
struct UniqueBuild
{
	BuildTypes eBuild;
	uint uiTypeHash;
	int iAIChance;
	bool bCreatesResource;

	bool PassesAIChance(int iPlot) const
	{
		if(iAIChance <= 0 || iAIChance >= 100)
			return iAIChance >= 100;

		// Both setup seeds are saved and shared at network initialization.
		// CvGame::randCore also mixes in the turn, so use CvSeeder directly.
		// No mutable RNG, player, query order or database row number in this roll.
		const CvSeeder seed = CvSeeder(CvPreGame::mapRandomSeed()).mix(CvPreGame::syncRandomSeed()).mix(iPlot).mixRaw(uiTypeHash);
		return hash32(seed.value) % 100u < (uint)iAIChance;
	}
};
typedef std::map<CivilizationTypes, std::vector<UniqueBuild> > UniqueBuilds;
UniqueBuilds s_uniqueBuilds;
Tables s_kTables;
bool s_bTables = false;

// A row of LaborPower_TerrainBuilds, in the order of the choice
struct TerrainBuild
{
	BuildTypes eBuild;
	FeatureTypes eFeature;		// NO_FEATURE: a tile whose feature has no row
	TerrainTypes eTerrain;
	int iHills;					// 1, 0 or -1 for both
	bool bOnlyMinorCivs;
	bool bClears;				// the build removes its feature: only for laborers without other work
};
std::vector<TerrainBuild> s_aTerrainBuilds;
std::set<FeatureTypes> s_kKeptFeatures;		// with a row of their own. Nothing else clears them, except to connect a resource

// A row of LaborPower_Bonuses. One of the four sources is set
struct Bonus
{
	TechTypes eTech;
	PolicyTypes ePolicy;
	BuildingTypes eBuilding;
	TraitTypes eTrait;
	BuildTypes eBuild;		// only for this build, or NO_BUILD for all
	int iValue;
};
std::vector<Bonus> s_aaBonuses[CvLaborPower::NUM_BONUS_KINDS];
const char* const s_aszBonusKinds[CvLaborPower::NUM_BONUS_KINDS] = {"SPEED", "NEW_CITY_SPEED", "AT_SEA", "CAP", "TRAINING_COST", "NEED_UNOWNED", "NEED_ENEMY", "TRANSFER_TURNS", "ENEMY_LAND_PER_UNIT", "TRAVEL_TURNS", "ADOPTION_GIFT", "NEW_CITY_GIFT", "REFILL_INTERVAL"};

int s_iWorkPercent = 100;

// How often the player has the source of a row. bBlocked: a policy counts also while its branch is blocked
int CountSource(const CvPlayer* pPlayer, const Bonus& b, bool bBlocked)
{
	if(b.eTech != NO_TECH)
		return GET_TEAM(pPlayer->getTeam()).GetTeamTechs()->HasTech(b.eTech) ? 1 : 0;
	if(b.ePolicy != NO_POLICY)
		return pPlayer->HasPolicy(b.ePolicy) && (bBlocked || !pPlayer->GetPlayerPolicies()->IsPolicyBlocked(b.ePolicy)) ? 1 : 0;
	if(b.eBuilding != NO_BUILDING)
		return pPlayer->countNumBuildings(b.eBuilding);
	return pPlayer->getLeaderType() != NO_LEADER && pPlayer->GetPlayerTraits()->HasTrait(b.eTrait) ? 1 : 0;
}

// A row of a Labor Power table that cannot work is left out. The query starts with the three values that name it in the log
void LeaveOut(const char* szTable, Database::Results& kRow, const char* szWhy)
{
	CUSTOMLOG("%s: row left out: %s, %s, %s: %s", szTable, kRow.GetText(0), kRow.GetText(1), kRow.GetText(2), szWhy);
}

// What a game without Labor Power saves
const int s_aiEmptyRecord[10] = {0, 0, 0, 0, 0, 0, 0, 1, 0, 1};

// Both the estimator and actual work give one extra share to the entire
// tile, only on the first productive turn. An outside crew works as one.
int WorkThisTurn(int iRate, int iPeople, int iNeed, bool bNew)
{
	if(iRate <= 0 || iPeople < iNeed)
		return 0;
	return iRate * ((iNeed > 1 ? 1 : iPeople) + (bNew ? 1 : 0));
}

void ReadWorkerBuilds(UnitTypes eUnit, WorkerBuilds& w)
{
	w.abBuild.assign(GC.getNumBuildInfos(), false);
	w.aaResourceBuilds.resize(GC.getNumResourceInfos());
	w.eRepair = w.eFallout = NO_BUILD;
	const FeatureTypes eFallout = (FeatureTypes)GC.getNUKE_FEATURE();
	CvUnitEntry* pkWorker = GC.getUnitInfo(eUnit);
	for(int i = 0; pkWorker != NULL && i < GC.getNumBuildInfos(); i++)
	{
		CvBuildInfo* pkBuild = GC.getBuildInfo((BuildTypes)i);
		if(pkBuild == NULL || !pkWorker->GetBuilds(i))
			continue;
		w.abBuild[i] = true;
		if(w.eRepair == NO_BUILD && pkBuild->isRepair())
			w.eRepair = (BuildTypes)i;
		if(w.eFallout == NO_BUILD && eFallout != NO_FEATURE && pkBuild->isFeatureRemove(eFallout) && pkBuild->getImprovement() == NO_IMPROVEMENT && pkBuild->getRoute() == NO_ROUTE)
			w.eFallout = (BuildTypes)i;
		CvImprovementEntry* pkImprovement = pkBuild->getImprovement() == NO_IMPROVEMENT ? NULL : GC.getImprovementInfo((ImprovementTypes)pkBuild->getImprovement());
		for(int iR = 0; pkImprovement != NULL && !pkImprovement->IsSpecificCivRequired() && iR < GC.getNumResourceInfos(); iR++)
		{
			if(pkImprovement->IsImprovementResourceTrade(iR))
				w.aaResourceBuilds[iR].push_back((BuildTypes)i);
		}
	}
}

const Tables& GetTables()
{
	if(s_bTables)
		return s_kTables;

	Tables& t = s_kTables;
	t = Tables();
	t.eWorkerClass = (UnitClassTypes)GC.getInfoTypeForString("UNITCLASS_WORKER", true);

	CvUnitClassInfo* pkClass = t.eWorkerClass == NO_UNITCLASS ? NULL : GC.getUnitClassInfo(t.eWorkerClass);
	t.eDefaultWorker = pkClass ? (UnitTypes)pkClass->getDefaultUnitIndex() : NO_UNIT;
	ReadWorkerBuilds(t.eDefaultWorker, t.kWorkers[t.eDefaultWorker]);
	for(int i = 0; pkClass != NULL && i < GC.getNumUnitInfos(); i++)
	{
		CvUnitEntry* pkUnit = GC.getUnitInfo((UnitTypes)i);
		if(pkUnit != NULL && pkUnit->GetUnitClassType() == t.eWorkerClass && i != t.eDefaultWorker)
			ReadWorkerBuilds((UnitTypes)i, t.kWorkers[(UnitTypes)i]);
	}
	s_bTables = true;
	return t;
}

const WorkerBuilds& GetWorkerBuilds(UnitTypes eUnit)
{
	const Tables& t = GetTables();
	const std::map<UnitTypes, WorkerBuilds>::const_iterator it = t.kWorkers.find(eUnit);
	return it != t.kWorkers.end() ? it->second : t.kWorkers.find(t.eDefaultWorker)->second;
}

int Now()
{
	return GC.getGame().getGameTurn();
}

CvPlot* PlotOf(int iPlot)
{
	return GC.getMap().plotByIndex(iPlot);
}

bool IsClosed(int iStep)		// steps that the player ordered
{
	return iStep == CvLaborPower::STEP_ORDER || iStep == CvLaborPower::STEP_URGENT_ROAD || iStep == CvLaborPower::STEP_ROAD;
}

bool IsLinked(CvCity* pCity)
{
	return pCity->isCapital() || pCity->IsRouteToCapitalConnected();
}

// What the estimate for a road asks of one city
struct RoadShare
{
	int iWork;		// percent of a turn, if all laborers of the city work on it
	int iLongest;	// turns for one tile
	int iTravel;
};

}

//	--------------------------------------------------------------------------------
bool CvLaborPower::Job::operator<(const Job& other) const
{
	if(iStep != other.iStep) return iStep < other.iStep;
	if(bRepair != other.bRepair) return bRepair;
	if(bStarted != other.bStarted) return bStarted;
	if(iLeft != other.iLeft) return iLeft < other.iLeft;
	return iPlot < other.iPlot;
}

// Those without an order first, then the last order of the list. Nearest first, then the least important work
bool CvLaborPower::Candidate::operator<(const Candidate& other) const
{
	if((iPlace < 0) != (other.iPlace < 0)) return iPlace < 0;
	if(iPlace != other.iPlace) return iPlace > other.iPlace;
	if(iTurns != other.iTurns) return iTurns < other.iTurns;
	if(iStep != other.iStep) return iStep > other.iStep;
	return iLaborer < other.iLaborer;
}

bool CvLaborPower::QueueItem::operator<(const QueueItem& other) const
{
	if(bLater != other.bLater) return other.bLater;
	if(iRank != other.iRank) return iRank < other.iRank;
	if(bRoad != other.bRoad) return other.bRoad;
	return iIndex < other.iIndex;
}

bool CvLaborPower::RoadTile::operator<(const RoadTile& other) const
{
	if(iValue != other.iValue) return iValue > other.iValue;
	if(iRank != other.iRank) return iRank < other.iRank;
	return iPlot < other.iPlot;
}

//	--------------------------------------------------------------------------------
CvLaborPower::CvLaborPower() : m_pPlayer(NULL), m_iNextRoad(1), m_bCapitalBonus(false)
{
}

void CvLaborPower::Init(CvPlayer* pPlayer)
{
	m_pPlayer = pPlayer;
	Reset();
	ResetTables();
}

void CvLaborPower::Reset()
{
	m_aLaborers.clear();
	m_kSites.clear();
	m_aOrders.clear();
	m_aRoads.clear();
	m_kLeftAlone.clear();
	m_aTransfers.clear();
	m_iNextRoad = 1;
	m_bCapitalBonus = false;
}

void CvLaborPower::ResetTables()
{
	s_bTables = false;
}

bool CvLaborPower::IsEnabled()
{
	static const GameOptionTypes eOption = (GameOptionTypes)FString::Hash("GAMEOPTION_SP_CITY_CREWS");
	return GC.getGame().isOption(eOption);
}

bool CvLaborPower::IsLaborPowerBuild(BuildTypes eBuild) const
{
	const std::vector<bool>& abBuilds = GetWorkerBuilds(GetWorkerUnit()).abBuild;
	return eBuild >= 0 && eBuild < (int)abBuilds.size() && abBuilds[eBuild];
}

bool CvLaborPower::IsBuildDomainValid(const CvPlot* pPlot, BuildTypes eBuild)
{
	if(pPlot == NULL || eBuild < 0 || eBuild >= GC.getNumBuildInfos())
		return false;
	const CvBuildInfo* pkBuild = GC.getBuildInfo(eBuild);
	return pkBuild != NULL && (pkBuild->getRoute() == NO_ROUTE || !pPlot->isWater() || pkBuild->IsWater());
}

bool CvLaborPower::IsWorker(UnitTypes eUnit)
{
	if(eUnit == NO_UNIT || !IsEnabled())
		return false;
	CvUnitEntry* pkUnit = GC.getUnitInfo(eUnit);
	const UnitClassTypes eWorker = GetTables().eWorkerClass;
	return pkUnit != NULL && eWorker != NO_UNITCLASS && pkUnit->GetUnitClassType() == eWorker;
}

//	--------------------------------------------------------------------------------
static bool ValidSavedPlots(const std::vector<int>& aiPlots)
{
	for(uint i = 0; i < aiPlots.size(); ++i)
		if(PlotOf(aiPlots[i]) == NULL)
			return false;
	return true;
}

// Without Labor Power there is nothing to save: version 3 is that empty record
void CvLaborPower::Read(FDataStream& kStream)
{
	Reset();
	uint uiVersion;
	kStream >> uiVersion;
	bool bOld = uiVersion != 3 && uiVersion != 5;
	int iCount;
	if(uiVersion == 3)
	{
		for(int i = 0; i < 10; i++)
		{
			kStream >> iCount;
			bOld |= iCount != s_aiEmptyRecord[i];
		}
		kStream >> m_bCapitalBonus;
	}
	if(bOld)
	{
		std::runtime_error kError("This game was saved with an older version of Labor Power");
		kStream.RaiseException(kError);
	}
	if(uiVersion == 3)
		return;

	// Cities precede Labor Power in CvPlayer::Read. Match full IDs, including their generation.
	std::set<int> cities;
	int iLoop;
	for(const CvCity* pCity = m_pPlayer->firstCity(&iLoop); pCity; pCity = m_pPlayer->nextCity(&iLoop))
		cities.insert(pCity->GetID());
	bool bValid;

	kStream >> iCount;
	for(int i = 0; i < iCount; i++)
	{
		Laborer c;
		kStream >> c.iCity >> c.iPlot >> c.iFree >> c.iDepart >> c.iStand >> c.iWait >> c.bLost;
		if(!cities.count(c.iCity))
			continue;
		if(PlotOf(c.iStand) == NULL)
			c.iStand = c.iWait = -1;
		m_aLaborers.push_back(c);
	}
	kStream >> iCount;
	for(int i = 0; i < iCount; i++)
	{
		int iPlot;
		Site kSite;
		kStream >> iPlot;
		kSite.eBuild = (BuildTypes)CvInfosSerializationHelper::ReadHashed(kStream, &bValid);
		kStream >> kSite.iStep >> kSite.iCity;
		if(bValid && cities.count(kSite.iCity) && IsBuildDomainValid(PlotOf(iPlot), kSite.eBuild))
			m_kSites[iPlot] = kSite;
	}
	kStream >> iCount;
	for(int i = 0; i < iCount; i++)
	{
		Order kOrder;
		bool bStopped;
		kStream >> kOrder.iPlot;
		kOrder.eBuild = (BuildTypes)CvInfosSerializationHelper::ReadHashed(kStream, &bValid);
		kStream >> bStopped >> kOrder.iRank;
		if(!bValid || !IsLaborPowerBuild(kOrder.eBuild) || !IsBuildDomainValid(PlotOf(kOrder.iPlot), kOrder.eBuild))
			continue;
		kOrder.szStopped = bStopped ? "TXT_KEY_LABOR_POWER_WHY_STOPPED" : NULL;
		m_aOrders.push_back(kOrder);
	}
	kStream >> iCount;
	for(int i = 0; i < iCount; i++)
	{
		RoadPlan kPlan;
		bool bStopped;
		kStream >> kPlan.iID;
		kPlan.eRoute = (RouteTypes)CvInfosSerializationHelper::ReadHashed(kStream, &bValid);
		kStream >> kPlan.bUrgent >> kPlan.aiPlots >> bStopped >> kPlan.iRank >> kPlan.aiPoints;
		if(!bValid || kPlan.eRoute < 0 || kPlan.eRoute >= GC.getNumRouteInfos() || GC.getRouteInfo(kPlan.eRoute) == NULL
			|| kPlan.aiPlots.empty() || kPlan.aiPoints.size() < 2 || !ValidSavedPlots(kPlan.aiPlots) || !ValidSavedPlots(kPlan.aiPoints))
			continue;
		kPlan.szStopped = bStopped ? "TXT_KEY_LABOR_POWER_WHY_STOPPED" : NULL;
		m_aRoads.push_back(kPlan);
	}
	kStream >> iCount;
	for(int i = 0; i < iCount; i++)
	{
		int iPlot;
		kStream >> iPlot;
		if(PlotOf(iPlot) != NULL)
			m_kLeftAlone.insert(iPlot);
	}
	kStream >> iCount;
	for(int i = 0; i < iCount; i++)
	{
		Transfer t;
		kStream >> t.iFrom >> t.iTo >> t.iCount >> t.iArrival;
		// A transfer can still return home if its destination was lost.
		if(t.iCount > 0 && (cities.count(t.iFrom) || cities.count(t.iTo)))
			m_aTransfers.push_back(t);
	}
	kStream >> m_iNextRoad >> m_bCapitalBonus;

	// A missing plan may leave a perfectly valid build (e.g. repair) without an order.
	std::set<int> roadPlots;
	for(uint i = 0; i < m_aRoads.size(); ++i)
		roadPlots.insert(m_aRoads[i].aiPlots.begin(), m_aRoads[i].aiPlots.end());
	std::map<int, BuildTypes> orders;
	for(uint i = 0; i < m_aOrders.size(); ++i)
		orders[m_aOrders[i].iPlot] = m_aOrders[i].eBuild;
	for(std::map<int, Site>::iterator it = m_kSites.begin(); it != m_kSites.end();)
	{
		const int iStep = it->second.iStep;
		if((iStep == STEP_ORDER && (!orders.count(it->first) || orders[it->first] != it->second.eBuild))
			|| ((iStep == STEP_ROAD || iStep == STEP_URGENT_ROAD) && !IsAI() && !roadPlots.count(it->first)))
			m_kSites.erase(it++);
		else
			++it;
	}
	for(uint i = 0; i < m_aLaborers.size(); ++i)
	{
		Laborer& c = m_aLaborers[i];
		if(c.iPlot != -1 && (!m_kSites.count(c.iPlot) || m_kSites[c.iPlot].iCity != c.iCity))
			Leave(c);
	}
}

void CvLaborPower::Write(FDataStream& kStream) const
{
	const uint uiVersion = IsEnabled() ? 5 : 3;
	kStream << uiVersion;
	if(uiVersion == 3)
	{
		for(int i = 0; i < 10; i++)
			kStream << s_aiEmptyRecord[i];
		kStream << false;
		return;
	}

	kStream << (int)m_aLaborers.size();
	for(uint i = 0; i < m_aLaborers.size(); i++)
	{
		const Laborer& c = m_aLaborers[i];
		kStream << c.iCity << c.iPlot << c.iFree << c.iDepart << c.iStand << c.iWait << c.bLost;
	}
	kStream << (int)m_kSites.size();
	for(std::map<int, Site>::const_iterator it = m_kSites.begin(); it != m_kSites.end(); ++it)
	{
		kStream << it->first;
		CvInfosSerializationHelper::WriteHashed(kStream, GC.getBuildInfo(it->second.eBuild));
		kStream << it->second.iStep << it->second.iCity;
	}
	kStream << (int)m_aOrders.size();
	for(uint i = 0; i < m_aOrders.size(); i++)
	{
		kStream << m_aOrders[i].iPlot;
		CvInfosSerializationHelper::WriteHashed(kStream, GC.getBuildInfo(m_aOrders[i].eBuild));
		kStream << (m_aOrders[i].szStopped != NULL) << m_aOrders[i].iRank;
	}
	kStream << (int)m_aRoads.size();
	for(uint i = 0; i < m_aRoads.size(); i++)
	{
		kStream << m_aRoads[i].iID;
		CvInfosSerializationHelper::WriteHashed(kStream, GC.getRouteInfo(m_aRoads[i].eRoute));
		kStream << m_aRoads[i].bUrgent << m_aRoads[i].aiPlots << (m_aRoads[i].szStopped != NULL) << m_aRoads[i].iRank << m_aRoads[i].aiPoints;
	}
	kStream << (int)m_kLeftAlone.size();
	for(std::set<int>::const_iterator it = m_kLeftAlone.begin(); it != m_kLeftAlone.end(); ++it)
		kStream << *it;
	kStream << (int)m_aTransfers.size();
	for(uint i = 0; i < m_aTransfers.size(); i++)
	{
		const Transfer& t = m_aTransfers[i];
		kStream << t.iFrom << t.iTo << t.iCount << t.iArrival;
	}
	kStream << m_iNextRoad << m_bCapitalBonus;
}

//	--------------------------------------------------------------------------------
//	The number of laborers of a city
//	--------------------------------------------------------------------------------
int CvLaborPower::GetLevel(const CvCity* pCity)
{
	const CvCityScaleEntry* pkScale = pCity->GetScaleInfo();
	if(pkScale == NULL)
		return 1;
	int iLevel = 0;
	const std::vector<CvCityScaleEntry*>& apScales = GC.getCityScaleInfo();
	for(uint i = 0; i < apScales.size(); i++)
		if(apScales[i] != NULL && apScales[i]->GetMinPopulation() > 0 && apScales[i]->GetMinPopulation() <= pkScale->GetMinPopulation()) iLevel++;
	return std::max(1, iLevel);
}

int CvLaborPower::GetCap(const CvCity* pCity)
{
	const CvCityScaleEntry* pkScale = pCity->GetScaleInfo();
	return pkScale == NULL ? 0 : std::max(0, pkScale->GetLaborPowerCap() + GET_PLAYER(pCity->getOwner()).GetLaborPower()->Sum(BONUS_CAP));
}

// Every size level gives one laborer, once: a city that shrinks and grows again gets nothing. A new city has none, so it gets the first one here
void CvLaborPower::UpdateCity(CvCity* pCity)
{
	if(!IsEnabled())
		return;
	const int iLevel = GetLevel(pCity);
	const int iOld = pCity->GetLaborPowerLevel();
	if(iLevel <= iOld)
		return;
	pCity->SetLaborPowerLevel(iLevel);
	pCity->ChangeLaborPower(iLevel - iOld);
}

void CvLaborPower::UpdateNumbers()
{
	int iLoop;
	for(CvCity* pCity = m_pPlayer->firstCity(&iLoop); pCity != NULL; pCity = m_pPlayer->nextCity(&iLoop))
		UpdateCity(pCity);
	GiveCapitalBonus();
}

void CvLaborPower::GiveCapitalBonus()
{
	CvCity* pCapital = m_pPlayer->getCapitalCity();
	if(!m_bCapitalBonus && pCapital != NULL && IsEnabled() && !m_pPlayer->isMinorCiv() && !m_pPlayer->isBarbarian())
	{
		m_bCapitalBonus = true;		// one for the first capital of a civilization: it stands for the worker that it starts with
		// A start in a later era gives more workers (see CvPlayer::addFreeUnits): one for each of them. Those that computers get for the difficulty do not count
		const CvEraInfo& kEra = GC.getGame().getStartEraInfo();
		const UnitClassTypes eWorker = GetTables().eWorkerClass;
		const int iOwn = eWorker == NO_UNITCLASS ? 0 : m_pPlayer->getCivilizationInfo().getCivilizationFreeUnitsClass(eWorker) * kEra.getStartingUnitMultiplier();
		pCapital->ChangeLaborPower(1 + std::max(0, iOwn - 1) + std::max(0, kEra.getStartingWorkerUnits()));
	}
}

void CvLaborPower::NumbersChanged()
{
	if(!IsEnabled())
		return;
	UpdateLaborers();
	if(m_pPlayer->isHuman())
	{
		UpdateSites();		// some of the work may be gone
		Assign(Now() + 1);
	}
	Changed();
}

// The screens of this player are out of date
void CvLaborPower::Changed() const
{
	m_pPlayer->UpdateLaborPowerSync();
	GAMEEVENTINVOKE_HOOK(GAMEEVENT_LaborPowerChanged, m_pPlayer->GetID());
	if(m_pPlayer->GetID() == GC.getGame().getActivePlayer())
		DLLUI->setDirty(CityInfo_DIRTY_BIT, true);
}

CvCity* CvLaborPower::GetGoal(const Transfer& kTransfer) const
{
	CvCity* pTo = m_pPlayer->getCity(kTransfer.iTo);
	return pTo != NULL ? pTo : m_pPlayer->getCity(kTransfer.iFrom);
}

int CvLaborPower::GetIncoming(int iCity) const
{
	int iCount = 0;
	for(uint i = 0; i < m_aTransfers.size(); i++)
	{
		const CvCity* pGoal = GetGoal(m_aTransfers[i]);
		if(pGoal != NULL && pGoal->GetID() == iCity) iCount += m_aTransfers[i].iCount;
	}
	return iCount;
}

int CvLaborPower::GetRoom(const CvCity* pCity) const
{
	return GetCap(pCity) - pCity->GetLaborPower() - GetIncoming(pCity->GetID());
}

void CvLaborPower::UpdateTransfers()
{
	for(uint i = 0; i < m_aTransfers.size();)
	{
		CvCity* pGoal = GetGoal(m_aTransfers[i]);
		if(pGoal != NULL && m_aTransfers[i].iArrival > Now())
		{
			i++;
			continue;
		}
		if(pGoal != NULL)
			pGoal->ChangeLaborPower(m_aTransfers[i].iCount);
		m_aTransfers.erase(m_aTransfers.begin() + i);
	}
}

//	--------------------------------------------------------------------------------
//	Numbers and their bonuses
//	--------------------------------------------------------------------------------
void CvLaborPower::LoadBonuses()
{
	const int iWorkPercent = GC.getDefineINT("LABOR_POWER_WORK_RATE_PERCENT", false);
	s_iWorkPercent = iWorkPercent > 0 ? iWorkPercent : 100;

	s_uniqueBuilds.clear();
	Database::Results kBuilds;
	if(GC.GetGameDatabase()->Execute(kBuilds,
		"SELECT lp.BuildType, lp.Priority, '', ifnull(b.ID, -1), lp.* FROM LaborPower_UniqueBuilds lp LEFT JOIN Builds b ON b.Type = lp.BuildType "
		"WHERE lp.Priority > 0 ORDER BY lp.Priority DESC, b.ID ASC"))
	{
		while(kBuilds.Step())
		{
			const BuildTypes eBuild = (BuildTypes)kBuilds.GetInt(3);
			CvBuildInfo* pkBuild = eBuild == NO_BUILD ? NULL : GC.getBuildInfo(eBuild);
			CvImprovementEntry* pkImp = pkBuild == NULL || pkBuild->getImprovement() == NO_IMPROVEMENT ? NULL : GC.getImprovementInfo((ImprovementTypes)pkBuild->getImprovement());
			// Do not opt other transforms or scripted actions into automatic work.
			const bool bCreatesResource = pkImp != NULL && pkImp->GetCreateItemMod() > 2 && pkImp->GetCreatedResourceQuantity() != 0;
			const char* szWhy = NULL;
			if(pkBuild == NULL) szWhy = "unknown BuildType";
			else if(pkImp == NULL || !pkImp->IsSpecificCivRequired() || pkImp->GetRequiredCivilization() == NO_CIVILIZATION) szWhy = "no improvement of one civilization";
			else if(pkBuild->isKill() || pkBuild->IsWater() || pkBuild->getRoute() != NO_ROUTE || pkBuild->getTerrainChange() != NO_TERRAIN
				|| pkBuild->GetCooldownPromotion() != NO_PROMOTION || pkBuild->GetGarrisonUnitClass() != NO_UNITCLASS
				|| pkImp->IsCreatedByGreatPerson() || pkImp->IsRequiresImprovement() || pkImp->IsRemovesResource() || pkImp->IsPromptWhenComplete()
				|| (!bCreatesResource && pkImp->GetCreateItemMod() > 1)) szWhy = "only by order";
			if(szWhy != NULL)
			{
				LeaveOut("LaborPower_UniqueBuilds", kBuilds, szWhy);
				continue;
			}

			// lp.* also works with the two-column table in older SP releases.
			const char* szChance = kBuilds.HasColumn("AIChance") ? kBuilds.GetText("AIChance") : NULL;
			const int iChance = szChance && *szChance ? kBuilds.GetInt("AIChance") : 100;
			const UniqueBuild kBuild = {eBuild, FString::Hash(pkBuild->GetType()), iChance, bCreatesResource};
			s_uniqueBuilds[pkImp->GetRequiredCivilization()].push_back(kBuild);
		}
	}

	s_aTerrainBuilds.clear();
	s_kKeptFeatures.clear();
	Database::Results kTerrain;
	if(GC.GetGameDatabase()->Execute(kTerrain,
		"select lp.BuildType, ifnull(lp.FeatureType, ''), ifnull(lp.TerrainType, ''), ifnull(lp.OnHills, -1), lp.OnlyMinorCivs, lp.Priority, ifnull(b.ID, -1), ifnull(f.ID, -1), ifnull(t.ID, -1), ifnull(t.GraphicalOnly, 0) "
		"from LaborPower_TerrainBuilds lp left join Builds b on b.Type = lp.BuildType left join Features f on f.Type = lp.FeatureType left join Terrains t on t.Type = lp.TerrainType "
		"order by lp.Priority desc, b.ID, lp.rowid"))
	{
		while(kTerrain.Step())
		{
			TerrainBuild k = {(BuildTypes)kTerrain.GetInt(6), (FeatureTypes)kTerrain.GetInt(7), (TerrainTypes)kTerrain.GetInt(8), kTerrain.GetInt(3), kTerrain.GetBool(4), false};
			const CvBuildInfo* pkBuild = k.eBuild == NO_BUILD ? NULL : GC.getBuildInfo(k.eBuild);
			const char* szWhy = NULL;
			if(pkBuild == NULL) szWhy = "unknown BuildType";
			else if(*kTerrain.GetText(1) != 0 && k.eFeature == NO_FEATURE) szWhy = "unknown FeatureType";
			else if(*kTerrain.GetText(2) != 0 && k.eTerrain == NO_TERRAIN) szWhy = "unknown TerrainType";
			else if(kTerrain.GetBool(9)) szWhy = "no tile has this TerrainType, for hills use OnHills";
			else if(pkBuild->getImprovement() == NO_IMPROVEMENT || GC.getImprovementInfo((ImprovementTypes)pkBuild->getImprovement())->IsSpecificCivRequired()) szWhy = "no improvement for every civilization";
			if(szWhy != NULL)
			{
				LeaveOut("LaborPower_TerrainBuilds", kTerrain, szWhy);
				continue;
			}
			if(k.eFeature != NO_FEATURE)
				s_kKeptFeatures.insert(k.eFeature);
			k.bClears = k.eFeature != NO_FEATURE && pkBuild->isFeatureRemove(k.eFeature);
			if(kTerrain.GetInt(5) > 0)
				s_aTerrainBuilds.push_back(k);
		}
	}

	for(int i = 0; i < NUM_BONUS_KINDS; i++)
		s_aaBonuses[i].clear();
	Database::Results kResults;
	if(GC.GetGameDatabase()->Execute(kResults,
		"select lp.SourceType, lp.Kind, ifnull(lp.BuildType, ''), lp.Value, ifnull(t.ID, -1), ifnull(p.ID, -1), ifnull(b.ID, -1), ifnull(r.ID, -1), ifnull(w.ID, -1) "
		"from LaborPower_Bonuses lp left join Technologies t on t.Type = lp.SourceType left join Policies p on p.Type = lp.SourceType "
		"left join Buildings b on b.Type = lp.SourceType left join Traits r on r.Type = lp.SourceType left join Builds w on w.Type = lp.BuildType order by lp.rowid"))
	{
		while(kResults.Step())
		{
			const Bonus b = {(TechTypes)kResults.GetInt(4), (PolicyTypes)kResults.GetInt(5), (BuildingTypes)kResults.GetInt(6), (TraitTypes)kResults.GetInt(7), (BuildTypes)kResults.GetInt(8), kResults.GetInt(3)};
			const bool bBuild = *kResults.GetText(2) != 0;
			int iKind = 0;
			while(iKind < NUM_BONUS_KINDS && strcmp(kResults.GetText(1), s_aszBonusKinds[iKind]) != 0)
				iKind++;
			// a wrong name must not turn into a bonus for everything
			const char* szWhy = NULL;
			if(iKind == NUM_BONUS_KINDS) szWhy = "unknown Kind";
			else if(b.eTech == NO_TECH && b.ePolicy == NO_POLICY && b.eBuilding == NO_BUILDING && b.eTrait == NO_TRAIT) szWhy = "unknown SourceType";
			else if(bBuild && b.eBuild == NO_BUILD) szWhy = "unknown BuildType";
			else if(bBuild && iKind != BONUS_SPEED) szWhy = "BuildType goes only with SPEED";
			else if(iKind == BONUS_ADOPTION_GIFT && b.ePolicy == NO_POLICY) szWhy = "ADOPTION_GIFT goes only with policies";
			else if(iKind >= BONUS_ADOPTION_GIFT && b.iValue <= 0) szWhy = "Value must be above 0";
			if(szWhy == NULL)
				s_aaBonuses[iKind].push_back(b);
			else
				LeaveOut("LaborPower_Bonuses", kResults, szWhy);
		}
	}

	// CvCityScaleEntry reads the caps
	Database::Results kCaps;
	if(GC.GetGameDatabase()->Execute(kCaps, "select CityScaleType, Cap, '' from CityScale_LaborPowerCap where CityScaleType not in (select Type from CityScales)"))
	{
		while(kCaps.Step())
			LeaveOut("CityScale_LaborPowerCap", kCaps, "unknown CityScaleType");
	}
}

int CvLaborPower::Sum(BonusKind eKind, BuildTypes eBuild) const
{
	const std::vector<Bonus>& aBonuses = s_aaBonuses[eKind];
	int iSum = 0;
	for(uint i = 0; i < aBonuses.size(); i++)
	{
		const Bonus& b = aBonuses[i];
		if(b.eBuild != NO_BUILD && b.eBuild != eBuild)
			continue;
		iSum += CountSource(m_pPlayer, b, false) * b.iValue;
	}
	return iSum;
}

int CvLaborPower::GetTrainingCost() const
{
	return std::max(1, GC.getLABOR_POWER_TRAINING_COST() * GC.getGame().getGameSpeedInfo().getTrainPercent() / 100 * std::max(0, 100 + Sum(BONUS_TRAINING_COST)) / 100);
}

int CvLaborPower::GetTravelTurns() const
{
	return std::max(0, GC.getLABOR_POWER_TRAVEL_TURNS() + Sum(BONUS_TRAVEL_TURNS));
}

int CvLaborPower::GetTransferTurns() const
{
	return std::max(0, GC.getLABOR_POWER_TRANSFER_TURNS() + Sum(BONUS_TRANSFER_TURNS));
}

int CvLaborPower::GetMaxOnTile() const
{
	return std::max(1, GC.getLABOR_POWER_MAX_ON_ONE_TILE());
}

int CvLaborPower::GetNeedOutside(bool bEnemy, bool bRepair) const
{
	if(!bEnemy)
		return std::max(1, GC.getLABOR_POWER_ON_NEUTRAL_TILE() + Sum(BONUS_NEED_UNOWNED));
	return std::max(1, (bRepair ? GC.getLABOR_POWER_ON_ENEMY_REPAIR() : GC.getLABOR_POWER_ON_ENEMY_ROAD()) + Sum(BONUS_NEED_ENEMY));
}

int CvLaborPower::GetEnemyLandPerUnit() const
{
	return std::max(0, GC.getLABOR_POWER_PER_UNIT_IN_ENEMY_LAND() + Sum(BONUS_ENEMY_LAND_PER_UNIT));
}

int CvLaborPower::GetNewCityTurns() const
{
	return GC.getLABOR_POWER_NEW_CITY_TURNS();
}

int CvLaborPower::GetWaitOutsideTurns() const
{
	return GC.getLABOR_POWER_WAIT_OUTSIDE_TURNS();
}

int CvLaborPower::GetMaxDistanceOutside() const
{
	return GC.getLABOR_POWER_MAX_DISTANCE_OUTSIDE();
}

int CvLaborPower::GetRoadStepTiles() const
{
	return GC.getLABOR_POWER_ROAD_STEP_TILES();
}

int CvLaborPower::GetAIBonusShare() const
{
	return GC.getLABOR_POWER_AI_BONUS_SHARE();
}

//	--------------------------------------------------------------------------------
//	Training
//	--------------------------------------------------------------------------------
UnitTypes CvLaborPower::GetWorkerUnit() const
{
	const Tables& t = GetTables();
	if(t.eWorkerClass == NO_UNITCLASS || m_pPlayer->IsLostUC())
		return t.eDefaultWorker;
	return (UnitTypes)m_pPlayer->getCivilizationInfo().getCivilizationUnits(t.eWorkerClass);
}

UnitTypes CvLaborPower::GetTrainingUnit() const
{
	return IsEnabled() && !m_pPlayer->isMinorCiv() && !m_pPlayer->isBarbarian() ? GetWorkerUnit() : NO_UNIT;
}

bool CvLaborPower::IsPuppetWithoutTraining(const CvCity* pCity, bool bGold) const
{
	if(!pCity->IsPuppet())
		return false;
	const CvUnitEntry* pkUnit = GC.getUnitInfo(GetWorkerUnit());
	const bool bMayBuy = m_pPlayer->GetPlayerTraits()->IsNoAnnexing() || m_pPlayer->IsAllowPuppetPurchase() || (pkUnit != NULL && pkUnit->IsPuppetPurchaseOverride());
	return !(bGold && bMayBuy);
}

const char* CvLaborPower::WhyNotTrain(const CvCity* pCity, bool bGold) const
{
	if(m_pPlayer->isMinorCiv())
		return "TXT_KEY_LABOR_POWER_WHY_CITY_STATE";
	if(pCity == NULL || pCity->getOwner() != m_pPlayer->GetID() || GetTrainingUnit() == NO_UNIT)
		return "TXT_KEY_LABOR_POWER_WHY_NO_LABOR_POWER";
	if(IsPuppetWithoutTraining(pCity, bGold))
		return "TXT_KEY_LABOR_POWER_WHY_PUPPET";
	if(pCity->IsRazing())
		return "TXT_KEY_LABOR_POWER_WHY_RAZING";
	return GetRoom(pCity) <= 0 ? "TXT_KEY_LABOR_POWER_WHY_CITY_FULL" : NULL;
}

int CvLaborPower::CountQueued(const CvCity* pCity) const
{
	int iCount = 0;
	for(const OrderData* pOrder = pCity->headOrderQueueNode(); pOrder != NULL; pOrder = pCity->nextOrderQueueNode(pOrder))
		if(pOrder->eOrderType == ORDER_TRAIN && IsWorker((UnitTypes)pOrder->iData1)) iCount++;
	return iCount;
}

// The rules of CvCity::canTrain for this entry. A tooltip gets the reason instead of a refusal, as there
bool CvLaborPower::CanTrain(const CvCity* pCity, UnitTypes eUnit, bool bContinue, bool bTestVisible, bool bWillPurchase, CvString* toolTipSink) const
{
	if(eUnit == NO_UNIT || eUnit != GetTrainingUnit() || IsPuppetWithoutTraining(pCity, bWillPurchase))
		return false;
	if(bTestVisible)
		return true;
	const char* szWhy = WhyNotTrain(pCity, bWillPurchase);
	if(szWhy == NULL && !bContinue && !bWillPurchase && GetRoom(pCity) <= CountQueued(pCity))
		szWhy = "TXT_KEY_LABOR_POWER_WHY_CITY_FULL";
	if(szWhy == NULL)
		return true;
	GC.getGame().BuildCannotPerformActionHelpText(toolTipSink, szWhy);
	return toolTipSink != NULL;
}

bool CvLaborPower::Train(CvCity* pCity, bool bGold)
{
	if(WhyNotTrain(pCity, bGold) != NULL)
		return false;
	pCity->ChangeLaborPower(1);
	NumbersChanged();
	GAMEEVENTINVOKE_HOOK(GAMEEVENT_LaborPowerTrained, m_pPlayer->GetID(), pCity->GetID(), pCity->GetLaborPower(), bGold);
	return true;
}

// The city became full while it trained: the next entry goes on and gets the production made so far
void CvLaborPower::CleanQueue(CvCity* pCity) const
{
	if(!IsEnabled() || CountQueued(pCity) == 0 || WhyNotTrain(pCity) == NULL)
		return;
	for(int i = pCity->getOrderQueueLength() - 1; i >= 0; i--)
	{
		const OrderData* pOrder = pCity->getOrderFromQueue(i);
		if(pOrder == NULL || pOrder->eOrderType != ORDER_TRAIN || !IsWorker((UnitTypes)pOrder->iData1))
			continue;
		const UnitTypes eUnit = (UnitTypes)pOrder->iData1;
		const int iMade = pCity->getUnitProductionTimes100(eUnit);
		if(iMade > 0)
		{
			pCity->setUnitProduction(eUnit, 0);
			pCity->changeOverflowProductionTimes100(iMade);
		}
		pCity->popOrder(i, false, true);
	}
}

// Does enough work wait for one more laborer? Urgent: much work and nobody free. Never while a strategy with NoLaborPowerTraining is on
bool CvLaborPower::WantsTraining(const CvCity* pCity, bool bUrgent) const
{
	if(WhyNotTrain(pCity) != NULL)
		return false;
	CvMilitaryAI* pMilitaryAI = m_pPlayer->GetMilitaryAI();
	CvMilitaryAIStrategyXMLEntries* pStrategies = pMilitaryAI->GetMilitaryAIStrategies();
	for(int i = 0; i < pStrategies->GetNumMilitaryAIStrategies(); i++)
	{
		const CvMilitaryAIStrategyXMLEntry* pStrategy = pStrategies->GetEntry(i);
		if(pStrategy != NULL && pStrategy->IsNoLaborPowerTraining() && pMilitaryAI->IsUsingStrategy((MilitaryAIStrategyTypes)i))
			return false;
	}
	const int iCity = pCity->GetID();
	const int iLaborers = pCity->GetLaborPower() + GetIncoming(iCity);
	std::map<int, Waiting> kWaiting;
	CountWaiting(kWaiting, iCity);
	const Waiting& n = kWaiting[iCity];
	const int iImportant = n.iAll - n.iRest;
	const int iAll = n.iAll - n.iSea;		// empty water is no reason for one more
	if(!bUrgent)
		return iImportant > 0 || iAll > 2 * iLaborers;
	if(iImportant <= iLaborers && iAll <= 2 * iLaborers)
		return false;
	for(uint i = 0; i < m_aLaborers.size(); i++)
		if(m_aLaborers[i].iCity == iCity && GetStep(m_aLaborers[i]) == STEP_SEA) return false;
	std::map<int, CityCount> kCities;
	CountLaborers(kCities);
	return kCities[iCity].iIdle == 0;
}

// The entry is cheap and would lose against everything else in the list, so the computer takes it first when much work waits.
// Every laborer raises what has to wait for the next one, and a weak city does not block itself: units and settlers stay possible
bool CvLaborPower::TrainsNext(const CvCity* pCity) const
{
	const UnitTypes eUnit = GetTrainingUnit();
	return eUnit != NO_UNIT && pCity->getProductionTurnsLeft(eUnit, 0) <= 5 && WantsTraining(pCity, true);
}

//	--------------------------------------------------------------------------------
//	The turn
//	--------------------------------------------------------------------------------
void CvLaborPower::DoTurn()
{
	if(!IsEnabled() || !m_pPlayer->isAlive() || m_pPlayer->isBarbarian())
		return;

	const int iNow = Now();
	RemoveWorkers();
	UpdateLaborers();
	UpdateSites();
	Assign(iNow);
	Work();
	// People see at once what the laborers do next and can change it before the work begins
	if(m_pPlayer->isHuman())
		Assign(iNow + 1);
	Changed();
}

bool CvLaborPower::IsAI() const
{
	return !m_pPlayer->isHuman();
}

// Nothing gives workers. One that comes from a script all the same goes away
void CvLaborPower::RemoveWorkers()
{
	std::vector<int> aiUnits;
	int iLoop;
	for(CvUnit* pUnit = m_pPlayer->firstUnit(&iLoop); pUnit != NULL; pUnit = m_pPlayer->nextUnit(&iLoop))
	{
		if(!pUnit->isDelayedDeath() && IsWorker(pUnit->getUnitType()))
			aiUnits.push_back(pUnit->GetID());
	}
	for(uint i = 0; i < aiUnits.size(); i++)
		m_pPlayer->getUnit(aiUnits[i])->kill(false);
}

// Laborers follow the numbers of their cities. A city whose number goes down loses its free laborers first
void CvLaborPower::UpdateLaborers()
{
	UpdateTransfers();
	UpdateNumbers();

	std::map<int, int> kOpen;		// city -> laborers that it still needs
	int iLoop;
	for(const CvCity* pCity = m_pPlayer->firstCity(&iLoop); pCity != NULL; pCity = m_pPlayer->nextCity(&iLoop))
		kOpen[pCity->GetID()] = pCity->GetLaborPower();

	std::vector<Laborer> aKept;
	std::set<int> kManned;
	for(int iPass = 0; iPass < 2; iPass++)
	{
		for(uint i = 0; i < m_aLaborers.size(); i++)
		{
			Laborer c = m_aLaborers[i];
			std::map<int, int>::iterator it = kOpen.find(c.iCity);
			if((c.iPlot >= 0) != (iPass == 0) || it == kOpen.end() || it->second <= 0)
				continue;
			it->second--;
			aKept.push_back(c);
			if(c.iPlot >= 0)
				kManned.insert(c.iPlot);
		}
	}
	for(std::map<int, int>::const_iterator it = kOpen.begin(); it != kOpen.end(); ++it)
	{
		const Laborer c = {it->first, -1, Now(), -1, -1, -1, false};
		if(it->second > 0)
			aKept.insert(aKept.end(), it->second, c);
	}
	m_aLaborers.swap(aKept);

	// a site whose laborers are all gone ends
	for(std::map<int, Site>::iterator it = m_kSites.begin(); it != m_kSites.end();)
	{
		if(kManned.find(it->first) == kManned.end()) m_kSites.erase(it++);
		else ++it;
	}
}

// Laborers finish what they began, unless the enemy comes, the job is gone or the tile is another city's work now. Then they are
// free for other work, and no enemy costs a laborer
void CvLaborPower::UpdateSites()
{
	std::vector<int> aiSites;
	for(std::map<int, Site>::iterator it = m_kSites.begin(); it != m_kSites.end(); ++it)
		aiSites.push_back(it->first);
	std::map<int, int> kLaborers;
	for(uint i = 0; i < m_aLaborers.size(); i++)
		if(m_aLaborers[i].iPlot >= 0) kLaborers[m_aLaborers[i].iPlot]++;

	std::map<PlayerTypes, int> kUsed;
	for(uint i = 0; i < aiSites.size(); i++)
	{
		const int iPlot = aiSites[i];
		CvPlot* pPlot = PlotOf(iPlot);
		Site& kSite = m_kSites[iPlot];
		bool bWanted = true;
		if(kSite.iStep == STEP_ORDER)
		{
			bWanted = false;
			for(uint j = 0; j < m_aOrders.size(); j++)
				bWanted |= m_aOrders[j].iPlot == iPlot && m_aOrders[j].eBuild == kSite.eBuild;
		}
		else if(kSite.iStep == STEP_ROAD || kSite.iStep == STEP_URGENT_ROAD)
		{
			if(!IsAI())
			{
				bWanted = false;
				for(uint j = 0; j < m_aRoads.size(); j++)
				{
					if(std::find(m_aRoads[j].aiPlots.begin(), m_aRoads[j].aiPlots.end(), iPlot) == m_aRoads[j].aiPlots.end())
						continue;
					bWanted = true;
					kSite.iStep = m_aRoads[j].bUrgent ? STEP_URGENT_ROAD : STEP_ROAD;
					if(m_aRoads[j].bUrgent)
						break;
				}
			}
		}
		else
		{
			int iStep = NO_STEP;
			bWanted = IsOwnLand(pPlot) && GetWantedBuild(pPlot, iStep) == kSite.eBuild;
			if(bWanted)
				kSite.iStep = iStep;
		}
		const CvCity* pCity = GetSupplier(pPlot, kSite.eBuild);
		if(!bWanted || pCity == NULL || pCity->GetID() != kSite.iCity || kLaborers[iPlot] < GetNeed(pPlot, kSite.eBuild) || WhyStopped(pPlot, kSite.eBuild, kSite.iStep) != NULL)
		{
			DropSite(iPlot);
			continue;
		}
		if(IsEnemyLand(pPlot))
		{
			int& iUsed = kUsed[pPlot->getOwner()];
			const int iNeed = GetNeed(pPlot, kSite.eBuild);
			if(iUsed + iNeed > GetEnemyLandCap(pPlot->getOwner()))
				DropSite(iPlot);
			else
				iUsed += iNeed;
		}
	}
}

// iTurn is the first turn on which a laborer that gets a site now will work
void CvLaborPower::Assign(int iTurn)
{
	// Work on empty water is only for idle people. They count as idle here, and
	// those that nothing else needs go on with it at the end. The work done stays.
	for(uint i = 0; i < m_aLaborers.size(); i++)
	{
		Laborer& c = m_aLaborers[i];
		if(GetStep(c) == STEP_SEA)
			DropSite(c.iPlot);
		c.bLost = c.bLost && c.iFree > iTurn;		// back again
	}

	AssignOrders(iTurn);

	// Laborers that waited outside of the borders for an order go back
	for(uint i = 0; i < m_aLaborers.size(); i++)
	{
		Laborer& c = m_aLaborers[i];
		if(c.iPlot >= 0 || c.iWait < 0 || c.iWait >= iTurn)
			continue;
		c.iFree = iTurn + GetTravelTurns();
		c.iStand = c.iWait = -1;
	}

	if(HasIdle(iTurn))
	{
		CityJobs kJobs;
		CollectJobs(kJobs, iTurn);
		AssignJobs(kJobs, STEP_NEW_LAND, STEP_WORKED, iTurn);
		AssignRoads(iTurn);
		AssignJobs(kJobs, STEP_RESOURCE, STEP_SEA, iTurn);
	}
	// After a road in own land only the next assignment begins where it ended
	for(uint i = 0; i < m_aLaborers.size(); i++)
		if(m_aLaborers[i].iPlot < 0 && m_aLaborers[i].iWait < 0) m_aLaborers[i].iStand = -1;

	// Tell the player once when something of theirs cannot go on
	for(uint i = 0; i < m_aOrders.size(); i++)
	{
		Order& o = m_aOrders[i];
		SetStopped(o.szStopped, m_kSites.find(o.iPlot) != m_kSites.end() ? NULL : WhyStopped(PlotOf(o.iPlot), o.eBuild, STEP_ORDER), o.iPlot, -1);
	}
	for(uint i = 0; i < m_aRoads.size(); i++)
	{
		RoadPlan& r = m_aRoads[i];
		const char* szWhy = NULL;
		int iFirst = -1;
		for(uint j = 0; j < r.aiPlots.size(); j++)
		{
			CvPlot* pPlot = PlotOf(r.aiPlots[j]);
			if(!NeedsRoad(pPlot, r.eRoute))
				continue;
			const char* szTile = m_kSites.find(r.aiPlots[j]) != m_kSites.end() ? NULL : WhyStopped(pPlot, GetRoadBuild(pPlot, r.eRoute), STEP_ROAD);
			if(szTile == NULL)
			{
				szWhy = NULL;
				break;
			}
			if(szWhy == NULL)
			{
				szWhy = szTile;
				iFirst = r.aiPlots[j];
			}
		}
		SetStopped(r.szStopped, szWhy, iFirst, r.iID);
	}
}

void CvLaborPower::SetStopped(const char*& szOld, const char* szNew, int iPlot, int iRoad)
{
	const bool bNew = szOld == NULL && szNew != NULL;
	szOld = szNew;
	if(bNew)
		GAMEEVENTINVOKE_HOOK(GAMEEVENT_LaborPowerOrderStopped, m_pPlayer->GetID(), PlotOf(iPlot)->getX(), PlotOf(iPlot)->getY(), iRoad);
}

void CvLaborPower::Work()
{
	const int iNow = Now();
	std::vector<int> aiSites;
	for(std::map<int, Site>::iterator it = m_kSites.begin(); it != m_kSites.end(); ++it)
		aiSites.push_back(it->first);

	for(uint i = 0; i < aiSites.size(); i++)
	{
		std::map<int, Site>::iterator it = m_kSites.find(aiSites[i]);
		if(it == m_kSites.end())
			continue;
		const int iPlot = it->first;
		const Site kSite = it->second;
		CvPlot* pPlot = PlotOf(iPlot);
		int iWorking, iComing, iArrival;
		GetSiteLaborers(iPlot, iNow, iWorking, iComing, iArrival);
		const int iNeed = GetNeed(pPlot, kSite.eBuild);
		if(iWorking < iNeed || !IsBuildDomainValid(pPlot, kSite.eBuild) || !m_pPlayer->canBuild(pPlot, kSite.eBuild))
			continue;

		// An earlier completion (including Lua hooks) can change another site
		// after assignment. Never start clearing a newly protected improvement.
		const bool bAutomatic = !IsClosed(kSite.iStep);
		int iStep;
		if(bAutomatic && GetWantedBuild(pPlot, iStep) != kSite.eBuild)
		{
			DropSite(iPlot);
			continue;
		}
		const CvCity* pCity = IsOwnLand(pPlot) ? GetSiteCity(pPlot) : NULL;
		if(!Advance(pPlot, kSite.eBuild, iWorking, GetRate(kSite.eBuild, pCity, iNow), bAutomatic))
			continue;

		// Done. Outside of the borders the laborers wait for the next order, and a road goes on from where they stand
		const int iWait = pPlot->getOwner() != m_pPlayer->GetID() ? iNow + GetWaitOutsideTurns() : -1;
		const bool bRoad = GC.getBuildInfo(kSite.eBuild)->getRoute() != NO_ROUTE;
		for(uint j = 0; j < m_aLaborers.size(); j++)
		{
			Laborer& c = m_aLaborers[j];
			if(c.iPlot != iPlot)
				continue;
			c.iPlot = c.iDepart = -1;
			c.iStand = bRoad || iWait >= 0 ? iPlot : -1;
			c.iWait = iWait;
		}
		m_kSites.erase(iPlot);
		for(uint j = 0; j < m_aOrders.size(); j++)
		{
			if(kSite.iStep == STEP_ORDER && m_aOrders[j].iPlot == iPlot && m_aOrders[j].eBuild == kSite.eBuild)
			{
				m_aOrders.erase(m_aOrders.begin() + j);
				break;
			}
		}
	}
	FinishRoads();
}

// One turn of work. The rules of a worker unit (CvUnit::build): the old improvement goes when the new
// one begins, and one laborer counts double on the first turn. In the land of others the old improvement
// stays until the turn that finishes the new one: an order taken back costs the owner nothing.
// Laborers do not pay the gold (Builds.Cost) and the resources that a unit needs for a build
bool CvLaborPower::Advance(CvPlot* pPlot, BuildTypes eBuild, int iLaborers, int iRate, bool bAutomatic) const
{
	CvBuildInfo* pkBuild = GC.getBuildInfo(eBuild);
	const ImprovementTypes eImprovement = (ImprovementTypes)pkBuild->getImprovement();
	const RouteTypes eRoute = (RouteTypes)pkBuild->getRoute();
	const bool bNew = pPlot->getBuildProgress(eBuild) == 0;
	// progress is stored in 16 bits
	const int iLeft = std::max(1, pPlot->getBuildTime(eBuild, m_pPlayer->GetID()) - pPlot->getBuildProgress(eBuild));
	const int iWork = std::min(WorkThisTurn(iRate, iLaborers, GetNeed(pPlot, eBuild), bNew), iLeft);
	if((pPlot->isOwned() && !IsOwnLand(pPlot) ? iWork >= iLeft : bNew)
		&& eImprovement != NO_IMPROVEMENT && pPlot->getImprovementType() != NO_IMPROVEMENT && !GC.getImprovementInfo(eImprovement)->IsRequiresImprovement())
	{
		pPlot->setImprovementType(NO_IMPROVEMENT);
		pPlot->setRevealedImprovementType(m_pPlayer->getTeam(), NO_IMPROVEMENT);
	}
	if(iWork <= 0)
		return false;
	// Only an ordinary terrain job completed by the scheduler grants permission
	// to upgrade. A manual order that takes over the same job does not.
	bool bTerrain = false;
	for(uint i = 0; i < s_aTerrainBuilds.size() && bAutomatic && !bTerrain; i++)
		bTerrain = s_aTerrainBuilds[i].eBuild == eBuild;
	if(!pPlot->ChangeBuildProgressInternal(eBuild, iWork, m_pPlayer->GetID(), bTerrain))
	{
		if(bNew && (eImprovement != NO_IMPROVEMENT || eRoute != NO_ROUTE) && pPlot->isVisible(GC.getGame().getActiveTeam(), true))
			pPlot->setLayoutDirty(true);
		return false;
	}
	// No worker unit reveals to the builder what is done in fog.
	if(eRoute != NO_ROUTE || pkBuild->IsRemoveRoute())
		pPlot->setRevealedRouteType(m_pPlayer->getTeam(), pPlot->getRouteType());
	if(eImprovement != NO_IMPROVEMENT)
		pPlot->setRevealedImprovementType(m_pPlayer->getTeam(), pPlot->getImprovementType());
	if(eImprovement != NO_IMPROVEMENT || eRoute != NO_ROUTE)
		m_pPlayer->changeTotalImprovementsBuilt(1);
	return true;
}

bool CvLaborPower::FinishRoads()
{
	bool bAny = false;
	for(uint i = 0; i < m_aRoads.size();)
	{
		bool bOpen = false;
		for(uint j = 0; j < m_aRoads[i].aiPlots.size() && !bOpen; j++)
			bOpen = NeedsRoad(PlotOf(m_aRoads[i].aiPlots[j]), m_aRoads[i].eRoute);
		if(bOpen)
		{
			i++;
			continue;
		}
		const int iID = m_aRoads[i].iID;
		CvPlot* pEnd = PlotOf(m_aRoads[i].aiPlots.back());
		m_aRoads.erase(m_aRoads.begin() + i);
		bAny = true;
		GAMEEVENTINVOKE_HOOK(GAMEEVENT_LaborPowerRoadFinished, m_pPlayer->GetID(), iID, pEnd->getX(), pEnd->getY());
	}
	return bAny;
}

//	--------------------------------------------------------------------------------
//	Who does what
//	--------------------------------------------------------------------------------
// The automatic work of every city, also what goes on already: a second laborer can join it
void CvLaborPower::CollectJobs(CityJobs& kJobs, int iTurn, int iOnlyCity) const
{
	std::set<int> kOrdered;
	for(uint i = 0; i < m_aOrders.size(); i++)
		kOrdered.insert(m_aOrders[i].iPlot);
	for(int i = 0; i < MAX_CIV_PLAYERS; i++)
		if(i != m_pPlayer->GetID() && GET_PLAYER((PlayerTypes)i).isAlive()) GET_PLAYER((PlayerTypes)i).GetLaborPower()->AddOrderedSites(m_pPlayer->GetID(), kOrdered);
	std::map<int, std::vector<int> > kArrivals;
	for(uint i = 0; i < m_aLaborers.size(); i++)
		if(m_aLaborers[i].iPlot >= 0) kArrivals[m_aLaborers[i].iPlot].push_back(std::max(0, m_aLaborers[i].iFree - iTurn));

	const CvPlotsVector& aiPlots = m_pPlayer->GetPlots();
	for(uint i = 0; i < aiPlots.size() && aiPlots[i] != -1; i++)
	{
		CvPlot* pPlot = PlotOf(aiPlots[i]);
		if(pPlot == NULL || kOrdered.find(aiPlots[i]) != kOrdered.end())
			continue;
		const CvCity* pCity = GetSiteCity(pPlot);
		if(pCity == NULL || (iOnlyCity >= 0 && pCity->GetID() != iOnlyCity))
			continue;
		Job j;
		std::map<int, Site>::const_iterator itSite = m_kSites.find(aiPlots[i]);
		if(itSite != m_kSites.end())
		{
			if(IsClosed(itSite->second.iStep) || itSite->second.iCity != pCity->GetID())
				continue;
			j.eBuild = itSite->second.eBuild;
			j.iStep = itSite->second.iStep;
			j.aiArrival = kArrivals[aiPlots[i]];
		}
		else
		{
			// kOrdered already excluded every tile reserved by an order of this player or of another one.
			j.eBuild = ChooseAutomaticBuild(pPlot, j.iStep);
			if(j.eBuild == NO_BUILD || WhyStopped(pPlot, j.eBuild, j.iStep) != NULL)
				continue;
		}
		j.pPlot = pPlot;
		j.iPlot = aiPlots[i];
		const int iDone = pPlot->getBuildProgress(j.eBuild);
		j.iLeft = pPlot->getBuildTime(j.eBuild, m_pPlayer->GetID()) - iDone;
		j.bStarted = iDone > 0 || !j.aiArrival.empty();
		j.bRepair = GC.getBuildInfo(j.eBuild)->isRepair();
		kJobs[pCity->GetID()].push_back(j);
	}
	for(CityJobs::iterator it = kJobs.begin(); it != kJobs.end(); ++it)
	{
		std::vector<Job>& aJobs = it->second;
		std::sort(aJobs.begin(), aJobs.end());
		// the list of plots can hold a plot twice
		for(uint j = 1; j < aJobs.size();)
		{
			if(aJobs[j].iPlot == aJobs[j - 1].iPlot) aJobs.erase(aJobs.begin() + j);
			else j++;
		}
	}
}

// The laborer leaves its site. Before it sets off that costs nothing, later it is at home again
void CvLaborPower::Leave(Laborer& kLaborer) const
{
	if(kLaborer.iDepart > Now())
		kLaborer.iFree = kLaborer.iDepart;
	else
		kLaborer.iStand = kLaborer.iWait = -1;
	kLaborer.iPlot = kLaborer.iDepart = -1;
}

// Those that stay on the site go on only if they are still enough
void CvLaborPower::Release(int iLaborer)
{
	const int iPlot = m_aLaborers[iLaborer].iPlot;
	if(iPlot < 0)
		return;
	Leave(m_aLaborers[iLaborer]);
	int iLeft = 0;
	for(uint i = 0; i < m_aLaborers.size(); i++)
		if(m_aLaborers[i].iPlot == iPlot) iLeft++;
	const std::map<int, Site>::const_iterator it = m_kSites.find(iPlot);
	if(it != m_kSites.end() && iLeft < GetNeed(PlotOf(iPlot), it->second.eBuild))
		DropSite(iPlot);
}

void CvLaborPower::DropSite(int iPlot)
{
	for(uint i = 0; i < m_aLaborers.size(); i++)
		if(m_aLaborers[i].iPlot == iPlot) Leave(m_aLaborers[i]);
	m_kSites.erase(iPlot);
}

// A laborer begins or joins a job, or sets off to it
void CvLaborPower::StartSite(Job& kJob, int iLaborer, int iTurn, int iTurns)
{
	Release(iLaborer);
	Laborer& c = m_aLaborers[iLaborer];
	const Site kSite = {kJob.eBuild, kJob.iStep, c.iCity};
	m_kSites[kJob.iPlot] = kSite;
	c.iPlot = kJob.iPlot;
	if(iTurns > 0)
	{
		c.iDepart = iTurn;
		c.iFree = iTurn + iTurns;
	}
	kJob.aiArrival.push_back(iTurns);
}

// A tile gets its full number of laborers before the next one starts, but only those who save a turn
bool CvLaborPower::IsWorthIt(const Job& kJob, int iTurns, int iTurn) const
{
	if(kJob.aiArrival.empty())
		return m_kSites.find(kJob.iPlot) == m_kSites.end();		// a road may be built there
	if((int)kJob.aiArrival.size() >= GetMaxOnTile())
		return false;
	std::vector<int> aiMore = kJob.aiArrival;
	aiMore.push_back(iTurns);
	const int iWith = GetTurnsWith(kJob.pPlot, kJob.eBuild, aiMore, iTurn);
	const int iWithout = GetTurnsWith(kJob.pPlot, kJob.eBuild, kJob.aiArrival, iTurn);
	return iWith > 0 && (iWithout < 0 || iWith < iWithout);
}

int CvLaborPower::GetStep(const Laborer& kLaborer) const
{
	const std::map<int, Site>::const_iterator it = m_kSites.find(kLaborer.iPlot);
	return it == m_kSites.end() ? NO_STEP : it->second.iStep;
}

bool CvLaborPower::IsIdle(const Laborer& kLaborer, int iTurn) const
{
	return kLaborer.iPlot < 0 && kLaborer.iFree <= iTurn;
}

bool CvLaborPower::HasIdle(int iTurn, int iOnlyCity) const
{
	for(uint i = 0; i < m_aLaborers.size(); i++)
		if(IsIdle(m_aLaborers[i], iTurn) && (iOnlyCity < 0 || m_aLaborers[i].iCity == iOnlyCity)) return true;
	return false;
}

// Automatic work for the idle laborers of every city, without those that wait outside
void CvLaborPower::AssignJobs(CityJobs& kJobs, int iLow, int iHigh, int iTurn)
{
	for(CityJobs::iterator it = kJobs.begin(); it != kJobs.end(); ++it)
	{
		std::vector<Job>& aJobs = it->second;
		uint iJob = 0;
		for(uint n = 0; n < m_aLaborers.size(); n++)
		{
			const Laborer& c = m_aLaborers[n];
			if(c.iCity != it->first || c.iWait >= 0 || !IsIdle(c, iTurn))
				continue;
			while(iJob < aJobs.size() && (aJobs[iJob].iStep < iLow || aJobs[iJob].iStep > iHigh || !IsWorthIt(aJobs[iJob], 0, iTurn) || (aJobs[iJob].iStep == STEP_SEA && IsBeginningNextDoor(aJobs[iJob]))))
				iJob++;
			if(iJob >= aJobs.size())
				break;
			StartSite(aJobs[iJob], n, iTurn, 0);
		}
	}
}

// The laborers of a city that can work on a tile from iTurn on, or go there then. An order also gets those that do less important
// work, and those of orders that stand below iPosition in its list iList (-1: the one of the roads). Position -1 leaves all orders alone
void CvLaborPower::CollectCandidates(int iCity, const CvPlot* pPlot, bool bInterrupt, int iTurn, int iList, int iPosition, const Positions& kPositions, std::vector<Candidate>& aCandidates) const
{
	for(uint i = 0; i < m_aLaborers.size(); i++)
	{
		Laborer c = m_aLaborers[i];
		if(c.iCity != iCity)
			continue;
		Candidate k = {-1, 0, GetStep(c), (int)i};
		if(c.iPlot >= 0)
		{
			if(!bInterrupt)
				continue;
			if(k.iStep <= STEP_URGENT_ROAD)
			{
				const Positions::const_iterator it = kPositions.find(c.iPlot);
				if(iPosition < 0 || it == kPositions.end() || it->second.iList != iList || it->second.iPlace <= iPosition)
					continue;
				k.iPlace = it->second.iPlace;
			}
			Leave(c);
		}
		if(c.iFree > iTurn)
			continue;
		k.iTurns = GetTravel(c, pPlot);
		aCandidates.push_back(k);
	}
	std::sort(aCandidates.begin(), aCandidates.end());
}

// Roads and tiles outside of own land: one city sends as many laborers as the land needs
bool CvLaborPower::AssignCrew(CvPlot* pPlot, BuildTypes eBuild, int iStep, bool bInterrupt, int iTurn, int iPosition, const Positions& kPositions)
{
	const int iNeed = GetNeed(pPlot, eBuild);
	const CvCity* pCity = GetSupplier(pPlot, eBuild);
	if(pCity == NULL || (IsEnemyLand(pPlot) && GetEnemyLandUsed(pPlot->getOwner()) + iNeed > GetEnemyLandCap(pPlot->getOwner())))
		return false;
	std::vector<Candidate> aCandidates;
	CollectCandidates(pCity->GetID(), pPlot, bInterrupt, iTurn, -1, iPosition, kPositions, aCandidates);
	if((int)aCandidates.size() < iNeed)
		return false;
	Job j;
	j.pPlot = pPlot;
	j.iPlot = pPlot->GetPlotIndex();
	j.eBuild = eBuild;
	j.iStep = iStep;
	DropSite(j.iPlot);		// automatic work on the same tile
	for(int i = 0; i < iNeed; i++)
		StartSite(j, aCandidates[i].iLaborer, iTurn, aCandidates[i].iTurns);
	return true;
}

// An order for a tile of a city gets its full number of laborers before the next one of the list has its turn
void CvLaborPower::AssignOrder(const Order& kOrder, int iCity, int iPlace, int iTurn, const Positions& kPositions)
{
	Job j;
	j.pPlot = PlotOf(kOrder.iPlot);
	j.iPlot = kOrder.iPlot;
	j.eBuild = kOrder.eBuild;
	j.iStep = STEP_ORDER;
	std::map<int, Site>::iterator it = m_kSites.find(j.iPlot);
	if(it != m_kSites.end() && it->second.eBuild == j.eBuild && it->second.iCity == iCity)
	{
		it->second.iStep = STEP_ORDER;		// laborers may already do it by themselves
		for(uint i = 0; i < m_aLaborers.size(); i++)
			if(m_aLaborers[i].iPlot == j.iPlot) j.aiArrival.push_back(std::max(0, m_aLaborers[i].iFree - iTurn));
	}
	else
	{
		if(WhyStopped(j.pPlot, j.eBuild, STEP_ORDER) != NULL)
			return;
		DropSite(j.iPlot);
	}
	std::vector<Candidate> aCandidates;
	CollectCandidates(iCity, j.pPlot, true, iTurn, iCity, iPlace, kPositions, aCandidates);
	for(uint i = 0; i < aCandidates.size(); i++)
		if(IsWorthIt(j, aCandidates[i].iTurns, iTurn)) StartSite(j, aCandidates[i].iLaborer, iTurn, aCandidates[i].iTurns);
}

// The laborers of a city serve its own list first. What is left serves the roads and the tiles outside
void CvLaborPower::AssignOrders(int iTurn)
{
	if(m_aOrders.empty() && m_aRoads.empty())
		return;
	Positions kPositions;
	GetPositions(kPositions);
	std::map<int, std::vector<int> > kLists;
	GetLists(kLists);
	for(std::map<int, std::vector<int> >::const_iterator it = kLists.begin(); it != kLists.end(); ++it)
		for(uint k = 0; it->first >= 0 && k < it->second.size(); k++)
			AssignOrder(m_aOrders[it->second[k]], it->first, (int)k, iTurn, kPositions);
	AssignQueue(iTurn, kPositions);
}

// The list with an order: that of the city of the tile, or -1 for the one of the roads
int CvLaborPower::GetOrderCity(const Order& kOrder) const
{
	const CvPlot* pPlot = PlotOf(kOrder.iPlot);
	const CvCity* pCity = IsOwnLand(pPlot) ? GetSiteCity(pPlot) : NULL;
	return pCity == NULL ? -1 : pCity->GetID();
}

void CvLaborPower::GetLists(std::map<int, std::vector<int> >& kLists) const
{
	std::vector< std::pair<int, int> > aRanks;
	for(uint i = 0; i < m_aOrders.size(); i++)
		aRanks.push_back(std::make_pair(m_aOrders[i].iRank, (int)i));
	std::sort(aRanks.begin(), aRanks.end());
	for(uint i = 0; i < aRanks.size(); i++)
		kLists[GetOrderCity(m_aOrders[aRanks[i].second])].push_back(aRanks[i].second);
}

void CvLaborPower::GetPositions(Positions& kPositions) const
{
	Position k;
	std::map<int, std::vector<int> > kLists;
	GetLists(kLists);
	for(std::map<int, std::vector<int> >::const_iterator it = kLists.begin(); it != kLists.end(); ++it)
	{
		k.iList = it->first;
		for(k.iPlace = 0; k.iList >= 0 && k.iPlace < (int)it->second.size(); k.iPlace++)
			kPositions[m_aOrders[it->second[k.iPlace]].iPlot] = k;
	}
	std::vector<QueueItem> aQueue;
	GetQueue(aQueue);
	k.iList = -1;
	for(k.iPlace = 0; k.iPlace < (int)aQueue.size() && !aQueue[k.iPlace].bLater; k.iPlace++)
	{
		const QueueItem& kItem = aQueue[k.iPlace];
		if(!kItem.bRoad)
		{
			kPositions[m_aOrders[kItem.iIndex].iPlot] = k;
			continue;
		}
		const std::vector<int>& aiPlots = m_aRoads[kItem.iIndex].aiPlots;
		for(uint j = 0; j < aiPlots.size(); j++)
			kPositions.insert(std::make_pair(aiPlots[j], k));
	}
}

// The list of the roads, with the orders for tiles outside of own land
void CvLaborPower::GetQueue(std::vector<QueueItem>& aQueue) const
{
	aQueue.clear();
	for(int iList = 0; iList < 2; iList++)
	{
		const int iSize = iList == 0 ? (int)m_aOrders.size() : (int)m_aRoads.size();
		for(int i = 0; i < iSize; i++)
		{
			if(iList == 0 && GetOrderCity(m_aOrders[i]) >= 0)
				continue;
			QueueItem k;
			k.bRoad = iList == 1;
			k.iIndex = i;
			k.bLater = k.bRoad && !m_aRoads[i].bUrgent;
			k.iRank = k.bRoad ? m_aRoads[i].iRank : m_aOrders[i].iRank;
			aQueue.push_back(k);
		}
	}
	std::sort(aQueue.begin(), aQueue.end());
}

int CvLaborPower::GetNextRank() const
{
	int iRank = 0;
	for(uint i = 0; i < m_aOrders.size(); i++)
		iRank = std::max(iRank, m_aOrders[i].iRank + 1);
	for(uint i = 0; i < m_aRoads.size(); i++)
		iRank = std::max(iRank, m_aRoads[i].iRank + 1);
	return iRank;
}

// First every road that is urgent and every tile outside gets laborers for one tile, from lower ones if nobody else is there.
// Then the roads get more
void CvLaborPower::AssignQueue(int iTurn, const Positions& kPositions)
{
	std::vector<QueueItem> aQueue;
	GetQueue(aQueue);
	for(int iPass = 0; iPass < 2; iPass++)
	{
		for(uint i = 0; i < aQueue.size() && !aQueue[i].bLater; i++)
		{
			if(aQueue[i].bRoad)
			{
				const RoadPlan& r = m_aRoads[aQueue[i].iIndex];
				bool bWork = false;
				for(uint j = 0; iPass == 0 && j < r.aiPlots.size() && !bWork; j++)
				{
					std::map<int, Site>::const_iterator it = m_kSites.find(r.aiPlots[j]);
					bWork = it != m_kSites.end() && it->second.iStep == STEP_URGENT_ROAD;
				}
				if(bWork)
					continue;
				std::vector<RoadTile> aTiles;
				RankRoad(r, aTiles);
				AssignTiles(aTiles, true, iTurn, iPass == 0 ? (int)i : -1, iPass == 0, kPositions);
				continue;
			}
			if(iPass == 1)
				continue;
			const Order& o = m_aOrders[aQueue[i].iIndex];
			std::map<int, Site>::iterator it = m_kSites.find(o.iPlot);
			if(it != m_kSites.end() && it->second.eBuild == o.eBuild)
			{
				it->second.iStep = STEP_ORDER;
				continue;
			}
			CvPlot* pPlot = PlotOf(o.iPlot);
			if(WhyStopped(pPlot, o.eBuild, STEP_ORDER) == NULL)
				AssignCrew(pPlot, o.eBuild, STEP_ORDER, true, iTurn, (int)i, kPositions);
		}
	}
}

// Roads that are not urgent
void CvLaborPower::AssignRoads(int iTurn)
{
	std::vector<RoadTile> aTiles;
	const Positions kPositions;		// takes nobody from an order
	if(IsAI())
	{
		CollectAIRoads(aTiles);
		AssignTiles(aTiles, false, iTurn, -1, false, kPositions);
		return;
	}
	std::vector<QueueItem> aQueue;
	GetQueue(aQueue);
	for(uint i = 0; i < aQueue.size(); i++)
	{
		if(!aQueue[i].bLater)
			continue;
		aTiles.clear();
		RankRoad(m_aRoads[aQueue[i].iIndex], aTiles);
		AssignTiles(aTiles, false, iTurn, -1, false, kPositions);
	}
}

void CvLaborPower::AssignTiles(std::vector<RoadTile>& aTiles, bool bUrgent, int iTurn, int iPosition, bool bOne, const Positions& kPositions)
{
	std::sort(aTiles.begin(), aTiles.end());
	for(uint i = 0; i < aTiles.size(); i++)
	{
		CvPlot* pPlot = PlotOf(aTiles[i].iPlot);
		if(!bUrgent && !HasIdle(iTurn, IsOwnLand(pPlot) ? GetSiteCity(pPlot)->GetID() : -1))
			continue;
		const int iStep = bUrgent ? STEP_URGENT_ROAD : STEP_ROAD;
		const BuildTypes eBuild = GetRoadBuild(pPlot, aTiles[i].eRoute);
		std::map<int, Site>::iterator it = m_kSites.find(aTiles[i].iPlot);
		if(it != m_kSites.end() && (!bUrgent || it->second.iStep <= STEP_URGENT_ROAD))
			continue;
		if(WhyStopped(pPlot, eBuild, iStep) == NULL && AssignCrew(pPlot, eBuild, iStep, bUrgent, iTurn, iPosition, kPositions) && bOne)
			break;
	}
}

void CvLaborPower::CollectAIRoads(std::vector<RoadTile>& aTiles) const
{
	// CvBuilderTaskingAI::UpdateRoutePlots has marked the plots of this turn
	std::vector<int> aiPlots;
	const CvPlotsVector& aiOwn = m_pPlayer->GetPlots();
	for(uint i = 0; i < aiOwn.size() && aiOwn[i] != -1; i++)
		aiPlots.push_back(aiOwn[i]);
	for(uint i = 0; i < CvBuilderTaskingAI::m_aiNonTerritoryPlots.size(); i++)
		aiPlots.push_back(CvBuilderTaskingAI::m_aiNonTerritoryPlots[i]);
	const CvCity* pCapital = m_pPlayer->getCapitalCity();
	const int iNow = Now();
	for(uint i = 0; i < aiPlots.size(); i++)
	{
		CvPlot* pPlot = PlotOf(aiPlots[i]);
		if(pPlot == NULL || pPlot->GetBuilderAIScratchPadTurn() != iNow || pPlot->GetBuilderAIScratchPadPlayer() != m_pPlayer->GetID())
			continue;
		RoadTile t;
		t.iPlot = aiPlots[i];
		t.eRoute = pPlot->GetBuilderAIScratchPadRoute();
		t.iValue = pPlot->GetBuilderAIScratchPadValue();
		t.iRank = pCapital == NULL ? 0 : plotDistance(pCapital->getX(), pCapital->getY(), pPlot->getX(), pPlot->getY());
		if(NeedsRoad(pPlot, t.eRoute))
			aTiles.push_back(t);
	}
}

// A road grows from the ends that already meet a road or a city
void CvLaborPower::RankRoad(const RoadPlan& kPlan, std::vector<RoadTile>& aTiles) const
{
	const int iFar = 1000000;
	const int n = (int)kPlan.aiPlots.size();
	std::vector<int> aiRank(n, iFar);
	for(int iSide = 0; iSide < 2; iSide++)
	{
		int iDistance = iFar;
		for(int k = 0; k < n; k++)
		{
			const int i = iSide == 0 ? k : n - 1 - k;
			CvPlot* pPlot = PlotOf(kPlan.aiPlots[i]);
			bool bAnchor = false;
			for(int iDir = 0; k == 0 && iDir < NUM_DIRECTION_TYPES && !bAnchor; iDir++)
			{
				CvPlot* pNext = plotDirection(pPlot->getX(), pPlot->getY(), (DirectionTypes)iDir);
				bAnchor = pNext != NULL && (pNext->getOwner() == m_pPlayer->GetID() || !pNext->isOwned()) && (pNext->isCity() || (pNext->getRouteType() != NO_ROUTE && !pNext->IsRoutePillaged()));
			}
			if(!NeedsRoad(pPlot, kPlan.eRoute)) iDistance = 0;
			else iDistance = bAnchor ? 1 : iDistance + 1;
			aiRank[i] = std::min(aiRank[i], iDistance);
		}
	}
	for(int i = 0; i < n; i++)
	{
		if(!NeedsRoad(PlotOf(kPlan.aiPlots[i]), kPlan.eRoute))
			continue;
		RoadTile t;
		t.iPlot = kPlan.aiPlots[i];
		t.eRoute = kPlan.eRoute;
		t.iValue = 0;
		t.iRank = aiRank[i] >= iFar ? iFar + i : aiRank[i];
		aTiles.push_back(t);
	}
}

// Can laborers work on a tile outside from this place? They stay on their landmass,
// and work on water off its shore or on a sea that the place lies on
bool CvLaborPower::IsInReach(const CvPlot* pFrom, const CvPlot* pPlot, int iRange) const
{
	if(plotDistance(pFrom->getX(), pFrom->getY(), pPlot->getX(), pPlot->getY()) > iRange)
		return false;
	if(pFrom->getArea() == pPlot->getArea())
		return true;
	if(!pPlot->isWater())
		return false;
	for(int iDir = 0; iDir < NUM_DIRECTION_TYPES; iDir++)
	{
		const CvPlot* pNear = plotDirection(pFrom->getX(), pFrom->getY(), (DirectionTypes)iDir);
		if(pNear != NULL && pNear->getArea() == pPlot->getArea())
			return true;
	}
	const int iShore = GetRoadStepTiles();
	for(int iDX = -iShore; iDX <= iShore; iDX++)
	{
		for(int iDY = -iShore; iDY <= iShore; iDY++)
		{
			const CvPlot* pNear = plotXYWithRangeCheck(pPlot->getX(), pPlot->getY(), iDX, iDY, iShore);
			if(pNear != NULL && pNear->getArea() == pFrom->getArea())
				return true;
		}
	}
	return false;
}

// Turns until the laborer can begin on a tile: only the ways to a tile outside of own land and back take time, except for short ones
int CvLaborPower::GetTravel(const Laborer& kLaborer, const CvPlot* pPlot) const
{
	const CvPlot* pFrom = kLaborer.iStand >= 0 ? PlotOf(kLaborer.iStand) : m_pPlayer->getCity(kLaborer.iCity)->plot();
	return (IsOwnLand(pPlot) && kLaborer.iWait < 0) || IsInReach(pFrom, pPlot, GetRoadStepTiles()) ? 0 : GetTravelTurns();
}

// The same build is ordered or about to begin on a neighboring tile. canBuild lets only one of the two go on
bool CvLaborPower::IsBeginningNextDoor(const Job& kJob) const
{
	if(kJob.bStarted || !GC.getImprovementInfo((ImprovementTypes)GC.getBuildInfo(kJob.eBuild)->getImprovement())->IsNoTwoAdjacent())
		return false;
	for(int iDir = 0; iDir < NUM_DIRECTION_TYPES; iDir++)
	{
		const CvPlot* pNext = plotDirection(kJob.pPlot->getX(), kJob.pPlot->getY(), (DirectionTypes)iDir);
		if(pNext == NULL)
			continue;
		const std::map<int, Site>::const_iterator it = m_kSites.find(pNext->GetPlotIndex());
		if(it != m_kSites.end() && it->second.eBuild == kJob.eBuild)
			return true;
		for(uint i = 0; i < m_aOrders.size(); i++)
			if(m_aOrders[i].iPlot == pNext->GetPlotIndex() && m_aOrders[i].eBuild == kJob.eBuild) return true;
	}
	return false;
}

// What the player wanted for a tile of a city ends with the tile. An order for land outside comes after the
// loss and stays, and so do the plans of roads that cross the tile
void CvLaborPower::PlotLost(int iPlot)
{
	if(!IsEnabled())
		return;
	bool bChanged = m_kLeftAlone.erase(iPlot) > 0;
	for(uint i = 0; i < m_aOrders.size(); i++)
	{
		if(m_aOrders[i].iPlot != iPlot)
			continue;
		m_aOrders.erase(m_aOrders.begin() + i);
		bChanged = true;
		break;
	}
	const std::map<int, Site>::const_iterator it = m_kSites.find(iPlot);
	if(it != m_kSites.end() && it->second.iStep != STEP_URGENT_ROAD && it->second.iStep != STEP_ROAD)
	{
		DropSite(iPlot);
		bChanged = true;
	}
	if(bChanged)
		Changed();
}

//	--------------------------------------------------------------------------------
//	Rules
//	--------------------------------------------------------------------------------
bool CvLaborPower::IsOwnLand(const CvPlot* pPlot) const
{
	return pPlot->getOwner() == m_pPlayer->GetID();
}

bool CvLaborPower::IsEnemyLand(const CvPlot* pPlot) const
{
	return pPlot->isOwned() && atWar(pPlot->getTeam(), m_pPlayer->getTeam());
}

// Land of others where roads may be built in peace: open borders, or a city-state that asks for the road
bool CvLaborPower::IsSpecialAccess(const CvPlot* pPlot) const
{
	const PlayerTypes eOwner = pPlot->getOwner();
	if(eOwner == NO_PLAYER || eOwner == m_pPlayer->GetID() || IsEnemyLand(pPlot))
		return false;
	if(pPlot->IsFriendlyTerritory(m_pPlayer->GetID()))
		return true;
	const bool bMinor = m_pPlayer->isMinorCiv();
	if(bMinor == GET_PLAYER(eOwner).isMinorCiv())
		return false;
	const PlayerTypes eMinor = bMinor ? m_pPlayer->GetID() : eOwner;
	const PlayerTypes eMajor = bMinor ? eOwner : m_pPlayer->GetID();
	return GET_PLAYER(eMinor).GetMinorCivAI()->IsActiveQuestForPlayer(eMajor, g_QuestTypeIDs.ROUTE);
}

bool CvLaborPower::CanWorkAtSea() const
{
	return s_aaBonuses[BONUS_AT_SEA].empty() || Sum(BONUS_AT_SEA) > 0;
}

// Also where the player sees nothing: many sites outside of own land lie in the fog, and nobody works beside the enemy there
bool CvLaborPower::IsEnemyOn(const CvPlot* pPlot) const
{
	const TeamTypes eTeam = m_pPlayer->getTeam();
	const IDInfo* pNode = pPlot->headUnitNode();
	while(pNode != NULL)
	{
		const CvUnit* pUnit = ::getUnit(*pNode);
		pNode = pPlot->nextUnitNode(pNode);
		if(pUnit != NULL && pUnit->IsCombatUnit() && !pUnit->isDelayedDeath() && atWar(eTeam, pUnit->getTeam()) && !pUnit->isInvisible(eTeam, false))
			return true;
	}
	return false;
}

bool CvLaborPower::IsOwnTroopNear(const CvPlot* pPlot) const
{
	for(int iDX = -1; iDX <= 1; iDX++)
	{
		for(int iDY = -1; iDY <= 1; iDY++)
		{
			const CvPlot* pNear = plotXYWithRangeCheck(pPlot->getX(), pPlot->getY(), iDX, iDY, 1);
			const IDInfo* pNode = pNear == NULL ? NULL : pNear->headUnitNode();
			while(pNode != NULL)
			{
				const CvUnit* pUnit = ::getUnit(*pNode);
				pNode = pNear->nextUnitNode(pNode);
				if(pUnit != NULL && pUnit->getOwner() == m_pPlayer->GetID() && pUnit->IsCombatUnit() && !pUnit->isDelayedDeath())
					return true;
			}
		}
	}
	return false;
}

int CvLaborPower::GetNeed(const CvPlot* pPlot, BuildTypes eBuild) const
{
	if(IsOwnLand(pPlot))
		return 1;
	return GetNeedOutside(IsEnemyLand(pPlot), GC.getBuildInfo(eBuild)->isRepair());
}

int CvLaborPower::GetEnemyLandCap(PlayerTypes eEnemy) const
{
	int iTroops = 0;
	int iLoop;
	for(const CvUnit* pUnit = m_pPlayer->firstUnit(&iLoop); pUnit != NULL; pUnit = m_pPlayer->nextUnit(&iLoop))
	{
		if(pUnit->IsCombatUnit() && pUnit->getDomainType() == DOMAIN_LAND && !pUnit->isEmbarked() && !pUnit->isDelayedDeath() && pUnit->plot() != NULL && pUnit->plot()->getOwner() == eEnemy)
			iTroops++;
	}
	return iTroops * GetEnemyLandPerUnit();
}

int CvLaborPower::GetEnemyLandUsed(PlayerTypes eEnemy) const
{
	int iUsed = 0;
	for(uint i = 0; i < m_aLaborers.size(); i++)
		if(m_aLaborers[i].iPlot >= 0 && PlotOf(m_aLaborers[i].iPlot)->getOwner() == eEnemy) iUsed++;
	return iUsed;
}

// A repair mends a pillaged improvement before the road. Could this player's laborers build that improvement here now?
bool CvLaborPower::IsRepairOfBuildable(const CvPlot* pPlot) const
{
	if(!pPlot->IsImprovementPillaged() || pPlot->getImprovementType() == NO_IMPROVEMENT)
		return false;
	const std::vector<bool>& abBuild = GetWorkerBuilds(GetWorkerUnit()).abBuild;
	for(uint i = 0; i < abBuild.size(); i++)
	{
		const BuildTypes eBuild = (BuildTypes)i;
		if(abBuild[i] && GC.getBuildInfo(eBuild)->getImprovement() == pPlot->getImprovementType()
			&& m_pPlayer->canBuild(pPlot, eBuild, false, false, false /*bTestGold*/, true, true /*bIgnoreSame*/))
			return true;
	}
	return false;
}

// A city-state lets everybody in while there is peace, so a player can build roads there without open borders. The computer does not plan any
bool CvLaborPower::IsMinorLandForRoads(const CvPlot* pPlot) const
{
	return !IsAI() && pPlot->isOwned() && GET_PLAYER(pPlot->getOwner()).isMinorCiv() && !IsEnemyLand(pPlot);
}

// After CvPlayer::canBuild, which knows from Improvements and Builds whether an improvement may stand in this land
const char* CvLaborPower::WhyNotLand(const CvPlot* pPlot, BuildTypes eBuild, int iStep) const
{
	if(IsOwnLand(pPlot))
		return NULL;
	const bool bPlayer = IsClosed(iStep);
	CvBuildInfo* pkBuild = GC.getBuildInfo(eBuild);
	const bool bRoute = pkBuild->getRoute() != NO_ROUTE;
	const bool bRepair = pkBuild->isRepair();
	const bool bImprovement = pkBuild->getImprovement() != NO_IMPROVEMENT;
	if(!pPlot->isOwned())
	{
		if(bPlayer && (bRoute || bRepair || pkBuild->IsRemoveRoute() || bImprovement))
			return NULL;
		return "TXT_KEY_LABOR_POWER_WHY_NOT_OWN_LAND";
	}
	if(!bPlayer || (!bRoute && !bRepair && !bImprovement))
		return "TXT_KEY_LABOR_POWER_WHY_NOT_OWN_LAND";
	if(!IsEnemyLand(pPlot))
	{
		// A repair of what the player may build here is open like the build itself, but only by an order
		const bool bLikeBuild = bImprovement || (bRepair && iStep == STEP_ORDER && IsRepairOfBuildable(pPlot));
		const bool bRoadWork = bRoute || (bRepair && pPlot->IsRoutePillaged() && !pPlot->IsImprovementPillaged());
		return IsSpecialAccess(pPlot) || (bRoadWork && IsMinorLandForRoads(pPlot)) || (bLikeBuild && !IsAI() && GET_PLAYER(pPlot->getOwner()).isMinorCiv()) ? NULL : "TXT_KEY_LABOR_POWER_WHY_NO_WAR";
	}
	if(!IsOwnTroopNear(pPlot))
		return "TXT_KEY_LABOR_POWER_WHY_NO_TROOP";
	return NULL;
}

// Improvements.NoTwoAdjacent: while such a build is under way, canBuild refuses the same one on every neighboring tile
bool CvLaborPower::IsBlockedNextDoor(const CvPlot* pPlot, BuildTypes eBuild) const
{
	return !m_pPlayer->canBuild(pPlot, eBuild) && m_pPlayer->canBuild(pPlot, eBuild, false, false, true, true, false, true /*bIgnoreNextDoor*/);
}

// One tile has the laborers of one player at a time: another improvement would clear the work done so far. First come the orders of
// the owner of the land, then the orders of others, then what laborers do by themselves. Nothing here asks who moves first in a turn
bool CvLaborPower::IsOrderedSite(int iPlot) const
{
	const std::map<int, Site>::const_iterator it = m_kSites.find(iPlot);
	return it != m_kSites.end() && (it->second.iStep == STEP_ORDER || (!IsAI() && IsClosed(it->second.iStep)));
}

// The tiles in the land of eOwner where the laborers of this player work or go by an order
void CvLaborPower::AddOrderedSites(PlayerTypes eOwner, std::set<int>& kPlots) const
{
	if(IsAI() && m_aOrders.empty())
		return;
	for(std::map<int, Site>::const_iterator it = m_kSites.begin(); it != m_kSites.end(); ++it)
		if(PlotOf(it->first)->getOwner() == eOwner && IsOrderedSite(it->first)) kPlots.insert(it->first);
}

// By orders of a player who neither is this one nor owns the land
bool CvLaborPower::IsTakenByOthers(const CvPlot* pPlot) const
{
	for(int i = 0; i < MAX_CIV_PLAYERS; i++)
	{
		if(i != m_pPlayer->GetID() && i != pPlot->getOwner() && GET_PLAYER((PlayerTypes)i).isAlive() && GET_PLAYER((PlayerTypes)i).GetLaborPower()->IsOrderedSite(pPlot->GetPlotIndex()))
			return true;
	}
	return false;
}

const char* CvLaborPower::WhyTaken(const CvPlot* pPlot) const
{
	if(pPlot->isOwned() && !IsOwnLand(pPlot))
	{
		const CvLaborPower* pOwner = GET_PLAYER(pPlot->getOwner()).GetLaborPower();
		bool bOrder = pOwner->IsOrderedSite(pPlot->GetPlotIndex());
		for(uint i = 0; i < pOwner->m_aOrders.size() && !bOrder; i++)
			bOrder = pOwner->m_aOrders[i].iPlot == pPlot->GetPlotIndex();
		if(bOrder)
			return "TXT_KEY_LABOR_POWER_WHY_OWNER_ORDER";
	}
	return IsTakenByOthers(pPlot) ? "TXT_KEY_LABOR_POWER_WHY_TAKEN" : NULL;
}

const char* CvLaborPower::WhyStopped(CvPlot* pPlot, BuildTypes eBuild, int iStep) const
{
	if(!IsBuildDomainValid(pPlot, eBuild))
		return "TXT_KEY_LABOR_POWER_WHY_CANNOT_BUILD";
	if(!m_pPlayer->canBuild(pPlot, eBuild))
		return IsBlockedNextDoor(pPlot, eBuild) ? "TXT_KEY_LABOR_POWER_WHY_NEXT_DOOR" : "TXT_KEY_LABOR_POWER_WHY_CANNOT_BUILD";
	if(pPlot->isWater() && !CanWorkAtSea())
		return "TXT_KEY_LABOR_POWER_WHY_NO_SEA";
	const char* szLand = WhyNotLand(pPlot, eBuild, iStep);
	// In own land only the roads of the computer have to ask. GetWantedBuild and CollectJobs know it for the other automatic work
	if(szLand == NULL && (!IsOwnLand(pPlot) || (IsAI() && iStep != STEP_ORDER && IsClosed(iStep))))
		szLand = WhyTaken(pPlot);
	if(szLand != NULL)
		return szLand;
	if(IsEnemyOn(pPlot))
		return "TXT_KEY_LABOR_POWER_WHY_ENEMY";
	if(IsEnemyLand(pPlot) && GetEnemyLandCap(pPlot->getOwner()) < GetNeed(pPlot, eBuild))
		return "TXT_KEY_LABOR_POWER_WHY_CAP";
	GetSupplier(pPlot, eBuild, &szLand);
	return szLand;
}

const char* CvLaborPower::WhyNotBuild(CvPlot* pPlot, BuildTypes eBuild) const
{
	if(!IsEnabled() || m_pPlayer->getNumCities() == 0)
		return "TXT_KEY_LABOR_POWER_WHY_NO_LABOR_POWER";
	if(!IsBuildDomainValid(pPlot, eBuild) || !IsLaborPowerBuild(eBuild) || pPlot->isCity() || !pPlot->isRevealed(m_pPlayer->getTeam()))
		return "TXT_KEY_LABOR_POWER_WHY_CANNOT_BUILD";
	const bool bNextDoor = IsBlockedNextDoor(pPlot, eBuild);
	if(!bNextDoor && !m_pPlayer->canBuild(pPlot, eBuild))
		return "TXT_KEY_LABOR_POWER_WHY_CANNOT_BUILD";
	if(pPlot->isWater() && !CanWorkAtSea())
		return "TXT_KEY_LABOR_POWER_WHY_NO_SEA";
	if(bNextDoor)
		return "TXT_KEY_LABOR_POWER_WHY_NEXT_DOOR";
	const char* szLand = WhyNotLand(pPlot, eBuild, STEP_ORDER);
	if(szLand == NULL && !IsOwnLand(pPlot))
		szLand = WhyTaken(pPlot);
	if(szLand != NULL)
		return szLand;
	if(IsEnemyLand(pPlot))
	{
		int iUsed = GetEnemyLandUsed(pPlot->getOwner());
		int iWorking, iComing, iArrival;
		GetSiteLaborers(pPlot->GetPlotIndex(), Now() + 1, iWorking, iComing, iArrival);
		iUsed -= iWorking + iComing;
		if(iUsed + GetNeed(pPlot, eBuild) > GetEnemyLandCap(pPlot->getOwner()))
			return "TXT_KEY_LABOR_POWER_WHY_CAP";
	}
	GetSupplier(pPlot, eBuild, &szLand);
	return szLand;
}

// Use only this civilization's own worker improvements. canBuild by itself
// also allows uniques borrowed through conquest, vassals or other game options.
BuildTypes CvLaborPower::GetUniqueBuild(CvPlot* pPlot, ResourceTypes eResource) const
{
	if(pPlot->isWater() || m_pPlayer->IsLostUC())
		return NO_BUILD;
	UniqueBuilds::const_iterator it = s_uniqueBuilds.find(m_pPlayer->getCivilizationType());
	if(it == s_uniqueBuilds.end())
		return NO_BUILD;
	const bool bAI = IsAI();
	const FeatureTypes eFeature = pPlot->getFeatureType();
	for(uint i = 0; i < it->second.size(); i++)
	{
		const UniqueBuild& kBuild = it->second[i];
		// Never replace even an unrevealed resource. The normal completion code
		// selects and creates the resource only after the last turn of work.
		if(kBuild.bCreatesResource && (!bAI || pPlot->getResourceType() != NO_RESOURCE))
			continue;
		if(bAI && !kBuild.PassesAIChance(pPlot->GetPlotIndex()))
			continue;
		const BuildTypes eBuild = kBuild.eBuild;
		if(!IsLaborPowerBuild(eBuild))
			continue;
		CvBuildInfo* pkBuild = GC.getBuildInfo(eBuild);
		CvImprovementEntry* pkImp = GC.getImprovementInfo((ImprovementTypes)pkBuild->getImprovement());
		if(eResource != NO_RESOURCE && (!pkImp->IsImprovementResourceTrade(eResource) || pkBuild->isResourceRemove(eResource)))
			continue;
		if(eResource == NO_RESOURCE && s_kKeptFeatures.count(eFeature) && pkBuild->isFeatureRemove(eFeature))
			continue;
		if(m_pPlayer->canBuild(pPlot, eBuild))
			return eBuild;
	}
	return NO_BUILD;
}

// The first row of LaborPower_TerrainBuilds that fits the tile and that the laborers can build there
BuildTypes CvLaborPower::GetTerrainBuild(CvPlot* pPlot, bool bResource, bool& bClears) const
{
	const FeatureTypes eFeature = s_kKeptFeatures.count(pPlot->getFeatureType()) ? pPlot->getFeatureType() : NO_FEATURE;
	for(uint i = 0; i < s_aTerrainBuilds.size(); i++)
	{
		const TerrainBuild& k = s_aTerrainBuilds[i];
		if(k.eFeature != eFeature || (k.eTerrain != NO_TERRAIN && k.eTerrain != pPlot->getTerrainType()) || (k.iHills >= 0 && (k.iHills != 0) != pPlot->isHills())
			|| (k.bOnlyMinorCivs && !m_pPlayer->isMinorCiv()) || (bResource && (k.bClears || pPlot->isWater())) || !IsLaborPowerBuild(k.eBuild) || !m_pPlayer->canBuild(pPlot, k.eBuild))
			continue;
		bClears = k.bClears;
		return k.eBuild;
	}
	return NO_BUILD;
}

// The tile menu and the final work check must also respect stalled orders.
BuildTypes CvLaborPower::GetWantedBuild(CvPlot* pPlot, int& iStep) const
{
	iStep = NO_STEP;
	for(uint i = 0; i < m_aOrders.size(); i++)
		if(m_aOrders[i].iPlot == pPlot->GetPlotIndex())
			return NO_BUILD;
	if(IsTakenByOthers(pPlot))
		return NO_BUILD;
	return ChooseAutomaticBuild(pPlot, iStep);
}

// Repair first. On empty land try a resource connection, then a unique,
// then LaborPower_TerrainBuilds. Only automatic terrain builds may be replaced:
// by a unique, or by the connection of a strategic resource that came to light.
BuildTypes CvLaborPower::ChooseAutomaticBuild(CvPlot* pPlot, int& iStep) const
{
	iStep = NO_STEP;
	if(!IsEnabled() || !IsOwnLand(pPlot) || pPlot->isCity() || pPlot->isMountain() || pPlot->isImpassable() || IsLeftAlone(pPlot))
		return NO_BUILD;

	const WorkerBuilds& w = GetWorkerBuilds(GetWorkerUnit());
	BuildTypes eBuild = NO_BUILD;
	bool bResource = false;
	bool bRebuild = false;
	bool bClear = false;
	bool bSea = false;
	const FeatureTypes eFeature = pPlot->getFeatureType();
	const ResourceTypes eResource = pPlot->getResourceType(m_pPlayer->getTeam());
	if(pPlot->IsImprovementPillaged() || pPlot->IsRoutePillaged())
	{
		if(m_pPlayer->canBuild(pPlot, w.eRepair))
			eBuild = w.eRepair;
	}
	if(eBuild == NO_BUILD && pPlot->getImprovementType() != NO_IMPROVEMENT)
	{
		// Never reopen a connected resource, a special improvement or a tile
		// whose provenance is unknown (old save, new owner, script, unit).
		if(!pPlot->m_bAutomaticTerrain || pPlot->IsImprovementPillaged() || pPlot->IsRoutePillaged())
			return NO_BUILD;
		if(eResource != NO_RESOURCE)
		{
			if(GC.getResourceInfo(eResource)->getResourceUsage() != RESOURCEUSAGE_STRATEGIC
				|| GC.getImprovementInfo(pPlot->getImprovementType())->IsImprovementResourceTrade(eResource))
				return NO_BUILD;
			bRebuild = true;
		}
		else
		{
			eBuild = GetUniqueBuild(pPlot, eResource);
			if(eBuild == NO_BUILD)
				return NO_BUILD;
		}
	}
	if(eBuild == NO_BUILD && eFeature != NO_FEATURE && eFeature == (FeatureTypes)GC.getNUKE_FEATURE() && m_pPlayer->canBuild(pPlot, w.eFallout))
		eBuild = w.eFallout;
	if(eBuild == NO_BUILD && eResource != NO_RESOURCE)
	{
		// without the technology the tile waits for its own improvement
		int iBest = MAX_INT;
		const std::vector<BuildTypes>& aeBuilds = w.aaResourceBuilds[eResource];
		for(uint i = 0; i < aeBuilds.size(); i++)
		{
			if(!m_pPlayer->canBuild(pPlot, aeBuilds[i]))
				continue;
			const int iTime = pPlot->getBuildTime(aeBuilds[i], m_pPlayer->GetID());
			if(iTime < iBest)
			{
				iBest = iTime;
				eBuild = aeBuilds[i];
			}
		}
		// A unique may itself connect the resource (e.g. a Shoshone tipi).
		// Keep the normal wait for a known connector. Never put a Moai over it.
		if(eBuild == NO_BUILD)
			eBuild = GetUniqueBuild(pPlot, eResource);
		if(eBuild == NO_BUILD && (bRebuild || !aeBuilds.empty()))
			return NO_BUILD;
		bResource = eBuild != NO_BUILD && GC.getResourceInfo(eResource)->getResourceUsage() != RESOURCEUSAGE_BONUS;
	}
	if(eBuild == NO_BUILD && eResource == NO_RESOURCE)
		eBuild = GetUniqueBuild(pPlot, NO_RESOURCE);
	if(eBuild == NO_BUILD)
	{
		eBuild = GetTerrainBuild(pPlot, eResource != NO_RESOURCE, bClear);
		bSea = eBuild != NO_BUILD && pPlot->isWater();
	}
	if(!IsBuildDomainValid(pPlot, eBuild) || (pPlot->isWater() && !CanWorkAtSea()))
		return NO_BUILD;

	const bool bRepair = GC.getBuildInfo(eBuild)->isRepair();
	CvCity* pCity = pPlot->getWorkingCity();
	if(pCity != NULL && pCity->getOwner() == m_pPlayer->GetID())
	{
		if(pCity->IsRazing())
			return NO_BUILD;
		if(bClear) iStep = STEP_CLEAR;
		else if(bSea) iStep = STEP_SEA;
		else if((pCity->IsPuppet() || pCity->IsOccupied()) && (bResource || bRepair)) iStep = STEP_NEW_LAND;
		else if(pCity->GetCityCitizens()->IsForcedWorkingPlot(pPlot)) iStep = STEP_LOCKED;
		else if(pCity->GetCityCitizens()->IsWorkingPlot(pPlot)) iStep = STEP_WORKED;
		else iStep = bResource ? STEP_RESOURCE : STEP_REST;
		return eBuild;
	}
	// no city can work this tile: only its resource is worth a laborer
	const CvCity* pNearest = GetSiteCity(pPlot);
	if(pNearest == NULL || pNearest->IsRazing())
		return NO_BUILD;
	if(!bResource && !(bRepair && (pPlot->getRouteType() != NO_ROUTE || (eResource != NO_RESOURCE && GC.getResourceInfo(eResource)->getResourceUsage() != RESOURCEUSAGE_BONUS))))
		return NO_BUILD;
	iStep = STEP_RESOURCE;
	return eBuild;
}

// The city whose laborers care for a tile: the one that can work it, or the nearest
CvCity* CvLaborPower::GetSiteCity(const CvPlot* pPlot) const
{
	CvCity* pBest = pPlot->getWorkingCity();
	if(pBest != NULL && pBest->getOwner() == m_pPlayer->GetID())
		return pBest;
	pBest = NULL;
	int iBest = MAX_INT;
	int iLoop;
	for(CvCity* pCity = m_pPlayer->firstCity(&iLoop); pCity != NULL; pCity = m_pPlayer->nextCity(&iLoop))
	{
		const int iDistance = plotDistance(pCity->getX(), pCity->getY(), pPlot->getX(), pPlot->getY());
		if(iDistance < iBest)
		{
			iBest = iDistance;
			pBest = pCity;
		}
	}
	return pBest;
}

// The city whose laborers do the work on a tile. In own land it is the city of the tile. Outside it is the one that has laborers there
// already, or the nearest in reach that has as many as the tile needs, busy or not: one city alone sends them all
const CvCity* CvLaborPower::GetSupplier(const CvPlot* pPlot, BuildTypes eBuild, const char** pszWhy) const
{
	if(IsOwnLand(pPlot))
		return GetSiteCity(pPlot);
	const std::map<int, Site>::const_iterator it = m_kSites.find(pPlot->GetPlotIndex());
	const CvCity* pBest = it != m_kSites.end() && it->second.eBuild == eBuild ? m_pPlayer->getCity(it->second.iCity) : NULL;
	if(pBest != NULL)
		return pBest;
	const int iNeed = GetNeed(pPlot, eBuild);
	int iBest = MAX_INT;
	bool bInReach = false;
	int iLoop;
	for(const CvCity* pCity = m_pPlayer->firstCity(&iLoop); pCity != NULL; pCity = m_pPlayer->nextCity(&iLoop))
	{
		const int iDistance = plotDistance(pCity->getX(), pCity->getY(), pPlot->getX(), pPlot->getY());
		const bool bBetter = pCity->GetLaborPower() >= iNeed && (iDistance < iBest || (iDistance == iBest && pCity->GetID() < pBest->GetID()));
		if((!bBetter && bInReach) || !IsInReach(pCity->plot(), pPlot, GetMaxDistanceOutside()))
			continue;
		bInReach = true;
		if(!bBetter)
			continue;
		iBest = iDistance;
		pBest = pCity;
	}
	if(pBest == NULL && pszWhy != NULL)
		*pszWhy = bInReach ? "TXT_KEY_LABOR_POWER_WHY_TOO_FEW" : "TXT_KEY_LABOR_POWER_WHY_TOO_FAR";
	return pBest;
}

// Work of one laborer in a turn: the speed of the player's worker unit with all its bonuses
int CvLaborPower::GetRate(BuildTypes eBuild, const CvCity* pCity, int iTurn) const
{
	CvUnitEntry* pkUnit = GC.getUnitInfo(GetWorkerUnit());
	int iRate = pkUnit != NULL ? pkUnit->GetWorkRate() : 100;

	const int iSpeed = 100 + m_pPlayer->getWorkerSpeedModifier() + m_pPlayer->GetPlayerTraits()->GetWorkerSpeedModifier() + Sum(BONUS_SPEED, eBuild);
	iRate = iRate * std::max(0, iSpeed) / 100;

	int iBuild = 100 + m_pPlayer->getBuildSpeedModifier(eBuild);
	if(MOD_POLICY_NEW_EFFECT_FOR_SP && GC.getBuildInfo(eBuild)->IsWater())
		iBuild += m_pPlayer->getWaterBuildSpeedModifier();
	iRate = iRate * std::max(0, iBuild) / 100;

	if(pCity != NULL && iTurn - pCity->getGameTurnAcquired() < GetNewCityTurns())
		iRate = iRate * std::max(0, 100 + Sum(BONUS_NEW_CITY_SPEED)) / 100;

	// the computer gets a share of the bonus that its workers have on this difficulty
	if(!m_pPlayer->isHuman() && !m_pPlayer->IsAITeammateOfHuman() && !m_pPlayer->isBarbarian())
		iRate = iRate * std::max(0, 100 + GC.getGame().getHandicapInfo().getAIWorkRateModifier() * GetAIBonusShare() / 100) / 100;
	return IsEnabled() ? iRate * s_iWorkPercent / 100 : iRate;
}

// Arrival offsets are relative to iStart, the first possible work turn.
// Jump from arrival to arrival (or the end of the new-city bonus). This
// also covers a long journey without a loop over every turn of the trip.
int CvLaborPower::GetTurnsWith(CvPlot* pPlot, BuildTypes eBuild, std::vector<int> aiArrival, int iStart) const
{
	const int iNeed = GetNeed(pPlot, eBuild);
	if((int)aiArrival.size() < iNeed)
		return -1;
	std::sort(aiArrival.begin(), aiArrival.end());
	const CvCity* pCity = IsOwnLand(pPlot) ? GetSiteCity(pPlot) : NULL;
	const int iBonusEnds = pCity ? pCity->getGameTurnAcquired() + GetNewCityTurns() - iStart : -1;
	const int iDone = pPlot->getBuildProgress(eBuild);
	int iLeft = std::max(1, pPlot->getBuildTime(eBuild, m_pPlayer->GetID()) - iDone);
	bool bNew = iDone == 0;
	int iDelay = aiArrival[iNeed - 1];
	int iWorking = 0;
	while(iDelay >= 0 && iDelay < MAX_INT - iStart)
	{
		while(iWorking < (int)aiArrival.size() && aiArrival[iWorking] <= iDelay)
			iWorking++;
		int iNext = iWorking < (int)aiArrival.size() ? aiArrival[iWorking] : MAX_INT;
		if(iBonusEnds > iDelay)
			iNext = std::min(iNext, iBonusEnds);
		const int iRate = GetRate(eBuild, pCity, iStart + iDelay);
		const int iStep = WorkThisTurn(iRate, iWorking, iNeed, false);
		if(iStep > 0)
		{
			iLeft -= WorkThisTurn(iRate, iWorking, iNeed, bNew);
			bNew = false;
			const int iTurns = 1 + (iLeft > 0 ? (iLeft - 1) / iStep + 1 : 0);
			if(iTurns <= iNext - iDelay)
				return iDelay + iTurns;
			iLeft -= (iNext - iDelay - 1) * iStep;
		}
		iDelay = iNext;
	}
	return -1;
}

int CvLaborPower::GetTurns(CvPlot* pPlot, BuildTypes eBuild, int iLaborers) const
{
	return iLaborers > 0 ? GetTurnsWith(pPlot, eBuild, std::vector<int>(iLaborers, 0), Now() + 1) : -1;
}

//	--------------------------------------------------------------------------------
//	Roads
//	--------------------------------------------------------------------------------
bool CvLaborPower::NeedsRoad(const CvPlot* pPlot, RouteTypes eRoute) const
{
	if(pPlot->isCity())
		return false;
	if(pPlot->getRouteType() == NO_ROUTE || pPlot->IsRoutePillaged())
		return true;
	return GC.getRouteInfo(pPlot->getRouteType())->getValue() < GC.getRouteInfo(eRoute)->getValue();
}

BuildTypes CvLaborPower::GetRoadBuild(const CvPlot* pPlot, RouteTypes eRoute) const
{
	const WorkerBuilds& w = GetWorkerBuilds(GetWorkerUnit());
	// a broken road of the same kind is repaired, unless a broken improvement would be repaired first
	if(pPlot->IsRoutePillaged() && !pPlot->IsImprovementPillaged() && GC.getRouteInfo(pPlot->getRouteType())->getValue() >= GC.getRouteInfo(eRoute)->getValue())
		return w.eRepair;
	for(uint i = 0; i < w.abBuild.size(); i++)
		if(w.abBuild[i] && GC.getBuildInfo((BuildTypes)i)->getRoute() == eRoute) return (BuildTypes)i;
	return NO_BUILD;
}

RouteTypes CvLaborPower::GetUsableRoute(RouteTypes eRoute) const
{
	const RouteTypes eBest = m_pPlayer->getBestRoute();
	if(eBest == NO_ROUTE || eRoute == NO_ROUTE || eRoute >= GC.getNumRouteInfos() || GC.getRouteInfo(eRoute) == NULL)
		return eBest;
	return GC.getRouteInfo(eRoute)->getValue() <= GC.getRouteInfo(eBest)->getValue() ? eRoute : eBest;
}

bool CvLaborPower::FindRoad(CvPlot* pFrom, CvPlot* pTo, RouteTypes eRoute, std::vector<int>& aiPlots) const
{
	const int iFlags = m_pPlayer->GetID() | ((eRoute + 1) << 8) | PATH_BUILD_ROUTE_BY_LABOR_POWER;
	// through the land of a city-state without open borders only if there is no other way
	if(!GC.GetBuildRouteFinder().GeneratePath(pFrom->getX(), pFrom->getY(), pTo->getX(), pTo->getY(), iFlags)
		&& (IsAI() || !GC.GetBuildRouteFinder().GeneratePath(pFrom->getX(), pFrom->getY(), pTo->getX(), pTo->getY(), iFlags | PATH_BUILD_ROUTE_CITY_STATES)))
		return false;
	for(CvAStarNode* pNode = GC.GetBuildRouteFinder().GetLastNode(); pNode != NULL; pNode = pNode->m_pParent)
	{
		const CvPlot* pPlot = GC.getMap().plotCheckInvalid(pNode->m_iX, pNode->m_iY);
		if(pPlot != NULL && !pPlot->isCity())
			aiPlots.push_back(pPlot->GetPlotIndex());
	}
	std::reverse(aiPlots.begin(), aiPlots.end());
	return true;
}

const char* CvLaborPower::PreviewRoad(const std::vector<CvPlot*>& apPoints, RouteTypes eRoute, RoadPreview& r) const
{
	r.aiPlots.clear();
	r.iTiles = r.iUpkeep = r.iOwn = r.iNeutral = r.iEnemy = 0;
	r.iTurns = r.iPoint = -1;
	r.eEnemy = NO_PLAYER;
	r.eRoute = NO_ROUTE;
	if(!IsEnabled() || m_pPlayer->getNumCities() == 0)
		return "TXT_KEY_LABOR_POWER_WHY_NO_LABOR_POWER";
	eRoute = r.eRoute = GetUsableRoute(eRoute);
	if(eRoute == NO_ROUTE)
		return "TXT_KEY_LABOR_POWER_WHY_NO_ROAD_TECH";
	if(apPoints.size() < 2)
		return "TXT_KEY_LABOR_POWER_WHY_NO_PATH";
	const TeamTypes eTeam = m_pPlayer->getTeam();
	std::set<int> kPlots;
	for(uint i = 0; i < apPoints.size(); i++)
	{
		CvPlot* pPoint = apPoints[i];
		r.iPoint = (int)i;
		if(pPoint == NULL || (i > 0 && pPoint == apPoints[i - 1]) || !pPoint->isRevealed(eTeam) || pPoint->isWater() || pPoint->isImpassable() || (pPoint->isMountain() && !pPoint->isCity()))
			return "TXT_KEY_LABOR_POWER_WHY_NO_PATH";
		const bool bClosed = pPoint->isOwned() && !IsOwnLand(pPoint) && !IsEnemyLand(pPoint) && !IsSpecialAccess(pPoint) && !IsMinorLandForRoads(pPoint);
		if(i == 0 && bClosed)
			return "TXT_KEY_LABOR_POWER_WHY_NO_WAR";
		std::vector<int> aiPart;
		if(i > 0 && !FindRoad(apPoints[i - 1], pPoint, eRoute, aiPart))
			return bClosed ? "TXT_KEY_LABOR_POWER_WHY_NO_WAR" : "TXT_KEY_LABOR_POWER_WHY_NO_PATH";
		for(uint j = 0; j < aiPart.size(); j++)
			if(kPlots.insert(aiPart[j]).second) r.aiPlots.push_back(aiPart[j]);
	}
	r.iPoint = -1;

	const int iUpkeep = GC.getRouteInfo(eRoute)->GetGoldMaintenance();
	std::map<int, RoadShare> kShares;		// an estimate: all laborers of a city work on its tiles of the road
	bool bKnown = true;
	for(uint i = 0; i < r.aiPlots.size(); i++)
	{
		CvPlot* pPlot = PlotOf(r.aiPlots[i]);
		if(!NeedsRoad(pPlot, eRoute))
			continue;
		const BuildTypes eBuild = GetRoadBuild(pPlot, eRoute);
		if(!IsBuildDomainValid(pPlot, eBuild))
			return "TXT_KEY_LABOR_POWER_WHY_CANNOT_BUILD";
		r.iTiles++;
		if(IsOwnLand(pPlot)) r.iOwn++;
		else if(IsEnemyLand(pPlot))
		{
			r.iEnemy++;
			if(r.eEnemy == NO_PLAYER) r.eEnemy = pPlot->getOwner();
		}
		else r.iNeutral++;
		// the owner of the land pays, outside of all borders the builder does
		if(IsOwnLand(pPlot) || !pPlot->isOwned())
		{
			const bool bPaid = pPlot->getRouteType() != NO_ROUTE && pPlot->GetPlayerResponsibleForRoute() == m_pPlayer->GetID();
			r.iUpkeep += iUpkeep - (bPaid ? GC.getRouteInfo(pPlot->getRouteType())->GetGoldMaintenance() : 0);
		}
		const int iNeed = GetNeed(pPlot, eBuild);
		const int iTurns = GetTurns(pPlot, eBuild, iNeed);
		if(iTurns < 0)
			return "TXT_KEY_LABOR_POWER_WHY_CANNOT_BUILD";
		const CvCity* pCity = GetSupplier(pPlot, eBuild);
		if(pCity == NULL || (IsEnemyLand(pPlot) && GetEnemyLandCap(pPlot->getOwner()) < iNeed))
		{
			bKnown = false;
			continue;
		}
		RoadShare& kShare = kShares[pCity->GetID()];
		kShare.iWork += iTurns * 100 / std::max(1, pCity->GetLaborPower() / iNeed);
		kShare.iLongest = std::max(kShare.iLongest, iTurns);
		if(!IsOwnLand(pPlot))
			kShare.iTravel = GetTravelTurns();
	}
	if(r.iTiles == 0)
		return "TXT_KEY_LABOR_POWER_WHY_ROAD_EXISTS";
	r.iUpkeep = r.iUpkeep * std::max(0, 100 + m_pPlayer->GetRouteGoldMaintenanceMod()) / 100 * m_pPlayer->getHandicapInfo().getRouteCostPercent() / 100;

	// The road can be planned, but nobody can say when it is done without a city for every tile and enough units in the land of the enemy
	if(!bKnown)
		return NULL;
	for(std::map<int, RoadShare>::const_iterator it = kShares.begin(); it != kShares.end(); ++it)
		r.iTurns = std::max(r.iTurns, it->second.iTravel + std::max(it->second.iLongest, (it->second.iWork + 99) / 100));
	return NULL;
}

//	--------------------------------------------------------------------------------
//	Orders
//	--------------------------------------------------------------------------------
bool CvLaborPower::Done()
{
	Assign(Now() + 1);
	return true;
}

bool CvLaborPower::OrderBuild(CvPlot* pPlot, BuildTypes eBuild)
{
	if(WhyNotBuild(pPlot, eBuild) != NULL)
		return false;
	UpdateLaborers();
	const int iPlot = pPlot->GetPlotIndex();
	int iRank = GetNextRank();
	for(uint i = 0; i < m_aOrders.size(); i++)
	{
		if(m_aOrders[i].iPlot != iPlot)
			continue;
		if(m_aOrders[i].eBuild == eBuild)
			return true;
		iRank = m_aOrders[i].iRank;		// something else on the same tile keeps its place
		m_aOrders.erase(m_aOrders.begin() + i);
		break;
	}
	std::map<int, Site>::iterator it = m_kSites.find(iPlot);
	if(it != m_kSites.end() && it->second.eBuild != eBuild)
		DropSite(iPlot);
	Order kOrder;
	kOrder.iPlot = iPlot;
	kOrder.eBuild = eBuild;
	kOrder.iRank = iRank;
	kOrder.szStopped = NULL;
	m_aOrders.push_back(kOrder);
	return Done();
}

bool CvLaborPower::CancelOrder(CvPlot* pPlot)
{
	if(!IsEnabled() || pPlot == NULL)
		return false;
	UpdateLaborers();
	const int iPlot = pPlot->GetPlotIndex();
	for(uint i = 0; i < m_aOrders.size(); i++)
	{
		if(m_aOrders[i].iPlot != iPlot)
			continue;
		m_aOrders.erase(m_aOrders.begin() + i);
		DropSite(iPlot);
		return Done();
	}
	return false;
}

bool CvLaborPower::LeaveAlone(CvPlot* pPlot, bool bLeave)
{
	if(!IsEnabled() || pPlot == NULL || !pPlot->isRevealed(m_pPlayer->getTeam()) || IsLeftAlone(pPlot) == bLeave)
		return false;
	UpdateLaborers();
	const int iPlot = pPlot->GetPlotIndex();
	if(bLeave)
	{
		m_kLeftAlone.insert(iPlot);
		std::map<int, Site>::iterator it = m_kSites.find(iPlot);
		if(it != m_kSites.end() && !IsClosed(it->second.iStep))
			DropSite(iPlot);
	}
	else
		m_kLeftAlone.erase(iPlot);
	return Done();
}

// Every order moves inside its own list. In the one of the roads up and down go one step. A road that is not urgent becomes urgent
// when it moves up out of the last part, and an urgent one moves down into it. Orders for a tile never do
bool CvLaborPower::MoveOrder(CvPlot* pPlot, int iRoad, int iMove)
{
	if(!IsEnabled() || (iMove != MOVE_TOP && iMove != MOVE_UP && iMove != MOVE_DOWN && iMove != MOVE_BOTTOM))
		return false;
	for(uint i = 0; iRoad < 0 && pPlot != NULL && i < m_aOrders.size(); i++)
	{
		const int iCity = m_aOrders[i].iPlot == pPlot->GetPlotIndex() ? GetOrderCity(m_aOrders[i]) : -1;
		if(iCity < 0)
			continue;
		std::map<int, std::vector<int> > kLists;
		GetLists(kLists);
		std::vector<int> aiOrders = kLists[iCity], aiRanks;
		for(uint j = 0; j < aiOrders.size(); j++)
			aiRanks.push_back(m_aOrders[aiOrders[j]].iRank);
		const int iAt = (int)(std::find(aiOrders.begin(), aiOrders.end(), (int)i) - aiOrders.begin());
		const int iLast = (int)aiOrders.size() - 1;
		const int iTo = iMove == MOVE_TOP ? 0 : (iMove == MOVE_BOTTOM ? iLast : iAt + iMove);
		if(iTo == iAt || iTo < 0 || iTo > iLast)
			return false;
		UpdateLaborers();
		aiOrders.erase(aiOrders.begin() + iAt);
		aiOrders.insert(aiOrders.begin() + iTo, (int)i);
		for(uint j = 0; j < aiOrders.size(); j++)
			m_aOrders[aiOrders[j]].iRank = aiRanks[j];
		return Done();
	}
	std::vector<QueueItem> aQueue;
	GetQueue(aQueue);
	int iAt = -1, iUrgent = 0;
	for(uint i = 0; i < aQueue.size(); i++)
	{
		const QueueItem& k = aQueue[i];
		if(!k.bLater) iUrgent++;
		if(iRoad >= 0 ? k.bRoad && m_aRoads[k.iIndex].iID == iRoad : !k.bRoad && pPlot != NULL && m_aOrders[k.iIndex].iPlot == pPlot->GetPlotIndex())
			iAt = (int)i;
	}
	if(iAt < 0)
		return false;
	QueueItem kItem = aQueue[iAt];
	int iTo;		// the place after the item was taken out
	if(iMove == MOVE_TOP)
	{
		iTo = 0;
		kItem.bLater = false;
	}
	else if(iMove == MOVE_BOTTOM)
	{
		iTo = kItem.bRoad ? (int)aQueue.size() - 1 : iUrgent - 1;
		kItem.bLater = kItem.bRoad;
	}
	else if(iMove == MOVE_UP && kItem.bLater && iAt == iUrgent)
	{
		iTo = iAt;
		kItem.bLater = false;
	}
	else if(iMove == MOVE_DOWN && !kItem.bLater && iAt == iUrgent - 1)
	{
		iTo = iAt;
		if(!kItem.bRoad)
			return false;
		kItem.bLater = true;
	}
	else
		iTo = iAt + iMove;
	if(iTo < 0 || iTo >= (int)aQueue.size() || (iTo == iAt && kItem.bLater == aQueue[iAt].bLater))
		return false;

	UpdateLaborers();
	std::vector<int> aiRanks;
	for(uint i = 0; i < aQueue.size(); i++)
		aiRanks.push_back(aQueue[i].iRank);
	std::sort(aiRanks.begin(), aiRanks.end());
	aQueue.erase(aQueue.begin() + iAt);
	aQueue.insert(aQueue.begin() + iTo, kItem);
	for(uint i = 0; i < aQueue.size(); i++)
		(aQueue[i].bRoad ? m_aRoads[aQueue[i].iIndex].iRank : m_aOrders[aQueue[i].iIndex].iRank) = aiRanks[i];
	if(kItem.bRoad)
		m_aRoads[kItem.iIndex].bUrgent = !kItem.bLater;
	UpdateSites();
	return Done();
}

// Idle laborers first, then those with the least important work
void CvLaborPower::ChooseToSend(int iCity, int iCount, std::vector<int>& aiLaborers) const
{
	std::vector< std::pair<int, std::pair<int, int> > > aRanks;
	for(uint i = 0; i < m_aLaborers.size(); i++)
	{
		const Laborer& c = m_aLaborers[i];
		if(c.iCity == iCity && !c.bLost)
			aRanks.push_back(std::make_pair(-GetStep(c), std::make_pair(c.iFree, (int)i)));
	}
	std::sort(aRanks.begin(), aRanks.end());
	for(int i = 0; i < (int)aRanks.size() && i < iCount; i++)
		aiLaborers.push_back(aRanks[i].second.second);
}

int CvLaborPower::GetToGive(const CvCity* pCity) const
{
	std::vector<int> aiLaborers;
	ChooseToSend(pCity->GetID(), MAX_INT, aiLaborers);
	return std::max(0, std::min((int)aiLaborers.size(), pCity->GetLaborPower() - 1));
}

int CvLaborPower::CountWorkingToSend(const CvCity* pCity, int iCount) const
{
	std::vector<int> aiLaborers;
	ChooseToSend(pCity->GetID(), iCount, aiLaborers);
	int iWorking = 0;
	for(uint i = 0; i < aiLaborers.size(); i++)
		if(m_aLaborers[aiLaborers[i]].iPlot >= 0) iWorking++;
	return iWorking;
}

const char* CvLaborPower::WhyNotTransfer(const CvCity* pFrom, const CvCity* pTo, int iCount) const
{
	if(!IsEnabled() || iCount < 1 || (pFrom != NULL && pFrom->getOwner() != m_pPlayer->GetID()) || (pTo != NULL && pTo->getOwner() != m_pPlayer->GetID()))
		return "TXT_KEY_LABOR_POWER_WHY_NO_LABOR_POWER";
	if(pFrom == pTo)
		return "TXT_KEY_LABOR_POWER_WHY_SAME_CITY";
	if(pFrom != NULL && pFrom->GetLaborPower() < 1)
		return "TXT_KEY_LABOR_POWER_WHY_NO_LABOR_POWER";
	if(pFrom != NULL && iCount >= pFrom->GetLaborPower())
		return "TXT_KEY_LABOR_POWER_WHY_KEEP_ONE";
	if(pFrom != NULL && iCount > GetToGive(pFrom))
		return "TXT_KEY_LABOR_POWER_WHY_ALL_MISSING";
	if(pTo != NULL && pTo->IsRazing())
		return "TXT_KEY_LABOR_POWER_WHY_RAZING";
	return pTo != NULL && iCount > GetRoom(pTo) ? "TXT_KEY_LABOR_POWER_WHY_CITY_FULL" : NULL;
}

bool CvLaborPower::SendLaborers(CvCity* pFrom, CvCity* pTo, int iCount)
{
	if(!IsEnabled() || pFrom == NULL || pTo == NULL)
		return false;
	UpdateLaborers();
	if(WhyNotTransfer(pFrom, pTo, iCount) != NULL)
		return false;
	std::vector<int> aiLaborers;
	ChooseToSend(pFrom->GetID(), iCount, aiLaborers);
	for(uint i = 0; i < aiLaborers.size(); i++)
	{
		Release(aiLaborers[i]);
		m_aLaborers[aiLaborers[i]].iCity = -1;
	}
	pFrom->ChangeLaborPower(-iCount);
	const Transfer kTransfer = {pFrom->GetID(), pTo->GetID(), iCount, Now() + GetTransferTurns()};
	m_aTransfers.push_back(kTransfer);
	UpdateLaborers();		// without a way to go they are there at once
	return Done();
}

int CvLaborPower::PlanRoad(const std::vector<CvPlot*>& apPoints, RouteTypes eRoute, bool bUrgent)
{
	RoadPreview kPreview;
	if(PreviewRoad(apPoints, eRoute, kPreview) != NULL)
		return -1;
	UpdateLaborers();
	RoadPlan kPlan;
	kPlan.iID = m_iNextRoad++;
	kPlan.eRoute = GetUsableRoute(eRoute);
	kPlan.bUrgent = bUrgent;
	kPlan.aiPlots = kPreview.aiPlots;
	for(uint i = 0; i < apPoints.size(); i++)
		kPlan.aiPoints.push_back(apPoints[i]->GetPlotIndex());
	kPlan.iRank = GetNextRank();
	kPlan.szStopped = NULL;
	m_aRoads.push_back(kPlan);
	Done();
	return kPlan.iID;
}

bool CvLaborPower::CancelRoad(int iID)
{
	if(!IsEnabled())
		return false;
	UpdateLaborers();
	for(uint i = 0; i < m_aRoads.size(); i++)
	{
		if(m_aRoads[i].iID != iID)
			continue;
		const std::vector<int> aiPlots = m_aRoads[i].aiPlots;
		m_aRoads.erase(m_aRoads.begin() + i);
		for(uint j = 0; j < aiPlots.size(); j++)
		{
			std::map<int, Site>::iterator it = m_kSites.find(aiPlots[j]);
			if(it != m_kSites.end() && (it->second.iStep == STEP_ROAD || it->second.iStep == STEP_URGENT_ROAD))
				DropSite(aiPlots[j]);
		}
		return Done();
	}
	return false;
}

//	--------------------------------------------------------------------------------
//	Numbers for the screen
//	--------------------------------------------------------------------------------
bool CvLaborPower::IsLeftAlone(const CvPlot* pPlot) const
{
	return !m_kLeftAlone.empty() && m_kLeftAlone.find(pPlot->GetPlotIndex()) != m_kLeftAlone.end();
}

void CvLaborPower::GetAvailable(const CvCity* pCity, CvPlot* pPlot, BuildTypes eBuild, std::vector<int>& aiTurns) const
{
	const int iCity = pCity->GetID();
	const int iPlot = pPlot->GetPlotIndex();
	const int iTurn = Now() + 1;
	const int iList = IsOwnLand(pPlot) ? iCity : -1;
	Positions kPositions;
	GetPositions(kPositions);
	const Positions::const_iterator it = kPositions.find(iPlot);
	const int iPosition = it != kPositions.end() && it->second.iList == iList ? it->second.iPlace : MAX_INT;
	std::vector<Candidate> aCandidates;
	CollectCandidates(iCity, pPlot, true, iTurn, iList, iPosition, kPositions, aCandidates);
	std::set<int> kNow;
	for(uint i = 0; i < aCandidates.size(); i++)
	{
		aiTurns.push_back(aCandidates[i].iTurns);
		kNow.insert(aCandidates[i].iLaborer);
	}
	// The others: those that are there, finish something else first, come home or come from another city
	for(uint i = 0; i < m_aLaborers.size(); i++)
	{
		Laborer c = m_aLaborers[i];
		if(c.iCity != iCity || kNow.find((int)i) != kNow.end())
			continue;
		const int iWait = std::max(0, c.iPlot < 0 || c.iPlot == iPlot ? c.iFree - iTurn : GetSiteTurnsLeft(c.iPlot));
		Leave(c);
		aiTurns.push_back(iWait + (m_aLaborers[i].iPlot == iPlot ? 0 : GetTravel(c, pPlot)));
	}
	const Laborer kNew = {iCity, -1, 0, -1, -1, -1, false};
	for(uint i = 0; i < m_aTransfers.size(); i++)
		if(GetGoal(m_aTransfers[i]) == pCity) aiTurns.insert(aiTurns.end(), m_aTransfers[i].iCount, std::max(0, m_aTransfers[i].iArrival - iTurn) + GetTravel(kNew, pPlot));
	std::sort(aiTurns.begin(), aiTurns.end());
	aiTurns.resize(std::min((int)aiTurns.size(), IsOwnLand(pPlot) ? GetMaxOnTile() : GetNeed(pPlot, eBuild)));
}

void CvLaborPower::GetSiteLaborers(int iPlot, int iTurn, int& iWorking, int& iComing, int& iArrival) const
{
	iWorking = iComing = 0;
	iArrival = Now();
	for(uint i = 0; i < m_aLaborers.size(); i++)
	{
		const Laborer& c = m_aLaborers[i];
		if(c.iPlot != iPlot)
			continue;
		if(c.iFree <= iTurn)
			iWorking++;
		else
		{
			iComing++;
			iArrival = std::max(iArrival, c.iFree);
		}
	}
}

int CvLaborPower::GetSiteTurnsLeft(int iPlot) const
{
	const std::map<int, Site>::const_iterator it = m_kSites.find(iPlot);
	if(it == m_kSites.end())
		return -1;
	std::vector<int> aiArrival;
	for(uint i = 0; i < m_aLaborers.size(); i++)
		if(m_aLaborers[i].iPlot == iPlot) aiArrival.push_back(std::max(0, m_aLaborers[i].iFree - Now() - 1));
	return GetTurnsWith(PlotOf(iPlot), it->second.eBuild, aiArrival, Now() + 1);
}

void CvLaborPower::CountLaborers(std::map<int, CityCount>& kCities) const
{
	int iLoop;
	for(const CvCity* pCity = m_pPlayer->firstCity(&iLoop); pCity != NULL; pCity = m_pPlayer->nextCity(&iLoop))
	{
		const CityCount n = {pCity->GetLaborPower(), 0, 0, 0, 0, GetIncoming(pCity->GetID())};
		kCities[pCity->GetID()] = n;
	}
	for(uint i = 0; i < m_aLaborers.size(); i++)
	{
		const Laborer& c = m_aLaborers[i];
		const std::map<int, CityCount>::iterator it = kCities.find(c.iCity);
		if(it == kCities.end())
			continue;
		if(c.bLost) it->second.iMissing++;
		else if(c.iFree > Now() + 1) it->second.iTravelling++;
		else if(c.iPlot >= 0) it->second.iWorking++;
	}
	for(std::map<int, CityCount>::iterator it = kCities.begin(); it != kCities.end(); ++it)
		it->second.iIdle = std::max(0, it->second.iLaborers - it->second.iWorking - it->second.iTravelling - it->second.iMissing);
}

void CvLaborPower::CountWaiting(std::map<int, Waiting>& kCities, int iOnlyCity) const
{
	CityJobs kJobs;
	CollectJobs(kJobs, Now() + 1, iOnlyCity);
	for(CityJobs::const_iterator it = kJobs.begin(); it != kJobs.end(); ++it)
	{
		Waiting& n = kCities[it->first];
		for(uint i = 0; i < it->second.size(); i++)
		{
			const Job& j = it->second[i];
			if(!j.aiArrival.empty())
				continue;
			n.iAll++;
			if(j.bRepair) n.iRepair++;
			else if(j.iStep == STEP_NEW_LAND) n.iNewLand++;
			else if(j.iStep == STEP_LOCKED) n.iLocked++;
			else if(j.iStep == STEP_WORKED) n.iWorked++;
			else if(j.iStep == STEP_RESOURCE) n.iResource++;
			else n.iRest++;
			if(j.iStep == STEP_SEA) n.iSea++;
		}
	}
	for(uint i = 0; i < m_aOrders.size(); i++)
	{
		const Order& o = m_aOrders[i];
		CvPlot* pPlot = PlotOf(o.iPlot);
		const CvCity* pCity = GetSupplier(pPlot, o.eBuild);
		if(pCity != NULL && (iOnlyCity < 0 || pCity->GetID() == iOnlyCity) && m_kSites.find(o.iPlot) == m_kSites.end() && WhyStopped(pPlot, o.eBuild, STEP_ORDER) == NULL)
			kCities[pCity->GetID()].iOrders++;
	}
}

bool CvLaborPower::IsNeedsRoad(int iPlot, RouteTypes eRoute) const
{
	return NeedsRoad(PlotOf(iPlot), eRoute);
}

bool CvLaborPower::SuggestRoad(CvCity* pCity, CvPlot*& pFrom, RoadPreview& kPreview) const
{
	pFrom = NULL;
	if(IsLinked(pCity))
		return false;
	int iBest = MAX_INT;
	int iLoop;
	for(CvCity* pOther = m_pPlayer->firstCity(&iLoop); pOther != NULL; pOther = m_pPlayer->nextCity(&iLoop))
	{
		const int iDistance = plotDistance(pCity->getX(), pCity->getY(), pOther->getX(), pOther->getY());
		if(IsLinked(pOther) && pOther->plot()->getArea() == pCity->plot()->getArea() && iDistance < iBest)
		{
			iBest = iDistance;
			pFrom = pOther->plot();
		}
	}
	std::vector<CvPlot*> apPoints(1, pFrom);
	apPoints.push_back(pCity->plot());
	return pFrom != NULL && PreviewRoad(apPoints, NO_ROUTE, kPreview) == NULL;
}

//	--------------------------------------------------------------------------------
//	Rewards
//	--------------------------------------------------------------------------------
CvCity* CvLaborPower::GetRewardCity(const CvPlot* pNear) const
{
	CvCity* pBest = NULL;
	bool bBestRoom = false;
	int iBest = MAX_INT;
	int iLoop;
	for(CvCity* pCity = m_pPlayer->firstCity(&iLoop); pCity != NULL; pCity = m_pPlayer->nextCity(&iLoop))
	{
		if(pCity->IsRazing())
			continue;
		const bool bRoom = GetRoom(pCity) > 0;
		const int iDistance = plotDistance(pNear->getX(), pNear->getY(), pCity->getX(), pCity->getY());
		if(bRoom == bBestRoom ? iDistance < iBest : bRoom)
		{
			pBest = pCity;
			bBestRoom = bRoom;
			iBest = iDistance;
		}
	}
	return pBest;
}

CvCity* CvLaborPower::GiveReward(const CvPlot* pNear)
{
	CvCity* pCity = GetRewardCity(pNear);
	if(pCity == NULL)
		return NULL;
	pCity->ChangeLaborPower(1);
	NumbersChanged();
	GAMEEVENTINVOKE_HOOK(GAMEEVENT_LaborPowerGained, m_pPlayer->GetID(), 1, pCity->getX(), pCity->getY());
	return pCity;
}

void CvLaborPower::PolicyAdopted(PolicyTypes ePolicy)
{
	int iGift = 0;
	const std::vector<Bonus>& aGifts = s_aaBonuses[BONUS_ADOPTION_GIFT];
	for(uint i = 0; i < aGifts.size(); i++)
		if(aGifts[i].ePolicy == ePolicy) iGift += aGifts[i].iValue;
	Give(m_pPlayer->getCapitalCity(), iGift);
}

void CvLaborPower::CityFounded(CvCity* pCity)
{
	int iGift = 0;
	const std::vector<Bonus>& aGifts = s_aaBonuses[BONUS_NEW_CITY_GIFT];
	for(uint i = 0; i < aGifts.size(); i++)
		if(CountSource(m_pPlayer, aGifts[i], true) > 0) iGift += aGifts[i].iValue;
	Give(pCity, iGift);
}

// The turn of the game decides, so nothing has to be saved. The laborers of one city find work before the next city gets its own
void CvLaborPower::DoRefills()
{
	if(!IsEnabled() || !m_pPlayer->isAlive() || m_pPlayer->isBarbarian())
		return;
	const std::vector<Bonus>& aRefills = s_aaBonuses[BONUS_REFILL_INTERVAL];
	for(uint i = 0; i < aRefills.size(); i++)
	{
		if(Now() % aRefills[i].iValue != 0 || CountSource(m_pPlayer, aRefills[i], true) <= 0)
			continue;
		int iLoop;
		for(CvCity* pCity = m_pPlayer->firstCity(&iLoop); pCity != NULL; pCity = m_pPlayer->nextCity(&iLoop))
			if(GetRoom(pCity) > 0 && !pCity->IsRazing()) Give(pCity, 1);
	}
}

void CvLaborPower::Give(CvCity* pCity, int iCount)
{
	if(pCity == NULL || iCount <= 0 || !IsEnabled())
		return;
	pCity->ChangeLaborPower(iCount);
	NumbersChanged();
}

// Takes the place of "fewer than one worker for four cities": fewer than one city in four has enough laborers.
// A city lacks them if it is below its cap and work waits there. Empty water is no such work
bool CvLaborPower::IsShortOfLaborers() const
{
	std::map<int, Waiting> kWaiting;
	CountWaiting(kWaiting);
	int iCities = 0;
	int iEnough = 0;
	int iLoop;
	for(const CvCity* pCity = m_pPlayer->firstCity(&iLoop); pCity != NULL; pCity = m_pPlayer->nextCity(&iLoop))
	{
		const Waiting& n = kWaiting[pCity->GetID()];
		iCities++;
		if(pCity->IsRazing() || GetRoom(pCity) <= 0 || n.iAll <= n.iSea)
			iEnough++;
	}
	return iEnough * 4 < iCities;
}
