// Tests for LinuxPort/src/platform_posix.cpp. Runs in a private temporary
// directory and points HOME / XDG_DATA_HOME there, so nothing is left in the
// user's real home directory.
#include "farcry/platform.hpp"
#include "check.hpp"

#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <unistd.h>

namespace fs = std::filesystem;
using namespace farcry::platform;

#ifndef PROBE_LIBRARY
#error PROBE_LIBRARY must name the test shared library built by CMake
#endif

static fs::path make_temp_dir() {
    std::string tmpl = (fs::temp_directory_path() / "fc-platform-XXXXXX").string();
    if (!::mkdtemp(tmpl.data())) throw std::runtime_error("mkdtemp failed");
    return tmpl;
}

static void touch(const fs::path& p) { std::ofstream(p) << "x"; }

int main() {
    const fs::path tmp = make_temp_dir();

    // --- executable_path / executable_directory
    const auto exe = executable_path();
    CHECK(exe.is_absolute());
    CHECK(fs::exists(exe));
    CHECK_EQ(executable_directory(), exe.parent_path());

    // --- monotonic clock never goes backwards
    auto t0 = monotonic_time_ns();
    auto t1 = monotonic_time_ns();
    CHECK(t1 >= t0);
    CHECK(t0 > 0);

    // --- user_data_directory
    ::setenv("XDG_DATA_HOME", (tmp / "xdg").c_str(), 1);
    auto d = user_data_directory("fc-test");
    CHECK_EQ(d, tmp / "xdg" / "fc-test");
    CHECK(fs::is_directory(d));
    CHECK((fs::status(d).permissions() & fs::perms::others_all) == fs::perms::none);

    ::setenv("XDG_DATA_HOME", "relative/dir", 1);   // must be ignored
    ::setenv("HOME", (tmp / "home").c_str(), 1);
    d = user_data_directory("fc-test");
    CHECK_EQ(d, tmp / "home" / ".local" / "share" / "fc-test");
    CHECK(!fs::exists("relative"));

    bool threw = false;
    try { user_data_directory("../../etc"); } catch (const std::invalid_argument&) { threw = true; }
    CHECK(threw);
    threw = false;
    try { user_data_directory(""); } catch (const std::invalid_argument&) { threw = true; }
    CHECK(threw);
    threw = false;
    try { user_data_directory(".."); } catch (const std::invalid_argument&) { threw = true; }
    CHECK(threw);

    // HOME unset: falls back to the password database, never to /tmp.
    ::unsetenv("XDG_DATA_HOME");
    ::unsetenv("HOME");
    try {
        auto p = user_data_directory("fc-platform-test-nohome");
        CHECK(p.string().rfind("/tmp/", 0) != 0);
        fs::remove(p);
    } catch (const std::runtime_error&) {
        // acceptable: no passwd entry at all
    }
    ::setenv("HOME", (tmp / "home").c_str(), 1);

    // --- to_native_separators
    CHECK_EQ(to_native_separators("Levels\\Pier\\x.cgf"), std::string("Levels/Pier/x.cgf"));

    // --- resolve_case_insensitive
    fs::create_directories(tmp / "Game" / "Levels" / "Pier");
    touch(tmp / "Game" / "Levels" / "Pier" / "Level.pak");
    auto r = resolve_case_insensitive((tmp / "game/levels/PIER/level.PAK").string());
    CHECK(r.has_value());
    if (r) CHECK_EQ(*r, tmp / "Game" / "Levels" / "Pier" / "Level.pak");
    r = resolve_case_insensitive((tmp.string() + "\\GAME\\levels\\pier\\Level.pak"));
    CHECK(r.has_value());
    CHECK(!resolve_case_insensitive((tmp / "game/levels/missing.pak").string()).has_value());

    // exact case wins when two entries differ only by case
    touch(tmp / "Game" / "a.txt");
    touch(tmp / "Game" / "A.txt");
    r = resolve_case_insensitive((tmp / "Game/A.txt").string());
    CHECK(r && r->filename() == "A.txt");
    r = resolve_case_insensitive((tmp / "Game/a.txt").string());
    CHECK(r && r->filename() == "a.txt");

    // cache notices new files
    CHECK(!resolve_case_insensitive((tmp / "game/new.txt").string()));
    touch(tmp / "Game" / "New.txt");
    clear_path_cache();
    CHECK(resolve_case_insensitive((tmp / "game/new.txt").string()).has_value());

    // relative paths
    fs::current_path(tmp);
    r = resolve_case_insensitive("GAME/LEVELS");
    CHECK(r && *r == fs::path("Game/Levels"));

    // for-create: parent must exist, last component may not
    r = resolve_case_insensitive_for_create((tmp / "game/levels/NewFile.sav").string());
    CHECK(r && *r == tmp / "Game" / "Levels" / "NewFile.sav");
    CHECK(!resolve_case_insensitive_for_create((tmp / "nope/x.sav").string()));

    // --- SharedLibrary
    {
        SharedLibrary lib(PROBE_LIBRARY);
        CHECK(static_cast<bool>(lib));
        auto fn = reinterpret_cast<int (*)()>(lib.symbol("fc_probe_value"));
        CHECK(fn != nullptr);
        if (fn) CHECK_EQ(fn(), 42);
        CHECK(lib.symbol("no_such_symbol") == nullptr);
        CHECK(!lib.last_error().empty());

        SharedLibrary moved(std::move(lib));
        CHECK(!static_cast<bool>(lib));
        CHECK(static_cast<bool>(moved));
        CHECK(moved.symbol("fc_probe_value") != nullptr);
        SharedLibrary assigned(PROBE_LIBRARY);
        assigned = std::move(moved);
        CHECK(static_cast<bool>(assigned));
    }
    {
        // A bare name is found next to the executable, in any letter case.
        const std::string bare = fs::path(PROBE_LIBRARY).filename().string();
        std::string upper = bare;
        for (auto& c : upper) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        SharedLibrary lib(upper);
        CHECK(lib.symbol("fc_probe_value") != nullptr);
    }
    threw = false;
    try { SharedLibrary missing("definitely-missing-library.so"); } catch (const std::runtime_error&) { threw = true; }
    CHECK(threw);

    fs::current_path("/");
    fs::remove_all(tmp);
    return check_report("platform_tests");
}
