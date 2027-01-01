// SPDX-License-Identifier: GPL-3.0-or-later
#include "river_layout.h"
#include "feed/srv_feed.h"
#include <algorithm>
#include <cmath>

namespace srvextras { namespace rivers {

void Layout::update(const SrvFeed::PlotRecord* plots, uint32_t key, unsigned w, unsigned h, bool wrapX, bool english)
{
	using c5r::heightfield::kMaxPlots;
	if(!plots || w == 0 || h == 0 || w > kMaxPlots || h > kMaxPlots)
	{
		*this = Layout();
		return;
	}
	bool changed = w != m_w || h != m_h || m_wrap != wrapX || m_english != english;
	if(!changed && key == m_key)
		return;
	m_key = key;
	m_w = w;
	m_h = h;
	m_wrap = wrapX;
	m_english = english;
	m_bits.resize(size_t(w) * h);
	for(size_t i = 0; i < m_bits.size(); ++i)
	{
		// Never invent edges from the old 'river on some edge' flag.
		const uint8_t bits = (plots[i].known & SrvFeed::kPlotKnownRiverEdges) ? uint8_t(plots[i].riverEdges & 7) : 0;
		changed = changed || m_bits[i] != bits;
		m_bits[i] = bits;
	}
	if(changed)
		m_rivers = Trace(int(w), int(h), wrapX, m_bits, english);
}

namespace {
struct Point
{
	float x, y;
	Point operator+(Point p) const { return {x+p.x, y+p.y}; }
	Point operator-(Point p) const { return {x-p.x, y-p.y}; }
	Point operator*(float s) const { return {x*s, y*s}; }
	float length() const { return std::sqrt(x*x + y*y); }
};

bool Project(const View& v, Corner c, float offset, Point& pixel)
{
	const auto& g = v.grid;
	const float q = float(c.q3) / 3, r = float(c.r3) / 3;
	const float* m = g.hexToWorld;
	const float sx = q*m[0] + r*m[4] + m[12], sy = q*m[1] + r*m[5] + m[13];
	if(!(std::abs(sx) < 1e8f && std::abs(sy) < 1e8f))
		return false;
	const float x = sx*g.sx - g.ox + offset, y = sy*g.sy - g.oy;
	const float z = c5r::heightfield::heightAtSample(g, int(std::floor(sx)), int(std::floor(sy)));
	const float* p = v.viewProj;
	auto clip = [&](int i) { return x*p[i] + y*p[i+4] + z*p[i+8] + p[i+12]; };
	const float w = clip(3);
	if(!(w > 0.00001f && clip(2) >= 0 && clip(2) <= w))
		return false;
	pixel = {(1 + clip(0)/w) * (0.5f * v.width), (1 - clip(1)/w) * (0.5f * v.height)};
	// Keep a guard band for the tangent and smoothing near a screen edge.
	return pixel.x >= -256 && pixel.x <= v.width + 256.0f && pixel.y >= -256 && pixel.y <= v.height + 256.0f;
}

// Interpolate by screen distance. Equal steps in hex or world space would bunch up
// individual letters on steep turns or near the horizon.
struct Line
{
	std::vector<Point> corners, points;
	std::vector<float> distance;
	std::vector<Glyph> candidate;

	void smooth()
	{
		// A weighted average removes the 60-degree alternating bends of a straight
		// bank, without crossing a hidden edge or pulling the ends of the line in.
		points = corners;
		distance.resize(points.size());
		distance[0] = 0;
		for(size_t i = 1; i < points.size(); ++i)
		{
			if(i+1 < points.size())
				points[i] = (corners[i-1] + corners[i]*2 + corners[i+1]) * 0.25f;
			distance[i] = distance[i-1] + (points[i] - points[i-1]).length();
		}
	}

	Point at(float s) const
	{
		if(s <= 0) return points.front();
		if(s >= distance.back()) return points.back();
		const size_t i = size_t(std::upper_bound(distance.begin(), distance.end(), s) - distance.begin());
		return points[i-1] + (points[i] - points[i-1]) * ((s-distance[i-1]) / (distance[i]-distance[i-1]));
	}

	bool tryName(const View& v, const std::wstring& name, bool english, size_t anchor, std::vector<Glyph>& out)
	{
		const float mid = distance[anchor];
		const float pitch = 0.5f * (distance[anchor+1] - distance[anchor-1]);
		const float scale = (std::max)(0.85f, (std::min)(2.0f, float(v.height) / 1080));
		if(pitch <= 9 * scale)
			return false;
		const float em = (std::min)(24 * scale, 14 * scale + 0.17f * pitch);
		const float spacing = english ? 0.72f * em : (std::min)(2.25f * em, 1.35f * em + 0.35f * pitch);
		const float half = 0.5f * spacing * float(name.size()-1);
		if(mid < half+em || distance.back()-mid < half+em)
			return false;
		const float opacity = (std::min)(0.97f, (pitch/scale - 9) * 0.16f);
		const Point axis = at(mid+half) - at(mid-half);
		const bool vertical = !english && std::abs(axis.y) > 1.4f * std::abs(axis.x);
		const float dir = (vertical ? axis.y : axis.x) < 0 ? -1.0f : 1.0f;
		candidate.clear();
		for(size_t i = 0; i < name.size(); ++i)
		{
			const float s = mid + dir * (float(i)*spacing - half);
			const float step = (std::max)(em, pitch * 0.8f);
			const Point d = (at(s+step) - at(s-step)) * dir;
			const float len = d.length();
			if(len < step * 0.75f || (vertical ? d.y : d.x) < -0.05f * len)
				return false;  // hairpin or a reversed letter
			// Keep the blue channel legible beside the lettering. Steep Chinese
			// runs read top to bottom with upright glyphs.
			const Point p = at(s) + Point{d.y,-d.x} * (0.63f * em / len);
			if(p.x < em || p.y < em || p.x+em > v.width || p.y+em > v.height)
				return false;
			const float angle = vertical ? 0 : std::atan2(d.y, d.x);
			if(!candidate.empty() && std::abs(candidate.back().angle - angle) > (english ? 0.62f : 1.1f))
				return false;
			for(const Glyph& g : candidate)
				if((p - Point{g.x,g.y}).length() < (english ? 0.54f : 1.1f)*em)
					return false;
			for(const Glyph& g : out)
				if((p - Point{g.x,g.y}).length() < (g.size+em)*1.1f)
					return false;
			candidate.push_back({name[i], p.x, p.y, angle, em, opacity});
		}
		out.insert(out.end(), candidate.begin(), candidate.end());
		return true;
	}

	bool finish(const View& v, const River& river, size_t start, bool english, std::vector<Glyph>& out)
	{
		if(corners.size() < 4)
			return false;
		smooth();
		// Seek outwards from the same river vertex as the camera pans. Clipping a
		// distant endpoint must not move a label that still fits in the viewport.
		const size_t middle = (river.edges.size() + 1) / 2;
		const size_t last = points.size() - 2;
		const size_t anchor = middle <= start ? 1 : (std::min)(last, middle-start);
		for(size_t k = 0; k < last; ++k)
		{
			if(anchor > k && tryName(v, river.name, english, anchor-k, out))
				return true;
			if(k && anchor+k <= last && tryName(v, river.name, english, anchor+k, out))
				return true;
		}
		return false;
	}

	bool place(const View& v, const River& river, bool english, float offset, std::vector<Glyph>& out)
	{
		corners.clear();
		size_t start = 0;
		for(size_t i = 0; i < river.edges.size(); ++i)
		{
			using c5r::fow::PlotState;
			const Edge& e = river.edges[i];
			Point a{}, b{};
			if(e.neighbor >= 0 && v.states[e.plot] != PlotState::Unexplored && v.states[e.neighbor] != PlotState::Unexplored &&
			   (!corners.empty() || Project(v, e.a, offset, a)) && Project(v, e.b, offset, b))
			{
				if(corners.empty())
				{
					start = i;
					corners.push_back(a);
				}
				corners.push_back(b);
			}
			else if(!corners.empty())
			{
				if(finish(v, river, start, english, out))
					return true;
				corners.clear();
			}
		}
		return finish(v, river, start, english, out);
	}
};
}  // namespace

void Layout::place(const View& v, std::vector<Glyph>& out) const
{
	out.clear();
	const auto& g = v.grid;
	if(!v.states || !v.viewProj || !v.width || !v.height || g.wrapX != m_wrap ||
	   !c5r::heightfield::gridFitsMap(g, m_w, m_h) || !g.samplesX || !g.samplesY ||
	   g.h.size() != size_t(g.samplesX) * g.samplesY)
		return;

	Line line;
	const float period = float(g.samplesX-1) * g.sx;
	for(const River& river : m_rivers)
	{
		if(line.place(v, river, m_english, 0, out) || !m_wrap)
			continue;
		if(!line.place(v, river, m_english, -period, out))
			line.place(v, river, m_english, period, out);
	}
}

}}  // namespace srvextras::rivers
