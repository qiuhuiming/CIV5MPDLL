// proxy_memory.h - the address space of the 32-bit game: what fills it, and whether a large allocation is still safe.
// Hand-written.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The game is a 32-bit program with at most 4 GB of address space. Three crashes of 2027-01-02 (after 118, 171 and 73
// minutes) ended the same way: about 45 MB were free in all, no free block was larger than 1.0 MB, and the next larger
// allocation failed (twice the 4 MB buffer of a save, once inside the graphics driver). This module
//   - writes one line a minute to sp64proxy.log that splits the memory by its kind, so that a log says what grows:
//     graphics (write-combined pages: the D3D driver's buffers), private blocks by size, mapped files and sections, images,
//     and the buffers of the proxy itself;
//   - tells the live reload of the ice (proxy_livereload.h) when the memory is too short for it.
// One walk over the address space is one VirtualQuery per region (about 8,500 late in a game). No heap is used.
#pragma once
#include <stddef.h>

namespace ProxyMemory
{
struct Sample
{
	unsigned long long committed, reserved, free, largestFree;   // bytes; reserved = address space taken, no memory behind
	unsigned long long image, graphics, mapped, priv;            // committed, by kind; graphics = write-combined pages
	unsigned long long privLarge, privMedium, privSmall;         // priv by the region's size
	unsigned long regions, top;
};
const unsigned long kLargeRegion = 1024 * 1024, kMediumRegion = 64 * 1024;   // privLarge: from 1 MB, privMedium: from 64 KB

Sample Take();

// A reload of the ice took 21 to 29 MB in those games. Below these limits it waits.
const unsigned long long kReloadFree = 96ull << 20, kReloadBlock = 32ull << 20;
bool TooShortForReload(const Sample& s);
// The hook for proxy_livereload.h: takes a sample; text receives the two numbers that decide.
bool ReloadMustWait(char* text, size_t cap);

// From ProxyRtInt::BeforeUpdate (the EXE's main thread), once per ICvGame1::Update: true with the line at most once per
// kLineMs. saveBody: what the proxy holds of a loaded save (ProxyRt::SaveBodyUpkeep).
const unsigned long kLineMs = 60000;
bool OnUpdate(unsigned long long saveBody, char* line, size_t cap);
}  // namespace ProxyMemory
