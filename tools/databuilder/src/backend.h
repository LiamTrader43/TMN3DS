// The backend (tools/builder_cli.py, frozen in a release as builder\builder.exe beside this app): one run of it, its
// output read on a thread of its own, line by line, each batch of lines announced to the window with a message.
// The run and every process it starts are in a job object: closing the app stops them all.
#pragma once
#include <windows.h>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class Backend {
public:
	~Backend();
	// Starts `builder_cli <args>`; msg (wParam = tag) is posted to hwnd when lines come in and when it ends
	bool start(HWND hwnd, UINT msg, WPARAM tag, const std::vector<std::wstring>& args, std::wstring* error);
	std::vector<std::wstring> take();  // the lines so far (each a line of tab-separated fields)
	bool running() const { return process_ != nullptr && !ended_; }
	bool ended() const { return ended_; }
	DWORD exitCode() const { return exitCode_; }
	void send(const std::string& line);  // a line on its input ("cancel")
	void kill();                         // every process of the run, at once
	void close();                        // forgets an ended run

	// How the backend is started: builder\builder.exe beside this app; TMN3DS_BUILDER (an .exe, or a .py run with
	// py); or tools\builder_cli.py in a repo above this app (a developer's build), run with py
	static bool command(std::wstring& exe, std::vector<std::wstring>& prefix);

private:
	void reader();

	HANDLE process_ = nullptr, job_ = nullptr, out_ = nullptr, in_ = nullptr;
	std::thread thread_;
	std::mutex lock_;
	std::vector<std::wstring> lines_;
	std::string partial_;
	HWND hwnd_ = nullptr;
	UINT msg_ = 0;
	WPARAM tag_ = 0;
	volatile bool ended_ = false;
	DWORD exitCode_ = 0;
};
