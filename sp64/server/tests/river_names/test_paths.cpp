// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../src/extras/river_paths.h"
#include <cassert>
#include <set>

using namespace srvextras::rivers;

namespace {

bool Same(Corner a, Corner b)
{
	return a.q3 == b.q3 && a.r3 == b.r3;
}

void Fork()
{
	// Horizontal row of 18 edges, with a 5-edge tributary heading north.
	const int w = 11;
	std::vector<uint8_t> bits(w * 4);
	for(int x = 1; x <= 9; ++x)
		bits[w + x] = 6;
	bits[w + 4] |= 1;
	bits[w * 2 + 5] = bits[w * 3 + 5] = 3;
	const auto rivers = Trace(w, 4, false, bits);
	assert(rivers.size() == 2);
	const auto& main = rivers.front().edges;
	const auto& branch = rivers.back().edges;
	assert(main.size() == 18 && branch.size() == 5);
	for(const Edge& e : main)
	{
		assert(e.plot / w == 1);
		assert(e.neighbor == e.plot - w || e.neighbor == e.plot - w + 1);
		assert(e.a.r3 <= 2 && e.b.r3 <= 2);
	}
	const Corner fork = {14, 2};
	assert(Same(branch.front().a, fork) || Same(branch.back().b, fork));
	bool found = false;
	for(const Edge& e : branch)
		if(e.plot == w + 4)
		{
			found = true;
			assert(e.neighbor == w + 5);
		}
	assert(found);
}

void Wrapping()
{
	const int w = 9;
	std::vector<uint8_t> bits(3 * w);
	for(int x : {7, 8, 0, 1})
		bits[2 * w + x] = 6;
	const auto separate = Trace(w, 3, false, bits);
	assert(separate.size() == 2);
	auto paths = Trace(w, 3, true, bits);
	assert(paths.size() == 1);
	const auto& crossing = paths.front().edges;
	assert(crossing.size() == 8);
	bool found = false;
	for(size_t i = 0; i < crossing.size(); ++i)
	{
		if(i)
			assert(Same(crossing[i].a, crossing[i - 1].b));
		const int step = crossing[i].b.q3 - crossing[i].a.q3;
		assert(step >= -2 && step <= 2);
		assert(crossing[i].neighbor >= w && crossing[i].neighbor < 2 * w);
		if(crossing[i].plot == 2 * w && crossing[i].neighbor == 2 * w - 1)
			found = true;
	}
	assert(found);

	// A closed path around the world must terminate without duplicating the wrap edge.
	const auto ring = Trace(w, 1, true, std::vector<uint8_t>(w, 6));
	assert(ring.size() == 1 && ring[0].edges.size() == 2 * w);
	for(const auto& e : ring[0].edges)
		assert(e.neighbor == -1);
}

void Names()
{
	const int w = 5, h = 150;
	const std::vector<uint8_t> bits(w * h, 6);
	const auto zh = Trace(w, h, false, bits);
	const auto again = Trace(w, h, false, bits);
	const auto en = Trace(w, h, false, bits, true);
	assert(zh.size() == h && again.size() == h && en.size() == h);
	std::set<std::wstring> chinese, english;
	for(int i = 0; i < h; ++i)
	{
		assert(chinese.insert(zh[i].name).second && english.insert(en[i].name).second);
		assert(zh[i].name == again[i].name && zh[i].name != en[i].name);
		assert(zh[i].edges.size() == 2 * w && en[i].edges.size() == 2 * w);
		assert(zh[i].edges.front().plot == en[i].edges.front().plot);
		if(i < 100)
			assert(zh[i].name[0] > 127);
	}
}

}  // namespace

int main()
{
	assert(Trace(0, 1, false, {}).empty());
	assert(Trace(6, 2, false, {7}).empty());
	assert(Trace(2, 1, false, {7, 0}).empty()); // too short
	assert(Trace(2, 1, false, {8, 8}).empty()); // unused bits
	Fork();
	Wrapping();
	Names();
}
