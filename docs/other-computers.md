# Working on this project from another computer

The project lives in a **private** GitHub repository. Each computer has its own copy (a "clone"). You pull to get the latest work and push to send yours. Always pull before you start and push when you stop, so the copies don't drift apart.

## What is in the repository, and what isn't
**In it:** all source code, tests, scripts, docs, decisions, STATUS.md and the USB transcripts in `captures/`.

**Not in it** (`.gitignore`), so it never goes to GitHub:
- **The Razer driver package and anything taken from it:** `Razer_Ripsaw_Driver/`, `re/input/`, `re/extracted/`, the Ghidra project.
  - The plugin doesn't need them: it uses its own "Ripsaw rework" EDID.
  - Only reverse-engineering work needs them. Copy them yourself, privately, if you need them.
- **Build output and downloaded headers** in `~/Code/ripsaw-build`. `scripts/setup-mac.sh` recreates them.
- **Large raw captures and frames** (`captures/raw/`, `*.yuv`, `*.bin`).

**Keep the repository private.** Some older transcripts in `captures/transcripts/` contain the Razer EDID bytes (as USB writes) and the card's serial number. Before the repository could ever go public, those have to be removed from the whole history (see CLAUDE.md).

## Another Mac (Apple silicon): everything works
```bash
git clone https://github.com/Noted5/ripsaw-rework.git ~/Code/ripsaw
cd ~/Code/ripsaw
scripts/setup-mac.sh
```
1. **`setup-mac.sh`** installs cmake, pkg-config and libusb with Homebrew. It downloads the OBS 33.0.1 and SIMDe headers into `~/Code/ripsaw-build`, then builds and runs the tests.
2. **Then:**
   - `scripts/install-obs-plugin.sh` installs the plugin (quit OBS first);
   - `scripts/install-led-agent.sh` installs the LED helper (optional).
3. **Optional:** plug in the card and run `~/Code/ripsaw-build/main/ripsawctl session 10`.

## Windows PC: edit, plan and review; no build yet
On Windows you can:
- edit code, docs and STATUS;
- read logs and transcripts;
- plan and review;
- run Claude Code on the repository.

You can't, yet:
- build or test the core;
- use the card.

**Why not:** the core uses macOS-only pieces (CommonCrypto for SHA-256, IOKit sleep prevention, `clock_gettime_nsec_np`), and the plugin builds against the Mac OBS. Making the core portable is the first step of the planned Windows and Linux port.

**Setup:**
1. Install Git for Windows (git-scm.com).
2. `git clone https://github.com/Noted5/ripsaw-rework.git`
3. Run `git config core.autocrlf input` in the clone, so line endings stay as they are on the Mac. The scripts must keep LF endings.

## Daily routine (any computer)
```bash
git pull            # before you start
# ... work ...
git add -A
git commit -m "what changed"
git push            # when you stop
```
If `git pull` says the copies have diverged, someone pushed from the other computer in the meantime. Run `git pull --rebase`, then push.
