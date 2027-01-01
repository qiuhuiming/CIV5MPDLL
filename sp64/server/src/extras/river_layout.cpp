// SPDX-License-Identifier: GPL-3.0-or-later
#include "river_layout.h"
#include "feed/srv_feed.h"
#include "mountain_ranges.h"
#include <algorithm>
#include <cmath>

namespace srvextras { namespace rivers {

namespace { const int8_t kMountain = 0, kOcean = 3, kIce = 0; }   // PLOT_MOUNTAIN, PLOT_OCEAN, FEATURE_ICE: the feed keeps the DLL's types

//                       earth  largest beside pitch gap    gapPitch spread smoothing margin shortest longest
const Style kRiverStyle = {false, 24,     0.63f, 1,    1.35f, 0.35f,   0,     1,        0,     8,       28};
// The steps are a third of a plot. The name of a small range stays in its middle, a long one may follow the view.
const Style kRangeStyle = {true,  26,     0,     1.73f, 1.2f, 0,       1.4f,  12,       6,     12,      36};
// Steps as in a range, always on a straight line.
const Style kWaterStyle = {false, 26,     0,     1.73f, 1.2f, 0,       1,     0,        0,     0,       1};

void Layout::update(const SrvFeed::PlotRecord* plots, uint32_t key, unsigned w, unsigned h, bool wrapX, const AllNames& names)
{
	using c5r::heightfield::kMaxPlots;
	if(!plots || w == 0 || h == 0 || w > kMaxPlots || h > kMaxPlots)
	{
		*this = Layout();
		return;
	}
	bool changed = w != m_w || h != m_h || m_wrap != wrapX || !(m_names == names);
	if(!changed && key == m_key)
		return;
	m_key = key;
	m_w = w;
	m_h = h;
	m_wrap = wrapX;
	m_names = names;
	m_bits.resize(size_t(w) * h);
	m_mountain.resize(m_bits.size());
	m_water.resize(m_bits.size());
	for(size_t i = 0; i < m_bits.size(); ++i)
	{
		// Never invent edges from the old 'river on some edge' flag.
		const uint8_t bits = (plots[i].known & SrvFeed::kPlotKnownRiverEdges) ? uint8_t(plots[i].riverEdges & 7) : 0;
		const uint8_t mountain = (plots[i].known & 1) && plots[i].plotType == kMountain;
		const waters::Plot water = !(plots[i].known & 1) || plots[i].plotType != kOcean ? waters::Plot::Land :
			plots[i].feature == kIce ? waters::Plot::Ice : waters::Plot::Water;
		changed = changed || m_bits[i] != bits || m_mountain[i] != mountain || m_water[i] != water;
		m_bits[i] = bits;
		m_mountain[i] = mountain;
		m_water[i] = water;
	}
	if(!changed)
		return;

	m_places.clear();
	const SrvFeed::MapNaming none;
	if(names.rivers.option)
	{
		const bool english = names.rivers.option == 2;
		std::vector<River> rivers = Trace(int(w), int(h), wrapX, m_bits);
		NameRivers(rivers, int(w), int(h), wrapX, m_bits, names.rivers.naming ? *names.rivers.naming : none, english);
		for(River& river : rivers)
		{
			Place place;
			place.name = std::move(river.name);
			place.english = english;
			place.paths.push_back(std::move(river.edges));
			m_places.push_back(std::move(place));
		}
	}
	if(names.ranges.option)
	{
		const bool english = names.ranges.option == 2;
		std::vector<Range> ranges = TraceRanges(int(w), int(h), wrapX, m_mountain);
		NameRanges(ranges, int(w), int(h), wrapX, names.ranges.naming ? *names.ranges.naming : none, english);
		for(Range& range : ranges)
		{
			Place place;
			place.style = &kRangeStyle;
			place.name = std::move(range.name);
			place.english = english;
			place.paths.push_back(std::move(range.ridge));
			place.plots = std::move(range.plots);
			place.needed = kSmallestRange;
			m_places.push_back(std::move(place));
		}
	}
	if(names.waters.option)
	{
		const bool english = names.waters.option == 2;
		std::vector<waters::Area> areas = waters::Find(int(w), int(h), wrapX, m_water);
		const std::vector<std::wstring> found = waters::Name(areas, int(w), int(h), wrapX,
		                                                     names.waters.naming ? *names.waters.naming : SrvFeed::WaterNaming(), english);
		for(size_t i = 0; i < areas.size(); ++i)
		{
			static const float growth[] = {0, 0, 0.5f, 1};   // by kind: an ocean has the largest letters
			Place place;
			place.style = &kWaterStyle;
			place.name = found[i];
			place.english = english;
			place.paths = std::move(areas[i].lines);
			// A glimpse of the coast does not give an ocean away.
			place.needed = (std::min)(size_t(30), (areas[i].plots.size() + 1) / 2);
			place.plots = std::move(areas[i].plots);
			place.growth = growth[int(areas[i].kind)];
			m_places.push_back(std::move(place));
		}
	}
	m_labels.assign(m_places.size(), Label());
	m_time = -1;
}

namespace {
const float kCentre = 0.25f;     // a name within this share of the view from its middle stays where it is
const float kCloser = 0.1f;      // and one outside moves only for at least this much
const double kRest = 0.3;        // seconds without camera motion before a name moves
const float kFade = 0.25f;       // seconds to fade a name in or out
const float kEmphasis = 0.3f;    // extra size, and again extra spacing, of the longest paths

struct Point
{
	float x, y;
	Point operator+(Point p) const { return {x+p.x, y+p.y}; }
	Point operator-(Point p) const { return {x-p.x, y-p.y}; }
	Point operator*(float s) const { return {x*s, y*s}; }
	float length() const { return std::sqrt(x*x + y*y); }
};

// The explored plots of a place, all of them or as many as it needs.
bool Known(const View& v, const Place& place)
{
	size_t known = 0;
	for(size_t i = 0; i < place.plots.size() && known < place.needed; ++i)
		known += v.states[place.plots[i]] != c5r::fow::PlotState::Unexplored;
	return known >= place.needed;
}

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
	// Keep a guard band for the tangent and smoothing near a screen edge, and for a name that is leaving the view.
	const float band = (std::max)(256.0f, 0.4f * v.height);
	return pixel.x >= -band && pixel.x <= v.width + band && pixel.y >= -band && pixel.y <= v.height + band;
}

// How a name is set on its path. 'held' names were on screen in the last frame: they may be cut by the screen edge,
// and the looser limits keep a small change of perspective from dropping them. A 'fading' name no longer fits: it only has
// to keep its place on the land until it is gone.
struct Setting
{
	float growth;
	bool held, vertical, fading;
};

// One explored stretch of a path near the view. Interpolate by screen distance. Equal steps in hex or
// world space would bunch up individual letters on steep turns or near the horizon.
struct Line
{
	size_t path = 0;       // of the place
	size_t start = 0;      // edge of the first corner
	size_t from = 0, to = 0;   // corners that the middle of a name may take
	float growth = 0;      // emphasis for the length of the whole explored stretch, also outside the view
	std::vector<Point> corners, points;
	std::vector<float> distance;

	void smooth(int passes)
	{
		// A weighted average removes the 60-degree alternating bends of a straight
		// bank, without crossing a hidden edge or pulling the ends of the line in.
		points = corners;
		for(; passes > 0; --passes)
		{
			Point before = points[0];
			for(size_t i = 1; i+1 < points.size(); ++i)
			{
				const Point here = points[i];
				points[i] = (before + here*2 + points[i+1]) * 0.25f;
				before = here;
			}
		}
		distance.assign(points.size(), 0);
		for(size_t i = 1; i < points.size(); ++i)
			distance[i] = distance[i-1] + (points[i] - points[i-1]).length();
	}

	// Past its ends the line goes on straight, for a fading name that has become longer than the line.
	Point at(float s) const
	{
		if(s <= 0) return beyond(points[0], points[1], s);
		if(s >= distance.back()) return beyond(points.back(), points[points.size()-2], distance.back() - s);
		const size_t i = size_t(std::upper_bound(distance.begin(), distance.end(), s) - distance.begin());
		return points[i-1] + (points[i] - points[i-1]) * ((s-distance[i-1]) / (distance[i]-distance[i-1]));
	}

	static Point beyond(Point end, Point inner, float s)   // s <= 0
	{
		const Point d = inner - end;
		const float len = d.length();
		return len > 0 ? end + d * (s / len) : end;
	}

	// Sets style.vertical and, for a held name, clipped.
	bool tryName(const View& v, const Place& place, size_t anchor, Setting& style,
	             const std::vector<Glyph>& others, std::vector<Glyph>& letters, bool* clipped = nullptr) const
	{
		const std::wstring& name = place.name;
		const Style& look = *place.style;
		const bool english = place.english;
		const float mid = distance[anchor];
		const float pitch = 0.5f * (distance[anchor+1] - distance[anchor-1]) * look.pitch;
		const float scale = (std::max)(0.85f, (std::min)(2.0f, float(v.height) / 1080));
		if(name.empty() || pitch <= 9 * scale)
			return false;
		const float plain = (std::min)(look.largest * scale, 14 * scale + 0.17f * pitch);
		const float larger = 1 + kEmphasis * style.growth;
		const float em = plain * larger;
		const float spacing = larger * larger * (1 + look.spread * style.growth) *
			(english ? 0.72f * plain : (std::min)(2.25f * plain, look.gap * plain + look.gapPitch * pitch));
		const float half = 0.5f * spacing * float(name.size()-1);
		if(!style.fading && (mid < half+em || distance.back()-mid < half+em))
			return false;
		const float opacity = (std::min)(0.97f, (pitch/scale - 9) * 0.16f);
		const Point axis = at(mid+half) - at(mid-half);
		const float steep = !style.held ? 1.4f : style.vertical ? 1.2f : 1.6f;
		const bool vertical = style.fading ? style.vertical : !english && std::abs(axis.y) > steep * std::abs(axis.x);
		const float dir = (vertical ? axis.y : axis.x) < 0 ? -1.0f : 1.0f;
		size_t inView = 0;
		bool cut = false;
		letters.clear();
		for(size_t i = 0; i < name.size(); ++i)
		{
			const float s = mid + dir * (float(i)*spacing - half);
			const float step = (std::max)(em, pitch * 0.8f);
			const Point d = (at(s+step) - at(s-step)) * dir;
			const float len = d.length();
			if(len <= 0 || (!style.fading && (len < step * (style.held ? 0.65f : 0.75f) ||
			                                  (vertical ? d.y : d.x) < (style.held ? -0.12f : -0.05f) * len)))
				return false;  // hairpin or a reversed letter
			// Keep the blue channel of a river legible beside the lettering. Steep
			// Chinese runs read top to bottom with upright glyphs.
			const Point p = at(s) + Point{d.y,-d.x} * (look.beside * em / len);
			if(p.x < em || p.y < em || p.x+em > v.width || p.y+em > v.height)
			{
				if(!style.held)
					return false;
				cut = true;
			}
			inView += p.x > -em && p.y > -em && p.x-em < v.width && p.y-em < v.height;
			const float angle = vertical ? 0 : std::atan2(d.y, d.x);
			if(style.fading)
			{
				letters.push_back({name[i], p.x, p.y, angle, em, opacity, look.earth});
				continue;
			}
			if(!letters.empty() && std::abs(letters.back().angle - angle) > (english ? 0.62f : 1.1f) * (style.held ? 1.2f : 1))
				return false;
			for(const Glyph& g : letters)
				if((p - Point{g.x,g.y}).length() < (english ? 0.54f : 1.1f) * (style.held ? 0.9f : 1) * em)
					return false;
			for(const Glyph& g : others)
				if((p - Point{g.x,g.y}).length() < (g.size+em) * (style.held ? 0.95f : 1.1f))
					return false;
			letters.push_back({name[i], p.x, p.y, angle, em, opacity, look.earth});
		}
		style.vertical = vertical;
		if(clipped)
			*clipped = cut;
		return inView != 0;
	}
};

// The explored stretches of a path near the view, in one copy of a wrapping map.
void Gather(const View& v, const Place& place, size_t path, float offset, std::vector<Line>& out)
{
	const Style& look = *place.style;
	const std::vector<Edge>& edges = place.paths[path];
	using c5r::fow::PlotState;
	auto explored = [&](size_t i) {
		const Edge& e = edges[i];
		return e.plot >= 0 && e.neighbor >= 0 && v.states[e.plot] != PlotState::Unexplored && v.states[e.neighbor] != PlotState::Unexplored;
	};
	const size_t first = out.size(), n = edges.size();
	for(size_t i = 0; i < n; ++i)
	{
		if(!explored(i))
			continue;
		size_t end = i + 1;
		while(end < n && explored(end))
			++end;
		// The length on the map, not on the screen: zooming or panning must not change the lettering.
		const float length = place.growth >= 0 ? place.growth :
			(float(end - i) - float(look.shortest)) / float(look.longest - look.shortest);
		const float growth = (std::max)(0.0f, (std::min)(1.0f, length));
		const size_t margin = (std::min)(look.margin, (end - i) / 2), from = i + margin, to = end - margin;
		bool open = false;
		for(; i < end; ++i)
		{
			Point a{}, b{};
			if((!open && !Project(v, edges[i].a, offset, a)) || !Project(v, edges[i].b, offset, b))
			{
				open = false;
				continue;
			}
			if(!open)
			{
				out.emplace_back();
				out.back().path = path;
				out.back().start = i;
				out.back().from = from;
				out.back().to = to;
				out.back().growth = growth;
				out.back().corners.push_back(a);
				open = true;
			}
			out.back().corners.push_back(b);
		}
	}
	out.erase(std::remove_if(out.begin() + first, out.end(), [](const Line& l) { return l.corners.size() < 4; }), out.end());
	for(size_t i = first; i < out.size(); ++i)
		out[i].smooth(look.smoothing);
}

// From the middle of the view: 0.5 at the middle of an edge.
float OffCentre(const View& v, Point p)
{
	return Point{p.x / v.width - 0.5f, p.y / v.height - 0.5f}.length();
}

struct Spot
{
	size_t path = 0, anchor = 0;
	float growth = 0, off = 0;
	int tier = 4;          // 0 large and central, 1 central, 2 large, 3 neither
	bool vertical = false;
	Point mid{};
};

int Tier(float off, bool large) { return (off <= kCentre ? 0 : 2) + (large ? 0 : 1); }

// The best place for a whole name: near the middle of the view first, then in the size for its length.
bool FindSpot(const View& v, const Place& place, const std::vector<Line>& lines,
              const std::vector<Glyph>& others, Spot& spot, std::vector<Glyph>& letters)
{
	struct Candidate { float off; const Line* line; size_t point; };
	std::vector<Candidate> all;
	for(const Line& line : lines)
		for(size_t i = 1; i + 1 < line.points.size(); ++i)
		{
			const Point p = line.points[i];
			if(line.start + i < line.from || line.start + i > line.to)
				continue;
			if(p.x >= 0 && p.y >= 0 && p.x <= v.width && p.y <= v.height)
				all.push_back({OffCentre(v, p), &line, i});
		}
	std::stable_sort(all.begin(), all.end(), [](const Candidate& a, const Candidate& b) { return a.off < b.off; });
	for(int tier = 0; tier < 4; ++tier)
		for(const Candidate& c : all)
		{
			const bool large = tier % 2 == 0;
			if(Tier(c.off, large) != tier || (!large && c.line->growth == 0))
				continue;
			Setting style = {large ? c.line->growth : 0, false, false, false};
			if(!c.line->tryName(v, place, c.point, style, others, letters))
				continue;
			spot.path = c.line->path;
			spot.anchor = c.line->start + c.point;
			spot.growth = style.growth;
			spot.off = c.off;
			spot.tier = tier;
			spot.vertical = style.vertical;
			spot.mid = c.line->points[c.point];
			return true;
		}
	return false;
}
}  // namespace

void Layout::place(const View& v, double now, std::vector<Glyph>& out)
{
	out.clear();
	const auto& g = v.grid;
	if(!v.states || !v.viewProj || !v.width || !v.height || g.wrapX != m_wrap ||
	   !c5r::heightfield::gridFitsMap(g, m_w, m_h) || !g.samplesX || !g.samplesY ||
	   g.h.size() != size_t(g.samplesX) * g.samplesY)
		return;

	const bool first = m_time < 0;   // a new map appears with its names, without a fade
	const float fade = first ? 1 : float((std::max)(0.0, now - m_time)) / kFade;
	m_time = now;

	const float period = float(g.samplesX-1) * g.sx;
	std::vector<std::vector<Line>> lines(m_places.size());
	std::vector<Glyph> letters, fading;
	// Names on screen keep their place on the path, so they move with the land while the camera moves.
	// They go first: a name that comes into view must not push one away. One that no longer fits, as in a smaller view,
	// fades out where it is before it gets a new place: it never jumps.
	for(size_t i = 0; i < m_places.size(); ++i)
	{
		if(Known(v, m_places[i]))
			for(float offset : {0.0f, -period, period})
				for(size_t path = 0; path < m_places[i].paths.size() && (offset == 0 || m_wrap); ++path)
					Gather(v, m_places[i], path, offset, lines[i]);
		Label& label = m_labels[i];
		if(!label.shown)
			continue;
		label.shown = false;
		for(const Line& line : lines[i])
		{
			if(label.path != line.path || label.anchor <= line.start || label.anchor - line.start + 1 >= line.points.size())
				continue;
			const size_t point = label.anchor - line.start;
			Setting style = {label.growth, true, label.vertical, false};
			if(!line.tryName(v, m_places[i], point, style, out, letters, &label.clipped))
			{
				style = {label.growth, true, label.vertical, true};
				if(!line.tryName(v, m_places[i], point, style, out, letters))
					continue;
				label.leaving = true;
			}
			label.alpha = (std::min)(1.0f, label.alpha + (label.leaving ? -fade : fade));
			if(label.alpha <= 0)
				break;   // faded out: a new place below
			label.shown = true;
			label.vertical = style.vertical;
			const Point mid = line.points[point];
			if((mid - Point{label.x, label.y}).length() > 0.75f)
			{
				label.x = mid.x;
				label.y = mid.y;
				label.rest = now;
			}
			label.off = OffCentre(v, mid);
			label.large = label.growth > line.growth - 0.25f;
			label.index = out.size();
			for(Glyph& letter : letters)
				letter.opacity *= label.alpha;
			std::vector<Glyph>& to = style.fading ? fading : out;   // the other names on screen need not avoid it
			to.insert(to.end(), letters.begin(), letters.end());
			break;
		}
	}

	out.insert(out.end(), fading.begin(), fading.end());   // but new ones must
	std::vector<Glyph> others;
	for(size_t i = 0; i < m_places.size(); ++i)
	{
		Label& label = m_labels[i];
		Spot spot;
		if(!label.shown)
		{
			if(!FindSpot(v, m_places[i], lines[i], out, spot, letters))
				continue;
			label = Label();
			label.shown = true;
			label.path = spot.path;
			label.anchor = spot.anchor;
			label.growth = spot.growth;
			label.vertical = spot.vertical;
			label.alpha = first ? 1.0f : 0.0f;
			label.x = spot.mid.x;
			label.y = spot.mid.y;
			label.rest = now;
			label.index = out.size();
			for(Glyph& letter : letters)
				letter.opacity *= label.alpha;
			out.insert(out.end(), letters.begin(), letters.end());
			continue;
		}
		// Only once the camera rests does a name fade over to a clearly better place.
		const int tier = Tier(label.off, label.large);
		if(label.leaving || now - label.rest < kRest || (tier == 0 && !label.clipped))
			continue;
		label.rest = now;   // look again after another rest, not in every frame
		others.assign(out.begin(), out.begin() + label.index);
		others.insert(others.end(), out.begin() + label.index + m_places[i].name.size(), out.end());
		if(FindSpot(v, m_places[i], lines[i], others, spot, letters))
			label.leaving = label.clipped || spot.tier < tier || (spot.tier == tier && tier >= 2 && spot.off < label.off - kCloser);
	}
}

}}  // namespace srvextras::rivers
