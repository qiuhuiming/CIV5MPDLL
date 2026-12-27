#include "CvGameCoreDLLPCH.h"
#include "CvLaborPowerRoutes.h"
#include "CvGameCoreUtils.h"
#include "CvPlayer.h"
#include "CvPlayerAI.h"
#include "CvTeam.h"
#include "CvCity.h"
#include "CvUnit.h"
#include "CvUnitMovement.h"
#include "CvPlot.h"
#include "CvMap.h"
#include "CvInfos.h"
#include "CvImprovementClasses.h"
#include "CvPolicyClasses.h"
#include "CvTraitClasses.h"
#include <algorithm>
#include <queue>

#include "LintFree.h"

namespace
{
// CvCity::IsBlockaded's SP water check uses getVisibleEnemyDefender,
// which tests invisibility but does not test whether the team sees the
// tile. Check both, also for LP ports opened without a harbor building.
bool PortBlocked(const CvCity& kCity)
{
	for(int iDX = -2; iDX <= 2; ++iDX)
	{
		for(int iDY = -2; iDY <= 2; ++iDY)
		{
			CvPlot* p = plotXYWithRangeCheck(kCity.getX(), kCity.getY(), iDX, iDY, 2);
			if(p && p->isVisible(kCity.getTeam()) && p->isWater() && p->getVisibleEnemyDefender(kCity.getOwner()))
				return true;
		}
	}
	return false;
}

enum Stage { OUTBOUND, SAILING, INLAND, NUM_STAGES };

struct Node
{
	CvLaborPowerRoutes::Trip trip;
	int iPlot, iLeft;

	Stage GetStage() const
	{
		return trip.iFromPort < 0 ? OUTBOUND : (trip.iToPort < 0 ? SAILING : INLAND);
	}

	// All land-only arrivals precede equally fast voyages. Within a stage
	// settle the earliest arrival with most moves left first. Fixed neighbor
	// order and plot index make the first equal label deterministic.
	bool operator<(const Node& other) const
	{
		if(trip.iTurns != other.trip.iTurns) return trip.iTurns > other.trip.iTurns;
		if(GetStage() != other.GetStage()) return GetStage() > other.GetStage();
		if(iLeft != other.iLeft) return iLeft < other.iLeft;
		return iPlot > other.iPlot;
	}
};

struct Arrival
{
	int iTurn, iLeft;
	Arrival() : iTurn(INT_MAX), iLeft(0) {}

	bool NoLaterThan(const Node& n) const
	{
		return iTurn < n.trip.iTurns || (iTurn == n.trip.iTurns && iLeft >= n.iLeft);
	}
};

// PathAdd starts a new turn only on leaving a tile with no movement
// remaining. An expensive last step can consume the rest of this turn.
// That transition is monotone, so one earliest label per (plot, stage)
// suffices. Keep land before and after the voyage separate.
class Frontier
{
public:
	Frontier(int iPlots, bool bSea) : m_iPlots(iPlots), m_aBest(iPlots * (bSea ? NUM_STAGES : 1)) {}

	void Offer(const Node& n)
	{
		// Before boarding we still have every option available after
		// disembarking, including simply walking to the destination.
		if(n.GetStage() == INLAND && m_aBest[n.iPlot].NoLaterThan(n))
			return;
		Arrival& a = m_aBest[n.GetStage() * m_iPlots + n.iPlot];
		if(a.NoLaterThan(n))
			return;
		a.iTurn = n.trip.iTurns;
		a.iLeft = n.iLeft;
		m_q.push(n);
	}

	bool Take(Node& n)
	{
		while(!m_q.empty())
		{
			n = m_q.top();
			m_q.pop();
			const Arrival& a = m_aBest[n.GetStage() * m_iPlots + n.iPlot];
			if(a.iTurn == n.trip.iTurns && a.iLeft == n.iLeft)
				return true;
		}
		return false;
	}

private:
	int m_iPlots;
	std::vector<Arrival> m_aBest;
	std::priority_queue<Node> m_q;
};
}

CvLaborPowerRoutes::CvLaborPowerRoutes(const CvPlayer& kPlayer, int iLandMoves, int iSeaMoves, int iHandlingTurns)
	: m_kPlayer(kPlayer), m_iSeaMoves(std::max(1, iSeaMoves)), m_iHandlingTurns(std::max(0, iHandlingTurns)),
	  m_kWalker(kPlayer, std::max(1, iLandMoves), false), m_kSailor(kPlayer, m_iSeaMoves, true),
	  m_iTurn(-1), m_iDenominator(0), m_bSea(false), m_iNearTurns(0)
{
}

void CvLaborPowerRoutes::Clear()
{
	m_aTiles.clear();
	m_kRows.clear();
	m_kNear.clear();
	m_iTurn = -1;
}

void CvLaborPowerRoutes::Init()
{
	const CvTeam& kTeam = GET_TEAM(m_kPlayer.getTeam());
	m_iTurn = GC.getGame().getGameTurn();
	m_iDenominator = GC.getMOVE_DENOMINATOR();
	// LP rule: roads in the land of an enemy are for those with Lightning Warfare.
	const PolicyTypes eLightning = (PolicyTypes)GC.getInfoTypeForString("POLICY_LIGHTNING_WARFARE", true);
	m_kWalker.bEnemyRoutes = m_kSailor.bEnemyRoutes = eLightning != NO_POLICY && m_kPlayer.GetPlayerPolicies()->HasPolicy(eLightning)
		&& !m_kPlayer.GetPlayerPolicies()->IsPolicyBlocked(eLightning);
	// SP gives Optics, Astronomy and Navigation to the team directly.
	m_kSailor.iBaseMoves = std::max(1, m_iSeaMoves + kTeam.getEmbarkedExtraMoves());

	m_aTiles.assign(GC.getMap().numPlots(), Tile());
	int iPorts = 0;
	int iLoop;
	const bool bEmbark = kTeam.canEmbark() || m_kPlayer.GetPlayerTraits()->IsEmbarkedAllWater();
	for(const CvCity* p = bEmbark ? m_kPlayer.firstCity(&iLoop) : NULL; p; p = m_kPlayer.nextCity(&iLoop))
	{
		if(p->isCoastal() && !PortBlocked(*p))
		{
			m_aTiles[p->plot()->GetPlotIndex()].bPort = true;
			++iPorts;
		}
	}
	m_bSea = iPorts >= 2;
}

CvLaborPowerRoutes::Trip CvLaborPowerRoutes::Get(int iFromCity, int iToCity)
{
	return Search(iFromCity, iToCity, INT_MAX);
}

CvLaborPowerRoutes::Trip CvLaborPowerRoutes::GetNear(int iFromCity, int iToCity, int iMaxTurns)
{
	const Trip trip = Search(iFromCity, iToCity, iMaxTurns);
	return trip.iTurns <= iMaxTurns ? trip : Trip();
}

CvLaborPowerRoutes::Trip CvLaborPowerRoutes::Search(int iFromCity, int iToCity, int iMaxTurns)
{
	Trip none;
	if(iFromCity < 0 || iToCity < 0)
		return none;
	const CvCity* pFrom = m_kPlayer.getCity(iFromCity);
	if(!pFrom || !m_kPlayer.getCity(iToCity))
		return none;
	if(iFromCity == iToCity)
	{
		none.iTurns = 0;
		return none;
	}
	if(m_iTurn != GC.getGame().getGameTurn())
		Clear();
	if(m_aTiles.empty())
		Init();
	std::map<int, Row>::iterator it = m_kRows.find(iFromCity);	// a full row answers both questions
	if(it == m_kRows.end())
	{
		const bool bNear = iMaxTurns != INT_MAX;
		if(bNear && m_iNearTurns != iMaxTurns)
		{
			m_kNear.clear();
			m_iNearTurns = iMaxTurns;
		}
		const std::pair<std::map<int, Row>::iterator, bool> kNew = (bNear ? m_kNear : m_kRows).insert(std::make_pair(iFromCity, Row()));
		it = kNew.first;
		if(kNew.second)
			Find(*pFrom->plot(), it->second, iMaxTurns);
	}
	const Row::const_iterator dest = it->second.find(iToCity);
	return dest == it->second.end() ? none : dest->second;
}

// Where the traveler may be. The rules are the unit's own, asked for a
// civilian that is no unit and that knows what its team knows. Kept LP rules:
// nothing unexplored, no stacking limits, and ports and canals for the voyage.
const CvLaborPowerRoutes::Tile& CvLaborPowerRoutes::Inspect(const CvPlot& p)
{
	Tile& t = m_aTiles[p.GetPlotIndex()];
	if(t.bReady)
		return t;
	t.bReady = true;
	t.iCity = -1;
	if(!p.isRevealed(m_kPlayer.getTeam()) || p.getTerrainType() == NO_TERRAIN)
		return t;
	// CvUnit::canMoveInto, for one who does not attack and knows of no enemy in fog.
	if(m_kWalker.KnowsEnemyCity(p) || m_kWalker.SeesEnemyUnit(p) || !CvUnitMovement::CanEnterTerritory(m_kWalker, p))
		return t;

	const CvCity* pCity = m_kWalker.KnowsCity(p) ? p.getPlotCity() : NULL;
	if(pCity && m_kWalker.KnownOwner(p) == m_kPlayer.GetID())
		t.iCity = pCity->GetID();
	t.bForeignCity = pCity && t.iCity < 0;
	t.bWater = p.isWater();
	t.bLand = CvUnitMovement::CanEnterTerrain(m_kWalker, p);
	if(m_bSea)
	{
		t.bSea = t.bWater && CvUnitMovement::CanEnterTerrain(m_kSailor, p);
		// The voyage enters land like a ship: at a port, or through a canal
		// (CvUnit::canEnterTerrain for ships, by the remembered improvement).
		const ImprovementTypes eImprovement = m_kWalker.KnownImprovement(p);
		const CvImprovementEntry* pImprovement = eImprovement == NO_IMPROVEMENT || (m_kWalker.Sees(p) && p.IsImprovementPillaged())
			? NULL : GC.getImprovementInfo(eImprovement);
		t.bDock = t.bPort || (t.bLand && !t.bWater && MOD_GLOBAL_PASSABLE_FORTS && pImprovement && pImprovement->IsMakesPassable()
			&& !m_kWalker.KnowsEnemyLand(p) && (MOD_GLOBAL_PASSABLE_FORTS_ANY || p.isCoastalArea()));
		t.bSea = t.bSea || t.bDock;
	}
	return t;
}

void CvLaborPowerRoutes::Find(const CvPlot& kStart, Row& kResults, int iMaxTurns)
{
	CvMap& map = GC.getMap();
	Frontier open(map.numPlots(), m_bSea);
	Node node;
	node.iPlot = kStart.GetPlotIndex();
	node.trip.iTurns = node.iLeft = 0;
	open.Offer(node);
	int iMissing = m_kPlayer.getNumCities();
	// Nodes come in the order of their turns
	while(open.Take(node) && node.trip.iTurns <= iMaxTurns)
	{
		const Stage stage = node.GetStage();
		const bool bSea = stage == SAILING;
		const CvPlot& p = *map.plotByIndex(node.iPlot);
		const Tile& from = Inspect(p);
		if(from.iCity >= 0 && !bSea)
		{
			Trip trip = node.trip;
			if(stage == INLAND)
				trip.iFromPortTurns = trip.iTurns - trip.iToPortTurns - trip.iSeaTurns - m_iHandlingTurns;
			if(kResults.insert(std::make_pair(from.iCity, trip)).second && --iMissing == 0)
				break;
		}

		// Each leg starts with a fresh budget. The sea frontier is seeded
		// from every reachable departure port, even on the same continent.
		if(from.bPort && m_bSea)
		{
			Node port = node;
			port.iLeft = 0;
			if(stage == OUTBOUND)
			{
				port.trip.iFromPort = from.iCity;
				port.trip.iToPortTurns = node.trip.iTurns;
				port.trip.iTurns += m_iHandlingTurns;
				open.Offer(port);
			}
			else if(bSea && from.iCity != node.trip.iFromPort)
			{
				port.trip.iToPort = from.iCity;
				port.trip.iSeaTurns = node.trip.iTurns - port.trip.iToPortTurns - m_iHandlingTurns;
				open.Offer(port);
			}
		}

		CvPlot** neighbors = map.getNeighborsUnchecked(&p);
		if(!neighbors)
			continue;
		const CvUnitMovement::Civilian& kTraveler = bSea ? m_kSailor : m_kWalker;
		const int iBudget = kTraveler.iBaseMoves * m_iDenominator;
		int* aiStep = m_aTiles[node.iPlot].aiStep[bSea];
		for(int d = 0; d < NUM_DIRECTION_TYPES; ++d)
		{
			if(!neighbors[d])
				continue;
			const Tile& to = Inspect(*neighbors[d]);
			if(!(bSea ? to.bSea : to.bLand) || (bSea && !from.bWater && !to.bWater))
				continue;

			// The step of a unit, except onto the land where the voyage ends:
			// loading and unloading have their own turns, so no embarking
			// rule applies, and docking costs one move as it does for a ship.
			// Every search from another city takes this step again: ask once.
			if(aiStep[d] == 0)
			{
				int iAsked = m_iDenominator;
				if(!bSea || to.bWater)
				{
					if(!CvUnitMovement::GetStepCost(kTraveler, &p, neighbors[d], iAsked))
						iAsked = -1;
					else if(bSea && to.bDock)
						iAsked = m_iDenominator;
				}
				aiStep[d] = iAsked;
			}
			const bool bEndsTurn = aiStep[d] < 0;
			const int iCost = bEndsTurn ? m_iDenominator : aiStep[d];

			Node next = node;
			next.iPlot = neighbors[d]->GetPlotIndex();
			// A foreign city permits transit but no end-of-turn stop.
			if(to.bForeignCity && (bEndsTurn || iCost >= iBudget))
				continue;
			if(CvUnitMovement::StartsNewTurn(next.iLeft) || (to.bForeignCity && iCost >= next.iLeft))
			{
				if(from.bForeignCity)
					continue;
				++next.trip.iTurns;
				next.iLeft = iBudget;
			}
			next.iLeft = bEndsTurn ? 0 : CvUnitMovement::MovesAfterStep(next.iLeft, iCost);
			open.Offer(next);
		}
	}
}
