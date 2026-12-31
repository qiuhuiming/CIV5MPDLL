#include "../../../../CvGameCoreDLL_Expansion2/SPRecruitment.h"
#include <cassert>

int main()
{
	using namespace SPRecruitment;
	assert(ArmyLimit(1) == 25 && ArmyLimit(39) == 975);
	assert(ArmyLimit(40) == 1000 && ArmyLimit(80) == 1000);

	// Greece with three cities and twelve archers cannot reserve a 13th.
	assert(CanAddClass(3, 11, true, false, false));
	assert(!CanAddClass(3, 12, true, false, false));
	assert(!CanAddClass(3, 12, true, false, true));
	// Any other class, militia included, is held only by the army limit.
	assert(CanAddClass(1, 24, false, false, false));

	// Compare the pre-commit test to the original post-delivery predicates,
	// except those for militia, which smart war drops.
	// At war with a human only the coastal limit is lifted.
	for(int cities = 1; cities <= 50; ++cities)
	{
		for(int coast = 0; coast <= cities; ++coast)
			assert(CoastalMajority(cities, coast) == (coast > cities / 1.5));
		for(int count = 0; count <= 4 * cities; ++count)
		{
			for(int mask = 0; mask < 8; ++mask)
			{
				const bool fire = (mask & 1) != 0;
				const bool coastal = (mask & 2) != 0;
				const bool humanWar = (mask & 4) != 0;
				const int after = count + 1;
				const bool removed = (fire && after > cities * 4) ||
					(coastal && !humanWar && after > 5 && after > cities * 2);
				assert(CanAddClass(cities, count, fire, coastal, humanWar) == !removed);
			}
		}
	}
}
