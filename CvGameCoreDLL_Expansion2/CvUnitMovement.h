#ifndef CVUNITMOVEMENT_H
#define CVUNITMOVEMENT_H

#pragma once

class CvPlayer;

// A static class containing movement operations for a unit
class CvUnitMovement
{
public:

	static void GetCostsForMove(const CvUnit* pUnit, const CvPlot* pFromPlot, const CvPlot* pToPlot, int iBaseMoves, int& iRegularCost, int& iRouteCost, int& iRouteFlatCost);

	static bool GetStepCost(const CvUnit* pUnit, const CvPlot* pFromPlot, const CvPlot* pToPlot, int iBaseMoves, bool bZOC, int& iCost);
	static int MovementCost(const CvUnit* pUnit, const CvPlot* pFromPlot, const CvPlot* pToPlot, int iBaseMoves, int iMaxMoves, int iMovesRemaining = 0);
	static int MovementCostNoZOC(const CvUnit* pUnit, const CvPlot* pFromPlot, const CvPlot* pToPlot, int iBaseMoves, int iMaxMoves, int iMovesRemaining = 0);

	static bool ConsumesAllMoves(const CvUnit* pUnit, const CvPlot* pFromPlot, const CvPlot* pToPlot);
	static bool CostsOnlyOne(const CvUnit* pUnit, const CvPlot* pFromPlot, const CvPlot* pToPlot);
	static bool IsSlowedByZOC(const CvUnit* pUnit, const CvPlot* pFromPlot, const CvPlot* pToPlot);

	// The bodies of CvUnit::canEnterTerritory and CvUnit::canEnterTerrain
	static bool CanEnterTerritory(const CvUnit* pUnit, TeamTypes eTeam, bool bIgnoreRightOfPassage, bool bIsCity, bool bIsDeclareWarMove, PlayerTypes ePlotOwnerPlayer);
	static bool CanEnterTerrain(const CvUnit* pUnit, const CvPlot& enterPlot, byte bMoveFlags);

	// The turn count of a path. A mover that left its last plot with nothing starts a new turn with all of its moves.
	// A step that costs more than is left is still made, and nothing is left after it
	static bool StartsNewTurn(int iMovesLeft)
	{
		return iMovesLeft == 0;
	}
	static int MovesAfterStep(int iStartMoves, int iCost)
	{
		return std::max(0, iStartMoves - iCost);
	}

	// A civilian without promotions that exists only as a number of moves, for estimates of a journey that no unit makes.
	// The rules above apply to it as to a unit of its player, but it knows only what its team knows:
	// in fog it takes the owner, route, improvement and city that the team remembers, and sees no units there.
	// And it does not count on what a unit may get away with: the roads and woods of an enemy carry it only with
	// bEnemyRoutes, a mountain pass only where its road does, and a walkway over water not once it is seen pillaged.
	// Embarked, it is the same civilian at sea. Embarking and landing are not its steps: the caller decides where it boards.
	struct Civilian
	{
		Civilian(const CvPlayer& kPlayer, int iBaseMoves, bool bEmbarked) :
			pPlayer(&kPlayer), iBaseMoves(iBaseMoves), bEmbarked(bEmbarked), bEnemyRoutes(false) {}

		const CvPlayer* pPlayer;
		int iBaseMoves;		// whole moves in its state: on land, or embarked
		bool bEmbarked;
		bool bEnemyRoutes;	// uses the roads, and the woods that a trait turns into roads, in the land of an enemy

		bool Sees(const CvPlot& kPlot) const;
		PlayerTypes KnownOwner(const CvPlot& kPlot) const;
		ImprovementTypes KnownImprovement(const CvPlot& kPlot) const;
		bool KnowsCity(const CvPlot& kPlot) const;
		bool KnowsEnemyLand(const CvPlot& kPlot) const;
		bool KnowsEnemyCity(const CvPlot& kPlot) const;
		bool SeesEnemyUnit(const CvPlot& kPlot) const;
	};

	// CanEnterTerritory and CanEnterTerrain of a unit, for the owner and the city that the team knows on the plot
	static bool CanEnterTerritory(const Civilian& kCivilian, const CvPlot& kPlot);
	static bool CanEnterTerritory(const Civilian& kCivilian, PlayerTypes eOwner);		// land of eOwner without a city
	static bool CanEnterTerrain(const Civilian& kCivilian, const CvPlot& kPlot);
	// GetStepCost of a unit for a step on land, or at sea when embarked. False if a zone of control uses up the turn
	static bool GetStepCost(const Civilian& kCivilian, const CvPlot* pFromPlot, const CvPlot* pToPlot, int& iCost);

};

#endif // CVUNITMOVEMENT_H
