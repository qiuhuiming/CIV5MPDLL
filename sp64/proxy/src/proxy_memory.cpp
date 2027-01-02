// proxy_memory.cpp - see proxy_memory.h. Hand-written.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "proxy_memory.h"
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace ProxyMemory
{
Sample Take()
{
	Sample s;
	memset(&s, 0, sizeof(s));
	SYSTEM_INFO si;
	GetSystemInfo(&si);
	uintptr_t at = reinterpret_cast<uintptr_t>(si.lpMinimumApplicationAddress);
	const uintptr_t top = reinterpret_cast<uintptr_t>(si.lpMaximumApplicationAddress);
	s.top = static_cast<unsigned long>(top);
	while (at < top)
	{
		MEMORY_BASIC_INFORMATION mbi;
		if (VirtualQuery(reinterpret_cast<LPCVOID>(at), &mbi, sizeof(mbi)) != sizeof(mbi) || mbi.RegionSize == 0) break;
		const unsigned long long len = mbi.RegionSize;
		++s.regions;
		if (mbi.State == MEM_FREE)
		{
			s.free += len;
			if (len > s.largestFree) s.largestFree = len;
		}
		else if (mbi.State == MEM_RESERVE)
			s.reserved += len;
		else
		{
			s.committed += len;
			if (mbi.Type == MEM_IMAGE) s.image += len;
			else if (mbi.Protect & PAGE_WRITECOMBINE) s.graphics += len;
			else if (mbi.Type == MEM_MAPPED) s.mapped += len;
			else
			{
				s.priv += len;
				if (len >= kLargeRegion) s.privLarge += len;
				else if (len >= kMediumRegion) s.privMedium += len;
				else s.privSmall += len;
			}
		}
		const uintptr_t next = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
		if (next <= at) break;
		at = next;
	}
	return s;
}

bool TooShortForReload(const Sample& s)
{
	return s.free < kReloadFree || s.largestFree < kReloadBlock;
}

bool ReloadMustWait(char* text, size_t cap)
{
	const Sample s = Take();
	if (text && cap)
		_snprintf_s(text, cap, _TRUNCATE, "free %.1f MB, largest free block %.1f MB", s.free / 1048576.0, s.largestFree / 1048576.0);
	return TooShortForReload(s);
}

bool OnUpdate(unsigned long long saveBody, char* line, size_t cap)
{
	static bool s_any = false;
	static DWORD s_last = 0;
	const DWORD now = GetTickCount();
	if (s_any && now - s_last < kLineMs) return false;
	s_any = true;
	s_last = now;
	LARGE_INTEGER f, a, b;
	QueryPerformanceFrequency(&f);
	QueryPerformanceCounter(&a);
	const Sample s = Take();
	QueryPerformanceCounter(&b);
	const double mb = 1048576.0;
	_snprintf_s(line, cap, _TRUNCATE,
	            "memory 60s: free %.1f MB, largest free block %.1f MB, reserved %.1f MB | graphics %.1f MB, private by region "
	            "size: 1 MB and more %.1f, 64 KB and more %.1f, smaller %.1f MB | mapped %.1f MB, images %.1f MB | save body "
	            "%.1f MB | %lu regions, %.1f ms",
	            s.free / mb, s.largestFree / mb, s.reserved / mb, s.graphics / mb, s.privLarge / mb, s.privMedium / mb,
	            s.privSmall / mb, s.mapped / mb, s.image / mb, saveBody / mb, s.regions,
	            (b.QuadPart - a.QuadPart) * 1000.0 / f.QuadPart);
	return true;
}
}  // namespace ProxyMemory
