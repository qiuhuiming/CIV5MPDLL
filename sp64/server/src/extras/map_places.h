// A named place of the world map: a river, a mountain range or a water. Layout (river_layout.h) puts one name on each.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "river_paths.h"

namespace srvextras { namespace rivers {

// How the names of one kind look. Sizes are in em, the height of a letter.
struct Style
{
	bool earth;              // brown letters, otherwise blue
	float largest;           // pixels per em in 1080p, before the emphasis of long places
	float beside;            // distance of the letters from the path, 0 on it
	float pitch;             // step of the path times this = step of a river, a side of a plot
	float gap, gapPitch;     // distance between Chinese letters: in em, and in steps of a river
	float spread;            // extra distance between the letters at full growth
	int smoothing;           // passes over the path on the screen
	size_t margin;           // the middle of a name keeps this many edges from the ends, or takes the middle of the path
	size_t shortest, longest;   // explored edges: no growth up to the first, all of it from the second
};

extern const Style kRiverStyle, kRangeStyle, kWaterStyle;

struct Place
{
	const Style* style = &kRiverStyle;
	std::wstring name;                       // none: nothing is drawn
	bool english = false;
	// The name goes on the best spot of any path. Each edge needs 'plot' and 'neighbor' explored, which may be the same.
	std::vector<std::vector<Edge>> paths;
	std::vector<int> plots;                  // all of the place, where a part must be explored first:
	size_t needed = 0;                       // that many of 'plots'
	float growth = -1;                       // 0 plain .. 1 largest letters, -1 from the explored length of the path
};

}}  // namespace srvextras::rivers
