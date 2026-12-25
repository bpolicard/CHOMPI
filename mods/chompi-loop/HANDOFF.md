# CHOMPI LOOP handoff (Dec 24, 2026)

Read this, then `README.md` (behaviour, file map, limitations), then the source.
This replaces `claude/handoff.md` and `claude/update-4/`, which are obsolete.

## Project
Fork of Chase Bliss CHOMPI's TEMPO firmware: a polyphonic note looper replaces the
arpeggiator. Repo `bpolicard/CHOMPI`, branch `main`.
- Mod: `mods/chompi-loop/src/`. Same-named files replace stock ones at build time.
- Stock: `firmware/chompi-tempo/code/src/`. Don't edit it.
- CI: `.github/workflows/build-chompi-loop.yml` (host tests, then GCC 13.3 build).
- Bootloader: `firmware/chompi-bootloader-v6.4-beta/`, `build-chompi-bootloader.yml`.

## Working with this user
- Send COMPLETE files, never fragments. A few files at a time.
- Be direct and brief. Agree on the design before large changes.
- They paste into a GitHub Codespace, commit, then send the memory table or first `error:`.
- Their Mac has no admin rights or Homebrew. No multimeter.
- Incognito chats can't save to the Project.

## Status
| Item | State |
|---|---|
| Update 5, two loops, layers | Hardware-tested |
| Song time, Play hold, A/B slots, card saving | Hardware-tested |
| Slot bank fix, view stays on recall | Built; hardware result not reported |
| Tempo in slots, CHOMPI + Play readout | Code sent; build and test not reported |
| README for update 6 | Written; confirm it's committed |

Last measured: SRAM_EXEC 256,028 / 288,768 B; SRAM 211,736 / 235,520 B (before the
tempo work). Worst audio load: 10-11 of 15 keys on the load meter, measured before the
interface code moved to `-Os`.

## Do first
1. Confirm the latest push built and which commit is on the card. A failed push once
   caused days of debugging stale firmware. Orange keys 1-4 mean update 6, but not
   which update-6 build.
2. **Fix `CopyLoopSlots` in `MenuPage.h`.** It copies `bank[]` unchanged. After the
   copy, any `dst.bank[l]` equal to `from` must become `to`. Slots already copied on
   the card keep the wrong bank until re-saved.
3. Resolve the duplicate tests: `src/test_loopcore.cpp` and `src/tests/test_loopcore.cpp`.
   A CI log showed `LOOPER_TEST` using the first. The current version has 34 tests; look
   for "-- StartAt" in the log to confirm it ran.
4. Run the README testing checklist.

## Check these (found by reading, not reproduced)
- Volume: the knob applies its value squared, but preset and slot recall apply it
  unsquared. A recalled loop may be louder than when saved.
- Clearing a loop, then switching slots, updates the old slot's settings but keeps its
  old notes, because `SaveSlot` skips an empty loop.
- `RequestWrite` / `RequestErase` change shared bit masks from both the main loop and
  the audio callback without a lock. Low risk.

## Invariants
- 768 units per beat, 4/4 only. Clock tempo values are 2 x BPM (160-480).
- Positions are in beats. Note lengths are in microseconds ON PURPOSE.
- Engine code = engine | layer << 1. Layer-2 key ids add 1000.
- In Slice, `nn` = slice + 1.
- The reference loop is the one that played FIRST, not the longest.
- A/B always means layer 1's bank. A recall swaps both layers.
- `LoopSlot` is the file format. Version 2; `tempo_x2` = 0 means no tempo saved. Any
  layout change needs a new version and a converter.
- UI changes reach the looper through its FIFO. Loop files are accessed only from
  `SDCallback`.
- `chompi_main.cpp` include order matters: audio code at `-O3`, the rest at `-Os`.
- Keep `hw.usb_sw.Write(false)` before the AutoDPDM write in `main()`.

## Device history
The unit stopped booting in Nov 2026. Installing bootloader v6.4 fixed it. Corrupted
QSPI state under v6.2 is the likely cause, not proven. Keep
`chompi_bootloader_v62_backup.bin`. Never flash application firmware to `0x08000000`.
On this Mac, `system_profiler SPUSBDataType` shows nothing; use `chompi_probe.html`.

## Next (not designed yet unless noted)
- Undo to an original: the user has a method in mind; ask.
- Clear gestures. Proposed: CHOMPI + Loop hold clears the current layer or engine, adding
  Play clears everything.
- Effects on the reserved black keys: one held, three latched, two meta controls.
- Low-battery start-up guard in a forked `hardware.h`.