#!/usr/bin/env python3
"""Take LEADERBOARDS and ACHIEVEMENTS off Case Zero's pause menu.

WHY THIS EXISTS
---------------
The pause menu carries the same two rows tools/patch_title_menu.py took off the main menu,
and they are as useless there: LEADERBOARDS needs an online service that is not planned in
this project, and ACHIEVEMENTS asks for an Xbox 360 system screen (XamShowAchievementsUI).

igpause_master.txt (data/frontend/ingame.big) is a cFEScreen layout script. The two blocks
are removed, the onUp/onDown focus chain is joined across the gap (Options <-> Quit), and
Quit, the only row below them, moves up to the Leaderboards row's Y. That is safe for the
title's code: it uses the names "Leaderboards" and "Achievements" only to recognise the
action a pressed row raises (sub_82528B48), and to name the leaderboard screen's tutorial
hint. The pause screen's setup (sub_824CEA18) looks up neither.

The layout is 109 KB, so it needs a stream of four LZX chunks. ingame.big is read as a loose
file, where the title decodes those (see lzx_encode_stream in gen_pc_options.py).

Run AFTER tools/gen_pc_options.py, which writes the overlay's layout.bin. Ported to
runtime/host/overlay_gen.cpp (RewritePause), byte-identical: `cz_runtime --gen-overlays` and
`diff -r` is the gate. Change both, and bump kGeneratorVersion, in the same commit.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gen_pc_options import REPO, find_block  # noqa: E402
from patch_coop_menu import PATCHED, block_field, patch_archive, update_layout  # noqa: E402

REL = 'data/frontend/ingame.big'


def rewrite_pause(text):
    lines = text.split('\n')

    def field(name, key, old, new):
        _, o, c = find_block(lines, lambda l: l.strip() == f'cFEButton {name}')
        i = block_field(lines, o, c, key)
        assert lines[i] == f'{key}={old}', f'{name}: {lines[i]} is not the shipped {key}={old}'
        lines[i] = f'{key}={new}'

    field('Options', 'onDown', '"FOC:Leaderboards"', '"FOC:Quit"')
    field('Quit', 'onUp', '"FOC:Achievements"', '"FOC:Options"')
    field('Quit', 'Y', '1.95310', '1.40623')
    for name in ('Leaderboards', 'Achievements'):
        h, _, c = find_block(lines, lambda l: l.strip() == f'cFEButton {name}')
        del lines[h:c + 1]
    out = '\n'.join(lines)
    assert not any(s in out for s in ('Leaderboards', 'Achievements'))
    return out


def main():
    src = os.path.join(REPO, 'assets/game', REL)    # always the package's copy
    done = patch_archive(src, os.path.join(PATCHED, REL), {'igpause_master.txt': rewrite_pause},
                         align=4, multi_chunk=True)
    print(done)
    update_layout([REL])


if __name__ == '__main__':
    main()
