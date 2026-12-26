#include "../../../../CvGameCoreDLL_Expansion2/SPAssaultMarch.h"
#include <cassert>

int main()
{
	using namespace SPAssaultMarch;
	assert(Safe(800, 0, 800, false, false));
	assert(!Safe(1200, 0, 800, false, false));
	assert(Safe(1200, 0, 800, true, false));
	assert(Safe(1200, 0, 800, false, true));
	assert(!Safe(2700, 1500, 800, true, true));
	assert(Safe(2000, 2100, 800, false, false));
	assert(Score(1, 1, true, false, 80) > Score(1, 1, false, true, 0));
	assert(Score(1, 1, false, false, 80) > Score(2, 1, true, true, 0));
	assert(Score(3, 1, false, true, 80) > Score(2, 1, false, false, 0));
	assert(Score(2, 2, true, false, 20) > Score(2, 2, true, false, 70));
	return 0;
}
