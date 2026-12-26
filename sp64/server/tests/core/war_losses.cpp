// Standalone test for the campaign window and target weighting.
#include <cassert>
#include "../../../../CvGameCoreDLL_Expansion2/SPWarLosses.h"

int main()
{
	SPWarLosses history;
	history.Reset();
	assert(history.Recent(0, -1).Pressure(1) == 0);
	history.Record(0, true);
	assert(history.Recent(0, -1).losses == 1);
	assert(history.Recent(0, -1).Pressure(1) == 0);
	for(int i = 0; i < 12; ++i)
		history.Record(0, true);
	assert(history.Recent(0, -1).Pressure(1) == 1);

	history.Reset();
	for(int t = 10; t < 13; ++t)
		for(int i = 0; i < 3; ++i)
			history.Record(t, true);
	const SPWarLosses::Totals bad = history.Recent(12, -1);
	assert(bad.losses == 9 && bad.kills == 0 && bad.losingTurns == 3);
	assert(bad.Pressure(5) == 4);
	assert(bad.Pressure(15) < bad.Pressure(5));
	assert(history.Recent(14, -1).Pressure(5) < bad.Pressure(5));
	assert(history.Recent(17, -1).Pressure(5) == 0);
	assert(history.Recent(12, 11).losses == 3);
	assert(history.Recent(12, 12).losses == 0);

	for(int i = 0; i < 18; ++i)
		history.Record(12, false);
	assert(history.Recent(12, -1).Pressure(5) < bad.Pressure(5));
	history.Record(15, true);
	assert(history.Recent(15, -1).losses == 7);
	assert(history.Recent(15, 12).losses == 1);
	assert(history.Recent(15, 12).kills == 0);

	const int remote = SPWarLosses::CampaignPercent(3, 5, 18, false, false);
	assert(remote < SPWarLosses::CampaignPercent(3, 8, 18, false, false));
	assert(remote < SPWarLosses::CampaignPercent(3, 5, 8, false, false));
	assert(remote > 0 && remote < 100);
	assert(SPWarLosses::CampaignPercent(0, 5, 18, false, false) == 100);
	assert(SPWarLosses::CampaignPercent(4, 5, 18, true, false) == 100);
	assert(SPWarLosses::CampaignPercent(4, 10, 18, false, true) == 100);
}
