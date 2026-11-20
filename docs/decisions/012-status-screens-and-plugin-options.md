# 012: Own status screens and plugin options

## Context
The Windows driver shows four 640×480 bitmaps when it has no usable picture: No Signal, Signal Out of Range, Connecting… (HDCP handshake) and Copy Protected Content. The user asked for screens with the same information. Until now, our plugin showed black and libripsaw had only a text-only "PROTECTED CONTENT" frame.

## Options
1. Ship Razer's bitmaps. Rejected: they are Razer's artwork. Project rule: no Razer files in the code base.
2. Draw our own screens in code. Chosen.
3. Use OBS text sources. Rejected: they need user setup, and other apps using libripsaw would not get them.

## Choice
`src/core/screens.c` draws UYVY screens in BT.709 full range with an own 5×7 font: a dark background, a rounded panel, a coloured accent bar and icon, a title and up to three help lines. There are five screens: NO SIGNAL, SIGNAL OUT OF RANGE (with the detected mode, e.g. "Input: 1920x1080i 60 Hz"), CONNECTING..., PROTECTED CONTENT and CARD NOT FOUND (an extra the Windows driver has no bitmap for).

libripsaw reports why there is no picture (`rs_session_input`). The OBS plugin shows the matching screen once the last real frame is more than 3 s old (short stalls keep the last frame). The protected-content frame is still generated inside libripsaw, so encrypted pictures never reach the host.

Plugin options added; none needs a new card command:
- Card LED shows status. When off, the LED is dark (the already-approved L2 "off" preset).
- Show status screens. When off, the picture is blanked instead.
- Hold the last frame during short stalls.
- Keep the HDMI OUT pass-through running (monitor hot-plug supervision).

Card-side picture adjustment (brightness, contrast, saturation) needs new register writes and is proposed separately (`docs/batches/S1-picture-adjust.md`).

## Reason
This gives the same information as the Windows driver without its artwork, works the same for any libripsaw host, and keeps the HDCP rule enforced in the library.
