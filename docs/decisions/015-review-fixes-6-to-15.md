# 015: Code-review fixes 6–15

Date: 2026-11-22. Requested by the user ("continue with the list").

## Choices worth recording
- **Pass-through re-init in small steps (item 7).** When a monitor appears on HDMI OUT, the session calls `rs_tx_poll_step` instead of the blocking `rs_tx_poll`. The packets are the same and in the same order (a replay test checks this). The differences:
  - the wait for the sink EDID reads 0x96 once per 100 ms check, instead of sleeping inside the frame loop;
  - the 128-byte CEA block is read in pieces of up to 16 reads, one piece per check.
  
  Before, the picture could freeze for about 1 s. In the simulated-card test the longest gap between frames is now under 150 ms. The I²C work deliberately stays on the session's single thread. A separate thread would interleave its command/reply pairs with the frame loop's on the same endpoints.
- **Giving up on a broken libusb event loop (item 10).** Two limits:
  - after 64 failed transfers in a row (not timeouts), the stream ends as an I/O error instead of resubmitting forever;
  - after 100 event-loop failures in a row, the reader stops waiting and returns. Transfers still in flight are then left allocated on purpose: freeing memory libusb may still use is worse than a small leak in a case that should never happen.
  
  Neither limit can be tested without the card.
- **Atomics (item 9).** Three kinds of shared state:
  - **Flags and host settings** (stop, protected, LED/pass-through options, picture, volume and their change counters) use acquire/release atomics.
  - **Counters** use relaxed atomic adds. `rs_session_get_counters` copies each field atomically.
  - **The info line** reads a copy of the mode that is updated under the session mutex.
  
  The ThreadSanitizer build is clean, including a test that moves sliders while streaming.
- **No shared static batches (item 11).** The core's batches are now on the caller's stack (about 14 KB each). `ripsawctl` is single-threaded and keeps its own.
- **X1 withdrawn (item 14).** The allowlist rule, the `ripsawctl x1` command and `scripts/x1-aux-test.sh` were removed. The test now checks that the four packets are refused.
- **59.94 (item 12).** Classification unchanged. Each start now logs the raw CP measurement, so the next session shows the real value against the references. Changing the references without that data would be `GUESSED`.

## Not done
Item 5 (draining a late command reply) waits for the user's OK. It sends nothing new: it's an extra read of the reply endpoint after a timeout. But I said I would ask first.
