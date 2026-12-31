#pragma once

#include "CvUnitShareRule.h"

class CvCity;
class CvPlayer;

// How much of its army a computer player wants of each kind of unit: the tables AI_UnitShareGroups and AI_UnitShareGroup_Promotions.
// The mods name the kinds, the DLL knows none. Without rows everything is as before
namespace CvUnitShares
{
	void LoadTables();		// with the other data of the database

	// The row that a type of unit belongs to, or -1. Also -1 for players without shares: humans, city-states and barbarians
	int GetGroup(const CvPlayer& kPlayer, UnitTypes eUnit);

	// Whether the player has so many units of this kind that it does not want another one. All that its cities train count too
	bool IsFull(const CvPlayer& kPlayer, UnitTypes eUnit);

	// New scores for what a city can train next. Its own order does not count: the choice replaces it
	void Reweight(const CvCity& kCity, std::vector<CvUnitShareRule::Candidate>& aCandidates);
}
