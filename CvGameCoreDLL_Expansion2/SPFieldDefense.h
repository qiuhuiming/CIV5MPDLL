#pragma once

#include <climits>

// A stack is ordered by close defense even when the incoming attack is a shot.
// Only after choosing the defender do we use the ranged combat value, with
// the exceptions in CvUnit::GetRangeCombatDamage. Strengths are in hundredths.
namespace SPFieldDefense
{
	inline int Strength(int base, int modifier, int percent = 100)
	{
		const long long strength = (long long)base * (100 + (modifier < -90 ? -90 : modifier));
		const long long scaled = (strength > INT_MAX ? INT_MAX : strength) * percent / 100;
		return scaled < 1 ? 1 : (scaled > INT_MAX ? INT_MAX : (int)scaled);
	}

	inline bool UseRanged(bool shot, bool ship, bool supportFire, int ranged)
	{
		return shot && !ship && !supportFire && ranged > 0;
	}

	inline bool Prefer(int defense, bool embarked, int bestDefense, bool bestEmbarked)
	{
		if(embarked != bestEmbarked)
			return !embarked;
		return defense > bestDefense;
	}
}
