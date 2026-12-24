# 024: Status screens on Windows: a small software renderer (2026-12-24)

## Context
The status screens (decision 019) are drawn with CoreGraphics and CoreText, which exist only on macOS. Windows needs the same screens: same layout, same 32 drifting shapes, 60 fps.

## Options
1. **Direct2D and DirectWrite.** COM interfaces from C, a second copy of all drawing code, and it can only be tested on Windows.
2. **GDI+.** Also a second copy of the drawing code.
3. **Keep one `screen-render.c` and supply the few CoreGraphics calls it uses** from a small software renderer (chosen).

## Choice
- `cg-soft.{h,c}` implements only the calls `screen-render.c` makes: transforms, anti-aliased fill and stroke with round caps and joins, one clip path, linear and radial gradients. It is written from the documented behaviour of the public API. The still layer is drawn with full precision and rounded to 8 bits once, with error diffusion, so the faint gradients show no bands.
- `text-win.c` reads the glyph outlines of **Segoe UI** (the Windows system font) through GDI and fills them like any other path. The Mac keeps its own system font.
- The Mac build still uses CoreGraphics; its drawing code didn't change.
- The plugin links against import libraries made from `windows/*.def`, which list the OBS functions it uses. So building needs OBS's headers but no OBS program files. The headers stay at 33.0.1, as on the Mac: OBS refuses plugins built for a newer version than itself.

## Corrected the same day: the first version showed checkered dots
The user saw a grainy, checkered background on the "No signal" screen in OBS. Each gradient was dithered on its own with a regular 8 x 8 pattern, so the patterns added up to a grid of almost 3 brightness levels, and OBS's scaled preview made it coarser. Now everything is rounded once and irregularly. `render-screens` measures the repeating pattern in the background: about 2.9 levels before, 0.12 to 0.19 now on the PC, at most 0.6 allowed. (Its first version measured a spot with text in it, which only Windows draws, so it failed there by mistake.)

## Limits
- Segoe UI is wider or narrower than the Mac's font in places, so line lengths differ a little.
- Linux draws everything except the text.

## Check
- Linux: `render-screens` passes its 21 checks with ASan/UBSan (the text check is skipped there). 1.7 ms per frame without sanitizers. The "No signal" picture was looked at.
- Windows (the user's PC, 2026-12-24): all 26 checks pass, text included, at 1.05 ms per frame. The "Unsupported video mode" picture was looked at: text, icon and mode chip are right.
