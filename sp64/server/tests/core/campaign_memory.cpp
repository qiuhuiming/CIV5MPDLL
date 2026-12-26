// Standalone tests for per-player siege history and its fixed save payload.
#include <cassert>
#include "../../../../CvGameCoreDLL_Expansion2/SPCampaignMemory.h"

struct IntStream
{
	int words[SPCampaignMemory::SITES * (2 + SPCampaignMemory::MAX_LOSSES)];
	int read, written;
	void operator<<(int value) { words[written++] = value; }
	void operator>>(int& value) { assert(read < written); value = words[read++]; }
};

static void Capture(SPCampaignMemory& from, SPCampaignMemory& to, int plot, int turn)
{
	from.Transfer(plot, turn, false, true);
	to.Transfer(plot, turn, true, true);
}

int main()
{
	SPCampaignMemory a, b, c;
	a.Reset();
	b.Reset();
	c.Reset();
	const int p = 0;
	assert(a.Reversals(p, 0) == 0 && a.LossAge(p, 0) > 10);

	// A takes B's city, C takes it from A, B takes it from C. A's
	// experience persists even though it was not involved in the last fight.
	Capture(b, a, p, 10);
	Capture(a, c, p, 10);
	Capture(c, b, p, 10);
	assert(a.Reversals(p, 10) == 1 && a.LossAge(p, 10) == 0);
	assert(b.Reversals(p, 10) == 0 && c.Reversals(p, 10) == 1);
	a.Transfer(p, 10, false, true); // Duplicate loss is not a new reversal.
	assert(a.Reversals(p, 10) == 1);
	Capture(b, a, p, 10);
	Capture(a, b, p, 10);
	assert(a.Reversals(p, 10) == 2);
	assert(a.Reversals(1, 10) == 0 && a.LossAge(1, 10) > 10);

	// Save after taking it again. Restore both pressure and pending capture.
	Capture(b, a, p, 11);
	IntStream stream = {};
	a.Write(stream);
	assert(stream.written == SPCampaignMemory::SITES * 5);
	a.Reset();
	assert(a.Reversals(p, 11) == 0);
	a.Read(stream);
	assert(stream.read == stream.written && a.Reversals(p, 11) == 2);
	Capture(a, c, p, 13);
	assert(a.Reversals(p, 13) == 3);
	assert(a.CampaignPercent(p, 13, false) < a.CampaignPercent(p, 13, true));
	assert(a.CampaignPercent(p, 13, false) < a.CampaignPercent(p, 17, false));
	assert(a.Reversals(p, 19) == 3 && a.Reversals(p, 20) == 1);
	assert(a.LossAge(p, 20) == 7);
	assert(a.Reversals(p, 23) == 0 && a.LossAge(p, 23) > 10);
	assert(a.CampaignPercent(p, 23, false) == 100);

	// Gifts, liberation, losses of long-held cities, and saturation.
	a.Transfer(p, 24, true, true);
	a.Transfer(p, 24, false, false);
	a.Transfer(p, 25, true, false);
	a.Transfer(p, 25, false, true);
	assert(a.Reversals(p, 25) == 0);
	a.Transfer(p, 26, true, true);
	a.Transfer(p, 29, false, true);
	assert(a.Reversals(p, 29) == 0);
	for(int i = 0; i < 5; ++i)
	{
		a.Transfer(p, 30, true, true);
		a.Transfer(p, 30, false, true);
	}
	assert(a.Reversals(p, 30) == 3);
	// An expired conquest without an actual loss is recycled first.
	for(int i = 1; i < SPCampaignMemory::SITES; ++i)
		a.Transfer(i, 31, true, true);
	a.Transfer(99, 34, true, true);
	assert(a.Reversals(p, 34) == 3);
	assert(a.Find(99) >= 0);
}
