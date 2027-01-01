// SPDX-License-Identifier: GPL-3.0-or-later
#include "extras/mountain_ranges.h"
#include "feed/srv_feed.h"
#include <algorithm>
#include <cassert>
#include <set>

using namespace srvextras::rivers;

namespace {
const int W = 20, H = 12;

std::vector<uint8_t> Map(std::initializer_list<std::pair<int, int>> mountains)
{
	std::vector<uint8_t> m(W * H);
	for(auto& p : mountains) m[p.second * W + p.first] = 1;
	return m;
}

// The line has no gaps, runs through mountains between its two extra plots, and names the plots that it crosses.
void Check(const Range& range, const std::vector<uint8_t>& mountain, bool wrapX)
{
	const auto& e = range.ridge;
	assert(e.size() % 3 == 0 && e.size() >= 9);
	for(size_t i = 0; i < e.size(); ++i)
	{
		if(i)
			assert(e[i].a.q3 == e[i-1].b.q3 && e[i].a.r3 == e[i-1].b.r3);
		const int dq = e[i].b.q3 - e[i].a.q3, dr = e[i].b.r3 - e[i].a.r3;
		assert(std::max({std::abs(dq), std::abs(dr), std::abs(dq + dr)}) == 1);
		if(i % 3 == 0 && i >= 3)
		{
			assert(e[i].plot == e[i].neighbor && mountain[e[i].plot]);
			const int r = e[i].a.r3 / 3, x = e[i].a.q3 / 3 + (r >> 1);
			assert(r * W + (wrapX ? (x + W) % W : x) == e[i].plot);
		}
	}
	assert(mountain[e[e.size()/2].plot] && range.plots[0] == e[e.size()/2].plot);
	for(int plot : range.plots) assert(mountain[plot]);
	assert(std::set<int>(range.plots.begin(), range.plots.end()).size() == range.plots.size());
}

std::vector<Range> Ranges(const std::vector<uint8_t>& mountain, bool wrapX = false)
{
	auto ranges = TraceRanges(W, H, wrapX, mountain);
	for(const Range& r : ranges) Check(r, mountain, wrapX);
	return ranges;
}

void Smallest()
{
	assert(Ranges(Map({})).empty());
	assert(Ranges(Map({{5, 4}, {6, 4}})).empty());           // two
	assert(Ranges(Map({{5, 4}, {7, 4}, {9, 4}})).empty());   // three, apart
	const auto row = Ranges(Map({{5, 4}, {6, 4}, {7, 4}}));
	assert(row.size() == 1 && row[0].plots.size() == 3 && row[0].ridge.size() == 12 && row[0].plots[0] == 4 * W + 6);
	const auto cluster = Ranges(Map({{5, 4}, {6, 4}, {5, 5}}));   // all three touch each other
	assert(cluster.size() == 1 && cluster[0].plots.size() == 3 && cluster[0].ridge.size() == 9);
	// The neighbours of an odd row lie one column further east: (5,5) touches (5,4) and (6,4), not (4,4).
	assert(Ranges(Map({{4, 4}, {5, 5}, {6, 5}})).empty());
	assert(Ranges(Map({{6, 4}, {5, 5}, {6, 6}})).size() == 1);
}

void Order()
{
	// A long range with a side arm, and a smaller one. The line follows the longest way.
	const auto r = Ranges(Map({{1, 1}, {2, 1}, {3, 1}, {10, 6}, {11, 6}, {12, 6}, {13, 6}, {14, 6}, {15, 6}, {12, 7}}));
	assert(r.size() == 2 && r[0].plots.size() == 7 && r[1].plots.size() == 3);
	assert(r[0].ridge.size() == 3 * (5 + 2));
	// Every plot a mountain, also at the edges of the map.
	assert(Ranges(std::vector<uint8_t>(W * H, 1)).size() == 1);
	assert(Ranges(std::vector<uint8_t>(W * H, 1), true).size() == 1);
}

void Wrapping()
{
	const auto m = Map({{18, 4}, {19, 4}, {0, 4}, {1, 4}});
	assert(Ranges(m).empty());
	const auto r = Ranges(m, true);
	assert(r.size() == 1 && r[0].ridge.size() == 3 * (3 + 2));
	std::vector<uint8_t> belt(W * H);
	std::fill(belt.begin() + 4 * W, belt.begin() + 5 * W, 1);
	assert(Ranges(belt, true).size() == 1);   // around the world
}

void Names()
{
	SrvFeed::MapNaming n;
	n.maxDistance = 5;
	n.homes.resize(1);
	n.homes[0].plot = 6 * W + 9;
	n.homes[0].names = {{L"a1", L"en a1"}, {L"a2", L"en a2"}};
	n.general = {{L"x1", L"en x1"}};
	const auto m = Map({{1, 1}, {2, 1}, {3, 1}, {10, 6}, {11, 6}, {12, 6}, {13, 6}, {10, 9}, {11, 9}, {12, 9}, {17, 1}, {18, 1}, {19, 1}});
	auto r = Ranges(m);
	assert(r.size() == 4);
	NameRanges(r, W, H, false, n, false);
	assert(r[0].name == L"a1");   // the largest one near the home
	std::set<std::wstring> names;
	for(const Range& range : r)
	{
		names.insert(range.name);
		if(range.plots[0] / W == 9) assert(range.name == L"a2");
	}
	assert(names.size() == 4 && names.count(L"x1") && names.count(L"1\u53f7\u5c71\u8109"));
	NameRanges(r, W, H, false, n, true);
	assert(r[0].name == L"en a1" && r[2].name == L"Range 1");
}
}  // namespace

int main()
{
	assert(TraceRanges(0, 1, false, {}).empty() && TraceRanges(3, 1, false, {1, 1}).empty());
	Smallest();
	Order();
	Wrapping();
	Names();
}
