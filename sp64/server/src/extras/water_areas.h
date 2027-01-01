// The lakes, bays, seas and oceans of a map. No DLL, graphics, locale or simulation RNG dependencies.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#include <string>
#include <vector>
#include "river_paths.h"

namespace SrvFeed { struct WaterNaming; }

namespace srvextras { namespace waters {

enum class Plot : uint8_t { Land, Water, Ice };
enum class Kind : uint8_t { Lake, Bay, Sea, Ocean };

struct Area
{
	Kind kind;
	std::vector<int> plots;            // row-major, the middle of the water first
	std::vector<std::vector<rivers::Edge>> lines;   // where the name can stand: straight, over plot centres, steps of a third of a plot
};

// plots: the full map, w x h, row 0 in the south, odd rows half a plot to the east.
// - Lake: water with land all around, kLakeMin to kLakeMax plots. A larger one is a sea.
// - Bay: kBayMin to kBayMax plots with land on three quarters of the horizon and one mouth. With two mouths it is a
//   strait, which gets no name. A water of less than kOceanMin plots in all has no bays.
// - Sea, ocean: what is left, cut where it narrows to less than kNarrow of the smaller part's width.
//   kOceanMin plots make an ocean. Less than kSeaMin plots, or nowhere kSeaDepth plots from the shore, get no name.
// The largest of each kind come first.
const int kLakeMin = 4, kLakeMax = 40;
const int kBayMin = 5, kBayMax = 40;
const int kSeaMin = 20, kSeaDepth = 3, kOceanMin = 300;
const float kNarrow = 0.6f;
std::vector<Area> Find(int w, int h, bool wrapX, const std::vector<Plot>& plots);

// One name for each area, in the order of Find, empty when there are not enough. Lakes, bays and seas belong to the civilization
// that starts nearest. Oceans take the general names from the first one on, the largest ocean first. The largest one with its
// middle in the northern or southern kPolar of the map gets the name for that end.
const float kPolar = 0.25f;
std::vector<std::wstring> Name(const std::vector<Area>& areas, int w, int h, bool wrapX, const SrvFeed::WaterNaming& naming,
                               bool english);

}}  // namespace srvextras::waters
