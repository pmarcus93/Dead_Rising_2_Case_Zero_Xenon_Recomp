// See package_install.h.
//
// path::string() is avoided throughout: on Windows it throws for a name the ANSI code page
// cannot hold, and the names here come from the player's disk. Files open by path.
#include "package_install.h"

#include "stfs_extract.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fstream>
#include <memory>
#include <system_error>

namespace fs = std::filesystem;

namespace PackageInstall
{
namespace
{
constexpr uint32_t kTitleId = 0x58410A8D;       // Dead Rising 2: Case Zero
constexpr uint32_t kArcadeTitle = 0x000D0000;   // the game; an update is 000B0000
constexpr size_t kContentTypeAt = 0x344, kTitleIdAt = 0x360, kHeaderBytes = 0x364;

uint32_t Be32(const uint8_t* p)
{
    return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}

Problem Identify(const fs::path& file)
{
    uint8_t h[kHeaderBytes] = {};
    std::ifstream f(file, std::ios::binary);
    if (!f.read(reinterpret_cast<char*>(h), sizeof h) ||
        (memcmp(h, "LIVE", 4) && memcmp(h, "CON ", 4) && memcmp(h, "PIRS", 4)))
        return Problem::NotAPackage;
    return Be32(h + kTitleIdAt) == kTitleId && Be32(h + kContentTypeAt) == kArcadeTitle
               ? Problem::None
               : Problem::OtherGame;
}

bool Inside(const fs::path& file, const fs::path& dir)
{
    std::error_code ec;
    const fs::path rel = fs::weakly_canonical(file, ec)
                             .lexically_relative(fs::weakly_canonical(dir, ec));
    return !ec && !rel.empty() && *rel.begin() != "..";
}

// The package's own name when it is plain ASCII (it is a hash), so that everything that
// later prints it can.
fs::path CopyName(const fs::path& package)
{
    const std::u8string name = package.filename().u8string();
    const bool plain = std::all_of(name.begin(), name.end(),
                                   [](char8_t c) { return c >= 0x20 && c < 0x7F; });
    return plain ? package.filename() : fs::path("CaseZero");
}

std::string LastError()
{
    return errno ? std::generic_category().message(errno) : std::string("read or write error");
}
} // namespace

Problem Find(const fs::path& given, fs::path& package)
{
    std::error_code ec;
    if (!fs::is_directory(given, ec))
    {
        package = given;
        return Identify(given);
    }
    // Content/<profile>/58410A8D/000D0000/<hash> is four levels down, so six covers the
    // folder around it. The limits are for a whole drive dropped by mistake: the window
    // waits for this.
    int left = 50000;
    for (fs::recursive_directory_iterator
             it(given, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end && left-- > 0; it.increment(ec))
    {
        if (it.depth() >= 6)
            it.disable_recursion_pending();
        std::error_code one;
        if (it->is_regular_file(one) && it->file_size(one) >= (1u << 20) &&
            it->path().extension() != kPartSuffix && Identify(it->path()) == Problem::None)
        {
            package = it->path();
            return Problem::None;
        }
    }
    return Problem::NotInFolder;
}

bool CopyIn(const fs::path& package, const fs::path& packageDir, fs::path& copied,
            std::string& err, const CopyProgress& progress)
{
    if (Inside(package, packageDir) && CopyName(package) == package.filename())
    {
        copied = package;
        return true;
    }
    std::error_code ec;
    const fs::path dir = packageDir / "dropped";
    fs::create_directories(dir, ec);
    if (ec)
    {
        err = ec.message();
        return false;
    }
    copied = dir / CopyName(package);
    fs::path part = copied;
    part += kPartSuffix;

    const uint64_t total = fs::file_size(package, ec);
    uint64_t done = 0;
    errno = 0;
    {
        constexpr size_t kChunk = 4u << 20;
        const auto buffer = std::make_unique<char[]>(kChunk);
        std::ifstream in(package, std::ios::binary);
        std::ofstream out(part, std::ios::binary | std::ios::trunc);
        while (in && out)
        {
            in.read(buffer.get(), std::streamsize(kChunk));
            const std::streamsize n = in.gcount();
            if (n <= 0 || !out.write(buffer.get(), n))
                break;
            done += uint64_t(n);
            if (progress)
                progress(done, total);
        }
        out.close();
        if (ec || !out || done != total)
        {
            err = ec ? ec.message() : LastError();
            fs::remove(part, ec);
            return false;
        }
    }
    fs::rename(part, copied, ec);
    if (ec)
    {
        err = ec.message();
        std::error_code ignored;
        fs::remove(part, ignored);
        return false;
    }
    return true;
}

Problem Install(const fs::path& given, const fs::path& packageDir, const fs::path& gameDir,
                std::string& detail, const Progress& progress)
{
    fs::path package, copied;
    if (const Problem p = Find(given, package); p != Problem::None)
        return p;
    if (!CopyIn(package, packageDir, copied, detail,
                [&](uint64_t done, uint64_t total) { progress(true, done, total); }))
        return Problem::CouldNotCopy;
    if (StfsExtract::Extract(copied, gameDir, detail,
                             [&](uint64_t done, uint64_t total) { progress(false, done, total); }))
        return Problem::None;
    // Our copy of a package that does not unpack would be found on the next start and fail
    // there again. The player's own file is untouched.
    std::error_code ec;
    if (copied != package)
        fs::remove(copied, ec);
    return Problem::InstallFailed;
}
} // namespace PackageInstall
