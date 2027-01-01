// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#include <string>
#include <vector>

namespace srvextras { namespace rivers {

// Exact hex corners, in thirds of a plot in axial coordinates (q = x - floor(y / 2), r = y).
struct Corner
{
	int q3, r3;
};

struct Edge
{
	Corner a, b;         // consecutive edges share b == a, even across the wrap seam
	int plot, neighbor;  // owning plot and opposite bank, row-major, -1 off the map
};

struct River
{
	std::vector<Edge> edges;
	std::wstring name;
};

// bits[y*w+x] = PlotRecord::riverEdges (1 east, 2 south-east, 4 south-west). Trace the full
// map once, then clip each path for the active team's visibility when placing text.
// Returned longest first. No DLL, graphics, locale or simulation RNG dependencies.
std::vector<River> Trace(int w, int h, bool wrapX, const std::vector<uint8_t>& bits, bool english = false);

}}  // namespace srvextras::rivers
