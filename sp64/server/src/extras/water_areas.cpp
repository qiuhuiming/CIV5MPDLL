// SPDX-License-Identifier: GPL-3.0-or-later
#include "water_areas.h"
#include "map_naming.h"
#include "feed/srv_feed.h"
#include <algorithm>
#include <climits>

namespace srvextras { namespace waters {
namespace {

const int kHorizon = 5;      // plots a bay looks for land
const int kLandSides = 9;    // of 12 directions

struct Map
{
	int w, h;
	bool wrapX;
	const std::vector<Plot>& plots;

	// The plot dq, dr (axial) away, -1 off the map.
	int at(int i, int dq, int dr) const
	{
		const int y = i / w, ny = y + dr;
		if(ny < 0 || ny >= h)
			return -1;
		int x = i % w - (y >> 1) + dq + (ny >> 1);
		if(wrapX)
			x = (x % w + w) % w;
		return x < 0 || x >= w ? -1 : ny * w + x;
	}

	template<class F> void around(int i, F f) const
	{
		static const int d[6][2] = {{1,0}, {0,1}, {-1,1}, {-1,0}, {0,-1}, {1,-1}};
		for(const auto& s : d)
		{
			const int n = at(i, s[0], s[1]);
			if(n >= 0)
				f(n);
		}
	}

	// The connected plots that 'in' accepts, from a first one on.
	template<class F> std::vector<int> flood(int start, std::vector<char>& seen, F in) const
	{
		std::vector<int> found(1, start);
		seen[start] = 1;
		for(size_t k = 0; k < found.size(); ++k)
			around(found[k], [&](int n) {
				if(!seen[n] && in(n))
				{
					seen[n] = 1;
					found.push_back(n);
				}
			});
		return found;
	}
};

// Land on most of the horizon.
bool Sheltered(const Map& m, int i)
{
	static const int d[12][2] = {{1,0}, {0,1}, {-1,1}, {-1,0}, {0,-1}, {1,-1}, {1,1}, {-1,2}, {-2,1}, {-1,-1}, {1,-2}, {2,-1}};
	int land = 0;
	for(int k = 0; k < 12; ++k)
	{
		const int steps = k < 6 ? kHorizon : 3;   // the second six steps are 1.7 plots long
		for(int s = 1; s <= steps; ++s)
		{
			const int n = m.at(i, d[k][0] * s, d[k][1] * s);
			if(n < 0)
				break;
			if(m.plots[n] == Plot::Land)
			{
				++land;
				break;
			}
		}
	}
	return land >= kLandSides;
}

// Separate stretches of other water around 'area' (area: 1 inside).
int Mouths(const Map& m, const std::vector<int>& area, const std::vector<char>& inside)
{
	std::vector<char> edge(inside.size(), 0), seen(inside.size(), 0);
	std::vector<int> outside;
	for(int i : area)
		m.around(i, [&](int n) {
			if(!inside[n] && m.plots[n] != Plot::Land && !edge[n])
			{
				edge[n] = 1;
				outside.push_back(n);
			}
		});
	int count = 0;
	for(int i : outside)
		if(!seen[i])
		{
			++count;
			m.flood(i, seen, [&](int n) { return edge[n] != 0; });
		}
	return count;
}

// Steps to the nearest plot that is not in the area, and to the north or south end of the map.
std::vector<int> Depth(const Map& m, const std::vector<int>& area, const std::vector<char>& inside)
{
	std::vector<int> depth(inside.size(), 0), queue;
	for(int i : area)
	{
		int inner = 0;
		m.around(i, [&](int n) { inner += inside[n] != 0; });
		if(inner < 6)
		{
			depth[i] = 1;
			queue.push_back(i);
		}
	}
	for(size_t k = 0; k < queue.size(); ++k)
		m.around(queue[k], [&](int n) {
			if(inside[n] && !depth[n])
			{
				depth[n] = depth[queue[k]] + 1;
				queue.push_back(n);
			}
		});
	return depth;
}

// The connected area 'plots' with its middle first: the deepest plot, and of several the one nearest to all others, by steps, so
// that the seam does not matter.
Area Finish(const Map& m, Kind kind, std::vector<int> plots)
{
	std::vector<char> inside(m.plots.size(), 0);
	for(int i : plots)
		inside[i] = 1;
	const std::vector<int> depth = Depth(m, plots, inside);
	std::sort(plots.begin(), plots.end(), [&](int a, int b) { return depth[a] != depth[b] ? depth[a] > depth[b] : a < b; });
	const int deepest = depth[plots[0]];
	int best = INT_MAX;
	size_t middle = 0;
	std::vector<int> steps(m.plots.size());
	for(size_t k = 0; k < plots.size() && depth[plots[k]] == deepest; ++k)
	{
		std::fill(steps.begin(), steps.end(), -1);
		std::vector<int> queue(1, plots[k]);
		steps[plots[k]] = 0;
		int sum = 0;
		for(size_t j = 0; j < queue.size(); ++j)
		{
			sum += steps[queue[j]];
			m.around(queue[j], [&](int n) {
				if(inside[n] && steps[n] < 0)
				{
					steps[n] = steps[queue[j]] + 1;
					queue.push_back(n);
				}
			});
		}
		if(sum < best)
		{
			best = sum;
			middle = k;
		}
	}
	std::rotate(plots.begin(), plots.begin() + middle, plots.begin() + middle + 1);

	// Names keep to the wide part, so that two waters do not have theirs side by side where they meet. They run from west to east,
	// in a narrow water along its longest line. In a wide one every third row is enough.
	const int room = (deepest + 1) / 2;
	auto fits = [&](int i) { return i >= 0 && inside[i] && depth[i] >= room; };
	static const int axes[3][2] = {{1,0}, {0,1}, {1,-1}};
	int axis = 0, longest = 0;
	for(int a = 0; a < 3 && longest < 3; ++a)
		for(int i : plots)
		{
			int length = 0;
			for(int n = i; fits(n) && length < m.w; n = m.at(n, axes[a][0], axes[a][1]))
				++length;
			if(length > longest)
			{
				longest = length;
				axis = a;
			}
		}
	const int dq = axes[axis][0], dr = axes[axis][1];
	const int skip = deepest > 3 ? 3 : 1, middleRow = plots[0] / m.w;
	std::vector<std::vector<rivers::Edge>> lines;
	std::vector<char> used(m.plots.size(), 0);
	auto trace = [&](int i) {
		std::vector<rivers::Edge> line;
		rivers::Corner c = {3 * (i % m.w - ((i / m.w) >> 1)) - dq, 3 * (i / m.w) - dr};
		auto step = [&](int from, int to) {
			const rivers::Corner next = {c.q3 + dq, c.r3 + dr};
			line.push_back({c, next, from, to});
			c = next;
		};
		step(i, i);   // a third of a plot further at both ends
		used[i] = 1;
		for(int n = m.at(i, dq, dr); fits(n) && !used[n]; i = n, n = m.at(n, dq, dr))
		{
			used[n] = 1;
			for(int k = 0; k < 3; ++k)
				step(i, n);
		}
		step(i, i);
		lines.push_back(std::move(line));
	};
	for(bool closed : {false, true})   // a line all around the world has no first plot
		for(int i : plots)
			if(fits(i) && !used[i] && (i / m.w - middleRow) % skip == 0 && (closed || !fits(m.at(i, -dq, -dr))))
				trace(i);
	return {kind, std::move(plots), std::move(lines)};
}

struct Basin
{
	int peak;   // depth of the deepest plot
	std::vector<int> plots;
};

// Cut open water at its narrows: fill from the deepest plots outward and keep two basins apart where they meet.
std::vector<Basin> Basins(const Map& m, const std::vector<int>& open)
{
	std::vector<char> inside(m.plots.size(), 0);
	for(int i : open)
		inside[i] = 1;
	const std::vector<int> depth = Depth(m, open, inside);
	std::vector<int> order = open;
	std::sort(order.begin(), order.end(), [&](int a, int b) { return depth[a] != depth[b] ? depth[a] > depth[b] : a < b; });

	std::vector<int> basin(m.plots.size(), -1);
	std::vector<Basin> found;
	for(int i : order)
	{
		std::vector<int> near;
		m.around(i, [&](int n) {
			if(basin[n] >= 0 && std::find(near.begin(), near.end(), basin[n]) == near.end())
				near.push_back(basin[n]);
		});
		if(near.empty())
		{
			basin[i] = int(found.size());
			found.push_back({depth[i], {i}});
			continue;
		}
		std::sort(near.begin(), near.end(), [&](int a, int b) { return found[a].peak != found[b].peak ? found[a].peak > found[b].peak : a < b; });
		const int into = near[0];
		basin[i] = into;
		found[into].plots.push_back(i);
		for(size_t k = 1; k < near.size(); ++k)
		{
			Basin& other = found[near[k]];
			if(depth[i] < kNarrow * other.peak && int(other.plots.size()) >= kSeaMin)
				continue;
			for(int n : other.plots)
				basin[n] = into;
			found[into].plots.insert(found[into].plots.end(), other.plots.begin(), other.plots.end());
			other.plots.clear();
		}
	}
	return found;
}

}  // namespace

std::vector<Area> Find(int w, int h, bool wrapX, const std::vector<Plot>& plots)
{
	if(w <= 0 || h <= 0 || w > INT_MAX / 12 / h || plots.size() != size_t(w) * h)
		return {};
	const Map m = {w, h, wrapX, plots};
	std::vector<Area> result;
	auto add = [&](Kind kind, std::vector<int>& area) { result.push_back(Finish(m, kind, std::move(area))); };

	std::vector<char> seen(plots.size(), 0), sheltered(plots.size(), 0), open(plots.size(), 0);
	for(int i = 0; i < w * h; ++i)
		if(!seen[i] && plots[i] != Plot::Land)
		{
			std::vector<int> body = m.flood(i, seen, [&](int n) { return plots[n] != Plot::Land; });
			if(int(body.size()) <= kLakeMax)
			{
				if(int(body.size()) >= kLakeMin)
					add(Kind::Lake, body);
				continue;
			}
			for(int n : body)
			{
				open[n] = plots[n] == Plot::Water;
				sheltered[n] = open[n] && int(body.size()) >= kOceanMin && Sheltered(m, n);   // the ends of an inland sea are no bays
			}
		}

	std::fill(seen.begin(), seen.end(), 0);
	for(int i = 0; i < w * h; ++i)
		if(!seen[i] && sheltered[i])
		{
			std::vector<int> bay = m.flood(i, seen, [&](int n) { return sheltered[n] != 0; });
			if(int(bay.size()) < kBayMin || int(bay.size()) > kBayMax)
				continue;
			std::vector<char> inside(plots.size(), 0);
			for(int n : bay)
				inside[n] = 1;
			if(Mouths(m, bay, inside) != 1)
				continue;
			for(int n : bay)
				open[n] = 0;
			add(Kind::Bay, bay);
		}

	std::vector<int> rest;
	for(int i = 0; i < w * h; ++i)
		if(open[i])
			rest.push_back(i);
	for(Basin& basin : Basins(m, rest))
		if(int(basin.plots.size()) >= kSeaMin && basin.peak >= kSeaDepth)
			add(int(basin.plots.size()) >= kOceanMin ? Kind::Ocean : Kind::Sea, basin.plots);

	std::stable_sort(result.begin(), result.end(), [](const Area& a, const Area& b) {
		return a.kind != b.kind ? a.kind < b.kind : a.plots.size() > b.plots.size();
	});
	return result;
}

std::vector<std::wstring> Name(const std::vector<Area>& areas, int w, int h, bool wrapX, const SrvFeed::WaterNaming& naming,
                               bool english)
{
	std::vector<std::wstring> names(areas.size());
	uint32_t seed = 2166136261u;
	for(const Area& a : areas)
		seed = (seed ^ uint32_t(a.plots[0])) * 16777619u;

	// 'most' areas that are still without a name, among those that 'in' accepts.
	auto assign = [&](const SrvFeed::MapNaming& from, uint32_t start, size_t most, auto in) {
		std::vector<std::vector<int>> places;
		std::vector<size_t> index;
		for(size_t i = 0; i < areas.size() && index.size() < most; ++i)
			if(names[i].empty() && in(areas[i]))
			{
				places.push_back(areas[i].plots);
				index.push_back(i);
			}
		const std::vector<std::wstring> got = AssignNames(places, w, h, wrapX, start, from, english);
		for(size_t k = 0; k < got.size(); ++k)
			names[index[k]] = got[k];
	};
	auto is = [](Kind kind) { return [kind](const Area& a) { return a.kind == kind; }; };
	const int margin = int(kPolar * h);
	assign(naming.north, 0, 1, [&](const Area& a) { return a.kind == Kind::Ocean && a.plots[0] / w >= h - margin; });
	assign(naming.south, 0, 1, [&](const Area& a) { return a.kind == Kind::Ocean && a.plots[0] / w < margin; });
	assign(naming.oceans, 0, areas.size(), is(Kind::Ocean));
	assign(naming.lakes, seed, areas.size(), is(Kind::Lake));
	assign(naming.bays, seed, areas.size(), is(Kind::Bay));
	assign(naming.seas, seed, areas.size(), is(Kind::Sea));
	return names;
}

}}  // namespace srvextras::waters
