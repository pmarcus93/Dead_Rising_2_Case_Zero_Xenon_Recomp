#!/usr/bin/env python3
"""Take LEADERBOARDS and ACHIEVEMENTS off Case Zero's main menu.

WHY THIS EXISTS
---------------
Both rows are the title's own and neither can do anything here. LEADERBOARDS opens a screen
that only an online service can fill, and no online functionality is planned in this project.
ACHIEVEMENTS asks the console for its own achievements screen (XamShowAchievementsUI), which
does not exist outside an Xbox 360; the import is an honest failure, so the row did nothing.

title.txt (data/frontend/mainmenu.big) is a cFEScreen layout script. The two
blocks are removed, the onUp/onDown focus chain is joined across the gap, and every row below
moves up two slots of the layout's own rhythm. That is safe for the title's code: the name
"Leaderboard" and its hash (9F455B81) are nowhere in the image, "Achievements" is used only
to recognise the action a pressed row raises (ACT:Achievements), and the one function that
moves a row (sub_824D8A00, which hides TrialUnlock on a licensed game) copies TrialUnlock's Y
to ExitToArcade instead of using a number of its own.

The leaderboard screen itself (on_leaderboard.txt), the code behind it and the title's own
awarding of achievements are untouched.

Run AFTER tools/gen_pc_options.py, which writes the overlay's layout.bin. Ported to
runtime/host/overlay_gen.cpp (RewriteTitle), byte-identical: `cz_runtime --gen-overlays` and
`diff -r` is the gate. Change both, and bump kGeneratorVersion, in the same commit.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gen_pc_options import REPO, find_block  # noqa: E402
from patch_coop_menu import PATCHED, SLOT_Y, block_field, patch_archive, update_layout  # noqa: E402

REL = 'data/frontend/mainmenu.big'


def rewrite_title(text):
    lines = text.split('\n')

    def field(name, key, old, new):
        _, o, c = find_block(lines, lambda l: l.strip() == f'cFEButton {name}')
        i = block_field(lines, o, c, key)
        assert lines[i] == f'{key}={old}', f'{name}: {lines[i]} is not the shipped {key}={old}'
        lines[i] = f'{key}={new}'

    field('StartPrologue', 'onDown', '"FOC:Leaderboard"', '"FOC:OptionsPrologue"')
    field('OptionsPrologue', 'onUp', '"FOC:Achievements"', '"FOC:StartPrologue"')
    for name, slot in (('OptionsPrologue', 4), ('TrialUnlock', 5), ('ExitToArcade', 6)):
        field(name, 'Y', SLOT_Y[slot], SLOT_Y[slot - 2])
    for name in ('Leaderboard', 'Achievements'):
        h, _, c = find_block(lines, lambda l: l.strip() == f'cFEButton {name}')
        del lines[h:c + 1]
    out = '\n'.join(lines)
    assert not any(s in out for s in ('Leaderboard', 'OnLeaderBoard', 'Achievements'))
    return out


def main():
    src = os.path.join(REPO, 'assets/game', REL)    # always the package's copy
    done = patch_archive(src, os.path.join(PATCHED, REL), {'title.txt': rewrite_title}, align=4)
    print(done)
    update_layout([REL])


if __name__ == '__main__':
    main()
