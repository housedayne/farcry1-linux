#include "farcry/platform.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <dlfcn.h>
#include <mutex>
#include <pwd.h>
#include <stdexcept>
#include <strings.h>
#include <sys/stat.h>
#include <system_error>
#include <unistd.h>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;

namespace farcry::platform {

fs::path executable_path() {
    std::vector<char> buffer(256);
    for (;;) {
        const auto n = ::readlink("/proc/self/exe", buffer.data(), buffer.size());
        if (n < 0) throw std::system_error(errno, std::generic_category(), "readlink(/proc/self/exe)");
        if (static_cast<std::size_t>(n) < buffer.size())
            return fs::path(std::string(buffer.data(), static_cast<std::size_t>(n)));
        buffer.resize(buffer.size() * 2);
    }
}

fs::path executable_directory() { return executable_path().parent_path(); }

namespace {
fs::path home_directory() {
    if (const char* home = std::getenv("HOME"); home && *home == '/') return home;
    long size = ::sysconf(_SC_GETPW_R_SIZE_MAX);
    std::vector<char> buf(size > 0 ? static_cast<std::size_t>(size) : 16384);
    passwd pw{};
    passwd* result = nullptr;
    while (::getpwuid_r(::getuid(), &pw, buf.data(), buf.size(), &result) == ERANGE) buf.resize(buf.size() * 2);
    if (result && result->pw_dir && *result->pw_dir == '/') return result->pw_dir;
    throw std::runtime_error("no home directory: HOME is unset and the password database has no entry");
}
}

fs::path user_data_directory(std::string_view application) {
    if (application.empty() || application == "." || application == ".." ||
        application.find('/') != std::string_view::npos || application.find('\0') != std::string_view::npos)
        throw std::invalid_argument("user_data_directory: invalid application name");
    fs::path base;
    if (const char* xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg == '/')
        base = xdg;
    else
        base = home_directory() / ".local" / "share";
    fs::path result = base / std::string(application);
    fs::create_directories(base);
    if (::mkdir(result.c_str(), 0700) != 0 && errno != EEXIST)
        throw std::system_error(errno, std::generic_category(), "mkdir " + result.string());
    struct stat st{};
    if (::stat(result.c_str(), &st) != 0 || !S_ISDIR(st.st_mode))
        throw std::runtime_error("user data path is not a directory: " + result.string());
    return result;
}

std::uint64_t monotonic_time_ns() noexcept {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count());
}

std::string to_native_separators(std::string_view path) {
    std::string s(path);
    std::replace(s.begin(), s.end(), '\\', '/');
    return s;
}

// ---------------------------------------------------------------------------
// Case-insensitive path resolution
// ---------------------------------------------------------------------------
namespace {
struct DirListing {
    std::int64_t mtime_sec = 0;
    std::int64_t mtime_nsec = 0;
    std::vector<std::string> names;  // sorted, so lookups are deterministic
};
std::mutex g_cache_mutex;
std::unordered_map<std::string, DirListing> g_cache;

// Returns the entry of 'dir' matching 'name' ignoring case, or nothing.
std::optional<std::string> find_entry(const std::string& dir, const std::string& name) {
    struct stat st{};
    if (::stat(dir.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) return std::nullopt;
    std::lock_guard<std::mutex> lock(g_cache_mutex);
    DirListing& entry = g_cache[dir];
    if (entry.names.empty() || entry.mtime_sec != st.st_mtim.tv_sec || entry.mtime_nsec != st.st_mtim.tv_nsec) {
        entry = DirListing{};
        entry.mtime_sec = st.st_mtim.tv_sec;
        entry.mtime_nsec = st.st_mtim.tv_nsec;
        if (DIR* d = ::opendir(dir.c_str())) {
            while (dirent* e = ::readdir(d)) entry.names.emplace_back(e->d_name);
            ::closedir(d);
        }
        std::sort(entry.names.begin(), entry.names.end());
    }
    for (const auto& n : entry.names)
        if (n == name) return n;
    for (const auto& n : entry.names)
        if (::strcasecmp(n.c_str(), name.c_str()) == 0) return n;
    return std::nullopt;
}

std::vector<std::string> split(const std::string& p) {
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (start <= p.size()) {
        std::size_t end = p.find('/', start);
        if (end == std::string::npos) end = p.size();
        if (end > start) parts.push_back(p.substr(start, end - start));
        start = end + 1;
    }
    return parts;
}

// Resolves all components; if 'all_but_last', the final one may be missing.
std::optional<fs::path> resolve(std::string_view input, bool all_but_last) {
    std::string p = to_native_separators(input);
    if (p.empty()) return std::nullopt;
    const bool absolute = p[0] == '/';
    const auto parts = split(p);
    std::string cur = absolute ? "/" : ".";
    std::string out = absolute ? "/" : "";
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const std::string& part = parts[i];
        std::string real;
        if (part == "." || part == "..") {
            real = part;
        } else if (auto found = find_entry(cur, part)) {
            real = *found;
        } else if (all_but_last && i + 1 == parts.size()) {
            real = part;
        } else {
            return std::nullopt;
        }
        cur = (cur == "/") ? "/" + real : cur + "/" + real;
        if (!out.empty() && out.back() != '/') out += '/';
        out += real;
    }
    if (p.size() > 1 && p.back() == '/' && !out.empty() && out.back() != '/') out += '/';
    if (out.empty()) out = ".";
    return fs::path(out);
}
}  // namespace

std::optional<fs::path> resolve_case_insensitive(std::string_view path) { return resolve(path, false); }
std::optional<fs::path> resolve_case_insensitive_for_create(std::string_view path) { return resolve(path, true); }

void clear_path_cache() noexcept {
    std::lock_guard<std::mutex> lock(g_cache_mutex);
    g_cache.clear();
}

// ---------------------------------------------------------------------------
// SharedLibrary
// ---------------------------------------------------------------------------
SharedLibrary::SharedLibrary(const fs::path& path) {
    const std::string name = path.string();
    if (name.find('/') == std::string::npos) {
        if (auto local = resolve_case_insensitive((executable_directory() / name).string()))
            handle_ = ::dlopen(local->c_str(), RTLD_NOW | RTLD_LOCAL);
    }
    if (!handle_) handle_ = ::dlopen(name.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!handle_) {
        const char* error = ::dlerror();
        throw std::runtime_error(error ? error : "dlopen failed: " + name);
    }
}
SharedLibrary::~SharedLibrary() { if (handle_) ::dlclose(handle_); }
SharedLibrary::SharedLibrary(SharedLibrary&& other) noexcept
    : handle_(other.handle_), last_error_(std::move(other.last_error_)) { other.handle_ = nullptr; }
SharedLibrary& SharedLibrary::operator=(SharedLibrary&& other) noexcept {
    if (this != &other) {
        if (handle_) ::dlclose(handle_);
        handle_ = other.handle_;
        other.handle_ = nullptr;
        last_error_ = std::move(other.last_error_);
    }
    return *this;
}
void* SharedLibrary::symbol(const char* name) const noexcept {
    if (!handle_) return nullptr;
    ::dlerror();  // clear
    void* p = ::dlsym(handle_, name);
    if (!p) {
        const char* e = ::dlerror();
        try { last_error_ = e ? e : std::string("symbol is null: ") + name; } catch (...) {}
    }
    return p;
}
}  // namespace farcry::platform
