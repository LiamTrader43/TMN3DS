#include "app.h"

#include <commctrl.h>
#include <shlobj.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

#pragma comment(lib, "comctl32.lib")

#if __has_include("version.h")
#include "version.h"  // (build.py's: the release's version)
#endif
#ifndef TMN_VERSION
#define TMN_VERSION L"dev"
#endif

// The look (mockup C: slate, orange)
static const Color BG = rgb(0x1E242C), CIRCLE = rgb(0x2B3440), TEXT = rgb(0xEEF2F6), MUTED = rgb(0xA9B4C0),
                   ACCENT = rgb(0xF59A3C), ACCENT_HOVER = rgb(0xF7AA5A), ACCENT_LIGHT = rgb(0xF7B46E),
                   CARD = rgb(0x262E38), DIVIDER = rgb(0x323C48), LINE = rgb(0x2B3440), PILL = rgb(0x3B4654),
                   ARROW = rgb(0x56636F), GREEN = rgb(0x6CC08A), GREEN_DARK = rgb(0x0E2416),
                   CANCEL_BORDER = rgb(0x7A4A3C), CANCEL_TEXT = rgb(0xFFAE9C), WARN = rgb(0xF2C66B),
                   ERROR_TEXT = rgb(0xFF9C8F), DIM = rgb(0xC3CCD6), PENDING = rgb(0x8693A0), BUILD_TEXT = rgb(0x1E1408),
                   LOG_BG = rgb(0x161B21), HOVER = rgb(0xFFFFFF, 0.06f), PRESS = rgb(0xFFFFFF, 0.10f);

// Icons of Segoe Fluent Icons / Segoe MDL2 Assets
static const wchar_t I_SETTINGS = 0xE713, I_HELP = 0xE9CE, I_GAME = 0xE7FC, I_SDCARD = 0xE7F1, I_FOLDER = 0xE8B7,
                     I_PACKAGE = 0xE7B8, I_CHECK = 0xE73E;

enum {
	ID_NONE,
	ID_GEAR,
	ID_HELP,
	ID_GAME,
	ID_TARGET,
	ID_BUILD,
	ID_SAVE,
	ID_KEEP,
	ID_CHECK,
	ID_LOG,
	ID_HIDELOG,
	ID_CANCEL,
	ID_OPEN,
	ID_CLOSE,
	ID_BACK,
	ID_SAVELOG,
	ID_COPYLOG
};
enum { TIMER_ANIM = 1, TIMER_TICK, TIMER_KILL };

// What a build needs: the data on the card (about 650 MB, README), the work folder on the PC (measured: a full build's
// work folder at its biggest, plus room)
static const ULONGLONG NEED_CARD = 650'000'000ULL, NEED_WORK = 2'000'000'000ULL;
// How much of the way each step is (a full build's times: export, pack, levels)
static const double STEP_WEIGHT[3] = {0.12, 0.69, 0.19}; // (a full build on a 2026 desktop: export 112 s, pack 640 s, levels 171 s)

static const wchar_t* const STEP_ACTIVE_LABEL[3] = {L"EXPORTING", L"PACKING", L"PACKING"};
static const wchar_t* const STEP_ACTIVE_VALUE[3] = {L"Your game's data", L"Animations, stages, sounds and menus",
                                                    L"The levels"};
static const wchar_t* const STEP_DONE_LABEL[3] = {L"YOUR GAME", L"ANIMATIONS AND SOUNDS", L"LEVELS"};
static const wchar_t* const STEP_DONE_VALUE[3] = {L"Exported", L"Packed", L"Packed"};
static const wchar_t* const STEP_PENDING_VALUE[3] = {L"Export your game's data",
                                                     L"Pack the animations, stages, sounds and menus",
                                                     L"Pack the levels"};
static const wchar_t STEP_GLYPH[3] = {I_GAME, I_PACKAGE, I_SDCARD};

static const float COL_W = 240, ARROW_W = 36, COL_GAP = 20, CARD_W = 640;

static std::vector<std::wstring> fields(const std::wstring& line)
{
	std::vector<std::wstring> f;
	size_t start = 0, tab;
	while ((tab = line.find(L'\t', start)) != std::wstring::npos) {
		f.push_back(line.substr(start, tab - start));
		start = tab + 1;
	}
	f.push_back(line.substr(start));
	return f;
}

static int toInt(const std::wstring& s) { return (int)wcstol(s.c_str(), nullptr, 10); }

static std::wstring fmt(const wchar_t* f, ...)
{
	wchar_t buf[1024];
	va_list a;
	va_start(a, f);
	vswprintf(buf, 1024, f, a);
	va_end(a);
	return buf;
}

// ---- Setting up ----

bool App::init(HWND hwnd, bool test)
{
	hwnd_ = hwnd;
	test_ = test;
	if (!gfx_.init())
		return false;
	gfx_.bindWindow(hwnd);
	if (hwnd)
		dpi_ = (float)GetDpiForWindow(hwnd);
	if (!test) {
		settings_.load();
		drives_ = listDrives();
		pickTarget();
		startProbe();
	}
	return true;
}

void App::onTaskbarCreated()
{
	if (!taskbar_)
		CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&taskbar_));
}

void App::invalidate()
{
	if (hwnd_)
		InvalidateRect(hwnd_, nullptr, FALSE);
}

void App::animate(bool on)
{
	if (on == animating_ || !hwnd_)
		return;
	animating_ = on;
	if (on)
		SetTimer(hwnd_, TIMER_ANIM, 16, nullptr);
	else
		KillTimer(hwnd_, TIMER_ANIM);
}

// ---- Where things go ----

std::wstring App::targetRoot() const
{
	if (!settings_.targetFolder.empty())
		return settings_.targetFolder;
	return drive_ >= 0 ? drives_[drive_].root : L"";
}

std::wstring App::targetName() const
{
	if (!settings_.targetFolder.empty())
		return baseName(settings_.targetFolder);
	return drive_ >= 0 ? driveName(drives_[drive_]) : L"";
}

std::wstring App::workDir() const { return settings_.workDir.empty() ? defaultWorkDir() : settings_.workDir; }

bool App::saveUsable() const
{
	return !probe_.save.empty() && probe_.saveError.empty() && !probe_.saveLines.empty();
}

void App::pickTarget()
{
	drive_ = -1;
	if (!settings_.targetFolder.empty())
		return;
	for (size_t i = 0; i < drives_.size(); i++)
		if (_wcsicmp(drives_[i].root.c_str(), pinnedDrive_.c_str()) == 0)
			drive_ = (int)i;
	if (drive_ < 0)
		for (size_t i = 0; i < drives_.size(); i++)
			if (drive_ < 0 || drives_[i].score > drives_[drive_].score)
				drive_ = (int)i;
}

void App::rescanDrives()
{
	drives_ = listDrives();
	pickTarget();
	invalidate();
}

void App::onDeviceChange()
{
	if (screen_ == Screen::Ready && !test_)
		rescanDrives();
}

bool App::ready(std::wstring& label, std::wstring& why, Color& whyColor) const
{
	label = L"NOT READY";
	whyColor = WARN;
	if (probing_ || !probe_.finished) {
		label = L"WAITING";
		why = L"Looking for your game\u2026";
		whyColor = MUTED;
		return false;
	}
	if (!probe_.error.empty()) {
		why = probe_.error;
		whyColor = ERROR_TEXT;
		return false;
	}
	if (probe_.game.empty() || !probe_.problem.empty()) {
		why = L"Pick your game first.";
		return false;
	}
	std::wstring root = targetRoot();
	if (root.empty()) {
		why = L"Pick where it goes.";
		return false;
	}
	ULONGLONG cardFree = drive_ >= 0 && settings_.targetFolder.empty() ? drives_[drive_].free : freeBytes(root);
	bool there = dirExists(joinPath(root, L"3ds\\TMN3DS"));  // (an older build's: replaced)
	if (cardFree && cardFree < NEED_CARD && !there) {
		why = L"Not enough space there: it needs 650 MB.";
		return false;
	}
	std::wstring work = workDir();
	ULONGLONG workFree = freeBytes(work), need = NEED_WORK;
	if (_wcsnicmp(work.c_str(), root.c_str(), 2) == 0)
		need += NEED_CARD;
	if (workFree && workFree < need) {
		why = L"Needs about " + formatBytes(need) + L" free on " + work.substr(0, 2) + L" (it has " +
		      formatBytes(workFree) + L").";
		return false;
	}
	label = L"READY";
	why = L"10 to 20 minutes.\nNeeds about " + formatBytes(need) + L" on this PC.";
	whyColor = MUTED;
	return true;
}

// ---- The backend ----

void App::startProbe()
{
	if (probing_)
		return;
	probe_ = Probe();
	std::vector<std::wstring> args = {L"probe"};
	if (!settings_.gameDir.empty()) {
		args.push_back(L"--game");
		args.push_back(settings_.gameDir);
	}
	if (!settings_.saveFile.empty()) {
		args.push_back(L"--save");
		args.push_back(settings_.saveFile);
	}
	std::wstring err;
	if (!probeRun_.start(hwnd_, WM_BACKEND, TAG_PROBE, args, &err)) {
		probe_.error = err;
		probe_.finished = true;
	} else {
		probing_ = true;
		animate(true);
	}
	invalidate();
}

void App::startCheck()
{
	if (checking_)
		return;
	checkLines_.clear();
	checkOk_ = false;
	std::wstring err;
	if (!checkRun_.start(hwnd_, WM_BACKEND, TAG_CHECK, {L"check"}, &err)) {
		MessageBoxW(hwnd_, err.c_str(), L"TMN3DS Data Builder", MB_ICONERROR);
		return;
	}
	checking_ = true;
}

void App::startBuild()
{
	std::wstring label, why;
	Color c;
	if (!ready(label, why, c))
		return;
	std::wstring root = targetRoot();
	bool bring = settings_.bringSave && saveUsable();
	if (bring && fileExists(joinPath(root, L"3ds\\TMN3DS\\story.sav")) && !test_) {
		TASKDIALOG_BUTTON buttons[] = {{100, L"Replace it with my PC save"}, {101, L"Keep the save that's there"}};
		TASKDIALOGCONFIG td = {sizeof td};
		td.hwndParent = hwnd_;
		td.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_USE_COMMAND_LINKS | TDF_POSITION_RELATIVE_TO_WINDOW;
		td.dwCommonButtons = TDCBF_CANCEL_BUTTON;
		td.pszWindowTitle = L"TMN3DS Data Builder";
		td.pszMainInstruction = L"There's already a TMN3DS save there";
		td.pszContent = L"Bringing over your PC save replaces it. The one there is kept as story.sav.bak.";
		td.cButtons = 2;
		td.pButtons = buttons;
		td.nDefaultButton = 100;
		int pressed = 0;
		if (FAILED(TaskDialogIndirect(&td, &pressed, nullptr, nullptr)) || pressed == IDCANCEL)
			return;
		if (pressed == 101)
			bring = false;
	}
	std::vector<std::wstring> args = {L"build", probe_.game, root, L"--work", workDir()};
	if (settings_.keepWork)
		args.push_back(L"--keep-work");
	if (bring) {
		args.push_back(L"--save");
		args.push_back(probe_.save);
	}
	log_.clear();
	logFollow_ = true;
	step_ = -1;
	stepFrac_ = shownPct_ = 0;
	eta_ = -1;
	jobsDone_ = jobsTotal_ = 0;
	prelude_ = false;
	std::fill(std::begin(stepSeconds_), std::end(stepSeconds_), 0);
	std::fill(std::begin(stepJobs_), std::end(stepJobs_), 0);
	doneSeconds_ = 0;
	result_ = 0;
	cancelling_ = false;
	keptOldSave_ = false;
	broughtSave_ = bring;
	builtRoot_ = root;
	builtName_ = targetName();
	builtToFolder_ = !settings_.targetFolder.empty();
	failMessage_.clear();
	buildStart_ = stepStart_ = GetTickCount64();
	std::wstring err;
	if (!buildRun_.start(hwnd_, WM_BACKEND, TAG_BUILD, args, &err)) {
		failMessage_ = err;
		setScreen(Screen::Failed);
		return;
	}
	setScreen(Screen::Building);
	SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED);  // (no sleeping in the middle of it)
	if (hwnd_)
		SetTimer(hwnd_, TIMER_TICK, 500, nullptr);
	if (taskbar_)
		taskbar_->SetProgressState(hwnd_, TBPF_NORMAL);
}

void App::setScreen(Screen s)
{
	screen_ = s;
	focus_ = 0;
	invalidate();
}

void App::addLog(const std::wstring& line)
{
	log_.push_back(line);
	if (log_.size() > 50000)  // (the last 50000 lines)
		log_.erase(log_.begin(), log_.begin() + 10000);
}

double App::overall() const
{
	if (screen_ == Screen::Done)
		return 1;
	double p = 0;
	for (int k = 0; k < 3 && k < step_; k++)
		p += STEP_WEIGHT[k];
	if (step_ >= 0 && step_ < 3)
		p += STEP_WEIGHT[step_] * stepFrac_;
	return std::min(1.0, p);
}

void App::onBackend(WPARAM tag, LPARAM ended)
{
	Backend& run = tag == TAG_PROBE ? probeRun_ : tag == TAG_CHECK ? checkRun_ : buildRun_;
	for (const std::wstring& line : run.take()) {
		std::vector<std::wstring> f = fields(line);
		const std::wstring& k = f[0];
		std::wstring v = f.size() > 1 ? f[1] : L"";
		if (tag == TAG_PROBE) {
			if (k == L"game")
				probe_.game = v;
			else if (k == L"how")
				probe_.how = v;
			else if (k == L"problem")
				probe_.problem = v;
			else if (k == L"part" && f.size() > 2)
				probe_.parts.push_back({v, f[2] == L"1"});
			else if (k == L"save")
				probe_.save = v;
			else if (k == L"saveline")
				probe_.saveLines.push_back(v);
			else if (k == L"saveerror")
				probe_.saveError = v;
			else if (k == L"end")
				probeEnded_ = true;
		} else if (tag == TAG_CHECK) {
			if (k == L"tool" && f.size() > 3)
				checkLines_.push_back((f[2] == L"1" ? L"\u2713  " : L"\u2717  ") + v + L": " + f[3]);
			else if (k == L"end")
				checkOk_ = v == L"1";
		} else if (k == L"step" && f.size() > 2) {
			ULONGLONG now = GetTickCount64();
			if (step_ >= 0 && step_ < 3)
				stepSeconds_[step_] = (int)((now - stepStart_) / 1000);
			step_ = toInt(v);
			stepCount_ = toInt(f[2]);
			stepStart_ = now;
			stepFrac_ = 0;
			jobsDone_ = jobsTotal_ = 0;
			prelude_ = true;
			animate(true);
		} else if (k == L"jobs" && f.size() > 5) {
			if (toInt(v) == step_) {
				jobsDone_ = toInt(f[2]);
				jobsTotal_ = toInt(f[3]);
				stepFrac_ = std::max(stepFrac_, wcstod(f[4].c_str(), nullptr));
				prelude_ = f[5] == L"1";
				if (!prelude_ && step_ >= 0 && step_ < 3)
					stepJobs_[step_] = jobsTotal_;
				animate(true);
				if (auto_ && !autoShot_ && step_ == 1 && stepFrac_ >= 0.3) {
					autoShot_ = true;
					shot((autoPrefix_ + L"_building.png").c_str(), W_, H_, 192);
				}
			}
		} else if (k == L"log") {
			addLog(v);
			if (v == L"Kept the old story.sav as story.sav.bak")
				keptOldSave_ = true;
		} else if (k == L"done") {
			doneSeconds_ = toInt(v);
			result_ = 1;
		} else if (k == L"failed") {
			failMessage_ = v;
			result_ = 2;
		} else if (k == L"cancelled") {
			result_ = 3;
		}
	}
	if (ended) {
		if (tag == TAG_PROBE) {
			probing_ = false;
			probe_.finished = true;
			if (!probeEnded_ && probe_.error.empty())
				probe_.error = fmt(L"Couldn't look for the game (the backend stopped, exit code %lu).",
				                   probeRun_.exitCode());
			probeEnded_ = false;
			probeRun_.close();
			if (auto_)
				startBuild();
		} else if (tag == TAG_CHECK) {
			checking_ = false;
			checkRun_.close();
			std::wstring text;
			for (const std::wstring& l : checkLines_)
				text += l + L"\n";
			MessageBoxW(hwnd_,
			            ((checkOk_ ? L"Everything the builder needs is there.\n\n" : L"Something's missing:\n\n") + text)
			                .c_str(),
			            L"TMN3DS Data Builder", checkOk_ ? MB_ICONINFORMATION : MB_ICONWARNING);
		} else {
			buildEnded();
		}
	}
	invalidate();
}

void App::buildEnded()
{
	ULONGLONG now = GetTickCount64();
	if (step_ >= 0 && step_ < 3)
		stepSeconds_[step_] = (int)((now - stepStart_) / 1000);
	DWORD code = buildRun_.exitCode();
	buildRun_.close();
	if (hwnd_) {
		KillTimer(hwnd_, TIMER_TICK);
		KillTimer(hwnd_, TIMER_KILL);
	}
	SetThreadExecutionState(ES_CONTINUOUS);
	if (result_ == 0) {
		failMessage_ = cancelling_ ? L"" : fmt(L"The builder stopped unexpectedly (exit code %lu).", code);
		result_ = cancelling_ ? 3 : 2;
	}
	if (result_ == 1 && !doneSeconds_)
		doneSeconds_ = (int)((now - buildStart_) / 1000);
	setScreen(result_ == 1 ? Screen::Done : result_ == 3 ? Screen::Cancelled : Screen::Failed);
	if (taskbar_)
		taskbar_->SetProgressState(hwnd_, result_ == 1 || result_ == 3 ? TBPF_NOPROGRESS : TBPF_ERROR);
	if (hwnd_ && GetForegroundWindow() != hwnd_) {
		FLASHWINFO fw = {sizeof fw, hwnd_, FLASHW_ALL | FLASHW_TIMERNOFG, 0, 0};
		FlashWindowEx(&fw);
	}
	if (auto_) {
		shot((autoPrefix_ + (result_ == 1 ? L"_done.png" : L"_stopped.png")).c_str(), W_, H_, 192);
		FILE* f = _wfopen((autoPrefix_ + L".log").c_str(), L"wb");
		if (f) {
			for (const std::wstring& l : log_) {
				std::string s = narrow(l) + "\n";
				fwrite(s.data(), 1, s.size(), f);
			}
			fclose(f);
		}
		PostQuitMessage(result_ == 1 ? 0 : 1);
	}
}

void App::onTimer(UINT_PTR id)
{
	if (id == TIMER_ANIM) {
		spin_ = std::fmod(spin_ + 7.0f, 360.0f);
		double target = overall();
		shownPct_ += (target - shownPct_) * 0.12;
		if (std::fabs(target - shownPct_) < 0.0015)
			shownPct_ = target;
		if (!probing_ && shownPct_ == target)
			animate(false);
		invalidate();
	} else if (id == TIMER_TICK) {
		double p = overall(), e = (GetTickCount64() - buildStart_) / 1000.0;
		if (p > 0.08 && e > 45) {
			double est = e * (1 - p) / p;
			eta_ = eta_ < 0 ? est : eta_ * 0.85 + est * 0.15;
		}
		if (taskbar_)
			taskbar_->SetProgressValue(hwnd_, (ULONGLONG)(p * 1000), 1000);
		invalidate();
	} else if (id == TIMER_KILL) {
		KillTimer(hwnd_, TIMER_KILL);
		buildRun_.kill();
	}
}

std::wstring App::timeLine() const
{
	int e = (int)((GetTickCount64() - buildStart_) / 1000);
	std::wstring s = formatDuration(e) + L" so far";
	if (cancelling_)
		return s + L" \u00B7 stopping\u2026";
	if (eta_ > 0) {
		int m = (int)std::lround(eta_ / 60);
		s += m <= 1 ? L" \u00B7 about a minute left" : fmt(L" \u00B7 about %d minutes left", m);
	}
	return s;
}

bool App::onClose()
{
	if (screen_ == Screen::Building && !test_ &&
	    MessageBoxW(hwnd_, L"A build is running. Stop it and quit?", L"TMN3DS Data Builder",
	                MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES)
		return false;
	buildRun_.kill();
	probeRun_.kill();
	checkRun_.kill();
	return true;
}

// ---- Things the player does ----

static int popup(HWND hwnd, HMENU menu, const Rect& under, float dpi)
{
	POINT p = {(LONG)(under.x * dpi / 96), (LONG)(under.bottom() * dpi / 96 + 4)};
	ClientToScreen(hwnd, &p);
	int cmd = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, p.x, p.y, hwnd, nullptr);
	DestroyMenu(menu);
	return cmd;
}

void App::chooseGame()
{
	HMENU m = CreatePopupMenu();
	AppendMenuW(m, MF_STRING, 1, L"Choose its folder\u2026");
	if (!settings_.gameDir.empty())
		AppendMenuW(m, MF_STRING, 2, L"Find it through Steam");
	int cmd = popup(hwnd_, m, menuAnchor_, dpi_);
	if (cmd == 1) {
		std::wstring path = !probe_.game.empty() ? probe_.game : settings_.gameDir;
		if (!pickFolder(hwnd_, L"Where's Shredder's Revenge installed?", path))
			return;
		settings_.gameDir = path;
	} else if (cmd == 2) {
		settings_.gameDir.clear();
	} else {
		return;
	}
	settings_.save();
	startProbe();
}

void App::chooseTarget()
{
	drives_ = listDrives();
	pickTarget();
	HMENU m = CreatePopupMenu();
	for (size_t i = 0; i < drives_.size(); i++) {
		bool on = settings_.targetFolder.empty() && drive_ == (int)i;
		std::wstring t = driveName(drives_[i]) + L"  (" + formatBytes(drives_[i].free) + L" free)";
		AppendMenuW(m, MF_STRING | (on ? MF_CHECKED : 0), 100 + i, t.c_str());
	}
	if (drives_.empty())
		AppendMenuW(m, MF_STRING | MF_GRAYED, 0, L"No SD card found");
	AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
	std::wstring folder = settings_.targetFolder.empty() ? L"A folder on this PC\u2026"
	                                                     : L"A folder on this PC: " + settings_.targetFolder;
	AppendMenuW(m, MF_STRING | (settings_.targetFolder.empty() ? 0 : MF_CHECKED), 1, folder.c_str());
	AppendMenuW(m, MF_STRING, 2, L"Look for SD cards again");
	int cmd = popup(hwnd_, m, menuAnchor_, dpi_);
	if (cmd >= 100 && cmd < 100 + (int)drives_.size()) {
		pinnedDrive_ = drives_[cmd - 100].root;
		settings_.targetFolder.clear();
	} else if (cmd == 1) {
		std::wstring path = settings_.targetFolder.empty() ? knownFolder(FOLDERID_Desktop) : settings_.targetFolder;
		if (!pickFolder(hwnd_, L"Where should the SD card's files go?", path))
			return;
		settings_.targetFolder.clear();
		for (const Drive& d : drives_)  // (the card's own root: the card)
			if (_wcsicmp(d.root.c_str(), joinPath(path, L"").c_str()) == 0)
				pinnedDrive_ = d.root, path.clear();
		settings_.targetFolder = path;
	} else if (cmd == 2) {
		pinnedDrive_.clear();
	} else {
		return;
	}
	settings_.save();
	pickTarget();
	invalidate();
}

void App::settingsMenu()
{
	HMENU m = CreatePopupMenu();
	std::wstring work = L"Work folder: " + workDir();
	AppendMenuW(m, MF_STRING | MF_GRAYED, 0, work.c_str());
	AppendMenuW(m, MF_STRING, 1, L"Change the work folder\u2026");
	if (!settings_.workDir.empty())
		AppendMenuW(m, MF_STRING, 2, L"Use the default work folder");
	if (dirExists(workDir()))
		AppendMenuW(m, MF_STRING, 3, L"Open the work folder");
	AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
	std::wstring save = L"PC save: " + (probe_.save.empty() ? std::wstring(L"none found") : probe_.save);
	AppendMenuW(m, MF_STRING | MF_GRAYED, 0, save.c_str());
	AppendMenuW(m, MF_STRING | (probing_ ? MF_GRAYED : 0), 4, L"Use a different PC save…");
	if (!settings_.saveFile.empty())
		AppendMenuW(m, MF_STRING | (probing_ ? MF_GRAYED : 0), 5, L"Find my PC save through Steam");
	int cmd = popup(hwnd_, m, menuAnchor_, dpi_);
	bool reprobe = false;
	if (cmd == 1) {
		std::wstring path = workDir();
		if (!pickFolder(hwnd_, L"Where should the builder keep its work files?", path))
			return;
		settings_.workDir = path;
	} else if (cmd == 2) {
		settings_.workDir.clear();
	} else if (cmd == 3) {
		openInExplorer(workDir());
		return;
	} else if (cmd == 4) {
		std::wstring path = probe_.save;
		if (!pickPcSave(hwnd_, path))
			return;
		settings_.saveFile = path;
		reprobe = true;
	} else if (cmd == 5) {
		settings_.saveFile.clear();
		reprobe = true;
	} else {
		return;
	}
	settings_.save();
	if (reprobe)
		startProbe();
	invalidate();
}

void App::help()
{
	for (const std::wstring& d : {exeDir(), parentDir(exeDir())}) {
		std::wstring readme = joinPath(d, L"README.txt");
		if (fileExists(readme)) {
			openInExplorer(readme);
			return;
		}
	}
	MessageBoxW(hwnd_,
	            L"1. Pick your game (found through Steam when it can be).\n"
	            L"2. Put your 3DS's SD card in, or pick a folder to copy to the card later.\n"
	            L"3. Build. Then install TMN3DS.cia with FBI and start TMN3DS from the HOME Menu.",
	            L"TMN3DS Data Builder", MB_ICONINFORMATION);
}

void App::saveLog()
{
	std::wstring path = joinPath(knownFolder(FOLDERID_Desktop), L"TMN3DS build log.txt");
	if (!pickSaveFile(hwnd_, L"Save the build's log", L"TMN3DS build log.txt", path))
		return;
	FILE* f = _wfopen(path.c_str(), L"wb");
	if (!f) {
		MessageBoxW(hwnd_, (L"Couldn't write " + path).c_str(), L"TMN3DS Data Builder", MB_ICONERROR);
		return;
	}
	for (const std::wstring& l : log_) {
		std::string s = narrow(l) + "\r\n";
		fwrite(s.data(), 1, s.size(), f);
	}
	fclose(f);
}

void App::copyLog()
{
	std::wstring text;
	for (const std::wstring& l : log_)
		text += l + L"\r\n";
	if (!OpenClipboard(hwnd_))
		return;
	EmptyClipboard();
	HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, (text.size() + 1) * sizeof(wchar_t));
	if (h) {
		memcpy(GlobalLock(h), text.c_str(), (text.size() + 1) * sizeof(wchar_t));
		GlobalUnlock(h);
		SetClipboardData(CF_UNICODETEXT, h);
	}
	CloseClipboard();
}

void App::activate(int id)
{
	bool shown = false;  // (only what's on the screen now, and enabled)
	for (const Hit& h : hits_)
		if (h.id == id && h.enabled) {
			shown = true;
			menuAnchor_ = h.r;
		}
	if (!shown)
		return;
	switch (id) {
	case ID_GEAR:
		settingsMenu();
		break;
	case ID_HELP:
		help();
		break;
	case ID_GAME:
		chooseGame();
		break;
	case ID_TARGET:
		chooseTarget();
		break;
	case ID_BUILD:
		startBuild();
		break;
	case ID_SAVE:
		settings_.bringSave = !settings_.bringSave;
		settings_.save();
		break;
	case ID_KEEP:
		settings_.keepWork = !settings_.keepWork;
		settings_.save();
		break;
	case ID_CHECK:
		startCheck();
		break;
	case ID_LOG:
		logOpen_ = true;
		logFollow_ = true;
		focus_ = 0;
		break;
	case ID_HIDELOG:
		logOpen_ = false;
		focus_ = 0;
		break;
	case ID_CANCEL:
		if (screen_ == Screen::Building && !cancelling_) {
			cancelling_ = true;
			buildRun_.send("cancel");
			SetTimer(hwnd_, TIMER_KILL, 8000, nullptr);  // (still going 8 s later: stopped hard)
		}
		break;
	case ID_OPEN:
		openInExplorer(joinPath(builtRoot_, L"3ds\\TMN3DS"));
		break;
	case ID_CLOSE:
		PostMessageW(hwnd_, WM_CLOSE, 0, 0);
		break;
	case ID_BACK:
		logOpen_ = false;
		setScreen(Screen::Ready);
		rescanDrives();
		break;
	case ID_SAVELOG:
		saveLog();
		break;
	case ID_COPYLOG:
		copyLog();
		break;
	}
	invalidate();
}

// ---- Input ----

int App::hitAt(float x, float y) const
{
	for (auto it = hits_.rbegin(); it != hits_.rend(); ++it)
		if (it->r.contains(x, y))
			return it->id;
	return 0;
}

void App::onMouseMove(int px, int py)
{
	if (!tracking_) {
		TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, hwnd_, 0};
		TrackMouseEvent(&t);
		tracking_ = true;
	}
	int h = hitAt(px * 96.0f / dpi_, py * 96.0f / dpi_);
	if (h != hover_) {
		hover_ = h;
		invalidate();
	}
}

void App::onMouseLeave()
{
	tracking_ = false;
	if (hover_) {
		hover_ = 0;
		invalidate();
	}
}

void App::onMouseDown(int px, int py)
{
	keyboard_ = false;
	pressed_ = hitAt(px * 96.0f / dpi_, py * 96.0f / dpi_);
	if (pressed_)
		SetCapture(hwnd_);
	invalidate();
}

void App::onMouseUp(int px, int py)
{
	ReleaseCapture();
	int h = hitAt(px * 96.0f / dpi_, py * 96.0f / dpi_);
	int was = pressed_;
	pressed_ = 0;
	invalidate();
	if (h && h == was)
		activate(h);
}

void App::onWheel(int delta)
{
	if (!logOpen_)
		return;
	int total = (int)log_.size(), maxTop = std::max(0, total - logVisible_);
	int top = logFollow_ ? maxTop : logTop_;
	top = std::clamp(top - delta / 40, 0, maxTop);
	logTop_ = top;
	logFollow_ = top >= maxTop;
	invalidate();
}

bool App::onKey(WPARAM key)
{
	if (key == VK_TAB) {
		std::vector<int> ids;
		for (const Hit& h : hits_)
			if (h.enabled && std::find(ids.begin(), ids.end(), h.id) == ids.end())
				ids.push_back(h.id);
		if (ids.empty())
			return true;
		auto it = std::find(ids.begin(), ids.end(), focus_);
		bool back = GetKeyState(VK_SHIFT) < 0;
		if (it == ids.end())
			focus_ = back ? ids.back() : ids.front();
		else if (back)
			focus_ = it == ids.begin() ? ids.back() : *(it - 1);
		else
			focus_ = it + 1 == ids.end() ? ids.front() : *(it + 1);
		keyboard_ = true;
		invalidate();
		return true;
	}
	if ((key == VK_RETURN || key == VK_SPACE) && focus_) {
		activate(focus_);
		return true;
	}
	if (key == VK_ESCAPE && logOpen_) {
		activate(ID_HIDELOG);
		return true;
	}
	return false;
}

bool App::onSetCursor()
{
	SetCursor(LoadCursorW(nullptr, hover_ && std::any_of(hits_.begin(), hits_.end(), [&](const Hit& h) {
		                                  return h.id == hover_ && h.enabled;
	                                  })
	                                   ? IDC_HAND
	                                   : IDC_ARROW));
	return true;
}

void App::onSize() { gfx_.resize(); }

// ---- Drawing ----

void App::paint()
{
	RECT rc;
	GetClientRect(hwnd_, &rc);
	W_ = rc.right * 96.0f / dpi_;
	H_ = rc.bottom * 96.0f / dpi_;
	if (gfx_.beginWindow(dpi_)) {
		draw();
		if (!gfx_.end())
			invalidate();
	}
}

bool App::shot(const wchar_t* path, float w, float h, float dpi)
{
	float ow = W_, oh = H_;
	W_ = w;
	H_ = h;
	bool ok = gfx_.beginBitmap(w, h, dpi);
	if (ok) {
		draw();
		ok = gfx_.end() && gfx_.savePng(path);
	}
	W_ = ow;
	H_ = oh;
	return ok;
}

void App::hit(const Rect& r, int id, bool enabled) { hits_.push_back({r, id, enabled}); }

void App::focusRing(const Rect& r, float radius)
{
	gfx_.strokeRound({r.x - 4, r.y - 4, r.w + 8, r.h + 8}, radius + 4, ACCENT_LIGHT, 2);
}

void App::pill(const Rect& r, const std::wstring& text, int id, bool enabled, Color border, Color textColor)
{
	if (enabled && (pressed_ == id || hover_ == id))
		gfx_.fillRound(r, r.h / 2, pressed_ == id ? PRESS : HOVER);
	gfx_.strokeRound(r, r.h / 2, enabled ? border : LINE, 1);
	gfx_.text(text, Font::Button, r, enabled ? textColor : PENDING, Align::Center, true, false);
	if (keyboard_ && focus_ == id)
		focusRing(r, r.h / 2);
	hit(r, id, enabled);
}

void App::iconButton(float cx, float cy, wchar_t glyph, int id, const wchar_t*)
{
	Rect r = {cx - 22, cy - 22, 44, 44};
	if (hover_ == id || pressed_ == id)
		gfx_.fillCircle(cx, cy, 22, pressed_ == id ? PRESS : HOVER);
	gfx_.icon(glyph, 18, cx, cy, MUTED);
	if (keyboard_ && focus_ == id)
		focusRing(r, 22);
	hit(r, id, true);
}

void App::toggle(float x, float y, bool on, bool enabled)
{
	Color track = !enabled ? LINE : on ? ACCENT : PILL;
	gfx_.fillRound({x, y, 44, 26}, 13, track);
	gfx_.fillCircle(on ? x + 31 : x + 13, y + 13, 10, !enabled ? PILL : on ? BUILD_TEXT : TEXT);
}

void App::header(bool buttons)
{
	gfx_.text(L"TMN3DS Data Builder", Font::Title, {28, 26, 500, 28}, TEXT, Align::Left, true, false);
	if (buttons) {
		iconButton(W_ - 28 - 22 - 50, 40, I_SETTINGS, ID_GEAR, L"Settings");
		iconButton(W_ - 28 - 22, 40, I_HELP, ID_HELP, L"Help");
	} else {
		iconButton(W_ - 28 - 22, 40, I_HELP, ID_HELP, L"Help");
	}
}

void App::footer(const std::wstring& right, bool link)
{
	float y = H_ - 49;
	gfx_.line(0, y + 0.5f, W_, y + 0.5f, LINE, 1);
	gfx_.text(TMN_VERSION, Font::Footer, {28, y, 300, 49}, MUTED, Align::Left, true, false);
	if (right.empty())
		return;
	float w = 0;
	gfx_.measure(right, Font::Footer, 0, &w);
	Rect r = {W_ - 28 - w, y + 12, w, 25};
	gfx_.text(right, Font::Footer, r, link ? (hover_ == ID_CHECK ? rgb(0xFBCB98) : ACCENT_LIGHT) : MUTED, Align::Left,
	          true, false, link);
	if (link) {
		if (keyboard_ && focus_ == ID_CHECK)
			focusRing(r, 4);
		hit(r, ID_CHECK, !checking_);
	}
}

void App::arrow(float x, float y, bool dim)
{
	Color c = dim ? PILL : ARROW;
	gfx_.line(x + 2, y, x + 32, y, c, 2);
	gfx_.line(x + 25, y - 7, x + 32, y, c, 2);
	gfx_.line(x + 25, y + 7, x + 32, y, c, 2);
}

float App::column(float x, float y, const Column& c)
{
	float cx = x + COL_W / 2, cy = y + 48;
	if (c.kind == 1) {  // (the Build button)
		Rect r = {cx - 48, cy - 48, 96, 96};
		if (c.buildEnabled) {
			gfx_.fillCircle(cx, cy, 56, rgb(0xF59A3C, 0.16f));
			gfx_.fillCircle(cx, cy, 48, pressed_ == ID_BUILD ? ACCENT_LIGHT : hover_ == ID_BUILD ? ACCENT_HOVER : ACCENT);
			gfx_.text(L"Build", Font::Build, r, BUILD_TEXT, Align::Center, true, false);
		} else {
			gfx_.fillCircle(cx, cy, 48, CIRCLE);
			gfx_.text(L"Build", Font::Build, r, PENDING, Align::Center, true, false);
		}
		if (keyboard_ && focus_ == ID_BUILD)
			focusRing(r, 48);
		hit(r, ID_BUILD, c.buildEnabled);
	} else if (c.kind == 2) {  // (the progress ring: the whole build's)
		gfx_.strokeCircle(cx, cy, 48, CIRCLE, 8);
		gfx_.arc(cx, cy, 44, -90, (float)(shownPct_ * 360), ACCENT, 8);
		gfx_.text(fmt(L"%d%%", (int)(shownPct_ * 100)), Font::Percent, {cx - 48, cy - 48, 96, 96}, TEXT, Align::Center,
		          true, false);
	} else if (c.kind == 3) {  // (a step still to come)
		gfx_.strokeCircle(cx, cy, 48, PILL, 2, true);
		gfx_.icon(c.glyph, 36, cx, cy, PENDING);
	} else {
		gfx_.fillCircle(cx, cy, 48, CIRCLE);
		if (c.spinner) {
			gfx_.arc(cx, cy, 46, spin_, 80, ACCENT, 3);
			gfx_.icon(c.glyph, 40, cx, cy, rgb(0xF7B46E, 0.5f));
		} else {
			gfx_.icon(c.glyph, 40, cx, cy, ACCENT_LIGHT);
		}
	}
	if (c.badge) {
		float bx = cx + 34, by = cy + 34;
		gfx_.fillCircle(bx, by, 17, BG);
		gfx_.fillCircle(bx, by, 14, c.badge == 1 ? GREEN : rgb(0xE5604F));
		if (c.badge == 1)
			gfx_.icon(I_CHECK, 13, bx, by, GREEN_DARK);
		else
			gfx_.text(L"!", Font::Value, {bx - 14, by - 14, 28, 28}, rgb(0x2A0E0A), Align::Center, true, false);
	}
	float ty = cy + 48 + 14;
	ty += gfx_.text(c.label, Font::Caps, {x, ty, COL_W, 20}, c.labelColor, Align::Center, false, true) + 10;
	if (!c.value.empty())
		ty += gfx_.text(c.value, Font::Value, {x, ty, COL_W, 80}, c.kind == 3 ? DIM : TEXT, Align::Center) + 6;
	if (!c.sub.empty())
		ty += gfx_.text(c.sub, Font::Sub, {x, ty, COL_W, 80}, c.subColor, Align::Center);
	if (!c.button.empty()) {
		ty += 14;
		float w = 0;
		gfx_.measure(c.button, Font::Button, 0, &w);
		pill({cx - (w + 40) / 2, ty, w + 40, 40}, c.button, c.buttonId, c.buttonEnabled, PILL, TEXT);
		ty += 40;
	}
	return ty - y;
}

float App::columns(float y, Column c[3], bool dimArrows)
{
	float total = 3 * COL_W + 2 * (ARROW_W + 2 * COL_GAP);
	float x = (W_ - total) / 2, h = 0;
	for (int i = 0; i < 3; i++) {
		h = std::max(h, column(x, y, c[i]));
		x += COL_W;
		if (i < 2) {
			arrow(x + COL_GAP, y + 48, dimArrows && i == 1);
			x += ARROW_W + 2 * COL_GAP;
		}
	}
	return h;
}

void App::readyColumns(Column c[3])
{
	Column& g = c[0];
	g.glyph = I_GAME;
	g.label = L"YOUR GAME";
	g.labelColor = MUTED;
	g.subColor = MUTED;
	g.button = L"Change";
	g.buttonId = ID_GAME;
	g.buttonEnabled = !probing_;
	if (probing_ || !probe_.finished) {
		g.spinner = true;
		g.value = L"Looking for it\u2026";
		g.buttonEnabled = false;
	} else if (!probe_.error.empty()) {
		g.value = L"Can't look for it";
		g.sub = probe_.error;
		g.subColor = ERROR_TEXT;
	} else if (probe_.game.empty()) {
		g.value = L"Not found";
		g.sub = L"Show me where it's installed.";
		g.button = L"Choose\u2026";
	} else if (!probe_.problem.empty()) {
		g.value = L"Not the game";
		g.sub = L"That folder isn't Shredder's Revenge.";
		g.subColor = WARN;
	} else {
		g.value = L"Shredder's Revenge";
		std::wstring missing;
		for (const auto& p : probe_.parts)
			if (!p.second)
				missing += (missing.empty() ? L"" : L", ") + p.first;
		g.sub = std::wstring(probe_.how == L"steam" ? L"Steam" : L"Your folder") + L" \u00B7 " +
		        (missing.empty() ? L"everything found" : missing + L" left out");
	}

	Column& t = c[1];
	bool folder = !settings_.targetFolder.empty();
	t.glyph = folder ? I_FOLDER : I_SDCARD;
	t.label = folder ? L"FOLDER" : L"SD CARD";
	t.labelColor = MUTED;
	t.subColor = MUTED;
	t.button = L"Change";
	t.buttonId = ID_TARGET;
	if (folder) {
		t.value = baseName(settings_.targetFolder);
		t.sub = L"Copy it to the SD card afterwards";
	} else if (drive_ >= 0) {
		const Drive& d = drives_[drive_];
		t.value = driveName(d);
		bool there = dirExists(joinPath(d.root, L"3ds\\TMN3DS"));
		if (d.free < NEED_CARD && !there) {
			t.sub = L"Only " + formatBytes(d.free) + L" free \u00B7 needs 650 MB";
			t.subColor = WARN;
		} else {
			t.sub = formatBytes(d.free) + L" free \u00B7 needs 650 MB";
		}
	} else {
		t.value = L"No SD card";
		t.sub = L"Put the card in, or pick a folder.";
	}

	Column& b = c[2];
	b.kind = 1;
	std::wstring label, why;
	Color whyColor;
	b.buildEnabled = ready(label, why, whyColor);
	b.label = label;
	b.labelColor = MUTED;
	b.value = L"";
	b.sub = why;
	b.subColor = whyColor;
}

void App::buildColumns(Column c[3])
{
	bool stopped = screen_ == Screen::Failed || screen_ == Screen::Cancelled;
	int at = std::max(step_, 0);
	bool firstPending = true;
	for (int k = 0; k < 3; k++) {
		Column& col = c[k];
		col.glyph = STEP_GLYPH[k];
		col.labelColor = MUTED;
		col.subColor = MUTED;
		if (screen_ == Screen::Done || k < at) {
			col.badge = 1;
			col.label = STEP_DONE_LABEL[k];
			col.value = STEP_DONE_VALUE[k];
			col.sub = stepJobs_[k] ? fmt(L"%d jobs in %s", stepJobs_[k], formatDuration(stepSeconds_[k]).c_str())
			                       : L"Done in " + formatDuration(stepSeconds_[k]);
		} else if (k == at && stopped) {
			col.badge = 2;
			col.label = screen_ == Screen::Cancelled ? L"CANCELLED" : L"STOPPED";
			col.labelColor = ERROR_TEXT;
			col.value = STEP_ACTIVE_VALUE[k];
		} else if (k == at && step_ >= 0) {
			col.kind = 2;
			col.label = STEP_ACTIVE_LABEL[k];
			col.labelColor = ACCENT_LIGHT;
			col.value = STEP_ACTIVE_VALUE[k];
			col.sub = prelude_ || !jobsTotal_ ? L"Starting\u2026" : fmt(L"%d of %d jobs", jobsDone_, jobsTotal_);
		} else {
			col.kind = 3;
			col.label = firstPending && !stopped ? L"UP NEXT" : L"THEN";
			firstPending = false;
			col.value = STEP_PENDING_VALUE[k];
			if (k == 2 && !stopped)
				col.sub = L"Then it's all on " + (builtToFolder_ ? builtName_ : builtRoot_.substr(0, 2));
		}
	}
	if (step_ < 0 && screen_ == Screen::Building) {  // (before the backend's first step)
		c[0].kind = 2;
		c[0].label = STEP_ACTIVE_LABEL[0];
		c[0].labelColor = ACCENT_LIGHT;
		c[0].value = STEP_ACTIVE_VALUE[0];
		c[0].sub = L"Starting\u2026";
	}
}

float App::options(float y)
{
	float x = (W_ - CARD_W) / 2;
	bool canSave = saveUsable();
	std::wstring saveSub;
	Color saveColor = MUTED;
	if (probing_ || !probe_.finished)
		saveSub = L"Looking for it\u2026";
	else if (probe_.save.empty())
		saveSub = L"There's no PC save on this PC.";
	else if (!probe_.saveError.empty() || probe_.saveLines.empty())
		saveSub = L"Your PC save can't be read: " + probe_.saveError, saveColor = WARN;
	else if (!settings_.targetFolder.empty())
		saveSub = L"Replaces the progress there. The old one is kept as story.sav.bak.";
	else
		saveSub = L"Replaces the card's progress. The old one is kept as story.sav.bak.";
	struct Row {
		const wchar_t* title;
		std::wstring sub;
		Color subColor;
		bool on, enabled;
		int id;
	} rows[] = {
		{L"Bring over my PC save", saveSub, saveColor, settings_.bringSave && canSave, canSave, ID_SAVE},
		{L"Keep work files", L"A rebuild is quicker. Takes about 1.1 GB on this PC.", MUTED, settings_.keepWork, true,
		 ID_KEEP},
	};
	float rowY = y + 6;
	for (int i = 0; i < 2; i++) {  // (the card's height first, then the card under the rows)
		float textW = CARD_W - 40 - 44 - 20;
		rowY += 14 + gfx_.measure(rows[i].title, Font::OptTitle, textW) + 3 +
		        gfx_.measure(rows[i].sub, Font::OptSub, textW) + 14;
	}
	float cardH = rowY - y + 6;
	gfx_.fillRound({x, y, CARD_W, cardH}, 16, CARD);
	rowY = y + 6;
	for (int i = 0; i < 2; i++) {
		const Row& r = rows[i];
		float textW = CARD_W - 40 - 44 - 20;
		float th = gfx_.measure(r.title, Font::OptTitle, textW), sh = gfx_.measure(r.sub, Font::OptSub, textW);
		float h = 14 + th + 3 + sh + 14;
		Rect row = {x, rowY, CARD_W, h};
		if (r.enabled && (hover_ == r.id || pressed_ == r.id))
			gfx_.fillRound({x + 6, rowY + 2, CARD_W - 12, h - 4}, 10, HOVER);
		gfx_.text(r.title, Font::OptTitle, {x + 20, rowY + 14, textW, th}, r.enabled ? TEXT : PENDING);
		gfx_.text(r.sub, Font::OptSub, {x + 20, rowY + 14 + th + 3, textW, sh}, r.subColor);
		toggle(x + CARD_W - 20 - 44, rowY + h / 2 - 13, r.on, r.enabled);
		if (keyboard_ && focus_ == r.id)
			focusRing({x + 6, rowY + 2, CARD_W - 12, h - 4}, 10);
		hit(row, r.id, r.enabled);
		if (i == 0)
			gfx_.line(x + 20, rowY + h, x + CARD_W - 20, rowY + h, DIVIDER, 1);
		rowY += h;
	}
	return cardH;
}

void App::drawLog()
{
	header(false);
	Rect panel = {28, 72, W_ - 56, H_ - 72 - 49 - 72};
	gfx_.fillRound(panel, 12, LOG_BG);
	Rect inner = {panel.x + 16, panel.y + 12, panel.w - 40, panel.h - 24};
	float lh = gfx_.measure(L"Ag", Font::Mono, 0) + 2;
	logVisible_ = std::max(1, (int)(inner.h / lh));
	int total = (int)log_.size(), maxTop = std::max(0, total - logVisible_);
	int top = logFollow_ ? maxTop : std::min(logTop_, maxTop);
	gfx_.pushClip(inner);
	if (log_.empty())
		gfx_.text(L"Nothing yet.", Font::Mono, {inner.x, inner.y, inner.w, lh}, MUTED, Align::Left, false, false);
	for (int i = 0; i < logVisible_ && top + i < total; i++)
		gfx_.text(log_[top + i], Font::Mono, {inner.x, inner.y + i * lh, 4000, lh}, DIM, Align::Left, false, false);
	gfx_.popClip();
	if (total > logVisible_) {  // (where it is: a thumb on the right)
		float trackH = panel.h - 24, thumbH = std::max(30.0f, trackH * logVisible_ / total);
		float thumbY = panel.y + 12 + (trackH - thumbH) * (maxTop ? (float)top / maxTop : 1);
		gfx_.fillRound({panel.right() - 14, thumbY, 6, thumbH}, 3, PILL);
	}

	float y = panel.bottom() + 14;
	std::wstring status;
	if (screen_ == Screen::Building)
		status = fmt(L"%d%% \u00B7 ", (int)(shownPct_ * 100)) + timeLine();
	else if (screen_ == Screen::Done)
		status = L"Done in " + formatDuration(doneSeconds_);
	else if (screen_ == Screen::Failed)
		status = L"The build stopped.";
	else if (screen_ == Screen::Cancelled)
		status = L"Cancelled.";
	gfx_.text(status, Font::Body, {28, y, W_ / 2, 44}, DIM, Align::Left, true, false);
	const wchar_t* labels[] = {L"Hide log", L"Save log\u2026", L"Copy"};
	int ids[] = {ID_HIDELOG, ID_SAVELOG, ID_COPYLOG};
	float x = W_ - 28;
	for (int i = 0; i < 3; i++) {
		float w = 0;
		gfx_.measure(labels[i], Font::Button, 0, &w);
		x -= w + 44;
		pill({x, y, w + 44, 44}, labels[i], ids[i], i == 0 || !log_.empty(), PILL, TEXT);
		x -= 10;
	}
	footer(L"", false);
}

void App::draw()
{
	hits_.clear();
	gfx_.clear(BG);
	if (logOpen_) {
		drawLog();
		return;
	}
	float top = 64, bottom = H_ - 49;
	Column c[3];
	if (screen_ == Screen::Ready) {
		header(true);
		readyColumns(c);
		// (laid out once to know how tall it is, then drawn centered: the first pass is drawn over by the second)
		float colH = 0;
		for (int i = 0; i < 3; i++) {
			float h = 96 + 14 + 18 + 10 + (c[i].value.empty() ? 0 : gfx_.measure(c[i].value, Font::Value, COL_W) + 6) +
			          (c[i].sub.empty() ? 0 : gfx_.measure(c[i].sub, Font::Sub, COL_W)) +
			          (c[i].button.empty() ? 0 : 54);
			colH = std::max(colH, h);
		}
		// (a short window: the gap between them shrinks first)
		float optH = 150, gap = std::clamp(bottom - top - colH - optH - 24, 16.0f, 44.0f), total = colH + gap + optH;
		float y = top + std::max(12.0f, (bottom - top - total) / 2);
		float h = columns(y, c, false);
		options(y + h + gap);
		footer(L"Check tools", true);
		return;
	}

	header(false);
	buildColumns(c);
	float colH = 0;
	for (int i = 0; i < 3; i++)
		colH = std::max(colH, 96 + 14 + 18 + 10 + gfx_.measure(c[i].value, Font::Value, COL_W) + 6 +
		                          (c[i].sub.empty() ? 0 : gfx_.measure(c[i].sub, Font::Sub, COL_W)));

	if (screen_ == Screen::Building) {
		float total = colH + 36 + 24 + 14 + 44;
		float y = top + std::max(12.0f, (bottom - top - total) / 2);
		y += columns(y, c, true) + 36;
		gfx_.text(timeLine(), Font::Body, {0, y, W_, 24}, DIM, Align::Center, true, false);
		y += 24 + 14;
		float w1 = 0, w2 = 0;
		gfx_.measure(L"Show log", Font::Button, 0, &w1);
		gfx_.measure(L"Cancel", Font::Button, 0, &w2);
		float bw1 = w1 + 44, bw2 = w2 + 44, x = (W_ - bw1 - 10 - bw2) / 2;
		pill({x, y, bw1, 44}, L"Show log", ID_LOG, true, PILL, TEXT);
		pill({x + bw1 + 10, y, bw2, 44}, L"Cancel", ID_CANCEL, !cancelling_, CANCEL_BORDER, CANCEL_TEXT);
		footer(broughtSave_ ? L"Your PC save will be brought over" : L"", false);
		return;
	}

	// Done, stopped or cancelled: what happened, what's next
	std::wstring heading;
	std::vector<std::wstring> lines;
	std::wstring note;
	const wchar_t* b1 = L"Show log";
	const wchar_t* b2 = L"Back";
	int id1 = ID_LOG, id2 = ID_BACK;
	if (screen_ == Screen::Done) {
		heading = L"All done in " + formatDuration(doneSeconds_);
		lines.push_back(builtToFolder_ ? L"Copy the 3ds folder in " + builtRoot_ + L" to your SD card's root."
		                               : L"Put the SD card back in your 3DS.");
		lines.push_back(L"Install TMN3DS.cia with FBI. It's in the download, next to README.txt.");
		lines.push_back(L"Start TMN3DS from the HOME Menu.");
		if (broughtSave_)
			note = keptOldSave_ ? L"Your PC save is in as story.sav. The one that was there is kept as story.sav.bak."
			                    : L"Your PC save is in as story.sav.";
		b1 = L"Open the folder";
		b2 = L"Close";
		id1 = ID_OPEN;
		id2 = ID_CLOSE;
	} else if (screen_ == Screen::Failed) {
		heading = L"The build stopped";
		note = failMessage_;
	} else {
		heading = L"Cancelled";
		note = L"Nothing was finished. Build again whenever you like.";
	}
	const float blockW = 560;
	float linesH = 0;
	for (const std::wstring& l : lines)
		linesH += std::max(26.0f, gfx_.measure(l, Font::Body, blockW - 40)) + 10;
	float noteH = note.empty() ? 0 : gfx_.measure(note, Font::Body, blockW) + 14;
	// (the gaps: 32 under the columns, 14 under the heading, 18 over the buttons; shrunk in a short window)
	float fixed = colH + 32 + linesH + noteH + 44, gaps = 32 + 14 + 18;
	float squeeze = std::clamp((bottom - top - 24 - fixed) / gaps, 0.35f, 1.0f);
	float total = fixed + gaps * squeeze;
	float y = top + std::max(12.0f, (bottom - top - total) / 2);
	y += columns(y, c, false) + 32 * squeeze;
	gfx_.text(heading, Font::Heading, {0, y, W_, 32}, TEXT, Align::Center, true, false);
	y += 32 + 14 * squeeze;
	float bx = (W_ - blockW) / 2;
	for (size_t i = 0; i < lines.size(); i++) {
		gfx_.fillCircle(bx + 13, y + 13, 13, CIRCLE);
		gfx_.text(std::to_wstring(i + 1), Font::Footer, {bx, y, 26, 26}, TEXT, Align::Center, true, false);
		float h = gfx_.text(lines[i], Font::Body, {bx + 40, y + 2, blockW - 40, 60}, TEXT);
		y += std::max(26.0f, h) + 10;
	}
	if (!note.empty()) {
		y += 4;
		y += gfx_.text(note, Font::Body, {bx, y, blockW, 120}, screen_ == Screen::Failed ? ERROR_TEXT : MUTED,
		               lines.empty() ? Align::Center : Align::Left) + 10;
	}
	y += 18 * squeeze - 10;
	float w1 = 0, w2 = 0;
	gfx_.measure(b1, Font::Button, 0, &w1);
	gfx_.measure(b2, Font::Button, 0, &w2);
	float bw1 = w1 + 44, bw2 = w2 + 44, x = (W_ - bw1 - 10 - bw2) / 2;
	pill({x, y, bw1, 44}, b1, id1, true, PILL, TEXT);
	pill({x + bw1 + 10, y, bw2, 44}, b2, id2, true, screen_ == Screen::Done ? ACCENT : PILL,
	     screen_ == Screen::Done ? ACCENT_LIGHT : TEXT);
	footer(screen_ == Screen::Done ? L"" : L"", false);
}

// ---- --shot's made-up states and --autotest ----

void App::sample(const std::wstring& state)
{
	probe_ = Probe();
	probe_.finished = true;
	probe_.game = L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\TMNT";
	probe_.how = L"steam";
	probe_.parts = {{L"Base game", true}, {L"Usagi and Karai", true}, {L"Mondo and Mona", true}, {L"Survival", true}};
	probe_.save = L"GameSave.sav";
	probe_.saveLines = {L"Story     3 stages completed, Normal"};
	drives_ = {Drive{L"E:\\", L"NINTENDO 3DS", 29'100'000'000ULL, 3}};
	drive_ = 0;
	settings_ = Settings();
	settings_.workDir = exeDir();
	builtRoot_ = L"E:\\";
	builtName_ = L"E:  NINTENDO 3DS";
	if (state == L"probing") {
		probe_ = Probe();
		probing_ = true;
		spin_ = 40;
	} else if (state == L"nogame") {
		probe_.game.clear();
		probe_.parts.clear();
		probe_.save.clear();
		probe_.saveLines.clear();
		drives_.clear();
		drive_ = -1;
	} else if (state == L"building" || state == L"log") {
		screen_ = Screen::Building;
		step_ = 1;
		stepFrac_ = 0.56;
		shownPct_ = 0.30 + 0.50 * 0.56;
		jobsDone_ = 74;
		jobsTotal_ = 131;
		stepSeconds_[0] = 252;
		stepJobs_[0] = 78;
		buildStart_ = GetTickCount64() - 408'000;
		eta_ = 540;
		broughtSave_ = true;
		if (state == L"log") {
			logOpen_ = true;
			for (const wchar_t* l : {L"DLC Dimension Shellshock (Usagi, Karai): found",
			                         L"DLC Radical Reptiles (Mondo, Mona): found", L"(8 jobs at once exporting, 16 packing)",
			                         L"==== Export the game's data", L"DLC Dimension Shellshock (Survival): found",
			                         L"==== Export the game's data: 252 s",
			                         L"==== Pack the animations, stages, sounds and menus",
			                         L"[anims 7/48] anim/Players/Raphael/Raphael.anm: 1062 frames, 9 sheets",
			                         L"[stages 40/48] done", L"[sounds Stage_05] 212 sounds"})
				log_.push_back(l);
		}
	} else if (state == L"done") {
		screen_ = Screen::Done;
		step_ = 3;
		stepSeconds_[0] = 252;
		stepSeconds_[1] = 430;
		stepSeconds_[2] = 189;
		stepJobs_[0] = 78;
		stepJobs_[1] = 131;
		stepJobs_[2] = 37;
		doneSeconds_ = 871;
		broughtSave_ = keptOldSave_ = true;
	} else if (state == L"failed") {
		screen_ = Screen::Failed;
		step_ = 1;
		stepSeconds_[0] = 252;
		stepJobs_[0] = 78;
		failMessage_ = L"1 job(s) failed: sounds Stage_05 failed (exit 1): ffmpeg: Invalid data found when processing input";
	}
}

void App::autotest(const std::wstring& root, const std::wstring& prefix)
{
	auto_ = true;
	autoPrefix_ = prefix;
	settings_ = Settings();
	settings_.targetFolder = root;
	settings_.workDir = root + L"_work";
	settings_.bringSave = false;
	settings_.keepWork = true;  // (its size afterwards: what a build needs)
	W_ = 960;
	H_ = 680;
	startProbe();
}
