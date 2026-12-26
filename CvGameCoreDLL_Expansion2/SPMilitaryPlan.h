#pragma once

// Recomputed each military turn from the existing game state. No save fields or RNG.
// The original Smart AI target is an upper bound, the home reserve is a floor.
struct SPMilitaryPlan
{
	enum Phase { LEGACY, PEACE, PREPARE, WAR, RECOVERY };
	Phase phase;
	int rawTarget;
	int fronts;
	int nearbyThreat;
	int threatenedCities;
	int opponentBonus;
	bool heavyLosses;
	bool fallingBack;
	int visibleRanged;
	int visibleMobile;
	int production;
	int era;
	int income;
	int gold;
	int manpower;
	bool limitedTroops;
	int freeTroops;
	int totalTroops;

	void SelectPhase(bool preparing, bool recentPeace)
	{
		phase = fronts > 0 ? WAR : preparing ? PREPARE : recentPeace ? RECOVERY : PEACE;
	}

	const char* Name() const
	{
		switch(phase)
		{
		case PEACE: return "peace";
		case PREPARE: return "prepare";
		case WAR: return "war";
		case RECOVERY: return "recovery";
		default: return "legacy";
		}
	}

	// Scale only the discretionary force. Costs and upkeep of individual units
	// are still enforced by the normal city production and purchase checks.
	int Target(int reserve, int land, int cities) const
	{
		if(phase == LEGACY)
			return rawTarget;
		if(phase == RECOVERY || cities == 0)
			return reserve;

		const int strike = max(0, rawTarget - reserve);
		int wanted;
		if(phase == PEACE)
		{
			// One patrol per three cities plus a screen for dangerous neighbours.
			wanted = (cities + 2) / 3 + nearbyThreat + min(2, threatenedCities);
		}
		else if(phase == PREPARE)
			wanted = 4 + cities + opponentBonus;
		else
		{
			wanted = 4 + 2 * cities + opponentBonus + 2 * min(2, fronts - 1);
			wanted += min(3, threatenedCities) + (heavyLosses ? 2 : 0) + (fallingBack ? 2 : 0);
		}

		// Proxy for sustainable production, in units of five hammers per era.
		// Mobilisation can devote more of this output to the army.
		const int capacity = production / (5 * (1 + max(0, era)));
		if(phase != WAR)
			wanted = min(wanted, capacity * (phase == PREPARE ? 2 : 1));

		if(income < 0)
		{
			// A short deficit is tolerable. Stop discretionary expansion when
			// cash covers fewer than five turns, except during an actual war.
			if(gold / (-income) < 5)
				wanted = phase == WAR ? wanted / 2 : 0;
			else if(phase != WAR)
				wanted /= 2;
		}

		int target = reserve + min(strike, wanted);
		if(manpower <= 0)
			target = min(target, land);
		if(limitedTroops)
		{
			// SP land and naval units share the default troop pool. Leave room
			// for ships and emergencies. The pool may already be overdrawn.
			const int held = phase == WAR ? 0 : totalTroops / (phase == PREPARE ? 10 : 5);
			target = min(target, land + max(0, freeTroops - held));
		}
		return max(reserve, target);
	}

	// Keep the original personality preference, with a dead band between
	// "need" and "enough". A zero flavor previously triggered both at zero.
	int RoleDemand(int flavor, int count, int line, bool mobile, bool shortArmy) const
	{
		if(phase == WAR)
		{
			// Fast units can reach exposed guns. Ranged support helps a line
			// facing enemy mobile units or a threatened city.
			if(mobile ? visibleRanged >= 2 : (visibleMobile >= 2 || threatenedCities > 0))
				flavor += 1;
		}
		flavor = max(1, min(9, flavor));
		const int ratio = 10 * count / max(1, count + line);
		if(ratio >= flavor)
			return 1;
		if(ratio <= flavor / 2 && (shortArmy || phase == WAR || phase == PREPARE))
			return -1;
		return 0;
	}
};
