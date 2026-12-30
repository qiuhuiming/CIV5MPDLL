#pragma once

// SP NewHandicap's limits are on the count *after* delivery. A candidate
// therefore needs a free place before a city commits production or money.
namespace SPRecruitment
{
	inline int ArmyLimit(int cities)
	{
		return cities < 40 ? 25 * cities : 1000;
	}

	inline int CoastalLimit(int cities)
	{
		return cities > 2 ? 2 * cities : 5;
	}

	inline bool CoastalMajority(int cities, int coastal)
	{
		return 3 * coastal > 2 * cities;
	}

	inline bool CanAddClass(int cities, int committed, bool militia, bool rangedOrSiege,
		bool coastalLimit, bool atWarWithHuman)
	{
		if(militia && committed >= (atWarWithHuman ? cities * 3 : cities / 5))
			return false;
		if(rangedOrSiege && committed >= cities * 4)
			return false;
		return !coastalLimit || atWarWithHuman || committed < CoastalLimit(cities);
	}
}
