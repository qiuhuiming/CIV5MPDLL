#pragma once

// Each player remembers their own occupations, indexed by map plot. A city
// can change owner and city ID several times before our next tactical pass.
struct SPCampaignMemory
{
	enum { SITES = 24, MAX_LOSSES = 3, WINDOW = 10, ABSENT = 11 };
	struct Site
	{
		int plot;
		int taken;
		int lost[MAX_LOSSES]; // Newest first, including separate losses on the same turn.

		void Clear(int index)
		{
			plot = index;
			taken = -1;
			for(int i = 0; i < MAX_LOSSES; ++i)
				lost[i] = -1;
		}

		bool Quick(int now) const
		{
			return taken >= 0 && taken <= now && now - taken <= 2;
		}

		// Prefer unused and expired slots, then the oldest relevant event.
		int LastEvent(int now) const
		{
			if(Quick(now) && taken > lost[0])
				return taken;
			return lost[0] >= 0 && now - lost[0] < WINDOW ? lost[0] : -1;
		}
	};

	Site sites[SITES];

	void Reset()
	{
		for(int i = 0; i < SITES; ++i)
			sites[i].Clear(-1);
	}

	int Find(int plot) const
	{
		if(plot >= 0)
			for(int i = 0; i < SITES; ++i)
				if(sites[i].plot == plot)
					return i;
		return -1;
	}

	void Transfer(int plot, int now, bool gained, bool conquest)
	{
		if(plot < 0 || now < 0)
			return;
		int index = Find(plot);
		if(index < 0)
		{
			if(!gained || !conquest)
				return;
			index = 0;
			for(int i = 1; i < SITES; ++i)
				if(sites[i].LastEvent(now) < sites[index].LastEvent(now))
					index = i;
			sites[index].Clear(plot);
		}

		Site& site = sites[index];
		if(!gained && conquest && site.Quick(now))
		{
			for(int i = MAX_LOSSES - 1; i > 0; --i)
				site.lost[i] = site.lost[i - 1];
			site.lost[0] = now;
		}
		// Losing consumes the prior conquest exactly once. Gifts, liberation
		// and other noncombat transfers cannot arm a new occupation.
		site.taken = gained && conquest ? now : -1;
	}

	int Reversals(int plot, int now) const
	{
		const int index = Find(plot);
		if(index < 0)
			return 0;
		int count = 0;
		for(int i = 0; i < MAX_LOSSES; ++i)
		{
			const int turn = sites[index].lost[i];
			if(turn >= 0 && turn <= now && now - turn < WINDOW)
				++count;
		}
		return count;
	}

	int LossAge(int plot, int now) const
	{
		const int index = Find(plot);
		if(index < 0)
			return ABSENT;
		const int turn = sites[index].lost[0];
		return turn >= 0 && turn <= now && now - turn < WINDOW ? now - turn : ABSENT;
	}

	// Discount a revolving objective most while the setback is fresh.
	// Do not abandon the chance to recover a home city or take a capital.
	int CampaignPercent(int plot, int now, bool priority) const
	{
		const int count = Reversals(plot, now);
		if(!count)
			return 100;
		const int age = LossAge(plot, now);
		const int penalty = count * (age <= 2 ? 16 : age <= 5 ? 10 : 5);
		return 100 - (priority ? penalty / 2 : penalty);
	}

	template<class Stream>
	void Read(Stream& stream)
	{
		for(int i = 0; i < SITES; ++i)
		{
			stream >> sites[i].plot;
			stream >> sites[i].taken;
			for(int j = 0; j < MAX_LOSSES; ++j)
				stream >> sites[i].lost[j];
		}
	}

	template<class Stream>
	void Write(Stream& stream) const
	{
		for(int i = 0; i < SITES; ++i)
		{
			stream << sites[i].plot;
			stream << sites[i].taken;
			for(int j = 0; j < MAX_LOSSES; ++j)
				stream << sites[i].lost[j];
		}
	}
};
