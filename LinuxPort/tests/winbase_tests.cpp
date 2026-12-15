// Tests for CryCommon/WinBase.h as implemented in LinuxPort/src/winbase_posix.cpp.
#define NOT_USE_CRY_MEMORY_MANAGER
#include <platform.h>
#include "check.hpp"

#include <atomic>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

static fs::path make_temp_dir() {
	std::string tmpl = (fs::temp_directory_path() / "fc-winbase-XXXXXX").string();
	if (!::mkdtemp(&tmpl[0])) throw std::runtime_error("mkdtemp failed");
	return tmpl;
}
static void write_file(const fs::path& p, const std::string& s) { std::ofstream(p, std::ios::binary) << s; }

// --- threads and events
static std::atomic<int> g_counter{0};
static DWORD worker(LPVOID arg) {
	EVENT_HANDLE go = *static_cast<EVENT_HANDLE*>(arg);
	WaitForSingleObject(go, INFINITE);
	++g_counter;
	return 7;
}

static CRITICAL_SECTION g_cs;
static long g_shared = 0;
static DWORD hammer(LPVOID) {
	for (int i = 0; i < 100000; ++i) {
		EnterCriticalSection(&g_cs);
		EnterCriticalSection(&g_cs);   // recursive, as on Windows
		++g_shared;
		LeaveCriticalSection(&g_cs);
		LeaveCriticalSection(&g_cs);
	}
	return 0;
}

static volatile int g_atomicCounter = 0;
static DWORD interlocked(LPVOID) {
	for (int i = 0; i < 100000; ++i) InterlockedIncrement(&g_atomicCounter);
	return 0;
}

// --- overlapped IO completion routine
struct ReadResult { DWORD err = 99, bytes = 0; bool called = false; };
static void on_read(DWORD err, DWORD bytes, OVERLAPPED* ov) {
	ReadResult* r = static_cast<ReadResult*>(ov->pCaller);
	r->err = err; r->bytes = bytes; r->called = true;
}

int main() {
	const fs::path tmp = make_temp_dir();

	// Time
	DWORD a = GetTickCount();
	Sleep(20);
	DWORD b = GetTickCount();
	CHECK(b - a >= 15 && b - a < 2000);
	LARGE_INTEGER f, c0, c1;
	CHECK(QueryPerformanceFrequency(&f) && f.QuadPart == 1000000000ll);
	CHECK(QueryPerformanceCounter(&c0));
	CHECK(QueryPerformanceCounter(&c1));
	CHECK(c1.QuadPart >= c0.QuadPart);
	SYSTEMTIME st = {};
	st.wYear = 1970; st.wMonth = 1; st.wDay = 1;
	FILETIME ft;
	CHECK(SystemTimeToFileTime(&st, &ft));
	CHECK(ft.dwHighDateTime == 0x019DB1DEu && ft.dwLowDateTime == 0xD53E8000u);   // 116444736000000000
	SYSTEMTIME back;
	CHECK(FileTimeToSystemTime(&ft, &back));
	CHECK(back.wYear == 1970 && back.wMonth == 1 && back.wDay == 1 && back.wHour == 0);
	st.wSecond = 1;
	FILETIME later;
	CHECK(SystemTimeToFileTime(&st, &later));
	CHECK(CompareFileTime(&ft, &later) == -1);
	CHECK(CompareFileTime(&later, &ft) == 1);
	CHECK(CompareFileTime(&ft, &ft) == 0);

	// Events: auto-reset releases exactly one wait, manual stays signalled.
	EVENT_HANDLE autoEv = CreateEvent(NULL, FALSE, FALSE, NULL);
	EVENT_HANDLE manualEv = CreateEvent(NULL, TRUE, FALSE, NULL);
	CHECK(static_cast<bool>(autoEv));
	CHECK(WaitForSingleObject(autoEv, 0) == WAIT_TIMEOUT);
	SetEvent(autoEv);
	CHECK(WaitForSingleObject(autoEv, 0) == WAIT_OBJECT_0);
	CHECK(WaitForSingleObject(autoEv, 0) == WAIT_TIMEOUT);
	SetEvent(manualEv);
	CHECK(WaitForSingleObject(manualEv, 0) == WAIT_OBJECT_0);
	CHECK(WaitForSingleObject(manualEv, 0) == WAIT_OBJECT_0);
	ResetEvent(manualEv);
	CHECK(WaitForSingleObject(manualEv, 10) == WAIT_TIMEOUT);

	// Threads: start, wait, exit code; handle semantics used by the stream engine.
	EVENT_HANDLE go = CreateEvent(NULL, TRUE, FALSE, NULL);
	DWORD tid = 0;
	THREAD_HANDLE th = CreateThread(NULL, 0x8000, worker, &go, 0, &tid);
	CHECK(static_cast<bool>(th));
	CHECK(tid != 0 && tid != GetCurrentThreadId());
	CHECK(WaitForSingleObject(th, 20) == WAIT_TIMEOUT);
	SetEvent(go);
	CHECK(WaitForSingleObject(th, 5000) == WAIT_OBJECT_0);
	DWORD code = 0;
	CHECK(GetExitCodeThread(th, &code) && code == 7);
	CHECK(g_counter == 1);
	CHECK(CloseHandle(th));
	THREAD_HANDLE none(INVALID_HANDLE_VALUE);
	CHECK(!none);
	THREAD_HANDLE none2 = NULL;
	CHECK(!none2);

	// Suspended thread runs only after ResumeThread.
	g_counter = 0;
	SetEvent(go);
	th = CreateThread(NULL, 0, worker, &go, CREATE_SUSPENDED, NULL);
	Sleep(20);
	CHECK(g_counter == 0);
	ResumeThread(th);
	CHECK(WaitForSingleObject(th, 5000) == WAIT_OBJECT_0);
	CHECK(g_counter == 1);
	CloseHandle(th);

	// Critical sections exclude, and are recursive.
	InitializeCriticalSection(&g_cs);
	std::vector<THREAD_HANDLE> ths;
	for (int i = 0; i < 4; ++i) ths.push_back(CreateThread(NULL, 0, hammer, NULL, 0, NULL));
	for (auto& t : ths) { WaitForSingleObject(t, INFINITE); CloseHandle(t); }
	CHECK(g_shared == 400000);
	DeleteCriticalSection(&g_cs);

	// InterlockedIncrement is atomic across threads (it was not before the fix).
	ths.clear();
	for (int i = 0; i < 4; ++i) ths.push_back(CreateThread(NULL, 0, interlocked, NULL, 0, NULL));
	for (auto& t : ths) { WaitForSingleObject(t, INFINITE); CloseHandle(t); }
	CHECK(g_atomicCounter == 400000);
	volatile long v = 5;
	CHECK(InterlockedCompareExchange(&v, 9, 5) == 5 && v == 9);
	CHECK(InterlockedCompareExchange(&v, 1, 5) == 9 && v == 9);
	CHECK(InterlockedExchange(&v, 3) == 9 && v == 3);

	// min/max no longer return references to temporaries.
	CHECK(max(2.5f, 3) == 3.0f);
	CHECK(min(7, 2.9) == 2);

	// Files: case-insensitive CreateFile, ReadFile, SetFilePointer, sizes.
	fs::create_directories(tmp / "Data" / "Sub");
	write_file(tmp / "Data" / "Sub" / "File.BIN", "0123456789abcdef");
	std::string winPath = tmp.string() + "\\DATA\\sub\\file.bin";
	HANDLE h = CreateFile(winPath.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
	CHECK(h != INVALID_HANDLE_VALUE);
	CHECK(GetFileSize(h, NULL) == 16);
	char buf[32] = {};
	DWORD got = 0;
	CHECK(SetFilePointer(h, 4, NULL, FILE_BEGIN) == 4);
	CHECK(ReadFile(h, buf, 4, &got, NULL) && got == 4 && std::string(buf, 4) == "4567");
	CHECK(ReadFile(h, buf, 32, &got, NULL) && got == 8);   // short read at end of file

	// Overlapped read: completion runs only at an alertable wait on this thread.
	ReadResult rr;
	OVERLAPPED ov;
	memset(&ov, 0, sizeof(ov));
	ov.Offset = 10;
	ov.pCaller = &rr;
	memset(buf, 0, sizeof(buf));
	CHECK(ReadFileEx(h, buf, 6, &ov, on_read));
	CHECK(!rr.called);
	DWORD n = 0;
	CHECK(GetOverlappedResult(h, &ov, &n, FALSE) && n == 6);
	EVENT_HANDLE dummy = CreateEvent(NULL, FALSE, FALSE, NULL);
	CHECK(WaitForSingleObjectEx(dummy, 0, TRUE) == WAIT_IO_COMPLETION);
	CHECK(rr.called && rr.err == 0 && rr.bytes == 6 && std::string(buf, 6) == "abcdef");
	CHECK(WaitForSingleObjectEx(dummy, 0, TRUE) == WAIT_TIMEOUT);   // queue drained
	rr = ReadResult();
	ov.Offset = 2;
	CHECK(ReadFileEx(h, buf, 2, &ov, on_read));
	CHECK(SleepEx(0, TRUE) == WAIT_IO_COMPLETION && rr.called && std::string(buf, 2) == "23");
	ov.Offset = 100;   // past the end
	CHECK(!ReadFileEx(h, buf, 2, &ov, on_read) && GetLastError() == ERROR_HANDLE_EOF);
	FILETIME wt;
	CHECK(GetFileTime(h, NULL, NULL, &wt));
	CHECK(CloseHandle(h));
	CHECK(CreateFile((tmp / "missing").c_str(), GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL) == INVALID_HANDLE_VALUE);
	CHECK(GetLastError() == ERROR_FILE_NOT_FOUND);

	// Writing a new file keeps the existing directory's real case.
	std::string newFile = tmp.string() + "/data/SUB/new.txt";
	h = CreateFile(newFile.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
	CHECK(h != INVALID_HANDLE_VALUE);
	DWORD put = 0;
	CHECK(WriteFile(h, "hello", 5, &put, NULL) && put == 5);
	CloseHandle(h);
	CHECK(fs::exists(tmp / "Data" / "Sub" / "new.txt"));

	// GetFileAttributes, fopen_nocase
	CHECK(GetFileAttributes((tmp.string() + "/DATA").c_str()) & FILE_ATTRIBUTE_DIRECTORY);
	CHECK(GetFileAttributes((tmp.string() + "/nothing").c_str()) == INVALID_FILE_ATTRIBUTES);
	FILE* fp = fopen_nocase((tmp.string() + "\\data\\sub\\FILE.bin").c_str(), "rb");
	CHECK(fp != NULL);
	if (fp) fclose(fp);

	// _findfirst / _findnext with Windows wildcards and case-insensitive dirs
	write_file(tmp / "Data" / "Sub" / "b.TXT", "b");
	_finddata_t fd;
	intptr_t fh = _findfirst((tmp.string() + "\\data\\sub\\*.txt").c_str(), &fd);
	CHECK(fh != -1);
	int count = 0;
	if (fh != -1) {
		do { ++count; } while (_findnext(fh, &fd) == 0);
		_findclose(fh);
	}
	CHECK(count == 2);   // new.txt and b.TXT
	__finddata64_t fd64;
	fh = _findfirst64((tmp.string() + "/Data/Sub/*.*").c_str(), &fd64);
	CHECK(fh != -1 && std::string(fd64.name) == ".");   // Windows order: ".", "..", then the rest
	int all = 0;
	if (fh != -1) { do { ++all; } while (_findnext64(fh, &fd64) == 0); _findclose(fh); }
	CHECK(all == 5);
	CHECK(_findfirst((tmp.string() + "/Data/*.none").c_str(), &fd) == -1);

	// Struct layouts that are written to disk
	CHECK(sizeof(BITMAPFILEHEADER) == 14);
	CHECK(sizeof(BITMAPINFOHEADER) == 40);
	CHECK(sizeof(DWORD) == 4 && sizeof(WORD) == 2 && sizeof(LONG) == 4);

	// String and path helpers
	char s[] = "MiXeD";
	CHECK(std::string(_strlwr(s)) == "mixed");
	char num[40];
	CHECK(std::string(_itoa(-42, num, 10)) == "-42");
	CHECK(std::string(_itoa(255, num, 16)) == "ff");
	CHECK(std::string(_itoa(-1, num, 16)) == "ffffffff");
	CHECK(comparePathNames("C:\\Game\\Levels", "c:/game/LEVELS", 14) == 0);
	CHECK(comparePathNames("abc", "abd", 3) != 0);
	char dbl[] = "a//b\\\\c///d";
	replaceDoublePathFilename(dbl);
	CHECK(std::string(dbl) == "a/b\\c/d");
	char drive[8], dir[256], fname[256], ext[256];
	_splitpath("Levels\\Pier\\objects.cgf", drive, dir, fname, ext);
	CHECK(std::string(drive).empty() && std::string(dir) == "Levels\\Pier\\" && std::string(fname) == "objects" && std::string(ext) == ".cgf");
	char made[256];
	_makepath(made, NULL, "Levels/Pier", "objects", "cgf");
	CHECK(std::string(made) == "Levels/Pier/objects.cgf");
	char full[512];
	CHECK(_fullpath(full, "/a/b/../c/./d", sizeof(full)) && std::string(full) == "/a/c/d");
	CHECK(_memicmp("ABC", "abc", 3) == 0);
	CHECK(compareTextFileStrings("Weapon\r\n", "WEAPON") == 0);
	CHECK(compareTextFileStrings("Weapon", "Weapons") < 0);
	char line[] = "mod\r\n";
	RemoveCRLF(line);
	CHECK(std::string(line) == "mod");
	string sline("x\n");
	RemoveCRLF(sline);
	CHECK(sline == "x");
	CHECK(Int32x32To64(100000, 100000) == 10000000000ll);
	MEMORYSTATUS ms;
	GlobalMemoryStatus(&ms);
	CHECK(ms.dwTotalPhys > 0 && ms.dwAvailPhys <= ms.dwTotalPhys && ms.dwMemoryLoad <= 100);
	char user[256];
	DWORD userLen = sizeof(user);
	CHECK(GetUserName(user, &userLen) && userLen == strlen(user) + 1);
	CHECK(CreateDirectory((tmp.string() + "/EmptyDir").c_str(), NULL));
	CHECK(RemoveDirectory((tmp.string() + "/emptydir").c_str()));
	CHECK(MakeSureDirectoryPathExists((tmp.string() + "/data\\Saves/profile1\\checkpoint.sav").c_str()));
	CHECK(fs::is_directory(tmp / "Data" / "Saves" / "profile1"));
	CHECK(!fs::exists(tmp / "data"));   // reused the existing "Data", did not create "data"
	string adapted("a\\b\\C.txt");
	adaptFilenameToLinux(adapted);
	CHECK(adapted == "a/b/C.txt");
	string realName = (tmp.string() + "/data/sub/file.bin").c_str();
	CHECK(getFilenameNoCase(NULL, realName));
	CHECK(realName == (tmp / "Data" / "Sub" / "File.BIN").string().c_str());

	// LoadLibrary: "Name.dll" finds "name.so" next to the executable.
	HMODULE lib = LoadLibrary(PROBE_DLL_NAME);
	CHECK(lib != NULL);
	if (lib) {
		CHECK(GetProcAddress(lib, "fc_probe_value") != NULL);
		char modName[512];
		CHECK(GetModuleFileName(lib, modName, sizeof(modName)) > 0);
		FreeLibrary(lib);
	}
	CHECK(LoadLibrary("NoSuchModule.dll") == NULL);

	CloseHandle(autoEv); CloseHandle(manualEv); CloseHandle(go); CloseHandle(dummy);
	fs::remove_all(tmp);
	return check_report("winbase_tests");
}
