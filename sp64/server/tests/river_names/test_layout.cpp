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
	std::shared_ptr<const SrvFeed::MapNaming> naming;
	AllNames names;   // ranges only when a test asks for them
	std::vector<Glyph> letters;
	double now = 0;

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

	// One frame, or a pause of 'seconds' before it.
	void draw(unsigned key = 1, bool english = false, double seconds = 1.0/60)
	{
		now += seconds;
		layout.update(plots, key, W, H, grid.wrapX, names.ranges.option ? names : AllNames{{english ? 2 : 1, naming}, {}, {}});
		layout.place({grid, fog, vp, 1536, 864}, now, letters);
	}

	void rest(double seconds) { for(int i = 0; i < seconds*60; ++i) draw(); }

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
	s.vp[13] = -0.3f;   // one of the bends in the middle of the view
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
	s.layout.place({s.grid, nullptr, s.vp, 1536, 864}, s.now, s.letters);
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

float Middle(const std::vector<Glyph>& letters)
{
	float x = 0;
	for(const auto& g : letters) x += g.x / letters.size();
	return x;
}

void Straight(Scene& s, int from, int to)
{
	for(int x = from; x < to; ++x) s.plots[5*W+x].riverEdges = 6;
}

void Length()
{
	// The same name on a short and a long river, both with room to spare.
	float size[2], gap[2];
	for(int i = 0; i < 2; ++i)
	{
		Scene s;
		Straight(s, i ? 0 : 6, i ? W : 10);
		s.draw();
		assert(s.letters.size() >= 2);
		size[i] = s.letters[0].size;
		gap[i] = std::hypot(s.letters[1].x - s.letters[0].x, s.letters[1].y - s.letters[0].y);
	}
	assert(size[1] > size[0]*1.2f && size[1] < size[0]*1.35f);
	assert(gap[1]/size[1] > gap[0]/size[0]*1.1f);

	// Hidden parts of a river must not show in its lettering.
	Scene s;
	Straight(s, 0, W);
	for(int y = 0; y < H; ++y)
		for(int x = 0; x < W; ++x)
			if(x < 6 || x > 9) s.fog[y*W+x] = PlotState::Unexplored;
	s.draw();
	assert(!s.letters.empty() && std::abs(s.letters[0].size - size[0]) < 0.01f);
}

void Centre()
{
	Scene s;
	Straight(s, 0, W);
	s.vp[12] = 0.6f;
	s.draw();
	assert(std::abs(Middle(s.letters) - 768) < 100 && s.letters[0].opacity > 0.9f);

	// The camera moves: the name moves with the land, at full strength, also over the edge of the view.
	auto last = s.letters;
	for(int i = 0; i < 65; ++i)
	{
		s.vp[12] -= 0.015625f;   // 12 pixels
		s.draw();
		assert(s.letters.size() == last.size());
		for(size_t k = 0; k < last.size(); ++k)
			assert(std::abs(s.letters[k].x - last[k].x + 12) < 0.1f && s.letters[k].opacity > 0.9f);
		last = s.letters;
	}
	assert(last[0].x < 0 && last.back().x > 0);

	// It rests: the name fades out in place, and in again near the middle. It never moves while visible.
	int moves = 0;
	for(int i = 0; i < 90; ++i)
	{
		s.draw();
		assert(s.letters.size() == last.size());
		if(std::abs(s.letters[0].x - last[0].x) > 0.1f)
		{
			++moves;
			assert(i >= 17 && last[0].opacity < 0.1f && s.letters[0].opacity < 0.1f);
		}
		last = s.letters;
	}
	assert(moves == 1 && std::abs(Middle(last) - 768) < 100 && last[0].opacity > 0.9f);

	// A short pan keeps the name near enough to the middle: it stays in its place.
	s.vp[12] += 0.3f;
	s.draw();
	last = s.letters;
	s.rest(2);
	assert(std::abs(s.letters[0].x - last[0].x) < 0.1f && s.letters[0].opacity > 0.9f);

	// A jump of the camera far along the river puts the name in the new view.
	s.vp[12] = 0.9f;
	s.draw();
	s.rest(1);
	assert(!s.letters.empty() && s.letters[0].x > 691 && Middle(s.letters) < 1000);   // the river begins at 691
}

void Zoom()
{
	// The view grows until the name no longer fits its river: it fades out on its piece of land and never jumps there.
	Scene s;
	Straight(s, 3, 9);
	auto n = std::make_shared<SrvFeed::MapNaming>();
	n->general = {{L"\u4e00\u4e8c\u4e09\u56db\u4e94\u516d\u4e03\u516b\u4e5d\u5341", L"Long"}};
	s.naming = n;
	s.draw();
	assert(s.letters.size() == 10);
	auto last = s.letters;
	bool gone = false;
	for(int i = 0; i < 120; ++i)
	{
		s.vp[0] *= 0.99f;
		s.vp[5] *= 0.99f;
		s.draw();
		if(s.letters.empty())
		{
			assert(last[0].opacity < 0.1f);
			gone = true;
			break;
		}
		assert(s.letters.size() == last.size());
		const float middle = 768 + (Middle(last) - 768) * 0.99f;
		assert(std::abs(Middle(s.letters) - middle) < 1.5f);
		assert(last[0].opacity - s.letters[0].opacity < 0.1f);
		last = s.letters;
	}
	assert(gone);
}

void Apart()
{
	// Two rivers side by side: names keep their distance while the camera moves and after they settle.
	Scene s;
	Straight(s, 0, W);
	for(int x = 2; x < 13; ++x) s.plots[6*W+x].riverEdges = 6;
	for(int i = 0; i < 200; ++i)
	{
		if(i % 100 < 40) s.vp[12] += i < 100 ? 0.02f : -0.04f;
		s.draw();
		for(size_t a = 0; a < s.letters.size(); ++a)
			for(size_t b = 0; b < a; ++b)
				assert(std::hypot(s.letters[a].x-s.letters[b].x, s.letters[a].y-s.letters[b].y) > 0.9f*s.letters[a].size);
	}
	assert(s.layout.count() == 2 && s.letters.size() >= 4);
}

// Ranges on a map without rivers, all with one long name, seen with 'zoom' (1: 96 pixels for a plot).
struct Mountains : Scene
{
	Mountains(std::vector<std::pair<int, int>> plotsXY, float zoom = 1, const wchar_t* name = L"\u559c\u9a6c\u62c9\u96c5\u5c71\u8109", bool wrap = false) : Scene(wrap)
	{
		for(auto& p : plots) { p.known |= 1; p.plotType = 3; }
		for(auto& p : plotsXY) plots[p.second*W + p.first].plotType = 0;
		auto n = std::make_shared<SrvFeed::MapNaming>();
		n->general = {{name, L"Himalayas"}};
		names.ranges = {1, n};
		vp[0] *= zoom;
		vp[5] *= zoom;
	}

	// The centre of a plot on the screen.
	float x(int px, int py) const { return 768 * (1 + vp[0] * ((px + 0.5f*(py & 1)) * 64 + grid.hexToWorld[12] - grid.ox)+ vp[12]); }
	float y(int py) const { return 432 * (1 - vp[5] * ((py * 64 + 128) * grid.sy - grid.oy) - vp[13]); }
	float middleY() const { float sum = 0; for(auto& g : letters) sum += g.y / letters.size(); return sum; }
};

void Range()
{
	// The smallest ranges hold a whole name, in brown, over the mountains.
	const std::vector<std::vector<std::pair<int, int>>> shapes = {
		{{6, 5}, {7, 5}, {8, 5}}, {{6, 5}, {7, 5}, {6, 6}}, {{6, 4}, {6, 5}, {7, 6}}, {{7, 4}, {6, 5}, {7, 6}}, {{6, 5}, {7, 5}, {7, 4}}};
	for(auto& shape : shapes)
	{
		Mountains s(shape, 1.4f);
		s.draw();
		assert(s.layout.count() == 1 && s.letters.size() == 6);
		float cx = 0, cy = 0;
		for(auto& p : shape) { cx += s.x(p.first, p.second) / 3; cy += s.y(p.second) / 3; }
		const float plot = 96 * 1.4f;
		assert(std::abs(Middle(s.letters) - cx) < 0.6f*plot && std::abs(s.middleY() - cy) < 0.6f*plot);
		for(auto& g : s.letters) assert(g.earth && std::hypot(g.x - cx, g.y - cy) < 1.8f*plot);
	}
	// Two mountains are no range. Nor does a range show before three of its mountains are explored.
	Mountains two({{6, 5}, {7, 5}}, 1.4f);
	two.draw();
	assert(two.layout.count() == 0 && two.letters.empty());
	Mountains s({{4, 5}, {5, 5}, {6, 5}, {7, 5}, {8, 5}, {9, 5}}, 1.4f);
	for(int y = 0; y < H; ++y)
		for(int x = 6; x < W; ++x) s.fog[y*W+x] = PlotState::Unexplored;
	s.draw();
	assert(s.letters.empty());
	for(int y = 0; y < H; ++y) s.fog[y*W+6] = s.fog[y*W+7] = PlotState::Seen;
	s.draw(2);
	assert(s.letters.size() == 6);
	for(auto& g : s.letters) assert(g.x < s.x(7, 5) + 0.5f*96*1.4f);   // not over the fog
	// A longer range has larger letters, further apart.
	const float size = s.letters[0].size, gap = s.letters[1].x - s.letters[0].x;
	std::vector<std::pair<int, int>> row;
	for(int x = 1; x < 15; ++x) row.push_back({x, 5});
	Mountains big(row, 1.4f);
	big.draw();
	assert(big.letters.size() == 6 && big.letters[0].size > 1.2f*size && big.letters[1].x - big.letters[0].x > 1.5f*gap);
	// Across the seam of the map, in the copy that the camera sees.
	for(float shift : {-1.4f, 1.4f})
	{
		Mountains seam({{15, 6}, {0, 6}, {1, 6}}, 1.4f, L"\u79e6\u5cad", true);
		seam.vp[12] = shift;
		seam.draw();
		assert(seam.layout.count() == 1 && seam.letters.size() == 2);
	}
}

void Together()
{
	// A river at the foot of a range: both names, in their colours, apart from each other.
	std::vector<std::pair<int, int>> row;
	for(int x = 2; x < 13; ++x) row.push_back({x, 5});
	Mountains s(row);
	Straight(s, 0, W);
	s.names.rivers.option = 1;
	s.draw();
	size_t earth = 0;
	for(size_t a = 0; a < s.letters.size(); ++a)
	{
		earth += s.letters[a].earth;
		for(size_t b = 0; b < a; ++b)
			assert(std::hypot(s.letters[a].x-s.letters[b].x, s.letters[a].y-s.letters[b].y) > 0.9f*s.letters[a].size);
	}
	assert(s.layout.count() == 2 && earth == 6 && s.letters.size() == 9);   // 1号河
	s.names.rivers.option = 0;
	s.draw();
	assert(s.layout.count() == 1 && s.letters.size() == 6);
}

// A lake in a land without mountains or rivers.
struct Waters : Scene
{
	Waters(int x0, int y0, int x1, int y1, float zoom = 1)
	{
		for(auto& p : plots) { p.known |= 1; p.plotType = 2; p.feature = -1; }
		for(int y = y0; y <= y1; ++y)
			for(int x = x0; x <= x1; ++x) plots[y*W+x].plotType = 3;
		auto n = std::make_shared<SrvFeed::WaterNaming>();
		n->lakes.general = {{L"\u6d1e\u5ead\u6e56", L"Lake Dongting"}};
		n->seas.general = {{L"\u91cc\u6d77", L"Caspian Sea"}};
		names.ranges.option = 1;   // none here, but the scene then takes 'names'
		names.waters = {1, n};
		vp[0] *= zoom;
		vp[5] *= zoom;
	}
};

void Water()
{
	Waters lake(5, 4, 8, 6);
	lake.draw();
	assert(lake.layout.count() == 1 && lake.letters.size() == 3 && lake.letters[0].ch == L'\u6d1e');
	for(auto& g : lake.letters) assert(!g.earth && std::abs(g.angle) < 0.01f && std::abs(g.y - lake.letters[0].y) < 0.1f);
	lake.names.waters.option = 2;
	lake.draw();
	assert(lake.letters.size() == 13 && lake.letters[0].ch == L'L');
	// A sea has larger letters, and half of a small one must be explored before it has a name.
	Waters sea(2, 2, 12, 7);
	for(int i = 0; i < W*H; ++i) if(i % W > 5) sea.fog[i] = PlotState::Unexplored;
	sea.draw();
	assert(sea.layout.count() == 1 && sea.letters.empty());
	for(auto& f : sea.fog) f = PlotState::Seen;
	sea.draw(2);
	lake.names.waters.option = 1;
	lake.draw();
	assert(sea.letters.size() == 2 && sea.letters[0].size > lake.letters[0].size);
	// Ice has no name, and neither has water while the option is off.
	for(auto& p : sea.plots) p.feature = 0;
	sea.draw(3);
	assert(sea.layout.count() == 0 && sea.letters.empty());
	lake.names.waters.option = 0;
	lake.draw();
	assert(lake.layout.count() == 0);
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
	Length();
	Centre();
	Zoom();
	Apart();
	Range();
	Together();
	Water();
}
