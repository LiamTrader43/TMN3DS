// TMN3DS Data Builder: the window that makes the port's SD card data from the player's own copy of Shredder's Revenge.
//
//     "TMN3DS Data Builder.exe"
//     "TMN3DS Data Builder.exe" --shot <file.png> <state> [scale [w h]]   (a picture of a made-up state, no window:
//                                    ready, probing, nogame, building, log, done, failed; w x h DIPs, 960 x 680)
//     "TMN3DS Data Builder.exe" --autotest <sdRoot> <prefix>           (no window shown: finds the game, builds into
//                                    sdRoot, pictures <prefix>_building.png and _done.png (or _stopped), <prefix>.log;
//                                    exit code 0 when the build finished)
#include <windows.h>
#include <dbt.h>
#include <dwmapi.h>
#include <shellapi.h>

#include "app.h"

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")

static App g_app;
static UINT g_taskbarCreated = 0;
static const float START_W = 960, START_H = 680, MIN_W = 860, MIN_H = 560;

static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
	if (msg == g_taskbarCreated && g_taskbarCreated) {
		g_app.onTaskbarCreated();
		return 0;
	}
	switch (msg) {
	case WM_PAINT: {
		PAINTSTRUCT ps;
		BeginPaint(hwnd, &ps);
		g_app.paint();
		EndPaint(hwnd, &ps);
		return 0;
	}
	case WM_ERASEBKGND:
		return 1;
	case WM_SIZE:
		g_app.onSize();
		InvalidateRect(hwnd, nullptr, FALSE);
		return 0;
	case WM_DPICHANGED: {
		g_app.onDpi(HIWORD(wp));
		const RECT* r = reinterpret_cast<const RECT*>(lp);
		SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
		             SWP_NOZORDER | SWP_NOACTIVATE);
		g_app.onSize();
		InvalidateRect(hwnd, nullptr, FALSE);
		return 0;
	}
	case WM_GETMINMAXINFO: {
		UINT dpi = GetDpiForWindow(hwnd);
		RECT r = {0, 0, (LONG)(MIN_W * dpi / 96), (LONG)(MIN_H * dpi / 96)};
		AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
		auto* mm = reinterpret_cast<MINMAXINFO*>(lp);
		mm->ptMinTrackSize = {r.right - r.left, r.bottom - r.top};
		return 0;
	}
	case WM_MOUSEMOVE:
		g_app.onMouseMove((short)LOWORD(lp), (short)HIWORD(lp));
		return 0;
	case WM_MOUSELEAVE:
		g_app.onMouseLeave();
		return 0;
	case WM_LBUTTONDOWN:
		g_app.onMouseDown((short)LOWORD(lp), (short)HIWORD(lp));
		return 0;
	case WM_LBUTTONUP:
		g_app.onMouseUp((short)LOWORD(lp), (short)HIWORD(lp));
		return 0;
	case WM_MOUSEWHEEL:
		g_app.onWheel(GET_WHEEL_DELTA_WPARAM(wp));
		return 0;
	case WM_KEYDOWN:
		if (g_app.onKey(wp))
			return 0;
		break;
	case WM_SETCURSOR:
		if (LOWORD(lp) == HTCLIENT && g_app.onSetCursor())
			return TRUE;
		break;
	case WM_TIMER:
		g_app.onTimer(wp);
		return 0;
	case WM_BACKEND:
		g_app.onBackend(wp, lp);
		return 0;
	case WM_DEVICECHANGE:
		if (wp == DBT_DEVICEARRIVAL || wp == DBT_DEVICEREMOVECOMPLETE)
			g_app.onDeviceChange();
		return TRUE;
	case WM_CLOSE:
		if (g_app.onClose())
			DestroyWindow(hwnd);
		return 0;
	case WM_DESTROY:
		PostQuitMessage(0);
		return 0;
	}
	return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show)
{
	CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
	int argc = 0;
	wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);

	if (argc >= 4 && wcscmp(argv[1], L"--shot") == 0) {
		float scale = argc >= 5 ? (float)_wtof(argv[4]) : 2.0f;
		float w = argc >= 7 ? (float)_wtof(argv[5]) : START_W, h = argc >= 7 ? (float)_wtof(argv[6]) : START_H;
		if (!g_app.init(nullptr, true))
			return 2;
		g_app.sample(argv[3]);
		return g_app.shot(argv[2], w, h, 96 * scale) ? 0 : 1;
	}
	bool autotest = argc >= 4 && wcscmp(argv[1], L"--autotest") == 0;

	WNDCLASSEXW wc = {sizeof wc};
	wc.lpfnWndProc = wndProc;
	wc.hInstance = inst;
	wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
	wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
	wc.hIconSm = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
	                               GetSystemMetrics(SM_CYSMICON), 0);
	wc.hbrBackground = CreateSolidBrush(RGB(0x1E, 0x24, 0x2C));
	wc.lpszClassName = L"TMN3DSDataBuilder";
	RegisterClassExW(&wc);
	g_taskbarCreated = RegisterWindowMessageW(L"TaskbarButtonCreated");

	// (960 x 680 DIPs, or less on a small screen: a 1366 x 768 laptop at 125%)
	UINT dpi = GetDpiForSystem();
	RECT r = {0, 0, (LONG)(START_W * dpi / 96), (LONG)(START_H * dpi / 96)};
	AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
	RECT work = {};
	SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
	LONG maxW = work.right - work.left - 16, maxH = work.bottom - work.top - 16;
	if (maxW > 0 && r.right - r.left > maxW)
		r.right = r.left + maxW;
	if (maxH > 0 && r.bottom - r.top > maxH)
		r.bottom = r.top + maxH;
	HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"TMN3DS Data Builder", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
	                            CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, nullptr, nullptr, inst, nullptr);
	if (!hwnd)
		return 2;
	BOOL dark = TRUE;
	DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);
	COLORREF caption = RGB(0x1E, 0x24, 0x2C);
	DwmSetWindowAttribute(hwnd, 35 /* DWMWA_CAPTION_COLOR (Windows 11) */, &caption, sizeof caption);

	if (!g_app.init(hwnd, autotest)) {
		MessageBoxW(hwnd, L"Couldn't start the drawing (Direct2D).", L"TMN3DS Data Builder", MB_ICONERROR);
		return 2;
	}
	if (autotest)
		g_app.autotest(argv[2], argv[3]);
	else
		ShowWindow(hwnd, show);

	MSG m;
	int code = 0;
	while (GetMessageW(&m, nullptr, 0, 0) > 0) {
		TranslateMessage(&m);
		DispatchMessageW(&m);
	}
	code = (int)m.wParam;
	LocalFree(argv);
	CoUninitialize();
	return code;
}
