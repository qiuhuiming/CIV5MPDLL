// Names for places on the map: rivers, and whatever else gets a kind in the table MapNames.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#include <string>
#include <vector>

namespace SrvFeed { struct MapNaming; }

namespace srvextras {

// One name for each place, none twice, empty when there are not enough. A place is the plots that it touches, y * w + x (-1: off the map).
// The most important place comes first and has the first choice.
//   1. A place belongs to the nearest home within naming.maxDistance plots and takes the first free one of its names.
//   2. When they are used up, it takes one of the home's group, first those that no home on this map has as its own.
//   3. Every other place takes a general name that no home has as its own. The seed says where in the list the first one starts,
//      so that two maps differ and the same map always has the same names.
std::vector<std::wstring> AssignNames(const std::vector<std::vector<int>>& places, int w, int h, bool wrapX, uint32_t seed,
                                      const SrvFeed::MapNaming& naming, bool english);

}  // namespace srvextras
