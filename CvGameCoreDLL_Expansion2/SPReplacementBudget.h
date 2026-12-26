#pragma once

// Completed city orders are replacement capacity. A scripted unit can
// fight, but cannot raise the number of casualties the empire can afford.
struct SPReplacementBudget
{
	enum { WINDOW = 5, LIMIT = 32767 };
	struct Production
	{
		int turn, trained, bought;
	};
	Production history[WINDOW];
	int regular, marked, land, line, guns, navy, air;
	int target, cities, fronts, emergency, shortage;
	int lastUpdate;

	void Reset()
	{
		for(int i = 0; i < WINDOW; ++i)
		{
			history[i].turn = -1;
			history[i].trained = history[i].bought = 0;
		}
		regular = marked = land = line = guns = navy = air = 0;
		target = cities = fronts = emergency = shortage = 0;
		lastUpdate = -1;
	}

	void Credit(int now, bool purchase)
	{
		if(now < 0)
			return;
		Production& p = history[now % WINDOW];
		if(p.turn != now)
		{
			p.turn = now;
			p.trained = p.bought = 0;
		}
		int& count = purchase ? p.bought : p.trained;
		if(count < LIMIT)
			++count;
	}

	Production Recent(int now) const
	{
		Production r = { now, 0, 0 };
		for(int i = 0; i < WINDOW; ++i)
		{
			const Production& p = history[i];
			if(p.turn >= 0 && p.turn <= now && now - p.turn < WINDOW)
			{
				r.trained += p.trained;
				r.bought += p.bought;
			}
		}
		return r;
	}

	int Allowance(int now) const
	{
		const Production p = Recent(now);
		// Purchases are burst capacity. Only a small part of the regular
		// reserve can be committed before the rear needs replenishment.
		const int units = p.trained + p.bought / 2 + regular / 16;
		const int share = units / (fronts > 0 ? fronts : 1);
		return share > 2 ? share : 2;
	}

	int Pressure(int now, int losses, int kills, int active, int age) const
	{
		if(losses < 2 || active == 0 || age >= 3)
			return 0;
		const int cap = Allowance(now);
		int level = losses >= cap * 2 ? 4 : losses > cap ? 3 :
			losses * 3 >= cap * 2 ? 2 : losses * 3 >= cap ? 1 : 0;
		if(level > 0 && kills * 2 >= losses * 3)
			--level;
		if(active >= 3 && losses > kills && level < 4)
			++level;
		if(active == 1 && level > 2)
			level = 2;
		if(age >= 2)
			level = level > 1 ? level - 1 : 0;
		return level;
	}

	// Percent of the existing legal build score, after affordability,
	// promotion, personality and existing early/critical defence weights.
	enum Role { LINE, GUNS, MOBILE, OTHER_LAND, SHIP, PLANE };
	int Weight(Role role, bool threatened, int pressure) const
	{
		if(lastUpdate < 0 || cities <= 0)
			return 100;
		const bool needed = land < target;
		const bool crisis = emergency || threatened;
		if(!fronts && !crisis)
			return needed ? 110 : 90;
		int pct = crisis ? 145 : needed ? 135 : 105;
		if(pressure >= 2)
			pct += needed || crisis ? 20 : 10;
		if(role == SHIP)
		{
			// Preserve an effective navy without ordering a replacement
			// fleet from every coast while the land screen is collapsing.
			if(navy > land && needed)
				pct = 75;
			else if(navy * 2 > land && !crisis)
				pct = 95;
		}
		else if(role == PLANE)
			pct = air * 4 > land + navy ? 90 : 120;
		else if(role == LINE && (line * 3 < land || line < cities))
			pct += 35;
		else if(role == GUNS && guns * 3 < land)
			pct += 25;
		else if(role == MOBILE && line * 3 < land)
			pct -= 15;
		if(shortage && !crisis)
			pct = needed ? 95 : 65;
		if(!needed && !crisis && pressure < 2 && land > target + cities && role != SHIP && role != PLANE)
			pct = 75;
		return pct;
	}

	// Derived from the existing five-turn ledgers. No new save state.
	struct WarDemand
	{
		int losses, pressure;
		bool sustained;
	};

	// Losses belong to individual wars, but city orders can be counted
	// only once across all fronts. Paid replacements count in full here.
	int Gap(const WarDemand& war, int now) const
	{
		const Production p = Recent(now);
		const int missing = war.losses - p.trained - p.bought;
		return missing > 0 ? missing : 0;
	}

	Role Priority(const WarDemand& war, int now) const
	{
		const int gap = Gap(war, now);
		if(!fronts || cities <= 0 || target <= 0 || shortage || !war.sustained ||
			war.pressure < 2 || war.losses < (fronts > 1 ? 6 : 8) || gap < 2 || land >= target + cities)
			return OTHER_LAND;

		// Rebuild the screen first when both arms are depleted. Do not
		// rush a nominal target if the line and fire support are intact.
		const int goal = land + gap < target ? land + gap : target;
		const int lineNeed = (goal + 2) / 3;
		if(line < cities || line < lineNeed)
			return LINE;
		if(guns * 4 < goal)
			return GUNS;
		return OTHER_LAND;
	}

	int RecoveryWeight(int original, int turns, int gap) const
	{
		// A new order must arrive within the replacement window. Do not
		// crowd out slow cities' infrastructure or revive a vetoed order.
		if(original <= 0 || turns > WINDOW || turns <= 0)
			return original;
		const int bonus = (turns <= 2 ? 50 : 20) + (gap >= 6 ? 35 : 0);
		return original + bonus > 280 ? 280 : original + bonus;
	}

	bool CanRush(const WarDemand& war, int now) const
	{
		if(now < 0 || Priority(war, now) == OTHER_LAND || war.pressure < 3 || Gap(war, now) < 5 || land >= target)
			return false;
		const Production& today = history[now % WINDOW];
		return today.turn != now || today.bought == 0;
	}

	static bool Affordable(int gold, int income, int price)
	{
		// Always leave at least half the treasury, and keep eight turns
		// of runway when operating at a deficit.
		return price > 0 && price <= gold / 2 && income >= -(gold - price) / 8;
	}

	template<class Stream> void Read(Stream& s)
	{
		for(int i = 0; i < WINDOW; ++i)
			s >> history[i].turn >> history[i].trained >> history[i].bought;
		s >> regular >> marked >> land >> line >> guns >> navy >> air;
		s >> target >> cities >> fronts >> emergency >> shortage >> lastUpdate;
	}
	template<class Stream> void Write(Stream& s) const
	{
		for(int i = 0; i < WINDOW; ++i)
			s << history[i].turn << history[i].trained << history[i].bought;
		s << regular << marked << land << line << guns << navy << air;
		s << target << cities << fronts << emergency << shortage << lastUpdate;
	}
};

struct SPCampaignProgress
{
	int peace, stalled, lastGain;

	void Reset()
	{
		peace = lastGain = -1;
		stalled = 0;
	}

	// Called once per strategic turn, not once per combat or tactic.
	void Update(int now, int treaty, bool secured, int pressure, int losses, int kills, int age)
	{
		if(peace != treaty)
		{
			Reset();
			peace = treaty;
		}
		if(secured)
		{
			lastGain = now;
			stalled = 0;
		}
		else if(lastGain >= 0 && now - lastGain < 4)
			stalled = 0;
		else if(pressure >= 2 && age <= 1 && losses * 3 >= kills * 2)
		{
			if(stalled < 30)
				++stalled;
		}
		else
			stalled = stalled >= 2 ? stalled - 2 : 0;
	}

	static int CommitPercent(int stretch, int pressure, bool priority)
	{
		const int penalty = 9 * stretch + 10 * pressure;
		return 100 - (priority ? penalty / 2 : penalty);
	}

	static int Stretch(int distance, int support, bool overseas, bool home)
	{
		if(home || distance <= 3)
			return 0;
		int level = distance >= 12 ? 3 : distance >= 8 ? 2 : 1;
		if(overseas && level < 3)
			++level;
		if(support >= 3 && level > 1)
			--level;
		return level;
	}
};
