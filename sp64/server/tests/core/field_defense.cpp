// Standalone checks of field-army defense projections, without the engine or a game.
#include "../../../../CvGameCoreDLL_Expansion2/SPFieldDefense.h"
#include <cassert>

int main()
{
	using namespace SPFieldDefense;
	// SP cannon: the same unit presents 15 to melee and 60 to counterbattery fire.
	assert(!UseRanged(false, false, false, 60));
	assert(UseRanged(true, false, false, 60));
	assert(!UseRanged(true, true, false, 60));
	assert(!UseRanged(true, false, true, 60));
	assert(!UseRanged(true, false, false, 0));
	assert(Strength(60, 0, 100) == 6000);
	assert(Strength(60, 0, 125) == 7500);

	// The pikeman screens the cannon. A mounted attacker changes the same
	// pikeman's rank against a second guard, before computing shot damage.
	assert(Prefer(Strength(28, 0), false, Strength(15, 0), false));
	assert(!Prefer(Strength(28, 0), false, Strength(40, 0), false));
	assert(Prefer(Strength(28, 100), false, Strength(40, 0), false));
	assert(!Prefer(5600, true, 4000, false));
	assert(Prefer(4000, false, 5600, true));
	assert(!Prefer(4000, false, 4000, false));
	assert(Strength(28, 100 - 33 + 10) == 4956);
	assert(Strength(28, -200) == 280);
	assert(Strength(0, 0) == 1);
	assert(Strength(INT_MAX, 50, 125) == INT_MAX);
}
