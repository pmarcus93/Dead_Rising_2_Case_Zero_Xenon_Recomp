// Checks runtime/host/package_install.cpp: which file the launcher takes as the game, and
// what a copy leaves behind when it does not finish.
//
// WHY THIS EXISTS. Both halves fail silently in a player's hands: another game's package
// used to be accepted and unpacked, and half a copy was found on the next start as if it
// were whole. The packages here are made up: only a header and a size, so no game data is
// needed. Unpacking a real one is checked by a launcher run (docs/instruments.md,
// CZ_LAUNCHER_PAD_TEST's DROP).
//
// Build: the CMake target package_install_test. Exit 1 if any prediction failed.

#include "package_install.h"
#include "stfs_extract.h"

#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace PackageInstall;

// Stands in for the real unpack, which is linked only into the game.
static bool g_unpacks = true;
bool StfsExtract::Extract(const fs::path&, const fs::path&, std::string& err,
                          const std::function<void(uint64_t, uint64_t)>&)
{
    if (!g_unpacks)
        err = "bad hash";
    return g_unpacks;
}

static int g_fail = 0;
static void Check(bool ok, const char* what)
{
    std::printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    g_fail += !ok;
}

static fs::path Make(const fs::path& p, const char* magic, uint32_t title, uint32_t type,
                     size_t size = 9u << 20)
{
    fs::create_directories(p.parent_path());
    std::vector<char> b(size, 7);
    for (int i = 0; i < 4; ++i)
    {
        b[size_t(i)] = magic[i];
        b[size_t(0x360 + i)] = char(title >> (24 - 8 * i));
        b[size_t(0x344 + i)] = char(type >> (24 - 8 * i));
    }
    std::ofstream(p, std::ios::binary).write(b.data(), std::streamsize(size));
    return p;
}

int main()
{
    const fs::path root = fs::temp_directory_path() / "cz_package_install_test";
    fs::remove_all(root);
    const fs::path hash = "3A98C69E";
    const fs::path good = Make(root / "usb/Content/0000000000000000/58410A8D/000D0000" / hash,
                               "LIVE", 0x58410A8D, 0x000D0000);
    const fs::path update = Make(root / "usb/Content/0000000000000000/58410A8D/000B0000/TU",
                                 "LIVE", 0x58410A8D, 0x000B0000);
    const fs::path other = Make(root / "other/4D5307E6/000D0000/X", "LIVE", 0x4D5307E6, 0x000D0000);
    const fs::path wav = Make(root / "other/sound.wav", "RIFF", 0, 0);
    const fs::path pkgs = root / "assets/package", game = root / "assets/game";

    std::printf("Which file\n");
    fs::path p;
    Check(Find(good, p) == Problem::None && p == good, "the package itself");
    Check(Find(root / "usb", p) == Problem::None && p == good, "a folder around it, past its update");
    Check(Find(other, p) == Problem::OtherGame, "another game is refused as another game");
    Check(Find(update, p) == Problem::OtherGame, "so is Case Zero's title update");
    Check(Find(wav, p) == Problem::NotAPackage, "a file that is no package");
    Check(Find(root / "other", p) == Problem::NotInFolder, "a folder without it");
    Check(Find(root / "nothing", p) == Problem::NotAPackage, "a path that is not there");
    const fs::path odd = Make(root / fs::path(u8"игра Ação") / fs::path(u8"パッケージ"), "CON ",
                              0x58410A8D, 0x000D0000);
    Check(Find(odd.parent_path(), p) == Problem::None && p == odd, "names in any alphabet");

    std::printf("Copying\n");
    std::string err;
    fs::path copied;
    uint64_t last = 0;
    int steps = 0;
    Check(CopyIn(good, pkgs, copied, err, [&](uint64_t d, uint64_t t) {
              steps += d > last && t == 9u << 20;
              last = d;
          }) && steps == 3 && last == 9u << 20, "the bar moves: 9 MB in three steps");
    Check(copied == pkgs / "dropped" / hash && fs::file_size(copied) == fs::file_size(good) &&
          !fs::exists(copied.string() + kPartSuffix), "the copy has its name and no leftovers");
    Check(CopyIn(copied, pkgs, p, err) && p == copied, "one already in place is not copied");
    Check(CopyIn(good, pkgs, copied, err), "installing twice replaces it");
    Check(CopyIn(odd, pkgs, copied, err) && copied.filename() == "CaseZero",
          "an unprintable name is replaced");
    Make(root / "stopped/3A98C69E.part", "LIVE", 0x58410A8D, 0x000D0000);
    Check(Find(root / "stopped", p) == Problem::NotInFolder, "half a copy is not a package");
    fs::create_directories(pkgs / "dropped" / "blocked.part");   // a folder where the copy goes
    const fs::path blocked = Make(root / "blocked", "LIVE", 0x58410A8D, 0x000D0000);
    err.clear();
    const bool wrote = CopyIn(blocked, pkgs, copied, err);
    Check(!wrote && !err.empty() && !fs::exists(pkgs / "dropped" / "blocked"),
          ("a copy that cannot be written says why: " + err).c_str());

    std::printf("Installing\n");
    fs::remove_all(pkgs);
    const Progress quiet = [](bool, uint64_t, uint64_t) {};
    Check(Install(root / "usb", pkgs, game, err, quiet) == Problem::None &&
          fs::exists(pkgs / "dropped" / hash), "the copy is kept, so it can be unpacked again");
    g_unpacks = false;
    Check(Install(good, pkgs, game, err, quiet) == Problem::InstallFailed && err == "bad hash" &&
          !fs::exists(pkgs / "dropped" / hash) && fs::exists(good),
          "one that does not unpack: our copy goes, theirs stays");

    fs::remove_all(root);
    std::printf("%s (%d failed)\n", g_fail ? "FAIL" : "PASS", g_fail);
    return g_fail ? 1 : 0;
}
