#include "../../../../CvGameCoreDLL_Expansion2/SPRecapture.h"
#include <cassert>

int main()
{
	typedef SPRecapture R;
	// A recapture two turns after an unsupported loss. No mobile enemy
	// is in sight. A legal reserve, not a citizen or an exhausted unit,
	// permits an earlier entry.
	R site = { 2, 1, 2, true, true };
	assert(site.Decide(0, 0, 0, 88, 0, 0, 0, 98, false) == R::FORM_LINE);
	assert(site.Decide(0, 0, 0, 88, 0, 1, 0, 98, false) == R::ADVANCE);
	site.priority = false;
	site.age = -1;
	site.lossAge = 4;
	assert(site.Decide(0, 0, 0, 125, 0, 0, 2, 90, false) == R::FORM_LINE);
	site.lossAge = 5;
	assert(site.Decide(0, 3, 500, 125, 0, 0, 0, 45, true) == R::ADVANCE);
	assert(site.Decide(1, 3, 500, 125, 0, 1, 0, 90, false) == R::SILENCE_GUNS);
	assert(site.Decide(1, 3, 500, 125, 1, 0, 1, 90, false) == R::ADVANCE);
	assert(site.Decide(1, 0, 70, 125, 0, 0, 0, 90, false) == R::FIND_GUARD);
	site.lossAge = 7;
	assert(!site.Contested());
	assert(site.Decide(1, 0, 70, 125, 0, 0, 0, 90, false) == R::ADVANCE);
	site.age = 1;
	site.reversals = 0;
	assert(site.Decide(0, 0, 0, 100, 0, 0, 0, 95, false) == R::FORM_LINE);
	assert(site.Decide(1, 0, 70, 100, 1, 0, 1, 80, false) == R::ADVANCE);
	site.age = 5;
	assert(!site.Contested());
	assert(site.Decide(1, 2, 150, 100, 0, 0, 0, 20, true) == R::SILENCE_GUNS);
	assert(site.Decide(1, 2, 150, 100, 0, 0, 0, 90, false) == R::ADVANCE);
	return 0;
}
