#include "../../../../CvGameCoreDLL_Expansion2/SPAssaultWave.h"
#include <cassert>

int main()
{
	SPAssaultWave w = {};
	assert(w.Advance(40, true) && w.Commit(25, 15, 90));
	assert(!w.Extract(40, 2, 1));
	w.stretch = 2;
	assert(w.Size() == 2 && w.Advance(75, true));
	++w.staged;
	assert(!w.Advance(75, true));
	assert(w.Commit(35, 15, 90));
	++w.queued;
	assert(w.Commit(35, 15, 75));
	++w.queued;
	assert(!w.Commit(90, 15, 60));
	assert(w.Commit(25, 60, 60));
	// Reset series counters, but remember a dispatched wave this turn.
	w.queued = w.staged = 0;
	w.sent = true;
	assert(!w.Commit(90, 25, 30));
	assert(w.Commit(30, 25, 25) && w.Commit(10, 0, 1));
	assert(!w.Commit(0, 30, 1));
	assert(w.Advance(80, false) && !w.Advance(50, false));
	w.sent = false;
	w.pressure = 2;
	assert(w.Size() == 1 && !w.Advance(80, true));
	assert(!w.Commit(44, 25, 50) && w.Commit(60, 25, 50));
	assert(w.Relieve(70, 2, 1) && !w.Relieve(70, 3, 1));
	assert(w.Extract(50, 3, 1) && !w.Extract(60, 2, 1));
	assert(!w.Relieve(30, 0, 0) && !w.Extract(35, 0, 0));
	w.pressure = 3;
	w.stretch = 0;
	assert(w.Size() == 1 && !w.Commit(30, 20, 80));
	assert(w.ReliefReady(60, 80, false, true));
	assert(w.ReliefReady(70, 95, true, false));
	assert(!w.ReliefReady(70, 88, false, true));
	assert(!w.ReliefReady(60, 95, false, false));
	return 0;
}
