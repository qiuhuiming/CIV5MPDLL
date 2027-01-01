#pragma once

#include "CvUnitShareRule.h"

class CvCity;
class CvPlayer;

// How much of its army a computer player wants of each kind of unit: the tables AI_UnitShareGroups, AI_UnitShareGroup_Promotions and AI_UnitShareDomains.
// The mods name the kinds, the DLL knows none. Without rows everything is as before
namespace CvUnitShares
{
	void LoadTables();		// with the other data of the database

	// The row that a type of unit belongs to, or -1. Also -1 for players without shares: humans, city-states and barbarians
	int GetGroup(const CvPlayer& kPlayer, UnitTypes eUnit);

	// Whether this is the civilization's own unique unit: its unit of the class, and not the default one
	bool IsUnique(const CvPlayer& kPlayer, UnitTypes eUnit);

	// Whether the player has so many units of this kind that it does not want another one. All that its cities train count too
	bool IsFull(const CvPlayer& kPlayer, UnitTypes eUnit);

	// Everything that the rule has to know about a unit that a city can train. iGroup is -1 if no row fits
	CvUnitShareRule::Candidate GetCandidate(const CvPlayer& kPlayer, UnitTypes eUnit, int iScore, bool bAsked = false);

	// New scores for what a city can train next. Its own order does not count: the choice replaces it
	void Reweight(const CvCity& kCity, std::vector<CvUnitShareRule::Candidate>& aCandidates);

	// Whether purchases in this domain follow the shares, and cities keep training a kind that is missing although the strategies want none.
	// Only with the new war AI
	bool IsUsed(const CvPlayer& kPlayer, DomainTypes eDomain);

	// Whether the strategies alone keep a city from training this unit: it has flavors, but the sum of its scores is not above 0
	bool IsHeldBack(const CvCity& kCity, UnitTypes eUnit);

	// Gives the place of the best unit to a kind that is missing and held back, see the rule
	void Replace(const CvCity& kCity, std::vector<CvUnitShareRule::Candidate>& aCandidates);

	// Which of these units of one domain the player needs most. Without shares for them the one that the city likes most, or NO_UNIT if there is none
	UnitTypes Choose(const CvCity& kCity, const std::vector<UnitTypes>& aUnits);
}
