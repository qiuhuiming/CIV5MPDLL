// Standalone regression for the exact integer policy used by the DLL.
#include <algorithm>
#include <cassert>
using std::min;
using std::max;
#include "../../../../CvGameCoreDLL_Expansion2/SPMilitaryPlan.h"

int main()
{
	SPMilitaryPlan p = {};
	p.rawTarget = 45;
	p.production = 120;
	p.era = 1;
	p.manpower = 12;
	assert(p.Target(10, 12, 6) == 45);
	p.SelectPhase(false, false);
	assert(p.phase == SPMilitaryPlan::PEACE);
	assert(p.Target(10, 12, 6) == 12);
	p.nearbyThreat = 2;
	assert(p.Target(10, 12, 6) == 14);
	p.production = 5;
	assert(p.Target(10, 12, 6) == 10);
	p.production = 120;
	p.income = -3;
	p.gold = 14;
	assert(p.Target(10, 12, 6) == 10);
	p.gold = 15;
	assert(p.Target(10, 12, 6) == 12);
	p.income = 0;
	p.SelectPhase(false, true);
	assert(p.phase == SPMilitaryPlan::RECOVERY && p.Target(10, 12, 6) == 10);
	p.SelectPhase(true, true);
	assert(p.phase == SPMilitaryPlan::PREPARE && p.Target(10, 12, 6) == 20);
	p.opponentBonus = 5;
	assert(p.Target(10, 12, 6) == 25);
	p.fronts = 1;
	p.SelectPhase(true, true);
	assert(p.phase == SPMilitaryPlan::WAR && p.Target(10, 12, 6) == 31);
	p.heavyLosses = true;
	p.fallingBack = true;
	p.threatenedCities = 2;
	assert(p.Target(10, 12, 6) == 37);
	p.fronts = 2;
	assert(p.Target(10, 12, 6) == 39);
	p.limitedTroops = true;
	p.totalTroops = 30;
	p.freeTroops = 7;
	assert(p.Target(10, 12, 6) == 19);
	p.freeTroops = -1;
	assert(p.Target(10, 12, 6) == 12);
	assert(p.Target(10, 4, 6) == 10);
	p.freeTroops = 7;
	p.manpower = 0;
	assert(p.Target(10, 12, 6) == 12);
	p.manpower = 10;
	assert(p.RoleDemand(5, 3, 7, true, true) == 0);
	p.visibleRanged = 2;
	assert(p.RoleDemand(5, 3, 7, true, true) < 0);
	assert(p.RoleDemand(5, 3, 7, false, true) < 0);
	p.fronts = 0;
	p.SelectPhase(false, false);
	assert(p.Target(10, 12, 6) == 13);
	assert(p.RoleDemand(0, 0, 7, true, false) == 0);
	assert(p.RoleDemand(0, 0, 7, true, true) < 0);
	assert(p.RoleDemand(5, 6, 4, true, false) > 0);

	for(int phase = SPMilitaryPlan::PEACE; phase <= SPMilitaryPlan::RECOVERY; ++phase)
	{
		p.phase = (SPMilitaryPlan::Phase)phase;
		p.fronts = p.phase == SPMilitaryPlan::WAR ? 1 : 0;
		for(int land = 0; land < 60; ++land)
			for(int slots = -2; slots < 30; ++slots)
				for(int raw = 10; raw <= 40; ++raw)
				{
					p.freeTroops = slots;
					p.rawTarget = raw;
					const int target = p.Target(10, land, 6);
					assert(target >= 10 && target <= raw);
					assert(target <= max(10, land + max(0, slots)));
				}
	}
	return 0;
}
