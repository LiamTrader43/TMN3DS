#include "backend.h"

#include "platform.h"

Backend::~Backend()
{
	kill();
	close();
}

bool Backend::command(std::wstring& exe, std::vector<std::wstring>& prefix)
{
	prefix.clear();
	std::wstring bundled = joinPath(joinPath(exeDir(), L"builder"), L"builder.exe");
	if (fileExists(bundled)) {
		exe = bundled;
		return true;
	}
	wchar_t env[MAX_PATH * 2] = L"";
	std::wstring script;
	if (GetEnvironmentVariableW(L"TMN3DS_BUILDER", env, MAX_PATH * 2)) {
		std::wstring p = env;
		if (p.size() > 4 && _wcsicmp(p.c_str() + p.size() - 4, L".exe") == 0) {
			exe = p;
			return fileExists(p);
		}
		script = p;
	}
	for (std::wstring d = exeDir(); script.empty() && !d.empty(); d = parentDir(d)) {
		std::wstring s = joinPath(joinPath(d, L"tools"), L"builder_cli.py");
		if (fileExists(s))
			script = s;
		if (parentDir(d) == d)
			break;
	}
	if (script.empty())
		return false;
	wchar_t py[MAX_PATH];
	if (!SearchPathW(nullptr, L"py.exe", nullptr, MAX_PATH, py, nullptr))
		return false;
	exe = py;
	prefix = {L"-3", L"-X", L"utf8", script};
	return true;
}

bool Backend::start(HWND hwnd, UINT msg, WPARAM tag, const std::vector<std::wstring>& args, std::wstring* error)
{
	close();
	std::wstring exe;
	std::vector<std::wstring> all;
	if (!command(exe, all)) {
		if (error)
			*error = L"The builder's backend is missing (builder\\builder.exe beside this app).";
		return false;
	}
	all.insert(all.end(), args.begin(), args.end());
	std::wstring cmd = quoteArg(exe);
	for (const std::wstring& a : all)
		cmd += L" " + quoteArg(a);

	SECURITY_ATTRIBUTES sa = {sizeof sa, nullptr, TRUE};
	HANDLE outRead = nullptr, outWrite = nullptr, inRead = nullptr, inWrite = nullptr;
	if (!CreatePipe(&outRead, &outWrite, &sa, 0) || !CreatePipe(&inRead, &inWrite, &sa, 0)) {
		if (error)
			*error = L"Couldn't start the backend (pipes).";
		return false;
	}
	SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);
	SetHandleInformation(inWrite, HANDLE_FLAG_INHERIT, 0);

	job_ = CreateJobObjectW(nullptr, nullptr);
	JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
	limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
	SetInformationJobObject(job_, JobObjectExtendedLimitInformation, &limits, sizeof limits);

	STARTUPINFOW si = {sizeof si};
	si.dwFlags = STARTF_USESTDHANDLES;
	si.hStdInput = inRead;
	si.hStdOutput = outWrite;
	si.hStdError = outWrite;
	PROCESS_INFORMATION pi = {};
	// (PYTHONUTF8: its output and its jobs' in UTF-8; no window: its jobs' consoles hidden too)
	SetEnvironmentVariableW(L"PYTHONUTF8", L"1");
	SetEnvironmentVariableW(L"PYTHONIOENCODING", L"utf-8");
	std::vector<wchar_t> line(cmd.begin(), cmd.end());
	line.push_back(0);
	BOOL ok = CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED,
	                         nullptr, nullptr, &si, &pi);
	CloseHandle(outWrite);
	CloseHandle(inRead);
	if (!ok) {
		CloseHandle(outRead);
		CloseHandle(inWrite);
		CloseHandle(job_);
		job_ = nullptr;
		if (error)
			*error = L"Couldn't start the backend: " + exe;
		return false;
	}
	AssignProcessToJobObject(job_, pi.hProcess);
	ResumeThread(pi.hThread);
	CloseHandle(pi.hThread);
	process_ = pi.hProcess;
	out_ = outRead;
	in_ = inWrite;
	hwnd_ = hwnd;
	msg_ = msg;
	tag_ = tag;
	ended_ = false;
	exitCode_ = 0;
	partial_.clear();
	lines_.clear();
	thread_ = std::thread(&Backend::reader, this);
	return true;
}

void Backend::reader()
{
	char buf[8192];
	DWORD n = 0;
	while (ReadFile(out_, buf, sizeof buf, &n, nullptr) && n) {
		std::vector<std::wstring> got;
		partial_.append(buf, n);
		size_t start = 0, nl;
		while ((nl = partial_.find('\n', start)) != std::string::npos) {
			std::string l = partial_.substr(start, nl - start);
			if (!l.empty() && l.back() == '\r')
				l.pop_back();
			got.push_back(widen(l));
			start = nl + 1;
		}
		partial_.erase(0, start);
		if (!got.empty()) {
			std::lock_guard<std::mutex> g(lock_);
			lines_.insert(lines_.end(), got.begin(), got.end());
			PostMessageW(hwnd_, msg_, tag_, 0);
		}
	}
	WaitForSingleObject(process_, INFINITE);
	DWORD code = 0;
	GetExitCodeProcess(process_, &code);
	{
		std::lock_guard<std::mutex> g(lock_);
		if (!partial_.empty())
			lines_.push_back(widen(partial_));
		exitCode_ = code;
		ended_ = true;
	}
	PostMessageW(hwnd_, msg_, tag_, 1);
}

std::vector<std::wstring> Backend::take()
{
	std::lock_guard<std::mutex> g(lock_);
	std::vector<std::wstring> l;
	l.swap(lines_);
	return l;
}

void Backend::send(const std::string& line)
{
	if (!in_)
		return;
	std::string l = line + "\n";
	DWORD n = 0;
	WriteFile(in_, l.data(), (DWORD)l.size(), &n, nullptr);
}

void Backend::kill()
{
	if (job_ && process_ && !ended_)
		TerminateJobObject(job_, 1);
}

void Backend::close()
{
	if (thread_.joinable())
		thread_.join();
	for (HANDLE* h : {&process_, &job_, &out_, &in_})
		if (*h) {
			CloseHandle(*h);
			*h = nullptr;
		}
}
