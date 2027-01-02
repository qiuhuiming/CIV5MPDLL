// save_body_test.cpp - unit test of proxy/src/proxy_save_body.h: a load served from memory gives the same bytes as the
// engine stream, the engine stream ends where the DLL's last read ended, and the bytes are gone after the load.
// Run by test_save_body.py. SPDX-License-Identifier: GPL-3.0-or-later
#include "proxy_save_body.h"
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_checks = 0, g_passed = 0;
static void Check(const char* name, bool ok)
{
	++g_checks;
	g_passed += ok ? 1 : 0;
	printf("%s %s\n", ok ? "ok  " : "FAIL", name);
}

// The engine's stream: it cannot be positioned and throws on a read past its end.
struct EngineStream
{
	const std::string& data;
	size_t at;
	EngineStream(const std::string& d) : data(d), at(0) {}
	unsigned ReadIt(unsigned n, void* p)
	{
		if (n > data.size() - at) throw 1;
		memcpy(p, data.data() + at, n);
		at += n;
		return n;
	}
};

static unsigned long long LargestFree()
{
	unsigned long long best = 0;
	MEMORY_BASIC_INFORMATION m;
	for (char* p = 0; VirtualQuery(p, &m, sizeof(m)) == sizeof(m);)
	{
		if (m.State == MEM_FREE && m.RegionSize > best) best = m.RegionSize;
		char* next = (char*)m.BaseAddress + m.RegionSize;
		if (next <= p) break;
		p = next;
	}
	return best;
}

static unsigned long long Committed()
{
	unsigned long long sum = 0;
	MEMORY_BASIC_INFORMATION m;
	for (char* p = 0; VirtualQuery(p, &m, sizeof(m)) == sizeof(m);)
	{
		if (m.State == MEM_COMMIT) sum += m.RegionSize;
		char* next = (char*)m.BaseAddress + m.RegionSize;
		if (next <= p) break;
		p = next;
	}
	return sum;
}

int main()
{
	using namespace ProxySaveBody;
	srand(7);
	std::string save(46u << 20, '\0');   // the size of a late save
	for (size_t i = 0; i < save.size(); ++i) save[i] = (char)(i * 2654435761u >> 24);

	// a whole load: calls of random length, each reading pieces (proxy_rt.cpp ServeStreamRead), then Advance (StreamInRet)
	{
		EngineStream s(save);
		Body b;
		unsigned char prefix[64];
		s.ReadIt(64, prefix);
		{
			std::string copy(save);
			b.Attach(copy, 64, 1000);
		}
		const unsigned long long before = Committed();
		bool same = true, early = false, inStep = true;
		uint32_t at = 0;
		while (at < b.size)
		{
			for (int k = 0; k < 4; ++k)
			{
				const uint32_t want = 1 + (uint32_t)rand() * 7 % 300000, give = want < b.Left(at) ? want : b.Left(at);
				if (b.freed) early = true;
				else same = same && memcmp(b.body.data() + at, save.data() + at, give) == 0;
				at += give;
			}
			Advance(s, b, at);
			inStep = inStep && b.advanced == (at < 64 ? 64 : at) && s.at == b.advanced;
			if (b.AllRead()) b.Free();
		}
		Check("load: every byte is the save's", same);
		Check("load: the engine stream stands where the DLL stands after every call", inStep);
		Check("load: nothing is given back before the last byte", !early);
		Check("load: given back at the last byte", b.freed && b.body.capacity() < 64);
		Check("load: at least 46 MB less committed", before - Committed() >= (46ull << 20));
		Check("after the load: a read at the end gets nothing", b.Left(at) == 0);
		Advance(s, b, b.size + 100);
		Check("after the load: the stream's end is not passed", s.at == save.size());
	}
	// the idle rule, also over the wrap of GetTickCount
	{
		Body b;
		std::string copy(save, 0, 100000);
		b.Attach(copy, 64, 0xFFFFF000u);
		Check("idle: not after 29.999 s", !b.Idle(0xFFFFF000u + 29999u));
		Check("idle: after 30 s", b.Idle(0xFFFFF000u + 30000u));
	}
	// a read after the idle rule gave the bytes back
	{
		const std::string data(save, 0, 100000);
		EngineStream s(data);
		unsigned char prefix[64];
		s.ReadIt(64, prefix);
		Body b;
		std::string copy(data);
		b.Attach(copy, 64, 0);
		Advance(s, b, 5000);
		b.Free();
		std::vector<uint8_t> out;
		Check("late read: goes on exactly", ReadFreed(s, b, 5000, 300, out) == 300 && memcmp(&out[0], data.data() + 5000, 300) == 0 &&
		      b.advanced == 5300 && b.served == 5300);
		Check("late read: elsewhere gives nothing and moves nothing", ReadFreed(s, b, 100, 50, out) == 0 && s.at == 5300);
		Check("late read: past the end gives nothing", ReadFreed(s, b, 5300, 200000, out) == 0);
		// the call ends: its bytes are already taken from the engine stream
		Advance(s, b, 5300);
		Check("late read: the end of the call moves nothing twice", s.at == 5300);
	}
	printf("largest free block now %.1f MB\n", LargestFree() / 1048576.0);
	printf("save_body_test: %d/%d checks passed\n", g_passed, g_checks);
	return g_passed == g_checks ? 0 : 1;
}
