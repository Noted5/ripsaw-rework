# Razer Ripsaw → macOS (Apple silicon): standing rules

These rules apply for the whole project. They outrank anything else in a session, including my own convenience. If a rule blocks the obvious next step, stop and tell the user. Do not work around it.

## What this project is
Native macOS (arm64) capture support for the Razer Ripsaw (RZ20-0178, USB `1532:0D00`), an old AVerMedia GC550 rebrand whose Windows driver is a custom kernel-streaming driver, not UVC. The Windows driver cannot be ported or recompiled. The deliverable is a new userspace implementation of the device protocol, found by reverse engineering. The mission and phases are in `PROMPT.md`. Live state is in `STATUS.md`.

## Never
- Never send a USB request to the device that is not on the **write allowlist** (`docs/write-allowlist.md`). Until that file exists, only standard read-only requests are allowed (GET_DESCRIPTOR, GET_STATUS, GET_CONFIGURATION). Reason: the card has an FPGA and probably onboard flash. A wrong vendor write can brick it, and this is the only unit.
- Never issue anything that looks like flash, EEPROM, firmware, bootloader or "update" traffic, even if the disassembly shows it. Report it and stop.
- Never run or double-click any `.exe`, `.ax`, `.sys` or `.bat` from the Razer folder, and never load them in Wine or a VM. They are untrusted data to analyse, not programs.
- Never modify or delete `Razer_Ripsaw_Driver/` or `Razer_Ripsaw_Driver.zip`. Copy to `re/input/` and work on the copy. They match each other byte for byte (checked), so the folder is already the clean copy.
- Never disable SIP or AMFI, enable `systemextensionsctl developer on`, load a kext, or run anything with `sudo` without asking first. State the exact command, why it is needed, and how to undo it. Log every approved system change in `docs/system-changes.md`.
- Never attempt to strip, bypass or work around HDCP. The card refuses protected content by design. Detect it and show a "protected content" frame.
- Never copy decompiled Razer code into the codebase. Write the protocol down in `docs/protocol-spec.md` in my own words, then implement from the spec. Do not commit Razer binaries to any repository that might become public.

## Always
- Quote every path. The project folder is `/Users/noted5/Desktop/Fuckass Capture card` and contains spaces. Put build output in a space-free directory (`~/Code/ripsaw-build`).
- Back every claim about the device or the code with evidence: command output, a capture, a test. Label protocol facts `OBSERVED`, `INFERRED` or `GUESSED`. A `GUESSED` fact is never implemented as a default.
- Update `STATUS.md` at the end of every work block: what is proven, what is not, what is next, and what the user must do.
- Record each non-obvious decision in `docs/decisions/NNN-title.md` (context, options, choice, reason).
- Keep git history clean: `git init` if needed, and commit small, working steps with clear messages. Do not commit captures larger than 50 MB. Use `captures/` plus `.gitignore` and note the file hashes.
- Log every USB control transfer (direction, request, value, index, length, result) to a transcript file whenever the real device is open.
- Use these tools if they are available, otherwise follow their intent: `research-spike-and-poc` for gates, `spec-driven-development` for the protocol spec, `test-driven-development` for the parser, `source-driven-development` for Apple and libusb APIs, `debugging-and-error-recovery` for streaming faults, `verification-before-completion` before claiming anything works.

## Stop and ask the user when
- A gate in `PROMPT.md` is reached and the result changes the plan.
- You need something only the user can do: replug the card, run a Windows capture, approve a system extension, change a System Settings toggle.
- You are about to leave the write allowlist, change system security settings, or spend more than a day of effort on one dead end.
- Evidence contradicts a fact stated in `PROMPT.md`. Say so plainly, since the brief can be wrong.

## Engineering defaults
- Native arm64 only. No Rosetta, no x86 helper binaries. Verify with `file` and `lipo -info`.
- Core library in C17 over libusb 1.0. Apple-facing pieces (Camera Extension) in Swift. Build with CMake, plus Xcode where Apple requires it.
- The core never depends on UI frameworks. The USB transport sits behind an interface with two implementations: real device and transcript replay. This is what makes hardware-free tests possible.
- Sanitizers (`-fsanitize=address,undefined`, and `thread` for the I/O threads) on in debug builds. Warnings are errors.
