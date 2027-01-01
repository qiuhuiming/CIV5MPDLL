// srv_extras.cpp - the scene's extras module (ticket 4938). See srv_extras.h.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "srv_extras.h"
#include <stdio.h>
#include <chrono>
#include "feed/srv_feed.h"
#include "srv_extra_roads.h"
#include "srv_extra_visible_outline.h"
#include "sp64_options.h"
#include "river_layout.h"

namespace srvextras {

namespace {

class Extras : public SceneExtras
{
public:
	Extras() : m_outline(&Extras::Forward, this) {}

	void setLog(ExtrasLogFn log, void* ctx) override
	{
		m_log = log;
		m_logCtx = ctx;
	}

	void configure(const Sp64Opt::Options& o, bool fogConfigured) override
	{
		// the options' start log already names every extra's state and why (srv_options.cpp LogExtras); this module adds a
		// line only for what the options cannot know (the fog switched off for this server, an input missing at run time)
		// the ids read here are the list of srvextras::SceneExtrasWanted (srv_render_scene.cpp): keep the two in step
		const Sp64Opt::ExtraState s = Sp64Opt::Extra(o, Sp64Opt::kVisibleAreaOutline);
		m_outline.configure(s.on, nullptr, fogConfigured);
		m_names.rivers.option = Sp64Opt::Extra(o, Sp64Opt::kRiverNames).value;
		m_names.ranges.option = Sp64Opt::Extra(o, Sp64Opt::kMountainNames).value;
		m_names.waters.option = Sp64Opt::Extra(o, Sp64Opt::kWaterNames).value;
		if(labelsOn() && !fogConfigured)
		{
			Forward(this, "extras: map names: off, they require the fog of war plot table (render_fow=1)");
			labelsOff();
		}
	}

	bool labelsOn() const override { return m_names.rivers.option || m_names.ranges.option || m_names.waters.option; }
	bool anyOn() const override { return m_outline.on() || labelsOn(); }

	c5r::Status initDevice(ID3D11Device* dev) override { return m_outline.initDevice(dev); }

	void releaseDevice() override
	{
		m_outline.releaseDevice();
		m_text.reset();
	}

	void onBatch(const SrvFeed::Batch& b) override
	{
		// VisibleAreaOutline reads the fog scene's states, which took this batch's kind-3 events already; an extra that
		// reads events of its own takes them here
		m_batches++;
		m_events += (int64_t)b.events.size();
		if(b.riverNames)
			m_names.rivers.naming = b.riverNames;
		if(b.mountainNames)
			m_names.ranges.naming = b.mountainNames;
		if(b.waterNames)
			m_names.waters.naming = b.waterNames;
	}

	void draw(ID3D11DeviceContext* ctx, const ExtrasFrame& f) override
	{
		if(!m_outline.on())
			return;
		OutlineFrame of;
		of.grid = f.grid;
		of.states = f.fowStates;
		of.w = f.fowW;
		of.h = f.fowH;
		of.fogGeneration = f.fowGeneration;
		of.rtv = f.rtv;
		of.dsv = f.dsv;
		of.width = f.width;
		of.height = f.height;
		for(int i = 0; i < 16; ++i)
			of.viewProj[i] = f.viewProj[i];
		m_outline.frame(ctx, of);
	}

	void drawLabels(ID3D11DeviceContext* ctx, const ExtrasFrame& f) override
	{
		if(!labelsOn() || !f.grid || !f.plots || !f.fowStates)
			return;
		m_layout.update(f.plots, f.plotKey, f.fowW, f.fowH, f.grid->wrapX, m_names);
		const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
		m_layout.place({*f.grid, f.fowStates, f.viewProj, f.width, f.height}, now, m_glyphs);
		if(m_glyphs.empty())
			return;
		const auto status = m_text.draw(ctx, f.rtv, f.width, f.height, m_glyphs, f.layer);
		if(!status.ok())
		{
			Forward(this, ("extras: map names: off for this session: " + status.str()).c_str());
			labelsOff();
			m_text.reset();
		}
		else if(!m_drewNames)
		{
			char line[160];
			snprintf(line, sizeof(line), "extras: map names: first draw: %zu glyphs, %zu named places on map",
			         m_glyphs.size(), m_layout.count());
			Forward(this, line);
			m_drewNames = true;
		}
	}

	void totalsLine(char* out, size_t n) const override { m_outline.totalsLine(out, n); }

	VisibleOutline& outline() { return m_outline; }

private:
	void labelsOff() { m_names.rivers.option = m_names.ranges.option = m_names.waters.option = 0; }
	static void Forward(void* ctx, const char* line)
	{
		Extras* self = static_cast<Extras*>(ctx);
		if(self->m_log)
			self->m_log(self->m_logCtx, line);
	}
	ExtrasLogFn m_log = nullptr;
	void* m_logCtx = nullptr;
	VisibleOutline m_outline;
	rivers::AllNames m_names;
	bool m_drewNames = false;
	rivers::Layout m_layout;
	rivers::TextRenderer m_text;
	std::vector<rivers::Glyph> m_glyphs;
	int64_t m_batches = 0, m_events = 0;
};

std::unique_ptr<SceneExtras> MakeImpl() { return std::unique_ptr<SceneExtras>(new Extras()); }
// ticket 4934: FixRoadLayout's producer (srv_extra_roads.h)
std::unique_ptr<SceneRoads> MakeRoadsImpl() { return std::unique_ptr<SceneRoads>(new RoadLayoutProducer()); }

// The registry entries: a program that links this file makes the module (srv_render_scene.cpp holds the registry)
struct Registrar
{
	Registrar()
	{
		RegisterSceneExtrasFactory(&MakeImpl);
		RegisterSceneRoadsFactory(&MakeRoadsImpl);
	}
} s_registrar;

}  // namespace

std::unique_ptr<SceneExtras> MakeSceneExtrasImpl() { return MakeImpl(); }
std::unique_ptr<SceneRoads> MakeSceneRoadsImpl() { return MakeRoadsImpl(); }

}  // namespace srvextras
