#pragma once
// INSTALLING THE PLAYER'S PACKAGE, from whatever they gave the launcher: the file itself,
// or any folder it is somewhere inside of (an Xbox 360's Content folder, a USB stick).
//
// The launcher used to take a single file, accept any Xbox 360 package whichever game it
// was, and copy it in one call with the bar standing still. A copy killed halfway was then
// found on the next start as if it were the package. Here the package is identified by the
// title ID and content type in its own header, and the copy only gets its name once it is
// complete. No window and no SDL: tools/package_install_test.cpp runs it.
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

namespace PackageInstall
{
enum class Problem
{
    None,
    NotAPackage,     // the file is not an XContent container
    OtherGame,       // it is one, of another title or of a title update
    NotInFolder,     // a folder with no Case Zero package in it
    CouldNotCopy,
    InstallFailed,   // the unpack refused it; `detail` says why
};

// A copy still being written. host/first_run.cpp skips these when it looks for a package.
constexpr const char* kPartSuffix = ".part";

// The package `given` is, or holds. Reads headers only; writes nothing.
Problem Find(const std::filesystem::path& given, std::filesystem::path& package);

using CopyProgress = std::function<void(uint64_t done, uint64_t total)>;

// Copy `package` into `packageDir`/dropped, or use it where it is if it is already in
// there. `copied` is the file to unpack.
bool CopyIn(const std::filesystem::path& package, const std::filesystem::path& packageDir,
            std::filesystem::path& copied, std::string& err, const CopyProgress& progress = {});

using Progress = std::function<void(bool copying, uint64_t done, uint64_t total)>;

// Find, copy, unpack into `gameDir`.
Problem Install(const std::filesystem::path& given, const std::filesystem::path& packageDir,
                const std::filesystem::path& gameDir, std::string& detail,
                const Progress& progress);
} // namespace PackageInstall
