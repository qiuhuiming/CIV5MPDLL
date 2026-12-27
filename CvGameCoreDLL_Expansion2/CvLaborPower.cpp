#include "CvGameCoreDLLPCH.h"
#include "CvGameCoreUtils.h"
#include "CvLaborPower.h"
#include "CvLaborPowerRoutes.h"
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

// include after all other headers
#include "LintFree.h"

namespace
{
// Data that is the same for all players, looked up once per game
struct Tables
{
	std::vector<bool> abWorkerBuild;					// builds of the worker unit
	std::vector< std::vector<BuildTypes> > aaResourceBuilds;	// builds that connect a resource, for every civilization
	UnitClassTypes eWorkerClass;
	BuildTypes eRepair, eFarm, eMine, ePost, eMill, eFallout, eFishery, eGasRig;
	FeatureTypes eForest, eJungle, eFalloutFeature;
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
const char* const s_aszBonusKinds[CvLaborPower::NUM_BONUS_KINDS] = {"SPEED", "NEW_CITY_SPEED", "AT_SEA", "COAST_SHARES", "CAP", "TRAINING_COST", "NEED_UNOWNED", "NEED_ENEMY", "TRANSFER_TURNS", "ENEMY_LAND_PER_UNIT", "LAND_MOVES", "SEA_MOVES"};

int s_iWorkPercent = 70;
int s_iLandMoves = 2;
int s_iSeaMoves = 3;
int s_iHandlingTurns = 1;
int s_iAidTurns = 4;

int LaborPowerDefine(const char* szName, int iDefault)
{
	const int iValue = GC.getDefineINT(szName, false);
	return iValue > 0 ? iValue : iDefault;
}

// Both the estimator and actual work give one extra share to the entire
// tile, only on the first productive turn. An outside crew works as one.
int WorkThisTurn(int iRate, int iPeople, int iNeed, bool bNew)
{
	if(iRate <= 0 || iPeople < iNeed)
		return 0;
	return iRate * ((iNeed > 1 ? 1 : iPeople) + (bNew ? 1 : 0));
}

const Tables& GetTables()
{
	if(s_bTables)
		return s_kTables;

	Tables& t = s_kTables;
	t = Tables();
	t.eWorkerClass = (UnitClassTypes)GC.getInfoTypeForString("UNITCLASS_WORKER", true);
	t.eRepair = (BuildTypes)GC.getInfoTypeForString("BUILD_REPAIR", true);
	t.eFarm = (BuildTypes)GC.getInfoTypeForString("BUILD_FARM", true);
	t.eMine = (BuildTypes)GC.getInfoTypeForString("BUILD_MINE", true);
	t.ePost = (BuildTypes)GC.getInfoTypeForString("BUILD_TRADING_POST", true);
	t.eMill = (BuildTypes)GC.getInfoTypeForString("BUILD_LUMBERMILL", true);
	t.eFallout = (BuildTypes)GC.getInfoTypeForString("BUILD_SCRUB_FALLOUT", true);
	t.eFishery = (BuildTypes)GC.getInfoTypeForString("BUILD_FISHERY_MOD", true);
	t.eGasRig = (BuildTypes)GC.getInfoTypeForString("BUILD_GAS_RIG_MOD", true);
	t.eForest = (FeatureTypes)GC.getInfoTypeForString("FEATURE_FOREST", true);
	t.eJungle = (FeatureTypes)GC.getInfoTypeForString("FEATURE_JUNGLE", true);
	t.eFalloutFeature = (FeatureTypes)GC.getInfoTypeForString("FEATURE_FALLOUT", true);

	t.abWorkerBuild.assign(GC.getNumBuildInfos(), false);
	t.aaResourceBuilds.resize(GC.getNumResourceInfos());
	CvUnitClassInfo* pkClass = t.eWorkerClass == NO_UNITCLASS ? NULL : GC.getUnitClassInfo(t.eWorkerClass);
	CvUnitEntry* pkWorker = pkClass ? GC.getUnitInfo((UnitTypes)pkClass->getDefaultUnitIndex()) : NULL;
	for(int i = 0; pkWorker != NULL && i < GC.getNumBuildInfos(); i++)
	{
		CvBuildInfo* pkBuild = GC.getBuildInfo((BuildTypes)i);
		if(pkBuild == NULL || !pkWorker->GetBuilds(i))
			continue;
		t.abWorkerBuild[i] = true;
		CvImprovementEntry* pkImprovement = pkBuild->getImprovement() == NO_IMPROVEMENT ? NULL : GC.getImprovementInfo((ImprovementTypes)pkBuild->getImprovement());
		for(int iR = 0; pkImprovement != NULL && !pkImprovement->IsSpecificCivRequired() && iR < GC.getNumResourceInfos(); iR++)
		{
			if(pkImprovement->IsImprovementResourceTrade(iR))
				t.aaResourceBuilds[iR].push_back((BuildTypes)i);
		}
	}
	s_bTables = true;
	return t;
}

int Now()
{
	return GC.getGame().getGameTurn();
}

CvPlot* PlotOf(int iPlot)
{
	return GC.getMap().plotByIndex(iPlot);
}

CvLaborPower::Laborer NewLaborer(int iCity, int iTurn)
{
	CvLaborPower::Laborer c = {};
	c.iHome = c.iAt = c.iFromAt = iCity;
	c.iFree = iTurn;
	c.iPlot = c.iLast = c.iWait = c.iDepart = c.iFromLast = c.iBlocked = -1;
	return c;
}

bool IsClosed(int iStep)		// steps that the player ordered
{
	return iStep == CvLaborPower::STEP_ORDER || iStep == CvLaborPower::STEP_URGENT_ROAD || iStep == CvLaborPower::STEP_ROAD;
}

bool IsLinked(CvCity* pCity)
{
	return pCity->isCapital() || pCity->IsRouteToCapitalConnected();
}

}

//	--------------------------------------------------------------------------------
// Never cache routes on a player. One immutable view of the map per
// assignment or query. A completion can alter that map before the next one.
struct CvLaborPower::Dispatch
{
	CvLaborPowerRoutes routes;
	struct Former { int iPlot, iStep; };
	std::map<int, Former> incoming;	// index of someone still on the way -> former work site
	std::map<int, int> next;	// a projected worker can succeed only one current job
	explicit Dispatch(const CvLaborPower& lp) :
		routes(*lp.m_pPlayer, std::max(1, s_iLandMoves + lp.Sum(BONUS_LAND_MOVES)),
			std::max(1, s_iSeaMoves + lp.Sum(BONUS_SEA_MOVES)), s_iHandlingTurns) {}
	// Turns until a laborer that the scheduler sends to another city is there, or -1. Help comes from
	// near cities only. The way home, a journey that has begun and an order to move have no limit
	int GetAidTurns(const Laborer& c, int iTo)
	{
		return (iTo == c.iHome ? routes.Get(c.iAt, iTo) : routes.GetNear(c.iAt, iTo, s_iAidTurns)).iTurns;
	}
};

bool CvLaborPower::Job::operator<(const Job& other) const
{
	if(iStep != other.iStep) return iStep < other.iStep;
	if(bRepair != other.bRepair) return bRepair;
	if(bStarted != other.bStarted) return bStarted;
	if(iLeft != other.iLeft) return iLeft < other.iLeft;
	return iPlot < other.iPlot;
}

// Never from another order if there is a choice. Nearest first, then free laborers before busy ones, then the least important work
bool CvLaborPower::Candidate::operator<(const Candidate& other) const
{
	if(bOrder != other.bOrder) return other.bOrder;
	if(bOrder && iPosition != other.iPosition) return iPosition > other.iPosition;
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
CvLaborPower::CvLaborPower() : m_pPlayer(NULL), m_iNextRoad(1), m_iNextTransfer(1), m_bCapitalBonus(false)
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
	m_kPriority.clear();
	m_kLeftAlone.clear();
	m_aTransfers.clear();
	m_kLocked.clear();
	m_iNextRoad = m_iNextTransfer = 1;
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

bool CvLaborPower::IsLaborPowerBuild(BuildTypes eBuild)
{
	const std::vector<bool>& abBuilds = GetTables().abWorkerBuild;
	return eBuild >= 0 && eBuild < (int)abBuilds.size() && abBuilds[eBuild];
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
void CvLaborPower::Read(FDataStream& kStream)
{
	Reset();
	uint uiVersion;
	kStream >> uiVersion;

	int iCount;
	kStream >> iCount;
	for(int i = 0; i < iCount; i++)
	{
		Laborer kLaborer = NewLaborer(-1, 0);
		kStream >> kLaborer.iHome >> kLaborer.iAt >> kLaborer.iFree >> kLaborer.iPlot >> kLaborer.iLast >> kLaborer.iWait >> kLaborer.bLost >> kLaborer.iDepart >> kLaborer.iFromAt >> kLaborer.iFromLast;
		m_aLaborers.push_back(kLaborer);
	}
	kStream >> iCount;
	for(int i = 0; i < iCount; i++)
	{
		int iPlot;
		Site kSite;
		kStream >> iPlot;
		kSite.eBuild = (BuildTypes)CvInfosSerializationHelper::ReadHashed(kStream);
		kStream >> kSite.iStep;
		m_kSites[iPlot] = kSite;
	}
	kStream >> iCount;
	for(int i = 0; i < iCount; i++)
	{
		Order kOrder;
		bool bStopped;
		kStream >> kOrder.iPlot;
		kOrder.eBuild = (BuildTypes)CvInfosSerializationHelper::ReadHashed(kStream);
		kStream >> bStopped;
		kOrder.szStopped = bStopped ? "TXT_KEY_LABOR_POWER_WHY_STOPPED" : NULL;
		kOrder.iRank = i;
		int iLaborers;
		if(uiVersion == 2)
			kStream >> iLaborers;
		if(uiVersion >= 2)
			kStream >> kOrder.iRank;
		m_aOrders.push_back(kOrder);
	}
	kStream >> iCount;
	for(int i = 0; i < iCount; i++)
	{
		RoadPlan kPlan;
		bool bStopped;
		kStream >> kPlan.iID;
		kPlan.eRoute = (RouteTypes)CvInfosSerializationHelper::ReadHashed(kStream);
		kStream >> kPlan.bUrgent >> kPlan.aiPlots >> bStopped;
		kPlan.szStopped = bStopped ? "TXT_KEY_LABOR_POWER_WHY_STOPPED" : NULL;
		kPlan.iRank = (int)m_aOrders.size() + i;
		if(uiVersion >= 2)
			kStream >> kPlan.iRank;
		if(uiVersion >= 3)
			kStream >> kPlan.aiPoints;
		else if(!kPlan.aiPlots.empty())
		{
			kPlan.aiPoints.push_back(kPlan.aiPlots.front());
			kPlan.aiPoints.push_back(kPlan.aiPlots.back());
		}
		m_aRoads.push_back(kPlan);
	}
	std::set<int>* apSets[3] = {&m_kPriority, &m_kLeftAlone, &m_kLocked};
	for(int iSet = 0; iSet < (uiVersion >= 3 ? 3 : 2); iSet++)
	{
		kStream >> iCount;
		for(int i = 0; i < iCount; i++)
		{
			int iValue;
			kStream >> iValue;
			apSets[iSet]->insert(iValue);
		}
	}
	kStream >> m_iNextRoad;
	if(uiVersion < 3)
	{
		UpdateNumbers();		// the first version counted the laborers of a city by its size
		return;
	}
	kStream >> iCount;
	for(int i = 0; i < iCount; i++)
	{
		Transfer t;
		kStream >> t.iID >> t.iFrom >> t.iTo >> t.iTurn >> t.iArrival >> t.iBefore >> t.bBack;
		t.kOrigin = NewLaborer(t.iFrom, t.iTurn);
		t.iStart = t.iTurn;
		t.iBlocked = -1;
		t.iModifier = 0;
		m_aTransfers.push_back(t);
	}
	kStream >> m_iNextTransfer >> m_bCapitalBonus;
	if(uiVersion >= 4)
	{
		for(uint i = 0; i < m_aLaborers.size(); i++)
			kStream >> m_aLaborers[i].iBlocked;
		for(uint i = 0; i < m_aTransfers.size(); i++)
		{
			Transfer& t = m_aTransfers[i];
			Laborer& c = t.kOrigin;
			kStream >> t.iStart >> t.iBlocked >> t.iModifier >> c.iAt >> c.iFree >> c.iLast >> c.iWait >> c.iDepart >> c.iFromAt >> c.iFromLast >> c.iBlocked;
		}
	}
}

void CvLaborPower::Write(FDataStream& kStream) const
{
	const uint uiVersion = IsEnabled() ? 4 : 3;		// 2: number of laborers and place in the queue. 3: number stored by the cities, transfers and locks
	kStream << uiVersion;

	kStream << (int)m_aLaborers.size();
	for(uint i = 0; i < m_aLaborers.size(); i++)
	{
		const Laborer& c = m_aLaborers[i];
		kStream << c.iHome << c.iAt << c.iFree << c.iPlot << c.iLast << c.iWait << c.bLost << c.iDepart << c.iFromAt << c.iFromLast;
	}
	kStream << (int)m_kSites.size();
	for(std::map<int, Site>::const_iterator it = m_kSites.begin(); it != m_kSites.end(); ++it)
	{
		kStream << it->first;
		CvInfosSerializationHelper::WriteHashed(kStream, GC.getBuildInfo(it->second.eBuild));
		kStream << it->second.iStep;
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
	const std::set<int>* apSets[3] = {&m_kPriority, &m_kLeftAlone, &m_kLocked};
	for(int iSet = 0; iSet < 3; iSet++)
	{
		kStream << (int)apSets[iSet]->size();
		for(std::set<int>::const_iterator it = apSets[iSet]->begin(); it != apSets[iSet]->end(); ++it)
			kStream << *it;
	}
	kStream << m_iNextRoad;
	kStream << (int)m_aTransfers.size();
	for(uint i = 0; i < m_aTransfers.size(); i++)
	{
		const Transfer& t = m_aTransfers[i];
		kStream << t.iID << t.iFrom << t.iTo << t.iTurn << t.iArrival << t.iBefore << t.bBack;
	}
	kStream << m_iNextTransfer << m_bCapitalBonus;
	// v4 appends travel holds and the physical origin of each permanent
	// transfer. The initial v3 record and all enclosing versions are unchanged.
	if(uiVersion >= 4)
	{
		for(uint i = 0; i < m_aLaborers.size(); i++)
			kStream << m_aLaborers[i].iBlocked;
		for(uint i = 0; i < m_aTransfers.size(); i++)
		{
			const Transfer& t = m_aTransfers[i];
			const Laborer& c = t.kOrigin;
			kStream << t.iStart << t.iBlocked << t.iModifier << c.iAt << c.iFree << c.iLast << c.iWait << c.iDepart << c.iFromAt << c.iFromLast << c.iBlocked;
		}
	}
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
		m_bCapitalBonus = true;		// one for the first capital of a civilization
		pCapital->ChangeLaborPower(1);
	}
}

void CvLaborPower::NumbersChanged()
{
	if(!IsEnabled())
		return;
	UpdateLaborers(Now());
	if(m_pPlayer->isHuman())
	{
		UpdateSites(false);		// some of the work may be gone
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

int CvLaborPower::GetIncoming(int iCity) const
{
	int iCount = 0;
	for(uint i = 0; i < m_aTransfers.size(); i++)
		if(m_aTransfers[i].iTo == iCity) iCount++;
	return iCount;
}

int CvLaborPower::GetRoom(const CvCity* pCity) const
{
	return GetCap(pCity) - pCity->GetLaborPower() - GetIncoming(pCity->GetID());
}

// A cut route never causes an arrival. Charge only the time actually
// blocked, once, even if several orders refresh the same turn. A slower
// detour can delay a trip, a new shortcut cannot retroactively move it.
void CvLaborPower::UpdateLeg(Dispatch& kPlan, int iTurn, int iFrom, int iTo, int& iStart, int& iArrival, int& iBlocked, int iModifier) const
{
	if(iFrom == iTo || iFrom < 0 || !m_pPlayer->getCity(iFrom))
	{
		// A committed transfer survives the loss of the sending city.
		if(iBlocked >= 0)
			iArrival += std::max(0, iTurn - iBlocked);
		iBlocked = -1;
		return;
	}
	const int iTravel = kPlan.routes.Get(iFrom, iTo).iTurns;
	if(iTravel < 0)
	{
		if(iBlocked < 0)
			iBlocked = std::max(iTurn, iStart);
		return;
	}
	if(iBlocked >= 0)
	{
		const int iWait = std::max(0, iTurn - iBlocked);
		iStart += iWait;
		iArrival += iWait;
		iBlocked = -1;
	}
	iArrival = std::max(iArrival, iStart + std::max(1, iTravel + iModifier));
}

void CvLaborPower::UpdateTrip(Dispatch& kPlan, Laborer& c, int iTurn) const
{
	if(c.bLost || !c.Travelling())
		return;
	if(c.iFree >= iTurn || c.iBlocked >= 0)
		UpdateLeg(kPlan, iTurn, c.iFromAt, c.iAt, c.iDepart, c.iFree, c.iBlocked);
	if(c.Ready() <= iTurn)
		c.iDepart = -1;
}

void CvLaborPower::UpdateTransfers(int iTurn, Dispatch& kPlan)
{
	for(uint i = 0; i < m_aTransfers.size();)
	{
		Transfer& t = m_aTransfers[i];
		CvCity* pTo = m_pPlayer->getCity(t.iTo);
		if(t.iFrom >= 0 && !m_pPlayer->getCity(t.iFrom))
			t.iFrom = -1;
		if(!pTo && t.iFrom >= 0)
		{
			// The fallen endpoint is no longer a legal friendly city for
			// pathfinding. Use the last priced leg, then route from the
			// departure city to the donor if this was a visitor.
			const int iRetrace = iTurn > t.iStart ? std::max(1, t.iArrival - t.iStart) : 0;
			t.iStart = iTurn + iRetrace;
			t.iArrival = std::max(iTurn + 1, t.iStart);
			t.iBlocked = -1;
			t.iTo = t.iFrom;
			t.iFrom = -1;
			t.bBack = true;
			t.iModifier = 0;
			pTo = m_pPlayer->getCity(t.iTo);
		}
		if(pTo)
		{
			Laborer& c = t.kOrigin;
			if(c.Travelling() && m_pPlayer->getCity(c.iAt))
				UpdateTrip(kPlan, c, iTurn);
			else if(c.iAt < 0 || !m_pPlayer->getCity(c.iAt))
				c.iBlocked = -1;
			if(c.iFree > t.iStart)
			{
				t.iArrival += c.iFree - t.iStart;
				t.iStart = c.iFree;
			}
			if(c.iBlocked < 0)
				UpdateLeg(kPlan, iTurn, c.iAt, t.iTo, t.iStart, t.iArrival, t.iBlocked, t.iModifier);
			if(t.Blocked() || t.iArrival > iTurn)
			{
				i++;
				continue;
			}
			pTo->ChangeLaborPower(1);
		}
		m_aTransfers.erase(m_aTransfers.begin() + i);
	}
}

//	--------------------------------------------------------------------------------
//	Numbers and their bonuses
//	--------------------------------------------------------------------------------
void CvLaborPower::LoadBonuses()
{
	s_iWorkPercent = LaborPowerDefine("LABOR_POWER_WORK_RATE_PERCENT", 70);
	s_iLandMoves = LaborPowerDefine("LABOR_POWER_LAND_MOVES", 2);
	s_iSeaMoves = LaborPowerDefine("LABOR_POWER_SEA_MOVES", 3);
	s_iHandlingTurns = LaborPowerDefine("LABOR_POWER_SEA_TRANSFER_TURNS", 1);
	s_iAidTurns = LaborPowerDefine("LABOR_POWER_AID_TURNS", 4);

	s_uniqueBuilds.clear();
	Database::Results kBuilds;
	if(GC.GetGameDatabase()->Execute(kBuilds,
		"SELECT b.ID, lp.* FROM LaborPower_UniqueBuilds lp JOIN Builds b ON b.Type = lp.BuildType "
		"WHERE lp.Priority > 0 ORDER BY lp.Priority DESC, b.ID ASC"))
	{
		while(kBuilds.Step())
		{
			const BuildTypes eBuild = (BuildTypes)kBuilds.GetInt(0);
			CvBuildInfo* pkBuild = GC.getBuildInfo(eBuild);
			if(!pkBuild || pkBuild->getImprovement() == NO_IMPROVEMENT || pkBuild->isKill() || pkBuild->IsWater()
				|| pkBuild->getRoute() != NO_ROUTE || pkBuild->getTerrainChange() != NO_TERRAIN
				|| pkBuild->GetCooldownPromotion() != NO_PROMOTION || pkBuild->GetGarrisonUnitClass() != NO_UNITCLASS)
				continue;
			CvImprovementEntry* pkImp = GC.getImprovementInfo((ImprovementTypes)pkBuild->getImprovement());
			if(!pkImp || !pkImp->IsSpecificCivRequired() || pkImp->GetRequiredCivilization() == NO_CIVILIZATION
				|| pkImp->IsCreatedByGreatPerson() || pkImp->IsRequiresImprovement() || pkImp->IsRemovesResource()
				|| pkImp->IsPromptWhenComplete())
				continue;

			// Do not opt other transforms or scripted actions into automatic work.
			const bool bCreatesResource = strcmp(pkBuild->GetType(), "BUILD_ETHIOPIA_COFFEE") == 0
				|| strcmp(pkBuild->GetType(), "BUILD_SHOSHONE_WILDDOME") == 0;
			if(bCreatesResource)
			{
				if(pkImp->GetCreateItemMod() != 3 || pkImp->GetCreatedResourceQuantity() <= 0)
					continue;
			}
			else if(pkImp->GetCreateItemMod() > 1)
				continue;

			// lp.* also works with the two-column table in older SP releases.
			const char* szChance = kBuilds.HasColumn("AIChance") ? kBuilds.GetText("AIChance") : NULL;
			const int iChance = szChance && *szChance ? kBuilds.GetInt("AIChance") : 100;
			const UniqueBuild kBuild = {eBuild, FString::Hash(pkBuild->GetType()), iChance, bCreatesResource};
			s_uniqueBuilds[pkImp->GetRequiredCivilization()].push_back(kBuild);
		}
	}

	for(int i = 0; i < NUM_BONUS_KINDS; i++)
		s_aaBonuses[i].clear();
	Database::Results kResults;
	if(!GC.GetGameDatabase()->Execute(kResults, "select SourceType, Kind, Value, BuildType from LaborPower_Bonuses order by rowid"))
		return;
	while(kResults.Step())
	{
		const CvString strSource = kResults.GetText(0);
		const CvString strKind = kResults.GetText(1);
		const char* szBuild = kResults.GetText(3);
		const CvString strBuild = szBuild == NULL ? "" : szBuild;
		int iKind = 0;
		while(iKind < NUM_BONUS_KINDS && strKind != s_aszBonusKinds[iKind])
			iKind++;
		const int iSource = GC.getInfoTypeForString(strSource.c_str(), true);
		Bonus b = {NO_TECH, NO_POLICY, NO_BUILDING, NO_TRAIT, NO_BUILD, kResults.GetInt(2)};
		if(strSource.find("TECH_") == 0) b.eTech = (TechTypes)iSource;
		else if(strSource.find("POLICY_") == 0) b.ePolicy = (PolicyTypes)iSource;
		else if(strSource.find("BUILDING_") == 0) b.eBuilding = (BuildingTypes)iSource;
		else if(strSource.find("TRAIT_") == 0) b.eTrait = (TraitTypes)iSource;
		const bool bSource = b.eTech != NO_TECH || b.ePolicy != NO_POLICY || b.eBuilding != NO_BUILDING || b.eTrait != NO_TRAIT;
		if(!strBuild.empty())
			b.eBuild = (BuildTypes)GC.getInfoTypeForString(strBuild.c_str(), true);
		// a wrong name must not turn into a bonus for everything
		if(iKind == NUM_BONUS_KINDS || !bSource || (!strBuild.empty() && (b.eBuild == NO_BUILD || iKind != BONUS_SPEED)))
		{
			CUSTOMLOG("LaborPower_Bonuses: row left out: %s, %s, %s", strSource.c_str(), strKind.c_str(), strBuild.c_str());
			continue;
		}
		s_aaBonuses[iKind].push_back(b);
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
		int iCount = 0;
		if(b.eTech != NO_TECH)
			iCount = GET_TEAM(m_pPlayer->getTeam()).GetTeamTechs()->HasTech(b.eTech) ? 1 : 0;
		else if(b.ePolicy != NO_POLICY)
			iCount = m_pPlayer->HasPolicy(b.ePolicy) && !m_pPlayer->GetPlayerPolicies()->IsPolicyBlocked(b.ePolicy) ? 1 : 0;
		else if(b.eBuilding != NO_BUILDING)
			iCount = m_pPlayer->countNumBuildings(b.eBuilding);
		else
			iCount = m_pPlayer->getLeaderType() != NO_LEADER && m_pPlayer->GetPlayerTraits()->HasTrait(b.eTrait) ? 1 : 0;
		iSum += iCount * b.iValue;
	}
	return iSum;
}

int CvLaborPower::GetTrainingCost() const
{
	return std::max(1, GC.getLABOR_POWER_TRAINING_COST() * GC.getGame().getGameSpeedInfo().getTrainPercent() / 100 * std::max(0, 100 + Sum(BONUS_TRAINING_COST)) / 100);
}

int CvLaborPower::GetLocalTravelTurns() const
{
	return GC.getLABOR_POWER_TRAVEL_TURNS();
}

int CvLaborPower::GetTravelTurns(int iFrom, int iTo, int& iFromPort, int& iToPort) const
{
	iFromPort = iToPort = -1;
	if(!IsEnabled() || iFrom < 0 || iTo < 0 || !m_pPlayer->getCity(iFrom) || !m_pPlayer->getCity(iTo))
		return -1;
	Dispatch kPlan(*this);
	const CvLaborPowerRoutes::Trip kTrip = kPlan.routes.Get(iFrom, iTo);
	iFromPort = kTrip.iFromPort;
	iToPort = kTrip.iToPort;
	return kTrip.iTurns;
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

int CvLaborPower::GetLostOnSiteTurns() const
{
	return GC.getLABOR_POWER_LOST_ON_SITE_TURNS();
}

int CvLaborPower::GetLostWithCityTurns() const
{
	return GC.getLABOR_POWER_LOST_WITH_CITY_TURNS();
}

int CvLaborPower::GetAIBonusShare() const
{
	return GC.getLABOR_POWER_AI_BONUS_SHARE();
}

//	--------------------------------------------------------------------------------
//	Training
//	--------------------------------------------------------------------------------
UnitTypes CvLaborPower::GetTrainingUnit() const
{
	const UnitClassTypes eClass = GetTables().eWorkerClass;
	if(!IsEnabled() || eClass == NO_UNITCLASS || m_pPlayer->isMinorCiv() || m_pPlayer->isBarbarian())
		return NO_UNIT;
	return m_pPlayer->IsLostUC() ? (UnitTypes)GC.getUnitClassInfo(eClass)->getDefaultUnitIndex() : (UnitTypes)m_pPlayer->getCivilizationInfo().getCivilizationUnits(eClass);
}

const char* CvLaborPower::WhyNotTrain(const CvCity* pCity) const
{
	if(m_pPlayer->isMinorCiv())
		return "TXT_KEY_LABOR_POWER_WHY_CITY_STATE";
	if(pCity == NULL || pCity->getOwner() != m_pPlayer->GetID() || GetTrainingUnit() == NO_UNIT)
		return "TXT_KEY_LABOR_POWER_WHY_NO_LABOR_POWER";
	if(pCity->IsPuppet())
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
	if(eUnit == NO_UNIT || eUnit != GetTrainingUnit() || pCity->IsPuppet())
		return false;
	if(bTestVisible)
		return true;
	const char* szWhy = WhyNotTrain(pCity);
	if(szWhy == NULL && !bContinue && !bWillPurchase && GetRoom(pCity) <= CountQueued(pCity))
		szWhy = "TXT_KEY_LABOR_POWER_WHY_CITY_FULL";
	if(szWhy == NULL)
		return true;
	GC.getGame().BuildCannotPerformActionHelpText(toolTipSink, szWhy);
	return toolTipSink != NULL;
}

bool CvLaborPower::Train(CvCity* pCity, bool bGold)
{
	if(WhyNotTrain(pCity) != NULL)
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

// Does enough work wait for one more laborer? Urgent: much work and nobody free. The computer does not ask while the empire is in danger
bool CvLaborPower::WantsTraining(const CvCity* pCity, bool bUrgent) const
{
	if(WhyNotTrain(pCity) != NULL)
		return false;
	const MilitaryAIStrategyTypes eCritical = (MilitaryAIStrategyTypes)GC.getInfoTypeForString("MILITARYAISTRATEGY_EMPIRE_DEFENSE_CRITICAL", true);
	if(eCritical != NO_MILITARYAISTRATEGY && m_pPlayer->GetMilitaryAI()->IsUsingStrategy(eCritical))
		return false;
	const int iLaborers = pCity->GetLaborPower() + GetIncoming(pCity->GetID());
	const Waiting n = CountWaiting(pCity);
	const int iImportant = n.iAll - n.iRest;
	const int iAll = n.iAll - n.iSea;		// empty water is no reason for one more
	if(!bUrgent)
		return iImportant > 0 || iAll > 2 * iLaborers;
	if(iImportant <= iLaborers && iAll <= 2 * iLaborers)
		return false;
	for(uint i = 0; i < m_aLaborers.size(); i++)
		if(m_aLaborers[i].iHome == pCity->GetID() && IsAtEmptySea(m_aLaborers[i])) return false;
	std::map<int, CityCount> kCities;
	CountLaborers(kCities);
	return kCities[pCity->GetID()].iIdle == 0;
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
	UpdateLaborers(iNow);
	UpdateSites(true);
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

// Laborers follow the numbers of their cities. Those in a city that fell are missing for a while
void CvLaborPower::UpdateLaborers(int iTurn)
{
	Dispatch kPlan(*this);
	UpdateTransfers(iTurn, kPlan);
	UpdateNumbers();

	std::map<int, int> kMissing;		// city -> laborers that it still needs
	std::vector<int> aiCities;
	int iLoop;
	for(CvCity* pCity = m_pPlayer->firstCity(&iLoop); pCity != NULL; pCity = m_pPlayer->nextCity(&iLoop))
	{
		kMissing[pCity->GetID()] = pCity->GetLaborPower();
		aiCities.push_back(pCity->GetID());
	}

	int iLost = 0;
	CvPlot* pLost = NULL;
	std::vector<bool> abKeep(m_aLaborers.size(), false);
	// a city whose number goes down loses its free laborers first
	for(int iPass = 0; iPass < 2; iPass++)
	{
		for(uint i = 0; i < m_aLaborers.size(); i++)
		{
			Laborer& c = m_aLaborers[i];
			std::map<int, int>::iterator itHome = kMissing.find(c.iHome);
			if(itHome == kMissing.end() || (c.iPlot >= 0) != (iPass == 0) || itHome->second <= 0)
				continue;
			itHome->second--;
			abKeep[i] = true;
			if(kMissing.find(c.iAt) == kMissing.end())
			{
				c.iAt = c.iHome;
				c.iPlot = c.iLast = c.iWait = -1;
				c.iFree = iTurn + GetLostWithCityTurns();
				c.iDepart = c.iBlocked = -1;
				c.bLost = true;
				iLost++;
				pLost = m_pPlayer->getCity(c.iHome)->plot();
			}
		}
	}
	std::vector<Laborer> aKept;
	for(uint i = 0; i < m_aLaborers.size(); i++)
	{
		if(abKeep[i])
		{
			if(m_aLaborers[i].bLost && m_aLaborers[i].Ready() <= iTurn)
				m_aLaborers[i].bLost = false;
			UpdateTrip(kPlan, m_aLaborers[i], iTurn);
			aKept.push_back(m_aLaborers[i]);
		}
	}
	for(uint i = 0; i < aiCities.size(); i++)
	{
		for(int n = kMissing[aiCities[i]]; n > 0; n--)
		{
			aKept.push_back(NewLaborer(aiCities[i], iTurn));
		}
	}
	m_aLaborers.swap(aKept);

	std::set<int>* apSets[2] = {&m_kPriority, &m_kLocked};
	for(int iSet = 0; iSet < 2; iSet++)
	{
		for(std::set<int>::iterator it = apSets[iSet]->begin(); it != apSets[iSet]->end();)
		{
			if(kMissing.find(*it) == kMissing.end()) apSets[iSet]->erase(it++);
			else ++it;
		}
	}
	// a site whose laborers are all gone ends
	std::set<int> kManned;
	for(uint i = 0; i < m_aLaborers.size(); i++)
		if(m_aLaborers[i].iPlot >= 0) kManned.insert(m_aLaborers[i].iPlot);
	for(std::map<int, Site>::iterator it = m_kSites.begin(); it != m_kSites.end();)
	{
		if(kManned.find(it->first) == kManned.end()) m_kSites.erase(it++);
		else ++it;
	}

	if(iLost > 0)
		GAMEEVENTINVOKE_HOOK(GAMEEVENT_LaborPowerLost, m_pPlayer->GetID(), iLost, pLost->getX(), pLost->getY(), GetLostWithCityTurns());
}

// Laborers finish what they began, unless the enemy comes or the job is gone
void CvLaborPower::UpdateSites(bool bWork)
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
		if(bWork && IsEnemyOn(pPlot))
		{
			LoseSite(iPlot);
			continue;
		}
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
		if(!bWanted || kLaborers[iPlot] < GetNeed(pPlot, kSite.eBuild) || WhyStopped(pPlot, kSite.eBuild, kSite.iStep) != NULL)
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
	Dispatch kPlan(*this);
	// Work on empty water is only for idle people. They count as idle here, and
	// those that nothing else needs go on with it at the end. The work done stays.
	for(uint i = 0; i < m_aLaborers.size(); i++)
		if(IsAtEmptySea(m_aLaborers[i])) DropSite(m_aLaborers[i].iPlot);
	bool bIdle = false;
	for(uint i = 0; i < m_aLaborers.size(); i++)
	{
		Laborer& c = m_aLaborers[i];
		if(c.iPlot < 0)
			Recall(c);		// a provisional return is still cancellable
		if(c.Travelling() && c.Ready() > Now())
		{
			// Re-price a departure before it starts, including an old LP2
			// reservation. Actual travellers keep their route and elapsed time.
			const bool bPending = c.iDepart >= iTurn;
			if(bPending)
			{
				c.iAt = m_pPlayer->getCity(c.iFromAt) ? c.iFromAt : c.iHome;
				c.iLast = c.iFromLast;
				c.iFree = iTurn;
				c.iDepart = c.iBlocked = -1;
			}
			if(c.iPlot >= 0 && (bPending || c.iBlocked >= 0 || IsOwnLand(PlotOf(c.iPlot))))
			{
				if(!bPending && c.iBlocked < 0)
				{
					const std::map<int, Site>::const_iterator it = m_kSites.find(c.iPlot);
					const Dispatch::Former kFormer = {c.iPlot, it == m_kSites.end() ? NO_STEP : it->second.iStep};
					kPlan.incoming[(int)i] = kFormer;
				}
				Give(i, -1);		// no seat until the comparison below
			}
		}
		bIdle |= c.iPlot < 0 && c.Ready() <= iTurn;
	}
	bIdle |= !kPlan.incoming.empty();

	if(bIdle || !m_aOrders.empty() || !m_aRoads.empty() || !m_kPriority.empty())
	{
		AssignOrders(kPlan, iTurn);

		// Laborers that waited outside of the borders for an order go back
		for(uint i = 0; i < m_aLaborers.size(); i++)
		{
			Laborer& c = m_aLaborers[i];
			if(c.iPlot >= 0 || c.Ready() > iTurn || c.iLast < 0 || c.iWait < 0 || c.iWait >= iTurn)
				continue;
			c.iFree = iTurn + GetLocalTravelTurns();
			c.iLast = c.iWait = -1;
		}

		// In every step a city uses the laborers that are there first, then those that have nothing like it at home come
		std::vector<CityJobs> aCities;
		CollectJobs(aCities, iTurn);
		AssignPriority(kPlan, aCities, iTurn);
		AssignLocal(kPlan, aCities, STEP_NEW_LAND, STEP_LOCKED, iTurn);
		AssignLocal(kPlan, aCities, STEP_WORKED, STEP_WORKED, iTurn);
		AssignPool(kPlan, aCities, STEP_NEW_LAND, STEP_WORKED, iTurn);
		AssignRoads(kPlan, iTurn);
		AssignLocal(kPlan, aCities, STEP_RESOURCE, STEP_RESOURCE, iTurn);
		AssignPool(kPlan, aCities, STEP_RESOURCE, STEP_RESOURCE, iTurn);
		AssignLocal(kPlan, aCities, STEP_REST, STEP_REST, iTurn);
		AssignPool(kPlan, aCities, STEP_REST, STEP_REST, iTurn);
		AssignLocal(kPlan, aCities, STEP_CLEAR, STEP_CLEAR, iTurn);
		AssignLocal(kPlan, aCities, STEP_SEA, STEP_SEA, iTurn);
		SendHome(kPlan, iTurn);

		for(uint i = 0; i < m_aLaborers.size(); i++)
		{
			Laborer& c = m_aLaborers[i];
			if(c.iPlot < 0 && c.Ready() <= iTurn && c.iWait < iTurn)
				c.iLast = c.iWait = -1;
		}
	}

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
		if(iWorking < iNeed || !m_pPlayer->canBuild(pPlot, kSite.eBuild))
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

		// Done. Outside of the borders the laborers wait for the next order
		const int iWait = pPlot->getOwner() != m_pPlayer->GetID() ? iNow + GetWaitOutsideTurns() : -1;
		const bool bRoad = GC.getBuildInfo(kSite.eBuild)->getRoute() != NO_ROUTE;
		for(uint j = 0; j < m_aLaborers.size(); j++)
		{
			Laborer& c = m_aLaborers[j];
			if(c.iPlot != iPlot)
				continue;
			c.iPlot = -1;
			c.iLast = bRoad || iWait >= 0 ? iPlot : -1;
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
	const Tables& t = GetTables();
	const bool bTerrain = bAutomatic && (eBuild == t.eFarm || eBuild == t.ePost || eBuild == t.eMine || eBuild == t.eMill || eBuild == t.eFishery || eBuild == t.eGasRig)
		&& eImprovement != NO_IMPROVEMENT && !GC.getImprovementInfo(eImprovement)->IsSpecificCivRequired();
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
void CvLaborPower::CollectJobs(std::vector<CityJobs>& aCities, int iTurn, int iOnlyCity) const
{
	std::set<int> kOrdered;
	for(uint i = 0; i < m_aOrders.size(); i++)
		kOrdered.insert(m_aOrders[i].iPlot);
	for(int i = 0; i < MAX_CIV_PLAYERS; i++)
		if(i != m_pPlayer->GetID() && GET_PLAYER((PlayerTypes)i).isAlive()) GET_PLAYER((PlayerTypes)i).GetLaborPower()->AddOrderedSites(m_pPlayer->GetID(), kOrdered);
	std::map<int, std::vector<int> > kArrivals;
	for(uint i = 0; i < m_aLaborers.size(); i++)
		if(m_aLaborers[i].iPlot >= 0) kArrivals[m_aLaborers[i].iPlot].push_back(std::max(0, m_aLaborers[i].iFree - iTurn));

	int iLoop;
	for(CvCity* pCity = m_pPlayer->firstCity(&iLoop); pCity != NULL; pCity = m_pPlayer->nextCity(&iLoop))
	{
		CityJobs c;
		c.pCity = pCity;
		c.iID = pCity->GetID();
		c.bPool = IsInPool(pCity);
		aCities.push_back(c);
	}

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
			if(IsClosed(itSite->second.iStep))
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
		const int iCity = FindCity(aCities, pCity->GetID());
		aCities[iCity].aJobs.push_back(j);
	}
	for(uint i = 0; i < aCities.size(); i++)
	{
		std::vector<Job>& aJobs = aCities[i].aJobs;
		std::sort(aJobs.begin(), aJobs.end());
		// the list of plots can hold a plot twice
		for(uint j = 1; j < aJobs.size();)
		{
			if(aJobs[j].iPlot == aJobs[j - 1].iPlot) aJobs.erase(aJobs.begin() + j);
			else j++;
		}
	}
}

int CvLaborPower::FindCity(const std::vector<CityJobs>& aCities, int iID) const
{
	for(uint i = 0; i < aCities.size(); i++)
		if(aCities[i].iID == iID) return (int)i;
	return -1;
}

int CvLaborPower::GetWaitingJobs(const CityJobs& kCity, int iLow, int iHigh) const
{
	int iCount = 0;
	for(uint i = 0; i < kCity.aJobs.size(); i++)
	{
		const Job& j = kCity.aJobs[i];
		if(j.iStep >= iLow && j.iStep <= iHigh && j.aiArrival.empty())
			iCount++;
	}
	return iCount;
}

void CvLaborPower::Give(int iLaborer, int iPlot)
{
	Laborer& c = m_aLaborers[iLaborer];
	const int iOld = c.iPlot;
	c.iPlot = iPlot;
	c.iLast = c.iWait = -1;
	if(iOld >= 0 && iOld != iPlot)
	{
		// those that stay go on only if they are still enough
		int iLeft = 0;
		for(uint i = 0; i < m_aLaborers.size(); i++)
			if(m_aLaborers[i].iPlot == iOld) iLeft++;
		std::map<int, Site>::iterator it = m_kSites.find(iOld);
		if(it != m_kSites.end() && iLeft < GetNeed(PlotOf(iOld), it->second.eBuild))
			DropSite(iOld);
	}
}

// The laborer sets off on iTurn. Without a city it stays with its own and goes to a tile outside
void CvLaborPower::Depart(Laborer& kLaborer, int iCity, int iTurn, int iTurns) const
{
	kLaborer.iBlocked = -1;
	kLaborer.iFromAt = kLaborer.iAt;
	kLaborer.iFromLast = kLaborer.iLast;
	kLaborer.iAt = iCity >= 0 ? iCity : kLaborer.iAt;
	kLaborer.iLast = kLaborer.iWait = -1;
	if(iTurns > 0)
	{
		kLaborer.iDepart = iTurn;
		kLaborer.iFree = iTurn + iTurns;
	}
}

// An order taken back before the turn ends costs nothing: the laborer has not left yet
void CvLaborPower::Recall(Laborer& kLaborer) const
{
	if(!IsLeaving(kLaborer))
		return;
	kLaborer.iAt = m_pPlayer->getCity(kLaborer.iFromAt) != NULL ? kLaborer.iFromAt : kLaborer.iHome;
	kLaborer.iLast = kLaborer.iFromLast;
	kLaborer.iFree = kLaborer.iDepart;
	kLaborer.iDepart = kLaborer.iBlocked = -1;
}

// A laborer begins or joins a job of a city, or sets off to it
void CvLaborPower::StartSite(Job& kJob, int iLaborer, int iCity, int iTurn, int iTurns)
{
	Site kSite;
	kSite.eBuild = kJob.eBuild;
	kSite.iStep = kJob.iStep;
	m_kSites[kJob.iPlot] = kSite;
	if(iTurns > 0 && m_aLaborers[iLaborer].Ready() <= iTurn)
		Depart(m_aLaborers[iLaborer], iCity, iTurn, iTurns);
	Give(iLaborer, kJob.iPlot);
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

bool CvLaborPower::MayWorkOn(const Laborer& kLaborer, int iCity) const
{
	return kLaborer.iHome == iCity || !IsLocked(kLaborer.iHome);
}

// Laborers that helped another city and have nothing left to do there
void CvLaborPower::SendHome(Dispatch& kPlan, int iTurn)
{
	for(uint i = 0; i < m_aLaborers.size(); i++)
	{
		Laborer& c = m_aLaborers[i];
		if(c.iPlot >= 0 || c.Ready() > iTurn || c.iWait >= iTurn || c.iAt == c.iHome)
			continue;
		if(c.Travelling() && c.iFree > Now())
			continue;		// validate the final leg before setting out again
		const int iTurns = kPlan.routes.Get(c.iAt, c.iHome).iTurns;
		if(iTurns > 0)
			Depart(c, c.iHome, iTurn, iTurns);
		else if(iTurns < 0)
		{
			// A stranded helper occupies no site, but is still accounted
			// for by its owner. No distance is credited while blocked.
			Depart(c, c.iHome, iTurn, 1);
			c.iBlocked = iTurn;
		}
	}
}

void CvLaborPower::AssignLocal(Dispatch& kPlan, std::vector<CityJobs>& aCities, int iLow, int iHigh, int iTurn)
{
	for(uint i = 0; i < aCities.size(); i++)
	{
		const int iCity = aCities[i].iID;
		std::vector<Job>& aJobs = aCities[i].aJobs;
		uint iJob = 0;
		// Residents first, then visitors who can continue here, but not for empty
		// water: they go home. A traveller with a prior commitment is compared in
		// Support, never used twice.
		const int iPasses = iLow == STEP_SEA ? 1 : 2;
		for(int pass = 0; pass < iPasses && iJob < aJobs.size(); pass++)
		{
			for(uint n = 0; n < m_aLaborers.size(); n++)
			{
				const Laborer& c = m_aLaborers[n];
				if(c.iAt != iCity || c.iPlot >= 0 || c.Ready() > iTurn || c.iWait >= iTurn ||
					(c.iHome == iCity) != (pass == 0) || !MayWorkOn(c, iCity) || kPlan.incoming.count(n))
					continue;
				while(iJob < aJobs.size() && (aJobs[iJob].iStep < iLow || aJobs[iJob].iStep > iHigh || !IsWorthIt(aJobs[iJob], 0, iTurn) || (iLow == STEP_SEA && IsBeginningNextDoor(aJobs[iJob]))))
					iJob++;
				if(iJob >= aJobs.size())
					break;
				StartSite(aJobs[iJob], n, iCity, iTurn, 0);
			}
		}
	}
}

// The laborers that can work on a tile from iTurn on, or go there then. An order also gets those that do less important work,
// and those of orders that stand below iPosition in its list iList (-1: the one of the roads). Position -1 leaves all orders alone
void CvLaborPower::CollectCandidates(Dispatch& kPlan, const CvPlot* pPlot, const CvCity* pSiteCity, bool bInterrupt, int iTurn, int iList, int iPosition, Source eSource, const std::map<int, Position>& kPositions, std::vector<Candidate>& aCandidates) const
{
	const int iPlot = pPlot->GetPlotIndex();
	const bool bPoolInReach = pSiteCity != NULL ? IsInPool(pSiteCity) : IsPoolInReach(pPlot);
	const CvCity* pLandCity = pSiteCity != NULL ? pSiteCity : (IsOwnLand(pPlot) ? GetSiteCity(pPlot) : NULL);
	const int iLandCity = pLandCity == NULL ? -1 : pLandCity->GetID();
	for(uint i = 0; i < m_aLaborers.size(); i++)
	{
		Laborer c = m_aLaborers[i];
		if(c.iPlot == iPlot || (eSource != FROM_ALL && (c.iHome == iList) != (eSource == FROM_OWN)) || !MayWorkOn(c, iLandCity))
			continue;
		const bool bLeaving = IsLeaving(c);
		if(bInterrupt)
			Recall(c);
		if(c.Ready() > iTurn || kPlan.incoming.count(i) || kPlan.next.count(i))
			continue;
		Candidate k;
		k.bOrder = false;
		k.iPosition = -1;
		k.iStep = NO_STEP;
		if(c.iPlot >= 0)
		{
			std::map<int, Site>::const_iterator it = m_kSites.find(c.iPlot);
			k.iStep = it == m_kSites.end() ? NO_STEP : it->second.iStep;
			if(!bInterrupt)
				continue;
			if(k.iStep <= STEP_URGENT_ROAD)
			{
				std::map<int, Position>::const_iterator itPosition = kPositions.find(c.iPlot);
				if(iPosition < 0 || itPosition == kPositions.end())
					continue;
				k.bOrder = true;
				if(itPosition->second.iCity != iList)
				{
					if(eSource != FROM_OWN || !bLeaving)
						continue;
					k.iPosition = MAX_INT;		// it did not leave yet, and its own city comes first
				}
				else if(itPosition->second.iPlace > iPosition)
					k.iPosition = itPosition->second.iPlace;
				else
					continue;
			}
		}
		k.iTurns = GetTravel(kPlan, c, pPlot, pSiteCity, bPoolInReach, k.iTo);
		k.iLaborer = (int)i;
		if(k.iTurns >= 0 && !(c.Travelling() && c.iFree > Now() && k.iTo != c.iAt))
			aCandidates.push_back(k);
	}
	std::sort(aCandidates.begin(), aCandidates.end());
}

// Roads and tiles outside of own land: the nearest laborers go, as many as the land needs
bool CvLaborPower::AssignLaborers(Dispatch& kPlan, CvPlot* pPlot, BuildTypes eBuild, int iStep, bool bInterrupt, int iTurn, int iPosition, const std::map<int, Position>& kPositions)
{
	const int iPlot = pPlot->GetPlotIndex();
	const int iNeed = GetNeed(pPlot, eBuild);
	if(IsEnemyLand(pPlot) && GetEnemyLandUsed(pPlot->getOwner()) + iNeed > GetEnemyLandCap(pPlot->getOwner()))
		return false;

	const CvCity* pLandCity = IsOwnLand(pPlot) ? GetSiteCity(pPlot) : NULL;
	std::vector<Candidate> aCandidates;
	CollectCandidates(kPlan, pPlot, NULL, bInterrupt, iTurn, -1, iPosition, FROM_ALL, kPositions, aCandidates);
	if(pLandCity && iNeed == 1)
	{
		Job j;
		j.pPlot = pPlot;
		j.iPlot = iPlot;
		j.eBuild = eBuild;
		j.iStep = iStep;
		// An urgent road may also use someone already working on the
		// automatic site it supersedes. Leave the site alone until a crew wins.
		if(bInterrupt && m_kSites.count(iPlot))
		{
			for(uint n = 0; n < m_aLaborers.size(); n++)
			{
				const Laborer& c = m_aLaborers[n];
				if(c.iPlot == iPlot && c.Ready() <= iTurn && MayWorkOn(c, pLandCity->GetID()))
				{
					Candidate k = {false, 0, NO_STEP, -1, (int)n, c.iAt};
					aCandidates.insert(aCandidates.begin(), k);
					break;
				}
			}
		}
		Support(kPlan, j, pLandCity->GetID(), iTurn, aCandidates, 1);
		return !j.aiArrival.empty();
	}
	if((int)aCandidates.size() < iNeed)
		return false;
	if(m_kSites.find(iPlot) != m_kSites.end())
		DropSite(iPlot);
	Site kSite = {eBuild, iStep};
	m_kSites[iPlot] = kSite;
	for(int i = 0; i < iNeed; i++)
	{
		const Candidate& k = aCandidates[i];
		Laborer& c = m_aLaborers[k.iLaborer];
		if(bInterrupt)
			Recall(c);
		if(k.iTurns > 0)
			Depart(c, k.iTo, iTurn, k.iTurns);
		Give(k.iLaborer, iPlot);
	}
	return true;
}

// An order for a tile of a city gets its full number of laborers before the next one of the list has its turn
void CvLaborPower::AssignOrder(Dispatch& kPlan, const Order& kOrder, int iCity, int iPlace, Source eSource, int iTurn, const std::map<int, Position>& kPositions)
{
	Job j;
	j.pPlot = PlotOf(kOrder.iPlot);
	j.iPlot = kOrder.iPlot;
	j.eBuild = kOrder.eBuild;
	j.iStep = STEP_ORDER;
	std::map<int, Site>::iterator it = m_kSites.find(j.iPlot);
	if(it != m_kSites.end() && it->second.eBuild == j.eBuild)
	{
		it->second.iStep = STEP_ORDER;		// laborers may already do it by themselves
		for(uint i = 0; i < m_aLaborers.size(); i++)
			if(m_aLaborers[i].iPlot == j.iPlot) j.aiArrival.push_back(std::max(0, m_aLaborers[i].iFree - iTurn));
		if((int)j.aiArrival.size() >= GetMaxOnTile())
			return;
	}
	else
	{
		if(WhyStopped(j.pPlot, j.eBuild, STEP_ORDER) != NULL)
			return;
		if(it != m_kSites.end())
			DropSite(j.iPlot);
	}
	std::vector<Candidate> aCandidates;
	CollectCandidates(kPlan, j.pPlot, m_pPlayer->getCity(iCity), true, iTurn, iCity, iPlace, eSource, kPositions, aCandidates);
	if(eSource == FROM_OTHERS)
		CollectCandidates(kPlan, j.pPlot, m_pPlayer->getCity(iCity), true, iTurn, iCity, iPlace, FROM_OWN, kPositions, aCandidates);
	std::vector<Candidate> aRemote;
	for(uint i = 0; i < aCandidates.size(); i++)
	{
		const Candidate& k = aCandidates[i];
		if(k.iTurns > 0)
			aRemote.push_back(k);
		else if(IsWorthIt(j, 0, iTurn))
		{
			Recall(m_aLaborers[k.iLaborer]);
			StartSite(j, k.iLaborer, iCity, iTurn, 0);
		}
	}
	// The second pass sees visitors already here as well as our absent
	// workers. Compare all those choices before reserving a distant seat.
	if(eSource == FROM_OTHERS)
		Support(kPlan, j, iCity, iTurn, aRemote, GetMaxOnTile());
}

// The laborers of a city serve its own list first. What is left serves the roads and then the lists of the other cities
void CvLaborPower::AssignOrders(Dispatch& kPlan, int iTurn)
{
	if(m_aOrders.empty() && m_aRoads.empty())
		return;
	std::map<int, Position> kPositions;
	GetPositions(kPositions);
	std::vector<int> aiCities;
	std::vector< std::vector<int> > aaiOrders;
	uint iLongest = 0;
	for(int iPass = 0; iPass < 2; iPass++)
	{
		int iLoop;
		for(const CvCity* pCity = m_pPlayer->firstCity(&iLoop); pCity != NULL && !m_aOrders.empty(); pCity = m_pPlayer->nextCity(&iLoop))
		{
			std::vector<int> aiOrders;
			if(IsPriority(pCity) == (iPass == 0))
				GetOrdersOf(pCity->GetID(), aiOrders);
			if(aiOrders.empty())
				continue;
			aiCities.push_back(pCity->GetID());
			aaiOrders.push_back(aiOrders);
			iLongest = std::max(iLongest, (uint)aiOrders.size());
		}
	}
	for(uint i = 0; i < aiCities.size(); i++)
		for(uint k = 0; k < aaiOrders[i].size(); k++)
			AssignOrder(kPlan, m_aOrders[aaiOrders[i][k]], aiCities[i], (int)k, FROM_OWN, iTurn, kPositions);
	AssignQueue(kPlan, iTurn, kPositions);
	for(uint k = 0; k < iLongest; k++)
		for(uint i = 0; i < aiCities.size(); i++)
			if(k < aaiOrders[i].size()) AssignOrder(kPlan, m_aOrders[aaiOrders[i][k]], aiCities[i], (int)k, FROM_OTHERS, iTurn, kPositions);
}

// The list with an order: that of the city of the tile, or -1 for the one of the roads
int CvLaborPower::GetOrderCity(const Order& kOrder) const
{
	const CvPlot* pPlot = PlotOf(kOrder.iPlot);
	const CvCity* pCity = IsOwnLand(pPlot) ? GetSiteCity(pPlot) : NULL;
	return pCity == NULL ? -1 : pCity->GetID();
}

void CvLaborPower::GetOrdersOf(int iCity, std::vector<int>& aiOrders) const
{
	std::vector< std::pair<int, int> > aRanks;
	for(uint i = 0; i < m_aOrders.size(); i++)
		if(GetOrderCity(m_aOrders[i]) == iCity) aRanks.push_back(std::make_pair(m_aOrders[i].iRank, (int)i));
	std::sort(aRanks.begin(), aRanks.end());
	aiOrders.clear();
	for(uint i = 0; i < aRanks.size(); i++)
		aiOrders.push_back(aRanks[i].second);
}

// Tile of an order or an urgent road -> its place
void CvLaborPower::GetPositions(std::map<int, Position>& kPositions) const
{
	kPositions.clear();
	Position k;
	int iLoop;
	std::vector<int> aiOrders;
	for(const CvCity* pCity = m_pPlayer->firstCity(&iLoop); pCity != NULL && !m_aOrders.empty(); pCity = m_pPlayer->nextCity(&iLoop))
	{
		k.iCity = pCity->GetID();
		GetOrdersOf(k.iCity, aiOrders);
		for(k.iPlace = 0; k.iPlace < (int)aiOrders.size(); k.iPlace++)
			kPositions[m_aOrders[aiOrders[k.iPlace]].iPlot] = k;
	}
	std::vector<QueueItem> aQueue;
	GetQueue(aQueue);
	k.iCity = -1;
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
void CvLaborPower::AssignQueue(Dispatch& kPlan, int iTurn, const std::map<int, Position>& kPositions)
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
				AssignTiles(kPlan, aTiles, true, iTurn, iPass == 0 ? (int)i : -1, iPass == 0, kPositions);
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
				AssignLaborers(kPlan, pPlot, o.eBuild, STEP_ORDER, true, iTurn, (int)i, kPositions);
		}
	}
}

// Roads that are not urgent
void CvLaborPower::AssignRoads(Dispatch& kPlan, int iTurn)
{
	std::vector<RoadTile> aTiles;
	const std::map<int, Position> kPositions;		// takes nobody from an order
	if(IsAI())
	{
		CollectAIRoads(aTiles);
		AssignTiles(kPlan, aTiles, false, iTurn, -1, false, kPositions);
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
		AssignTiles(kPlan, aTiles, false, iTurn, -1, false, kPositions);
	}
}

void CvLaborPower::AssignTiles(Dispatch& kPlan, std::vector<RoadTile>& aTiles, bool bUrgent, int iTurn, int iPosition, bool bOne, const std::map<int, Position>& kPositions)
{
	std::sort(aTiles.begin(), aTiles.end());
	for(uint i = 0; i < aTiles.size(); i++)
	{
		CvPlot* pPlot = PlotOf(aTiles[i].iPlot);
		const int iStep = bUrgent ? STEP_URGENT_ROAD : STEP_ROAD;
		const BuildTypes eBuild = GetRoadBuild(pPlot, aTiles[i].eRoute);
		std::map<int, Site>::iterator it = m_kSites.find(aTiles[i].iPlot);
		if(it != m_kSites.end() && (!bUrgent || it->second.iStep <= STEP_URGENT_ROAD))
			continue;
		if(WhyStopped(pPlot, eBuild, iStep) != NULL)
			continue;
		if(AssignLaborers(kPlan, pPlot, eBuild, iStep, bUrgent, iTurn, iPosition, kPositions))
		{
			if(bOne)
				break;
		}
		else if(!bUrgent && !IsEnemyLand(pPlot))
		{
			bool bIdle = false;
			for(uint n = 0; n < m_aLaborers.size() && !bIdle; n++)
				bIdle = m_aLaborers[n].iPlot < 0 && m_aLaborers[n].Ready() <= iTurn;
			if(!bIdle)
				break;
		}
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

// An assigned LP is available for its next site on the turn *after*
// completion. This projection never changes its current assignment.
int CvLaborPower::FinishDelay(int iPlot, int iTurn) const
{
	const std::map<int, Site>::const_iterator it = m_kSites.find(iPlot);
	if(it == m_kSites.end())
		return -1;
	std::vector<int> aiArrival;
	for(uint i = 0; i < m_aLaborers.size(); i++)
	{
		const Laborer& c = m_aLaborers[i];
		if(c.iPlot == iPlot && c.iBlocked < 0)
			aiArrival.push_back(std::max(0, c.iFree - iTurn));
	}
	return GetTurnsWith(PlotOf(iPlot), it->second.eBuild, aiArrival, iTurn);
}

// Someone on the way keeps its site while that still needs it. An order or more important work of the same
// city may take it instead of one more helper. A lock permits the original trip and job, never a second one
bool CvLaborPower::MayTurnTo(const Dispatch& kPlan, int iLaborer, const Job& j, int iCity) const
{
	const std::map<int, Dispatch::Former>::const_iterator it = kPlan.incoming.find(iLaborer);
	const Laborer& c = m_aLaborers[iLaborer];
	if(it == kPlan.incoming.end() || c.iAt != iCity || c.iPlot >= 0)
		return false;
	if(it->second.iPlot == j.iPlot)
		return true;
	return MayWorkOn(c, iCity) && (j.iStep == STEP_ORDER || j.iStep < it->second.iStep || m_kSites.count(it->second.iPlot));
}

// Compare complete crews, not single additions to a half-empty forecast.
// For each number of people from each source the earliest arrivals are
// optimal. Enumerate those short prefixes in order of preference. A tie
// never reserves another traveller, even if that traveller is already
// on the way. Future successors are claimed only for this assignment pass.
void CvLaborPower::Support(Dispatch& kPlan, Job& j, int iCity, int iTurn, const std::vector<Candidate>& aCandidates, int iCap)
{
	const int iRoom = iCap - (int)j.aiArrival.size();
	if(iRoom <= 0)
		return;
	if(aCandidates.empty())
	{
		std::map<int, Dispatch::Former>::const_iterator it = kPlan.incoming.begin();
		while(it != kPlan.incoming.end() && !MayTurnTo(kPlan, it->first, j, iCity)) ++it;
		if(it == kPlan.incoming.end())
			return;
	}
	const std::map<int, Site>::const_iterator itSite = m_kSites.find(j.iPlot);
	const bool bReplace = itSite != m_kSites.end() && j.iStep == STEP_URGENT_ROAD && itSite->second.iStep > STEP_URGENT_ROAD;
	if(!bReplace && itSite != m_kSites.end() && (itSite->second.eBuild != j.eBuild || itSite->second.iStep != j.iStep))
		return;		// a road or a higher priority order took this tile

	typedef std::pair<int, int> Arrival;	// delay, index
	std::vector<Arrival> aHere, aComing, aNew;
	std::set<int> offered;
	for(uint i = 0; i < aCandidates.size(); i++)
	{
		const Candidate& k = aCandidates[i];
		if(kPlan.next.count(k.iLaborer) || k.iTurns < 0)
			continue;
		aNew.push_back(Arrival(k.iTurns, (int)i));	// ties retain the old source ordering
		offered.insert(k.iLaborer);
	}
	for(uint n = 0; n < m_aLaborers.size(); n++)
	{
		const Laborer& c = m_aLaborers[n];
		if(c.iAt != iCity || c.iPlot == j.iPlot || c.iBlocked >= 0 || c.iWait >= iTurn ||
			offered.count(n) || kPlan.next.count(n))
			continue;
		if(kPlan.incoming.count(n) && c.iPlot < 0)
		{
			if(MayTurnTo(kPlan, (int)n, j, iCity))
				aComing.push_back(Arrival(c.iFree - iTurn, (int)n));
			continue;
		}
		if(!MayWorkOn(c, iCity))
			continue;
		const int iDelay = c.iPlot < 0 ? c.iFree - iTurn : FinishDelay(c.iPlot, iTurn);
		if(iDelay > 0)
			aHere.push_back(Arrival(iDelay, (int)n));
	}
	for(uint i = 0; i < m_aTransfers.size(); i++)
	{
		const Transfer& t = m_aTransfers[i];
		const int iKey = -1 - (int)i;
		if(t.iTo == iCity && !t.Blocked() && !kPlan.next.count(iKey))
			aHere.push_back(Arrival(std::max(0, t.iArrival - iTurn), iKey));
	}
	if(aNew.empty() && aComing.empty())
		return;
	std::sort(aHere.begin(), aHere.end());
	std::sort(aComing.begin(), aComing.end());
	std::sort(aNew.begin(), aNew.end());

	// Equal arrival times retain candidate order.
	int iBest = MAX_INT, iUseHere = 0, iUseComing = 0, iSend = 0;
	for(int n = 0; n <= iRoom && n <= (int)aNew.size(); n++)
	{
		std::vector<int> aWithNew = j.aiArrival;
		for(int i = 0; i < n; i++) aWithNew.push_back(aNew[i].first);
		for(int k = 0; k + n <= iRoom && k <= (int)aComing.size(); k++)
		{
			if(k > 0) aWithNew.push_back(aComing[k - 1].first);
			std::vector<int> aTest = aWithNew;
			for(int m = 0; m + k + n <= iRoom && m <= (int)aHere.size(); m++)
			{
				if(m > 0) aTest.push_back(aHere[m - 1].first);
				const int iFinish = GetTurnsWith(j.pPlot, j.eBuild, aTest, iTurn);
				if(iFinish > 0 && iFinish < iBest)
				{
					iBest = iFinish;
					iUseHere = m;
					iUseComing = k;
					iSend = n;
				}
			}
		}
	}
	if(bReplace && iUseComing + iSend > 0)
		DropSite(j.iPlot);
	for(int i = 0; i < iUseHere; i++)
		kPlan.next[aHere[i].second] = j.iPlot;
	for(int i = 0; i < iUseComing; i++)
	{
		const Arrival& a = aComing[i];
		StartSite(j, a.second, iCity, iTurn, a.first);
		kPlan.incoming.erase(a.second);
	}
	for(int i = 0; i < iSend; i++)
	{
		const Candidate& k = aCandidates[aNew[i].second];
		Recall(m_aLaborers[k.iLaborer]);
		StartSite(j, k.iLaborer, k.iTo, iTurn, k.iTurns);
	}
}

// The existing job order is retained. Prefer a quicker helper, using
// backlog, then stable laborer order to break equally fast trips.
void CvLaborPower::AssignPool(Dispatch& kPlan, std::vector<CityJobs>& aCities, int iLow, int iHigh, int iTurn)
{
	std::vector<int> aiFree;
	for(uint n = 0; n < m_aLaborers.size(); n++)
	{
		const Laborer& c = m_aLaborers[n];
		if(c.iPlot >= 0 || c.Ready() > iTurn || c.iWait >= iTurn || IsLocked(c.iHome) || c.iAt != c.iHome || c.Travelling())
			continue;
		const int iAt = FindCity(aCities, c.iAt);
		if(iAt >= 0 && aCities[iAt].bPool)
			aiFree.push_back((int)n);
	}
	if(aiFree.empty() && kPlan.incoming.empty())
		return;
	std::vector< std::pair<Job, std::pair<int, int> > > aJobs;
	std::map<int, int> kWaiting;
	for(uint i = 0; i < aCities.size(); i++)
	{
		kWaiting[aCities[i].iID] = GetWaitingJobs(aCities[i], STEP_NEW_LAND, STEP_CLEAR);
		for(uint j = 0; j < aCities[i].aJobs.size(); j++)
		{
			const Job& k = aCities[i].aJobs[j];
			if(k.iStep >= iLow && k.iStep <= iHigh && (int)k.aiArrival.size() < GetMaxOnTile() &&
				!(aCities[i].bPool && IsPriority(aCities[i].pCity)))
				aJobs.push_back(std::make_pair(k, std::make_pair((int)i, (int)j)));
		}
	}
	std::sort(aJobs.begin(), aJobs.end());
	for(uint j = 0; j < aJobs.size(); j++)
	{
		CityJobs& city = aCities[aJobs[j].second.first];
		Job& job = city.aJobs[aJobs[j].second.second];
		std::vector<Candidate> aCandidates;
		for(uint n = 0; city.bPool && n < aiFree.size(); n++)
		{
			const Laborer& c = m_aLaborers[aiFree[n]];
			if(c.iPlot >= 0 || c.iAt == city.iID)
				continue;
			const int iTurns = kPlan.GetAidTurns(c, city.iID);
			if(iTurns < 0)
				continue;
			Candidate k = {false, iTurns, -kWaiting[c.iAt], -1, aiFree[n], city.iID};
			aCandidates.push_back(k);
		}
		std::sort(aCandidates.begin(), aCandidates.end());
		Support(kPlan, job, city.iID, iTurn, aCandidates, GetMaxOnTile());
	}
}

// A preferred city may take people off less important work, except roads,
// other priority cities and the player's orders. Keep both job lists exact.
void CvLaborPower::AssignPriority(Dispatch& kPlan, std::vector<CityJobs>& aCities, int iTurn)
{
	for(uint i = 0; i < aCities.size(); i++)
	{
		const int iCity = aCities[i].iID;
		if(!aCities[i].bPool || !IsPriority(aCities[i].pCity))
			continue;
		for(uint j = 0; j < aCities[i].aJobs.size(); j++)
		{
			Job& job = aCities[i].aJobs[j];
			if(job.iStep == STEP_SEA)
				break;		// the last ones: nobody comes for them, and the city itself has roads to do before
			std::vector<Candidate> aCandidates;
			std::map<int, int> kPrior;
			for(uint n = 0; n < m_aLaborers.size(); n++)
			{
				const Laborer& c = m_aLaborers[n];
				const int iAt = FindCity(aCities, c.iAt);
				if(c.Ready() > iTurn || c.iWait >= iTurn || !MayWorkOn(c, iCity) || iAt < 0 || !aCities[iAt].bPool)
					continue;
				if(c.iAt == iCity)
				{
					if(c.iPlot < 0 && !kPlan.incoming.count(n) && IsWorthIt(job, 0, iTurn))
						StartSite(job, (int)n, iCity, iTurn, 0);
					continue;
				}
				if(c.Travelling() || c.iAt != c.iHome)
					continue;
				Candidate k = {false, 0, NO_STEP, -1, (int)n, iCity};
				if(c.iPlot >= 0)
				{
					const std::map<int, Site>::const_iterator it = m_kSites.find(c.iPlot);
					if(it == m_kSites.end() || IsClosed(it->second.iStep) || it->second.iStep <= job.iStep || IsPriority(aCities[iAt].pCity))
						continue;
					k.iStep = it->second.iStep;
					kPrior[n] = c.iPlot;
				}
				k.iTurns = kPlan.GetAidTurns(c, iCity);
				if(k.iTurns >= 0) aCandidates.push_back(k);
			}
			std::sort(aCandidates.begin(), aCandidates.end());
			Support(kPlan, job, iCity, iTurn, aCandidates, GetMaxOnTile());
			for(std::map<int, int>::const_iterator it = kPrior.begin(); it != kPrior.end(); ++it)
			{
				const Laborer& c = m_aLaborers[it->first];
				if(c.iPlot != job.iPlot)
					continue;
				std::vector<Job>& old = aCities[FindCity(aCities, c.iFromAt)].aJobs;
				for(uint k = 0; k < old.size(); k++)
					if(old[k].iPlot == it->second && !old[k].aiArrival.empty())
						old[k].aiArrival.erase(std::min_element(old[k].aiArrival.begin(), old[k].aiArrival.end()));
			}
		}
	}
}

// Cities that share their laborers
bool CvLaborPower::IsInPool(const CvCity* pCity) const
{
	if(pCity->isCapital() || pCity->IsRouteToCapitalConnected())
		return true;
	return pCity->isCoastal() && Sum(BONUS_COAST_SHARES) > 0;
}

// Can laborers work on a tile outside from this place, without a route between cities? They stay on their landmass,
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

// Roads and land outside: is one of the cities that share laborers near enough?
bool CvLaborPower::IsPoolInReach(const CvPlot* pPlot) const
{
	int iLoop;
	for(const CvCity* pCity = m_pPlayer->firstCity(&iLoop); pCity != NULL; pCity = m_pPlayer->nextCity(&iLoop))
	{
		if(IsInReach(pCity->plot(), pPlot, GetMaxDistanceOutside()) && IsInPool(pCity))
			return true;
	}
	return false;
}

bool CvLaborPower::IsLeaving(const Laborer& kLaborer) const
{
	return kLaborer.iDepart == Now() + 1 && kLaborer.iFree > kLaborer.iDepart;
}

// Return time and the city the laborer will actually reach. Short local
// road steps and the original outside radius are independent of sharing.
int CvLaborPower::GetTravel(Dispatch& kPlan, const Laborer& c, const CvPlot* pPlot, const CvCity* pSiteCity, bool bPoolInReach, int& iTo) const
{
	iTo = c.iAt;
	const CvCity* pAt = m_pPlayer->getCity(c.iAt);
	if(!pAt || c.iBlocked >= 0)
		return -1;
	if(pSiteCity)
	{
		iTo = pSiteCity->GetID();
		if(c.iAt == iTo)
			return c.iLast >= 0 && c.iWait >= 0 ? GetLocalTravelTurns() : 0;
		return bPoolInReach && IsInPool(pAt) ? kPlan.GetAidTurns(c, iTo) : -1;
	}
	const CvPlot* pFrom = c.iLast >= 0 ? PlotOf(c.iLast) : pAt->plot();
	if(IsInReach(pFrom, pPlot, GetRoadStepTiles()))
		return 0;

	const CvCity* pLand = IsOwnLand(pPlot) ? GetSiteCity(pPlot) : NULL;
	if(pLand && pLand != pAt && IsInPool(pAt) && IsInPool(pLand))
	{
		iTo = pLand->GetID();
		return kPlan.GetAidTurns(c, iTo);
	}
	const int iRange = GetMaxDistanceOutside();
	if(IsInReach(pAt->plot(), pPlot, iRange))
		return GetLocalTravelTurns();
	if(!bPoolInReach || !IsInPool(pAt))
		return -1;
	int iBest = -1, iLoop;
	for(const CvCity* pCity = m_pPlayer->firstCity(&iLoop); pCity; pCity = m_pPlayer->nextCity(&iLoop))
	{
		if(!IsInPool(pCity) || !IsInReach(pCity->plot(), pPlot, iRange))
			continue;
		const int iTurns = kPlan.GetAidTurns(c, pCity->GetID());
		if(iTurns >= 0 && (iBest < 0 || iTurns < iBest || (iTurns == iBest && pCity->GetID() < iTo)))
		{
			iBest = iTurns;
			iTo = pCity->GetID();
		}
	}
	return iBest;
}

bool CvLaborPower::IsAtEmptySea(const Laborer& kLaborer) const
{
	const std::map<int, Site>::const_iterator it = m_kSites.find(kLaborer.iPlot);
	return kLaborer.iPlot >= 0 && it != m_kSites.end() && it->second.iStep == STEP_SEA;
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

void CvLaborPower::DropSite(int iPlot)
{
	for(uint i = 0; i < m_aLaborers.size(); i++)
	{
		if(m_aLaborers[i].iPlot != iPlot)
			continue;
		m_aLaborers[i].iPlot = -1;
		Recall(m_aLaborers[i]);
	}
	m_kSites.erase(iPlot);
}

// The enemy walks onto a site: the laborers there run and are missing at home
void CvLaborPower::LoseSite(int iPlot)
{
	const int iNow = Now();
	int iLost = 0;
	for(uint i = 0; i < m_aLaborers.size(); i++)
	{
		Laborer& c = m_aLaborers[i];
		if(c.iPlot != iPlot)
			continue;
		c.iPlot = -1;
		if(c.Ready() > iNow)
		{
			Recall(c);
			continue;
		}
		c.iAt = c.iHome;
		c.iLast = c.iWait = -1;
		c.iFree = iNow + GetLostOnSiteTurns();
		c.iDepart = c.iBlocked = -1;
		c.bLost = true;
		iLost++;
	}
	m_kSites.erase(iPlot);
	if(iLost > 0)
		GAMEEVENTINVOKE_HOOK(GAMEEVENT_LaborPowerLost, m_pPlayer->GetID(), iLost, PlotOf(iPlot)->getX(), PlotOf(iPlot)->getY(), GetLostOnSiteTurns());
}

void CvLaborPower::UnitEntered(const CvUnit* pUnit, const CvPlot* pPlot)
{
	if(!pUnit->IsCombatUnit() || !IsEnabled())
		return;
	const int iPlot = pPlot->GetPlotIndex();
	for(int i = 0; i < MAX_CIV_PLAYERS; i++)
	{
		CvPlayer& kPlayer = GET_PLAYER((PlayerTypes)i);
		if(!kPlayer.isAlive() || !atWar(kPlayer.getTeam(), pUnit->getTeam()))
			continue;
		CvLaborPower* pLaborPower = kPlayer.GetLaborPower();
		if(pLaborPower->m_kSites.find(iPlot) != pLaborPower->m_kSites.end())
		{
			pLaborPower->LoseSite(iPlot);
			kPlayer.UpdateLaborPowerSync();
		}
	}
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
	return s_aaBonuses[BONUS_AT_SEA].empty() || m_pPlayer->GetPlayerTraits()->IsEmbarkedAllWater() || Sum(BONUS_AT_SEA) > 0;
}

bool CvLaborPower::IsEnemyOn(const CvPlot* pPlot) const
{
	const TeamTypes eTeam = m_pPlayer->getTeam();
	const IDInfo* pNode = pPlot->headUnitNode();
	if(pNode == NULL || !pPlot->isVisible(eTeam))
		return false;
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
	const Tables& t = GetTables();
	for(uint i = 0; i < t.abWorkerBuild.size(); i++)
	{
		const BuildTypes eBuild = (BuildTypes)i;
		if(t.abWorkerBuild[i] && GC.getBuildInfo(eBuild)->getImprovement() == pPlot->getImprovementType()
			&& m_pPlayer->canBuild(pPlot, eBuild, false, false, false /*bTestGold*/, true, true /*bIgnoreSame*/))
			return true;
	}
	return false;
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
		const bool bEnter = (bLikeBuild && CvUnitMovement::CanEnterTerritory(CvUnitMovement::Civilian(*m_pPlayer, 1, false), pPlot->getOwner()))
			|| (!bImprovement && IsSpecialAccess(pPlot));
		return bEnter ? NULL : "TXT_KEY_LABOR_POWER_WHY_NO_WAR";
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
	if(eBuild == NO_BUILD || !m_pPlayer->canBuild(pPlot, eBuild))
		return eBuild != NO_BUILD && IsBlockedNextDoor(pPlot, eBuild) ? "TXT_KEY_LABOR_POWER_WHY_NEXT_DOOR" : "TXT_KEY_LABOR_POWER_WHY_CANNOT_BUILD";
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
	if((int)m_aLaborers.size() < GetNeed(pPlot, eBuild))
		return "TXT_KEY_LABOR_POWER_WHY_TOO_FEW";
	return NULL;
}

const char* CvLaborPower::WhyNotBuild(CvPlot* pPlot, BuildTypes eBuild) const
{
	if(!IsEnabled() || m_pPlayer->getNumCities() == 0)
		return "TXT_KEY_LABOR_POWER_WHY_NO_LABOR_POWER";
	const Tables& t = GetTables();
	if(pPlot == NULL || eBuild < 0 || eBuild >= (int)t.abWorkerBuild.size() || !t.abWorkerBuild[eBuild] || pPlot->isCity() || !pPlot->isRevealed(m_pPlayer->getTeam()))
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
	if(!IsOwnLand(pPlot) && (int)m_aLaborers.size() < GetNeed(pPlot, eBuild))
		return "TXT_KEY_LABOR_POWER_WHY_TOO_FEW";
	if(IsEnemyLand(pPlot))
	{
		int iUsed = GetEnemyLandUsed(pPlot->getOwner());
		int iWorking, iComing, iArrival;
		GetSiteLaborers(pPlot->GetPlotIndex(), Now() + 1, iWorking, iComing, iArrival);
		iUsed -= iWorking + iComing;
		if(iUsed + GetNeed(pPlot, eBuild) > GetEnemyLandCap(pPlot->getOwner()))
			return "TXT_KEY_LABOR_POWER_WHY_CAP";
	}
	if(!IsOwnLand(pPlot))
	{
		bool bReach = false;
		int iLoop;
		const int iRange = GetMaxDistanceOutside();
		for(const CvCity* pCity = m_pPlayer->firstCity(&iLoop); pCity != NULL && !bReach; pCity = m_pPlayer->nextCity(&iLoop))
			bReach = IsInReach(pCity->plot(), pPlot, iRange);
		if(!bReach)
			return "TXT_KEY_LABOR_POWER_WHY_TOO_FAR";
	}
	return NULL;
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
	const UnitTypes eWorker = GetTrainingUnit();
	CvUnitEntry* pkWorker = eWorker == NO_UNIT ? NULL : GC.getUnitInfo(eWorker);
	if(!pkWorker)
		return NO_BUILD;
	const Tables& t = GetTables();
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
		if(!IsLaborPowerBuild(eBuild) || !pkWorker->GetBuilds(eBuild))
			continue;
		CvBuildInfo* pkBuild = GC.getBuildInfo(eBuild);
		CvImprovementEntry* pkImp = GC.getImprovementInfo((ImprovementTypes)pkBuild->getImprovement());
		if(eResource != NO_RESOURCE && (!pkImp->IsImprovementResourceTrade(eResource) || pkBuild->isResourceRemove(eResource)))
			continue;
		if(eResource == NO_RESOURCE && eFeature != NO_FEATURE && (eFeature == t.eForest || eFeature == t.eJungle) && pkBuild->isFeatureRemove(eFeature))
			continue;
		if(m_pPlayer->canBuild(pPlot, eBuild))
			return eBuild;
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
// then the original terrain rules. Only automatic terrain builds may be replaced:
// by a unique, or by the connection of a strategic resource that came to light.
BuildTypes CvLaborPower::ChooseAutomaticBuild(CvPlot* pPlot, int& iStep) const
{
	iStep = NO_STEP;
	if(!IsEnabled() || !IsOwnLand(pPlot) || pPlot->isCity() || pPlot->isMountain() || pPlot->isImpassable() || IsLeftAlone(pPlot))
		return NO_BUILD;

	const Tables& t = GetTables();
	BuildTypes eBuild = NO_BUILD;
	bool bResource = false;
	bool bRebuild = false;
	bool bClear = false;
	bool bSea = false;
	const FeatureTypes eFeature = pPlot->getFeatureType();
	const ResourceTypes eResource = pPlot->getResourceType(m_pPlayer->getTeam());
	if(pPlot->IsImprovementPillaged() || pPlot->IsRoutePillaged())
	{
		if(m_pPlayer->canBuild(pPlot, t.eRepair))
			eBuild = t.eRepair;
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
	if(eBuild == NO_BUILD && eFeature != NO_FEATURE && eFeature == t.eFalloutFeature && m_pPlayer->canBuild(pPlot, t.eFallout))
		eBuild = t.eFallout;
	if(eBuild == NO_BUILD && eResource != NO_RESOURCE)
	{
		// without the technology the tile waits for its own improvement
		int iBest = MAX_INT;
		const std::vector<BuildTypes>& aeBuilds = t.aaResourceBuilds[eResource];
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
	if(eBuild == NO_BUILD && !pPlot->isWater())
	{
		BuildTypes aeList[2] = {t.eFarm, t.ePost};
		if(eFeature != NO_FEATURE && eFeature == t.eForest) { aeList[0] = t.eMill; aeList[1] = NO_BUILD; }
		else if(eFeature != NO_FEATURE && eFeature == t.eJungle) { aeList[0] = t.ePost; aeList[1] = NO_BUILD; }
		else if(pPlot->isHills()) { aeList[0] = t.eMine; aeList[1] = NO_BUILD; }
		const bool bKeep = eFeature != NO_FEATURE && (eFeature == t.eForest || eFeature == t.eJungle);
		for(int i = 0; i < 2 && eBuild == NO_BUILD; i++)
		{
			if(aeList[i] != NO_BUILD && m_pPlayer->canBuild(pPlot, aeList[i]) && !(bKeep && GC.getBuildInfo(aeList[i])->isFeatureRemove(eFeature)))
				eBuild = aeList[i];
		}
		if(eBuild == NO_BUILD && m_pPlayer->isMinorCiv() && eFeature != NO_FEATURE && eFeature == t.eJungle && eResource == NO_RESOURCE
			&& pPlot->getImprovementType() == NO_IMPROVEMENT && t.eFarm != NO_BUILD && m_pPlayer->canBuild(pPlot, t.eFarm))
		{
			eBuild = t.eFarm;
			bClear = true;
		}
	}
	if(eBuild == NO_BUILD && pPlot->isWater() && eResource == NO_RESOURCE)
	{
		if(t.eFishery != NO_BUILD && m_pPlayer->canBuild(pPlot, t.eFishery))
			eBuild = t.eFishery;
		else if(t.eGasRig != NO_BUILD && m_pPlayer->canBuild(pPlot, t.eGasRig))
			eBuild = t.eGasRig;
		bSea = eBuild != NO_BUILD;
	}
	if(eBuild == NO_BUILD || (pPlot->isWater() && !CanWorkAtSea()))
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

// Work of one laborer in a turn: the speed of the player's worker unit with all its bonuses
int CvLaborPower::GetRate(BuildTypes eBuild, const CvCity* pCity, int iTurn) const
{
	const UnitClassTypes eClass = GetTables().eWorkerClass;
	int iRate = 100;
	if(eClass != NO_UNITCLASS)
	{
		const UnitTypes eUnit = GetTrainingUnit();		// city-states train none, but have a unit of their own
		CvUnitEntry* pkUnit = GC.getUnitInfo(eUnit != NO_UNIT ? eUnit : m_pPlayer->GetCivUnit(eClass));
		if(pkUnit != NULL)
			iRate = pkUnit->GetWorkRate();
	}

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
	const Tables& t = GetTables();
	// a broken road of the same kind is repaired, unless a broken improvement would be repaired first
	if(pPlot->IsRoutePillaged() && !pPlot->IsImprovementPillaged() && GC.getRouteInfo(pPlot->getRouteType())->getValue() >= GC.getRouteInfo(eRoute)->getValue())
		return t.eRepair;
	for(uint i = 0; i < t.abWorkerBuild.size(); i++)
		if(t.abWorkerBuild[i] && GC.getBuildInfo((BuildTypes)i)->getRoute() == eRoute) return (BuildTypes)i;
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
	if(!GC.GetBuildRouteFinder().GeneratePath(pFrom->getX(), pFrom->getY(), pTo->getX(), pTo->getY(), iFlags))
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
	if(!IsEnabled() || m_pPlayer->getNumCities() == 0)
		return "TXT_KEY_LABOR_POWER_WHY_NO_LABOR_POWER";
	eRoute = GetUsableRoute(eRoute);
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
		const bool bClosed = pPoint->isOwned() && !IsOwnLand(pPoint) && !IsEnemyLand(pPoint) && !IsSpecialAccess(pPoint);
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
	int iWork = 0, iLongest = 0, iMostLaborers = 1;
	bool bTroops = true;
	for(uint i = 0; i < r.aiPlots.size(); i++)
	{
		CvPlot* pPlot = PlotOf(r.aiPlots[i]);
		if(!NeedsRoad(pPlot, eRoute))
			continue;
		const BuildTypes eBuild = GetRoadBuild(pPlot, eRoute);
		if(eBuild == NO_BUILD)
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
		if(IsEnemyLand(pPlot) && GetEnemyLandCap(pPlot->getOwner()) < iNeed)
			bTroops = false;
		const int iTurns = GetTurns(pPlot, eBuild, iNeed);
		if(iTurns < 0)
			return "TXT_KEY_LABOR_POWER_WHY_CANNOT_BUILD";
		iWork += iTurns * iNeed;
		iLongest = std::max(iLongest, iTurns);
		iMostLaborers = std::max(iMostLaborers, iNeed);
	}
	if(r.iTiles == 0)
		return "TXT_KEY_LABOR_POWER_WHY_ROAD_EXISTS";
	r.iUpkeep = r.iUpkeep * std::max(0, 100 + m_pPlayer->GetRouteGoldMaintenanceMod()) / 100 * m_pPlayer->getHandicapInfo().getRouteCostPercent() / 100;

	// The road can be planned, but nobody can say when it is done while too few units stand in the land of the enemy
	if(!bTroops)
		return NULL;

	// An estimate: all laborers in reach of one end of the road work on it from the turn on which they can be there
	std::vector<int> aiArrival;
	Dispatch kPlan(*this);
	const CvPlot* apEnds[2] = {PlotOf(r.aiPlots.front()), PlotOf(r.aiPlots.back())};
	const bool abPool[2] = {IsPoolInReach(apEnds[0]), IsPoolInReach(apEnds[1])};
	int aiCity[2];
	for(int k = 0; k < 2; k++)
		aiCity[k] = IsOwnLand(apEnds[k]) ? GetSiteCity(apEnds[k])->GetID() : -1;
	for(uint i = 0; i < m_aLaborers.size(); i++)
	{
		if(m_aLaborers[i].bLost || m_aLaborers[i].iBlocked >= 0)
			continue;
		int iNearest = MAX_INT;
		for(int k = 0; k < 2; k++)
		{
			int iTo;
			const int iTurns = MayWorkOn(m_aLaborers[i], aiCity[k]) ? GetTravel(kPlan, m_aLaborers[i], apEnds[k], NULL, abPool[k], iTo) : -1;
			if(iTurns >= 0 && iTurns < iNearest) iNearest = iTurns;
		}
		if(iNearest < MAX_INT)
			aiArrival.push_back(iNearest + std::max(0, m_aLaborers[i].iFree - Now() - 1));
	}
	if((int)aiArrival.size() < iMostLaborers)
		return NULL;
	std::sort(aiArrival.begin(), aiArrival.end());
	const int iStart = aiArrival[iMostLaborers - 1];
	for(int iTurn = iStart + iLongest; r.iTurns < 0; iTurn++)
	{
		int iDone = 0;
		for(uint i = 0; i < aiArrival.size(); i++)
			iDone += std::max(0, iTurn - aiArrival[i]);
		if(iDone >= iWork)
			r.iTurns = iTurn;
	}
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
	UpdateLaborers(Now());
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
	UpdateLaborers(Now());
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
	UpdateLaborers(Now());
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
		std::vector<int> aiOrders, aiRanks;
		GetOrdersOf(iCity, aiOrders);
		for(uint j = 0; j < aiOrders.size(); j++)
			aiRanks.push_back(m_aOrders[aiOrders[j]].iRank);
		const int iAt = (int)(std::find(aiOrders.begin(), aiOrders.end(), (int)i) - aiOrders.begin());
		const int iLast = (int)aiOrders.size() - 1;
		const int iTo = iMove == MOVE_TOP ? 0 : (iMove == MOVE_BOTTOM ? iLast : iAt + iMove);
		if(iTo == iAt || iTo < 0 || iTo > iLast)
			return false;
		UpdateLaborers(Now());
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

	UpdateLaborers(Now());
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
	UpdateSites(false);
	return Done();
}

bool CvLaborPower::SetPriority(CvCity* pCity, bool bPriority)
{
	if(!IsEnabled() || pCity == NULL || pCity->getOwner() != m_pPlayer->GetID() || IsPriority(pCity) == bPriority)
		return false;
	UpdateLaborers(Now());
	if(bPriority)
		m_kPriority.insert(pCity->GetID());
	else
		m_kPriority.erase(pCity->GetID());
	return Done();
}

// Those that help elsewhere finish that tile and come home, those that did not leave yet stay
bool CvLaborPower::SetLocked(CvCity* pCity, bool bLocked)
{
	if(!IsEnabled() || pCity == NULL || pCity->getOwner() != m_pPlayer->GetID() || IsLocked(pCity->GetID()) == bLocked)
		return false;
	UpdateLaborers(Now());
	const int iCity = pCity->GetID();
	if(bLocked)
		m_kLocked.insert(iCity);
	else
		m_kLocked.erase(iCity);
	for(uint i = 0; bLocked && i < m_aLaborers.size(); i++)
	{
		const Laborer& c = m_aLaborers[i];
		if(c.iHome != iCity || c.iPlot < 0 || !IsLeaving(c))
			continue;
		const CvPlot* pPlot = PlotOf(c.iPlot);
		if(!IsOwnLand(pPlot) || GetSiteCity(pPlot) != pCity)
			Give(i, -1);
	}
	return Done();
}

// Keep the original idle/least-important-first rule. A locked city can
// still give. A visitor leaves from its actual location; in flight it must
// first finish the trip it has already begun.
int CvLaborPower::FindLaborerToSend(int iCity, int iTo, int& iTurns) const
{
	Dispatch kPlan(*this);
	int iBest = -1, iBestValue = -1;
	const int iModifier = iTo < 0 ? 0 : Sum(BONUS_TRANSFER_TURNS);
	iTurns = -1;
	for(uint i = 0; i < m_aLaborers.size(); i++)
	{
		Laborer c = m_aLaborers[i];
		if(c.iHome != iCity || c.bLost)
			continue;
		if(IsLeaving(c))
		{
			Recall(c);
			c.iFree = Now();
		}
		if(iTo < 0)
			return (int)i;
		if(c.iBlocked >= 0 || !m_pPlayer->getCity(c.iAt))
			continue;
		const int iTravel = kPlan.routes.Get(c.iAt, iTo).iTurns;
		if(iTravel < 0)
			continue;
		const int iLeg = iTravel > 0 ? std::max(1, iTravel + iModifier) : 0;
		const int iDuration = std::max(1, std::max(0, c.iFree - Now()) + iLeg);
		std::map<int, Site>::const_iterator it = m_kSites.find(c.iPlot);
		const int iValue = it == m_kSites.end() ? 1000 + (c.iFree <= Now() + 1 ? 1 : 0) : it->second.iStep;
		if(iValue > iBestValue || (iValue == iBestValue && iDuration < iTurns))
		{
			iBestValue = iValue;
			iBest = (int)i;
			iTurns = iDuration;
		}
	}
	return iBest;
}

const char* CvLaborPower::WhyNotTransfer(const CvCity* pFrom, const CvCity* pTo, int* piTurns, int* piCity, int* piLaborer) const
{
	if(!IsEnabled() || pFrom == NULL || pFrom->getOwner() != m_pPlayer->GetID() || (pTo != NULL && pTo->getOwner() != m_pPlayer->GetID()))
		return "TXT_KEY_LABOR_POWER_WHY_NO_LABOR_POWER";
	if(pFrom == pTo)
		return "TXT_KEY_LABOR_POWER_WHY_SAME_CITY";
	if(pFrom->GetLaborPower() <= 1)
		return "TXT_KEY_LABOR_POWER_WHY_KEEP_ONE";
	int iTurns;
	if(FindLaborerToSend(pFrom->GetID(), -1, iTurns) < 0)
		return "TXT_KEY_LABOR_POWER_WHY_ALL_MISSING";
	if(!pTo)
		return NULL;
	if(pTo->IsRazing())
		return "TXT_KEY_LABOR_POWER_WHY_RAZING";
	if(GetRoom(pTo) <= 0)
		return "TXT_KEY_LABOR_POWER_WHY_CITY_FULL";
	const int iLaborer = FindLaborerToSend(pFrom->GetID(), pTo->GetID(), iTurns);
	if(iLaborer < 0)
		return "TXT_KEY_LABOR_POWER_WHY_NO_ROUTE";
	Laborer c = m_aLaborers[iLaborer];
	Recall(c);
	if(piTurns) *piTurns = iTurns;
	if(piCity) *piCity = c.iAt;
	if(piLaborer) *piLaborer = iLaborer;
	return NULL;
}

int CvLaborPower::SendLaborer(CvCity* pFrom, CvCity* pTo)
{
	if(!IsEnabled())
		return -1;
	UpdateLaborers(Now());
	int iTurns = -1, iLaborer = -1;
	if(!pTo || WhyNotTransfer(pFrom, pTo, &iTurns, NULL, &iLaborer) != NULL)
		return -1;
	Transfer t;
	t.iID = m_iNextTransfer++;
	t.iFrom = pFrom->GetID();
	t.iTo = pTo->GetID();
	t.iTurn = Now();
	t.iArrival = t.iTurn + iTurns;
	t.iBefore = pFrom->GetLaborPower() + GetIncoming(t.iFrom);
	t.bBack = false;
	t.kOrigin = m_aLaborers[iLaborer];
	if(IsLeaving(t.kOrigin))
	{
		Recall(t.kOrigin);
		t.kOrigin.iFree = Now();
	}
	t.kOrigin.iPlot = -1;
	t.iBlocked = -1;
	t.iModifier = Sum(BONUS_TRANSFER_TURNS);
	t.iStart = std::max(t.iTurn, t.kOrigin.iFree);
	Give(iLaborer, -1);
	m_aLaborers.erase(m_aLaborers.begin() + iLaborer);
	pFrom->ChangeLaborPower(-1);
	m_aTransfers.push_back(t);
	Done();
	return t.iID;
}

const char* CvLaborPower::WhyNotUndo(const Transfer& t) const
{
	const CvCity* pFrom = t.iFrom < 0 ? NULL : m_pPlayer->getCity(t.iFrom);
	if(t.iTurn != Now() || t.bBack || pFrom == NULL)
		return "TXT_KEY_LABOR_POWER_WHY_NO_UNDO";
	return pFrom->GetLaborPower() + GetIncoming(t.iFrom) >= std::max(GetCap(pFrom), t.iBefore) ? "TXT_KEY_LABOR_POWER_WHY_GIVER_FULL" : NULL;
}

bool CvLaborPower::UndoTransfer(int iID)
{
	if(!IsEnabled())
		return false;
	UpdateLaborers(Now());
	for(int i = (int)m_aTransfers.size() - 1; i >= 0; i--)
	{
		const Transfer t = m_aTransfers[i];
		if(iID >= 0 && t.iID != iID)
			continue;
		if(WhyNotUndo(t) != NULL)
			return false;
		m_aTransfers.erase(m_aTransfers.begin() + i);
		for(uint j = i; j < m_aTransfers.size(); j++)
			if(m_aTransfers[j].iFrom == t.iFrom) m_aTransfers[j].iBefore++;
		m_pPlayer->getCity(t.iFrom)->ChangeLaborPower(1);
		m_aLaborers.push_back(t.kOrigin);		// undo cannot teleport an absent helper
		UpdateLaborers(Now());
		return Done();
	}
	return false;
}

int CvLaborPower::PlanRoad(const std::vector<CvPlot*>& apPoints, RouteTypes eRoute, bool bUrgent)
{
	RoadPreview kPreview;
	if(PreviewRoad(apPoints, eRoute, kPreview) != NULL)
		return -1;
	UpdateLaborers(Now());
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
	UpdateLaborers(Now());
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

bool CvLaborPower::IsPriority(const CvCity* pCity) const
{
	return m_kPriority.find(pCity->GetID()) != m_kPriority.end();
}

bool CvLaborPower::IsLocked(int iCity) const
{
	return !m_kLocked.empty() && m_kLocked.find(iCity) != m_kLocked.end();
}

int CvLaborPower::CountPool() const
{
	int iCount = 0;
	for(uint i = 0; i < m_aLaborers.size(); i++)
	{
		const CvCity* pAt = m_pPlayer->getCity(m_aLaborers[i].iAt);
		if(pAt != NULL && IsInPool(pAt)) iCount++;
	}
	return iCount;
}

void CvLaborPower::GetAvailable(CvPlot* pPlot, std::vector<Available>& aLaborers) const
{
	aLaborers.clear();
	if(!IsEnabled() || !pPlot || !m_pPlayer->getNumCities())
		return;
	const int iPlot = pPlot->GetPlotIndex();
	const int iTurn = Now() + 1;
	const CvCity* pCity = IsOwnLand(pPlot) ? GetSiteCity(pPlot) : NULL;
	const int iCity = pCity ? pCity->GetID() : -1;
	const int iMax = pCity ? GetMaxOnTile() : std::max(GetNeedOutside(IsEnemyLand(pPlot), false), GetNeedOutside(IsEnemyLand(pPlot), true));
	std::map<int, Position> kPositions;
	GetPositions(kPositions);
	const std::map<int, Position>::const_iterator it = kPositions.find(iPlot);
	const int iPosition = it != kPositions.end() && it->second.iCity == iCity ? it->second.iPlace : MAX_INT;
	Dispatch kPlan(*this);
	std::vector<Candidate> aCandidates;
	if(pCity)
	{
		CollectCandidates(kPlan, pPlot, pCity, true, iTurn, iCity, iPosition, FROM_OWN, kPositions, aCandidates);
		CollectCandidates(kPlan, pPlot, pCity, true, iTurn, iCity, iPosition, FROM_OTHERS, kPositions, aCandidates);
	}
	else
		CollectCandidates(kPlan, pPlot, NULL, true, iTurn, -1, iPosition, FROM_ALL, kPositions, aCandidates);

	// Each person appears once, whether already committed, immediately
	// available, or just finishing another order. Earliest local ties win.
	typedef std::pair<int, std::pair<bool, int> > Offer;
	std::vector<Offer> offers;
	std::set<int> offered;
	for(uint i = 0; i < aCandidates.size(); i++)
	{
		const Candidate& k = aCandidates[i];
		const Laborer& c = m_aLaborers[k.iLaborer];
		const int iFrom = IsLeaving(c) ? c.iFromAt : c.iAt;
		offers.push_back(Offer(k.iTurns, std::make_pair(iFrom != iCity, iFrom)));
		offered.insert(k.iLaborer);
	}
	for(uint i = 0; i < m_aLaborers.size(); i++)
	{
		const Laborer& c = m_aLaborers[i];
		if(c.iBlocked >= 0 || offered.count(i))
			continue;
		int iDelay = std::max(0, c.iFree - iTurn);
		if(c.iPlot != iPlot)
		{
			if(!pCity || c.iAt != iCity || !MayWorkOn(c, iCity) || c.iWait >= iTurn)
				continue;
			if(c.iPlot >= 0)
			{
				// one on the way turns to the order (MayTurnTo), unless its own order stands above
				const std::map<int, Position>::const_iterator itPosition = kPositions.find(c.iPlot);
				const std::map<int, Site>::const_iterator itSite = m_kSites.find(c.iPlot);
				const bool bAbove = itSite != m_kSites.end() && itSite->second.iStep == STEP_ORDER && itPosition != kPositions.end() && itPosition->second.iPlace <= iPosition;
				if(!c.Travelling() || c.iFree <= Now() || !IsOwnLand(PlotOf(c.iPlot)) || bAbove)
					iDelay = FinishDelay(c.iPlot, iTurn);
			}
			if(iDelay < 0)
				continue;
		}
		const int iFrom = c.Travelling() ? c.iFromAt : c.iAt;
		offers.push_back(Offer(iDelay, std::make_pair(iFrom != iCity, iFrom)));
	}
	for(uint i = 0; pCity && i < m_aTransfers.size(); i++)
	{
		const Transfer& t = m_aTransfers[i];
		if(t.iTo == iCity && !t.Blocked())
			offers.push_back(Offer(std::max(0, t.iArrival - iTurn), std::make_pair(false, iCity)));
	}
	std::sort(offers.begin(), offers.end());
	for(uint i = 0; i < offers.size() && (int)i < iMax; i++)
	{
		Available k = {offers[i].second.second, offers[i].first};
		aLaborers.push_back(k);
	}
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
		if(c.Ready() <= iTurn && !(c.Travelling() && c.iFree > Now()))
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
	return FinishDelay(iPlot, Now() + 1);
}

void CvLaborPower::CountLaborers(std::map<int, CityCount>& kCities) const
{
	kCities.clear();
	int iLoop;
	const CityCount kNone = {0, 0, 0, 0, 0, 0, 0, 0, 0};
	for(const CvCity* pCity = m_pPlayer->firstCity(&iLoop); pCity != NULL; pCity = m_pPlayer->nextCity(&iLoop))
	{
		CityCount& n = kCities[pCity->GetID()];
		n = kNone;
		n.iLaborers = pCity->GetLaborPower();
	}
	const int iNext = Now() + 1;
	std::map<int, CityCount>::iterator it;
	for(uint i = 0; i < m_aLaborers.size(); i++)
	{
		const Laborer& c = m_aLaborers[i];
		it = kCities.find(c.iHome);
		if(it == kCities.end())
			continue;
		CityCount& n = it->second;
		if(c.bLost && c.iFree > Now()) n.iMissing++;
		else if(c.Ready() > iNext || (c.Travelling() && c.iFree > Now())) n.iTravelling++;
		else if(c.iPlot >= 0) n.iWorking++;
		if(c.iAt == c.iHome)
			continue;
		n.iAway++;
		it = kCities.find(c.iAt);
		if(it != kCities.end() && (!c.Travelling() || c.Ready() <= Now()))
			it->second.iHelpers++;
	}
	for(it = kCities.begin(); it != kCities.end(); ++it)
	{
		CityCount& n = it->second;
		n.iIdle = std::max(0, n.iLaborers - n.iWorking - n.iTravelling - n.iMissing);
	}
	for(uint i = 0; i < m_aTransfers.size(); i++)
	{
		it = kCities.find(m_aTransfers[i].iTo);
		if(it != kCities.end())
			it->second.iIncoming++;
		it = kCities.find(m_aTransfers[i].iFrom);
		if(it != kCities.end())
			it->second.iOutgoing++;
	}
}

CvLaborPower::Waiting CvLaborPower::CountWaiting(const CvCity* pCity) const
{
	Waiting n;
	n.iAll = n.iRepair = n.iNewLand = n.iLocked = n.iWorked = n.iResource = n.iRest = n.iSea = 0;
	std::vector<CityJobs> aCities;
	CollectJobs(aCities, Now() + 1, pCity->GetID());
	const int iCity = FindCity(aCities, pCity->GetID());
	for(uint i = 0; iCity >= 0 && i < aCities[iCity].aJobs.size(); i++)
	{
		const Job& j = aCities[iCity].aJobs[i];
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
	return n;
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
CvPlot* CvLaborPower::GetRewardPlot(const CvPlot* pNear, BuildTypes& eBuild) const
{
	std::vector<CityJobs> aCities;
	CollectJobs(aCities, Now());
	const Job* pBest = NULL;
	int iBest = MAX_INT;
	for(uint i = 0; i < aCities.size(); i++)
	{
		const int iDistance = plotDistance(pNear->getX(), pNear->getY(), aCities[i].pCity->getX(), aCities[i].pCity->getY());
		uint iJob = 0;
		while(iJob < aCities[i].aJobs.size())
		{
			const Job& j = aCities[i].aJobs[iJob];
			// Replacements and resource creation must take normal construction time.
			// Water without a resource is only for idle laborers.
			if(j.aiArrival.empty() && j.iStep != STEP_SEA && (j.bRepair || j.pPlot->getImprovementType() == NO_IMPROVEMENT))
			{
				const ImprovementTypes eImp = (ImprovementTypes)GC.getBuildInfo(j.eBuild)->getImprovement();
				if(eImp == NO_IMPROVEMENT || GC.getImprovementInfo(eImp)->GetCreateItemMod() <= 2)
					break;
			}
			iJob++;
		}
		if(iJob < aCities[i].aJobs.size() && iDistance < iBest)
		{
			iBest = iDistance;
			pBest = &aCities[i].aJobs[iJob];
		}
	}
	if(pBest == NULL)
		return NULL;
	eBuild = pBest->eBuild;
	return pBest->pPlot;
}

CvPlot* CvLaborPower::FinishRewardPlot(const CvPlot* pNear)
{
	BuildTypes eBuild = NO_BUILD;
	CvPlot* pPlot = GetRewardPlot(pNear, eBuild);
	if(pPlot != NULL)
		Advance(pPlot, eBuild, 1, pPlot->getBuildTime(eBuild, m_pPlayer->GetID()), false);
	return pPlot;
}
