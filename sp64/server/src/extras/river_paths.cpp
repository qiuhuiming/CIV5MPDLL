// SPDX-License-Identifier: GPL-3.0-or-later
#include "river_paths.h"
#include "map_naming.h"
#include <algorithm>
#include <climits>
#include <map>
#include <utility>

namespace srvextras { namespace rivers {
namespace {

struct Vertex
{
	std::vector<int> incident;
	bool seen = false;
};

struct Link
{
	Edge edge;
	Vertex *from, *to;
	bool used = false;
	int length = 1, next = -1;
};

// The feed carries no flow directions. A farthest corner of a tree is an endpoint of a
// longest path. Rooting there lets the two longest arms continue through a confluence.
Vertex* FindEnd(Vertex* start, const std::vector<Link>& links)
{
	std::vector<Vertex*> queue(1, start);
	start->seen = true;
	for(size_t i = 0; i < queue.size(); ++i)
		for(int index : queue[i]->incident)
		{
			const Link& link = links[index];
			Vertex* other = link.from == queue[i] ? link.to : link.from;
			if(!other->seen)
			{
				other->seen = true;
				queue.push_back(other);
			}
		}
	return queue.back();
}

// Depth-first, keeping the longer child at each fork and starting a new name on the
// shorter arm. Visit *edges* once so even a ring in a custom map terminates.
void TraceComponent(Vertex* root, std::vector<Link>& links, std::vector<int>& heads)
{
	std::vector<int> path;
	for(;;)
	{
		Vertex* here = path.empty() ? root : links[path.back()].to;
		auto it = std::find_if(here->incident.begin(), here->incident.end(), [&](int i) { return !links[i].used; });
		if(it != here->incident.end())
		{
			Link& link = links[*it];
			if(link.from != here)
			{
				std::swap(link.from, link.to);
				std::swap(link.edge.a, link.edge.b);
			}
			link.used = true;
			path.push_back(*it);
			continue;
		}
		if(path.empty())
			break;

		int arm = path.back();
		path.pop_back();
		if(!path.empty())
		{
			Link& trunk = links[path.back()];
			if(links[arm].length + 1 > trunk.length)
			{
				trunk.length = links[arm].length + 1;
				std::swap(trunk.next, arm);
			}
		}
		if(arm >= 0 && links[arm].length >= 4)
			heads.push_back(arm);
	}
}

}  // namespace

std::vector<River> Trace(int w, int h, bool wrapX, const std::vector<uint8_t>& bits)
{
	if(w <= 0 || h <= 0 || w > INT_MAX / 12 / h || bits.size() != size_t(w) * h)
		return {};

	std::map<std::pair<int, int>, Vertex> nodes;
	auto vertex = [&](Corner c) {
		const int q = wrapX ? (c.q3 % (3 * w) + 3 * w) % (3 * w) : c.q3;
		return &nodes[{q, c.r3}];
	};

	std::vector<Link> links;
	for(int i = 0; i < w * h; ++i)
	{
		const int mask = bits[i] & 7;
		if(!mask)
			continue;

		// The three owned edges and their opposite banks match liveterrain/producer.cpp.
		const int x = i % w, r = i / w, q = x - (r >> 1);
		const int a = 3 * q, b = 3 * r;
		const Corner corners[] = {{a+1,b+1}, {a+2,b-1}, {a+1,b-2}, {a-1,b-1}};
		for(int d = 0; d < 3; ++d)
		{
			if(!(mask & (1 << d)))
				continue;
			const int ny = d == 0 ? r : r - 1;
			int nx = q + (d == 2 ? 0 : 1) + (ny >= 0 ? ny / 2 : 0);
			if(wrapX)
				nx = (nx + w) % w;
			const int neighbor = ny < 0 || nx < 0 || nx >= w ? -1 : ny * w + nx;
			const Edge edge = {corners[d], corners[d + 1], i, neighbor};
			Vertex *from = vertex(edge.a), *to = vertex(edge.b);
			from->incident.push_back(int(links.size()));
			to->incident.push_back(int(links.size()));
			links.push_back({edge, from, to});
		}
	}

	std::vector<int> heads;
	for(auto& entry : nodes)
		if(!entry.second.seen)
			TraceComponent(FindEnd(&entry.second, links), links, heads);
	std::stable_sort(heads.begin(), heads.end(), [&](int a, int b) { return links[a].length > links[b].length; });

	std::vector<River> result;
	for(int head : heads)
	{
		River river;
		river.edges.reserve(links[head].length);
		for(int i = head; i >= 0; i = links[i].next)
		{
			Edge e = links[i].edge;
			if(wrapX && !river.edges.empty())
			{
				// Start the next edge in the same map copy where the previous one ended.
				const int shift = river.edges.back().b.q3 - e.a.q3;
				e.a.q3 += shift;
				e.b.q3 += shift;
			}
			river.edges.push_back(e);
		}
		result.push_back(std::move(river));
	}
	return result;
}

void NameRivers(std::vector<River>& rivers, int w, int h, bool wrapX, const std::vector<uint8_t>& bits,
                const SrvFeed::MapNaming& naming, bool english)
{
	uint32_t seed = 2166136261u;
	for(uint8_t b : bits)
		seed = (seed ^ uint32_t(b & 7)) * 16777619u;
	std::vector<std::vector<int>> banks(rivers.size());
	for(size_t i = 0; i < rivers.size(); ++i)
		for(const Edge& e : rivers[i].edges)
		{
			banks[i].push_back(e.plot);
			banks[i].push_back(e.neighbor);
		}
	const auto names = AssignNames(banks, w, h, wrapX, seed, naming, english);
	int number = 0;
	for(size_t i = 0; i < rivers.size(); ++i)
	{
		rivers[i].name = names[i];
		if(names[i].empty())
		{
			++number;
			rivers[i].name = english ? L"River " + std::to_wstring(number) : std::to_wstring(number) + L"\u53f7\u6cb3";
		}
	}
}

}}  // namespace srvextras::rivers
