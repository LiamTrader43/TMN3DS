// Drawing: Direct2D shapes and DirectWrite text, in DIPs (1/96 inch). One render target at a time: the window's, or
// an offscreen bitmap (--shot: the same drawing saved as a PNG).
#pragma once
#include <windows.h>
#include <d2d1.h>
#include <dwrite_1.h>
#include <wincodec.h>
#include <string>

struct Color {
	float r, g, b, a;
};
inline Color rgb(unsigned v, float a = 1.0f)
{
	return {((v >> 16) & 255) / 255.0f, ((v >> 8) & 255) / 255.0f, (v & 255) / 255.0f, a};
}

struct Rect {
	float x = 0, y = 0, w = 0, h = 0;
	float right() const { return x + w; }
	float bottom() const { return y + h; }
	float cx() const { return x + w / 2; }
	float cy() const { return y + h / 2; }
	bool contains(float px, float py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};

// The text styles (each a DirectWrite format: family, size, weight; Caps is spaced out)
enum class Font { Title, Caps, Value, Sub, Button, Build, Percent, OptTitle, OptSub, Footer, Heading, Body, Mono, Count };
enum class Align { Left, Center, Right };

class Gfx {
public:
	bool init();
	// The window's render target (made on first use, again after the device is lost)
	void bindWindow(HWND hwnd) { hwnd_ = hwnd; }
	bool beginWindow(float dpi);
	// An offscreen one, w x h DIPs at dpi, for savePng
	bool beginBitmap(float w, float h, float dpi);
	bool savePng(const wchar_t* path);
	void resize();
	bool end();  // false: the device was lost (the target is made again next time)

	void clear(Color c);
	void fillRound(const Rect& r, float radius, Color c);
	void strokeRound(const Rect& r, float radius, Color c, float width);
	void fillCircle(float cx, float cy, float radius, Color c);
	void strokeCircle(float cx, float cy, float radius, Color c, float width, bool dashed = false);
	void arc(float cx, float cy, float radius, float startDeg, float sweepDeg, Color c, float width);
	void line(float x1, float y1, float x2, float y2, Color c, float width);
	void pushClip(const Rect& r);
	void popClip();
	// Text in r (wrapping at its width unless wrap is false); its height. vcenter: centered in r's height
	float text(const std::wstring& s, Font f, const Rect& r, Color c, Align a = Align::Left, bool vcenter = false,
	           bool wrap = true, bool underline = false);
	float measure(const std::wstring& s, Font f, float maxWidth, float* width = nullptr);
	// An icon of the system's icon font (Segoe Fluent Icons, or Segoe MDL2 Assets), centered on (cx, cy)
	void icon(wchar_t glyph, float size, float cx, float cy, Color c);

	ID2D1Factory* factory() { return d2d_; }

private:
	IDWriteTextLayout* layout(const std::wstring& s, Font f, float maxWidth, bool wrap);
	ID2D1SolidColorBrush* brush(Color c);
	void releaseTarget();

	HWND hwnd_ = nullptr;
	ID2D1Factory* d2d_ = nullptr;
	IDWriteFactory* dw_ = nullptr;
	IWICImagingFactory* wic_ = nullptr;
	ID2D1HwndRenderTarget* hwndTarget_ = nullptr;
	ID2D1RenderTarget* bitmapTarget_ = nullptr;
	IWICBitmap* bitmap_ = nullptr;
	ID2D1RenderTarget* rt_ = nullptr;  // the one drawing now
	ID2D1SolidColorBrush* brush_ = nullptr;
	ID2D1StrokeStyle* round_ = nullptr;
	ID2D1StrokeStyle* dashed_ = nullptr;
	IDWriteTextFormat* formats_[(int)Font::Count] = {};
	float spacing_[(int)Font::Count] = {};
	std::wstring iconFamily_;
};
