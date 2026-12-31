// Standalone policy regression, including windows across repeated passes.
#include "../../../../CvGameCoreDLL_Expansion2/SPSiegeHistory.h"
#include <cassert>

int main()
{
	SPSiegeHistory memory;
	memory.Clear();
	SPSiegeRecord* r = memory.Find(15, 4, 2, true);
	assert(!r->Launch(20, 90, 240, false));
	assert(!r->Launch(20, 65, 240, true));
	assert(r->Advanced(21, 70, 240));
	assert(!r->Advanced(21, 71, 240));
	assert(!r->Advanced(22, 15, 240));
	assert(!r->Advanced(21, 92, 240));
	assert(!r->Assess(21, 45, 200, 1)); // sufficient progress
	assert(!r->Launch(21, 45, 200, true));
	assert(r->Assess(22, 46, 200, 2));
	assert(!r->Assess(22, 46, 200, 2));
	assert(!r->Launch(22, 46, 200, false)); // support fire does not clear a pause
	const SPSiegeRecord saved = *r;
	assert(!r->Assess(23, 45, 200, 3));
	assert(r->Launch(23, 45, 200, true));
	assert(!r->Launch(23, 25, 200, true));
	assert(!r->Recovering(23));

	*r = saved;
	assert(r->Recovering(24) && !r->Recovering(25));
	assert(!r->Launch(24, 35, 200, false));
	assert(!r->Assess(25, 35, 200, 4)); // finite backoff
	assert(!memory.Find(15, 1, 2, false));
	assert(!memory.Find(15, 4, 24, false));
	r = memory.Find(15, 4, 24, true);
	assert(!r->Recovering(24));
	assert(!r->Launch(24, 150, 300, false));
	assert(!r->Assess(25, 150, 300, 0));
	assert(!r->Launch(25, 150, 300, false));
	assert(r->Assess(26, 150, 300, 0));

	// The first shot of a turn settles what the turn before achieved. Diplomacy
	// gets the same answer before and after it, however many shots follow.
	r = memory.Find(16, 4, 2, true);
	assert(!r->Launch(19, 200, 240, false));
	assert(r->Advanced(20, 170, 240));
	assert(!r->Launch(20, 170, 240, false));
	assert(r->Advanced(20, 140, 240));
	assert(!r->Launch(20, 140, 240, true));
	assert(r->Advanced(20, 100, 240));
	assert(!r->Advanced(21, 160, 240)); // the next turn is judged by its own attack
	assert(!r->Launch(21, 160, 240, false));
	assert(!r->Advanced(21, 60, 240)); // damage of this turn is not settled yet
	assert(r->Advanced(22, 60, 240));
	assert(!r->Launch(23, 60, 240, false)); // a pause in the attack leaves no progress
	assert(!r->Advanced(23, 20, 240));
	r->Clear();
	assert(!r->Advanced(23, 20, 240));

	for(int i = 0; i <= SPSiegeHistory::CAPACITY; i++)
		memory.Find(100+i, 2, 1, true)->Launch(40+i, 100, 300, false);
	assert(!memory.Find(100, 2, 1, false));
	assert(memory.Find(101, 2, 1, false));
	assert(!SPAssaultBudget::CanRenew(0, 2, 1, 2, true, false, 1));
	assert(!SPAssaultBudget::CanRenew(65, 1, 1, 2, false, false, 0));
	assert(!SPAssaultBudget::CanRenew(65, 1, 1, 4, false, false, 1));
	assert(SPAssaultBudget::CanRenew(65, 2, 1, 4, false, false, 1));
	assert(!SPAssaultBudget::CanRenew(85, 2, 1, 4, true, true, 1));
	assert(SPAssaultBudget::CanRenew(35, 0, 0, 4, true, false, 0));
	assert(SPAssaultBudget::ExtraCost(0, 0, true, true, false) == 0);
	assert(SPAssaultBudget::ExtraCost(4, 1, false, true, true) == 0);
	assert(SPAssaultBudget::ExtraCost(3, 0, true, true, false) >
		SPAssaultBudget::ExtraCost(3, 0, true, false, false));
	return 0;
}
