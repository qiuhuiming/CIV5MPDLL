#include "CvGameCoreDLLPCH.h"
#include "CvPlot.h"
#include "CvCity.h"
#include "CvUnit.h"
#include "CvGlobals.h"
#include "CvUnitMovement.h"
#include "CvGameCoreUtils.h"
#include "CvCityStateUAClasses.h"
#include "CvMinorCivAI.h"
#include "CvImprovementClasses.h"

//	The rules of this file are written once, for a Mover: the one who answers what they ask about the unit
//	and about the plots as that unit knows them. Nothing is decided here, the answers are those the rules
//	used to fetch themselves.
namespace
{
//	A unit answers for itself and reads the map
class UnitMover
{
public:
	explicit UnitMover(const CvUnit* pUnit) : m_pUnit(pUnit) {}

	PlayerTypes getOwner() const { return m_pUnit->getOwner(); }
	TeamTypes getTeam() const { return m_pUnit->getTeam(); }
	DomainTypes getDomainType() const { return m_pUnit->getDomainType(); }
	bool isHuman() const { return m_pUnit->isHuman(); }
	bool isEnemy(TeamTypes eTeam) const { return m_pUnit->isEnemy(eTeam); }
	bool isRivalTerritory() const { return m_pUnit->isRivalTerritory(); }
	bool IsAngerFreeUnit() const { return m_pUnit->IsAngerFreeUnit(); }
	int GetBarbarianTribe() const { return m_pUnit->GetBarbarianTribe(); }

	bool ignoreTerrainCost() const { return m_pUnit->ignoreTerrainCost(); }
	bool IsIgnoreFeatureCost(FeatureTypes eFeature) const { return m_pUnit->IsIgnoreFeatureCost(eFeature); }
	int getExtraMoveDiscount() const { return m_pUnit->getExtraMoveDiscount(); }
	bool IsRoughTerrainEndsTurn() const { return m_pUnit->IsRoughTerrainEndsTurn(); }
	bool isHillsDoubleMove() const { return m_pUnit->isHillsDoubleMove(); }
	bool isRiverDoubleMove() const { return m_pUnit->isRiverDoubleMove(); }
	bool isTerrainDoubleMove(TerrainTypes eTerrain) const { return m_pUnit->isTerrainDoubleMove(eTerrain); }
	bool isFeatureDoubleMove(FeatureTypes eFeature) const { return m_pUnit->isFeatureDoubleMove(eFeature); }
#if defined(MOD_PROMOTIONS_HALF_MOVE)
	bool isTerrainHalfMove(TerrainTypes eTerrain) const { return m_pUnit->isTerrainHalfMove(eTerrain); }
	bool isFeatureHalfMove(FeatureTypes eFeature) const { return m_pUnit->isFeatureHalfMove(eFeature); }
#endif
	int GetExtraMoveTimesXX() const { return m_pUnit->GetExtraMoveTimesXX(); }
	int getRouteMovementChanges(RouteTypes eRoute) const { return m_pUnit->getRouteMovementChanges(eRoute); }

	bool isEmbarked() const { return m_pUnit->isEmbarked(); }
	bool CanEverEmbark() const { return m_pUnit->CanEverEmbark(); }
	bool IsEmbarkAllWater() const { return m_pUnit->IsEmbarkAllWater(); }
#if defined(MOD_PROMOTIONS_DEEP_WATER_EMBARKATION)
	bool IsEmbarkDeepWater() const { return m_pUnit->IsEmbarkDeepWater(); }
#endif
	bool IsImmobile() const { return m_pUnit->IsImmobile(); }
	bool IsHoveringUnit() const { return m_pUnit->IsHoveringUnit(); }
	bool canMoveAllTerrain() const { return m_pUnit->canMoveAllTerrain(); }
	bool canMoveImpassable() const { return m_pUnit->canMoveImpassable(); }
#if defined(MOD_PROMOTIONS_CROSS_MOUNTAINS)
	bool canCrossMountains() const { return m_pUnit->canCrossMountains(); }
#endif
#if defined(MOD_PROMOTIONS_CROSS_OCEANS)
	bool canCrossOceans() const { return m_pUnit->canCrossOceans(); }
#endif
#if defined(MOD_PROMOTIONS_CROSS_ICE)
	bool canCrossIce() const { return m_pUnit->canCrossIce(); }
#endif
	bool isFeatureImpassable(FeatureTypes eFeature) const { return m_pUnit->isFeatureImpassable(eFeature); }
	bool isTerrainImpassable(TerrainTypes eTerrain) const { return m_pUnit->isTerrainImpassable(eTerrain); }
	bool isAllowFeaturePassable(FeatureTypes eFeature) const { return m_pUnit->IsAllowFeaturePassable(eFeature); }
	bool isAllowTerrainPassable(TerrainTypes eTerrain) const { return m_pUnit->IsAllowTerrainPassable(eTerrain); }
	bool canLoad(const CvPlot& kPlot) const { return m_pUnit->canLoad(kPlot); }
	bool isOnWater() const { return m_pUnit->plot() && m_pUnit->plot()->isWater(); }
	bool isOnLake() const { return m_pUnit->plot()->isLake(); }

	bool isPlotCity(const CvPlot* pPlot) const { return pPlot->isCity(); }
	bool hasPlotCity(const CvPlot* pPlot) const { return pPlot->getPlotCity() != NULL; }
	bool isPlotEnemyCity(const CvPlot* pPlot) const { return pPlot->isEnemyCity(*m_pUnit); }
	PlayerTypes getPlotOwner(const CvPlot* pPlot) const { return pPlot->getOwner(); }
	TeamTypes getPlotTeam(const CvPlot* pPlot) const { return pPlot->getTeam(); }
	CvCity* getPlotWorkingCity(const CvPlot* pPlot) const { return pPlot->getWorkingCity(); }
	RouteTypes getPlotRouteType(const CvPlot* pPlot) const { return pPlot->getRouteType(); }
	bool isPlotValidRoute(const CvPlot* pPlot) const { return pPlot->isValidRoute(m_pUnit); }
	bool isPlotMountainPass(const CvPlot* pPlot) const { return pPlot->getRouteType() != NO_ROUTE; }
	bool isPlotWoodsRoadOpen(const CvPlot*) const { return true; }
	bool isPlotAllowsWalkWater(const CvPlot* pPlot) const { return pPlot->IsAllowsWalkWater(); }
#if defined(MOD_GLOBAL_PASSABLE_FORTS)
	bool isPlotFriendlyCityOrPassableImprovement(const CvPlot* pPlot) const { return pPlot->isFriendlyCityOrPassableImprovement(*m_pUnit, true); }
#else
	bool isPlotFriendlyCity(const CvPlot* pPlot) const { return pPlot->isFriendlyCity(*m_pUnit, true); }
#endif
	bool isPlotVisibleEnemyUnit(const CvPlot* pPlot) const { return pPlot->isVisibleEnemyUnit(m_pUnit); }
	IDInfo* headPlotUnitNode(CvPlot* pPlot) const { return pPlot->headUnitNode(); }

private:
	const CvUnit* m_pUnit;
};

//	CvUnitMovement::Civilian answers as a land unit of its player without promotions, cargo or a plot of its own.
//	Of a plot in fog it tells what the team remembers
class CivilianMover
{
public:
	explicit CivilianMover(const CvUnitMovement::Civilian& kCivilian) :
		m_kCivilian(kCivilian), m_ePlayer(kCivilian.pPlayer->GetID()), m_eTeam(kCivilian.pPlayer->getTeam()) {}

	PlayerTypes getOwner() const { return m_ePlayer; }
	TeamTypes getTeam() const { return m_eTeam; }
	DomainTypes getDomainType() const { return DOMAIN_LAND; }
	bool isHuman() const { return m_kCivilian.pPlayer->isHuman(); }
	bool isEnemy(TeamTypes eTeam) const { return atWar(m_eTeam, eTeam); }
	bool isRivalTerritory() const { return false; }
	bool IsAngerFreeUnit() const { return true; }	// as every unit that cannot fight
	int GetBarbarianTribe() const { return -1; }

	bool ignoreTerrainCost() const { return false; }
	bool IsIgnoreFeatureCost(FeatureTypes) const { return false; }
	int getExtraMoveDiscount() const { return 0; }
	bool IsRoughTerrainEndsTurn() const { return false; }
	bool isHillsDoubleMove() const { return false; }
	bool isRiverDoubleMove() const { return false; }
	bool isTerrainDoubleMove(TerrainTypes) const { return false; }
	bool isFeatureDoubleMove(FeatureTypes) const { return false; }
	bool isTerrainHalfMove(TerrainTypes) const { return false; }
	bool isFeatureHalfMove(FeatureTypes) const { return false; }
	int GetExtraMoveTimesXX() const { return 0; }
	int getRouteMovementChanges(RouteTypes) const { return 0; }

	bool isEmbarked() const { return m_kCivilian.bEmbarked; }
	bool CanEverEmbark() const { return GET_TEAM(m_eTeam).canEmbark() || IsEmbarkAllWater(); }
	bool IsEmbarkAllWater() const { return GET_PLAYER(m_ePlayer).GetPlayerTraits()->IsEmbarkedAllWater(); }
	bool IsEmbarkDeepWater() const { return false; }
	bool IsImmobile() const { return false; }
	bool IsHoveringUnit() const { return false; }
	bool canMoveAllTerrain() const { return false; }
	bool canMoveImpassable() const { return false; }
	// Without a promotion these three are the traits of the player
	bool canCrossMountains() const { return GET_PLAYER(m_ePlayer).GetPlayerTraits()->IsAbleToCrossMountains(); }
	bool canCrossOceans() const { return false; }
	bool canCrossIce() const { return GET_PLAYER(m_ePlayer).GetPlayerTraits()->IsAbleToCrossIce(); }
	bool isFeatureImpassable(FeatureTypes) const { return false; }
	bool isTerrainImpassable(TerrainTypes) const { return false; }
	bool isAllowFeaturePassable(FeatureTypes) const { return false; }
	bool isAllowTerrainPassable(TerrainTypes) const { return false; }
	bool canLoad(const CvPlot&) const { return false; }
	bool isOnWater() const { return m_kCivilian.bEmbarked; }
	bool isOnLake() const { return false; }

	bool isPlotCity(const CvPlot* pPlot) const { return m_kCivilian.KnowsCity(*pPlot); }
	bool hasPlotCity(const CvPlot* pPlot) const { return m_kCivilian.KnowsCity(*pPlot); }
	bool isPlotEnemyCity(const CvPlot* pPlot) const { return m_kCivilian.KnowsEnemyCity(*pPlot); }
	PlayerTypes getPlotOwner(const CvPlot* pPlot) const { return m_kCivilian.KnownOwner(*pPlot); }
	TeamTypes getPlotTeam(const CvPlot* pPlot) const
	{
		const PlayerTypes eOwner = getPlotOwner(pPlot);
		return eOwner != NO_PLAYER ? GET_PLAYER(eOwner).getTeam() : NO_TEAM;
	}
	// Whose tiles a city works is not remembered
	CvCity* getPlotWorkingCity(const CvPlot* pPlot) const { return sees(pPlot) ? pPlot->getWorkingCity() : NULL; }
	RouteTypes getPlotRouteType(const CvPlot* pPlot) const { return sees(pPlot) ? pPlot->getRouteType() : pPlot->getRevealedRouteType(m_eTeam); }
	// CvPlot::isValidRoute for the route that the team knows. Fog has no memory of a pillage
	bool isPlotValidRoute(const CvPlot* pPlot) const
	{
		return getPlotRouteType(pPlot) != NO_ROUTE && !(sees(pPlot) && pPlot->IsRoutePillaged()) && usesRoutesOf(pPlot);
	}
	// A unit crosses a mountain by a road that it could not use as a road. An estimate counts on a pass only where it counts on the road
	bool isPlotMountainPass(const CvPlot* pPlot) const { return isPlotValidRoute(pPlot); }
	// A unit walks the woods of the Iroquois in any land. An estimate treats them as the road they stand for
	bool isPlotWoodsRoadOpen(const CvPlot* pPlot) const { return usesRoutesOf(pPlot); }
	// CvPlot::IsAllowsWalkWater for the improvement that the team knows. A unit walks on one that is pillaged, an estimate does not count on it
	bool isPlotAllowsWalkWater(const CvPlot* pPlot) const
	{
		const ImprovementTypes eImprovement = m_kCivilian.KnownImprovement(*pPlot);
		const CvImprovementEntry* pkEntry = eImprovement != NO_IMPROVEMENT ? GC.getImprovementInfo(eImprovement) : NULL;
		return pkEntry != NULL && pkEntry->IsAllowsWalkWater() && !(sees(pPlot) && pPlot->IsImprovementPillaged());
	}
	// Only a ship asks these two
	bool isPlotFriendlyCityOrPassableImprovement(const CvPlot*) const { return false; }
	bool isPlotFriendlyCity(const CvPlot*) const { return false; }
	bool isPlotVisibleEnemyUnit(const CvPlot* pPlot) const { return m_kCivilian.SeesEnemyUnit(*pPlot); }
	IDInfo* headPlotUnitNode(CvPlot* pPlot) const { return sees(pPlot) ? pPlot->headUnitNode() : NULL; }

private:
	bool sees(const CvPlot* pPlot) const { return m_kCivilian.Sees(*pPlot); }
	// The roads in the land of an enemy are for those who may use them
	bool usesRoutesOf(const CvPlot* pPlot) const { return m_kCivilian.bEnemyRoutes || !m_kCivilian.KnowsEnemyLand(*pPlot); }

	const CvUnitMovement::Civilian& m_kCivilian;
	const PlayerTypes m_ePlayer;
	const TeamTypes m_eTeam;
};

#if defined(MOD_SP_UNIQUE_CITYSTATE)
//	--------------------------------------------------------------------------------
// Belgrade UA support: is any alive player currently holding a ZOC-range bonus?
// The lookup is cached per game turn, so the A* hot path (IsSlowedByZOC) pays O(1) for the query itself
// in the common case (nobody allied with Belgrade). Note this only picks the scan window size: the scan
// is 3x3 while no bonus exists and expands globally to 5x5 while any bonus is active.
// All clients derive the same value from the deterministic CSUA state, so multiplayer stays in sync;
// a mid-turn diplomacy change may lag by one turn, which is tolerated.
static bool AnyPlayerHasZOCRangeBonus()
{
	static int s_iCachedTurn = -1;
	static bool s_bCached = false;

	int iTurn = GC.getGame().getGameTurn();
	if (iTurn != s_iCachedTurn)
	{
		s_iCachedTurn = iTurn;
		s_bCached = false;

		for (int iPlayer = 0; iPlayer < MAX_CIV_PLAYERS; iPlayer++)
		{
			CvPlayer& kPlayer = GET_PLAYER((PlayerTypes)iPlayer);
			if (!kPlayer.isAlive())
			{
				continue;
			}

			CvPlayerCityStateUA* pCSUA = kPlayer.GetPlayerCityStateUA();
			if (pCSUA != NULL && pCSUA->GetZOCRangeBonus() > 0)
			{
				s_bCached = true;
				break;
			}
		}
	}

	return s_bCached;
}
#endif


//	---------------------------------------------------------------------------
template<class Mover>
void CostsForMove(const Mover& kMover, const CvPlot* pFromPlot, const CvPlot* pToPlot, int iBaseMoves, int& iRegularCost, int& iRouteCost, int& iRouteFlatCost)
{
	CvPlayerAI& kPlayer = GET_PLAYER(kMover.getOwner());
	CvPlayerTraits* pTraits = kPlayer.GetPlayerTraits();
	bool bFasterAlongRiver = pTraits->IsFasterAlongRiver();
	bool bFasterInHills = pTraits->IsFasterInHills();
	bool bIgnoreTerrainCost = kMover.ignoreTerrainCost();
	TeamTypes eUnitTeam = kMover.getTeam();
	CvTeam& kUnitTeam = GET_TEAM(eUnitTeam);
	int iMoveDenominator = GC.getMOVE_DENOMINATOR();
	bool bRiverCrossing = pFromPlot->isRiverCrossing(directionXY(pFromPlot, pToPlot));
	// An ignored feature costs the same as the underlying terrain. Keep
	// hills, river crossings, actual roads and zone-of-control rules intact.
	const FeatureTypes ePlotFeature = pToPlot->getFeatureType();
	const bool bIgnoreFeature = ePlotFeature != NO_FEATURE && kMover.IsIgnoreFeatureCost(ePlotFeature);
	const FeatureTypes eFeature = bIgnoreFeature ? NO_FEATURE : ePlotFeature;
	CvFeatureInfo* pFeatureInfo = (eFeature > NO_FEATURE) ? GC.getFeatureInfo(eFeature) : 0;
	TerrainTypes eTerrain = pToPlot->getTerrainType();
	CvTerrainInfo* pTerrainInfo = (eTerrain > NO_TERRAIN) ? GC.getTerrainInfo(eTerrain) : 0;

	if(bIgnoreTerrainCost || (bFasterAlongRiver && pToPlot->isRiver()) || (bFasterInHills && pToPlot->isHills()))
	{
		iRegularCost = 1;
	}
	else
	{
		iRegularCost = ((eFeature == NO_FEATURE) ? (pTerrainInfo ? pTerrainInfo->getMovementCost() : 0) : (pFeatureInfo ? pFeatureInfo->getMovementCost() : 0));

		// Hill cost, except for when a City is present here, then it just counts as flat land
		if((PlotTypes)pToPlot->getPlotType() == PLOT_HILLS && !kMover.isPlotCity(pToPlot))
		{
			iRegularCost += GC.getHILLS_EXTRA_MOVEMENT();
		}

		if(iRegularCost > 0)
		{
			iRegularCost = std::max(1, (iRegularCost - kMover.getExtraMoveDiscount()));
		}
	}

	// Is a unit's movement consumed for entering rough terrain?
	if(pToPlot->isRoughGround() && kMover.IsRoughTerrainEndsTurn() && (!bIgnoreFeature || pToPlot->isHills() || pToPlot->isMountain()))
	{
		iRegularCost = INT_MAX;
	}

	else
	{
		if(!(bIgnoreTerrainCost || bFasterAlongRiver) && bRiverCrossing)
		{
			iRegularCost += GC.getRIVER_EXTRA_MOVEMENT();
		}

		iRegularCost *= iMoveDenominator;

		if(pToPlot->isHills() && kMover.isHillsDoubleMove())
		{
			iRegularCost /= 2;
		}

		else if(pToPlot->isRiver() && pFromPlot->isRiver() && kMover.isRiverDoubleMove())
		{
			iRegularCost /= 2;
		}

		else if((eFeature == NO_FEATURE) ? kMover.isTerrainDoubleMove(eTerrain) : kMover.isFeatureDoubleMove(eFeature))
		{
			iRegularCost /= 2;
		}

#if defined(MOD_PROMOTIONS_HALF_MOVE)
		else if((eFeature == NO_FEATURE) ? kMover.isTerrainHalfMove(eTerrain) : kMover.isFeatureHalfMove(eFeature))
		{
			iRegularCost *= 2;
		}
#endif
	}

	iRegularCost = std::min(iRegularCost, (iBaseMoves * iMoveDenominator + kMover.GetExtraMoveTimesXX()));

	if(kMover.isPlotValidRoute(pFromPlot) && kMover.isPlotValidRoute(pToPlot) && ((kUnitTeam.isBridgeBuilding() || !(pFromPlot->isRiverCrossing(directionXY(pFromPlot, pToPlot))))))
	{
		CvRouteInfo* pFromRouteInfo = GC.getRouteInfo(kMover.getPlotRouteType(pFromPlot));
		CvAssert(pFromRouteInfo != NULL);

		int iFromMovementCost = (pFromRouteInfo != NULL)? pFromRouteInfo->getMovementCost() : 0;
		int iFromFlatMovementCost = (pFromRouteInfo != NULL)? pFromRouteInfo->getFlatMovementCost() : 0;

		CvRouteInfo* pRouteInfo = GC.getRouteInfo(kMover.getPlotRouteType(pToPlot));
		CvAssert(pRouteInfo != NULL);

		int iMovementCost = (pRouteInfo != NULL)? pRouteInfo->getMovementCost() : 0;
		int iFlatMovementCost = (pRouteInfo != NULL)? pRouteInfo->getFlatMovementCost() : 0;
		iFromMovementCost += kUnitTeam.getRouteChange(kMover.getPlotRouteType(pFromPlot)) + kMover.getRouteMovementChanges(kMover.getPlotRouteType(pFromPlot));
		iMovementCost += kUnitTeam.getRouteChange(kMover.getPlotRouteType(pToPlot)) + kMover.getRouteMovementChanges(kMover.getPlotRouteType(pToPlot));
		iRouteCost = std::max(iFromMovementCost,iMovementCost);
		iRouteFlatCost = std::max(iFromFlatMovementCost * iBaseMoves, iFlatMovementCost * iBaseMoves);
	}
	else if((MOD_TRAIT_WOOD_AS_ROAD_SP || kMover.getOwner() == kMover.getPlotOwner(pToPlot)) && (ePlotFeature == FEATURE_FOREST || ePlotFeature == FEATURE_JUNGLE) && pTraits->IsMoveFriendlyWoodsAsRoad() && kMover.isPlotWoodsRoadOpen(pToPlot))
	{
		CvRouteInfo* pRoadInfo = GC.getRouteInfo(ROUTE_ROAD);
		iRouteCost = pRoadInfo->getMovementCost();
		iRouteFlatCost = pRoadInfo->getFlatMovementCost() * iBaseMoves;
	}
	else
	{
		iRouteCost = INT_MAX;
		iRouteFlatCost = INT_MAX;
	}

	TeamTypes eTeam = kMover.getPlotTeam(pToPlot);
	if(eTeam != NO_TEAM)
	{
		CvTeam* pPlotTeam = &GET_TEAM(eTeam);
		CvPlayer* pPlotPlayer = &GET_PLAYER(kMover.getPlotOwner(pToPlot));

		// Great Wall increases movement cost by 1
		if(pPlotTeam->isBorderObstacle() || pPlotPlayer->isBorderObstacle())
		{
			if(!pToPlot->isWater() && kMover.getDomainType() == DOMAIN_LAND)
			{
				// Don't apply penalty to OUR team or players we've given open borders to
				if(eUnitTeam != eTeam && !pPlotPlayer->IsAllowsOpenBordersToPlayer(kMover.getOwner()))
				{
					iRegularCost += iMoveDenominator;
				}
			}
		}

#if defined(MOD_ROG_CORE)

		CvCity* pOwner = kMover.getPlotWorkingCity(pToPlot);

		if (pOwner != NULL && GET_TEAM(pOwner->getTeam()).isAtWar(kPlayer.getTeam()))
		{
			if (pToPlot->isWater())
			{
				int iTempCost = pOwner->getWaterTileMovementReduce();
				iTempCost += GET_PLAYER(pOwner->getOwner()).GetWaterTileMovementReduceGlobal();
				if (iTempCost > 0)
				{
					iRegularCost += iMoveDenominator * iTempCost;
				}
			}

			else
			{
				int iTempCost = pOwner->getLandTileMovementReduce();
				iTempCost += GET_PLAYER(pOwner->getOwner()).GetLandTileMovementReduceGlobal();
				if (iTempCost > 0)
				{
				  iRegularCost += iMoveDenominator * iTempCost;
				}
			}
		}
#endif
	}
}

//	---------------------------------------------------------------------------
/// What a step costs when nothing ends the turn or makes it cost one move
template<class Mover>
int StepCost(const Mover& kMover, const CvPlot* pFromPlot, const CvPlot* pToPlot, int iBaseMoves)
{
	int iRegularCost;
	int iRouteCost;
	int iRouteFlatCost;

	CostsForMove(kMover, pFromPlot, pToPlot, iBaseMoves, iRegularCost, iRouteCost, iRouteFlatCost);

	return std::max(1, std::min(iRegularCost, std::min(iRouteCost, iRouteFlatCost)));
}

//	--------------------------------------------------------------------------------
/// Is the step inside the zone of control of an enemy that the mover knows of?
template<class Mover>
bool InEnemyZOC(const Mover& kMover, const CvPlot* pFromPlot, const CvPlot* pToPlot)
{
	// Zone of Control
	if(GC.getZONE_OF_CONTROL_ENABLED() > 0)
	{
		IDInfo* pAdjUnitNode;
		CvUnit* pLoopUnit;

		int iFromPlotX = pFromPlot->getX();
		int iFromPlotY = pFromPlot->getY();
		int iToPlotX = pToPlot->getX();
		int iToPlotY = pToPlot->getY();
		TeamTypes unit_team_type     = kMover.getTeam();
		DomainTypes unit_domain_type = kMover.getDomainType();
		bool bIsVisibleEnemyUnit     = kMover.isPlotVisibleEnemyUnit(pToPlot);
		CvTeam& kUnitTeam = GET_TEAM(unit_team_type);

#if defined(MOD_SP_UNIQUE_CITYSTATE)
		// Belgrade UA: an ally's units exert ZOC at +1 range. iScanRange is the largest ZOC radius any
		// source may have this turn. When no player holds a ZOC-range bonus (the common case) it stays 1
		// and the scan below only visits the six neighbours; when any bonus exists it expands to 5x5.
		int iScanRange = 1;
		if (MOD_SP_UNIQUE_CITYSTATE && AnyPlayerHasZOCRangeBonus())
		{
			iScanRange = 2;
		}
#else
		int iScanRange = 1;
#endif

		// Scan the neighbourhood of the start plot within iScanRange for ZOC sources. For the common
		// iScanRange == 1 the sources are exactly the six hex neighbours, which CvMap precomputes; the
		// expanded Belgrade window still walks its square window and filters by plotDistance.
		const int iScanWidth = iScanRange * 2 + 1;
		CvPlot** ppNeighbors = NULL;
		int iNumScanPlots = iScanWidth * iScanWidth;
		if(iScanRange == 1)
		{
			ppNeighbors = GC.getMap().getNeighborsUnchecked(pFromPlot);
			iNumScanPlots = NUM_DIRECTION_TYPES;
		}

		for(int iScan = 0; iScan < iNumScanPlots; iScan++)
		{
			CvPlot* pAdjPlot = NULL;
			int iFromDist = 1;
			if(ppNeighbors != NULL)
			{
				pAdjPlot = ppNeighbors[iScan];
				if(NULL == pAdjPlot)
				{
					continue;
				}
			}
			else
			{
				const int iDX = iScan / iScanWidth - iScanRange;
				const int iDY = iScan % iScanWidth - iScanRange;

				pAdjPlot = GC.getMap().plot(iFromPlotX + iDX, iFromPlotY + iDY);
				if(NULL == pAdjPlot)
				{
					continue;
				}

				// A ZOC source must be strictly away from, yet within reach of, the mover's start plot.
				iFromDist = plotDistance(iFromPlotX, iFromPlotY, pAdjPlot->getX(), pAdjPlot->getY());
				if(iFromDist <= 0 || iFromDist > iScanRange)
				{
					continue;
				}
			}

			// check city zone of control (cities always exert ZOC at radius 1)
			if(iFromDist == 1 && kMover.isPlotEnemyCity(pAdjPlot))
			{
				// Destination adjacent to enemy city?
				if(plotDistance(iToPlotX, iToPlotY, pAdjPlot->getX(), pAdjPlot->getY()) == 1)
				{
					return true;
				}
			}

			pAdjUnitNode = kMover.headPlotUnitNode(pAdjPlot);
			// Loop through all units to see if there's an enemy unit here
			while(pAdjUnitNode != NULL)
			{
				// The mover's own units cannot impose ZOC on it, so skip them before the
				// GET_PLAYER lookup. Barbarians are the exception: their team is handled
				// specially below, so their units must still be examined. But the troops
				// of a king do not get in each other's way
				if(pAdjUnitNode->eOwner == kMover.getOwner() && (kMover.getTeam() != BARBARIAN_TEAM || kMover.GetBarbarianTribe() >= 0))
				{
					pAdjUnitNode = pAdjPlot->nextUnitNode(pAdjUnitNode);
					continue;
				}

				if((pAdjUnitNode->eOwner >= 0) && pAdjUnitNode->eOwner < MAX_PLAYERS)
				{
					pLoopUnit = (GET_PLAYER(pAdjUnitNode->eOwner).getUnit(pAdjUnitNode->iID));
				}
				else
				{
					pLoopUnit = NULL;
				}

				pAdjUnitNode = pAdjPlot->nextUnitNode(pAdjUnitNode);

				if(!pLoopUnit) continue;

				TeamTypes unit_loop_team_type = pLoopUnit->getTeam();

				if(pLoopUnit->isInvisible(unit_team_type,false)) continue;

				// Combat unit?
				if(!pLoopUnit->IsCombatUnit())
				{
					continue;
				}

				// At war with this unit's team?
				if(unit_loop_team_type == BARBARIAN_TEAM || kUnitTeam.isAtWar(unit_loop_team_type))
				{

					// Same Domain?

					DomainTypes loop_unit_domain_type = pLoopUnit->getDomainType();
					if(loop_unit_domain_type != unit_domain_type)
					{
						// this is valid
						if(loop_unit_domain_type == DOMAIN_SEA && unit_domain_type)
						{
							// continue on
						}
#if defined(MOD_BUGFIX_HOVERING_PATHFINDER)
						// hovering units always exert a ZOC
						else if (pLoopUnit->IsHoveringUnit()) {
							// continue on
						}
#endif
						else
						{
							continue;
						}
					}

					// Embarked?
					if(unit_domain_type == DOMAIN_LAND && pLoopUnit->isEmbarked())
					{
						continue;
					}

					// Belgrade UA: this source's own ZOC radius is 1 unless its owner holds a
					// ZOC-range bonus (read per source, so normal units keep radius 1).
					int iSrcRange = 1;
#if defined(MOD_SP_UNIQUE_CITYSTATE)
					if (MOD_SP_UNIQUE_CITYSTATE)
					{
						CvPlayerCityStateUA* pSrcCSUA = GET_PLAYER(pLoopUnit->getOwner()).GetPlayerCityStateUA();
						if (pSrcCSUA != NULL && pSrcCSUA->GetZOCRangeBonus() > 0)
						{
							iSrcRange = 1 + pSrcCSUA->GetZOCRangeBonus();
						}
					}
#endif

					// The mover's start must be inside this source's ZOC range...
					if(iFromDist > iSrcRange)
					{
						continue;
					}

					// Don't check Enemy Unit's plot
					if(!bIsVisibleEnemyUnit)
					{
						// ...and its destination must also be inside the source's ZOC range.
						int iToDist = plotDistance(iToPlotX, iToPlotY, pAdjPlot->getX(), pAdjPlot->getY());
						if(iToDist > 0 && iToDist <= iSrcRange)
						{
							return true;
						}
					}
				}
			}
		}
	}
	return false;
}

//	--------------------------------------------------------------------------------
template<class Mover>
bool EnterTerritory(const Mover& kMover, TeamTypes eTeam, bool bIgnoreRightOfPassage, bool bIsCity, bool bIsDeclareWarMove, PlayerTypes ePlotOwnerPlayer)
{
	if(eTeam == NO_TEAM)
	{
		return true;
	}

	TeamTypes eMyTeam = GET_PLAYER(kMover.getOwner()).getTeam();

	CvTeam& kMyTeam = GET_TEAM(eMyTeam);
	CvTeam& kTheirTeam = GET_TEAM(eTeam);

#if defined(MOD_GLOBAL_CS_OVERSEAS_TERRITORY)
	CvTeam* pTheirTeam = &kTheirTeam;
#endif

	if(kMyTeam.isFriendlyTerritory(eTeam))
	{
		return true;
	}

	if(kMover.isEnemy(eTeam))
	{
		return true;
	}

	if(kMover.isRivalTerritory())
	{
		return true;
	}

	if(kTheirTeam.isMinorCiv())
	{
		// Minors can't intrude into one another's territory
		if(!kMyTeam.isMinorCiv())
		{
			// If we haven't yet met the Minor we can move in
			// Do we need to do anything special here for human VS AI civs?  AIs might get confused
			if(!kMyTeam.isHasMet(eTeam))
			{
				return true;
			}

			if(bIsCity && bIsDeclareWarMove)
			{
				return false;
			}

#if defined(MOD_GLOBAL_CS_OVERSEAS_TERRITORY)
			CvMinorCivAI* pMinorAI = GET_PLAYER(kTheirTeam.getLeaderID()).GetMinorCivAI();
			PlayerTypes eMinorAlly = pMinorAI->GetAlly();

			// If the minor is allied, treat the plot as being owned by their ally
			if (MOD_GLOBAL_CS_OVERSEAS_TERRITORY && eMinorAlly != NO_PLAYER) {
				if (eMinorAlly == kMover.getOwner()) {
					return true;
				}

				pTheirTeam = &GET_TEAM(GET_PLAYER(eMinorAlly).getTeam());
			} else {
#endif
				// The remaining checks are only for AI major vs. AI Minor, humans can always enter a minor's territory.
				if (kMover.isHuman())
					return true;

#if !defined(MOD_GLOBAL_CS_OVERSEAS_TERRITORY)
				CvMinorCivAI* pMinorAI = GET_PLAYER(kTheirTeam.getLeaderID()).GetMinorCivAI();
#endif

				// Is this an excluded unit that doesn't cause anger?
				bool bAngerFreeUnit = kMover.IsAngerFreeUnit();
				// Player can earn Open Borders with enough Friendship
				bool bHasOpenBorders = pMinorAI->IsPlayerHasOpenBorders(kMover.getOwner());
				// If already intruding on this minor, okay to do it some more
				bool bIntruding = pMinorAI->IsMajorIntruding(kMover.getOwner());

				if(bAngerFreeUnit || bHasOpenBorders || bIntruding)
				{
					return true;
				}
#if defined(MOD_GLOBAL_CS_OVERSEAS_TERRITORY)
			}
#endif
		}
	}

	if(!bIgnoreRightOfPassage)
	{
		// Player-level open borders: only the concrete owner of the plot grants access, so that an
		// open-border deal between A and C never lets a different player B on the same team slip in.
		// IsAllowsOpenBordersToPlayer itself falls back to the legacy team-level rule for old saves,
		// so a granted open border is honored exactly when the player-level system is authoritative.
		if(ePlotOwnerPlayer != NO_PLAYER && GET_PLAYER(ePlotOwnerPlayer).IsAllowsOpenBordersToPlayer(kMover.getOwner()))
		{
			return true;
		}
		// Only when the concrete plot owner cannot be determined do we fall back to the team-level rule.
		else if(ePlotOwnerPlayer == NO_PLAYER)
		{
#if defined(MOD_GLOBAL_CS_OVERSEAS_TERRITORY)
			if(pTheirTeam->IsAllowsOpenBordersToTeam(eMyTeam))
#else
			if(kTheirTeam.IsAllowsOpenBordersToTeam(eMyTeam))
#endif
			{
				return true;
			}
		}
	}

	return false;
}

//	--------------------------------------------------------------------------------
template<class Mover>
bool EnterTerrain(const Mover& kMover, const CvPlot& enterPlot, byte bMoveFlags)
{
	if(enterPlot.isImpassable())
	{
		if(!kMover.canMoveImpassable() && !kMover.canMoveAllTerrain())
		{
#if defined(MOD_PATHFINDER_CROSS_ICE)
			if (enterPlot.isIce() && kMover.canCrossIce()) {
				return true;
			} else {
#endif
				return false;
#if defined(MOD_PATHFINDER_CROSS_ICE)
			}
#endif
		}
	}

#if defined(MOD_GLOBAL_ALPINE_PASSES)
	bool bMountain = enterPlot.isMountain() && !kMover.isPlotCity(&enterPlot);
	if (bMountain && MOD_GLOBAL_ALPINE_PASSES && kMover.getDomainType() == DOMAIN_LAND && kMover.isPlotMountainPass(&enterPlot)) {
		// Any land unit may travel over a mountain with a pass
		bMountain = false;
	}

	if(bMountain)
#else
	if(enterPlot.isMountain())
#endif
	{
#if defined(MOD_PATHFINDER_CROSS_MOUNTAINS)
		bool bCanCross = kMover.IsHoveringUnit() || kMover.canMoveAllTerrain() || kMover.canCrossMountains(); // Player trait is included in the canCrossMountains() method
		if (!bCanCross)
#else
		CvPlayer& kPlayer = GET_PLAYER(kMover.getOwner());
		if(!kPlayer.GetPlayerTraits()->IsAbleToCrossMountains() && !kMover.IsHoveringUnit() && !kMover.canMoveAllTerrain())
#endif
		{
			return false;
		}
	}
	
#if defined(MOD_PATHFINDER_CROSS_OCEANS)
	if (enterPlot.isWater() && !enterPlot.isShallowWater()) {
		if (kMover.canCrossOceans()) {
			return true;
		}
	}
#endif

#if defined(MOD_PATHFINDER_CROSS_ICE)
	if (enterPlot.isIce()) {
		CvPlayer& kPlayer = GET_PLAYER(kMover.getOwner());
		bool bCanCross = kMover.canCrossIce() || (kPlayer.GetPlayerTraits()->IsAbleToCrossIce());
		if (bCanCross) {
			return true;
		}
	}
#endif

	DomainTypes eDomain = kMover.getDomainType();

	// Immobile Unit?
	if(kMover.IsImmobile())
	{
		return false;
	}

	bool bAllowsWalkWater = kMover.isPlotAllowsWalkWater(&enterPlot);
	if (enterPlot.isWater() && (bMoveFlags & CvUnit::MOVEFLAG_STAY_ON_LAND) && !bAllowsWalkWater)
	{
		return false;
	}

	TeamTypes eTeam = kMover.getTeam();

	if(EnterTerritory(kMover, kMover.getPlotTeam(&enterPlot), false /*bIgnoreRightOfPassage*/, kMover.hasPlotCity(&enterPlot), bMoveFlags & CvUnit::MOVEFLAG_DECLARE_WAR, kMover.getPlotOwner(&enterPlot)))
	{
		if(enterPlot.getFeatureType() != NO_FEATURE && kMover.getPlotRouteType(&enterPlot) == NO_ROUTE)  // assume that all units can use roads and rails
		{
			if(kMover.isFeatureImpassable(enterPlot.getFeatureType()))
			{
				bool bCanPass = false;

#if defined(MOD_PATHFINDER_CROSS_ICE)
				// We checked for passable ice much higher up
#endif

				// Check all Promotions to see if this Unit has one which allows Impassable movement with a certain Tech
				if(kMover.isAllowFeaturePassable(enterPlot.getFeatureType()))
				{
					return true;
				}

				if(!bCanPass)
				{
					if(DOMAIN_SEA != eDomain || kMover.getPlotTeam(&enterPlot) != eTeam)   // sea units can enter impassable in own cultural borders
					{
						if(!kMover.canLoad(enterPlot))
						{
							return false;
						}
					}
				}
			}
		}
		else
		{
#if defined(MOD_GLOBAL_ALPINE_PASSES)
		if (!(MOD_GLOBAL_ALPINE_PASSES && kMover.getDomainType() == DOMAIN_LAND && (kMover.isPlotMountainPass(&enterPlot)))) {
#endif
			if(kMover.isTerrainImpassable(enterPlot.getTerrainType()))
			{
				bool bCanPass = false;

				// Check all Promotions to see if this Unit has one which allows Impassable movement with a certain Tech
				bCanPass = kMover.isAllowTerrainPassable(enterPlot.getTerrainType());
				if(!bCanPass)
				{
					if(DOMAIN_SEA != eDomain || kMover.getPlotTeam(&enterPlot) != eTeam)   // sea units can enter impassable in own cultural borders
					{
						if(!kMover.canLoad(enterPlot))
						{
							return false;
						}
					}
				}
			}
#if defined(MOD_GLOBAL_ALPINE_PASSES)
		}
#endif
		}
	}

	switch(eDomain)
	{
	case DOMAIN_SEA:
		if(!enterPlot.isWater() && !kMover.canMoveAllTerrain())
		{
#if defined(MOD_GLOBAL_PASSABLE_FORTS)
			bool bCanEnter = (kMover.isPlotFriendlyCityOrPassableImprovement(&enterPlot) && (MOD_GLOBAL_PASSABLE_FORTS_ANY || enterPlot.isCoastalLand() || kMover.isOnLake()));
			if(!bCanEnter && !kMover.isPlotEnemyCity(&enterPlot))
			{
				return false;
			}
#else
			if(!kMover.isPlotFriendlyCity(&enterPlot) && !kMover.isPlotEnemyCity(&enterPlot))
			{
				return false;
			}
#endif
		}
		break;

	case DOMAIN_AIR:
		// Air units can move anywhere
		break;

	case DOMAIN_LAND:
	{
		if (bAllowsWalkWater)
		{
			return true;
		}

		if(bMoveFlags & CvUnit::MOVEFLAG_PRETEND_CORRECT_EMBARK_STATE)
		{
			// if this is water and this unit can embark
			if(enterPlot.isWater() && !kMover.canMoveAllTerrain())
			{
				if(kMover.CanEverEmbark())
				{
					// Can't enter deep water until you have the appropriate Tech
					if(enterPlot.getTerrainType() == GC.getDEEP_WATER_TERRAIN() && !GET_TEAM(eTeam).canEmbarkAllWaterPassage() && !kMover.IsEmbarkAllWater())
					{
						return false;
					}
				}
				// Does the unit hover above coast?
				else if(kMover.IsHoveringUnit())
				{
#if defined(MOD_BUGFIX_HOVERING_PATHFINDER)
					// Ice trumps ocean!
					if (enterPlot.getFeatureType() == FEATURE_ICE) {
						return true;
					} else {
#endif
						if(enterPlot.getTerrainType() == GC.getDEEP_WATER_TERRAIN())
						{
#if defined(MOD_PATHFINDER_DEEP_WATER_EMBARKATION)
							return kMover.IsEmbarkDeepWater();
#else
							return false;
#endif
						}
#if defined(MOD_BUGFIX_HOVERING_PATHFINDER)
					}
#endif
				}
				else
				{
					return false;
				}
			}
		}
		else
		{
			// slewis - not my best piece of logic, but yeah
			bool bEmbarked = (kMover.isEmbarked() || (bMoveFlags & CvUnit::MOVEFLAG_PRETEND_EMBARKED)) && !(bMoveFlags & CvUnit::MOVEFLAG_PRETEND_UNEMBARKED);

			if(bEmbarked)
			{
				if(!enterPlot.isWater())
				{
					return false;
				}
				// Can't enter deep water until you have the appropriate Tech
				if(enterPlot.getTerrainType() == GC.getDEEP_WATER_TERRAIN() && !GET_TEAM(eTeam).canEmbarkAllWaterPassage() && !kMover.IsEmbarkAllWater())
				{
					return false;
				}
			}
			else // !bEmbarked
			{
				if(enterPlot.isWater() && !kMover.canMoveAllTerrain() && !kMover.isPlotCity(&enterPlot))
				{
					// Does the unit hover above coast?
					if(kMover.IsHoveringUnit())
					{
#if defined(MOD_BUGFIX_HOVERING_PATHFINDER)
						// Ice trumps ocean!
						if (enterPlot.getFeatureType() == FEATURE_ICE) {
							return true;
						} else {
#endif
							if(enterPlot.getTerrainType() == GC.getDEEP_WATER_TERRAIN())
							{
								return false;
							}
#if defined(MOD_BUGFIX_HOVERING_PATHFINDER)
						}
#endif
					}
					else if(!kMover.isHuman() || kMover.isOnWater() || !kMover.canLoad(enterPlot))
					{
						return false;
					}
				}
			}
		}
	}
	break;

	case DOMAIN_IMMOBILE:
		return false;
		break;

	default:
		CvAssert(false);
		break;
	}

	return true;
}

}	// namespace

//	---------------------------------------------------------------------------
void CvUnitMovement::GetCostsForMove(const CvUnit* pUnit, const CvPlot* pFromPlot, const CvPlot* pToPlot, int iBaseMoves, int& iRegularCost, int& iRouteCost, int& iRouteFlatCost)
{
	CostsForMove(UnitMover(pUnit), pFromPlot, pToPlot, iBaseMoves, iRegularCost, iRouteCost, iRouteFlatCost);
}

//	---------------------------------------------------------------------------
/// Movement points for one step. Returns false if the step uses up the rest of the turn, whatever is left of it.
bool CvUnitMovement::GetStepCost(const CvUnit* pUnit, const CvPlot* pFromPlot, const CvPlot* pToPlot, int iBaseMoves, bool bZOC, int& iCost)
{
	CvAssertMsg(pToPlot->getTerrainType() != NO_TERRAIN, "TerrainType is not assigned a valid value");

	if(ConsumesAllMoves(pUnit, pFromPlot, pToPlot))
	{
		return false;
	}
	else if(CostsOnlyOne(pUnit, pFromPlot, pToPlot))
	{
		iCost = GC.getMOVE_DENOMINATOR();
		return true;
	}
	else if(bZOC && IsSlowedByZOC(pUnit, pFromPlot, pToPlot))
	{
		return false;
	}

	iCost = StepCost(UnitMover(pUnit), pFromPlot, pToPlot, iBaseMoves);
	return true;
}

//	---------------------------------------------------------------------------
int CvUnitMovement::MovementCost(const CvUnit* pUnit, const CvPlot* pFromPlot, const CvPlot* pToPlot, int iBaseMoves, int iMaxMoves, int iMovesRemaining /*= 0*/)
{
	int iCost;
	if(GetStepCost(pUnit, pFromPlot, pToPlot, iBaseMoves, true /*bZOC*/, iCost))
		return iCost;

	return (iMovesRemaining > 0) ? iMovesRemaining : iMaxMoves;
}

//	---------------------------------------------------------------------------
int CvUnitMovement::MovementCostNoZOC(const CvUnit* pUnit, const CvPlot* pFromPlot, const CvPlot* pToPlot, int iBaseMoves, int iMaxMoves, int iMovesRemaining /*= 0*/)
{
	int iCost;
	if(GetStepCost(pUnit, pFromPlot, pToPlot, iBaseMoves, false /*bZOC*/, iCost))
		return iCost;

	return (iMovesRemaining > 0) ? iMovesRemaining : iMaxMoves;
}

//	---------------------------------------------------------------------------
bool CvUnitMovement::ConsumesAllMoves(const CvUnit* pUnit, const CvPlot* pFromPlot, const CvPlot* pToPlot)
{
	if(!pToPlot->isRevealed(pUnit->getTeam()) && pUnit->isHuman())
	{
		return true;
	}

	if (!pUnit->isEmbarked() && (pToPlot->IsAllowsWalkWater() || pFromPlot->IsAllowsWalkWater()))
	{
		return false;
	}

	if(!pFromPlot->isValidDomainForLocation(*pUnit))
	{
		// If we are a land unit that can embark, then do further tests.
#if defined(MOD_PATHFINDER_DEEP_WATER_EMBARKATION)
		if(pUnit->getDomainType() != DOMAIN_LAND || pUnit->canMoveAllTerrain())
			return true;
			
		if(pUnit->IsHoveringUnit()) {
			if (!pUnit->IsEmbarkDeepWater()) {
				return true;
			}
		} else {
			if (!pUnit->CanEverEmbark()) {
				return true;
			}
		}
#else
		if(pUnit->getDomainType() != DOMAIN_LAND || pUnit->IsHoveringUnit() || pUnit->canMoveAllTerrain() || !pUnit->CanEverEmbark())
			return true;
#endif
	}

	// if the unit can embark and we are transitioning from land to water or vice versa
#if defined(MOD_PATHFINDER_TERRAFIRMA)
	bool bFromWater = !pFromPlot->isTerraFirma(pUnit);
	bool bToWater = !pToPlot->isTerraFirma(pUnit);
	bool bCanEmbark = pUnit->CanEverEmbark();
#if defined(MOD_PATHFINDER_DEEP_WATER_EMBARKATION)
	if (pUnit->IsHoveringUnit() && pUnit->IsEmbarkDeepWater()) {
		bCanEmbark = true;
	}
#endif
	if(bToWater != bFromWater && bCanEmbark)
#else
	if(pToPlot->isWater() != pFromPlot->isWater() && pUnit->CanEverEmbark())
#endif
	{
		// Is the unit from a civ that can disembark for just 1 MP?
#if defined(MOD_PATHFINDER_TERRAFIRMA)
		if(!bToWater && bFromWater && pUnit->isEmbarked() && GET_PLAYER(pUnit->getOwner()).GetPlayerTraits()->IsEmbarkedToLandFlatCost())
#else
		if(!pToPlot->isWater() && pFromPlot->isWater() && pUnit->isEmbarked() && GET_PLAYER(pUnit->getOwner()).GetPlayerTraits()->IsEmbarkedToLandFlatCost())
#endif
		{
			return false;	// Then no, it does not.
		}

		if(!pUnit->canMoveAllTerrain())
		{
			return true;
		}
	}

	return false;
}

//	---------------------------------------------------------------------------
bool CvUnitMovement::CostsOnlyOne(const CvUnit* pUnit, const CvPlot* pFromPlot, const CvPlot* pToPlot)
{
	if(!pToPlot->isValidDomainForAction(*pUnit))
	{
		// If we are a land unit that can embark, then do further tests.
		if(pUnit->getDomainType() != DOMAIN_LAND || pUnit->IsHoveringUnit() || pUnit->canMoveAllTerrain() || !pUnit->CanEverEmbark())
			return true;
	}

	CvAssert(!pUnit->IsImmobile());

	if(pUnit->flatMovementCost() || pUnit->getDomainType() == DOMAIN_AIR)
	{
		return true;
	}

	// Is the unit from a civ that can disembark for just 1 MP?
	if(!pToPlot->isWater() && pFromPlot->isWater() && pUnit->isEmbarked() && GET_PLAYER(pUnit->getOwner()).GetPlayerTraits()->IsEmbarkedToLandFlatCost())
	{
		return true;
	}

	return false;
}


//	--------------------------------------------------------------------------------
bool CvUnitMovement::IsSlowedByZOC(const CvUnit* pUnit, const CvPlot* pFromPlot, const CvPlot* pToPlot)
{
	if (pUnit->IsIgnoreZOC() || CostsOnlyOne(pUnit, pFromPlot, pToPlot))
	{
		return false;
	}

	return InEnemyZOC(UnitMover(pUnit), pFromPlot, pToPlot);
}

//	--------------------------------------------------------------------------------
bool CvUnitMovement::CanEnterTerritory(const CvUnit* pUnit, TeamTypes eTeam, bool bIgnoreRightOfPassage, bool bIsCity, bool bIsDeclareWarMove, PlayerTypes ePlotOwnerPlayer)
{
	return EnterTerritory(UnitMover(pUnit), eTeam, bIgnoreRightOfPassage, bIsCity, bIsDeclareWarMove, ePlotOwnerPlayer);
}

//	--------------------------------------------------------------------------------
bool CvUnitMovement::CanEnterTerrain(const CvUnit* pUnit, const CvPlot& enterPlot, byte bMoveFlags)
{
	return EnterTerrain(UnitMover(pUnit), enterPlot, bMoveFlags);
}

//	--------------------------------------------------------------------------------
bool CvUnitMovement::CanEnterTerritory(const Civilian& kCivilian, const CvPlot& kPlot)
{
	const CivilianMover kMover(kCivilian);
	return EnterTerritory(kMover, kMover.getPlotTeam(&kPlot), false /*bIgnoreRightOfPassage*/, kMover.isPlotCity(&kPlot), false /*bIsDeclareWarMove*/, kMover.getPlotOwner(&kPlot));
}

//	--------------------------------------------------------------------------------
bool CvUnitMovement::CanEnterTerritory(const Civilian& kCivilian, PlayerTypes eOwner)
{
	return EnterTerritory(CivilianMover(kCivilian), GET_PLAYER(eOwner).getTeam(), false /*bIgnoreRightOfPassage*/, false /*bIsCity*/, false /*bIsDeclareWarMove*/, eOwner);
}

//	--------------------------------------------------------------------------------
bool CvUnitMovement::CanEnterTerrain(const Civilian& kCivilian, const CvPlot& kPlot)
{
	return EnterTerrain(CivilianMover(kCivilian), kPlot, 0);
}

//	--------------------------------------------------------------------------------
/// GetStepCost without ConsumesAllMoves and CostsOnlyOne, which both are false for a unit like this that stays on land or stays embarked
bool CvUnitMovement::GetStepCost(const Civilian& kCivilian, const CvPlot* pFromPlot, const CvPlot* pToPlot, int& iCost)
{
	const CivilianMover kMover(kCivilian);
	if(InEnemyZOC(kMover, pFromPlot, pToPlot))
	{
		return false;
	}

	iCost = StepCost(kMover, pFromPlot, pToPlot, kCivilian.iBaseMoves);
	return true;
}

//	--------------------------------------------------------------------------------
//	What the team of a civilian knows of a plot
bool CvUnitMovement::Civilian::Sees(const CvPlot& kPlot) const
{
	return kPlot.isVisible(pPlayer->getTeam());
}

PlayerTypes CvUnitMovement::Civilian::KnownOwner(const CvPlot& kPlot) const
{
	return Sees(kPlot) ? kPlot.getOwner() : kPlot.getRevealedOwner(pPlayer->getTeam());
}

ImprovementTypes CvUnitMovement::Civilian::KnownImprovement(const CvPlot& kPlot) const
{
	return Sees(kPlot) ? kPlot.getImprovementType() : kPlot.getRevealedImprovementType(pPlayer->getTeam());
}

bool CvUnitMovement::Civilian::KnowsCity(const CvPlot& kPlot) const
{
	const CvCity* pCity = kPlot.getPlotCity();
	return pCity != NULL && (Sees(kPlot) || pCity->isRevealed(pPlayer->getTeam(), false));
}

bool CvUnitMovement::Civilian::KnowsEnemyLand(const CvPlot& kPlot) const
{
	const PlayerTypes eOwner = KnownOwner(kPlot);
	return eOwner != NO_PLAYER && atWar(pPlayer->getTeam(), GET_PLAYER(eOwner).getTeam());
}

/// CvPlot::isEnemyCity, by the owner that the team remembers
bool CvUnitMovement::Civilian::KnowsEnemyCity(const CvPlot& kPlot) const
{
	return KnowsCity(kPlot) && KnowsEnemyLand(kPlot);
}

bool CvUnitMovement::Civilian::SeesEnemyUnit(const CvPlot& kPlot) const
{
	return Sees(kPlot) && kPlot.isVisibleEnemyUnit(pPlayer->GetID());
}
