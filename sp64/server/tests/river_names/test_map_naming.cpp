// SPDX-License-Identifier: GPL-3.0-or-later
#include "extras/river_paths.h"
#include "feed/srv_feed.h"
#include <cassert>
#include <set>

using namespace srvextras::rivers;

namespace {
const int W = 40, H = 20;
const std::vector<uint8_t> kBits(W * H);

// A river of one edge between a plot and its neighbour to the east. NameRivers takes the order as it is: longest first.
River At(int x, int y)
{
	River r;
	r.edges.push_back({{}, {}, y * W + x, x + 1 < W ? y * W + x + 1 : -1});
	return r;
}

SrvFeed::MapNameHome Home(int x, int y, std::vector<std::wstring> names, std::vector<std::wstring> group = {})
{
	SrvFeed::MapNameHome h;
	h.plot = y * W + x;
	for(auto& n : names) h.names.push_back({n, L"en " + n});
	for(auto& n : group) h.groupNames.push_back({n, L"en " + n});
	return h;
}

std::vector<std::wstring> Names(std::vector<River> rivers, const SrvFeed::MapNaming& naming, bool english = false, bool wrapX = false)
{
	NameRivers(rivers, W, H, wrapX, kBits, naming, english);
	std::vector<std::wstring> names;
	for(const River& r : rivers) names.push_back(r.name);
	assert(std::set<std::wstring>(names.begin(), names.end()).size() == names.size());
	return names;
}

bool Number(const std::wstring& name) { return name[0] >= L'0' && name[0] <= L'9'; }   // no name left, as no general ones are given

void Nearest()
{
	SrvFeed::MapNaming n;
	n.maxDistance = 6;
	n.homes = {Home(5, 5, {L"a1", L"a2"}), Home(15, 5, {L"b1", L"b2"})};
	const auto got = Names({At(13, 5), At(6, 5), At(4, 6), At(15, 9), At(28, 5)}, n);
	assert(got[0] == L"b1" && got[1] == L"a1" && got[2] == L"a2" && got[3] == L"b2" && Number(got[4]));
	assert(Names({At(13, 5)}, n, true)[0] == L"en b1");
	// Either bank counts, and a river exactly at the limit still belongs to the home.
	n.homes.resize(1);
	assert(Names({At(11, 5)}, n)[0] == L"a1" && Number(Names({At(12, 5)}, n)[0]));
	assert(Number(Names({At(5, 12)}, n)[0]));   // 7 rows away
	// Equally near: the first player.
	n.homes = {Home(5, 5, {L"a1"}), Home(8, 5, {L"b1"})};
	assert(Names({At(6, 5)}, n)[0] == L"a1");
}

void Wrapping()
{
	SrvFeed::MapNaming n;
	n.maxDistance = 4;
	n.homes = {Home(1, 7, {L"a1"})};
	assert(Number(Names({At(37, 7)}, n)[0]));
	assert(Names({At(37, 7)}, n, false, true)[0] == L"a1");
}

void Groups()
{
	SrvFeed::MapNaming n;
	n.maxDistance = 5;
	// The second home is in the group of the first. Its own names are lent last, and only those that it does not need.
	n.homes = {Home(5, 5, {L"a1", L"shared"}, {L"b1", L"b2", L"b3", L"c1"}), Home(25, 5, {L"b1", L"b2", L"b3"}, {L"a1", L"shared", L"c1"})};
	const auto got = Names({At(5, 5), At(5, 6), At(5, 7), At(5, 4), At(25, 5), At(25, 6), At(5, 3)}, n);
	assert(got[0] == L"a1" && got[1] == L"shared" && got[2] == L"c1" && got[3] == L"b3");
	assert(got[4] == L"b1" && got[5] == L"b2" && Number(got[6]));
	// A name of several civilizations goes to the longest river.
	n.homes = {Home(5, 5, {L"shared", L"a1"}), Home(25, 5, {L"shared", L"b1"})};
	const auto both = Names({At(25, 5), At(5, 5)}, n);
	assert(both[0] == L"shared" && both[1] == L"a1");
}

void General()
{
	SrvFeed::MapNaming n;
	for(int i = 0; i < 20; ++i) n.general.push_back({L"g" + std::to_wstring(i), L"en g" + std::to_wstring(i)});
	const std::vector<River> many(30, At(20, 10));
	const auto zh = Names(many, n), en = Names(many, n, true);
	assert(zh == Names(many, n));
	for(int i = 0; i < 20; ++i) assert(en[i] == L"en " + zh[i] && !Number(zh[i]));
	assert(Number(zh[20]) && en[20] == L"River 1" && en[29] == L"River 10");
	// A general name that a civilization in the game has as its own stays with it, also when no river is near.
	n.maxDistance = 1;
	n.homes = {Home(0, 0, {zh[0], zh[5]})};
	const auto without = Names(many, n);
	for(const auto& name : without) assert(name != zh[0] && name != zh[5]);
	assert(without[0] == zh[1] && !Number(without[17]) && Number(without[18]));
}
}  // namespace

int main()
{
	Nearest();
	Wrapping();
	Groups();
	General();
}
