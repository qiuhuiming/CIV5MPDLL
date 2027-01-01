// SPDX-License-Identifier: GPL-3.0-or-later
#include "river_paths.h"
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

std::wstring Name(size_t rank, uint32_t seed, bool english)
{
	static const struct { const wchar_t *zh, *en; } names[] = {
		{L"尼罗河", L"Nile"}, {L"长江", L"Yangtze"}, {L"多瑙河", L"Danube"}, {L"亚马孙河", L"Amazon"},
		{L"伏尔加河", L"Volga"}, {L"黄河", L"Yellow River"}, {L"塞纳河", L"Seine"}, {L"恒河", L"Ganges"},
		{L"湄公河", L"Mekong"}, {L"密西西比河", L"Mississippi"}, {L"莱茵河", L"Rhine"}, {L"黑龙江", L"Amur"},
		{L"泰晤士河", L"Thames"}, {L"松花江", L"Songhua"}, {L"塔里木河", L"Tarim"}, {L"刚果河", L"Congo"},
		{L"印度河", L"Indus"}, {L"叶尼塞河", L"Yenisei"}, {L"科罗拉多河", L"Colorado"}, {L"雅鲁藏布江", L"Yarlung Tsangpo"},
		{L"易北河", L"Elbe"}, {L"淮河", L"Huai"}, {L"勒拿河", L"Lena"}, {L"奥里诺科河", L"Orinoco"},
		{L"第聂伯河", L"Dnieper"}, {L"珠江", L"Pearl River"}, {L"罗讷河", L"Rhone"}, {L"赞比西河", L"Zambezi"},
		{L"墨累河", L"Murray"}, {L"阿姆河", L"Amu Darya"}, {L"台伯河", L"Tiber"}, {L"底格里斯河", L"Tigris"},
		{L"伊犁河", L"Ili"}, {L"乌拉尔河", L"Ural"}, {L"鄂毕河", L"Ob"}, {L"幼发拉底河", L"Euphrates"},
		{L"约旦河", L"Jordan"}, {L"汉江", L"Han"}, {L"田纳西河", L"Tennessee"}, {L"维斯瓦河", L"Vistula"},
		{L"巴拉那河", L"Parana"}, {L"海河", L"Hai"}, {L"尼日尔河", L"Niger"}, {L"卢瓦尔河", L"Loire"},
		{L"塔霍河", L"Tagus"}, {L"辽河", L"Liao"}, {L"顿涅茨河", L"Donets"}, {L"阿肯色河", L"Arkansas"},
		{L"渭河", L"Wei"}, {L"湘江", L"Xiang"}, {L"赣江", L"Gan"}, {L"嘉陵江", L"Jialing"},
		{L"钱塘江", L"Qiantang"}, {L"嫩江", L"Nen"}, {L"沅江", L"Yuan"}, {L"闽江", L"Min"},
		{L"浑河", L"Hun"}, {L"涪江", L"Fu"}, {L"乌江", L"Wu"}, {L"大渡河", L"Dadu"},
		{L"西江", L"Xi"}, {L"怒江", L"Nu"}, {L"鸭绿江", L"Yalu"}, {L"图们江", L"Tumen"},
		{L"雅砻江", L"Yalong"}, {L"汾河", L"Fen"}, {L"永定河", L"Yongding"}, {L"漓江", L"Li"},
		{L"伊洛瓦底江", L"Irrawaddy"}, {L"红河", L"Red River"}, {L"湄南河", L"Chao Phraya"}, {L"利根川", L"Tone"},
		{L"亚穆纳河", L"Yamuna"}, {L"克里希纳河", L"Krishna"}, {L"讷尔默达河", L"Narmada"}, {L"哥达瓦里河", L"Godavari"},
		{L"锡尔河", L"Syr Darya"}, {L"额尔齐斯河", L"Irtysh"}, {L"安加拉河", L"Angara"}, {L"石勒喀河", L"Shilka"},
		{L"科雷马河", L"Kolyma"}, {L"伯朝拉河", L"Pechora"}, {L"顿河", L"Don"}, {L"奥得河", L"Oder"},
		{L"美因河", L"Main"}, {L"摩泽尔河", L"Moselle"}, {L"索恩河", L"Saone"}, {L"波河", L"Po"},
		{L"加龙河", L"Garonne"}, {L"埃布罗河", L"Ebro"}, {L"杜罗河", L"Douro"}, {L"香农河", L"Shannon"},
		{L"奥兰治河", L"Orange"}, {L"塞内加尔河", L"Senegal"}, {L"沃尔特河", L"Volta"}, {L"林波波河", L"Limpopo"},
		{L"奥卡万戈河", L"Okavango"}, {L"青尼罗河", L"Blue Nile"}, {L"白尼罗河", L"White Nile"}, {L"冈比亚河", L"Gambia"},
		{L"哥伦比亚河", L"Columbia"}, {L"密苏里河", L"Missouri"}, {L"圣劳伦斯河", L"St Lawrence"}, {L"育空河", L"Yukon"},
		{L"麦肯齐河", L"Mackenzie"}, {L"俄亥俄河", L"Ohio"}, {L"哈得孙河", L"Hudson"}, {L"格兰德河", L"Rio Grande"},
		{L"马德拉河", L"Madeira"}, {L"内格罗河", L"Negro"}, {L"巴拉圭河", L"Paraguay"}, {L"乌拉圭河", L"Uruguay"},
		{L"达令河", L"Darling"}, {L"怀卡托河", L"Waikato"}, {L"弗林德斯河", L"Flinders"}, {L"库珀溪", L"Cooper Creek"}
	};
	const size_t count = sizeof(names) / sizeof(names[0]);
	if(rank >= count)
		return english ? L"River " + std::to_wstring(rank + 1) : std::to_wstring(rank + 1) + L"号河";
	const auto& name = names[(seed % count + rank) % count];
	return english ? name.en : name.zh;
}

}  // namespace

std::vector<River> Trace(int w, int h, bool wrapX, const std::vector<uint8_t>& bits, bool english)
{
	if(w <= 0 || h <= 0 || w > INT_MAX / 12 / h || bits.size() != size_t(w) * h)
		return {};

	std::map<std::pair<int, int>, Vertex> nodes;
	auto vertex = [&](Corner c) {
		const int q = wrapX ? (c.q3 % (3 * w) + 3 * w) % (3 * w) : c.q3;
		return &nodes[{q, c.r3}];
	};

	std::vector<Link> links;
	uint32_t seed = 2166136261u;
	for(int i = 0; i < w * h; ++i)
	{
		const int mask = bits[i] & 7;
		seed = (seed ^ uint32_t(mask)) * 16777619u;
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
		river.name = Name(result.size(), seed, english);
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

}}  // namespace srvextras::rivers
