// Far Cry Linux port: implementation of CryCommon/WinBase.h on POSIX.
// Built into the farcry_winbase static library, linked into every module.
#ifndef NOT_USE_CRY_MEMORY_MANAGER
#define NOT_USE_CRY_MEMORY_MANAGER
#endif
#include <platform.h>   // LinuxSpecific.h types, then WinBase.h

#include "farcry/platform.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <dirent.h>
#include <dlfcn.h>
#include <fnmatch.h>
#include <functional>
#include <link.h>
#include <map>
#include <mutex>
#include <pwd.h>
#include <sys/syscall.h>
#include <sys/sysinfo.h>
#include <vector>

namespace fs = std::filesystem;
using farcry::platform::resolve_case_insensitive;
using farcry::platform::resolve_case_insensitive_for_create;
using farcry::platform::to_native_separators;

//////////////////////////////////////////////////////////////////////////
// Errors
//////////////////////////////////////////////////////////////////////////
static thread_local DWORD t_lastError = 0;

extern "C" DWORD GetLastError(void) { return t_lastError; }
extern "C" void SetLastError(DWORD e) { t_lastError = e; }

static DWORD win32_error_from_errno(int e) {
	switch (e) {
	case 0: return ERROR_SUCCESS;
	case ENOENT: return ERROR_FILE_NOT_FOUND;
	case ENOTDIR: return ERROR_PATH_NOT_FOUND;
	case EMFILE: case ENFILE: return ERROR_TOO_MANY_OPEN_FILES;
	case EACCES: case EPERM: case EROFS: return ERROR_ACCESS_DENIED;
	case EBADF: return ERROR_INVALID_HANDLE;
	case ENOMEM: return ERROR_NOT_ENOUGH_MEMORY;
	case EEXIST: return ERROR_ALREADY_EXISTS;
	case EINVAL: return ERROR_INVALID_PARAMETER;
	case EAGAIN: return ERROR_NO_SYSTEM_RESOURCES;
	default: return 0x20000000u | (DWORD)e;   // "customer" bit + errno: non-zero, recognisable
	}
}
static void set_error_from_errno() { t_lastError = win32_error_from_errno(errno); }

//////////////////////////////////////////////////////////////////////////
// Time
//////////////////////////////////////////////////////////////////////////
static uint64_t monotonic_ns() {
	timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}
extern "C" DWORD GetTickCount(void) { return (DWORD)(monotonic_ns() / 1000000ull); }
extern "C" DWORD timeGetTime(void) { return GetTickCount(); }
extern "C" BOOL QueryPerformanceCounter(LARGE_INTEGER* c) {
	if (!c) return FALSE;
	c->QuadPart = (long long)monotonic_ns();
	return TRUE;
}
extern "C" BOOL QueryPerformanceFrequency(LARGE_INTEGER* f) {
	if (!f) return FALSE;
	f->QuadPart = 1000000000ll;
	return TRUE;
}
extern "C" void Sleep(DWORD ms) {
	if (ms == INFINITE) { for (;;) pause(); }
	if (ms == 0) { sched_yield(); return; }
	timespec ts{ (time_t)(ms / 1000), (long)(ms % 1000) * 1000000L };
	while (nanosleep(&ts, &ts) == -1 && errno == EINTR) {}
}

static const int64_t kUnixEpochIn100ns = 116444736000000000ll;  // 1601-01-01 -> 1970-01-01
static FILETIME to_filetime(int64_t v) {
	FILETIME ft; ft.dwLowDateTime = (DWORD)(v & 0xFFFFFFFFu); ft.dwHighDateTime = (DWORD)((uint64_t)v >> 32); return ft;
}
static int64_t from_filetime(const FILETIME* ft) {
	return (int64_t)(((uint64_t)ft->dwHighDateTime << 32) | ft->dwLowDateTime);
}
static FILETIME timespec_to_filetime(const timespec& ts) {
	return to_filetime(kUnixEpochIn100ns + (int64_t)ts.tv_sec * 10000000ll + ts.tv_nsec / 100);
}
extern "C" BOOL SystemTimeToFileTime(const SYSTEMTIME* st, LPFILETIME ft) {
	if (!st || !ft || st->wMonth < 1 || st->wMonth > 12 || st->wDay < 1 || st->wDay > 31) { t_lastError = ERROR_INVALID_PARAMETER; return FALSE; }
	tm t{};
	t.tm_year = st->wYear - 1900; t.tm_mon = st->wMonth - 1; t.tm_mday = st->wDay;
	t.tm_hour = st->wHour; t.tm_min = st->wMinute; t.tm_sec = st->wSecond;
	timespec ts{ timegm(&t), (long)st->wMilliseconds * 1000000L };
	*ft = timespec_to_filetime(ts);
	return TRUE;
}
extern "C" void GetSystemTimeAsFileTime(LPFILETIME ft) {
	timespec ts; clock_gettime(CLOCK_REALTIME, &ts);
	*ft = timespec_to_filetime(ts);
}
extern "C" LONG CompareFileTime(const FILETIME* a, const FILETIME* b) {
	int64_t x = from_filetime(a), y = from_filetime(b);
	return x < y ? -1 : (x > y ? 1 : 0);
}
static void fill_systemtime(const tm& t, long nsec, LPSYSTEMTIME st) {
	st->wYear = (WORD)(t.tm_year + 1900); st->wMonth = (WORD)(t.tm_mon + 1); st->wDayOfWeek = (WORD)t.tm_wday;
	st->wDay = (WORD)t.tm_mday; st->wHour = (WORD)t.tm_hour; st->wMinute = (WORD)t.tm_min;
	st->wSecond = (WORD)t.tm_sec; st->wMilliseconds = (WORD)(nsec / 1000000);
}
extern "C" void GetSystemTime(LPSYSTEMTIME st) {
	timespec ts; clock_gettime(CLOCK_REALTIME, &ts); tm t; gmtime_r(&ts.tv_sec, &t); fill_systemtime(t, ts.tv_nsec, st);
}
extern "C" void GetLocalTime(LPSYSTEMTIME st) {
	timespec ts; clock_gettime(CLOCK_REALTIME, &ts); tm t; localtime_r(&ts.tv_sec, &t); fill_systemtime(t, ts.tv_nsec, st);
}
extern "C" BOOL FileTimeToSystemTime(const FILETIME* ft, LPSYSTEMTIME st) {
	int64_t v = from_filetime(ft) - kUnixEpochIn100ns;
	time_t secs = (time_t)(v >= 0 ? v / 10000000ll : -((-v + 9999999) / 10000000ll));
	long nsec = (long)((v - (int64_t)secs * 10000000ll) * 100);
	tm t; if (!gmtime_r(&secs, &t)) return FALSE;
	fill_systemtime(t, nsec, st);
	return TRUE;
}

//////////////////////////////////////////////////////////////////////////
// Process / thread ids, debugging
//////////////////////////////////////////////////////////////////////////
extern "C" DWORD GetCurrentThreadId(void) { return (DWORD)syscall(SYS_gettid); }
extern "C" DWORD GetCurrentProcessId(void) { return (DWORD)getpid(); }
extern "C" void OutputDebugString(const char* s) { if (s) { fputs(s, stderr); fflush(stderr); } }
extern "C" int MessageBox(HWND, const char* text, const char* caption, UINT type) {
	fprintf(stderr, "%s: %s\n", caption ? caption : "Far Cry", text ? text : "");
	return (type & 0xF) == MB_YESNO ? IDYES : IDOK;
}
extern "C" void DebugBreak(void) { raise(SIGTRAP); }
// Cannot be checked reliably on Linux (nor, really, on Windows): only null is "bad".
extern "C" BOOL IsBadReadPtr(const void* p, size_t n) { return (p == nullptr && n != 0) ? TRUE : FALSE; }
extern "C" BOOL IsBadWritePtr(void* p, size_t n) { return (p == nullptr && n != 0) ? TRUE : FALSE; }

//////////////////////////////////////////////////////////////////////////
// Paths and files by name
//////////////////////////////////////////////////////////////////////////
static std::string resolved_or_native(const char* name) {
	if (!name) return std::string();
	if (auto r = resolve_case_insensitive(name)) return r->string();
	return to_native_separators(name);
}
static std::string resolved_for_create(const char* name) {
	if (auto r = resolve_case_insensitive_for_create(name)) return r->string();
	return to_native_separators(name);
}

extern "C" DWORD GetCurrentDirectory(DWORD n, char* buf) {
	std::error_code ec;
	std::string cwd = fs::current_path(ec).string();
	if (ec) { t_lastError = win32_error_from_errno(ec.value()); return 0; }
	if (!buf || n <= cwd.size()) return (DWORD)cwd.size() + 1;   // required size incl. terminator
	memcpy(buf, cwd.c_str(), cwd.size() + 1);
	return (DWORD)cwd.size();
}
extern "C" BOOL SetCurrentDirectory(const char* p) {
	if (chdir(resolved_or_native(p).c_str()) != 0) { set_error_from_errno(); return FALSE; }
	return TRUE;
}
extern "C" DWORD GetModuleFileName(HMODULE h, char* buf, DWORD n) {
	std::string path;
	if (!h) {
		try { path = farcry::platform::executable_path().string(); } catch (...) { set_error_from_errno(); return 0; }
	} else {
		link_map* lm = nullptr;
		if (dlinfo(h, RTLD_DI_LINKMAP, &lm) != 0 || !lm || !lm->l_name) { t_lastError = ERROR_INVALID_HANDLE; return 0; }
		path = lm->l_name;
	}
	if (!buf || n == 0) return 0;
	size_t c = std::min<size_t>(path.size(), n - 1);
	memcpy(buf, path.data(), c); buf[c] = 0;
	return (DWORD)c;
}
extern "C" DWORD GetFileAttributes(const char* name) {
	struct stat st;
	std::string p = resolved_or_native(name);
	if (stat(p.c_str(), &st) != 0) { set_error_from_errno(); return INVALID_FILE_ATTRIBUTES; }
	DWORD a = 0;
	if (S_ISDIR(st.st_mode)) a |= FILE_ATTRIBUTE_DIRECTORY;
	if (access(p.c_str(), W_OK) != 0) a |= FILE_ATTRIBUTE_READONLY;
	const char* base = strrchr(p.c_str(), '/');
	base = base ? base + 1 : p.c_str();
	if (base[0] == '.' && strcmp(base, ".") && strcmp(base, "..")) a |= FILE_ATTRIBUTE_HIDDEN;
	return a ? a : FILE_ATTRIBUTE_NORMAL;
}
extern "C" BOOL CreateDirectory(const char* p, void*) {
	if (mkdir(resolved_for_create(p).c_str(), 0755) != 0) { set_error_from_errno(); return FALSE; }
	return TRUE;
}
extern "C" BOOL DeleteFile(const char* p) {
	if (unlink(resolved_or_native(p).c_str()) != 0) { set_error_from_errno(); return FALSE; }
	return TRUE;
}
extern "C" BOOL MoveFile(const char* a, const char* b) {
	std::string dst = resolved_for_create(b);
	if (access(dst.c_str(), F_OK) == 0) { t_lastError = ERROR_ALREADY_EXISTS; return FALSE; }   // MoveFile never overwrites
	if (rename(resolved_or_native(a).c_str(), dst.c_str()) != 0) { set_error_from_errno(); return FALSE; }
	return TRUE;
}
extern "C" BOOL CopyFile(const char* a, const char* b, BOOL failIfExists) {
	std::error_code ec;
	auto opt = failIfExists ? fs::copy_options::none : fs::copy_options::overwrite_existing;
	if (!fs::copy_file(resolved_or_native(a), resolved_for_create(b), opt, ec)) {
		t_lastError = ec ? win32_error_from_errno(ec.value()) : ERROR_FILE_EXISTS;
		return FALSE;
	}
	return TRUE;
}

// Only the read-only flag maps onto Unix permissions; the rest are accepted.
extern "C" BOOL SetFileAttributes(const char* name, DWORD attrs) {
	std::string p = resolved_or_native(name);
	struct stat st;
	if (stat(p.c_str(), &st) != 0) { set_error_from_errno(); return FALSE; }
	mode_t m = st.st_mode & 07777;
	m = (attrs & FILE_ATTRIBUTE_READONLY) ? (m & ~(mode_t)0222) : (m | S_IWUSR);
	if (chmod(p.c_str(), m) != 0) { set_error_from_errno(); return FALSE; }
	return TRUE;
}

static size_t length_without_crlf(const char* s) {
	size_t n = strlen(s);
	while (n && (s[n - 1] == '\r' || s[n - 1] == '\n')) --n;
	return n;
}
extern "C" int compareTextFileStrings(const char* a, const char* b) {
	if (!a || !b) return a == b ? 0 : (a ? 1 : -1);
	size_t na = length_without_crlf(a), nb = length_without_crlf(b);
	int r = strncasecmp(a, b, std::min(na, nb));
	if (r) return r;
	return na == nb ? 0 : (na < nb ? -1 : 1);
}
void RemoveCRLF(string& s) { while (!s.empty() && (s[s.size() - 1] == '\r' || s[s.size() - 1] == '\n')) s.erase(s.size() - 1); }
void RemoveCRLF(char* s) { if (s) s[length_without_crlf(s)] = 0; }

extern "C" BOOL RemoveDirectory(const char* p) {
	if (rmdir(resolved_or_native(p).c_str()) != 0) { set_error_from_errno(); return FALSE; }
	return TRUE;
}
extern "C" BOOL MakeSureDirectoryPathExists(const char* path) {
	if (!path) { t_lastError = ERROR_INVALID_PARAMETER; return FALSE; }
	std::string p = to_native_separators(path);
	size_t last = p.rfind('/');
	if (last == std::string::npos || last == 0) return TRUE;
	std::string built = p[0] == '/' ? "/" : "";
	size_t start = p[0] == '/' ? 1 : 0;
	while (start < last) {
		size_t end = p.find('/', start);
		if (end == std::string::npos || end > last) end = last;
		std::string comp = p.substr(start, end - start);
		start = end + 1;
		if (comp.empty() || comp == ".") continue;
		std::string candidate = built + comp;
		if (auto r = resolve_case_insensitive(candidate)) built = r->string();
		else {
			if (mkdir(candidate.c_str(), 0755) != 0 && errno != EEXIST) { set_error_from_errno(); return FALSE; }
			built = candidate;
			farcry::platform::clear_path_cache();
		}
		built += '/';
	}
	return TRUE;
}

// lpBuffer receives the login name; *pcbBuffer is the buffer size in, the
// length including the terminator out (as on Windows).
extern "C" BOOL GetUserName(char* buf, DWORD* size) {
	if (!size) { t_lastError = ERROR_INVALID_PARAMETER; return FALSE; }
	std::string name;
	long n = sysconf(_SC_GETPW_R_SIZE_MAX);
	std::vector<char> pwbuf(n > 0 ? (size_t)n : 16384);
	passwd pw, *res = nullptr;
	if (getpwuid_r(getuid(), &pw, pwbuf.data(), pwbuf.size(), &res) == 0 && res && res->pw_name) name = res->pw_name;
	else if (const char* u = getenv("USER")) name = u;
	if (name.empty()) { t_lastError = ERROR_NOT_ENOUGH_MEMORY; return FALSE; }
	if (!buf || *size < name.size() + 1) { *size = (DWORD)name.size() + 1; t_lastError = 122 /*ERROR_INSUFFICIENT_BUFFER*/; return FALSE; }
	memcpy(buf, name.c_str(), name.size() + 1);
	*size = (DWORD)name.size() + 1;
	return TRUE;
}
extern "C" void GlobalMemoryStatus(LPMEMORYSTATUS m) {
	if (!m) return;
	struct sysinfo si;
	memset(m, 0, sizeof(*m));
	m->dwLength = sizeof(*m);
	if (sysinfo(&si) != 0) return;
	const uint64_t unit = si.mem_unit ? si.mem_unit : 1;
	m->dwTotalPhys = (SIZE_T)(si.totalram * unit);
	m->dwAvailPhys = (SIZE_T)((si.freeram + si.bufferram) * unit);
	m->dwTotalPageFile = (SIZE_T)((si.totalram + si.totalswap) * unit);
	m->dwAvailPageFile = (SIZE_T)((si.freeram + si.freeswap) * unit);
	m->dwTotalVirtual = (SIZE_T)0x7FFFFFFFFFFFull;   // 47-bit user address space
	m->dwAvailVirtual = m->dwTotalVirtual;
	m->dwMemoryLoad = m->dwTotalPhys ? (DWORD)(100 - (m->dwAvailPhys * 100) / m->dwTotalPhys) : 0;
}

extern "C" FILE* fopen_nocase(const char* file, const char* mode) {
	if (!file || !mode) { errno = EINVAL; return nullptr; }
	const bool creates = strpbrk(mode, "wa") != nullptr;
	std::string p = creates ? resolved_for_create(file) : resolved_or_native(file);
	return fopen(p.c_str(), mode);
}
extern "C" int comparePathNames(const char* a, const char* b, size_t n) {
	for (size_t i = 0; i < n; ++i) {
		int ca = (unsigned char)a[i], cb = (unsigned char)b[i];
		if (ca == '\\') ca = '/';
		if (cb == '\\') cb = '/';
		ca = tolower(ca); cb = tolower(cb);
		if (ca != cb) return ca - cb;
		if (!ca) return 0;
	}
	return 0;
}
extern "C" void replaceDoublePathFilename(char* p) {
	if (!p) return;
	char* w = p;
	for (const char* r = p; *r; ++r) {
		bool slash = (*r == '/' || *r == '\\');
		if (slash && w > p && (w[-1] == '/' || w[-1] == '\\')) continue;
		*w++ = *r;
	}
	*w = 0;
}
void adaptFilenameToLinux(string& s) { std::replace(s.begin(), s.end(), '\\', '/'); }
bool getFilenameNoCase(const char*, string& s, bool bCreate) {
	auto r = bCreate ? resolve_case_insensitive_for_create(s) : resolve_case_insensitive(s);
	if (!r) return false;
	s = r->string().c_str();
	return true;
}

//////////////////////////////////////////////////////////////////////////
// io.h / direct.h / stdlib.h helpers
//////////////////////////////////////////////////////////////////////////
namespace {
struct FindEntry { std::string name; unsigned attrib; time_t ctime, atime, mtime; int64_t size; };
struct FindState { std::vector<FindEntry> entries; size_t next = 0; };
std::mutex g_findMutex;
std::map<intptr_t, FindState> g_finds;
intptr_t g_nextFind = 1;

// Windows wildcards: "*.*" matches every name (with or without a dot).
bool win_match(const std::string& pattern, const char* name) {
	if (pattern == "*" || pattern == "*.*") return true;
	return fnmatch(pattern.c_str(), name, FNM_CASEFOLD | FNM_NOESCAPE) == 0;
}

intptr_t find_first(const char* spec, FindEntry& out) {
	if (!spec) { errno = EINVAL; return -1; }
	std::string s = to_native_separators(spec);
	std::string dir, pattern;
	size_t slash = s.rfind('/');
	if (slash == std::string::npos) { dir = "."; pattern = s; }
	else { dir = slash == 0 ? "/" : s.substr(0, slash); pattern = s.substr(slash + 1); }
	if (pattern.empty()) pattern = "*";
	auto rdir = resolve_case_insensitive(dir);
	if (!rdir) { errno = ENOENT; return -1; }
	DIR* d = opendir(rdir->c_str());
	if (!d) return -1;
	FindState st;
	while (dirent* e = readdir(d)) {
		if (!win_match(pattern, e->d_name)) continue;
		std::string full = rdir->string() + "/" + e->d_name;
		struct stat sb;
		if (stat(full.c_str(), &sb) != 0) continue;
		FindEntry fe;
		fe.name = e->d_name;
		fe.attrib = S_ISDIR(sb.st_mode) ? _A_SUBDIR : _A_NORMAL;
		if (access(full.c_str(), W_OK) != 0) fe.attrib |= _A_RDONLY;
		if (e->d_name[0] == '.' && strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) fe.attrib |= _A_HIDDEN;
		fe.ctime = sb.st_ctime; fe.atime = sb.st_atime; fe.mtime = sb.st_mtime; fe.size = sb.st_size;
		st.entries.push_back(fe);
	}
	closedir(d);
	// Windows lists "." and ".." first, then the rest; keep that order.
	std::stable_sort(st.entries.begin(), st.entries.end(), [](const FindEntry& a, const FindEntry& b) {
		auto rank = [](const std::string& n) { return n == "." ? 0 : (n == ".." ? 1 : 2); };
		return rank(a.name) < rank(b.name);
	});
	if (st.entries.empty()) { errno = ENOENT; return -1; }
	out = st.entries[0];
	st.next = 1;
	std::lock_guard<std::mutex> lock(g_findMutex);
	intptr_t h = g_nextFind++;
	g_finds[h] = std::move(st);
	return h;
}
int find_next(intptr_t h, FindEntry& out) {
	std::lock_guard<std::mutex> lock(g_findMutex);
	auto it = g_finds.find(h);
	if (it == g_finds.end()) { errno = EINVAL; return -1; }
	if (it->second.next >= it->second.entries.size()) { errno = ENOENT; return -1; }
	out = it->second.entries[it->second.next++];
	return 0;
}
template <class T> void copy_find(const FindEntry& e, T* fi) {
	fi->attrib = e.attrib; fi->time_create = e.ctime; fi->time_access = e.atime; fi->time_write = e.mtime;
	fi->size = (decltype(fi->size))e.size;
	snprintf(fi->name, sizeof(fi->name), "%s", e.name.c_str());
}
}  // namespace

extern "C" intptr_t _findfirst(const char* spec, struct _finddata_t* fi) {
	FindEntry e; intptr_t h = find_first(spec, e); if (h != -1) copy_find(e, fi); return h;
}
extern "C" int _findnext(intptr_t h, struct _finddata_t* fi) {
	FindEntry e; if (find_next(h, e) != 0) return -1; copy_find(e, fi); return 0;
}
extern "C" intptr_t _findfirst64(const char* spec, struct __finddata64_t* fi) {
	FindEntry e; intptr_t h = find_first(spec, e); if (h != -1) copy_find(e, fi); return h;
}
extern "C" int _findnext64(intptr_t h, struct __finddata64_t* fi) {
	FindEntry e; if (find_next(h, e) != 0) return -1; copy_find(e, fi); return 0;
}
extern "C" int _findclose(intptr_t h) {
	std::lock_guard<std::mutex> lock(g_findMutex);
	return g_finds.erase(h) ? 0 : -1;
}

extern "C" int _mkdir(const char* d) { return mkdir(resolved_for_create(d).c_str(), 0755); }

extern "C" char* _fullpath(char* out, const char* rel, size_t max) {
	if (!rel) { errno = EINVAL; return nullptr; }
	std::string s = to_native_separators(rel);
	std::error_code ec;
	fs::path p = fs::path(s).is_absolute() ? fs::path(s) : fs::current_path(ec) / s;
	if (ec) return nullptr;
	std::string r = p.lexically_normal().string();
	if (r.size() > 1 && r.back() == '/' && !(s.size() && s.back() == '/')) r.pop_back();
	if (!out) { out = (char*)malloc(r.size() + 1); if (!out) return nullptr; max = r.size() + 1; }
	if (r.size() + 1 > max) { errno = ERANGE; return nullptr; }
	memcpy(out, r.c_str(), r.size() + 1);
	return out;
}

extern "C" void _splitpath(const char* path, char* drive, char* dir, char* fname, char* ext) {
	if (drive) drive[0] = 0;
	if (!path) { if (dir) dir[0] = 0; if (fname) fname[0] = 0; if (ext) ext[0] = 0; return; }
	const char* p = path;
	if (p[0] && p[1] == ':') {   // keep a Windows drive letter if a game file hands us one
		if (drive) { drive[0] = p[0]; drive[1] = ':'; drive[2] = 0; }
		p += 2;
	}
	const char* lastSlash = nullptr;
	for (const char* q = p; *q; ++q) if (*q == '/' || *q == '\\') lastSlash = q;
	const char* name = lastSlash ? lastSlash + 1 : p;
	if (dir) { size_t n = (size_t)(name - p); n = std::min<size_t>(n, _MAX_DIR - 1); memcpy(dir, p, n); dir[n] = 0; }
	const char* dot = strrchr(name, '.');
	if (!dot) dot = name + strlen(name);
	if (fname) { size_t n = std::min<size_t>((size_t)(dot - name), _MAX_FNAME - 1); memcpy(fname, name, n); fname[n] = 0; }
	if (ext) { snprintf(ext, _MAX_EXT, "%s", dot); }
}

extern "C" void _makepath(char* path, const char* drive, const char* dir, const char* fname, const char* ext) {
	std::string r;
	if (drive && *drive) { r += drive[0]; r += ':'; }
	if (dir && *dir) { r += dir; if (r.back() != '/' && r.back() != '\\') r += '/'; }
	if (fname) r += fname;
	if (ext && *ext) { if (*ext != '.') r += '.'; r += ext; }
	memcpy(path, r.c_str(), r.size() + 1);
}

extern "C" char* _strlwr(char* s) { if (s) for (char* p = s; *p; ++p) *p = (char)tolower((unsigned char)*p); return s; }
extern "C" char* _strupr(char* s) { if (s) for (char* p = s; *p; ++p) *p = (char)toupper((unsigned char)*p); return s; }

static char* to_radix(unsigned long long v, bool neg, char* out, int radix) {
	if (radix < 2 || radix > 36) { out[0] = 0; return out; }
	char buf[72]; int i = 0;
	do { int d = (int)(v % (unsigned)radix); buf[i++] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v /= (unsigned)radix; } while (v);
	int o = 0;
	if (neg) out[o++] = '-';
	while (i) out[o++] = buf[--i];
	out[o] = 0;
	return out;
}
// Like MSVC, a negative value is only written with a sign in base 10.
extern "C" char* _itoa(int v, char* s, int r) {
	if (r == 10 && v < 0) return to_radix(0ull - (unsigned long long)(long long)v, true, s, r);
	return to_radix((unsigned int)v, false, s, r);
}
extern "C" char* _ltoa(long v, char* s, int r) {
	if (r == 10 && v < 0) return to_radix(0ull - (unsigned long long)(long long)v, true, s, r);
	return to_radix((unsigned long)v, false, s, r);
}
extern "C" char* _ultoa(unsigned long v, char* s, int r) { return to_radix(v, false, s, r); }
extern "C" int _memicmp(const void* a, const void* b, size_t n) {
	const unsigned char* x = (const unsigned char*)a; const unsigned char* y = (const unsigned char*)b;
	for (size_t i = 0; i < n; ++i) { int d = tolower(x[i]) - tolower(y[i]); if (d) return d; }
	return 0;
}

//////////////////////////////////////////////////////////////////////////
// Waitable objects: events and threads
//////////////////////////////////////////////////////////////////////////
namespace cry_linux {
struct WaitableObject {
	std::mutex m;
	std::condition_variable cv;
	bool signaled = false;
	bool manualReset = true;
	std::atomic<int> refs{1};
	virtual ~WaitableObject() {}
	void release() { if (refs.fetch_sub(1) == 1) delete this; }
};
struct ThreadObject : WaitableObject {
	LPTHREAD_START_ROUTINE fn = nullptr;
	void* arg = nullptr;
	DWORD exitCode = 0x103;   // STILL_ACTIVE
	DWORD tid = 0;
	pthread_t th{};
	bool suspended = false;   // CREATE_SUSPENDED: waits for ResumeThread
};
}  // namespace cry_linux
using cry_linux::WaitableObject;
using cry_linux::ThreadObject;

// Per-thread queue of asynchronous procedure calls (IO completion routines).
static thread_local std::deque<std::function<void()>> t_apcQueue;
static thread_local ThreadObject* t_self = nullptr;

static bool run_apcs() {
	if (t_apcQueue.empty()) return false;
	while (!t_apcQueue.empty()) {
		auto f = std::move(t_apcQueue.front());
		t_apcQueue.pop_front();
		f();
	}
	return true;
}

void InitializeCriticalSection(LPCRITICAL_SECTION cs) {
	pthread_mutexattr_t a;
	pthread_mutexattr_init(&a);
	pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
	pthread_mutex_init(&cs->mutex, &a);
	pthread_mutexattr_destroy(&a);
}
void DeleteCriticalSection(LPCRITICAL_SECTION cs) { pthread_mutex_destroy(&cs->mutex); }
void EnterCriticalSection(LPCRITICAL_SECTION cs) { pthread_mutex_lock(&cs->mutex); }
void LeaveCriticalSection(LPCRITICAL_SECTION cs) { pthread_mutex_unlock(&cs->mutex); }
BOOL TryEnterCriticalSection(LPCRITICAL_SECTION cs) { return pthread_mutex_trylock(&cs->mutex) == 0; }

EVENT_HANDLE CreateEvent(LPSECURITY_ATTRIBUTES, BOOL manual, BOOL initial, const char*) {
	WaitableObject* e = new WaitableObject;
	e->manualReset = manual != FALSE;
	e->signaled = initial != FALSE;
	return EVENT_HANDLE(e);
}
BOOL SetEvent(EVENT_HANDLE h) {
	WaitableObject* o = h.get();
	if (!o) { t_lastError = ERROR_INVALID_HANDLE; return FALSE; }
	{ std::lock_guard<std::mutex> l(o->m); o->signaled = true; }
	if (o->manualReset) o->cv.notify_all(); else o->cv.notify_one();
	return TRUE;
}
BOOL ResetEvent(EVENT_HANDLE h) {
	WaitableObject* o = h.get();
	if (!o) { t_lastError = ERROR_INVALID_HANDLE; return FALSE; }
	std::lock_guard<std::mutex> l(o->m); o->signaled = false;
	return TRUE;
}

static void* thread_trampoline(void* p) {
	ThreadObject* t = static_cast<ThreadObject*>(p);
	t_self = t;
	{
		std::unique_lock<std::mutex> l(t->m);
		t->tid = GetCurrentThreadId();
		t->cv.notify_all();
		t->cv.wait(l, [t] { return !t->suspended; });
	}
	DWORD code = t->fn(t->arg);
	run_apcs();
	{
		std::lock_guard<std::mutex> l(t->m);
		t->exitCode = code;
		t->signaled = true;
	}
	t->cv.notify_all();
	t->release();   // the thread's own reference
	return nullptr;
}

THREAD_HANDLE CreateThread(LPSECURITY_ATTRIBUTES, size_t stack, LPTHREAD_START_ROUTINE fn, LPVOID arg, DWORD flags, DWORD* tid) {
	ThreadObject* t = new ThreadObject;
	t->fn = fn; t->arg = arg; t->manualReset = true;
	t->suspended = (flags & CREATE_SUSPENDED) != 0;
	t->refs = 2;   // one for the handle, one for the running thread
	pthread_attr_t a;
	pthread_attr_init(&a);
	pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
	if (stack) pthread_attr_setstacksize(&a, std::max<size_t>(stack, PTHREAD_STACK_MIN));
	int rc = pthread_create(&t->th, &a, thread_trampoline, t);
	pthread_attr_destroy(&a);
	if (rc != 0) { delete t; t_lastError = win32_error_from_errno(rc); return THREAD_HANDLE(); }
	{
		std::unique_lock<std::mutex> l(t->m);
		t->cv.wait(l, [t] { return t->tid != 0; });
		if (tid) *tid = t->tid;
	}
	return THREAD_HANDLE(t);
}
DWORD ResumeThread(THREAD_HANDLE h) {
	ThreadObject* t = dynamic_cast<ThreadObject*>(h.get());
	if (!t) { t_lastError = ERROR_INVALID_HANDLE; return (DWORD)-1; }
	std::lock_guard<std::mutex> l(t->m);
	DWORD prev = t->suspended ? 1 : 0;
	t->suspended = false;
	t->cv.notify_all();
	return prev;
}
BOOL GetExitCodeThread(THREAD_HANDLE h, DWORD* code) {
	ThreadObject* t = dynamic_cast<ThreadObject*>(h.get());
	if (!t || !code) { t_lastError = ERROR_INVALID_HANDLE; return FALSE; }
	std::lock_guard<std::mutex> l(t->m); *code = t->exitCode;
	return TRUE;
}
// Thread priorities need privileges on Linux; accept and ignore.
BOOL SetThreadPriority(THREAD_HANDLE, int) { return TRUE; }
THREAD_HANDLE GetCurrentThread() { return THREAD_HANDLE(t_self); }

DWORD WaitForSingleObjectEx(CWaitableHandle h, DWORD ms, BOOL alertable) {
	if (alertable && run_apcs()) return WAIT_IO_COMPLETION;
	WaitableObject* o = h.get();
	if (!o) { t_lastError = ERROR_INVALID_HANDLE; return WAIT_FAILED; }
	std::unique_lock<std::mutex> l(o->m);
	auto ready = [o] { return o->signaled; };
	if (ms == INFINITE) o->cv.wait(l, ready);
	else if (!o->cv.wait_for(l, std::chrono::milliseconds(ms), ready)) return WAIT_TIMEOUT;
	if (!o->manualReset) o->signaled = false;
	return WAIT_OBJECT_0;
}
DWORD WaitForSingleObject(CWaitableHandle h, DWORD ms) { return WaitForSingleObjectEx(h, ms, FALSE); }
DWORD SleepEx(DWORD ms, BOOL alertable) {
	if (alertable && run_apcs()) return WAIT_IO_COMPLETION;
	Sleep(ms);
	if (alertable && run_apcs()) return WAIT_IO_COMPLETION;
	return 0;
}
// Only the calling thread's own queue is supported (that is all the engine needs).
DWORD QueueUserAPC(PAPCFUNC fn, THREAD_HANDLE h, ULONG_PTR data) {
	if (!fn || (h.get() && h.get() != t_self)) { t_lastError = ERROR_INVALID_PARAMETER; return 0; }
	t_apcQueue.emplace_back([fn, data] { fn(data); });
	return 1;
}
BOOL CloseHandle(CWaitableHandle h) {
	WaitableObject* o = h.get();
	if (!o) { t_lastError = ERROR_INVALID_HANDLE; return FALSE; }
	o->release();
	return TRUE;
}

//////////////////////////////////////////////////////////////////////////
// File IO on HANDLE (file descriptor)
//////////////////////////////////////////////////////////////////////////
static int fd_of(HANDLE h) { return h.Handle(); }

HANDLE CreateFile(const char* name, DWORD access, DWORD, LPSECURITY_ATTRIBUTES, DWORD disp, DWORD, HANDLE) {
	int flags = O_CLOEXEC;
	if ((access & GENERIC_READ) && (access & GENERIC_WRITE)) flags |= O_RDWR;
	else if (access & GENERIC_WRITE) flags |= O_WRONLY;
	else flags |= O_RDONLY;
	switch (disp) {
	case CREATE_NEW: flags |= O_CREAT | O_EXCL; break;
	case CREATE_ALWAYS: flags |= O_CREAT | O_TRUNC; break;
	case OPEN_ALWAYS: flags |= O_CREAT; break;
	case TRUNCATE_EXISTING: flags |= O_TRUNC; break;
	case OPEN_EXISTING: default: break;
	}
	std::string p = (flags & O_CREAT) ? resolved_for_create(name) : resolved_or_native(name);
	int fd = open(p.c_str(), flags, 0644);
	if (fd < 0) { set_error_from_errno(); return HANDLE(INVALID_HANDLE_VALUE); }
	struct stat st;
	if (fstat(fd, &st) == 0 && S_ISDIR(st.st_mode)) { close(fd); t_lastError = ERROR_ACCESS_DENIED; return HANDLE(INVALID_HANDLE_VALUE); }
	return HANDLE(fd);
}
BOOL CloseHandle(HANDLE h) {
	if (fd_of(h) < 0) { t_lastError = ERROR_INVALID_HANDLE; return FALSE; }
	if (close(fd_of(h)) != 0) { set_error_from_errno(); return FALSE; }
	return TRUE;
}
static int64_t overlapped_offset(const OVERLAPPED* ov) {
	return (int64_t)(((uint64_t)ov->OffsetHigh << 32) | ov->Offset);
}
// Reads until 'n' bytes or end of file. Returns bytes read, or -1.
static ssize_t read_full(int fd, void* buf, size_t n, int64_t offset /* -1: current position */) {
	size_t done = 0;
	while (done < n) {
		ssize_t r = offset < 0 ? read(fd, (char*)buf + done, n - done)
		                       : pread(fd, (char*)buf + done, n - done, (off_t)(offset + (int64_t)done));
		if (r < 0) { if (errno == EINTR) continue; return -1; }
		if (r == 0) break;
		done += (size_t)r;
	}
	return (ssize_t)done;
}
BOOL ReadFile(HANDLE h, LPVOID buf, DWORD n, DWORD* got, LPOVERLAPPED ov) {
	ssize_t r = read_full(fd_of(h), buf, n, ov ? overlapped_offset(ov) : -1);
	if (r < 0) { set_error_from_errno(); if (got) *got = 0; return FALSE; }
	if (got) *got = (DWORD)r;
	if (ov) ov->dwNumberOfBytesTransfered = (DWORD)r;
	return TRUE;
}
BOOL WriteFile(HANDLE h, LPCVOID buf, DWORD n, DWORD* put, LPOVERLAPPED ov) {
	size_t done = 0;
	while (done < n) {
		ssize_t w = ov ? pwrite(fd_of(h), (const char*)buf + done, n - done, (off_t)(overlapped_offset(ov) + (int64_t)done))
		               : write(fd_of(h), (const char*)buf + done, n - done);
		if (w < 0) { if (errno == EINTR) continue; set_error_from_errno(); if (put) *put = (DWORD)done; return FALSE; }
		done += (size_t)w;
	}
	if (put) *put = (DWORD)done;
	return TRUE;
}
BOOL ReadFileEx(HANDLE h, LPVOID buf, DWORD n, LPOVERLAPPED ov, LPOVERLAPPED_COMPLETION_ROUTINE done) {
	if (!ov || !done) { t_lastError = ERROR_INVALID_PARAMETER; return FALSE; }
	ssize_t r = read_full(fd_of(h), buf, n, overlapped_offset(ov));
	if (r < 0) { set_error_from_errno(); return FALSE; }
	if (r == 0 && n != 0) { t_lastError = ERROR_HANDLE_EOF; return FALSE; }
	ov->dwNumberOfBytesTransfered = (DWORD)r;
	// Windows delivers the completion at the issuing thread's next alertable wait.
	t_apcQueue.emplace_back([done, r, ov] { done(0, (DWORD)r, ov); });
	return TRUE;
}
BOOL GetOverlappedResult(HANDLE, LPOVERLAPPED ov, DWORD* n, BOOL) {
	if (!ov) { t_lastError = ERROR_INVALID_PARAMETER; return FALSE; }
	if (n) *n = ov->dwNumberOfBytesTransfered;   // reads complete before ReadFileEx returns
	return TRUE;
}
BOOL CancelIo(HANDLE) { return TRUE; }   // nothing is ever left in flight
DWORD SetFilePointer(HANDLE h, LONG lo, LONG* hi, DWORD method) {
	int whence = method == FILE_CURRENT ? SEEK_CUR : (method == FILE_END ? SEEK_END : SEEK_SET);
	int64_t dist = hi ? (int64_t)(((uint64_t)(uint32_t)*hi << 32) | (uint32_t)lo) : (int64_t)lo;
	off_t r = lseek(fd_of(h), (off_t)dist, whence);
	if (r < 0) { set_error_from_errno(); return INVALID_SET_FILE_POINTER; }
	if (hi) *hi = (LONG)((uint64_t)r >> 32);
	t_lastError = 0;
	return (DWORD)((uint64_t)r & 0xFFFFFFFFu);
}
DWORD GetFileSize(HANDLE h, DWORD* hi) {
	struct stat st;
	if (fstat(fd_of(h), &st) != 0) { set_error_from_errno(); return INVALID_FILE_SIZE; }
	if (hi) *hi = (DWORD)((uint64_t)st.st_size >> 32);
	return (DWORD)((uint64_t)st.st_size & 0xFFFFFFFFu);
}
BOOL GetFileTime(HANDLE h, LPFILETIME c, LPFILETIME a, LPFILETIME w) {
	struct stat st;
	if (fstat(fd_of(h), &st) != 0) { set_error_from_errno(); return FALSE; }
	if (c) *c = timespec_to_filetime(st.st_ctim);
	if (a) *a = timespec_to_filetime(st.st_atim);
	if (w) *w = timespec_to_filetime(st.st_mtim);
	return TRUE;
}
BOOL FlushFileBuffers(HANDLE h) {
	if (fsync(fd_of(h)) != 0) { set_error_from_errno(); return FALSE; }
	return TRUE;
}

//////////////////////////////////////////////////////////////////////////
// Modules
//////////////////////////////////////////////////////////////////////////
// "CrySystem.dll" -> tries "crysystem.so" and "CrySystem.so" next to the
// executable, then the dlopen search path.
HMODULE LoadLibrary(const char* name) {
	if (!name) { t_lastError = ERROR_INVALID_PARAMETER; return nullptr; }
	std::string n = to_native_separators(name);
	std::vector<std::string> candidates;
	std::string base = n;
	if (base.size() > 4 && strcasecmp(base.c_str() + base.size() - 4, ".dll") == 0) base.resize(base.size() - 4);
	if (base != n || base.find(".so") == std::string::npos) {
		std::string lower = base; _strlwr(&lower[0]);
		candidates.push_back(lower + ".so");
		candidates.push_back(base + ".so");
	}
	candidates.push_back(n);
	for (const std::string& c : candidates) {
		if (c.find('/') == std::string::npos) {
			std::string local;
			try { local = (farcry::platform::executable_directory() / c).string(); } catch (...) {}
			if (auto r = resolve_case_insensitive(local))
				if (void* h = dlopen(r->c_str(), RTLD_NOW | RTLD_GLOBAL)) return h;
		}
		if (void* h = dlopen(c.c_str(), RTLD_NOW | RTLD_GLOBAL)) return h;
	}
	t_lastError = ERROR_FILE_NOT_FOUND;
	return nullptr;
}
BOOL FreeLibrary(HMODULE h) { return h && dlclose(h) == 0; }
void* GetProcAddress(HMODULE h, const char* name) { return h ? dlsym(h, name) : nullptr; }
