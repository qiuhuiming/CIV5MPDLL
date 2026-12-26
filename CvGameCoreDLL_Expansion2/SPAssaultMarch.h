#pragma once

// Scores compare this turn's verified stopping tiles, even when the final
// approach takes several turns. Danger and effective strength use the same
// hundredths as CvDangerPlots.
namespace SPAssaultMarch
{
	inline bool Safe(int danger, int current, int strength, bool supported, bool approach)
	{
		// A city can cover both rings. Allow one hostile strength equivalent
		// beyond the existing threat, with more latitude for a covered advance.
		const int margin = strength + (supported ? strength / 2 : 0) + (approach ? strength / 2 : 0);
		return danger <= current || (danger <= current + margin && danger <= 3 * strength);
	}

	inline int Score(int distance, int ring, bool ready, bool preferred, int dangerRatio)
	{
		// A unit that can participate now beats a march. Otherwise keep the
		// prior assignment unless a fresh reserve can arrive this turn.
		const int arrival = distance == ring ? (ready ? 4000 : 2000) : 0;
		return arrival + (preferred ? 1000 : 0) + (6 - distance) * 100 - dangerRatio;
	}
}
