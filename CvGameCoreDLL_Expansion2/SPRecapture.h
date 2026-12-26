#pragma once

// Short-lived, local evidence only. A high-speed counterattack can start
// beyond our sight, particularly when a thin front has just lost the city.
struct SPRecapture
{
	enum Decision { ADVANCE, FORM_LINE, SILENCE_GUNS, FIND_GUARD };
	int age;       // Turns since this player lost the visible city, or -1.
	int reversals; // Rapid losses remembered across changes of owner.
	int lossAge;
	bool priority;
	bool small;

	bool Contested() const
	{
		return (age >= 0 && age < 5) || (reversals > 0 && lossAge < 7);
	}

	Decision Decide(int melee, int fire, int damage, int cityHP, int land,
		int ready, int cover, int health, bool ship) const
	{
		const bool supported = land > 0 || ready > 0;
		const bool fragile = health < 50 || ship;
		const bool recent = age >= 0 && age < (priority ? 2 : 3);
		const bool repeat = reversals > 0 && lossAge < (priority ? 3 : 5);

		// Break the leapfrog pattern, even when the last attackers have
		// moved back into fog. A real replacement can end this wait early.
		if(!supported && (repeat || (recent && (small || fragile || !cover))))
			return FORM_LINE;

		if(!melee)
			return ADVANCE;
		// Fire alone cannot capture. With a visible finisher, an exposed
		// garrison needs its own screen; a unit still marching is not one.
		const bool lethal = damage >= cityHP;
		const bool outflanked = melee > cover || (fire >= 2 && melee + fire > cover + 1);
		if(lethal && !land && outflanked && (Contested() || (fire && !supported && fragile)))
			return SILENCE_GUNS;
		if(Contested() && !supported && (fragile || (outflanked && damage * 2 >= cityHP)))
			return FIND_GUARD;
		return ADVANCE;
	}
};
