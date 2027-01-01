// River names in the world view. The plot-table cache is independent of camera and fog.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "river_paths.h"
#include "river_text.h"
#include "c5r/fow/fow.h"
#include "c5r/heightfield/heightfield.h"

namespace SrvFeed { struct PlotRecord; }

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
	// key changes on every reread of the fog scene's plot table, not just on a reload.
	void update(const SrvFeed::PlotRecord* plots, uint32_t key, unsigned w, unsigned h, bool wrapX, bool english);
	void place(const View& view, std::vector<Glyph>& out) const;
	size_t count() const { return m_rivers.size(); }

private:
	uint32_t m_key = 0;
	unsigned m_w = 0, m_h = 0;
	bool m_wrap = false, m_english = false;
	std::vector<uint8_t> m_bits;
	std::vector<River> m_rivers;
};

}}  // namespace srvextras::rivers
