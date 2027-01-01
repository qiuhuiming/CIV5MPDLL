// Screen-space type along a projected river, mountain range or water. No Windows headers in the layout code.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <memory>
#include <vector>

struct ID3D11DeviceContext;
struct ID3D11RenderTargetView;
namespace c5r { struct Status; }

namespace srvextras { namespace rivers {

struct Glyph
{
	wchar_t ch;
	float x, y;      // centre, pixels from top left
	float angle;     // clockwise radians
	float size;      // pixels per em
	float opacity;
	bool earth = false;   // brown for the land, blue for water
};

class TextRenderer
{
public:
	TextRenderer();
	~TextRenderer();
	TextRenderer(const TextRenderer&) = delete;
	TextRenderer& operator=(const TextRenderer&) = delete;

	void reset();
	c5r::Status draw(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, unsigned width, unsigned height,
	                 const std::vector<Glyph>& glyphs, bool layer = false);   // layer: see ExtrasFrame::layer

private:
	struct Impl;
	std::unique_ptr<Impl> m_impl;
};

}}  // namespace srvextras::rivers
