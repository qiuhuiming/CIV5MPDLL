#pragma once

// An attacker's own recent losses survive changes of ownership. A ceasefire
// here applies only to entering the city; support fire can still clear the way.
struct SPOccupation
{
	enum { RADIUS = 5 };
	enum Decision { PROCEED, RESET_LINE, EXPOSED, NO_RELIEF };

	int mobile;     // visible melee threats starting beyond the second ring
	int relief;     // healthy land reserves with a clear path to the city edge
	int landCover;  // adjacent land defenders, excluding the proposed occupier

	static int RestTurns(int losses, bool strategic)
	{
		if(!losses)
			return 0;
		return (losses >= 3 ? 4 : losses == 2 ? 3 : 2) - (strategic ? 1 : 0);
	}

	Decision Assess(int losses, int age, bool strategic, int attackers, int fire,
		int damage, int cityHP, int cover, int health, bool naval) const
	{
		// No visible counterattack is not proof of safety. After a rapid
		// reversal allow at least one enemy movement phase to pass.
		if(age < RestTurns(losses, strategic))
			return RESET_LINE;

		if(!losses && !mobile)
			return PROCEED;

		// A rear reserve can replace a guard, not absorb an immediate hit.
		const bool replacement = landCover || relief;
		const bool outnumbered = attackers + fire > cover + 1;
		const bool canRetake = attackers && (damage >= cityHP ||
			(outnumbered && damage * 2 >= cityHP));
		if(canRetake && (losses || cover < attackers || health < 50))
			return EXPOSED;
		if(attackers && (health < 35 || (naval && !replacement && !cover)) &&
			(outnumbered || damage * 2 >= cityHP))
			return NO_RELIEF;

		// Once the front is quiet, release the attack even if there is
		// no second wave. Do not indefinitely pin troops over an empty town.
		if(losses && age < 6 && !strategic && !replacement &&
			((attackers && cover < attackers) || (losses >= 2 && (!cover || health < 50))))
			return NO_RELIEF;
		return PROCEED;
	}
};
