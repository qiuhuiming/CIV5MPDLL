#include "../../../../CvGameCoreDLL_Expansion2/SPCityEntry.h"
#include <cassert>

int main()
{
	typedef SPCityEntry E;
	E x = { 1, 1, 0, 1, 0, 110, 100, false, false };
	// A possible follow-up is not a defender on the spot.
	assert(x.Assess(false, true, 90, false) == E::SCREEN);
	x.land = x.cover = 1;
	assert(x.Assess(false, true, 90, false) == E::ENTER);
	x.recovering = true;
	assert(x.Assess(false, true, 90, false) == E::REGROUP);
	assert(x.Assess(true, false, 90, false) == E::ENTER);
	x.damage = 20;
	assert(x.Assess(false, false, 90, false) == E::REGROUP);
	assert(x.Assess(false, true, 90, false) == E::ENTER);
	assert(x.Assess(false, true, 54, false) == E::REGROUP);
	x.melee = x.fire = x.land = x.cover = x.ready = 0;
	assert(x.Assess(false, true, 70, false) == E::ENTER);
	x.recovering = false;
	x.damage = 340;
	x.fire = 4;
	assert(x.Assess(false, true, 80, false) == E::SCREEN);
	x.fire = 1;
	assert(x.Assess(false, true, 80, false) == E::ENTER);
	x.fire = 0;
	x.melee = 1;
	x.recent = true;
	assert(x.Assess(true, true, 90, false) == E::SCREEN);
	x.recent = false;
	assert(x.Assess(false, true, 90, false) == E::ENTER);
	x.melee = 4;
	x.cover = 2;
	assert(x.Assess(false, true, 90, true) == E::ENTER);
	E lone = { 2, 0, 1, 0, 1, 100, 100, false, false };
	assert(lone.Assess(false, true, 90, false) == E::SCREEN);
	assert(lone.Assess(true, true, 90, false) == E::ENTER);
	lone.damage = 99;
	assert(lone.Assess(false, true, 90, false) == E::ENTER);
	lone.damage = 130;
	lone.ready = 1;
	assert(lone.Assess(false, true, 90, false) == E::ENTER);
	lone.ready = 0;
	lone.land = lone.cover = 2;
	assert(lone.Assess(false, true, 90, false) == E::ENTER);
	assert(!E::PullBack(true, true, true, 50));
	assert(!E::PullBack(true, false, false, 60));
	assert(E::PullBack(true, true, false, 70));
	assert(!E::PullBack(false, true, false, 40));
	return 0;
}
