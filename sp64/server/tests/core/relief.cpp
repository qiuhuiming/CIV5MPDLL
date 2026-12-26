#include "../../../../CvGameCoreDLL_Expansion2/SPRelief.h"
#include <cassert>

int main()
{
	using namespace SPRelief;
	assert(Consolidating(4, 0) && !Consolidating(5, 0));
	assert(!Consolidating(4, -1) && !Consolidating(3, 4));
	assert(NeedsReserve(true, false, false, 0));
	assert(NeedsReserve(true, true, true, 54));
	assert(!NeedsReserve(true, false, true, 54));
	assert(!NeedsReserve(true, true, true, 55));
	assert(!NeedsReserve(false, false, false, 0));
	assert(LocalRelief(true, 1, true, false, 1));
	assert(LocalRelief(true, 1, false, true, 2));
	assert(!LocalRelief(true, 1, false, true, 1));
	assert(!LocalRelief(false, 1, true, false, 1));
	assert(!LocalRelief(true, 2, true, false, 2));
	assert(LocalRelief(false, 4, false, false, 1));
	assert(Counterfire(false, 0, 0, 100));
	assert(!Counterfire(true, 0, 200, 100));
	assert(!Counterfire(true, 1, 49, 100));
	assert(Counterfire(true, 1, 50, 100));
	assert(Counterfire(true, 2, 30, 100));
	assert(Stage(4, 2, 0, 0, false));
	assert(!Stage(4, 4, 0, 0, false));
	assert(!Stage(4, 2, 0, 1, false));
	assert(!Stage(4, 2, 1, 0, true));
	assert(!Stage(4, 0, 1, 0, false));
	assert(CanRelieve(true, true, false, false));
	assert(!CanRelieve(false, true, false, false));
	assert(!CanRelieve(true, false, false, false));
	assert(!CanRelieve(true, true, true, false));
	assert(!CanRelieve(true, true, false, true));
	assert(ScreenRotation(65, true, 2, 1));
	assert(!ScreenRotation(66, true, 2, 1));
	assert(!ScreenRotation(60, true, 3, 1));
	assert(!ScreenRotation(60, false, 2, 1));
	return 0;
}
