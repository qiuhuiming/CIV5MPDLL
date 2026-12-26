#pragma once

// All decisions use the current board. Marching a unit toward a threatened
// city cannot take the place of a defender on its post.
namespace SPRelief
{
	inline bool Consolidating(int now, int acquired)
	{
		return acquired >= 0 && acquired <= now && now - acquired < 5;
	}

	inline bool NeedsReserve(bool recent, bool threat, bool independentGuard, int guardHP)
	{
		if(!independentGuard)
			return recent || threat;
		return recent && threat && guardHP < 55;
	}

	// Let a nearby escort use its remaining movement to take a post.
	// A lone unit already in contact must keep blocking that approach.
	inline bool LocalRelief(bool recent, int distance, bool moved, bool contact, int defenders)
	{
		if(!moved && !contact)
			return true;
		return recent && distance == 1 && (!contact || defenders > 1);
	}

	inline bool Counterfire(bool guard, int melee, int damage, int remainingHP)
	{
		return !guard || (melee > 0 && (melee >= 2 || damage * 2 >= remainingHP));
	}

	inline bool Stage(int distance, int remaining, int danger, int nextDanger, bool contact)
	{
		return !contact && remaining > 0 && remaining < distance && nextDanger <= danger;
	}

	// A move ending somewhere else, even one hex away, is not a handover.
	inline bool CanRelieve(bool onPost, bool canDefend, bool embarked, bool delayedDeath)
	{
		return onPost && canDefend && !embarked && !delayedDeath;
	}

	inline bool ScreenRotation(int hp, bool screening, int enemies, int friends)
	{
		return screening && hp <= 65 && enemies > 0 && enemies <= friends + 1;
	}
}
