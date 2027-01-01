// Names of rivers, mountain ranges and waters in the world view. The plot-table cache is independent of camera and fog.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <memory>
#include "map_places.h"
#include "water_areas.h"
#include "river_text.h"
#include "c5r/fow/fow.h"
#include "c5r/heightfield/heightfield.h"

namespace SrvFeed { struct PlotRecord; struct MapNaming; struct WaterNaming; }

namespace srvextras { namespace rivers {

struct View
{
	const c5r::heightfield::HeightGrid& grid;
	const c5r::fow::PlotState* states;
	const float* viewProj;  // row vectors, view 0
	unsigned width, height; // pixels
};

// The names of one kind: the option's value (0 none, 1 Chinese, 2 English) and what the feed knows of them, null = none.
template<class Naming> struct Names
{
	int option = 0;
	std::shared_ptr<const Naming> naming;
	bool operator==(const Names& o) const { return option == o.option && naming == o.naming; }
};

struct AllNames
{
	Names<SrvFeed::MapNaming> rivers, ranges;
	Names<SrvFeed::WaterNaming> waters;
	bool operator==(const AllNames& o) const { return rivers == o.rivers && ranges == o.ranges && waters == o.waters; }
};

class Layout
{
public:
	// key changes on every reread of the fog scene's plot table, not just on a reload.
	void update(const SrvFeed::PlotRecord* plots, uint32_t key, unsigned w, unsigned h, bool wrapX, const AllNames& names);
	// Once per frame, 'now' in seconds from any steady clock. A name belongs to a spot on its path and moves with
	// the land. When the camera rests and a clearly more central place is free, it fades out and in again there.
	void place(const View& view, double now, std::vector<Glyph>& out);
	size_t count() const { return m_places.size(); }

private:
	struct Label
	{
		size_t path = 0, anchor = 0;                // path of the place and its corner under the middle of the name
		float growth = 0;                           // 0 plain .. 1 largest, fixed while the name stays in its place
		bool shown = false, leaving = false;        // leaving: fading out, to move
		bool vertical = false, clipped = false, large = false;
		float alpha = 0, off = 0;                   // off: distance from the middle of the view
		float x = 0, y = 0;                         // where the camera last moved the name to, in pixels
		double rest = 0;                            // since when it has been there
		size_t index = 0;                           // first glyph in this frame
	};

	uint32_t m_key = 0;
	unsigned m_w = 0, m_h = 0;
	bool m_wrap = false;
	AllNames m_names;
	std::vector<uint8_t> m_bits, m_mountain;
	std::vector<waters::Plot> m_water;
	std::vector<Place> m_places;   // the first ones choose their spots first
	std::vector<Label> m_labels;   // one per place
	double m_time = -1;            // of the last place(), -1 before the first on this map
};

}}  // namespace srvextras::rivers
