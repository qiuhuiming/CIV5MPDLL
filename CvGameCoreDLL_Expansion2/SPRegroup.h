#pragma once

#include "SPWarLosses.h"
#include "SPReplacementBudget.h"

// A strategic pause only applies to the front that is consuming reserves.
// The strategic turn owns the clock. Tactical queries never extend it.
namespace SPRegroup
{
	enum Reason { NONE, THIN_LINE, OVER_BUDGET, RECOVERED, REVIEW };

	inline bool Paused(Reason reason)
	{
		return reason == THIN_LINE || reason == OVER_BUDGET;
	}

	inline Reason Assess(const SPWarLosses::Totals& front, int pressure, int stalled,
		const SPReplacementBudget& army, int gap, int warTurns)
	{
		// A new war, one bad volley, a productive advance, or a quiet front
		// must not inherit another enemy's replacement shortfall.
		if(army.fronts <= 0 || army.cities <= 0 || warTurns < 2 ||
			front.losses < 5 || front.losingTurns < 2 || stalled < 2)
			return NONE;
		if(gap <= 0 || front.latest >= 2 || pressure < 2 || front.kills * 3 >= front.losses * 4)
			return RECOVERED;

		const bool thin = army.land < army.target || army.line < army.cities || army.line * 4 < army.land;
		// A partial refill need not restart a depleted front. Enter on a
		// substantial deficit, tolerate a smaller one after prolonged losses.
		const int minimum = thin && stalled >= 3 ? 2 : 3;
		if(gap < minimum || (!thin && (front.losses <= front.kills ||
			(gap * 5 < army.land && front.losses * 3 < army.land))))
			return RECOVERED;

		return thin ? THIN_LINE : OVER_BUDGET;
	}

	// Moderate attrition while breaking a siege or trading up with an
	// intact screen need not suspend the entire front. A disintegrating
	// attack can still interrupt a fresh offensive.
	inline bool TradingUp(const SPWarLosses::Totals& front, const SPReplacementBudget& army, int gap)
	{
		return front.kills > front.losses && army.line >= army.cities &&
			army.line * 4 >= army.land && gap * 4 <= army.land && !army.shortage;
	}

	inline bool Collapsing(const SPWarLosses::Totals& front, const SPReplacementBudget& army,
		int pressure, int gap)
	{
		return pressure >= 3 && gap >= 4 && front.losses >= 2 * front.kills + 2 &&
			(army.line < army.cities || army.land * 2 < army.target || front.losses * 3 >= army.land);
	}

	struct Cycle
	{
		enum { REST = 3, RESUME = 4 };
		int paused, released;

		Cycle() { Reset(); }
		void Reset() { paused = released = -1; }

		bool Resuming(int now) const
		{
			return released >= 0 && released <= now && now - released < RESUME;
		}

		// Called once per opponent per strategic turn. Count from actual
		// release so overlapping five-turn loss samples cannot instantly
		// halt the same group. Review never bypasses local combat checks.
		Reason Update(int now, Reason reason, bool productive, bool collapse)
		{
			if(Paused(reason))
			{
				if(!collapse && productive)
					reason = RECOVERED;
				else if((!collapse && Resuming(now)) || (paused >= 0 && now - paused >= REST))
					reason = REVIEW;
			}
			if(Paused(reason))
			{
				if(paused < 0)
					paused = now;
				released = -1;
			}
			else if(paused >= 0)
			{
				paused = -1;
				released = now;
			}
			else if(!Resuming(now))
				released = -1;
			return reason;
		}
	};

	// When the net replacement gap has closed, a missing arm can still
	// prevent a group from forming. Prioritise only short, legal orders.
	inline SPReplacementBudget::Role MissingArm(const SPReplacementBudget& army)
	{
		if(army.fronts > 0 && army.cities > 0 && army.land < army.target && !army.shortage)
		{
			if(army.line < army.cities + 1 || army.line * 3 < army.land)
				return SPReplacementBudget::LINE;
			if(army.guns * 4 < army.land)
				return SPReplacementBudget::GUNS;
		}
		return SPReplacementBudget::OTHER_LAND;
	}
}
