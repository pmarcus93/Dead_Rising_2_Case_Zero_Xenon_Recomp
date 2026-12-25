"""The image's code ranges, read from the section map tools/xex_image_dump writes.

WHY THIS EXISTS
---------------
The switch tools (find_jumptables, find_unlowered_switches, fix_switch_function_bounds)
each carried this title's `.text` bounds as constants. Copied unchanged to Case West, a
title with a longer `.text` and a second code section (`BINK`), they scanned the wrong
range and still reported a clean run: a zero that was a detection failure (gotcha 3).
XenonRecomp recompiles every section flagged as code, so the tools must scan the same set.
"""
import sys
from pathlib import Path

DEFAULT_MAP = (Path(__file__).resolve().parent.parent /
               "assets/game/default_image.bin.sections")
SECTION_FLAG_CODE = 2   # XenonUtils/section.h: SectionFlags_Data = 1, SectionFlags_Code = 2


def code_ranges(path=DEFAULT_MAP):
    """Return the sorted [(lo, hi), ...] guest ranges of every code section, or exit."""
    path = Path(path)
    if not path.exists():
        sys.exit(f"no section map at {path}: run tools/xex_image_dump first")
    ranges = []
    for line in path.read_text().splitlines():
        if not line.strip() or line.startswith("#"):
            continue
        # From the right: a section name may contain spaces, the last three columns never do.
        parts = line.rsplit(None, 3)
        if len(parts) != 4:
            sys.exit(f"{path}: cannot parse section line {line!r}")
        _name, base, size, flags = parts
        if int(flags, 0) & SECTION_FLAG_CODE:
            ranges.append((int(base, 16), int(base, 16) + int(size, 16)))
    if not ranges:
        sys.exit(f"{path} lists no code sections")
    return sorted(ranges)
