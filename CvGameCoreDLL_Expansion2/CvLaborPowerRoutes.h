#pragma once

#ifndef CIV5_LABOR_POWER_ROUTES_H
#define CIV5_LABOR_POWER_ROUTES_H

#include <map>
#include <vector>
#include "CvUnitMovement.h"

class CvPlayer;
class CvPlot;

// One instance per scheduling pass or read-only query. The caller owns sharing
// permissions and supplies base moves including LP bonuses, excluding Astronomy.
// Clear between map changes within a pass. Reconstruct when LP bonuses change.
class CvLaborPowerRoutes
{
public:
	struct Trip
	{
		int iTurns;                   // -1 unreachable, 0 same city
		int iFromPort, iToPort;       // own city IDs, both -1 for land
		int iToPortTurns, iSeaTurns, iFromPortTurns; // sea excludes handling

		Trip() : iTurns(-1), iFromPort(-1), iToPort(-1), iToPortTurns(0), iSeaTurns(0), iFromPortTurns(0) {}
	};

	CvLaborPowerRoutes(const CvPlayer& kPlayer, int iLandMoves, int iSeaMoves, int iHandlingTurns);
	Trip Get(int iFromCity, int iToCity);
	// The same trip if it takes no more than iMaxTurns, else none. The search ends there
	// and does not cross the map for a city that is far away or out of reach.
	Trip GetNear(int iFromCity, int iToCity, int iMaxTurns);
	void Clear();

private:
	// Snapshot only plots touched by a search: where the traveler may be,
	// and what CvUnitMovement answered for each step from there.
	struct Tile
	{
		int iCity;
		bool bReady, bPort, bWater, bForeignCity;
		bool bLand, bSea;	// may be entered on foot, on the voyage
		bool bDock;		// a port or canal, where the voyage enters land
		// By leg (on foot, on the voyage) and direction: 0 until asked, then the
		// cost in MOVE_DENOMINATOR units, or -1 for a step that ends the turn.
		int aiStep[2][NUM_DIRECTION_TYPES];
	};

	typedef std::map<int, Trip> Row;
	void Init();
	const Tile& Inspect(const CvPlot& kPlot);
	Trip Search(int iFromCity, int iToCity, int iMaxTurns);
	void Find(const CvPlot& kStart, Row& kResults, int iMaxTurns);

	const CvPlayer& m_kPlayer;
	const int m_iSeaMoves, m_iHandlingTurns;
	// The traveler on each leg. All rules of movement are those of these two
	CvUnitMovement::Civilian m_kWalker, m_kSailor;
	int m_iTurn, m_iDenominator;
	bool m_bSea;
	std::vector<Tile> m_aTiles;
	std::map<int, Row> m_kRows;
	std::map<int, Row> m_kNear;	// rows that end at m_iNearTurns
	int m_iNearTurns;
};

#endif
