// proxy_save_body.h - the save file's inflated body, from which the proxy serves a save load (proxy_rt.cpp).
// Hand-written; cut out of proxy_rt.cpp on 2027-01-02, when the bytes began to be given back after the load.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The bytes are one block of about 46 MB late in a game, inside the 32-bit game. They used to stay there until the next
// load. Now they go as soon as the DLL has read all of them, or when nothing was read for kIdleMs while the game runs.
// The object itself stays: a later call on the stream still finds its session and its position.
// Pure logic without a lock or a log, so tests/save_body can run it.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string>
#include <vector>

namespace ProxySaveBody
{
const uint32_t kIdleMs = 30000;

// vp64 patch (2026-11-30, position awareness): `advanced` is how far the engine stream itself has been moved (by
// reading and discarding; it cannot be positioned), `served` the furthest byte of the body handed out. Reads are
// served at the absolute position the server names, so no cursor is needed and nested calls stay exact.
struct Body
{
	std::string body;
	uint64_t advanced, served, size;   // size: the body's length, also after the bytes are gone
	uint32_t lastRead;                 // GetTickCount of the last read
	bool freed;
	Body() : advanced(0), served(0), size(0), lastRead(0), freed(false) {}

	// Takes the bytes of `b`; the engine stream has been moved by `moved` bytes.
	void Attach(std::string& b, uint32_t moved, uint32_t now)
	{
		body.swap(b);
		size = body.size();
		advanced = moved;
		served = 0;
		lastRead = now;
		freed = false;
	}
	void Free()
	{
		std::string().swap(body);
		freed = true;
	}
	bool AllRead() const { return advanced >= size; }
	bool Idle(uint32_t now) const { return now - lastRead >= kIdleMs; }
	uint32_t Left(uint32_t absPos) const { return absPos < size ? (uint32_t)(size - absPos) : 0; }
};

// The engine's stream throws on a read past its end.
template <class Stream>
uint32_t ReadOrNothing(Stream& s, uint32_t n, uint8_t* p)
{
	try { return s.ReadIt(n, p); }
	catch (...) { return 0; }
}

// Moves the engine stream to `target` (what the DLL has consumed) by reading and discarding.
template <class Stream>
void Advance(Stream& s, Body& b, uint64_t target)
{
	static uint8_t scratch[65536];
	while (b.advanced < target)
	{
		const uint64_t left = target - b.advanced;
		const uint32_t got = ReadOrNothing(s, (uint32_t)(left < sizeof(scratch) ? left : sizeof(scratch)), scratch);
		if (!got) break;
		b.advanced += got;
	}
}

// A read after the bytes are gone: still exact when it goes on where the engine stream stands, otherwise nothing.
template <class Stream>
uint32_t ReadFreed(Stream& s, Body& b, uint32_t absPos, uint32_t n, std::vector<uint8_t>& out)
{
	out.resize(n ? n : 1);
	if (absPos != b.advanced || !n) return 0;
	const uint32_t got = ReadOrNothing(s, n, &out[0]);
	b.advanced += got;
	if (b.advanced > b.served) b.served = b.advanced;
	return got;
}
}  // namespace ProxySaveBody
