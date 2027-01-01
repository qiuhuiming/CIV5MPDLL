// Portable, synthetic scene. No Windows SDK, Civ installation or captured assets.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "extras/river_layout.h"
#include "feed/srv_feed.h"
#include <cassert>
#include <cstdio>
#include <algorithm>

using namespace srvextras::rivers;
using c5r::fow::PlotState;
using c5r::heightfield::HeightGrid;

// The production sampling module links WIC. These fixtures use a flat surface.
namespace c5r { namespace heightfield {
float heightAtSample(const HeightGrid&, int, int) { return 0; }
}}

namespace {
const int W = 16, H = 10;
struct Scene
{
	HeightGrid grid;
	SrvFeed::PlotRecord plots[W*H] = {};
	PlotState fog[W*H] = {};
	float vp[16] = {};
	Layout layout;
	std::vector<Glyph> letters;

	Scene(bool wrap = false)
	{
		grid.wrapX = wrap;
		grid.mapW = W + c5r::heightfield::marginCols(wrap);
		grid.mapH = H + 4;
		grid.samplesX = 64 * grid.mapW;
		grid.samplesY = 64 * grid.mapH;
		grid.h.resize(grid.samplesX * grid.samplesY);
		grid.ox = float(grid.samplesX)/2;
		grid.oy = float(grid.samplesY)/2 * grid.sy;
		grid.hexToWorld[0] = grid.hexToWorld[5] = 64;
		grid.hexToWorld[4] = 32;
		grid.hexToWorld[12] = wrap ? 32 : 160;
		grid.hexToWorld[13] = 128;
		vp[0] = 2.0f / 1024;
		vp[5] = 2.0f / 576;
		vp[14] = 0.5f;
		vp[15] = 1;
		for(auto& p : plots) p.known = SrvFeed::kPlotKnownRiverEdges;
	}

	void draw(unsigned key = 1, bool english = false)
	{
		layout.update(plots, key, W, H, grid.wrapX, english);
		layout.place({grid, fog, vp, 1536, 864}, letters);
	}

	void bend()
	{
		// An eastbound river drops two rows, then climbs three and levels out.
		for(int x = 0; x < 4; ++x) plots[6*W+x].riverEdges = 6;
		plots[6*W+4].riverEdges = 4;
		plots[5*W+3].riverEdges = 1;
		plots[5*W+4].riverEdges = 4;
		plots[4*W+4].riverEdges = 1;
		for(int x = 5; x < 8; ++x) plots[4*W+x].riverEdges = 6;
		plots[4*W+7].riverEdges |= 1;
		plots[5*W+7].riverEdges = 3;
		plots[6*W+8].riverEdges = 3;
		plots[7*W+8].riverEdges = 2;
		for(int x = 9; x < 15; ++x) plots[7*W+x].riverEdges = 6;
	}

	void dump() const
	{
		std::vector<uint8_t> bits;
		for(auto& p : plots) bits.push_back(p.riverEdges);
		for(const auto& r : Trace(W, H, grid.wrapX, bits))
		{
			printf("river");
			auto point = [](Corner c) {
				printf(" %.2f %.2f", 48.0 + 32*c.q3 + 16*c.r3, 432 - 0.866*(32*c.r3 - 480));
			};
			point(r.edges.front().a);
			for(auto& e : r.edges) point(e.b);
			printf("\n");
		}
		for(const auto& g : letters)
			printf("glyph %d %.2f %.2f %.3f %.2f %.2f\n", int(g.ch), g.x, g.y, g.angle, g.size, g.opacity);
	}
};

void Bend()
{
	Scene s;
	s.bend();
	s.draw();
	assert(s.layout.count() == 1 && s.letters.size() >= 2);
	const auto original = s.letters;
	assert(std::abs(original.front().angle - original.back().angle) > 0.25f);
	for(size_t i = 1; i < original.size(); ++i)
	{
		const auto& a = original[i-1];
		const auto& b = original[i];
		assert(b.x > a.x && b.angle > -1.6f && b.angle < 1.6f);
		assert(std::hypot(b.x-a.x, b.y-a.y) > b.size);
	}
	s.vp[12] += 0.03125f;
	s.draw();
	assert(s.letters.size() == original.size());
	for(size_t i = 0; i < original.size(); ++i)
		assert(s.letters[i].ch == original[i].ch && std::abs(s.letters[i].x-original[i].x-24) < 0.1f);
	s.draw(1, true);
	assert(!s.letters.empty() && s.letters[0].ch < 128);
	s.vp[15] = -1;
	s.draw();
	assert(s.letters.empty());
	s.vp[15] = 1;
	s.vp[0] *= 0.05f;
	s.vp[5] *= 0.05f;
	s.draw();
	assert(s.letters.empty());
}

void Clipped()
{
	Scene s;
	s.bend();
	s.draw();
	const auto original = s.letters;
	// Clip the far end of the river, retaining the bend and label.
	s.vp[12] = 0.5f;
	s.draw();
	assert(s.letters.size() == original.size());
	for(size_t i = 0; i < original.size(); ++i)
		assert(std::abs(s.letters[i].x-original[i].x-384) < 0.1f);
}

void Fog()
{
	Scene s;
	for(int x = 1; x < W-1; ++x) s.plots[5*W+x].riverEdges = 6;
	s.draw();
	const auto visible = s.letters;
	assert(!visible.empty());
	for(auto& state : s.fog) state = PlotState::Unexplored;
	s.draw();
	assert(s.letters.empty());
	// Revealing a single bank or a few disconnected edges must not bridge the gap.
	for(int x = 0; x < W; ++x)
	{
		s.fog[5*W+x] = PlotState::Seen;
		if(x%3 == 0) s.fog[4*W+x] = PlotState::Seen;
	}
	s.draw();
	assert(s.letters.empty());
	for(int x = 0; x < W; ++x) s.fog[4*W+x] = x < 6 ? PlotState::Seen : PlotState::Unexplored;
	s.draw();
	assert(s.letters.size() == visible.size());
	for(size_t i = 0; i < visible.size(); ++i)
		assert(s.letters[i].ch == visible[i].ch && s.letters[i].x < 6*96);
	for(auto& plot : s.plots) plot.known = 0;
	s.draw(2);
	assert(s.layout.count() == 0 && s.letters.empty());
	for(auto& plot : s.plots) plot.known = SrvFeed::kPlotKnownRiverEdges;
	s.draw(3);
	assert(!s.letters.empty());
	s.layout.place({s.grid, nullptr, s.vp, 1536, 864}, s.letters);
	assert(s.letters.empty());
}

void Seam()
{
	Scene s(true);
	for(int x : {14,15,0,1}) s.plots[6*W+x].riverEdges = 6;
	for(float shift : {-1.0f, 1.0f})
	{
		s.vp[12] = shift;
		s.draw();
		assert(s.layout.count() == 1 && !s.letters.empty());
		for(const auto& g : s.letters) assert(std::abs(g.x - 768) < 150);
	}
}
} // namespace

int main(int argc, char**)
{
	{
		// The optional dump emits projected river corners and glyph poses for a preview.
		Scene s;
		s.bend();
		s.plots[6*W+3].riverEdges |= 1;
		s.plots[7*W+3].riverEdges = 3;
		s.plots[8*W+4].riverEdges = 2;
		s.plots[8*W+5].riverEdges = 6;
		s.plots[6*W+11].riverEdges = 3;
		s.plots[5*W+10].riverEdges = 3;
		s.plots[4*W+10].riverEdges = 1;
		s.plots[4*W+11].riverEdges = 6;
		s.draw(1, argc > 2);
		assert(s.layout.count() == 3 && s.letters.size() >= 6);
		if(argc > 1)
		{
			s.dump();
			return 0;
		}
	}
	Bend();
	Clipped();
	Fog();
	Seam();
}
