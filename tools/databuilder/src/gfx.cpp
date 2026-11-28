#include "gfx.h"

#include <cmath>

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "windowscodecs.lib")

template <class T>
static void release(T*& p)
{
	if (p) {
		p->Release();
		p = nullptr;
	}
}

static bool hasFamily(IDWriteFactory* dw, const wchar_t* name)
{
	IDWriteFontCollection* fonts = nullptr;
	if (FAILED(dw->GetSystemFontCollection(&fonts)))
		return false;
	UINT32 index = 0;
	BOOL exists = FALSE;
	fonts->FindFamilyName(name, &index, &exists);
	fonts->Release();
	return exists != FALSE;
}

bool Gfx::init()
{
	if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d_)))
		return false;
	if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
	                               reinterpret_cast<IUnknown**>(&dw_))))
		return false;
	CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic_));

	// Windows 11's Segoe UI Variable (Display for the big type, Text for the rest), else Segoe UI
	std::wstring display = hasFamily(dw_, L"Segoe UI Variable Display") ? L"Segoe UI Variable Display" : L"Segoe UI";
	std::wstring body = hasFamily(dw_, L"Segoe UI Variable Text") ? L"Segoe UI Variable Text" : L"Segoe UI";
	iconFamily_ = hasFamily(dw_, L"Segoe Fluent Icons") ? L"Segoe Fluent Icons" : L"Segoe MDL2 Assets";
	std::wstring mono = hasFamily(dw_, L"Cascadia Mono") ? L"Cascadia Mono" : L"Consolas";
	struct Style {
		Font f;
		const std::wstring* family;
		float size;
		DWRITE_FONT_WEIGHT weight;
		float spacing;
	} styles[] = {
		{Font::Title, &display, 17, DWRITE_FONT_WEIGHT_SEMI_BOLD, 0},
		{Font::Caps, &body, 12, DWRITE_FONT_WEIGHT_SEMI_BOLD, 1.2f},
		{Font::Value, &display, 18, DWRITE_FONT_WEIGHT_SEMI_BOLD, 0},
		{Font::Sub, &body, 14, DWRITE_FONT_WEIGHT_NORMAL, 0},
		{Font::Button, &body, 14, DWRITE_FONT_WEIGHT_NORMAL, 0},
		{Font::Build, &display, 20, DWRITE_FONT_WEIGHT_BOLD, 0},
		{Font::Percent, &display, 24, DWRITE_FONT_WEIGHT_BOLD, 0},
		{Font::OptTitle, &body, 15, DWRITE_FONT_WEIGHT_SEMI_BOLD, 0},
		{Font::OptSub, &body, 13, DWRITE_FONT_WEIGHT_NORMAL, 0},
		{Font::Footer, &body, 13, DWRITE_FONT_WEIGHT_NORMAL, 0},
		{Font::Heading, &display, 22, DWRITE_FONT_WEIGHT_SEMI_BOLD, 0},
		{Font::Body, &body, 15, DWRITE_FONT_WEIGHT_NORMAL, 0},
		{Font::Mono, &mono, 12.5f, DWRITE_FONT_WEIGHT_NORMAL, 0},
	};
	for (const Style& s : styles) {
		if (FAILED(dw_->CreateTextFormat(s.family->c_str(), nullptr, s.weight, DWRITE_FONT_STYLE_NORMAL,
		                                 DWRITE_FONT_STRETCH_NORMAL, s.size, L"en-us", &formats_[(int)s.f])))
			return false;
		spacing_[(int)s.f] = s.spacing;
	}

	D2D1_STROKE_STYLE_PROPERTIES round = D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
	                                                                  D2D1_CAP_STYLE_ROUND);
	d2d_->CreateStrokeStyle(round, nullptr, 0, &round_);
	float dashes[] = {2.0f, 2.0f};
	D2D1_STROKE_STYLE_PROPERTIES dash = D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT,
	                                                                 D2D1_CAP_STYLE_FLAT, D2D1_LINE_JOIN_MITER, 10.0f,
	                                                                 D2D1_DASH_STYLE_CUSTOM);
	d2d_->CreateStrokeStyle(dash, dashes, 2, &dashed_);
	return true;
}

void Gfx::releaseTarget()
{
	release(brush_);
	release(hwndTarget_);
	release(bitmapTarget_);
	release(bitmap_);
	rt_ = nullptr;
}

bool Gfx::beginWindow(float dpi)
{
	if (!hwndTarget_) {
		release(bitmapTarget_);
		release(bitmap_);
		release(brush_);
		RECT rc;
		GetClientRect(hwnd_, &rc);
		D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
			D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(), dpi, dpi);
		if (FAILED(d2d_->CreateHwndRenderTarget(
				props, D2D1::HwndRenderTargetProperties(hwnd_, D2D1::SizeU(rc.right, rc.bottom)), &hwndTarget_)))
			return false;
	}
	hwndTarget_->SetDpi(dpi, dpi);
	rt_ = hwndTarget_;
	rt_->BeginDraw();
	return true;
}

bool Gfx::beginBitmap(float w, float h, float dpi)
{
	releaseTarget();
	if (!wic_)
		return false;
	UINT pw = (UINT)std::lround(w * dpi / 96.0f), ph = (UINT)std::lround(h * dpi / 96.0f);
	if (FAILED(wic_->CreateBitmap(pw, ph, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bitmap_)))
		return false;
	D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
		D2D1_RENDER_TARGET_TYPE_DEFAULT,
		D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), dpi, dpi);
	if (FAILED(d2d_->CreateWicBitmapRenderTarget(bitmap_, props, &bitmapTarget_)))
		return false;
	rt_ = bitmapTarget_;
	rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
	rt_->BeginDraw();
	return true;
}

bool Gfx::savePng(const wchar_t* path)
{
	if (!bitmap_)
		return false;
	IWICStream* stream = nullptr;
	IWICBitmapEncoder* enc = nullptr;
	IWICBitmapFrameEncode* frame = nullptr;
	bool ok = SUCCEEDED(wic_->CreateStream(&stream)) &&
	          SUCCEEDED(stream->InitializeFromFilename(path, GENERIC_WRITE)) &&
	          SUCCEEDED(wic_->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) &&
	          SUCCEEDED(enc->Initialize(stream, WICBitmapEncoderNoCache)) &&
	          SUCCEEDED(enc->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) &&
	          SUCCEEDED(frame->WriteSource(bitmap_, nullptr)) && SUCCEEDED(frame->Commit()) &&
	          SUCCEEDED(enc->Commit());
	release(frame);
	release(enc);
	release(stream);
	return ok;
}

void Gfx::resize()
{
	if (hwndTarget_) {
		RECT rc;
		GetClientRect(hwnd_, &rc);
		hwndTarget_->Resize(D2D1::SizeU(rc.right, rc.bottom));
	}
}

bool Gfx::end()
{
	if (!rt_)
		return true;
	HRESULT hr = rt_->EndDraw();
	bool windowTarget = rt_ == hwndTarget_;
	rt_ = nullptr;
	if (hr == D2DERR_RECREATE_TARGET && windowTarget) {
		releaseTarget();
		return false;
	}
	return SUCCEEDED(hr);
}

ID2D1SolidColorBrush* Gfx::brush(Color c)
{
	D2D1_COLOR_F col = D2D1::ColorF(c.r, c.g, c.b, c.a);
	if (!brush_)
		rt_->CreateSolidColorBrush(col, &brush_);
	else
		brush_->SetColor(col);
	return brush_;
}

void Gfx::clear(Color c) { rt_->Clear(D2D1::ColorF(c.r, c.g, c.b, c.a)); }

void Gfx::fillRound(const Rect& r, float radius, Color c)
{
	rt_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(r.x, r.y, r.right(), r.bottom()), radius, radius),
	                          brush(c));
}

void Gfx::strokeRound(const Rect& r, float radius, Color c, float width)
{
	float h = width / 2;
	rt_->DrawRoundedRectangle(
		D2D1::RoundedRect(D2D1::RectF(r.x + h, r.y + h, r.right() - h, r.bottom() - h), radius - h, radius - h),
		brush(c), width);
}

void Gfx::fillCircle(float cx, float cy, float radius, Color c)
{
	rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), radius, radius), brush(c));
}

void Gfx::strokeCircle(float cx, float cy, float radius, Color c, float width, bool dashed)
{
	rt_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), radius - width / 2, radius - width / 2), brush(c), width,
	                 dashed ? dashed_ : nullptr);
}

void Gfx::arc(float cx, float cy, float radius, float startDeg, float sweepDeg, Color c, float width)
{
	if (sweepDeg <= 0.01f)
		return;
	if (sweepDeg >= 359.99f) {
		rt_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), radius, radius), brush(c), width);
		return;
	}
	const float rad = 3.14159265f / 180.0f;
	D2D1_POINT_2F a = D2D1::Point2F(cx + radius * std::cos(startDeg * rad), cy + radius * std::sin(startDeg * rad));
	float endDeg = startDeg + sweepDeg;
	D2D1_POINT_2F b = D2D1::Point2F(cx + radius * std::cos(endDeg * rad), cy + radius * std::sin(endDeg * rad));
	ID2D1PathGeometry* path = nullptr;
	ID2D1GeometrySink* sink = nullptr;
	if (SUCCEEDED(d2d_->CreatePathGeometry(&path)) && SUCCEEDED(path->Open(&sink))) {
		sink->BeginFigure(a, D2D1_FIGURE_BEGIN_HOLLOW);
		sink->AddArc(D2D1::ArcSegment(b, D2D1::SizeF(radius, radius), 0, D2D1_SWEEP_DIRECTION_CLOCKWISE,
		                              sweepDeg > 180 ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
		sink->EndFigure(D2D1_FIGURE_END_OPEN);
		sink->Close();
		rt_->DrawGeometry(path, brush(c), width, round_);
	}
	release(sink);
	release(path);
}

void Gfx::line(float x1, float y1, float x2, float y2, Color c, float width)
{
	rt_->DrawLine(D2D1::Point2F(x1, y1), D2D1::Point2F(x2, y2), brush(c), width, round_);
}

void Gfx::pushClip(const Rect& r)
{
	rt_->PushAxisAlignedClip(D2D1::RectF(r.x, r.y, r.right(), r.bottom()), D2D1_ANTIALIAS_MODE_ALIASED);
}

void Gfx::popClip() { rt_->PopAxisAlignedClip(); }

IDWriteTextLayout* Gfx::layout(const std::wstring& s, Font f, float maxWidth, bool wrap)
{
	IDWriteTextLayout* l = nullptr;
	if (FAILED(dw_->CreateTextLayout(s.c_str(), (UINT32)s.size(), formats_[(int)f], wrap ? maxWidth : 100000.0f,
	                                 100000.0f, &l)))
		return nullptr;
	l->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
	if (spacing_[(int)f] != 0) {
		IDWriteTextLayout1* l1 = nullptr;
		if (SUCCEEDED(l->QueryInterface(&l1))) {
			l1->SetCharacterSpacing(0, spacing_[(int)f], 0, DWRITE_TEXT_RANGE{0, (UINT32)s.size()});
			l1->Release();
		}
	}
	return l;
}

float Gfx::text(const std::wstring& s, Font f, const Rect& r, Color c, Align a, bool vcenter, bool wrap,
                bool underline)
{
	IDWriteTextLayout* l = layout(s, f, r.w, wrap);
	if (!l)
		return 0;
	DWRITE_TEXT_METRICS m;
	l->GetMetrics(&m);
	float x = r.x;
	if (wrap) {
		l->SetTextAlignment(a == Align::Center   ? DWRITE_TEXT_ALIGNMENT_CENTER
		                    : a == Align::Right  ? DWRITE_TEXT_ALIGNMENT_TRAILING
		                                         : DWRITE_TEXT_ALIGNMENT_LEADING);
	} else if (a == Align::Center) {
		x = r.x + (r.w - m.widthIncludingTrailingWhitespace) / 2;
	} else if (a == Align::Right) {
		x = r.right() - m.widthIncludingTrailingWhitespace;
	}
	if (underline)
		l->SetUnderline(TRUE, DWRITE_TEXT_RANGE{0, (UINT32)s.size()});
	float y = vcenter ? r.y + (r.h - m.height) / 2 : r.y;
	rt_->DrawTextLayout(D2D1::Point2F(x, y), l, brush(c), D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
	l->Release();
	return m.height;
}

float Gfx::measure(const std::wstring& s, Font f, float maxWidth, float* width)
{
	IDWriteTextLayout* l = layout(s, f, maxWidth, maxWidth > 0);
	if (!l)
		return 0;
	DWRITE_TEXT_METRICS m;
	l->GetMetrics(&m);
	l->Release();
	if (width)
		*width = m.widthIncludingTrailingWhitespace;
	return m.height;
}

void Gfx::icon(wchar_t glyph, float size, float cx, float cy, Color c)
{
	IDWriteTextFormat* fmt = nullptr;
	if (FAILED(dw_->CreateTextFormat(iconFamily_.c_str(), nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
	                                 DWRITE_FONT_STRETCH_NORMAL, size, L"en-us", &fmt)))
		return;
	fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
	fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
	wchar_t s[2] = {glyph, 0};
	rt_->DrawText(s, 1, fmt, D2D1::RectF(cx - size, cy - size, cx + size, cy + size), brush(c));
	fmt->Release();
}
