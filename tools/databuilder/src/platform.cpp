#include "platform.h"

#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <cmath>
#include <cwchar>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")

std::wstring widen(const std::string& s)
{
	if (s.empty())
		return {};
	int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
	std::wstring w(n, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
	return w;
}

std::string narrow(const std::wstring& s)
{
	if (s.empty())
		return {};
	int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
	std::string a(n, '\0');
	WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), a.data(), n, nullptr, nullptr);
	return a;
}

std::wstring exeDir()
{
	wchar_t buf[MAX_PATH * 4];
	DWORD n = GetModuleFileNameW(nullptr, buf, (DWORD)(sizeof buf / sizeof buf[0]));
	return parentDir(std::wstring(buf, n));
}

std::wstring joinPath(const std::wstring& a, const std::wstring& b)
{
	if (a.empty())
		return b;
	if (a.back() == L'\\' || a.back() == L'/')
		return a + b;
	return a + L"\\" + b;
}

std::wstring parentDir(const std::wstring& path)
{
	size_t i = path.find_last_of(L"\\/");
	if (i == std::wstring::npos)
		return L"";
	if (i == 2 && path[1] == L':')  // ("E:\x" -> "E:\")
		return path.substr(0, 3);
	return path.substr(0, i);
}

std::wstring baseName(const std::wstring& path)
{
	std::wstring p = path;
	while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/'))
		p.pop_back();
	size_t i = p.find_last_of(L"\\/");
	return i == std::wstring::npos ? p : p.substr(i + 1);
}

bool dirExists(const std::wstring& path)
{
	DWORD a = GetFileAttributesW(path.c_str());
	return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

bool fileExists(const std::wstring& path)
{
	DWORD a = GetFileAttributesW(path.c_str());
	return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring knownFolder(const GUID& id)
{
	PWSTR p = nullptr;
	std::wstring s;
	if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)))
		s = p;
	CoTaskMemFree(p);
	return s;
}

std::wstring quoteArg(const std::wstring& arg)
{
	if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos)
		return arg;
	std::wstring q = L"\"";
	for (size_t i = 0;; i++) {
		size_t slashes = 0;
		while (i < arg.size() && arg[i] == L'\\') {
			i++;
			slashes++;
		}
		if (i == arg.size()) {  // (backslashes before the closing quote: doubled)
			q.append(slashes * 2, L'\\');
			break;
		}
		if (arg[i] == L'"') {
			q.append(slashes * 2 + 1, L'\\');
			q.push_back(L'"');
		} else {
			q.append(slashes, L'\\');
			q.push_back(arg[i]);
		}
	}
	q.push_back(L'"');
	return q;
}

ULONGLONG freeBytes(const std::wstring& path)
{
	std::wstring p = path;
	while (!p.empty() && !dirExists(p)) {
		std::wstring up = parentDir(p);
		if (up == p)
			break;
		p = up;
	}
	ULARGE_INTEGER avail;
	if (p.empty() || !GetDiskFreeSpaceExW(p.c_str(), &avail, nullptr, nullptr))
		return 0;
	return avail.QuadPart;
}

std::wstring formatBytes(ULONGLONG bytes)
{
	wchar_t buf[64];
	double gb = bytes / 1e9;
	if (gb >= 10 || (gb >= 1 && std::fabs(gb - std::round(gb)) < 0.05))
		swprintf(buf, 64, L"%.0f GB", gb);
	else if (gb >= 1)
		swprintf(buf, 64, L"%.1f GB", gb);
	else
		swprintf(buf, 64, L"%.0f MB", bytes / 1e6);
	return buf;
}

std::wstring formatDuration(int s)
{
	wchar_t buf[32];
	if (s >= 3600)
		swprintf(buf, 32, L"%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
	else
		swprintf(buf, 32, L"%d:%02d", s / 60, s % 60);
	return buf;
}

std::vector<Drive> listDrives()
{
	std::vector<Drive> drives;
	wchar_t roots[512];
	DWORD n = GetLogicalDriveStringsW(512, roots);
	UINT oldMode = SetErrorMode(SEM_FAILCRITICALERRORS);  // (an empty card reader: no "insert a disk" box)
	for (const wchar_t* r = roots; n && *r; r += wcslen(r) + 1) {
		if (GetDriveTypeW(r) != DRIVE_REMOVABLE)
			continue;
		wchar_t label[MAX_PATH + 1] = L"";
		if (!GetVolumeInformationW(r, label, MAX_PATH + 1, nullptr, nullptr, nullptr, nullptr, 0))
			continue;  // (no card in it)
		Drive d;
		d.root = r;
		d.label = label[0] ? label : L"Removable disk";
		d.free = freeBytes(d.root);
		d.score = dirExists(d.root + L"Nintendo 3DS")                                    ? 3
		          : dirExists(d.root + L"3ds") || dirExists(d.root + L"luma")             ? 2
		                                                                                   : 1;
		drives.push_back(d);
	}
	SetErrorMode(oldMode);
	return drives;
}

std::wstring driveName(const Drive& d) { return d.root.substr(0, 2) + L"  " + d.label; }

static bool pickWith(HWND owner, const CLSID& clsid, const wchar_t* title, std::wstring& path, bool folder,
                     const wchar_t* defaultName, bool pcSave = false)
{
	IFileDialog* dlg = nullptr;
	if (FAILED(CoCreateInstance(clsid, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))))
		return false;
	DWORD opts = 0;
	dlg->GetOptions(&opts);
	dlg->SetOptions(opts | FOS_FORCEFILESYSTEM | (folder ? FOS_PICKFOLDERS : FOS_OVERWRITEPROMPT));
	dlg->SetTitle(title);
	if (defaultName) {
		dlg->SetFileName(defaultName);
		COMDLG_FILTERSPEC spec[] = {{L"Text files", L"*.txt"}, {L"All files", L"*.*"}};
		dlg->SetFileTypes(2, spec);
		dlg->SetDefaultExtension(L"txt");
	}
	if (pcSave) {
		COMDLG_FILTERSPEC spec[] = {{L"Shredder's Revenge save", L"*.sav"}, {L"All files", L"*.*"}};
		dlg->SetFileTypes(2, spec);
	}
	if (!path.empty()) {
		IShellItem* start = nullptr;
		std::wstring p = folder ? path : parentDir(path);
		while (!p.empty() && !dirExists(p) && parentDir(p) != p)
			p = parentDir(p);
		if (!p.empty() && SUCCEEDED(SHCreateItemFromParsingName(p.c_str(), nullptr, IID_PPV_ARGS(&start)))) {
			dlg->SetFolder(start);
			start->Release();
		}
	}
	bool ok = false;
	if (SUCCEEDED(dlg->Show(owner))) {
		IShellItem* item = nullptr;
		if (SUCCEEDED(dlg->GetResult(&item))) {
			PWSTR p = nullptr;
			if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &p))) {
				path = p;
				ok = true;
				CoTaskMemFree(p);
			}
			item->Release();
		}
	}
	dlg->Release();
	return ok;
}

bool pickFolder(HWND owner, const wchar_t* title, std::wstring& path)
{
	return pickWith(owner, CLSID_FileOpenDialog, title, path, true, nullptr);
}

bool pickSaveFile(HWND owner, const wchar_t* title, const wchar_t* defaultName, std::wstring& path)
{
	return pickWith(owner, CLSID_FileSaveDialog, title, path, false, defaultName);
}

bool pickPcSave(HWND owner, std::wstring& path)
{
	return pickWith(owner, CLSID_FileOpenDialog, L"Which PC save should come over?", path, false, nullptr, true);
}

void openInExplorer(const std::wstring& path) { ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }

static std::wstring settingsPath()
{
	std::wstring dir = joinPath(knownFolder(FOLDERID_RoamingAppData), L"TMN3DS Data Builder");
	CreateDirectoryW(dir.c_str(), nullptr);
	return joinPath(dir, L"settings.ini");
}

static std::wstring readIni(const std::wstring& file, const wchar_t* key)
{
	wchar_t buf[2048] = L"";
	GetPrivateProfileStringW(L"builder", key, L"", buf, 2048, file.c_str());
	return buf;
}

void Settings::load()
{
	std::wstring f = settingsPath();
	gameDir = readIni(f, L"gameDir");
	targetFolder = readIni(f, L"targetFolder");
	workDir = readIni(f, L"workDir");
	saveFile = readIni(f, L"saveFile");
	keepWork = readIni(f, L"keepWork") == L"1";
	bringSave = readIni(f, L"bringSave") != L"0";
}

void Settings::save() const
{
	std::wstring f = settingsPath();
	WritePrivateProfileStringW(L"builder", L"gameDir", gameDir.c_str(), f.c_str());
	WritePrivateProfileStringW(L"builder", L"targetFolder", targetFolder.c_str(), f.c_str());
	WritePrivateProfileStringW(L"builder", L"workDir", workDir.c_str(), f.c_str());
	WritePrivateProfileStringW(L"builder", L"saveFile", saveFile.c_str(), f.c_str());
	WritePrivateProfileStringW(L"builder", L"keepWork", keepWork ? L"1" : L"0", f.c_str());
	WritePrivateProfileStringW(L"builder", L"bringSave", bringSave ? L"1" : L"0", f.c_str());
}

std::wstring defaultWorkDir()
{
	return joinPath(joinPath(knownFolder(FOLDERID_LocalAppData), L"TMN3DS Data Builder"), L"work");
}
