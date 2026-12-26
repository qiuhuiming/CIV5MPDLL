#pragma once

// Inputs are refreshed on the acting player's turn. A reserve that can
// arrive later cannot shield a capture from an immediate counterattack.
struct SPCityEntry
{
	enum Order { ENTER, SCREEN, REGROUP, OCCUPATION };
	enum Phase { PREPARE, QUEUE, DISPATCH, ATTACK, PATH };

	int melee, fire, land, ready, cover;
	int damage, postHP;
	bool recent, recovering;

	Order Assess(bool home, bool canFinish, int health, bool naval) const
	{
		const bool severe = melee > 0 && damage >= postHP;
		const bool thin = !land && !(naval && cover >= 2 && !recent);
		// Do not trade an unsupported first capture for a certain counter.
		// Artillery alone cannot retake a town. A massed battery can
		// nevertheless erase a lone garrison before help arrives.
		if(thin && ((severe && (melee + fire > cover + 1 || recent || health < 50)) ||
			(fire >= 3 && damage >= 2 * postHP && !ready && !cover)))
			return SCREEN;
		// A single screen cannot close two independent counterattacks.
		// Recheck after suppression or the arrival of a second reserve.
		if(!home && severe && melee >= 2 && land == 1 && cover == 1 && !ready)
			return SCREEN;
		if(recovering && !home)
		{
			// Finish a safe breach without feeding the next wave. A quiet
			// town does not require a second army during a short regroup.
			if(!canFinish || health < 55 || (melee && (severe || melee > land)) ||
				(fire && !land && !ready))
				return REGROUP;
		}
		return ENTER;
	}

	static bool PullBack(bool regroup, bool outside, bool screening, int health)
	{
		return regroup && outside && !screening && health <= 70;
	}
};
