#pragma once

#include <climits>
#include <vector>

// The arithmetic behind the table AI_UnitShareGroups, which NewTableChanges.sql explains.
// Without game types, so that sp64/server/tests/core/unit_shares.cpp can test it alone. Whole numbers only: all computers must agree.
namespace CvUnitShareRule
{
	// A row of the table. -1 stands for an empty column
	struct Group
	{
		int iDomain;
		int iTarget, iHardMax;	// percent
	};

	// What a player has and trains
	struct Count
	{
		std::vector<int> aiGroup;	// units of each group
		std::vector<int> aiDomain;	// all units that can fight, by domain
	};

	// A type of unit that a city can train
	struct Candidate
	{
		int iGroup;
		bool bAsked;	// an operation or an army asks for this type
		int iScore;
	};

	// Sums over what a city can train in one domain
	struct Compared
	{
		int iTargets, iUnits;
		long long iBest, iBestNew;	// scores of the units that nobody asks for
	};

	enum { ONE = 1000 };	// the factor that changes nothing. A floor is measured in it too

	// Whether a player has so many units of a group that it does not want another one. An army without units has room for the first
	inline bool IsFull(const std::vector<Group>& aGroups, int iGroup, const Count& kCount)
	{
		const Group& g = aGroups[iGroup];
		const long long iArmy = kCount.aiDomain[g.iDomain];
		return g.iHardMax == 0 || (g.iHardMax > 0 && iArmy > 0 && kCount.aiGroup[iGroup] * (long long)100 >= g.iHardMax * iArmy);
	}

	// What the score of a group is multiplied with: ONE at its target, more below it, less above it and iFloor from iRange percentage points above
	// it on. A target is its part of the sum of targets, so they need not add up to 100
	inline long long GetFactor(const Group& g, int iUnits, const Compared& kAll, int iRange, int iFloor)
	{
		const long long iAll = kAll.iUnits > 0 ? kAll.iUnits : 1;
		const long long iMissing = g.iTarget * iAll - iUnits * (long long)kAll.iTargets;
		const long long iFactor = ONE + iMissing * (iMissing > 0 ? ONE : ONE - iFloor) / (iAll * iRange);
		return iFactor > iFloor ? iFactor : iFloor;
	}

	// Gives everything that a city can train its new score. Candidates have a score above 0 and a group with a valid domain
	inline void Reweight(const std::vector<Group>& aGroups, const Count& kCount, int iRange, int iFloor, std::vector<Candidate>& aCandidates)
	{
		// Only groups that the city can train are compared, each with those of its own domain
		const Compared kNone = {0, 0, 0, 0};
		std::vector<Compared> aCompared(kCount.aiDomain.size(), kNone);
		std::vector<bool> abSeen(aGroups.size(), false);
		for(size_t i = 0; i < aCandidates.size(); ++i)
		{
			const int iGroup = aCandidates[i].iGroup;
			const Group& g = aGroups[iGroup];
			if(abSeen[iGroup] || g.iTarget < 0)
				continue;
			abSeen[iGroup] = true;
			aCompared[g.iDomain].iTargets += g.iTarget;
			aCompared[g.iDomain].iUnits += kCount.aiGroup[iGroup];
		}

		std::vector<long long> aiNew(aCandidates.size());
		for(size_t i = 0; i < aCandidates.size(); ++i)
		{
			const Candidate& c = aCandidates[i];
			const Group& g = aGroups[c.iGroup];
			Compared& kAll = aCompared[g.iDomain];
			aiNew[i] = c.iScore * (g.iTarget >= 0 ? GetFactor(g, kCount.aiGroup[c.iGroup], kAll, iRange, iFloor) : ONE);
			if(IsFull(aGroups, c.iGroup, kCount))
				aiNew[i] = 0;
			if(c.bAsked || g.iTarget < 0)
				continue;
			if(kAll.iBest < c.iScore)
				kAll.iBest = c.iScore;
			if(kAll.iBestNew < aiNew[i])
				kAll.iBestNew = aiNew[i];
		}

		// Of the units that nobody asks for, the best one now gets the best score from before and the others keep their proportion to it.
		// So the shares decide which units a city trains, not how many
		for(size_t i = 0; i < aCandidates.size(); ++i)
		{
			Candidate& c = aCandidates[i];
			if(aiNew[i] == 0)
			{
				c.iScore = 0;
				continue;
			}
			const Compared& kAll = aCompared[aGroups[c.iGroup].iDomain];
			const long long iPart = 1 + kAll.iBestNew / 1000000000;		// so that the highest scores also fit into 64 bits
			const long long iScore = c.bAsked || aGroups[c.iGroup].iTarget < 0 ? aiNew[i] / ONE :
				aiNew[i] / iPart * kAll.iBest / (kAll.iBestNew / iPart);
			c.iScore = iScore < 1 ? 1 : iScore > INT_MAX / 100 ? INT_MAX / 100 : (int)iScore;
		}
	}
}
