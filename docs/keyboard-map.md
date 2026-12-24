# Changing the keys

Put a file called `kbmap.txt` in the game folder, beside `assets`. It replaces the built-in map
completely, so it needs the full list of `COMMAND_...` lines, not only the ones you change.

Copy the lines from [`runtime/cpu/kbm_default_map.h`](../runtime/cpu/kbm_default_map.h), without
the quotes and the `\n` at the end of each one, then edit the keys.
