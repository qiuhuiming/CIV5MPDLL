// SPDX-License-Identifier: GPL-3.0-or-later
#include "map_naming.h"
#include "feed/srv_feed.h"
#include <algorithm>
#include <climits>
#include <cstdlib>
#include <set>

namespace srvextras {
namespace {

int Distance(int a, int b, int w, bool wrapX)
{
	const int dr = b / w - a / w;
	const int dq = (b % w - ((b / w) >> 1)) - (a % w - ((a / w) >> 1));
	int best = INT_MAX;
	for(int shift : {0, -w, w})
		if(!shift || wrapX)
			best = (std::min)(best, (std::max)({std::abs(dq + shift), std::abs(dr), std::abs(dq + shift + dr)}));
	return best;
}

// The first of several equally near ones; null beyond the limit.
const SrvFeed::MapNameHome* NearestHome(const std::vector<int>& place, int w, int h, bool wrapX, const SrvFeed::MapNaming& naming)
{
	const SrvFeed::MapNameHome* nearest = nullptr;
	int best = naming.maxDistance + 1;
	for(const SrvFeed::MapNameHome& home : naming.homes)
	{
		if(home.plot < 0 || home.plot >= w * h)
			continue;
		for(int plot : place)
		{
			const int d = plot < 0 ? best : Distance(home.plot, plot, w, wrapX);
			if(d < best)
			{
				best = d;
				nearest = &home;
			}
		}
	}
	return nearest;
}

}  // namespace

std::vector<std::wstring> AssignNames(const std::vector<std::vector<int>>& places, int w, int h, bool wrapX, uint32_t seed,
                                      const SrvFeed::MapNaming& naming, bool english)
{
	std::set<std::wstring> used, own;   // Chinese names, in both languages
	for(const SrvFeed::MapNameHome& home : naming.homes)
		for(const SrvFeed::MapName& n : home.names)
			own.insert(n.zh);

	std::vector<const SrvFeed::MapNameHome*> homes;
	for(const auto& place : places)
		homes.push_back(NearestHome(place, w, h, wrapX, naming));

	std::vector<std::wstring> names(places.size());
	auto take = [&](size_t i, const SrvFeed::MapName& n) {
		if(!used.insert(n.zh).second)
			return false;
		names[i] = english ? n.en : n.zh;
		return true;
	};
	// Every home chooses from its own names before any of them is lent within the group.
	for(size_t i = 0; i < names.size(); ++i)
		if(homes[i])
			for(const SrvFeed::MapName& n : homes[i]->names)
				if(take(i, n))
					break;
	for(bool lend : {false, true})
		for(size_t i = 0; i < names.size(); ++i)
			if(homes[i] && names[i].empty())
				for(const SrvFeed::MapName& n : homes[i]->groupNames)
					if((lend || !own.count(n.zh)) && take(i, n))
						break;

	const size_t count = naming.general.size();
	size_t next = 0;
	for(size_t i = 0; i < names.size(); ++i)
		while(names[i].empty() && next < count)
		{
			const SrvFeed::MapName& n = naming.general[(seed % count + next++) % count];
			if(!own.count(n.zh))
				take(i, n);
		}
	return names;
}

}  // namespace srvextras
