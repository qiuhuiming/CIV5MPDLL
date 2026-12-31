#include "../../../../CvGameCoreDLL_Expansion2/CvUnitShareRule.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdlib>

using namespace CvUnitShareRule;

// Five groups in domain 0, one of them with a hard maximum, a sixth that only has a hard maximum, two groups in domain 1 and one without a domain
enum { FOOT, SPEARS, BOWS, HORSES, MILITIA, TANKS, SHIPS, SUBMARINES, NOWHERE };
static const std::vector<Group> aTable = {
	{0, 33, -1}, {0, 10, -1}, {0, 30, -1}, {0, 25, -1}, {0, 2, 30}, {0, -1, 25}, {1, 50, -1}, {1, 50, -1}, {-1, 70, 0} };

static std::vector<int> Scores(std::vector<Candidate> a, std::vector<int> aiGroup, int iWithoutGroup = 0, int iFloor = 250, int iRange = 10,
	const std::vector<Group>& aGroups = aTable)
{
	aiGroup.resize(aGroups.size(), 0);
	Count k;
	k.aiGroup = aiGroup;
	k.aiDomain.assign(2, 0);
	k.aiDomain[0] = iWithoutGroup;
	for(size_t i = 0; i < aGroups.size(); ++i)
		if(aGroups[i].iDomain >= 0)
			k.aiDomain[aGroups[i].iDomain] += aiGroup[i];
	Reweight(aGroups, k, iRange, iFloor, a);
	std::vector<int> r;
	for(const Candidate& c : a)
		r.push_back(c.iScore);
	return r;
}

static long long Factor(const Group& g, int iUnits, int iAll)
{
	const Compared k = {100, 100, iAll, 0, 0};
	return GetFactor(g, iUnits, k, 10, 250);
}

int main()
{
	typedef std::vector<int> V;

	// The line of the factor: as much as is missing, 1 at the share, the floor from 10 percentage points above it on
	assert(Factor(aTable[SPEARS], 0, 20) == 2000 && Factor(aTable[SPEARS], 1, 20) == 1500 && Factor(aTable[SPEARS], 2, 20) == 1000);
	assert(Factor(aTable[SPEARS], 3, 20) == 625 && Factor(aTable[SPEARS], 4, 20) == 250 && Factor(aTable[SPEARS], 20, 20) == 250);
	assert(Factor(aTable[FOOT], 0, 0) == 4300 && Factor(aTable[MILITIA], 0, 7) == 1200);

	// Too many spears. The factors are 2.615, 0.25 and 4, so bows get 3200, and all go down until the best has the best score from before
	assert(Scores({{FOOT, false, 900}, {SPEARS, false, 1000}, {BOWS, false, 800}}, {3, 10, 0, 0, 0, 0, 0, 0}) == V({735, 78, 1000}));
	// Nothing to compare: one group is always all of itself, however many there are
	assert(Scores({{SPEARS, false, 700}, {SPEARS, false, 90}}, {5, 50, 0, 0, 0, 0, 0, 0}) == V({700, 90}));
	// Only what the city can train is compared. 13 of 100 instead of 10 without horses, bows and foot in the city
	assert(Scores({{SPEARS, false, 100}, {FOOT, false, 100}}, {33, 10, 99, 99, 0, 0, 0, 0}) == V({100, 100}));

	// What an operation asks for only gets the factor, and has no part in the best score
	assert(Scores({{SPEARS, true, 5000}, {FOOT, false, 100}, {SPEARS, false, 90}}, {0, 6, 0, 0, 0, 0, 0, 0}) == V({1250, 100, 5}));
	assert(Scores({{FOOT, true, 100}, {SPEARS, false, 100}}, {0, 6, 0, 0, 0, 0, 0, 0})[0] == 100 * (33 + 10) / 10);

	// The hard maximum: 30 percent of everything that can fight in this domain. Also for operations
	assert(Scores({{MILITIA, false, 100}, {FOOT, false, 50}}, {7, 0, 0, 0, 3, 0, 9, 9}) == V({0, 100}));
	assert(Scores({{MILITIA, true, 100}, {MILITIA, false, 100}}, {7, 0, 0, 0, 3, 0, 9, 9}) == V({0, 0}));
	assert(Scores({{MILITIA, false, 100}}, {7, 0, 0, 0, 3, 0, 0, 0}, 1) == V({100}));		// one scout more, 27 percent
	assert(Scores({{MILITIA, false, 100}}, {0, 0, 0, 0, 0, 0, 5, 0}) == V({100}));			// the first unit of an army
	assert(Scores({{MILITIA, false, 100}}, {0, 0, 0, 0, 1, 0, 0, 0}) == V({0}));
	// A row with nothing but a hard maximum: below it nothing changes, neither for its units nor for others
	assert(Scores({{TANKS, false, 300}, {FOOT, false, 200}, {TANKS, true, 5}}, {4, 0, 0, 0, 0, 1, 0, 0}) == V({300, 200, 5}));
	assert(Scores({{TANKS, false, 300}, {FOOT, false, 200}, {TANKS, true, 5}}, {3, 0, 0, 0, 0, 1, 0, 0}) == V({0, 200, 0}));
	const std::vector<Group> aNever(1, Group{0, -1, 0});
	assert(IsFull(aNever, 0, Count{{0}, {0}}) && IsFull(aNever, 0, Count{{0}, {9}}));

	// Only the proportion of the weights counts, not their sum, and also if the city cannot train all groups. They can be higher than 100
	const std::vector<std::vector<Group>> aSame = {
		{{0, 10, -1}, {0, 10, -1}, {0, 5, -1}}, {{0, 40, -1}, {0, 40, -1}, {0, 20, -1}}, {{0, 4000, -1}, {0, 4000, -1}, {0, 2000, -1}} };
	for(const V& n : std::vector<V>{{0, 0, 0}, {1, 0, 0}, {2, 11, 7}, {8, 8, 4}, {9, 8, 3}, {1, 30, 0}})
	{
		for(size_t iTrained = 2; iTrained <= 3; ++iTrained)
		{
			std::vector<Candidate> a = {{0, false, 1000}, {1, false, 4000}, {2, false, 3000}};
			a.resize(iTrained);
			const V r = Scores(a, n, 0, 250, 5, aSame[1]);
			assert(Scores(a, n, 0, 250, 5, aSame[0]) == r && Scores(a, n, 0, 250, 5, aSame[2]) == r);
		}
	}
	// 5 percentage points too many bring the floor, whatever the sum is: 45 percent instead of 40, and the last one has the double
	assert(Scores({{0, false, 1000}, {1, false, 1000}, {2, false, 1000}}, {9, 8, 3}, 0, 250, 5, aSame[0]) == V({125, 500, 1000}));
	// A weight of 0 wants none, but does not forbid any. Without a weight above 0 there is nothing to compare
	assert(Scores({{0, false, 100}, {1, false, 100}}, {1, 1}, 0, 250, 5, {{0, 3, -1}, {0, 0, -1}}) == V({100, 2}));
	assert(Scores({{0, false, 100}, {1, false, 200}}, {3, 1}, 0, 250, 5, {{0, 0, -1}, {0, 0, -1}}) == V({100, 200}));

	// Domains have their own shares and their own best score
	assert(Scores({{SHIPS, false, 100}, {SUBMARINES, false, 100}, {SPEARS, false, 3000}}, {0, 1, 0, 0, 0, 0, 4, 1}) == V({6, 100, 3000}));

	// A floor of 0 forbids what is too far above its share. With any other floor nothing disappears
	assert(Scores({{SPEARS, false, 1}, {FOOT, false, 1000}}, {0, 9, 0, 0, 0, 0, 0, 0}) == V({1, 1000}));
	assert(Scores({{SPEARS, false, 1000}, {FOOT, false, 1}}, {0, 9, 0, 0, 0, 0, 0, 0}, 0, 0) == V({0, 1000}));
	assert(Scores({}, {0, 9, 0, 0, 0, 0, 0, 0}).empty());

	// The same as with fractions, also for scores, weights and armies beyond any game
	std::srand(1);
	for(int iTest = 0; iTest < 20000; ++iTest)
	{
		const int iBig = iTest % 3 == 0 ? INT_MAX / 100 : 3000;
		std::vector<Candidate> a;
		std::vector<Group> aGroups = aTable;
		double fTable = 0;
		for(int g = 0; g < 5; ++g)
		{
			if(iTest % 4 != 0)
				aGroups[g].iWeight = std::rand() % (iTest % 4 == 1 ? MAX_WEIGHT + 1 : 20);
			fTable += aGroups[g].iWeight;
		}
		V n(aGroups.size());
		for(int& i : n)
			i = std::rand() % (iTest % 5 == 0 ? 5000 : 12);
		for(int i = std::rand() % 9; i >= 0; --i)
			a.push_back(Candidate{std::rand() % 5, std::rand() % 4 == 0, 1 + std::rand() % iBig});
		const int iWithoutGroup = std::rand() % 4, iRange = iTest % 2 ? 5 : 1 + std::rand() % 30;
		double fWeights = 0, fUnits = 0, fArmy = n[0] + n[1] + n[2] + n[3] + n[4] + n[5] + iWithoutGroup, fBest = 0, fBestNew = 0;
		for(int g = 0; g < 5; ++g)
			if(std::any_of(a.begin(), a.end(), [g](const Candidate& c) { return c.iGroup == g; }))
				fWeights += aGroups[g].iWeight, fUnits += n[g];
		std::vector<double> f;
		for(const Candidate& c : a)
		{
			const double fShare = fUnits > 0 ? n[c.iGroup] / fUnits : 0;
			const double fOver = (fShare * fWeights - aGroups[c.iGroup].iWeight) / std::max(1.0, fTable) * 100 / iRange;
			double x = fOver <= 0 ? 1 - fOver : std::max(0.25, 1 - 0.75 * fOver);
			if(c.iGroup == MILITIA && fArmy > 0 && n[MILITIA] >= 0.3 * fArmy - 1e-9)
				x = 0;
			f.push_back(x * c.iScore);
			if(!c.bAsked)
				fBest = std::max(fBest, (double)c.iScore), fBestNew = std::max(fBestNew, f.back());
		}
		const V r = Scores(a, n, iWithoutGroup, 250, iRange, aGroups);
		for(size_t i = 0; i < a.size(); ++i)
		{
			const double fWant = std::min(INT_MAX / 100.0, a[i].bAsked || fBestNew == 0 ? f[i] : f[i] * fBest / fBestNew);
			assert(fWant == 0 ? r[i] == 0 : r[i] >= 1 && std::fabs(r[i] - fWant) <= 1.01 + 0.01 * fWant);
		}
	}
	return 0;
}
