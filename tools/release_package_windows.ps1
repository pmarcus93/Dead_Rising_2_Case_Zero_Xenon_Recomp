# Assemble the Windows release artifact (docs/release-plan.md E.2) — the sibling of
# tools/release_package_linux.sh, run ON the Windows box (see
# docs/windows-build-setup.md for the tree it assumes under C:\cz).
#
# The one structural difference from Linux, stated rather than left to be rediscovered:
# THE DLLS SIT BESIDE THE EXE, NOT IN lib\. Windows' loader searches the executable's
# own directory and knows nothing about lib\ (no RPATH exists to teach it), so a lib\
# layout would need a manifest or a launcher — both of which are exactly the indirection
# the Linux script's RPATH note argues against. dxcompiler.dll is found by the shader
# translator's own search, whose second candidate is the exe directory.
#
# The MSVC runtime (vcruntime140*.dll, msvcp140*.dll) IS bundled, from the toolchain's
# own redist directory — the one thing a player's machine is allowed to lack that the
# build machine cannot see missing. ucrtbase is NOT bundled: it ships with Windows 10+.
#
# Usage (through the vcvars wrapper so VCToolsRedistDir is set):
#   C:\cz\vc.bat powershell -ExecutionPolicy Bypass -File tools\release_package_windows.ps1 `
#       [-BuildDir D] [-OutDir D] [-Sdl2 D] [-Ffmpeg D] [-Xenos D] [-Curl D]
param(
    [string]$BuildDir = "",
    [string]$OutDir = "",
    # Where each bundled library was built or unpacked. The defaults are the original
    # maintainer's layout (windows-build-setup.md section 5); pass your own.
    [string]$Sdl2 = "C:\cz\thirdparty\sdl2",
    [string]$Ffmpeg = "C:\cz\thirdparty\ffmpeg-lgpl",
    [string]$Xenos = "C:\cz\XenosRecomp",
    [string]$Curl = "C:\cw\curl"
)
$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $PSScriptRoot
if (-not $BuildDir) { $BuildDir = Join-Path $Root "runtime\build" }
if (-not $OutDir) { $OutDir = Join-Path $Root "dist" }
$Name = "CaseZeroRecompForward"
$Version = (Get-Content (Join-Path $Root "VERSION") -TotalCount 1).Trim()
$Stage = Join-Path $OutDir $Name

function Fail($msg) { Write-Error "FAIL: $msg"; exit 1 }

$exe = Join-Path $BuildDir "cz_runtime.exe"
if (-not (Test-Path $exe)) { Fail "no executable at $exe - build the runtime first (windows-build-setup.md section 6)" }

Write-Host "==> Case Zero Recomp Forward $Version, staging $Stage"
# PRESERVE PLAYER DATA ACROSS A REPACKAGE. The staged folder doubles as a play copy
# on this machine (the operator's sessions run from it), so assets\ can hold their
# package, extracted game, save and grown shader cache. Part 85 lost exactly that:
# an out-of-band "move assets aside" command failed silently inside an
# ssh->PowerShell->cmd quoting sandwich and the wipe below took the play copy with
# it. Preservation is THIS SCRIPT'S job now — a shell quirk cannot reach it here.
$keep = $null
$stageAssets = Join-Path $Stage "assets"
if (Test-Path $stageAssets) {
    $player = Get-ChildItem $stageAssets -Directory |
        Where-Object { $_.Name -in "game", "save", "shader_spv" }
    $pkgFiles = @(Get-ChildItem (Join-Path $stageAssets "package") -Recurse -File `
        -ErrorAction SilentlyContinue | Where-Object { $_.Length -gt 1MB })
    if ($player -or $pkgFiles) {
        $keep = Join-Path $OutDir "$Name.assets.keep"
        if (Test-Path $keep) { Fail "leftover $keep exists - a previous repackage did not restore it; resolve by hand" }
        Move-Item $stageAssets $keep
        Write-Host "    preserving play-copy assets ($((Get-ChildItem $keep -Directory | ForEach-Object Name) -join ', '))"
    }
}
if (Test-Path $Stage) { Remove-Item -Recurse -Force $Stage }
New-Item -ItemType Directory -Force -Path (Join-Path $Stage "tools"), (Join-Path $Stage "assets\package") | Out-Null

Copy-Item $exe $Stage

# SDL2 has two layouts: bin\ when it was built and installed (section 7), lib\x64\ in
# libsdl.org's own SDL2-devel-*-VC.zip. Both are real SDL2 and CMake accepts both.
$sdlDll = Join-Path $Sdl2 "bin\SDL2.dll"
if (-not (Test-Path $sdlDll)) { $sdlDll = Join-Path $Sdl2 "lib\x64\SDL2.dll" }

# The DLLs, each from the tree windows-build-setup.md section 7 builds. A hand-written
# list rather than a dependency walk, because Windows has no ldd whose output is
# trustworthy from a script — and the gate below RUNS the staged exe, which is the
# check that cannot lie about what resolves.
$dlls = @(
    @{ src = $sdlDll;                                                   why = "SDL2 (real, not sdl2-compat)" },
    @{ src = (Join-Path $Ffmpeg "bin\avcodec-62.dll");             why = "ffmpeg LGPL, xma only" },
    @{ src = (Join-Path $Ffmpeg "bin\avutil-60.dll");              why = "ffmpeg LGPL" },
    @{ src = (Join-Path $Xenos "thirdparty\dxc-bin\bin\x64\dxcompiler.dll"); why = "DXC - the shader translator dlopens it" },
    # libxlive's HTTPS (co-op, the account, achievements): curl-for-win's single DLL
    # (its TLS and compression libraries linked in). Without it beside the exe the process
    # exits at start with 0xC0000135 and an empty log - co-op plan part 3 found that on
    # this very machine. The build is configured against C:\cw\curl (build_cz_xlive.ps1).
    @{ src = (Join-Path $Curl "bin\libcurl-x64.dll");                           why = "libcurl (curl-for-win), libxlive's HTTPS" }
)
foreach ($d in $dlls) {
    if (-not (Test-Path $d.src)) { Fail "missing $($d.src) ($($d.why))" }
    Copy-Item $d.src $Stage
    $kb = [math]::Round((Get-Item $d.src).Length / 1KB)
    Write-Host ("    {0,-20} {1,8} KB  {2}" -f (Split-Path -Leaf $d.src), $kb, $d.why)
}
# THE LICENCE CHECK the Linux and macOS scripts make from link paths. ffmpeg embeds its
# configure line in the DLL, so ask the DLL. A prebuilt ffmpeg, LGPL or not, is not what
# THIRD_PARTY.md below describes: that is the XMA-only build of tools/build_ffmpeg_lgpl.sh.
$ffText = [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes((Join-Path $Stage "avcodec-62.dll")))
if ($ffText -match "--enable-(gpl|nonfree)") { Fail "$Ffmpeg holds a GPL or non-free ffmpeg; it must not ship" }
if ($ffText -notmatch "--disable-everything") {
    Fail "$Ffmpeg is not the XMA-only build (no --disable-everything): tools/build_ffmpeg_lgpl.sh, windows-build-setup.md section 7"
}
# LICENSE.CURL holds curl's licence AND those of the libraries inside the DLL. curl-for-win
# links LibreSSL, nghttp2, libssh2 and others in statically, so shipping the DLL ships them,
# and most of their licences ask for the notice in a binary distribution. The archive keeps
# one folder per library under dep\; a folder without a licence stops the package. trurl is
# a separate program that is not in the DLL.
$curlLicence = Join-Path $Curl "COPYING.txt"
if (-not (Test-Path $curlLicence)) { Fail "no COPYING.txt in $Curl (the curl-for-win archive's licence)" }
$curlDeps = @(Get-ChildItem (Join-Path $Curl "dep") -Directory -ErrorAction SilentlyContinue |
    Where-Object { $_.Name -ne "trurl" })
if ($curlDeps.Count -eq 0) { Fail "no dep\ folders in $Curl - unpack the whole curl-for-win archive, not only the DLL" }
$notices = @("libcurl-x64.dll is curl-for-win's build of libcurl. It contains the libraries below,",
    "each under its own licence.", "", ("=" * 78), "curl", ("=" * 78), "",
    [IO.File]::ReadAllText($curlLicence))
foreach ($d in $curlDeps) {
    $lic = Get-ChildItem $d.FullName -File | Where-Object { $_.Name -match "^(COPYING|LICENSE)" } | Select-Object -First 1
    if (-not $lic) { Fail "no licence file in $($d.FullName)" }
    $notices += @("", ("=" * 78), $d.Name, ("=" * 78), "", [IO.File]::ReadAllText($lic.FullName))
}
[IO.File]::WriteAllText((Join-Path $Stage "LICENSE.CURL"), ($notices -join "`r`n"))
Write-Host ("    {0,-20}          curl and {1} libraries inside it" -f "LICENSE.CURL", $curlDeps.Count)

# The MSVC runtime, from the toolchain's redist directory (vc.bat sets
# VCToolsRedistDir). Copying from System32 instead would work on this machine and be
# the wrong files to redistribute.
if (-not $env:VCToolsRedistDir) { Fail "VCToolsRedistDir not set - run through C:\cz\vc.bat" }
$crt = Join-Path $env:VCToolsRedistDir "x64\Microsoft.VC143.CRT"
if (-not (Test-Path $crt)) { Fail "no CRT redist at $crt" }
# msvcp140_atomic_wait.dll is std::atomic's wait and notify, a file of its own.
foreach ($f in "vcruntime140.dll", "vcruntime140_1.dll", "msvcp140.dll", "msvcp140_atomic_wait.dll") {
    Copy-Item (Join-Path $crt $f) $Stage
    Write-Host ("    {0,-20}          MSVC runtime redist" -f $f)
}

# THE IMPORTS --smoke CANNOT JUDGE HERE. A build machine has the whole MSVC runtime in
# System32, so an exe that needs a runtime file missing from the stage starts here and dies
# with 0xC0000135 on a PC without it (v1.2.0 nearly shipped so, without
# msvcp140_atomic_wait.dll). Every staged binary's imports must be staged too, or be
# Windows' own; vulkan-1.dll comes with the GPU driver. dumpbin is on PATH through vc.bat.
if (-not (Get-Command dumpbin -ErrorAction SilentlyContinue)) { Fail "no dumpbin on PATH - run through C:\cz\vc.bat" }
$missing = @(); $seen = 0
foreach ($bin in Get-ChildItem $Stage -File | Where-Object { $_.Extension -in ".exe", ".dll" }) {
    $imports = @(& dumpbin -nologo -dependents $bin.FullName | ForEach-Object { $_.Trim() } |
        Where-Object { $_ -match "^[^\s]+\.dll$" })
    if ($imports.Count -eq 0) { Fail "dumpbin listed no imports for $($bin.Name); the check did not run" }
    $seen += $imports.Count
    foreach ($i in $imports) {
        if (Test-Path (Join-Path $Stage $i)) { continue }
        if ($i -match "^(msvcp|vcruntime|concrt|vcomp|mfc)") { $missing += "$($bin.Name) needs $i, which is not staged" }
        elseif ($i -notmatch "^(api-ms-win-|ext-ms-)" -and $i -ne "vulkan-1.dll" -and
                -not (Test-Path (Join-Path "$env:SystemRoot\System32" $i))) {
            $missing += "$($bin.Name) needs $i, which is neither staged nor part of Windows"
        }
    }
}
if ($missing) { Fail ($missing -join "; ") }
Write-Host "    imports: $seen checked, none missing from the stage"

# The pre-warm seed (part 85): pipeline keys from an operator playthrough, read only
# when the player has no per-user key file yet — their first session. Header-checked
# so a truncated copy cannot ship (magic ZCPW, v1, 12 + n*56 bytes).
$pk = Join-Path $Root "tools\release\prewarm.keys"
if (-not (Test-Path $pk)) { Fail "no tools\release\prewarm.keys" }
$pkb = [IO.File]::ReadAllBytes($pk)
$pkMagic = [BitConverter]::ToUInt32($pkb, 0); $pkVer = [BitConverter]::ToUInt32($pkb, 4)
$pkN = [BitConverter]::ToUInt32($pkb, 8)
if ($pkMagic -ne 0x5750435A -or $pkVer -ne 1 -or $pkN -eq 0 -or $pkb.Length -ne (12 + $pkN * 56)) {
    Fail "prewarm.keys failed its header check (magic=$pkMagic ver=$pkVer n=$pkN len=$($pkb.Length))"
}
Copy-Item $pk $Stage
Write-Host ("    {0,-20}          pre-warm seed, {1} keys" -f "prewarm.keys", $pkN)

# The vertex-shader recipes (part 102): template + patched dwords per runtime vertex
# shader, so the first-run pass builds the vertex half before the first frame.
# Header-checked like the seed (magic ZCVR, v1, every recipe's extent summing to EOF).
$vr = Join-Path $Root "tools\release\vs_recipes.bin"
if (-not (Test-Path $vr)) { Fail "no tools\release\vs_recipes.bin" }
$vrb = [IO.File]::ReadAllBytes($vr)
$vrMagic = [BitConverter]::ToUInt32($vrb, 0); $vrVer = [BitConverter]::ToUInt32($vrb, 4)
$vrN = [BitConverter]::ToUInt32($vrb, 8)
$vrOff = 12
for ($i = 0; $i -lt $vrN -and $vrOff + 24 -le $vrb.Length; $i++) {
    $pc = [BitConverter]::ToUInt32($vrb, $vrOff + 20); $vrOff += 24 + $pc * 8
}
if ($vrMagic -ne 0x5256435A -or $vrVer -ne 1 -or $vrN -eq 0 -or $vrOff -ne $vrb.Length) {
    Fail "vs_recipes.bin failed its header check (magic=$vrMagic ver=$vrVer n=$vrN end=$vrOff len=$($vrb.Length))"
}
Copy-Item $vr $Stage
Write-Host ("    {0,-20}          vertex-shader recipes, {1}" -f "vs_recipes.bin", $vrN)

# The key-cap chips (release-github §0): the 26 keyboard prompt icons as finished
# DXT5 texel blobs — our art, no Capcom byte — composed into the player's own
# fecmn.tex by the first-run overlay generator. All 26 or refuse: a partial set
# would ship a bank with some pad glyphs silently surviving.
$chips = @(Get-ChildItem (Join-Path $Root "tools\release\kbm_chips") -Filter *.dxt -ErrorAction SilentlyContinue)
if ($chips.Count -ne 26) { Fail "tools\release\kbm_chips has $($chips.Count) of 26 chip blobs" }
New-Item -ItemType Directory -Force (Join-Path $Stage "kbm_chips") | Out-Null
$chips | Copy-Item -Destination (Join-Path $Stage "kbm_chips")
Write-Host ("    {0,-20}          26 key-cap prompt icons (our art)" -f "kbm_chips/")

# The other pads' buttons (tools/gen_pad_icons.py), read by cpu/native_kbm.cpp. A missing
# one would show as an Xbox button among the others, so all 18 of each or refuse.
foreach ($layout in "playstation", "nintendo") {
    $icons = @(Get-ChildItem (Join-Path $Root "tools\release\pad_chips\$layout") -Filter *.dxt -ErrorAction SilentlyContinue)
    if ($icons.Count -ne 18) { Fail "tools\release\pad_chips\$layout has $($icons.Count) of 18 button icons" }
    $to = Join-Path $Stage "pad_chips\$layout"
    New-Item -ItemType Directory -Force $to | Out-Null
    $icons | Copy-Item -Destination $to
}
Write-Host ("    {0,-20}          2 x 18 controller button icons (our art)" -f "pad_chips/")

Copy-Item (Join-Path $Root "tools\extract_stfs.py") (Join-Path $Stage "tools")
Copy-Item (Join-Path $Root "LICENSE") $Stage
Copy-Item (Join-Path $Root "CHANGELOG.md") $Stage
Copy-Item (Join-Path $Root "tools\release\README.md") $Stage
Copy-Item (Join-Path $Root "tools\licenses\LICENSE.DXC.txt") (Join-Path $Stage "LICENSE.DXC")
Copy-Item (Join-Path $Root "tools\licenses\LICENSE.XENIA.txt") (Join-Path $Stage "LICENSE.XENIA")

# Same defaults contract as Linux: applied by main.cpp only for variables the
# environment leaves unset, printed when applied.
@"
# Defaults for a shipped build. KEY=VALUE, one per line, # comments.
# Anything you set in the environment overrides these.
CZ_VKDRAW=1
CZ_LAUNCHER=1
"@ | Set-Content -Encoding ascii (Join-Path $Stage "cz_defaults.env")

@"
Put your own copy of the Dead Rising 2: Case Zero XBLA package in this directory.

It is one file of about 825 MB with no extension. A folder that contains it works too: the
runtime looks recursively.

This build ships no game data and cannot supply it. Nothing else goes in this
directory; the unpacked files are written to ..\game\ on first run.
"@ | Set-Content -Encoding ascii (Join-Path $Stage "assets\package\PUT_YOUR_GAME_HERE.txt")

# THIRD_PARTY.md, generated like the Linux one, from the list actually copied above.
@"
# Third-party components in this build

Generated by ``tools/release_package_windows.ps1`` from the libraries staged beside
the executable. Do not edit by hand.

| component | licence | how it is here |
|---|---|---|
| XenonRecomp / XenosRecomp (hedge-dev) | MIT | the recompiled image and the translated shaders are their output |
| SDL2 | zlib | ``SDL2.dll`` beside the executable |
| ffmpeg - libavcodec, libavutil | LGPL 2.1 or later | ``avcodec-62.dll`` / ``avutil-60.dll``; built from unmodified upstream 8.1.2 with GPL parts disabled, xma1+xma2 only (recipe: ``tools/build_ffmpeg_lgpl.sh``); dynamically linked and replaceable |
| DirectX Shader Compiler (DXC) | University of Illinois/NCSA | ``dxcompiler.dll``, loaded at run time to translate shaders; licence in ``LICENSE.DXC`` |
| MSVC runtime | Microsoft redistributable | ``vcruntime140*.dll``, ``msvcp140*.dll`` from the build toolchain's redist |
| o1heap | MIT | compiled in (the guest heaps) |
| SIMDe | MIT | compiled in (the guest VMX unit) |
| miniz (Rich Geldreich, RAD Game Tools) | public domain / unlicense | compiled in (the PNG writer of the F8/F9 bug-report capture) |
| Xenia (Ben Vanik) | BSD 3-Clause | the packed-mip layout rule in the renderer follows its ``GetPackedMipOffset``; licence in ``LICENSE.XENIA`` |
| Vulkan loader | Apache 2.0 | NOT bundled - the GPU driver supplies it |
| XenonLive client library (libxlive) | see the XenonLive repository | compiled in: the account, achievements, friends and co-op sessions over the XenonLive service |
| curl (libcurl) | curl licence (MIT-style) | ``libcurl-x64.dll`` beside the executable (curl-for-win); its licence and those of the TLS, HTTP/2, SSH and compression libraries inside it are in ``LICENSE.CURL`` |
"@ | Set-Content -Encoding utf8 (Join-Path $Stage "THIRD_PARTY.md")

# THE GATE THAT RUNS THE STAGED EXE. Every import DLL resolves from the staged
# directory or this fails at process start - the check a dependency listing cannot be
# trusted to make. --smoke also proves the recompiled image inside the binary.
Write-Host "==> gate: --smoke on the STAGED executable"
$smoke = & (Join-Path $Stage "cz_runtime.exe") --smoke 2>&1 | Out-String
Write-Host ($smoke -split "`n" | Select-Object -Last 3 | ForEach-Object { "    $_" })
if ($LASTEXITCODE -ne 0 -or $smoke -notmatch "OK: every generated symbol resolved") {
    Fail "the staged executable did not pass --smoke"
}

Write-Host "==> archive"
$zip = Join-Path $OutDir "$Name-windows-x86_64.zip"
if (Test-Path $zip) { Remove-Item $zip }
# Part 105: the runtime writes cz_runtime.log / cz_diag.txt beside its data root, which
# for the stage IS the stage. --smoke never opens one, but a hand run from the stage
# would, and a zip must never carry someone's log.
foreach ($leftover in @("cz_runtime.log", "cz_runtime.log.1", "cz_diag.txt", "cz_diag.txt.1")) {
    $p = Join-Path $Stage $leftover
    if (Test-Path $p) { Remove-Item $p }
}
Compress-Archive -Path $Stage -DestinationPath $zip
$hash = (Get-FileHash -Algorithm SHA256 $zip).Hash.ToLower()
"$hash  $(Split-Path -Leaf $zip)" | Set-Content -Encoding ascii "$zip.sha256"
$mb = [math]::Round((Get-Item $zip).Length / 1MB)
Write-Host ("    {0}  {1} MB" -f (Split-Path -Leaf $zip), $mb)
Write-Host ("    sha256 {0}" -f $hash)

# Restore the preserved play-copy assets AFTER the zip, so the artifact ships the
# clean skeleton while the staged folder goes back to being the play copy.
if ($keep) {
    Remove-Item -Recurse -Force $stageAssets
    Move-Item $keep $stageAssets
    Write-Host "    play-copy assets restored into the stage (the zip carries the clean skeleton)"
}
Write-Host ""
Write-Host "==> NEXT: the one check this script cannot make - run the staged exe on a"
Write-Host "    machine (or account) without the dev tree and watch the first-run flow."
