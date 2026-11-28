// Windows bits: paths, the SD cards plugged in, folder and file pickers, the settings file
#pragma once
#include <windows.h>
#include <string>
#include <vector>

std::wstring widen(const std::string& s);   // UTF-8 to UTF-16
std::string narrow(const std::wstring& s);  // UTF-16 to UTF-8

std::wstring exeDir();
std::wstring joinPath(const std::wstring& a, const std::wstring& b);
std::wstring parentDir(const std::wstring& path);
std::wstring baseName(const std::wstring& path);
bool dirExists(const std::wstring& path);
bool fileExists(const std::wstring& path);
std::wstring knownFolder(const GUID& id);  // FOLDERID_*
// One command-line argument, quoted the way CommandLineToArgvW and the C runtime read it back
std::wstring quoteArg(const std::wstring& arg);

// Free bytes on the drive holding path (its nearest existing folder); 0 if unknown
ULONGLONG freeBytes(const std::wstring& path);
std::wstring formatBytes(ULONGLONG bytes);  // "29.1 GB", "650 MB"
std::wstring formatDuration(int seconds);   // "4:12", "1:02:03"

// A removable drive with a card in it
struct Drive {
	std::wstring root;   // "E:\"
	std::wstring label;  // its volume label, or "Removable disk"
	ULONGLONG free = 0;
	int score = 0;  // 3: a 3DS's card (its "Nintendo 3DS" folder), 2: a homebrew one (3ds or luma), 1: any
};
std::vector<Drive> listDrives();
std::wstring driveName(const Drive& d);  // "E:  NINTENDO 3DS"

bool pickFolder(HWND owner, const wchar_t* title, std::wstring& path);
bool pickSaveFile(HWND owner, const wchar_t* title, const wchar_t* defaultName, std::wstring& path);
bool pickPcSave(HWND owner, std::wstring& path);  // a Shredder's Revenge save (*.sav) to open
void openInExplorer(const std::wstring& path);

// %APPDATA%\TMN3DS Data Builder\settings.ini
struct Settings {
	std::wstring gameDir;       // a game folder the player picked ("": found through Steam)
	std::wstring targetFolder;  // a folder picked instead of an SD card ("": the card)
	std::wstring workDir;       // "": the default (defaultWorkDir)
	std::wstring saveFile;      // a PC save the player picked ("": the newest found through Steam)
	bool keepWork = false;
	bool bringSave = true;
	void load();
	void save() const;
};
std::wstring defaultWorkDir();  // %LOCALAPPDATA%\TMN3DS Data Builder\work
