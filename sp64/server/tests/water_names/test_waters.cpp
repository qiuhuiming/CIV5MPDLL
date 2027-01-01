// SPDX-License-Identifier: GPL-3.0-or-later
#include "extras/water_areas.h"
#include "feed/srv_feed.h"
#include <algorithm>
#include <cassert>
#include <set>
#include <string>

using namespace srvextras::waters;

namespace {

// '.' land, '~' water, '*' ice. The first line is the north.
struct Drawing
{
	int w, h;
	std::vector<Plot> plots;
	explicit Drawing(const std::vector<std::string>& rows) : w(int(rows[0].size())), h(int(rows.size()))
	{
		for(int y = h - 1; y >= 0; --y)
			for(char c : rows[y])
				plots.push_back(c == '.' ? Plot::Land : c == '*' ? Plot::Ice : Plot::Water);
	}
	std::vector<Area> find(bool wrapX = false) const { return Find(w, h, wrapX, plots); }
};

Drawing Blank(int w, int h, char c) { return Drawing(std::vector<std::string>(h, std::string(w, c))); }

// Fills x0..x1, y0..y1 (y from the south).
void Fill(Drawing& d, int x0, int y0, int x1, int y1, Plot p)
{
	for(int y = y0; y <= y1; ++y)
		for(int x = x0; x <= x1; ++x)
			d.plots[y * d.w + x] = p;
}

size_t Count(const std::vector<Area>& areas, Kind kind)
{
	return std::count_if(areas.begin(), areas.end(), [&](const Area& a) { return a.kind == kind; });
}

void Lakes()
{
	const Drawing d({
		"............",
		".~~~....~~~.",
		"..~.........",
		"............",
		"............",
	});
	const auto areas = d.find();
	assert(areas.size() == 1 && areas[0].kind == Kind::Lake && areas[0].plots.size() == 4);   // three plots are too few
	Drawing big = Blank(20, 20, '.');
	Fill(big, 5, 5, 9, 12, Plot::Water);
	assert(big.find().size() == 1 && big.find()[0].kind == Kind::Lake);   // 40
	Fill(big, 5, 13, 9, 13, Plot::Water);
	assert(big.find().size() == 1 && big.find()[0].kind == Kind::Sea);    // 45
}

void Bays()
{
	// A sea south of a coast with an inlet, and the same inlet open at both ends.
	Drawing d = Blank(30, 24, '.');
	Fill(d, 0, 0, 29, 9, Plot::Water);
	Fill(d, 12, 10, 15, 14, Plot::Water);
	auto areas = d.find();
	assert(Count(areas, Kind::Bay) == 1);
	for(const Area& a : areas)
		if(a.kind == Kind::Bay)
			for(int i : a.plots)
				assert(i / d.w >= 8 && i % d.w >= 11 && i % d.w <= 16);
	Fill(d, 12, 15, 15, 17, Plot::Water);
	Fill(d, 0, 18, 29, 23, Plot::Water);
	assert(Count(d.find(), Kind::Bay) == 0);
}

void Oceans()
{
	// Two basins with a narrow passage are two waters, with a wide one they are one. Across the seam too.
	Drawing d = Blank(60, 26, '.');
	Fill(d, 1, 3, 24, 22, Plot::Water);
	Fill(d, 30, 3, 53, 22, Plot::Water);
	Fill(d, 25, 11, 29, 13, Plot::Water);
	assert(Count(d.find(), Kind::Ocean) == 2);
	Fill(d, 25, 3, 29, 22, Plot::Water);
	assert(Count(d.find(), Kind::Ocean) == 1);

	Drawing around = Blank(40, 24, '~');
	Fill(around, 15, 0, 25, 23, Plot::Land);
	assert(Count(around.find(), Kind::Ocean) == 2);
	const auto one = around.find(true);
	assert(one.size() == 1 && one[0].kind == Kind::Ocean);
	const int x = one[0].plots[0] % 40;
	assert(x <= 4 || x >= 36);   // the middle is at the seam

	// Ice is no place for a name and does not split the water under it from the rest.
	Drawing ice = Blank(40, 20, '~');
	Fill(ice, 0, 16, 39, 19, Plot::Ice);
	for(const Area& a : ice.find())
		for(int i : a.plots)
			assert(ice.plots[i] == Plot::Water);
}

// Every line stays in its water, step by step, and each place of the water is on at most one of them.
void Lines()
{
	Drawing d = Blank(40, 30, '~');
	Fill(d, 10, 5, 20, 20, Plot::Land);
	for(bool wrapX : {false, true})
		for(const Area& a : d.find(wrapX))
		{
			const std::set<int> plots(a.plots.begin(), a.plots.end());
			std::set<int> seen;
			assert(plots.size() == a.plots.size() && !a.lines.empty());
			for(const auto& line : a.lines)
			{
				assert(line.size() % 3 == 2 && seen.insert(line[0].plot).second);
				for(size_t i = 0; i < line.size(); ++i)
				{
					const auto& e = line[i];
					assert(plots.count(e.plot) && plots.count(e.neighbor));
					assert(e.b.q3 - e.a.q3 == 1 && e.b.r3 == e.a.r3);   // wide water: from west to east
					assert(!i || (line[i-1].b.q3 == e.a.q3 && line[i-1].b.r3 == e.a.r3));
					if(i % 3 == 1)
						assert(i + 1 == line.size() || seen.insert(e.neighbor).second);
				}
			}
		}
	// All around the world.
	const Drawing belt = Blank(12, 30, '~');
	assert(belt.find(true)[0].lines[0].size() == 11 * 3 + 2);
	// A narrow lake that runs to the north-east.
	Drawing slope = Blank(20, 20, '.');
	for(int y = 4; y < 10; ++y)
		slope.plots[y * 20 + 4 + (y >> 1)] = Plot::Water;
	const auto lake = slope.find();
	assert(lake.size() == 1);
	assert(lake[0].lines.size() == 1 && lake[0].lines[0].size() == 5 * 3 + 2);
	for(const auto& e : lake[0].lines[0])
		assert(e.a.q3 == e.b.q3 && e.b.r3 == e.a.r3 + 1);
}

void Names()
{
	auto list = [](const std::wstring& prefix, int n) {
		std::vector<SrvFeed::MapName> names;
		for(int i = 0; i < n; ++i)
			names.push_back({prefix + std::to_wstring(i), L"en " + prefix + std::to_wstring(i)});
		return names;
	};
	SrvFeed::WaterNaming n;
	n.oceans.general = list(L"ocean", 3);
	n.north.general = list(L"north", 1);
	n.south.general = list(L"south", 1);
	n.lakes.maxDistance = 5;
	n.lakes.homes.resize(1);
	n.lakes.homes[0].plot = 50 * 60 + 5;
	n.lakes.homes[0].names = list(L"lake", 1);
	n.lakes.general = list(L"any", 1);

	// From the south: an ocean in each third of the map, and two lakes, one of them near the civilization.
	Drawing d = Blank(60, 60, '.');
	Fill(d, 15, 1, 55, 10, Plot::Water);
	Fill(d, 15, 22, 55, 33, Plot::Water);
	Fill(d, 15, 48, 55, 58, Plot::Water);
	Fill(d, 2, 50, 3, 52, Plot::Water);
	Fill(d, 2, 20, 3, 23, Plot::Water);
	const auto areas = d.find();
	const auto names = Name(areas, d.w, d.h, false, n, false), english = Name(areas, d.w, d.h, false, n, true);
	assert(areas.size() == 5 && names.size() == 5);
	for(size_t i = 0; i < areas.size(); ++i)
	{
		const int y = areas[i].plots[0] / d.w;
		const wchar_t* want = areas[i].kind == Kind::Lake ? (y > 40 ? L"lake0" : L"any0")
		                                                  : y > 40 ? L"north0" : y < 20 ? L"south0" : L"ocean0";
		assert(names[i] == want && english[i] == std::wstring(L"en ") + want);
	}
	assert(Name(areas, d.w, d.h, false, SrvFeed::WaterNaming(), false) == std::vector<std::wstring>(5));   // no tables
}

void Nothing()
{
	assert(Find(0, 0, false, {}).empty() && Find(5, 5, false, {}).empty());
	assert(Blank(10, 10, '.').find().empty() && Blank(10, 10, '*').find().empty());
}

}  // namespace

int main()
{
	Lakes();
	Bays();
	Oceans();
	Lines();
	Names();
	Nothing();
}
