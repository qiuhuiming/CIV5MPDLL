// Cached, supersampled GDI masks and a single D3D11 draw for all visible names.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "river_text.h"
#include "c5r/status.h"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cmath>
#include <cstdio>
#include <map>

#ifdef _MSC_VER
#pragma comment(lib, "d3dcompiler.lib")
#pragma comment(lib, "gdi32.lib")
#endif

namespace srvextras { namespace rivers {
namespace {

using Microsoft::WRL::ComPtr;
using c5r::Err;
using c5r::Status;

Status Check(HRESULT hr, const char* api)
{
	if(SUCCEEDED(hr))
		return Status::Ok();
	char buf[128];
	snprintf(buf, sizeof(buf), "river labels: %s failed (0x%08lX)", api, (unsigned long)hr);
	return Status::fail(hr == E_OUTOFMEMORY ? Err::OutOfMemory : Err::Device, buf);
}

constexpr int kCell = 48, kEm = 36, kColumns = 32;   // long rivers are set at 31 pixels per em in 1080p
constexpr int kScale = 3, kRaster = kCell * kScale;
constexpr int kWidth = kCell * kColumns;

struct Mask
{
	BYTE ink, halo;
};

// Scoped scratch bitmap, allocated only when a new letter comes into view.
struct Raster
{
	HDC dc = nullptr;
	HBITMAP bitmap = nullptr;
	HFONT han = nullptr, latin = nullptr;
	void* pixels = nullptr;

	~Raster()
	{
		if(dc) DeleteDC(dc);
		if(bitmap) DeleteObject(bitmap);
		if(han) DeleteObject(han);
		if(latin) DeleteObject(latin);
	}

	Status init()
	{
		dc = CreateCompatibleDC(nullptr);
		if(!dc)
			return Status::fail(Err::Device, "river labels: CreateCompatibleDC");
		BITMAPINFO bi = {};
		bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
		bi.bmiHeader.biWidth = kRaster;
		bi.bmiHeader.biHeight = -kRaster;   // top down
		bi.bmiHeader.biPlanes = 1;
		bi.bmiHeader.biBitCount = 32;
		bitmap = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &pixels, nullptr, 0);
		han = CreateFontW(-kEm * kScale, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
		                  OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei");
		latin = CreateFontW(-kEm * kScale, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
		                    OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Georgia");
		if(!bitmap || !pixels || !han || !latin || !SelectObject(dc, bitmap))
			return Status::fail(Err::Device, "river labels: GDI font or bitmap unavailable");
		SetTextColor(dc, RGB(255, 255, 255));
		SetBkColor(dc, RGB(0, 0, 0));
		return Status::Ok();
	}

	Status render(wchar_t ch, Mask* tile)
	{
		if(!dc)
			C5R_TRY(init());
		if(!SelectObject(dc, ch >= 0x3000 ? han : latin))
			return Status::fail(Err::Device, "river labels: SelectObject");
		WORD index = 0;
		if(GetGlyphIndicesW(dc, &ch, 1, &index, GGI_MARK_NONEXISTING_GLYPHS) == GDI_ERROR || index == 0xffff)
			return Status::fail(Err::NotFound, "river labels: missing glyph in the selected system font");
		SIZE box = {};
		const RECT bounds = {0, 0, kRaster, kRaster};
		if(!GetTextExtentPoint32W(dc, &ch, 1, &box) ||
		   !ExtTextOutW(dc, (kRaster - box.cx) / 2, (kRaster - box.cy) / 2, ETO_OPAQUE, &bounds, &ch, 1, nullptr) ||
		   !GdiFlush())
			return Status::fail(Err::Device, "river labels: could not rasterize a letter");
		// Average the 3x3 samples, then dilate the coverage for a soft three-texel halo.
		for(int y = 0; y < kCell; ++y)
			for(int x = 0; x < kCell; ++x)
			{
				unsigned sum = 0;
				for(int j = 0; j < kScale; ++j)
					for(int i = 0; i < kScale; ++i)
						sum += static_cast<const DWORD*>(pixels)[(y * kScale + j) * kRaster + x * kScale + i] & 255;
				tile[y * kWidth + x].ink = (BYTE)(sum / (kScale * kScale));
			}
		for(int y = 3; y < kCell - 3; ++y)
			for(int x = 3; x < kCell - 3; ++x)
			{
				int alpha = 0;
				for(int j = -3; j <= 3; ++j)
					for(int i = -3; i <= 3; ++i)
					{
						int v = tile[(y + j) * kWidth + x + i].ink;
						if(i * i + j * j > 4)
							v = v * (18 - i * i - j * j) / 13;
						if(v > alpha)
							alpha = v;
					}
				tile[y * kWidth + x].halo = (BYTE)alpha;
			}
		return Status::Ok();
	}
};

struct Vertex
{
	float x, y, u, v, opacity, earth;
};

const char kShader[] = R"(
Texture2D atlas : register(t0);
SamplerState samp : register(s0);
struct V { float4 pos : SV_Position; float4 uvAlpha : TEXCOORD; };
V vs_main(float2 pos : POSITION, float4 uvAlpha : TEXCOORD)
{
	V o;
	o.pos = float4(pos, 0, 1);
	o.uvAlpha = uvAlpha;
	return o;
}
float4 ps_main(V i) : SV_Target
{
	float2 mask = atlas.Sample(samp, i.uvAlpha.xy).rg;
	float ink = mask.r, halo = mask.g * 0.84 * (1 - ink);
	float3 rgb = (lerp(float3(21, 64, 91), float3(84, 44, 20), i.uvAlpha.w) * ink +
	              lerp(float3(229, 247, 246), float3(252, 243, 222), i.uvAlpha.w) * halo) / 255.0;
	return float4(rgb, ink + halo) * saturate(i.uvAlpha.z);
}
)";

Status Compile(const char* entry, const char* profile, ID3DBlob** blob)
{
	ComPtr<ID3DBlob> err;
	HRESULT hr = D3DCompile(kShader, sizeof(kShader) - 1, "river_text", nullptr, nullptr, entry, profile,
	                        D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, blob, &err);
	if(FAILED(hr) && err)
		return Status::fail(Err::Device, (const char*)err->GetBufferPointer());
	return Check(hr, "D3DCompile");
}

}  // namespace

struct TextRenderer::Impl
{
	ComPtr<ID3D11Device> dev;
	ComPtr<ID3D11VertexShader> vs;
	ComPtr<ID3D11PixelShader> ps;
	ComPtr<ID3D11InputLayout> layout;
	ComPtr<ID3D11RasterizerState> raster;
	ComPtr<ID3D11BlendState> blend, layerBlend;
	ComPtr<ID3D11SamplerState> sampler;
	ComPtr<ID3D11ShaderResourceView> atlas;
	ComPtr<ID3D11Buffer> vb;
	UINT capacity = 0;
	std::map<wchar_t, UINT> cells;
	std::vector<Mask> masks;

	Status init()
	{
		ComPtr<ID3DBlob> v, p;
		C5R_TRY(Compile("vs_main", "vs_5_0", &v));
		C5R_TRY(Compile("ps_main", "ps_5_0", &p));
		C5R_TRY(Check(dev->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &vs), "CreateVertexShader"));
		C5R_TRY(Check(dev->CreatePixelShader(p->GetBufferPointer(), p->GetBufferSize(), nullptr, &ps), "CreatePixelShader"));
		const D3D11_INPUT_ELEMENT_DESC el[] = {
			{"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
			{"TEXCOORD", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0}
		};
		C5R_TRY(Check(dev->CreateInputLayout(el, 2, v->GetBufferPointer(), v->GetBufferSize(), &layout), "CreateInputLayout"));
		D3D11_RASTERIZER_DESC r = {};
		r.FillMode = D3D11_FILL_SOLID;
		r.CullMode = D3D11_CULL_NONE;
		r.DepthClipEnable = TRUE;
		C5R_TRY(Check(dev->CreateRasterizerState(&r, &raster), "CreateRasterizerState"));
		D3D11_BLEND_DESC b = {};
		D3D11_RENDER_TARGET_BLEND_DESC& rt = b.RenderTarget[0];
		rt.BlendEnable = TRUE;
		rt.SrcBlend = D3D11_BLEND_ONE;
		rt.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
		rt.BlendOp = rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
		rt.SrcBlendAlpha = D3D11_BLEND_ZERO;
		rt.DestBlendAlpha = D3D11_BLEND_ONE;
		rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;  // compositor needs original alpha
		C5R_TRY(Check(dev->CreateBlendState(&b, &blend), "CreateBlendState"));
		rt.SrcBlendAlpha = D3D11_BLEND_ONE;   // a transparent layer needs the coverage of the letters
		rt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
		C5R_TRY(Check(dev->CreateBlendState(&b, &layerBlend), "CreateBlendState (layer)"));
		D3D11_SAMPLER_DESC s = {};
		s.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
		s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
		s.ComparisonFunc = D3D11_COMPARISON_NEVER;
		s.MipLODBias = -0.5f;   // keep the usual sizes sharp
		s.MaxLOD = D3D11_FLOAT32_MAX;
		return Check(dev->CreateSamplerState(&s, &sampler), "CreateSamplerState");
	}

	Status ensureAtlas(const std::vector<Glyph>& glyphs)
	{
		Raster pen;
		for(const Glyph& g : glyphs)
		{
			if(cells.count(g.ch))
				continue;
			if(cells.size() >= kColumns * kColumns)
				return Status::fail(Err::BadLayout, "river labels: too many distinct characters");
			const UINT n = (UINT)cells.size();
			if(n % kColumns == 0)
				masks.resize(masks.size() + kWidth * kCell);
			C5R_TRY(pen.render(g.ch, &masks[(n / kColumns * kWidth + n % kColumns) * kCell]));
			cells.emplace(g.ch, n);
			atlas.Reset();
		}
		if(atlas)
			return Status::Ok();

		// Do not queue atlas uploads in a deferred command list. A discarded prediction
		// can reuse this immutable atlas in the immediate draw without a second upload.
		D3D11_TEXTURE2D_DESC t = {};
		t.Width = kWidth;
		t.Height = (UINT)masks.size() / kWidth;
		t.MipLevels = 2;   // half size for the small names of a distant view
		t.ArraySize = t.SampleDesc.Count = 1;
		t.Format = DXGI_FORMAT_R8G8_UNORM;
		t.Usage = D3D11_USAGE_IMMUTABLE;
		t.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		std::vector<Mask> half(masks.size() / 4);
		for(size_t i = 0; i < half.size(); ++i)
		{
			const Mask* m = &masks[i / (kWidth / 2) * 2 * kWidth + i % (kWidth / 2) * 2];
			half[i].ink = (BYTE)((m[0].ink + m[1].ink + m[kWidth].ink + m[kWidth + 1].ink + 2) / 4);
			half[i].halo = (BYTE)((m[0].halo + m[1].halo + m[kWidth].halo + m[kWidth + 1].halo + 2) / 4);
		}
		const D3D11_SUBRESOURCE_DATA data[] = {{masks.data(), kWidth * sizeof(Mask), 0},
		                                       {half.data(), kWidth / 2 * sizeof(Mask), 0}};
		ComPtr<ID3D11Texture2D> tex;
		C5R_TRY(Check(dev->CreateTexture2D(&t, data, &tex), "CreateTexture2D"));
		return Check(dev->CreateShaderResourceView(tex.Get(), nullptr, &atlas), "CreateShaderResourceView");
	}

	Status upload(ID3D11DeviceContext* ctx, UINT w, UINT h, const std::vector<Glyph>& glyphs)
	{
		C5R_TRY(ensureAtlas(glyphs));
		const UINT bytes = (UINT)(glyphs.size() * 6 * sizeof(Vertex));
		if(bytes > capacity)
		{
			D3D11_BUFFER_DESC d = {};
			d.ByteWidth = bytes * 2;
			d.BindFlags = D3D11_BIND_VERTEX_BUFFER;
			d.Usage = D3D11_USAGE_DYNAMIC;
			d.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
			ComPtr<ID3D11Buffer> buf;
			C5R_TRY(Check(dev->CreateBuffer(&d, nullptr, &buf), "CreateBuffer"));
			capacity = d.ByteWidth;
			vb = buf;
		}
		D3D11_MAPPED_SUBRESOURCE mapped = {};
		C5R_TRY(Check(ctx->Map(vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped), "Map"));
		Vertex* v = static_cast<Vertex*>(mapped.pData);
		const float height = (float)(masks.size() / kWidth);
		for(const Glyph& g : glyphs)
		{
			const UINT n = cells.find(g.ch)->second;
			const float c = std::cos(g.angle), s = std::sin(g.angle);
			const float radius = 0.5f * kCell * g.size / kEm;
			for(int corner : {0, 1, 2, 2, 1, 3})
			{
				const int i = corner & 1, j = corner >> 1;
				const float dx = i ? radius : -radius, dy = j ? radius : -radius;
				const float x = g.x + c * dx - s * dy, y = g.y + s * dx + c * dy;
				*v++ = {2 * x / w - 1, 1 - 2 * y / h, (float)((n % kColumns + i) * kCell) / kWidth,
				        (float)((n / kColumns + j) * kCell) / height, g.opacity, g.earth ? 1.0f : 0.0f};
			}
		}
		ctx->Unmap(vb.Get(), 0);
		return Status::Ok();
	}

	void paint(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* target, UINT w, UINT h, UINT count, bool layer)
	{
		// Preserve the scene's bindings, including water texture and sampler slot zero.
		ComPtr<ID3D11RenderTargetView> oldTarget;
		ComPtr<ID3D11DepthStencilView> oldDepth;
		ComPtr<ID3D11RasterizerState> oldRaster;
		ComPtr<ID3D11BlendState> oldBlend;
		ComPtr<ID3D11InputLayout> oldLayout;
		ComPtr<ID3D11Buffer> oldVb;
		ComPtr<ID3D11VertexShader> oldVs;
		ComPtr<ID3D11PixelShader> oldPs;
		ComPtr<ID3D11GeometryShader> oldGs;
		ComPtr<ID3D11HullShader> oldHs;
		ComPtr<ID3D11DomainShader> oldDs;
		ComPtr<ID3D11SamplerState> oldSampler;
		ComPtr<ID3D11ShaderResourceView> oldSrv;
		D3D11_PRIMITIVE_TOPOLOGY oldTopology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
		D3D11_VIEWPORT oldVp[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE] = {};
		UINT nVp = ARRAYSIZE(oldVp), oldStride = 0, oldOffset = 0, oldMask = 0;
		float factors[4] = {};
		ctx->OMGetRenderTargets(1, &oldTarget, &oldDepth);
		ctx->OMGetBlendState(&oldBlend, factors, &oldMask);
		ctx->RSGetState(&oldRaster);
		ctx->RSGetViewports(&nVp, oldVp);
		ctx->IAGetInputLayout(&oldLayout);
		ctx->IAGetPrimitiveTopology(&oldTopology);
		ctx->IAGetVertexBuffers(0, 1, &oldVb, &oldStride, &oldOffset);
		ctx->VSGetShader(&oldVs, nullptr, nullptr);
		ctx->GSGetShader(&oldGs, nullptr, nullptr);
		ctx->HSGetShader(&oldHs, nullptr, nullptr);
		ctx->DSGetShader(&oldDs, nullptr, nullptr);
		ctx->PSGetShader(&oldPs, nullptr, nullptr);
		ctx->PSGetSamplers(0, 1, &oldSampler);
		ctx->PSGetShaderResources(0, 1, &oldSrv);

		const D3D11_VIEWPORT vp = {0, 0, (float)w, (float)h, 0, 1};
		const UINT stride = sizeof(Vertex), offset = 0;
		ctx->OMSetRenderTargets(1, &target, nullptr);  // screen overlay, no depth test or write
		ctx->OMSetBlendState((layer ? layerBlend : blend).Get(), nullptr, 0xffffffff);
		ctx->RSSetState(raster.Get());
		ctx->RSSetViewports(1, &vp);
		ctx->IASetInputLayout(layout.Get());
		ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		ctx->IASetVertexBuffers(0, 1, vb.GetAddressOf(), &stride, &offset);
		ctx->VSSetShader(vs.Get(), nullptr, 0);
		ctx->GSSetShader(nullptr, nullptr, 0);
		ctx->HSSetShader(nullptr, nullptr, 0);
		ctx->DSSetShader(nullptr, nullptr, 0);
		ctx->PSSetShader(ps.Get(), nullptr, 0);
		ctx->PSSetSamplers(0, 1, sampler.GetAddressOf());
		ctx->PSSetShaderResources(0, 1, atlas.GetAddressOf());
		ctx->Draw(count, 0);

		ctx->OMSetRenderTargets(1, oldTarget.GetAddressOf(), oldDepth.Get());
		ctx->OMSetBlendState(oldBlend.Get(), factors, oldMask);
		ctx->RSSetState(oldRaster.Get());
		ctx->RSSetViewports(nVp, oldVp);
		ctx->IASetInputLayout(oldLayout.Get());
		ctx->IASetPrimitiveTopology(oldTopology);
		ctx->IASetVertexBuffers(0, 1, oldVb.GetAddressOf(), &oldStride, &oldOffset);
		ctx->VSSetShader(oldVs.Get(), nullptr, 0);
		ctx->GSSetShader(oldGs.Get(), nullptr, 0);
		ctx->HSSetShader(oldHs.Get(), nullptr, 0);
		ctx->DSSetShader(oldDs.Get(), nullptr, 0);
		ctx->PSSetShader(oldPs.Get(), nullptr, 0);
		ctx->PSSetSamplers(0, 1, oldSampler.GetAddressOf());
		ctx->PSSetShaderResources(0, 1, oldSrv.GetAddressOf());
	}
};

TextRenderer::TextRenderer() = default;
TextRenderer::~TextRenderer() = default;
void TextRenderer::reset() { m_impl.reset(); }

Status TextRenderer::draw(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, unsigned width, unsigned height,
                          const std::vector<Glyph>& glyphs, bool layer)
{
	if(glyphs.empty())
		return Status::Ok();
	if(!ctx || !rtv || !width || !height || glyphs.size() > 65536)
		return Status::fail(Err::BadLayout, "river labels: invalid draw arguments");
	if(!m_impl)
	{
		std::unique_ptr<Impl> impl(new Impl);
		ctx->GetDevice(&impl->dev);
		if(!impl->dev)
			return Status::fail(Err::Device, "river labels: null D3D device");
		C5R_TRY(impl->init());
		m_impl = std::move(impl);
	}
	C5R_TRY(m_impl->upload(ctx, width, height, glyphs));
	m_impl->paint(ctx, rtv, width, height, (UINT)glyphs.size() * 6, layer);
	return Status::Ok();
}

}}  // namespace srvextras::rivers
