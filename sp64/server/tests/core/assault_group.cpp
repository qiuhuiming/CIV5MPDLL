#include "../../../../CvGameCoreDLL_Expansion2/SPAssaultGroup.h"
#include <cassert>

int main()
{
	typedef SPAssaultGroup Group;
	Group g = {};
	Group longRange = {};
	longRange.Add(true, true, 3);
	assert(longRange.Need(false, false) == Group::CAPTURER && longRange.ranged == 1);
	longRange.Add(true, false, 2);
	assert(longRange.Supported() && longRange.Need(true, false) == Group::CAPTURER);
	assert(longRange.Next(true, false, Group::CAPTURER) == Group::ESCORT);
	assert(g.Next(true, false, Group::CAPTURER) == Group::BATTERY);
	g.Add(true, true, 2);
	assert(!g.Supported() && g.Need(false, false) == Group::BATTERY);
	g.Add(false, true, 2);
	assert(g.Supported() && g.Need(true, false) == Group::CAPTURER);
	assert(g.Need(false, false) == Group::ESCORT);
	g.Add(true, false, 1);
	assert(g.Need(true, false) == Group::COMPLETE);
	Group breach = {};
	breach.Add(true, false, 2);
	assert(breach.Need(true, true) == Group::CAPTURER);
	assert(Group::Press(1, 1, 0, true, false));
	assert(!Group::Press(1, 20, 20, false, true));
	assert(!Group::Press(60, 55, 0, true, true));
	assert(!Group::Press(60, 12, 12, false, false));
	assert(Group::Press(60, 12, 12, false, true));
	assert(Group::Press(60, 15, 15, false, false));
	SPVolley volley = { 100, 80 };
	assert(volley.Evaluate(50, 40, true, true) == SPVolley::FIRE);
	assert(volley.Evaluate(25, 0, true, false) == SPVolley::SURVIVE);
	assert(volley.Evaluate(25, 0, false, false) == SPVolley::FINISH);
	assert(volley.Evaluate(15, 0, true, false) == SPVolley::ASSAULT);
	SPMuster plan;
	plan.Clear();
	assert(!plan.Continuing(12, 3, 5, 2, 0));
	plan.plot = 12;
	plan.enemy = 3;
	plan.acquired = 5;
	plan.treaty = 2;
	plan.turn = 10;
	assert(plan.Continuing(12, 3, 5, 2, 11));
	assert(!plan.Continuing(12, 3, 5, 2, 12));
	assert(!plan.Continuing(12, 3, 10, 2, 11));
	assert(!plan.Continuing(12, 3, 5, 10, 11));
	assert(!plan.Continuing(12, 1, 5, 2, 11));
	plan.Assign(Group::BATTERY, 14);
	plan.Assign(Group::CAPTURER, 14);
	assert(plan.battery == -1 && plan.line == 14);
	return 0;
}
