#include "../../../../CvGameCoreDLL_Expansion2/SPOccupation.h"
#include <cassert>

int main()
{
	typedef SPOccupation O;
	O force = { 0, 0, 0 };
	// A low visible counterattack score did not stop the Samoa loop.
	assert(force.Assess(1, 1, false, 0, 0, 0, 200, 1, 95, false) == O::RESET_LINE);
	assert(force.Assess(2, 2, false, 0, 0, 0, 200, 2, 95, false) == O::RESET_LINE);
	assert(force.Assess(2, 2, true, 0, 0, 0, 200, 2, 95, false) == O::PROCEED);
	assert(force.Assess(3, 4, false, 0, 0, 0, 200, 0, 95, false) == O::NO_RELIEF);
	assert(force.Assess(3, 6, false, 0, 0, 0, 200, 0, 95, false) == O::PROCEED);
	force.relief = 1;
	assert(force.Assess(3, 4, false, 0, 0, 0, 200, 0, 95, false) == O::PROCEED);
	assert(force.Assess(1, 3, false, 1, 1, 250, 200, 2, 95, false) == O::EXPOSED);
	// A reserve cannot provide immediate cover against a fast counterattack.
	force.mobile = 1;
	assert(force.Assess(0, 11, false, 1, 1, 200, 200, 0, 95, false) == O::EXPOSED);
	assert(force.Assess(0, 11, false, 1, 0, 110, 200, 1, 30, false) == O::NO_RELIEF);
	assert(force.Assess(0, 11, false, 1, 0, 110, 200, 1, 90, false) == O::PROCEED);
	force.relief = 0;
	assert(force.Assess(0, 11, false, 1, 0, 110, 200, 0, 90, true) == O::NO_RELIEF);
	force.landCover = 1;
	assert(force.Assess(1, 3, false, 1, 0, 110, 200, 1, 90, true) == O::PROCEED);
	return 0;
}
