#pragma once

// Per attack series. A later series sees only actual melee dispatches in
// the existing siege record, not a rejected plan or a cancelled queue.
struct SPAssaultWave
{
	int pressure;
	int stretch;
	int queued;
	int staged;
	bool sent;

	bool Limited() const
	{
		return pressure >= 2 || stretch >= 2;
	}

	int Size() const
	{
		return pressure >= 3 || stretch >= 3 || (pressure >= 2 && stretch >= 2) ? 1 : 2;
	}

	bool Advance(int health, bool hasOccupier) const
	{
		if(!Limited())
			return true;
		// Keep an approach free for a new finisher on a later pass.
		const int available = sent ? 1 : Size();
		return health >= 55 && staged + (hasOccupier ? 1 : 0) < available;
	}

	bool Commit(int after, int damage, int remaining) const
	{
		if(!Limited())
			return true;
		if(after <= 0)
			return false;
		// Support fire can turn the next legal strike into a finish. It
		// still has to pass the ordinary relief and counterattack checks.
		if(remaining <= 1 || damage >= remaining)
			return true;
		if(sent || queued >= Size())
			return false;
		return after >= (Size() == 1 ? 45 : 30);
	}

	bool Relieve(int health, int threats, int friends) const
	{
		return Limited() && threats > 0 && threats <= friends + 1 &&
			health <= (Size() == 1 ? 70 : 60);
	}

	// In SP a plot can hold two defenders. An ordinary move can be
	// legal even when the engine rejects its full-stack swap mission.
	static bool ReliefReady(int hp, int replacement, bool swap, bool reinforce)
	{
		return (swap || reinforce) && replacement >= hp + 20;
	}

	bool Extract(int health, int threats, int friends) const
	{
		return Limited() && threats > 0 && health <= 55 &&
			(threats > friends || (Size() == 1 && health <= 45));
	}
};
