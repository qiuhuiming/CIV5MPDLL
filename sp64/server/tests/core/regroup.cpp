#include "../../../../CvGameCoreDLL_Expansion2/SPRegroup.h"
#include <cassert>

int main()
{
	using namespace SPRegroup;
	SPReplacementBudget army;
	army.Reset();
	army.fronts = 2;
	army.land = 36;
	army.line = 7;
	army.target = 42;
	army.cities = 9;
	SPWarLosses::Totals front = { 12, 6, 3, 0 };
	SPReplacementBudget::WarDemand war = { 19, 3, true };
	for(int i = 0; i < 14; ++i)
		army.Credit(13, false);
	int gap = army.Gap(war, 13);
	assert(gap == 5);
	assert(Assess(front, 3, 2, army, gap, 13) == THIN_LINE);
	assert(Paused(THIN_LINE) && Paused(OVER_BUDGET));
	assert(!Paused(Assess(front, 3, 0, army, gap, 13))); // Consolidated gain
	assert(!Paused(Assess(front, 3, 6, army, gap, 1)));  // Fresh declaration
	SPWarLosses::Totals quiet = { 1, 0, 1, 0 };
	assert(!Paused(Assess(quiet, 3, 6, army, gap, 13))); // Other front
	quiet.losses = 20;
	assert(!Paused(Assess(quiet, 3, 6, army, gap, 13))); // Single event
	quiet = front;
	quiet.latest = 2;
	assert(Assess(quiet, 3, 6, army, gap, 13) == RECOVERED);
	quiet.latest = 0;
	quiet.kills = 16;
	assert(Assess(quiet, 3, 6, army, gap, 13) == RECOVERED);
	assert(Assess(front, 3, 2, army, 2, 13) == RECOVERED);
	assert(Assess(front, 3, 3, army, 2, 13) == THIN_LINE);
	for(int i = 0; i < 5; ++i)
		army.Credit(13, true);
	assert(Assess(front, 3, 3, army, army.Gap(war, 13), 13) == RECOVERED);
	army.line = 20;
	army.land = 60;
	assert(Assess(front, 3, 3, army, gap, 13) == RECOVERED);
	assert(Assess(front, 3, 3, army, 15, 13) == OVER_BUDGET);
	// The review clock starts on this front's first actual pause. Two
	// overlapping war ledgers must not force the same army to stop again.
	Cycle a, b;
	for(int turn = 4; turn < 7; ++turn)
	{
		Reason risk = Assess(front, 3, 30, army, 15, turn);
		assert(a.Update(turn, risk, false, false) == OVER_BUDGET);
		assert(a.paused == 4 && !a.Resuming(turn));
	}
	for(int turn = 7; turn < 11; ++turn)
	{
		assert(a.Update(turn, OVER_BUDGET, false, false) == REVIEW);
		assert(a.paused == -1 && a.released == 7 && a.Resuming(turn));
	}
	assert(!a.Resuming(11));
	assert(a.Update(11, OVER_BUDGET, false, false) == OVER_BUDGET);
	assert(a.Update(12, OVER_BUDGET, true, false) == RECOVERED);
	assert(a.Resuming(12) && !b.Resuming(12));
	assert(a.Update(13, THIN_LINE, true, true) == THIN_LINE);
	assert(!a.Resuming(13));
	assert(a.Update(14, NONE, false, false) == NONE);
	assert(a.Resuming(14));
	a.Reset(); // Peace
	assert(!a.Resuming(14) && a.paused == -1);
	assert(a.Update(15, THIN_LINE, true, false) == RECOVERED);
	assert(!a.Resuming(15)); // No prior pause

	army.land = 36;
	army.line = 7;
	quiet.kills = 13;
	assert(!TradingUp(quiet, army, gap));
	assert(!Collapsing(front, army, 3, gap));
	front.kills = 4;
	assert(Collapsing(front, army, 3, gap));
	assert(!Collapsing(front, army, 3, 2));
	assert(MissingArm(army) == SPReplacementBudget::LINE);
	army.line = 12;
	assert(TradingUp(quiet, army, gap) && !TradingUp(quiet, army, 10));
	assert(MissingArm(army) == SPReplacementBudget::GUNS);
	army.shortage = 1;
	assert(MissingArm(army) == SPReplacementBudget::OTHER_LAND);
	army.shortage = 0;
	army.guns = 9;
	assert(MissingArm(army) == SPReplacementBudget::OTHER_LAND);
}
