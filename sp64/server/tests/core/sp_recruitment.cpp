#include "../../../../CvGameCoreDLL_Expansion2/SPRecruitment.h"
#include <cassert>

int main()
{
	using namespace SPRecruitment;
	assert(ArmyLimit(1) == 25 && ArmyLimit(39) == 975);
	assert(ArmyLimit(40) == 1000 && ArmyLimit(80) == 1000);

	// Greece with three cities and twelve archers cannot reserve a 13th.
	assert(CanAddClass(3, 11, false, true, false, false));
	assert(!CanAddClass(3, 12, false, true, false, false));
	assert(!CanAddClass(3, 12, false, true, false, true));
	assert(CanAddClass(3, 12, false, false, false, false));

	// Compare the pre-commit test to all original post-delivery predicates.
	// At war with a human only the two soft limits are lifted.
	for(int cities = 1; cities <= 50; ++cities)
	{
		for(int coast = 0; coast <= cities; ++coast)
			assert(CoastalMajority(cities, coast) == (coast > cities / 1.5));
		for(int count = 0; count <= 4 * cities; ++count)
		{
			for(int mask = 0; mask < 16; ++mask)
			{
				const bool militia = (mask & 1) != 0;
				const bool fire = (mask & 2) != 0;
				const bool coastal = (mask & 4) != 0;
				const bool humanWar = (mask & 8) != 0;
				const int after = count + 1;
				const bool removed = (militia && !humanWar && after > cities / 5.0) ||
					(militia && after > cities * 3) || (fire && after > cities * 4) ||
					(coastal && !humanWar && after > 5 && after > cities * 2);
				assert(CanAddClass(cities, count, militia, fire, coastal, humanWar) == !removed);
			}
		}
	}
}
