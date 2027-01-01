// River names in the world view. The plot-table cache is independent of camera and fog.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <memory>
#include "river_paths.h"
#include "river_text.h"
#include "c5r/fow/fow.h"
#include "c5r/heightfield/heightfield.h"

namespace SrvFeed { struct PlotRecord; struct MapNaming; }

namespace srvextras { namespace rivers {

struct View
{
	const c5r::heightfield::HeightGrid& grid;
	const c5r::fow::PlotState* states;
	const float* viewProj;  // row vectors, view 0
	unsigned width, height; // pixels
};

class Layout
{
public:
	// key changes on every reread of the fog scene's plot table, not just on a reload. naming: the feed's, null = none.
	void update(const SrvFeed::PlotRecord* plots, uint32_t key, unsigned w, unsigned h, bool wrapX,
	            const std::shared_ptr<const SrvFeed::MapNaming>& naming, bool english);
	// Once per frame, 'now' in seconds from any steady clock. A name belongs to a place on its river and moves with
	// the land. When the camera rests and a clearly more central place is free, it fades out and in again there.
	void place(const View& view, double now, std::vector<Glyph>& out);
	size_t count() const { return m_rivers.size(); }

private:
	struct Label
	{
		size_t anchor = 0;                          // river corner under the middle of the name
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
	bool m_wrap = false, m_english = false;
	std::vector<uint8_t> m_bits;
	std::shared_ptr<const SrvFeed::MapNaming> m_naming;
	std::vector<River> m_rivers;
	std::vector<Label> m_labels;   // one per river
	double m_time = -1;            // of the last place(), -1 before the first on this map
};

}}  // namespace srvextras::rivers
