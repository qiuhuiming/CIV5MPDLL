#pragma once

class CvPlayer;

namespace SPWarExit
{
	// More expensive fronts need less evidence. A promising offensive gets extra time,
	// but cannot justify a campaign indefinitely in the absence of a retained gain.
	inline bool Seek(int turns, int pressure, int stalled, bool nearlyWon, bool offensive, bool promising)
	{
		if(turns < 6 || pressure < 2 || nearlyWon)
			return false;
		const int minimum = pressure >= 4 ? 3 : (pressure == 3 ? 4 : 6);
		return stalled >= minimum + (offensive ? 3 : 0) + (promising ? 3 : 0);
	}

	// Recorded in SPPursuit.csv for each review of the ordinary war goal.
	enum Decision { KeepGoal, BudgetExit, CostExit, PressOn, Expired };

	inline bool SeekPeace(Decision decision)
	{
		return decision == BudgetExit || decision == CostExit || decision == Expired;
	}

	// Both opponents review their own campaign before setting a goal or
	// pricing a truce. A favorable force ratio is not a retained objective.
	struct Campaign
	{
		int turns, losses, inflicted, pressure, stalled;
		int gainAge; // -1 if we hold no city taken from this enemy in this war
		bool damaged, attacking, nearlyWon, lastCity, advancing;

		bool RecentGain(int window) const { return gainAge >= 0 && gainAge < window; }

		// A favorable projection alone says nothing about current progress.
		// Require a substantial net reduction in the other army this window.
		bool Efficient() const
		{
			return inflicted >= losses + 3 && inflicted * 2 >= losses * 3;
		}

		bool HasMomentum() const
		{
			// Do not sustain a disastrous assault just to keep the siege going.
			if(pressure >= 4 && losses > 2 * inflicted)
				return false;
			return advancing || Efficient();
		}

		bool Reassess() const
		{
			if(turns < 12 || losses < 3 || RecentGain(8))
				return false;
			if((nearlyWon || attacking) && lastCity)
				return false;

			// Require sustained failure before challenging a near-win.
			// A short spike in casualties must not end a successful push.
			if(nearlyWon)
				return turns >= 18 && !RecentGain(12) && stalled >= 6 &&
					pressure >= 3 && losses * 4 >= inflicted * 3;

			if(losses * 2 < inflicted)
				return false;
			if(pressure >= 2 && stalled >= (attacking ? 4 : 3))
				return true;
			// A large army can replace its losses and therefore never
			// exhaust the budget. Count cumulative war damage as well.
			return turns >= 20 && damaged && !RecentGain(12) &&
				(losses >= 5 || stalled >= 2) && losses * 3 >= inflicted * 2;
		}

		// A large replacement budget can hold "stalled" at zero forever.
		// Give a promising endgame extra time, then require evidence of
		// waste or a complete lull before dropping the conquest goal.
		bool Overdue() const
		{
			if(turns < 20 || RecentGain(12))
				return false;
			if(nearlyWon || lastCity)
				return turns >= 32 && !RecentGain(18) &&
					((damaged && losses >= inflicted) || (pressure >= 2 && stalled >= 4) ||
					 (turns >= 40 && !losses && !inflicted));
			return losses >= 3 || damaged || pressure >= 2 || turns >= 28;
		}

		Decision Review(bool budgetExit) const
		{
			const Decision reason = budgetExit && !RecentGain(4) ? BudgetExit :
				Reassess() ? CostExit : Overdue() ? Expired : KeepGoal;
			return reason != KeepGoal && HasMomentum() ? PressOn : reason;
		}

		bool SettleClaims(int willingTurns) const
		{
			if(turns < 16 || willingTurns < 6 || RecentGain(10) || nearlyWon ||
				(attacking && lastCity) || HasMomentum())
				return false;
			// Even a low-cost front ties down forces. Reprice incompatible
			// claims if both sides already want peace and we have no gains.
			if(turns >= 20 && !RecentGain(12) && !lastCity)
				return true;
			return losses >= 2 && losses * 2 >= inflicted && (damaged || pressure > 0);
		}
	};

	Campaign Inspect(CvPlayer& us, CvPlayer& them);

	// Both sides must have independently chosen peace. A favorable projection
	// may keep the victor asking for cities despite material losses on a stalled
	// front. Wait longer for an offensive to produce a gain before conceding.
	inline bool DropClaims(int turns, int losses, int pressure, bool attacking)
	{
		if(turns < (attacking ? 14 : 10) || losses < 2)
			return false;
		return pressure >= 2 || losses >= (attacking ? 5 : 3) || (turns >= 24 && pressure > 0);
	}

	// A side which already accepts the status quo need not pay again.
	// A claimant must separately consent to waiving its demand.
	inline bool BothAccept(bool weDemand, bool weConcede, bool theyDemand, bool theyConcede)
	{
		return (!weDemand || weConcede) && (!theyDemand || theyConcede);
	}
}
