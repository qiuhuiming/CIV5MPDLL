#pragma once

// A two-ring local assessment. Rebuilt from visible units, never saved.
// A hybrid contributes either a melee threat or a supporting shot, not both.
struct SPFrontline
{
	int adjacent;
	int approaching;
	int fire;
	int cover;
	int damage;

	static bool Recent(int now, int acquired)
	{
		return acquired >= 0 && acquired <= now && now - acquired <= 2;
	}

	// Empty outposts under direct attack take priority over quiet new holdings.
	int Priority(bool recent, bool occupied, int damagePercent, int incomingPercent) const
	{
		// Leave normal tactics in charge if the city can easily absorb the
		// visible attack. Do not tie up a field army over token damage.
		if(!recent)
		{
			if(!adjacent && !approaching)
				return 0;
			if(damagePercent + incomingPercent < (occupied ? 25 : 15))
				return 0;
			if(!adjacent && occupied && !fire && damagePercent < 25)
				return 0;
		}
		return 1 + 6 * adjacent + 3 * approaching + 2 * fire + (damagePercent + incomingPercent) / 20 +
			(recent ? 4 : 0) + (occupied ? 0 : 3);
	}

	// Test the likely post-capture HP, not the almost destroyed old city.
	// Concentrate on counterattackers only if there is a unit that can retake it.
	bool Exposed(int postCaptureHP, bool recentlyLost) const
	{
		if(!adjacent && !approaching)
			return false;
		if(damage >= postCaptureHP)
			return true;
		if(recentlyLost && adjacent && (fire || adjacent + approaching > 1))
			return true;
		return adjacent && adjacent + approaching + fire > cover + 1 && damage * 2 >= postCaptureHP;
	}

	// Never stall an offensive indefinitely waiting for an empty battlefield.
	// A short pause without a shot is reserved for an isolated, recent reversal.
	bool WaitForSupport(bool recentlyLost) const
	{
		return recentlyLost && adjacent && adjacent + approaching + fire > cover + 1;
	}

	// Keep a single approach open for an occupier and a second unit to
	// protect it. A thin screen is sufficient after the visible threat falls.
	bool NeedsRally(bool hasOccupier) const
	{
		return !hasOccupier || (cover < 2 && adjacent + approaching + fire > cover + 1);
	}

	// Do not feed an isolated finisher into overwhelming counterfire.
	// Stay one ring back until the attackers have been thinned out.
	bool StageOutside(int postCaptureHP) const
	{
		return (adjacent || approaching) && damage >= 2 * postCaptureHP;
	}

	// A credible finish requires the current volley, not fire already spent
	// clearing the flanks. Fire support alone cannot recapture a city.
	bool CanResume(int remaining, int expected, int postCaptureHP) const
	{
		if(remaining < 1 || expected < remaining)
			return false;
		if(!adjacent && !approaching)
			return true;
		if(damage >= postCaptureHP)
			return false;
		return adjacent + approaching + fire <= cover + 1 ||
			(cover > 0 && adjacent <= 1 && damage * 2 < postCaptureHP);
	}
};

// Integer policy shared by campaign target selection and city assaults.
// The caller supplies a visible objective and the acting major's own war state.
struct SPWarObjective
{
	static int Value(int population, bool capital, bool home, bool wonder)
	{
		return 5 + (population >= 12 ? 3 : population / 4) + (capital ? 5 : 0) +
			(home ? 2 : 0) + (wonder ? 1 : 0);
	}

	// Discount costly marches when the front is stretched. Preserve the
	// original ordering of short, well-supported operations in a healthy war.
	static int CampaignPercent(int value, int path, int strengthRatio, bool majorLosses, bool defensive)
	{
		const int cost = (majorLosses ? 3 : 0) + (defensive ? 3 : 0) +
			(path >= 15 ? 3 : path >= 10 ? 1 : 0) + (strengthRatio < 75 ? 3 : strengthRatio < 100 ? 1 : 0);
		const int gap = cost - (value - 5);
		return gap <= 0 ? 100 : gap >= 8 ? 36 : 100 - 8 * gap;
	}

	// Reversals matter only while a visible enemy can take the city back.
	// A clear route or enough fresh support opens the attack again.
	static int Cost(const SPFrontline& front, int postHP, int reversal, bool fragile, bool strained)
	{
		if(!front.adjacent && !front.approaching)
			return 0;
		const int exposure = front.damage >= postHP * 2 ? 6 : front.damage >= postHP ? 4 :
			front.damage * 2 >= postHP ? 2 : 0;
		// Raw strike estimates can be very high against a depleted city.
		// Treat them as less reliable without a recent reversal, unless
		// the prospective occupier or the war effort is already weakened.
		const int forecast = !reversal && !fragile && !strained ? exposure / 2 : exposure;
		const int risk = forecast + 2 * front.adjacent + front.approaching + front.fire +
			(reversal == 2 ? 5 : reversal) + (fragile ? 2 : 0) + (strained ? 2 : 0) - 2 * front.cover;
		return risk > 0 ? risk : 0;
	}

	static bool BreakContact(int health, int enemies, int friends, bool outside)
	{
		if(!enemies)
			return false;
		if(health <= 40)
			return true;
		return outside && enemies >= friends + 2 && (health <= 65 || (friends == 0 && enemies >= 3));
	}
};
