# 019: Status screens drawn natively, with drifting shapes at 60 fps (2026-11-25)

## Context
The user didn't like the old status screens: a pixel font in a hard banner, drawn into UYVY by `src/core/screens.c`. They asked for something soft and easy to read, with no pixel font and with smoothed corners. Mockups went through several rounds (`docs/design/status-screens-mockup.html`, published as the "Ripsaw status screens" artifact). The user's choices:
- direction C (open layout, no card, large icon tile) with A's colour glow, softened twice;
- a "shapes" background pattern, 32 shapes after one round at 42;
- motion that is "more prominent, but not too much", at 60 fps.

Mobbin (screen references) needed a paid plan, so the rules came from Arc's design and copy guides instead: concentric radii, weights 400/500, sentence case, colour only on the status mark.

## Options
1. Keep drawing in the core into UYVY. This needs a font rasteriser and anti-aliased curves in plain C, and the core must not depend on UI frameworks.
2. Pre-rendered images bundled with the plugin. Then the detected mode can't appear on the screen, and animation needs many frames.
3. **Draw in the plugin with CoreGraphics and CoreText (chosen).** The plugin is the Apple-facing part, so it may use Apple frameworks. That gives the system font (SF Pro), real anti-aliasing, gradients and squircle paths.

## Choice
- `plugins/obs-ripsaw/src/screen-render.c` draws the still layer (background, glow, halo, icon tile, icon, text, mode chip) once per screen. For each frame it copies that layer and draws the 32 shapes on top, plus the spinner on the starting screen. The shape layout and motion are identical to the mockup's generator (same seed and rules): up to about 26 px of drift, 16° of turn and 6 % of swell, with an eased 5–9 s cycle per shape.
- A render thread in the plugin produces BGRA frames at 60 fps, only while a status screen is wanted; it idles otherwise. `video_tick` picks the screen. A mutex orders screen frames against card frames: the screen stops before the first card frame and never draws after it.
- Protected content now shows the native screen too. While protected, the session's generated UYVY frame is dropped (unless status screens are turned off in the settings).
- `src/core/screens.c` stays for the core's own protected frame and its tests.

## Check
`render-screens` (plugin build) renders each screen to PNG and checks it. It confirms 32 shapes, a dark background, a bright title row, opaque pixels, animation (different times differ, the same time repeats), a still middle, and a frame time under 8 ms. Measured: 1.2 ms per frame. In OBS the "No signal" screen showed and moved. OBS's own meter read 2.4 % CPU at 60/60 fps.
