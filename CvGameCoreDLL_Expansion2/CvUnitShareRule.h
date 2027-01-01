#pragma once

#include <climits>
#include <vector>

// The arithmetic behind the tables AI_UnitShareGroups and AI_UnitShareDomains, which NewTableChanges.sql explains.
// Without game types, so that sp64/server/tests/core/unit_shares.cpp can test it alone. Whole numbers only: all computers must agree.
namespace CvUnitShareRule
{
	// A row of the table. -1 stands for an empty column
	struct Group
	{
		int iDomain;
		int iWeight;	// at most MAX_WEIGHT
		int iHardMax;	// percent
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
		bool bUnique;	// the civilization's own unique unit
		int iPower;		// decides between units of a group that have no score
	};

	// Sums over one domain
	struct Compared
	{
		long long iTable;			// weights of all groups of the table
		long long iWeights, iUnits;	// only of the groups that the city can train
		long long iBest, iBestNew;	// scores of the units that nobody asks for
	};

	enum { ONE = 1000 };			// the factor that changes nothing. A floor is measured in it too
	enum { MAX_WEIGHT = 10000 };	// so that everything fits into 64 bits

	// Whether a player has so many units of a group that it does not want another one. An army without units has room for the first
	inline bool IsFull(const std::vector<Group>& aGroups, int iGroup, const Count& kCount)
	{
		const Group& g = aGroups[iGroup];
		const long long iArmy = kCount.aiDomain[g.iDomain];
		return g.iHardMax == 0 || (g.iHardMax > 0 && iArmy > 0 && kCount.aiGroup[iGroup] * (long long)100 >= g.iHardMax * iArmy);
	}

	// How much a group has too little, or too much if it is below 0. Only for comparing groups of one domain with each other
	inline long long GetMissing(const Group& g, int iUnits, const Compared& kAll)
	{
		return g.iWeight * (kAll.iUnits > 0 ? kAll.iUnits : 1) - iUnits * kAll.iWeights;
	}

	// What the score of a group is multiplied with: ONE if its part of the units is its part of the weights, more if it has less, less if it has more.
	// The difference is measured against all weights of the table. If the group has iRange percent of them too much, it gets iFloor
	inline long long GetFactor(const Group& g, int iUnits, const Compared& kAll, int iRange, int iFloor)
	{
		const long long iAll = kAll.iUnits > 0 ? kAll.iUnits : 1;
		const long long iTable = kAll.iTable > 0 ? kAll.iTable : 1;
		const long long iMissing = GetMissing(g, iUnits, kAll);
		const long long iFactor = ONE + iMissing * (iMissing > 0 ? ONE : ONE - iFloor) * 100 / (iAll * iTable * iRange);
		return iFactor > iFloor ? iFactor : iFloor;
	}

	// The sums of each domain for what a city can train. Adds the bonus for unique units, which is by domain, to the weights
	inline std::vector<Compared> Compare(std::vector<Group>& aGroups, const std::vector<int>& aiUniqueBonus, const Count& kCount,
		const std::vector<Candidate>& aCandidates)
	{
		const Compared kNone = {0, 0, 0, 0, 0};
		std::vector<Compared> aCompared(kCount.aiDomain.size(), kNone);
		for(size_t i = 0; i < aGroups.size(); ++i)
		{
			if(aGroups[i].iDomain >= 0 && aGroups[i].iWeight > 0)
				aCompared[aGroups[i].iDomain].iTable += aGroups[i].iWeight;
		}

		// From here on a group weighs more if the city can train an own unique unit of it, and only once
		std::vector<bool> abUnique(aGroups.size(), false);
		for(size_t i = 0; i < aCandidates.size(); ++i)
		{
			const int iGroup = aCandidates[i].iGroup;
			Group& g = aGroups[iGroup];
			if(!aCandidates[i].bUnique || abUnique[iGroup] || g.iWeight < 0)
				continue;
			abUnique[iGroup] = true;
			g.iWeight += aiUniqueBonus[g.iDomain];
		}

		// Only groups that the city can train are compared, each with those of its own domain
		std::vector<bool> abSeen(aGroups.size(), false);
		for(size_t i = 0; i < aCandidates.size(); ++i)
		{
			const int iGroup = aCandidates[i].iGroup;
			const Group& g = aGroups[iGroup];
			if(abSeen[iGroup] || g.iWeight < 0)
				continue;
			abSeen[iGroup] = true;
			aCompared[g.iDomain].iWeights += g.iWeight;
			aCompared[g.iDomain].iUnits += kCount.aiGroup[iGroup];
		}
		return aCompared;
	}

	// Gives everything that a city can train its new score. Candidates have a score above 0 and a group with a valid domain
	inline void Reweight(std::vector<Group> aGroups, const std::vector<int>& aiUniqueBonus, const Count& kCount, int iRange, int iFloor,
		std::vector<Candidate>& aCandidates)
	{
		std::vector<Compared> aCompared = Compare(aGroups, aiUniqueBonus, kCount, aCandidates);
		std::vector<long long> aiNew(aCandidates.size());
		for(size_t i = 0; i < aCandidates.size(); ++i)
		{
			const Candidate& c = aCandidates[i];
			const Group& g = aGroups[c.iGroup];
			Compared& kAll = aCompared[g.iDomain];
			aiNew[i] = c.iScore * (g.iWeight >= 0 ? GetFactor(g, kCount.aiGroup[c.iGroup], kAll, iRange, iFloor) : ONE);
			if(IsFull(aGroups, c.iGroup, kCount))
				aiNew[i] = 0;
			if(c.bAsked || g.iWeight < 0)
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
			const long long iScore = c.bAsked || aGroups[c.iGroup].iWeight < 0 ? aiNew[i] / ONE :
				aiNew[i] / iPart * kAll.iBest / (kAll.iBestNew / iPart);
			c.iScore = iScore < 1 ? 1 : iScore > INT_MAX / 100 ? INT_MAX / 100 : (int)iScore;
		}
	}

	// Within a group the score decides, and the power if there is none
	inline bool IsBetter(const Candidate& a, const Candidate& b)
	{
		const int iScoreA = a.iScore > 0 ? a.iScore : 0, iScoreB = b.iScore > 0 ? b.iScore : 0;
		return iScoreA != iScoreB ? iScoreA > iScoreB : iScoreA == 0 && a.iPower > b.iPower;
	}

	// The best unit of the group that has the least compared with its share, or -1 if no candidate has a weight. All candidates are of one domain.
	// Of groups that lack the same the first one of the table counts
	inline int FindMostMissing(std::vector<Group> aGroups, const std::vector<int>& aiUniqueBonus, const Count& kCount, const std::vector<Candidate>& aCandidates)
	{
		const std::vector<Compared> aCompared = Compare(aGroups, aiUniqueBonus, kCount, aCandidates);
		int iFound = -1;
		long long iMost = 0;
		for(size_t i = 0; i < aCandidates.size(); ++i)
		{
			const int iGroup = aCandidates[i].iGroup;
			const Group& g = aGroups[iGroup];
			if(g.iWeight < 0 || IsFull(aGroups, iGroup, kCount))
				continue;
			const long long iMissing = GetMissing(g, kCount.aiGroup[iGroup], aCompared[g.iDomain]);
			const int iOld = iFound < 0 ? iGroup : aCandidates[iFound].iGroup;
			if(iFound < 0 || (iGroup == iOld ? IsBetter(aCandidates[i], aCandidates[iFound]) : iMissing != iMost ? iMissing > iMost : iGroup < iOld))
			{
				iFound = (int)i;
				iMost = iMissing;
			}
		}
		return iFound;
	}

	// The strategies of the computer can push all units of a group below a score of 0, although the player has too few of them and a city goes on
	// with other units of the domain. Then such a group takes the place of the best unit if it lacks more: it gets this score and the best unit
	// gets 0. So a city trains another kind of unit, not more of them. Candidates without a score are those that only the strategies hold back
	inline void Replace(std::vector<Group> aGroups, const std::vector<int>& aiUniqueBonus, const Count& kCount, std::vector<Candidate>& aCandidates)
	{
		const std::vector<Compared> aCompared = Compare(aGroups, aiUniqueBonus, kCount, aCandidates);
		std::vector<bool> abScore(aGroups.size(), false);
		std::vector<int> aiBest(aCompared.size(), -1), aiNew(aCompared.size(), -1);
		for(size_t i = 0; i < aCandidates.size(); ++i)
		{
			const Candidate& c = aCandidates[i];
			if(c.bAsked || c.iScore <= 0 || aGroups[c.iGroup].iWeight < 0)
				continue;
			abScore[c.iGroup] = true;
			int& iBest = aiBest[aGroups[c.iGroup].iDomain];
			if(iBest < 0 || c.iScore > aCandidates[iBest].iScore)
				iBest = (int)i;
		}
		for(size_t i = 0; i < aCandidates.size(); ++i)
		{
			const Candidate& c = aCandidates[i];
			const Group& g = aGroups[c.iGroup];
			if(c.bAsked || g.iWeight < 0 || abScore[c.iGroup] || aiBest[g.iDomain] < 0 || IsFull(aGroups, c.iGroup, kCount))
				continue;
			int& iNew = aiNew[g.iDomain];
			const int iOther = aCandidates[iNew < 0 ? aiBest[g.iDomain] : iNew].iGroup;
			const long long iMissing = GetMissing(g, kCount.aiGroup[c.iGroup], aCompared[g.iDomain]);
			const long long iOtherMissing = GetMissing(aGroups[iOther], kCount.aiGroup[iOther], aCompared[g.iDomain]);
			if(iMissing > 0 && (iMissing > iOtherMissing || (iOther == c.iGroup && IsBetter(c, aCandidates[iNew]))))
				iNew = (int)i;
		}
		for(size_t d = 0; d < aiNew.size(); ++d)
		{
			if(aiNew[d] < 0)
				continue;
			aCandidates[aiNew[d]].iScore = aCandidates[aiBest[d]].iScore;
			aCandidates[aiBest[d]].iScore = 0;
		}
	}
}
