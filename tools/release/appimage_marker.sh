# shellcheck shell=sh
# Put an AppImage somewhere the checks can START it, on an engine that may be unable to.
# Sourced by tools/release_package_appimage.sh, and inside the container by the gate
# (tools/release_gate_clean_container.sh), whose shell may be dash: hence plain sh.
#
# WHY IT EXISTS. A type-2 AppImage carries the bytes "AI\x02" at offset 8 of its ELF header,
# in padding that Linux ignores. Docker on an Apple Silicon Mac starts x86-64 programs
# through a kernel rule that compares that padding with zero, so an AppImage is refused with
# "Exec format error" (126) before its first instruction. The file is fine; the engine
# cannot start it. The shipped file must keep the bytes: desktop tools recognise it by them.
#
# So the ENGINE is asked first, with a program that is known to work: a copy of this
# container's own shell, plain and then with the three bytes added. The AppImage plays no
# part in that answer, so a broken AppImage can never excuse itself. Only if the shell ran
# plain and not marked is the test copy given zeros there, and then putting the three bytes
# back must give the original's SHA-256, which proves that nothing else differs.

# shellcheck disable=SC2059  # $2 is an octal escape for printf to read
appimage_put() { printf "$2" | dd of="$1" bs=1 seek=8 conv=notrunc 2>/dev/null; }
appimage_sha() { sha256sum "$1" | cut -d' ' -f1; }
# Through bash: given a file the kernel refuses, dash would read it as a script instead.
appimage_probe() { [ "$(bash -c '"$1" -c "echo ran"' probe "$1" 2>/dev/null)" = ran ]; }

# $1 = the AppImage as shipped (only read), $2 = where the copy to start goes.
appimage_test_copy() {
    [ "$(od -An -tx1 -j8 -N3 "$1" | tr -d ' \n')" = 414902 ] \
        || { echo "    $1 has no type-2 AppImage marker (bytes 41 49 02 at offset 8)"; return 1; }
    cp "$1" "$2" && chmod +x "$2" || return 1

    cp "$(readlink -f /bin/sh)" "$2.probe" && chmod +x "$2.probe" || return 1
    appimage_probe "$2.probe" || { echo "    the marker probe cannot run here at all"; return 1; }
    appimage_put "$2.probe" 'AI\002'
    if appimage_probe "$2.probe"; then
        rm -f "$2.probe"
        echo "    this engine starts files with the AppImage marker: testing the file as shipped"
        return 0
    fi

    appimage_put "$2" '\000\000\000'
    cp "$2" "$2.probe"
    appimage_put "$2.probe" 'AI\002'
    if [ "$(appimage_sha "$2.probe")" != "$(appimage_sha "$1")" ] \
       || [ "$(appimage_sha "$2")" = "$(appimage_sha "$1")" ]; then
        rm -f "$2.probe"
        echo "    the test copy differs from the AppImage in more than its marker"
        return 1
    fi
    rm -f "$2.probe"
    echo "    NOTE: this engine cannot start any file with the AppImage marker (bytes 8 to 10)."
    echo "    TESTING A COPY with those three bytes zeroed. Putting them back gives the shipped"
    echo "    file's SHA-256, so nothing else differs. The shipped file itself was not started."
}
