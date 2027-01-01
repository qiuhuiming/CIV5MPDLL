// SPDX-License-Identifier: GPL-3.0-or-later
#include "mountain_ranges.h"
#include "map_naming.h"
#include <algorithm>
#include <climits>
#include <cstdlib>

namespace srvextras { namespace rivers {
namespace {

// Axial steps to the six neighbours, each followed by the next one around the plot.
const int kStep[6][2] = {{1, 0}, {0, 1}, {-1, 1}, {-1, 0}, {0, -1}, {1, -1}};

struct Map
{
	int w, h;
	bool wrapX;

	int plot(int q, int r) const   // -1 off the map
	{
		if(r < 0 || r >= h)
			return -1;
		int x = q + (r >> 1);
		if(wrapX)
			x = (x % w + w) % w;
		return x < 0 || x >= w ? -1 : r * w + x;
	}

	int next(int i, int d) const
	{
		const int r = i / w;
		return plot(i % w - (r >> 1) + kStep[d][0], r + kStep[d][1]);
	}
};

const size_t kTryAll = 64;   // plots: ranges up to this size look at every pair for the ends of their ridge

// Breadth first over the mountains. 'from' is the step that led to a plot, -1 for the start, -2 not reached.
// 'distance' takes the steps from the start, in the order of the result.
std::vector<int> Spread(const Map& map, const std::vector<uint8_t>& mountain, int start, std::vector<int>& from,
                        std::vector<int>* distance = nullptr)
{
	std::vector<int> queue(1, start);
	from[start] = -1;
	if(distance)
		distance->assign(1, 0);
	for(size_t i = 0; i < queue.size(); ++i)
		for(int d = 0; d < 6; ++d)
		{
			const int n = map.next(queue[i], d);
			if(n < 0 || !mountain[n] || from[n] != -2)
				continue;
			from[n] = d;
			queue.push_back(n);
			if(distance)
				distance->push_back((*distance)[i] + 1);
		}
	return queue;
}

}  // namespace

std::vector<Range> TraceRanges(int w, int h, bool wrapX, const std::vector<uint8_t>& mountain)
{
	if(w <= 0 || h <= 0 || w > INT_MAX / 12 / h || mountain.size() != size_t(w) * h)
		return {};
	const Map map = {w, h, wrapX};
	std::vector<Range> result;
	std::vector<int> seen(mountain.size(), -2), from(mountain.size(), -2);
	for(int i = 0; i < w * h; ++i)
	{
		if(!mountain[i] || seen[i] != -2)
			continue;
		const std::vector<int> all = Spread(map, mountain, i, seen);
		if(all.size() < kSmallestRange)
			continue;

		auto forget = [&] { for(int plot : all) from[plot] = -2; };

		// The ridge joins the two plots that are furthest apart. Of several pairs it takes the one that is nearest to a row,
		// where the name reads best. In a large range the last plot reached from anywhere is an end that is good enough.
		int start = all.back(), end = start, longest = 0, rows = 0;
		for(int from0 : all.size() <= kTryAll ? all : std::vector<int>(1, start))
		{
			std::vector<int> distance;
			const std::vector<int> reached = Spread(map, mountain, from0, from, &distance);
			forget();
			for(size_t k = 0; k < reached.size(); ++k)
			{
				const int dr = std::abs(reached[k] / w - from0 / w);
				if(distance[k] < longest || (distance[k] == longest && dr >= rows))
					continue;
				longest = distance[k];
				rows = dr;
				start = from0;
				end = reached[k];
			}
		}
		Spread(map, mountain, start, from);
		std::vector<int> steps;
		for(int at = end; from[at] >= 0; at = map.next(at, (from[at] + 3) % 6))
			steps.push_back(from[at]);
		std::reverse(steps.begin(), steps.end());
		forget();

		// A name may need more room than three mountains have, so the line runs on for one plot at both ends.
		steps.insert(steps.begin(), steps.front());
		steps.push_back(steps.back());
		const int r0 = start / w;
		int q = start % w - (r0 >> 1) - kStep[steps[0]][0], r = r0 - kStep[steps[0]][1];

		Range range;
		for(int d : steps)
		{
			const int dq = kStep[d][0], dr = kStep[d][1];
			const int here = map.plot(q, r), there = map.plot(q + dq, r + dr);
			for(int k = 0; k < 3; ++k)
				range.ridge.push_back({{3 * q + k * dq, 3 * r + k * dr}, {3 * q + (k + 1) * dq, 3 * r + (k + 1) * dr},
				                       k == 2 ? there : here, k == 0 ? here : there});
			q += dq;
			r += dr;
		}
		range.plots = Spread(map, mountain, range.ridge[range.ridge.size() / 2].plot, from);
		forget();
		result.push_back(std::move(range));
	}
	std::stable_sort(result.begin(), result.end(), [](const Range& a, const Range& b) { return a.plots.size() > b.plots.size(); });
	return result;
}

void NameRanges(std::vector<Range>& ranges, int w, int h, bool wrapX, const SrvFeed::MapNaming& naming, bool english)
{
	uint32_t seed = 2166136261u;
	std::vector<std::vector<int>> places;
	for(const Range& range : ranges)
	{
		places.push_back(range.plots);
		for(int plot : range.plots)
			seed = (seed ^ uint32_t(plot)) * 16777619u;
	}
	const auto names = AssignNames(places, w, h, wrapX, seed, naming, english);
	int number = 0;
	for(size_t i = 0; i < ranges.size(); ++i)
	{
		ranges[i].name = names[i];
		if(names[i].empty())
		{
			++number;
			ranges[i].name = english ? L"Range " + std::to_wstring(number) : std::to_wstring(number) + L"\u53f7\u5c71\u8109";
		}
	}
}

}}  // namespace srvextras::rivers
