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
	const std::vector<Group>& aGroups = aTable, const std::vector<int>& aiUniqueBonus = {0, 0})
{
	aiGroup.resize(aGroups.size(), 0);
	Count k;
	k.aiGroup = aiGroup;
	k.aiDomain.assign(2, 0);
	k.aiDomain[0] = iWithoutGroup;
	for(size_t i = 0; i < aGroups.size(); ++i)
		if(aGroups[i].iDomain >= 0)
			k.aiDomain[aGroups[i].iDomain] += aiGroup[i];
	Reweight(aGroups, aiUniqueBonus, k, iRange, iFloor, a);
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

// What a purchase picks: the place in the list, or -1
static int Most(const std::vector<Candidate>& a, std::vector<int> aiGroup, const std::vector<int>& aiUniqueBonus = {0, 0})
{
	aiGroup.resize(aTable.size(), 0);
	Count k;
	k.aiGroup = aiGroup;
	k.aiDomain = {0, 0};
	for(size_t i = 0; i < aTable.size(); ++i)
		if(aTable[i].iDomain >= 0)
			k.aiDomain[aTable[i].iDomain] += aiGroup[i];
	return FindMostMissing(aTable, aiUniqueBonus, k, a);
}

// The scores after a kind that the strategies hold back could take the place of the best unit
static std::vector<int> Replaced(std::vector<Candidate> a, std::vector<int> aiGroup)
{
	aiGroup.resize(aTable.size(), 0);
	Count k;
	k.aiGroup = aiGroup;
	k.aiDomain = {0, 0};
	for(size_t i = 0; i < aTable.size(); ++i)
		if(aTable[i].iDomain >= 0)
			k.aiDomain[aTable[i].iDomain] += aiGroup[i];
	Replace(aTable, {0, 0}, k, a);
	std::vector<int> r;
	for(const Candidate& c : a)
		r.push_back(c.iScore);
	return r;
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

	// The bonus, 7 here, for a group with an own unique unit that the city can train. It does the same as a higher weight in the table. The city
	// cannot train horses here, whose lower weight only keeps the sum of the table
	const V aiBonus = {7, 0};
	const auto Bonus = [&](const std::vector<Candidate>& a, const V& n) { return Scores(a, n, 0, 250, 10, aTable, aiBonus); };
	const auto Weights = [](int iFoot, int iSpears, int iHorses)
	{
		std::vector<Group> r = aTable;
		r[FOOT].iWeight = iFoot, r[SPEARS].iWeight = iSpears, r[HORSES].iWeight = iHorses;
		return r;
	};
	for(const V& n : std::vector<V>{{}, {4, 1, 3}, {4, 2, 3}, {4, 3, 3}, {1, 0, 1}, {30, 20, 10}})
	{
		const std::vector<Candidate> a = {{FOOT, false, 900}, {SPEARS, false, 700}, {SPEARS, false, 800}, {BOWS, false, 1000}, {SPEARS, true, 700}};
		std::vector<Candidate> b = a;
		assert(Bonus(b, n) == Scores(a, n));		// no unique unit that it can train now
		b[1].bUnique = true;
		assert(Bonus(b, n) == Scores(a, n, 0, 250, 10, Weights(33, 17, 18)) && Scores(b, n) == Scores(a, n));
		b[2].bUnique = b[4].bUnique = true;			// a second one in the same group, and an operation that asks for it
		assert(Bonus(b, n) == Scores(a, n, 0, 250, 10, Weights(33, 17, 18)));
		b[0].bUnique = true;						// and one in another group
		assert(Bonus(b, n) == Scores(a, n, 0, 250, 10, Weights(40, 17, 11)));
	}
	// 33, 10 and 57 others are the shares of the weights, and 33, 17 and 57 with the bonus
	assert(Scores({{FOOT, false, 9}, {SPEARS, false, 8}, {BOWS, false, 7}, {HORSES, false, 6}, {MILITIA, false, 5}}, {33, 10, 30, 25, 2}) == V({9, 8, 7, 6, 5}));
	assert(Bonus({{FOOT, false, 9}, {SPEARS, false, 8, true}, {BOWS, false, 7}, {HORSES, false, 6}, {MILITIA, false, 5}}, {33, 17, 30, 25, 2}) == V({9, 8, 7, 6, 5}));
	// Only in the domain of the bonus
	assert(Bonus({{SHIPS, false, 100, true}, {SUBMARINES, false, 100}}, {0, 0, 0, 0, 0, 0, 4, 1}) == V({6, 100}));
	assert(Scores({{SHIPS, false, 100}, {SUBMARINES, false, 100}, {SPEARS, false, 100, true}, {FOOT, false, 100}}, {1, 1, 0, 0, 0, 0, 1, 1}, 0, 250, 10, aTable, {0, 7}) ==
		Scores({{SHIPS, false, 100}, {SUBMARINES, false, 100}, {SPEARS, false, 100}, {FOOT, false, 100}}, {1, 1, 0, 0, 0, 0, 1, 1}));
	// Not without a weight, and no way around the hard maximum
	assert(Bonus({{TANKS, false, 300, true}, {FOOT, false, 200}}, {4, 0, 0, 0, 0, 1}) == V({300, 200}));
	assert(Bonus({{MILITIA, false, 100, true}, {FOOT, false, 50}}, {7, 0, 0, 0, 3}) == V({0, 100}));
	assert(Bonus({{MILITIA, false, 100, true}, {FOOT, false, 100}}, {33, 0, 0, 0, 9}) == V({100, 100}));
	assert(Scores({{MILITIA, false, 100, true}, {FOOT, false, 100}}, {33, 0, 0, 0, 9}) == V({37, 100}));

	// The highest numbers of all fit: the factors are 1000101 and 0.25
	const V most = Scores({{0, false, INT_MAX, true}, {1, false, INT_MAX}}, {0, 1}, 0, 250, 1, {{0, 1, -1}, {0, 0, -1}}, {MAX_WEIGHT, 0});
	assert(most[0] == INT_MAX / 100 && most[1] > 530 && most[1] < 540);

	// The same as with fractions, also for scores, weights and armies beyond any game
	std::srand(1);
	for(int iTest = 0; iTest < 20000; ++iTest)
	{
		const int iBig = iTest % 3 == 0 ? INT_MAX / 100 : 3000;
		std::vector<Candidate> a;
		std::vector<Group> aGroups = aTable;
		const V aiBonus = {iTest % 7 == 0 ? 0 : std::rand() % (iTest % 4 == 1 ? MAX_WEIGHT + 1 : 20), std::rand() % 9};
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
			a.push_back(Candidate{std::rand() % 5, std::rand() % 4 == 0, 1 + std::rand() % iBig, std::rand() % 5 == 0});
		const int iWithoutGroup = std::rand() % 4, iRange = iTest % 2 ? 5 : 1 + std::rand() % 30;
		double fWeights = 0, fUnits = 0, fArmy = n[0] + n[1] + n[2] + n[3] + n[4] + n[5] + iWithoutGroup, fBest = 0, fBestNew = 0;
		V w(5);
		for(int g = 0; g < 5; ++g)
		{
			w[g] = aGroups[g].iWeight + (std::any_of(a.begin(), a.end(), [g](const Candidate& c) { return c.iGroup == g && c.bUnique; }) ? aiBonus[0] : 0);
			if(std::any_of(a.begin(), a.end(), [g](const Candidate& c) { return c.iGroup == g; }))
				fWeights += w[g], fUnits += n[g];
		}
		std::vector<double> f;
		for(const Candidate& c : a)
		{
			const double fShare = fUnits > 0 ? n[c.iGroup] / fUnits : 0;
			const double fOver = (fShare * fWeights - w[c.iGroup]) / std::max(1.0, fTable) * 100 / iRange;
			double x = fOver <= 0 ? 1 - fOver : std::max(0.25, 1 - 0.75 * fOver);
			if(c.iGroup == MILITIA && fArmy > 0 && n[MILITIA] >= 0.3 * fArmy - 1e-9)
				x = 0;
			f.push_back(x * c.iScore);
			if(!c.bAsked)
				fBest = std::max(fBest, (double)c.iScore), fBestNew = std::max(fBestNew, f.back());
		}
		const V r = Scores(a, n, iWithoutGroup, 250, iRange, aGroups, aiBonus);
		for(size_t i = 0; i < a.size(); ++i)
		{
			const double fWant = std::min(INT_MAX / 100.0, a[i].bAsked || fBestNew == 0 ? f[i] : f[i] * fBest / fBestNew);
			assert(fWant == 0 ? r[i] == 0 : r[i] >= 1 && std::fabs(r[i] - fWant) <= 1.01 + 0.01 * fWant);
		}
	}

	// Purchases: the kind that lacks most, whatever the scores are. 33 to 10 to 30
	assert(Most({{FOOT, false, 900}, {SPEARS, false, 10}, {BOWS, false, 800}}, {10, 0, 10}) == 1);
	assert(Most({{FOOT, false, 900}, {SPEARS, false, 10}, {BOWS, false, -5}}, {10, 9, 1}) == 2);
	// Without units the highest weight, and of equal ones the first row of the table, also if it comes later here
	assert(Most({{SPEARS, false, 10}, {FOOT, false, 1}, {BOWS, false, 800}}, {}) == 1);
	assert(Most({{SUBMARINES, false, 10}, {SHIPS, false, 1}}, {}) == 1 && Most({{SUBMARINES, false, 10}, {SHIPS, false, 1}}, {0, 0, 0, 0, 0, 0, 3, 3}) == 1);
	// Within a kind the score, and the power if no unit has a score
	assert(Most({{FOOT, false, 5, false, 90}, {FOOT, false, 7, false, 10}, {FOOT, false, -1, false, 99}}, {}) == 1);
	assert(Most({{FOOT, false, -5, false, 10}, {FOOT, false, -9, false, 90}, {FOOT, false, 0, false, 50}}, {}) == 1);
	// The unique unit makes its kind lack more. A full kind and one without a weight are never picked
	assert(Most({{FOOT, false, 1}, {BOWS, false, 1}}, {1, 0, 1}) == 0 && Most({{FOOT, false, 1}, {BOWS, false, 1, true}}, {1, 0, 1}, {5, 0}) == 1);
	assert(Most({{MILITIA, false, 1}, {FOOT, false, 1}}, {50, 0, 0, 0, 30}) == 1 && Most({{MILITIA, false, 1}}, {1, 0, 0, 0, 9}) == -1);
	assert(Most({{TANKS, false, 1}}, {9}) == -1 && Most({}, {}) == -1);

	// Held back by the strategies: spears are missing and take the place of the best unit, with its score. The others keep theirs
	assert(Replaced({{FOOT, false, 900}, {BOWS, false, 200}, {SPEARS, false, 0}}, {10, 0, 3}) == V({0, 200, 900}));
	// Not if they have their share, if the best kind lacks more, or if there is no unit whose place they could take
	assert(Replaced({{FOOT, false, 900}, {BOWS, false, 200}, {SPEARS, false, 0}}, {10, 9, 3}) == V({900, 200, 0}));
	assert(Replaced({{FOOT, false, 900}, {BOWS, false, 200}, {SPEARS, false, 0}}, {0, 1, 9}) == V({900, 200, 0}));
	assert(Replaced({{SPEARS, false, 0}, {BOWS, false, 0}}, {9}) == V({0, 0}));
	assert(Replaced({{FOOT, true, 900}, {SPEARS, false, 0}}, {9}) == V({900, 0}));
	// Not if another unit of the same kind has a score, not for a full kind, not in place of another domain or of a unit without a weight
	assert(Replaced({{FOOT, false, 900}, {SPEARS, false, 0}, {SPEARS, false, 1}}, {9}) == V({900, 0, 1}));
	assert(Replaced({{SHIPS, false, 900}, {SPEARS, false, 0}}, {0, 0, 0, 0, 0, 0, 9}) == V({900, 0}));
	assert(Replaced({{TANKS, false, 900}, {SPEARS, false, 0}}, {0, 0, 0, 0, 0, 1}) == V({900, 0}));
	// Of two kinds the one that lacks more, of two units of it the stronger one, and each domain for itself
	assert(Replaced({{FOOT, false, 900}, {SPEARS, false, 0}, {BOWS, false, 0, false, 5}, {BOWS, false, 0, false, 9}, {SHIPS, false, 70}, {SUBMARINES, false, 0}},
		{9, 0, 0, 0, 0, 0, 4}) == V({0, 0, 0, 900, 0, 70}));
	return 0;
}
