# Chuck's close-camera fade: translucent facets (open item 0ac)

The record of the 2026-12-19 investigation, and the tests that are still owed. Open
item 0ac in `docs/open-items.md` points here.

## The report

With the camera close to Chuck (backed against a wall, or forced close in a small
room), Chuck turns partly translucent and flat translucent triangles show around his
jaw, neck and collar. First reported on Windows (RTX 4050 laptop, 1920x1080, MSAA off).
It was first described as zombies, then corrected: it is Chuck. The player's view is that
the original hardware does not show it. That has **not** been checked against a reference.

**Reproduction:** the safehouse bathroom. The room is small enough that the camera is
always close behind Chuck, so the fade starts as soon as he walks in. Any build, any
platform so far.

## What the frame shows

Three F9 captures (`CZ_CAPTURE_KEY`) at that spot. In the clearest one (frame 1833),
Chuck's head and neck are uniformly translucent: the shirt's collar ribbing shows
through the skin of his neck, and the facets at the right of his jaw are his own inner
neck and collar faces seen through the skin. Every triangle is where it belongs. That is
NOT the smear the original 0ac capture (`capture_009604`) described, where parts of the
fade copy streaked off into nothing. **The smear was not reproduced in this
investigation.**

The frame's census names the draws. Chuck's pieces are drawn once each per screen half
(left/right tiles), 10 draws for 5 pieces:

| field | value | meaning |
|---|---|---|
| vs / ps | `716ff2d14e06fa52` / `8452bb656149204e` | the character shader pair |
| `blend` | `07060706` | SRC_ALPHA / ONE_MINUS_SRC_ALPHA, add, colour and alpha |
| `dc` | `00700736` | depth test on, depth WRITE on, LEQUAL, stencil off |
| `cc` | `AA00000C` | alpha test on, GREATER, ref 0; no alpha-to-mask |
| `su` | `00080008` | no culling |
| `mask` | `F` | colour written |

No main-view depth-only draw of those meshes exists in the frame. The only
colour-masked draws of the same vertex buffers (`mask=0`, `dc=00700716`, viewport 512,
scissor 1024x1024) render into the shadow atlas.

## Ruled out (one session each, judged by eye at the bathroom spot)

| arm | turns off | result |
|---|---|---|
| `CZ_VK_CONST_GATHER=0` | the per-shader constant gather | still happens |
| `CZ_VK_NO_STORE_MIRROR=1` | the device-local copy of vertex streams | still happens |
| `CZ_VK_NO_PARALLEL_GUARD=1` | the parallel content guards (serial path) | still happens |

These were item 0ac's three named suspects for "the fade copy gets another draw's data".
None of them is it.

## A prototype that did not help: a depth-only prepass

Theory: a blended closed mesh with depth write and no culling shows whichever of its own
inner faces are drawn before the outer ones, so drawing each such mesh once into depth
only (colour mask empty, blend ONE/ZERO, alpha test kept) and then again with its own
blend under LEQUAL should leave a single clean shell.

Built behind `CZ_VK_FADE_PREPASS=1`, matching draws by STATE (blend `0x07060706`, colour
written, depth test + write, LEQUAL, no stencil), on both the inline and the parallel
replay path, with counters. It engaged (137,916 prepass draws over 1,943 frames, about
**71 a frame**, so this blend state is common in this title and not specific to the
fade) and **changed nothing visible**. The facets are therefore not one piece's own
faces out of order. What remains of that idea is overlap BETWEEN pieces (the head
blended over the shirt), which a per-draw prepass cannot fix: it would need every piece
of the character written to depth before any of them gets colour. The prototype was
discarded and is not in the tree.

## Where the transparency comes from

The fade pixel shader's microcode was extracted from the disc bank and translated with
the runtime's own translator, keeping the HLSL:

```
python3 tools/big_list.py assets/game/data/shaders/deadrisingprologue-ps.big \
    --extract ".po" --out /tmp/discsh
python3 tools/vo_extract_microcode.py /tmp/discsh --gate --out /tmp/discuc
mkdir -p /tmp/one /tmp/oneout /tmp/hlsl
cp /tmp/discuc/ps_8452bb656149204e.ucode /tmp/one/
CZ_TRANSLATE_KEEP_HLSL=/tmp/hlsl ./runtime/build/cz_runtime \
    --translate-shaders /tmp/one /tmp/oneout
```

(`spirv-cross` cannot decompile the cached `.spv`: the bindless sampler arrays and the
physical addressing model defeat both its GLSL and HLSL back ends.)

The output alpha is, with nothing else on the path:

```
r4 = tfetch2D(s0, uv).wxyz          // the piece's diffuse texture; r4.x is its ALPHA
r0.w = pc(1).w * r4.x               // c1.w times texture alpha
...                                 // case 24: r4.x = r0.w
oC0 = r4.yzwx                       // alpha = r4.x
```

(Two branches, taken when `pc(20).x > 0` or `pc(20).z > 0`, skip the multiply and keep
the texture alpha alone; the fade therefore needs both of those at 0.)
No distance, depth or screen-position term touches alpha. So:

* the same shader and blend draw characters every frame (~71 draws), and they look
  opaque away from the camera, so the texture alpha is effectively 1 and **`c1.w` is the
  fade**, a pixel-shader constant the title sets per draw;
* `c1.w` is computed by the title's own CPU code, which runs here as the recompiled
  original, so it should equal the 360's value **for the same camera position**;
* the port's two plausible ways to get it wrong look unlikely: delivering `c1.w` (the
  gather is ruled out above, and the constant path has verifiers) and decoding the texture
  alpha (a broken decode would make characters translucent everywhere, not only up close).

**Working conclusion: the fade is the title's own, and very likely happens on hardware
too. The facets are what blended, overlapping clothing pieces look like.** What is NOT
excluded is a difference in HOW MUCH it fades, for example if the camera ends up closer
to Chuck here than on the 360 (the FOV and widescreen projection patches change the
picture, though they should not move the camera itself).

## Tests owed

1. **A reference.** A real 360, Xenia, or a video of Case Zero with the camera pushed
   close to Chuck, ideally in the safehouse bathroom. Does Chuck fade at all, and is the
   neck/collar showing through? This is the only test that answers "does it happen on
   hardware".
2. **The same spot on another platform.** macOS and Linux run the same renderer with
   different drivers. If one of them looks clean, the cause is platform-side after all.
   Repro, with F9 armed:
   ```
   CZ_VKDRAW=1 CZ_CAPTURE_KEY=~/DR2CZ-troubleshooting/fade-streaks ./runtime/build/cz_runtime
   ```
   Walk into the safehouse bathroom and press F9 (Fn+F9 on many laptops) while Chuck is
   translucent; each press writes `capture_<frame>.ppm`, `.pose` and `capture_f<frame>.census`.
3. **The value of `c1.w` at that spot.** No instrument prints a pixel shader's constants
   per draw today (`CZ_VK_DRAW_PROBE=<vsHash>` prints the VERTEX constants). A probe that
   prints `c1` for draws bound to `ps_8452bb656149204e` would say how far the fade goes
   (0.3? 0.8?) and how it moves with the camera, which is what a reference comparison
   needs. The natural place is beside the existing draw probe in `DoDraw`.
4. **The camera position, if a reference shows a difference.** Compare the `.pose` file's
   view matrix (`tools/pose_read.py`) at the same spot against a reference capture: a
   camera closer to Chuck than on hardware would raise the fade by itself.

## Leftover instrument note

`CZ_VK_DRAW_ID=1` + F9 at 1920x1080 internal produced snapshots in which no pixel decodes
to a valid draw index (`tools/drawid_read.py` reported 0 draws, or values far above the
frame's 1,022). The map was usable at 720p in earlier parts. Either the scene surface's
format or the internal-resolution scaling breaks the encoding; not investigated. Use 720p
internal for a draw-ID capture until that is understood.
