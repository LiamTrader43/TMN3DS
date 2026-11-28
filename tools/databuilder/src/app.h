// The Data Builder's window: three steps (your game -> the SD card -> Build), then the build's progress, then what to
// do next. Everything is drawn (gfx); the work is the backend's (builder_cli.py).
#pragma once
#include <windows.h>
#include <shobjidl.h>
#include <string>
#include <vector>

#include "backend.h"
#include "gfx.h"
#include "platform.h"

#define WM_BACKEND (WM_APP + 1)

enum : WPARAM { TAG_PROBE = 1, TAG_CHECK, TAG_BUILD };

// What the backend's probe found
struct Probe {
	std::wstring game, how, problem, save, saveError, error;
	std::vector<std::pair<std::wstring, bool>> parts;  // the base game, the DLCs: found or not
	std::vector<std::wstring> saveLines;
	bool finished = false;
};

enum class Screen { Ready, Building, Done, Failed, Cancelled };

class App {
public:
	bool init(HWND hwnd, bool test);
	void paint();
	// An offscreen picture of the window (w x h DIPs at dpi) as a PNG
	bool shot(const wchar_t* path, float w, float h, float dpi);
	void sample(const std::wstring& state);  // --shot's made-up states

	void onSize();
	void onDpi(UINT dpi) { dpi_ = (float)dpi; }
	void onMouseMove(int px, int py);
	void onMouseLeave();
	void onMouseDown(int px, int py);
	void onMouseUp(int px, int py);
	void onWheel(int delta);
	bool onKey(WPARAM key);
	bool onSetCursor();
	void onBackend(WPARAM tag, LPARAM ended);
	void onTimer(UINT_PTR id);
	void onDeviceChange();
	void onTaskbarCreated();
	bool onClose();  // false: stay open (the player kept a running build)

	// --autotest <sdRoot> <shotPrefix>: probe, build into sdRoot, pictures of the build and its end, then quit
	void autotest(const std::wstring& root, const std::wstring& prefix);

	float dpi() const { return dpi_; }

private:
	struct Hit {
		Rect r;
		int id;
		bool enabled;
	};
	struct Column {  // one of the three: a circle, a caps label, a value, a line under it, maybe a button
		int kind = 0;            // 0: an icon in a circle, 1: the Build button, 2: the progress ring, 3: an icon, pending
		wchar_t glyph = 0;
		int badge = 0;           // 1: done (a check), 2: stopped (!)
		std::wstring label, value, sub, button;
		Color labelColor{}, subColor{};
		int buttonId = 0;
		bool buttonEnabled = true, buildEnabled = false, spinner = false;
	};

	// Drawing
	void draw();
	void header(bool buttons);
	void footer(const std::wstring& right, bool link);
	float column(float x, float y, const Column& c);
	void arrow(float x, float y, bool dim);
	float options(float y);
	void pill(const Rect& r, const std::wstring& text, int id, bool enabled, Color border, Color textColor);
	void iconButton(float cx, float cy, wchar_t glyph, int id, const wchar_t* name);
	void toggle(float x, float y, bool on, bool enabled);
	void focusRing(const Rect& r, float radius);
	void drawLog();
	void hit(const Rect& r, int id, bool enabled);
	int hitAt(float x, float y) const;

	// The three columns of each screen
	void readyColumns(Column c[3]);
	void buildColumns(Column c[3]);
	float columns(float y, Column c[3], bool dimArrows);

	// Doing things
	void activate(int id);
	void startProbe();
	void startBuild();
	void startCheck();
	void chooseGame();
	void chooseTarget();
	void settingsMenu();
	void help();
	void saveLog();
	void copyLog();
	void rescanDrives();
	void pickTarget();
	void buildEnded();
	void setScreen(Screen s);
	void addLog(const std::wstring& line);
	void invalidate();
	void animate(bool on);
	double overall() const;
	std::wstring timeLine() const;

	// Whether Build can start, and if not why
	bool ready(std::wstring& label, std::wstring& why, Color& whyColor) const;
	std::wstring targetRoot() const;  // the SD card's root (or the folder picked instead)
	std::wstring targetName() const;
	std::wstring workDir() const;
	bool saveUsable() const;

	HWND hwnd_ = nullptr;
	Gfx gfx_;
	float dpi_ = 96, W_ = 960, H_ = 680;
	bool test_ = false;
	Settings settings_;
	Probe probe_;
	bool probing_ = false, probeEnded_ = false, checking_ = false, checkOk_ = false;
	std::vector<std::wstring> checkLines_;
	std::vector<Drive> drives_;
	std::wstring pinnedDrive_;  // a card the player picked from the menu (kept while it's plugged in)
	int drive_ = -1;            // drives_'s index of the target card, -1: none (or a folder)

	Screen screen_ = Screen::Ready;
	int step_ = -1, stepCount_ = 3;
	double stepFrac_ = 0, shownPct_ = 0, eta_ = -1;
	int jobsDone_ = 0, jobsTotal_ = 0;
	bool prelude_ = false;
	ULONGLONG buildStart_ = 0, stepStart_ = 0;
	int stepSeconds_[3] = {}, stepJobs_[3] = {};
	int doneSeconds_ = 0;
	int result_ = 0;  // the backend's last word: 1 done, 2 failed, 3 cancelled
	bool cancelling_ = false;
	bool broughtSave_ = false, keptOldSave_ = false, builtToFolder_ = false;
	std::wstring failMessage_, builtRoot_, builtName_;

	std::vector<std::wstring> log_;
	bool logOpen_ = false, logFollow_ = true;
	int logTop_ = 0;       // the first line shown when not following
	int logVisible_ = 20;  // the lines that fit

	std::vector<Hit> hits_;
	Rect menuAnchor_;  // the button a menu opens under
	int hover_ = 0, pressed_ = 0, focus_ = 0;
	bool keyboard_ = false, tracking_ = false, animating_ = false;
	float spin_ = 0;

	Backend probeRun_, checkRun_, buildRun_;
	ITaskbarList3* taskbar_ = nullptr;

	// --autotest
	bool auto_ = false, autoShot_ = false;
	std::wstring autoPrefix_;
};
