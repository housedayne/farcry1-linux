#pragma once
// Far Cry Linux port: small, engine-independent platform primitives.
// The Win32 emulation in CryCommon/WinBase.h is built on top of these.
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace farcry::platform {
using Clock = std::chrono::steady_clock;
using TimePoint = Clock::time_point;

// Absolute path of the running executable (Linux: /proc/self/exe).
std::filesystem::path executable_path();
// Directory holding the executable; engine modules (*.so) live here.
std::filesystem::path executable_directory();

// Per-user writable data directory: $XDG_DATA_HOME/<application>, else
// ~/.local/share/<application>, with the home directory taken from $HOME or,
// failing that, the password database. A relative XDG_DATA_HOME is ignored,
// as the XDG spec requires. Created with mode 0700 if missing.
// Throws std::invalid_argument for an application name that is empty or
// contains '/', or is "." / "..", and std::runtime_error if no home
// directory can be found. Never falls back to a shared directory like /tmp.
std::filesystem::path user_data_directory(std::string_view application = "farcry");

std::uint64_t monotonic_time_ns() noexcept;

// Converts '\' to '/' (Windows-style game paths).
std::string to_native_separators(std::string_view path);

// Resolves 'path' against the file system ignoring letter case, the way
// Windows would. '\' is accepted as a separator. Returns the real spelling
// if every component exists, otherwise nothing. An exact-case match is
// preferred when several entries differ only in case. Directory listings are
// cached and refreshed when a directory's modification time changes, so
// repeated lookups are cheap. Thread-safe.
std::optional<std::filesystem::path> resolve_case_insensitive(std::string_view path);

// Like resolve_case_insensitive, but only the parent directory must exist:
// returns the real parent spelling joined with the final name. If an entry
// with that name already exists in another case, its spelling is used.
// Use this for files that are about to be created.
std::optional<std::filesystem::path> resolve_case_insensitive_for_create(std::string_view path);

// Drops the cached directory listings (tests, or after bulk file changes
// within one second, which a modification-time check can miss).
void clear_path_cache() noexcept;

class SharedLibrary {
public:
    // A name without a '/' is looked for next to the executable first (case
    // insensitively), then through the normal dlopen search path. A name with
    // a '/' is used as given. Throws std::runtime_error with dlerror()'s text.
    explicit SharedLibrary(const std::filesystem::path& path);
    ~SharedLibrary();
    SharedLibrary(const SharedLibrary&) = delete;
    SharedLibrary& operator=(const SharedLibrary&) = delete;
    SharedLibrary(SharedLibrary&& other) noexcept;
    SharedLibrary& operator=(SharedLibrary&& other) noexcept;
    // Null if the symbol is missing; last_error() then says why.
    void* symbol(const char* name) const noexcept;
    const std::string& last_error() const noexcept { return last_error_; }
    explicit operator bool() const noexcept { return handle_ != nullptr; }
    void* native_handle() const noexcept { return handle_; }
private:
    void* handle_{nullptr};
    mutable std::string last_error_;
};
}
