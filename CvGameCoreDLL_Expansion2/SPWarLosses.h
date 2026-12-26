#pragma once

// One belligerent's view of one other major. Use elapsed turns, as in
// CvTeam::GetTurnMadePeaceTreatyWithTeam. No mutable global or AI-turn cache.
struct SPWarLosses
{
	enum { WINDOW = 5, LIMIT = 32767 };

	struct Round
	{
		int turn;
		int losses;
		int kills;
	};

	struct Totals
	{
		int losses;
		int kills;
		int losingTurns;
		int latest;

		// Use replacement capacity rather than the current unit count:
		// free reinforcements do not replenish a city's production budget.
		int Pressure(int cities) const
		{
			if(losses < 3)
				return 0;
			const int capacity = cities < 2 ? 5 : cities > 15 ? 18 : cities + 3;
			const bool losing = 2 * losses > 3 * kills;
			const bool winning = 2 * kills >= 3 * losses;

			// A single bad exchange is not a sustained collapse.
			int result = losses >= 2 * capacity ? 4 : losses >= capacity ? 3 :
				2 * losses >= capacity ? 2 : 1;
			if(losing && losingTurns >= 3)
				++result;
			if(winning)
				--result;
			if(losingTurns == 1 && result > 1)
				result = 1;
			// Relax after two quiet turns, then let the window age out.
			if(latest >= 2)
				result -= latest - 1;
			return result < 0 ? 0 : result > 4 ? 4 : result;
		}
	};

	Round rounds[WINDOW];

	void Reset()
	{
		for(int i = 0; i < WINDOW; ++i)
		{
			rounds[i].turn = -1;
			rounds[i].losses = rounds[i].kills = 0;
		}
	}

	void Record(int turn, bool lost)
	{
		Round& slot = rounds[turn % WINDOW];
		if(slot.turn != turn)
		{
			slot.turn = turn;
			slot.losses = slot.kills = 0;
		}
		int& count = lost ? slot.losses : slot.kills;
		if(count < LIMIT)
			++count;
	}

	Totals Recent(int now, int lastPeace) const
	{
		Totals sum = { 0, 0, 0, WINDOW };
		for(int i = 0; i < WINDOW; ++i)
		{
			const Round& slot = rounds[i];
			if(slot.turn <= lastPeace || slot.turn > now || slot.turn <= now - WINDOW)
				continue;
			sum.kills += slot.kills;
			sum.losses += slot.losses;
			if(slot.losses > 0)
			{
				++sum.losingTurns;
				const int age = now - slot.turn;
				if(age < sum.latest)
					sum.latest = age;
			}
		}
		return sum;
	}

	// Additional discount for discretionary operations. Preserve the
	// existing priority for recovering home cities and striking capitals.
	static int CampaignPercent(int pressure, int value, int path, bool home, bool capital)
	{
		if(!pressure || home || capital)
			return 100;
		const int distance = path >= 15 ? 6 : path >= 10 ? 3 : 0;
		const int marginal = value <= 5 ? 8 : value <= 7 ? 4 : 0;
		return 100 - pressure * (2 + distance + marginal);
	}
};
