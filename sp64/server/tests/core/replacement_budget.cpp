#include "../../../../CvGameCoreDLL_Expansion2/SPReplacementBudget.h"
#include <cassert>

struct Buffer
{
	int values[64];
	int at;
	Buffer& operator<<(int value) { values[at++] = value; return *this; }
	Buffer& operator>>(int& value) { value = values[at++]; return *this; }
};

int main()
{
	typedef SPReplacementBudget Budget;
	Budget b;
	b.Reset();
	assert(b.Weight(Budget::LINE, true, 4) == 100);
	b.regular = 32;
	b.marked = 500;
	b.fronts = 2;
	assert(b.Allowance(10) == 2);
	for(int i = 0; i < 5; ++i)
		b.Credit(6 + i, false);
	b.Credit(10, true);
	b.Credit(10, true);
	assert(b.Recent(10).trained == 5 && b.Recent(10).bought == 2);
	assert(b.Allowance(10) == 4 && b.Allowance(11) == 3);
	assert(b.Recent(15).trained == 0);
	assert(b.Pressure(10, 8, 0, 3, 0) == 4);
	assert(b.Pressure(10, 8, 0, 1, 0) == 2);
	assert(b.Pressure(10, 8, 0, 3, 3) == 0);
	assert(b.Pressure(10, 3, 5, 2, 0) < b.Pressure(10, 3, 0, 2, 0));

	b.cities = 3;
	b.lastUpdate = 10;
	b.land = 6;
	b.target = 12;
	// No land arm comes before another here. AI_UnitShareGroups decides about that
	assert(b.Weight(Budget::LINE, false, 3) == 155);
	assert(b.Weight(Budget::MOBILE, false, 3) == 155 && b.Weight(Budget::GUNS, false, 3) == 155);
	b.land = 18;
	assert(b.Weight(Budget::LINE, false, 1) == 75);
	assert(b.Weight(Budget::LINE, false, 3) > 100);
	b.land = 6;
	b.shortage = 1;
	assert(b.Weight(Budget::LINE, false, 3) < 100);
	assert(b.Weight(Budget::LINE, true, 3) > 100);
	Buffer data = {};
	b.Write(data);
	Budget saved;
	data.at = 0;
	saved.Read(data);
	assert(saved.Allowance(10) == 4 && saved.marked == 500 && saved.target == 12);

	// The same production history can cover a single enemy but fall
	// behind aggregate losses. Rush only after a sustained shortfall.
	Budget::WarDemand demand = { 12, 4, true };
	saved.shortage = 0;
	assert(saved.Gap(demand, 10) == 5);
	assert(saved.Priority(demand, 10) == Budget::LINE);
	assert(!saved.CanRush(demand, 10)); // Already purchased this turn.
	assert(saved.CanRush(demand, 11));
	saved.Credit(11, true);
	assert(!saved.CanRush(demand, 11));
	demand.sustained = false;
	assert(saved.Priority(demand, 12) == Budget::OTHER_LAND);
	demand.sustained = true;
	demand.losses = 6;
	assert(saved.Priority(demand, 12) == Budget::OTHER_LAND); // fully replaced
	demand.losses = 12;
	saved.line = 4;
	assert(saved.Priority(demand, 12) == Budget::GUNS);
	saved.guns = 3;
	assert(saved.Priority(demand, 12) == Budget::OTHER_LAND);
	saved.line = 0;
	saved.land = saved.target;
	assert(!saved.CanRush(demand, 12));
	saved.land = 6;
	saved.shortage = 1;
	assert(saved.Priority(demand, 12) == Budget::OTHER_LAND);
	saved.shortage = 0;
	saved.fronts = 0;
	assert(saved.Priority(demand, 12) == Budget::OTHER_LAND);
	assert(saved.RecoveryWeight(0, 2, 15) == 0);
	assert(saved.RecoveryWeight(145, 6, 10) == 145);
	assert(saved.RecoveryWeight(200, 1, 10) == 280);
	assert(saved.RecoveryWeight(145, 2, 10) > saved.RecoveryWeight(145, 4, 10));
	assert(Budget::Affordable(1000, 0, 500));
	assert(!Budget::Affordable(1000, 200, 510));
	assert(!Budget::Affordable(1000, -100, 400));
	assert(!Budget::Affordable(1000, 0, 0));

	typedef SPCampaignProgress Front;
	Front p;
	p.Reset();
	for(int j = 1; j < 5; ++j)
		p.Update(j, -1, false, 3, 4, 1, 0);
	assert(p.stalled == 4);
	p.Update(5, -1, true, 4, 4, 1, 0);
	p.Update(6, -1, false, 4, 4, 1, 0);
	assert(p.stalled == 0);
	p.Update(10, -1, false, 4, 4, 1, 0);
	assert(p.stalled == 1);
	p.Update(11, 10, false, 0, 0, 0, 5);
	assert(p.lastGain == -1 && p.stalled == 0);
	assert(Front::Stretch(13, 0, false, false) == 3);
	assert(Front::Stretch(9, 3, false, false) == 1);
	assert(Front::Stretch(9, 0, true, true) == 0);
	assert(Front::CommitPercent(3, 4, true) > Front::CommitPercent(3, 4, false));
	assert(Front::CommitPercent(0, 0, false) == 100);
	return 0;
}
