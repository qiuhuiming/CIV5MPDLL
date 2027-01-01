// Mountain ranges: three or more connected mountain plots.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "river_paths.h"

namespace SrvFeed { struct MapNaming; }

namespace srvextras { namespace rivers {

const size_t kSmallestRange = 3;

struct Range
{
	std::vector<Edge> ridge;   // three edges for each step between two plots, and one plot further at both ends
	std::vector<int> plots;    // the middle of the ridge first, then the nearest to it
	std::wstring name;         // given by NameRanges
};

// mountain[y*w+x] != 0. Largest first. No DLL, graphics, locale or simulation RNG dependencies.
std::vector<Range> TraceRanges(int w, int h, bool wrapX, const std::vector<uint8_t>& mountain);
// A name for each range of TraceRanges' result (map_naming.h), the largest first. A number when the names are used up.
void NameRanges(std::vector<Range>& ranges, int w, int h, bool wrapX, const SrvFeed::MapNaming& naming, bool english);

}}  // namespace srvextras::rivers
