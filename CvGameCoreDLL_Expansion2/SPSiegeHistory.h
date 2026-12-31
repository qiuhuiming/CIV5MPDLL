#pragma once

// One entry per visible objective, independent of the number of tactical passes.
// Use integer, turn-stamped observations. Never retain a city or a unit pointer.
struct SPSiegeRecord
{
	int plot, owner, acquired;
	int lastAttack, beforeHP, melee, checked, stalls, pause;
	int advanced; // the turn in which the attack of the turn before had made progress, or -1

	void Clear()
	{
		plot = owner = acquired = lastAttack = checked = pause = advanced = -1;
		beforeHP = melee = stalls = 0;
	}

	bool Recovering(int now) const
	{
		return pause >= 0 && pause <= now && now - pause < 3;
	}

	// Only last turn's attack on this same, still visible city counts. Once this
	// turn's attack has begun, the answer is the one settled by its first shot:
	// diplomacy asks before and after the shots of a turn.
	bool Advanced(int now, int hp, int maximum) const
	{
		if(lastAttack == now)
			return advanced == now;
		return lastAttack >= 0 && lastAttack == now - 1 && maximum > 0 &&
			(beforeHP - hp) * 12 >= maximum;
	}

	// Measure progress against the first shot of a turn, after enemy healing.
	// An unfinished but productive bombardment need not break the attack.
	bool Assess(int now, int hp, int maximum, int pressure)
	{
		if(checked == now || lastAttack != now - 1 || lastAttack < 0)
			return false;
		checked = now;
		if(Recovering(now))
			return false;
		// Guarantee a fresh decision after three turns of supporting fire.
		if(pause >= 0)
		{
			pause = -1;
			return false;
		}
		const int progress = beforeHP - hp;
		const bool stalled = !Advanced(now, hp, maximum);
		stalls = stalled ? stalls + 1 : 0;
		if(stalls < 2 && !(stalled && (melee || pressure >= 2)) &&
			!(melee && pressure >= 3 && progress * 4 < maximum))
			return false;
		pause = now;
		stalls = 0;
		return true;
	}

	// Called at mission dispatch, never just for a plan, a queue or a volley
	// which was cancelled because the target had changed hands.
	bool Launch(int now, int hp, int maximum, bool close)
	{
		if(now != lastAttack)
		{
			if(lastAttack != now - 1)
				stalls = 0;
			advanced = Advanced(now, hp, maximum) ? now : -1;
			beforeHP = hp;
			lastAttack = now;
			melee = 0;
		}
		if(!close)
			return false;
		melee = 1;
		const bool resumed = Recovering(now);
		pause = -1;
		return resumed;
	}
};

struct SPSiegeHistory
{
	enum { CAPACITY = 16 };
	SPSiegeRecord sites[CAPACITY];

	void Clear()
	{
		for(int i = 0; i < CAPACITY; ++i)
			sites[i].Clear();
	}

	SPSiegeRecord* Find(int plot, int owner, int acquired, bool create)
	{
		int slot = 0;
		for(int i = 0; i < CAPACITY; ++i)
		{
			SPSiegeRecord& r = sites[i];
			if(r.plot == plot)
			{
				if(r.owner == owner && r.acquired == acquired)
					return &r;
				slot = i;
				break;
			}
			if(r.lastAttack < sites[slot].lastAttack)
				slot = i;
		}
		if(!create)
			return 0;
		SPSiegeRecord& r = sites[slot];
		r.Clear();
		r.plot = plot;
		r.owner = owner;
		r.acquired = acquired;
		return &r;
	}
};

struct SPAssaultBudget
{
	// A healthy finisher is worth using, including a conscript. Reinforcements
	// are not free attrition capacity for another speculative wave.
	static int ExtraCost(int pressure, int cover, bool fragile, bool marked, bool finishes)
	{
		if(!pressure || (finishes && !fragile && cover > 0))
			return 0;
		const int risk = pressure + (fragile ? 2 : 0) + (marked && !finishes ? 1 : 0) - cover;
		return risk > 0 ? risk : 0;
	}

	static bool CanRenew(int healthAfter, int cover, int threats, int pressure,
		bool finishes, bool exposed, int age)
	{
		if(healthAfter <= 0)
			return false;
		if(finishes && !exposed && (healthAfter >= 30 || threats == 0))
			return true;
		// A fresh escort can reopen the approach before the timeout even
		// if a second volley will be needed. A depleted escort cannot.
		return age > 0 && healthAfter >= 55 && !exposed && cover > 0 &&
			cover >= threats && (pressure < 3 || cover > threats);
	}
};
