# CHOMPI LOOP — update 6: two loops, song time, layers, loop slots on the card

A standalone firmware based on TEMPO. TEMPO's arpeggiator is replaced by a polyphonic,
quantized note-event looper that follows the internal clock or MIDI clock. Each engine
(Chroma and Slice) has its own loop. A loop records *notes* (which key, when, how long it
was held), not audio, so samples are retriggered fresh on every pass and tempo changes
never alter pitch. A step view shows and edits the loop on the keys. Each engine can
play two sample banks at once (layers), and every bank has two loop slots, A and B,
saved on the SD card with their sound and tempo.

`chompi-loop` is a placeholder name. Rename the folder and `.bin` to whatever you like.

## Getting the .bin

The firmware is built in the cloud by GitHub Actions in your fork. The workflow takes
stock TEMPO from `firmware/chompi-tempo`, copies every file in `mods/chompi-loop/src`
on top (a file with the same name as a stock file replaces it for the build), runs the
looper's host tests, builds with GCC 13.3, and offers `CHOMPI_LOOP.bin` for download.

To change the mod, edit or replace files in `mods/chompi-loop/src` and commit; a new
build starts automatically. Check that the push actually reached GitHub (the commit
shows on the repo page and an Actions run starts) before testing a new build.

**Build signature:** for 3 seconds after the boot rainbow, white keys 1–4 light
**orange**. That's update 6. If they don't, the card isn't running this build.

## SD card

Use your existing TEMPO-style card. Remove the current `.bin` (keep a copy on your
computer) and add `CHOMPI_LOOP.bin`; only one `.bin` can be on the card. The
`chromatic`, `slice` and `buffer` folders, `presets.json` and `options.json` stay as
they are. To go back, swap the `.bin`.

The firmware adds:

- four entries to `options.json` on first boot (see below; stock TEMPO ignores them);
- a `LOOPS` folder with one small file per saved loop slot (see *Loop slots*).

Stock TEMPO ignores both, so the card still works with TEMPO.

## The two engines' loops and song time

Chroma and Slice each have their own loop, with its own length, overdub, undo and
step-view edits. The CHOMPI / Loop gestures and the step view act on the engine you're
on; the Loop LED shows that engine's loop.

**Song time** keeps the two loops in a fixed relationship:

- The loop that was playing first is the **reference**: its beat 1 is the top of song
  time.
- Start a loop on the other engine while the reference plays, and its first note snaps
  to the nearest beat of the reference. The point where it came in is remembered as its
  **offset** inside the reference loop (for example "the top of the reference's bar 2").
- On **Play**, the reference starts from its top and the other loop comes in at its
  offset, from its own top. After that both loop freely (lengths that don't divide
  evenly drift against each other as polyrhythms do), and every restart lines them up
  the same way again.
- Clear the reference and the other loop becomes the reference, with no jump in what
  you hear.
- With nothing else playing, a first note is beat 1 and realigns the internal clock, as
  before. Joining a reference loop never moves the clock.

## Controls

Mode switch **down** (the CHOMPI key is shift). "Tap" = released within 0.4 s with no
other key or knob touched.

| Gesture | Action |
|---|---|
| CHOMPI tap, no loop | Arm this engine's loop (Loop LED blinks red). |
| CHOMPI tap, armed | Disarm. |
| First note while armed | Loop starts; that note is beat 1 (or snaps to the reference's nearest beat). Starts the transport if it was stopped. |
| CHOMPI tap while recording | Close, rounded to the nearest bar (measured from when you pressed). |
| CHOMPI tap while playing | Overdub on / off (Loop LED pink). Length never changes. |
| CHOMPI + Loop, tap | Undo this engine's most recent recording pass or step edit (undoing the first take clears). |
| CHOMPI + Loop, hold 1 s | Clear this engine's loop. |
| **Play, tap** | Start / stop both engines (on release). From stopped, song time starts at the reference's top. Sends MIDI Start / Stop in internal-clock mode (per the transport option). |
| **Play, hold 1 s** | Start / stop **only the engine you're on**. Stopping the last running engine stops the transport. Starting one from silence starts it from its own top, with song time set so the other engine comes in aligned later. |
| Play + Loop, hold 1 s | Switch between the key view and the **step view** (either order). |
| **CHOMPI + Play, hold** | **Tempo readout** on the white keys (see below). Doesn't touch the transport. |
| **CHOMPI + A / B, tap** | Switch to that loop slot of layer 1's bank (see *Loop slots*). |
| **CHOMPI + A / B, hold 1 s** | Save the loop, its sound and the tempo into that slot, and to the card. |
| CHOMPI + white key | Pick a sample bank for the layer in view (in the step view, see *Layers*). |
| Press + turn Tempo | Scroll the quantize grid: 1/4, 1/4T, 1/8, 1/8T, 1/16, 1/16T, 1/32, 1/32T, off. |
| CHOMPI + turn Tempo | Hop to the nearest straight / triplet grid just above or below, and back. |
| Pitch knob | Chroma: transposes the keys in fifths and fourths; the loop keeps its pitch. Slice: steps the sample's pitch. |
| CHOMPI + Pitch | Chroma: steps the sample's pitch (loop and keys re-pitch together). Slice: continuous pitch. |
| Slice, key view: leftmost / rightmost black key | Slide the 15 white keys over the 16 slices. |
| Hold the volume knob | Load meter on the white keys (see below). A quick press-and-release still switches the knob's page. |

Mode switch **up**: the CHOMPI key records audio samples exactly as in TEMPO.

### Tempo readout

Hold CHOMPI + Play. The tempo, rounded to whole BPM, is shown one digit at a time, in
order: the digit's white key lights (key 1 = 1 … key 9 = 9, **key 10 = 0**), and it
flashes once for the first digit, twice for the second, three times for the third.
125 BPM: key 1 once, key 2 twice, key 5 three times. 95 BPM: key 9 once, key 5 twice.
After a pause it repeats while you hold, re-reading the tempo each time, so tap-tempo
changes show up. TEMPO's clock runs in half-BPM steps, so 97.5 shows as 98.

### LEDs

- **Play:** teal = the engine you're on is playing; dim teal = only the other engine is
  playing; off = stopped. White / dim white in the step view.
- **Loop:** this engine's loop. Blinking red = armed, red = recording, pink = overdub,
  green = playing (dim when this engine is stopped), blinking yellow = note memory full.
- **Tempo LEDs:** right = the beat, always green, pulsing while the transport runs; left
  = the quantize grid in its colour, pulsing at its rate. Both dim when stopped.
- **Shift menu A / B:** bright yellow = the slot you're in on layer 1's bank; dim yellow =
  a slot that holds a loop; off = empty; green flashes = just saved.
- **Shift menu white keys:** as in TEMPO, plus a bank waiting to take over a layer
  (see *Layers*) blinks white.

### Grid colours

Every quantize grid has a colour; a note keeps the colour of the grid it was played or
placed on. Red is reserved for the playhead.

| 1/4 | 1/4T | 1/8 | 1/8T | 1/16 | 1/16T | 1/32 | 1/32T | off |
|---|---|---|---|---|---|---|---|---|
| green | teal | blue | purple | white | pink | orange | yellow | dim white |

Key view: a key the loop plays lights in its note's grid colour; a key you play lights
white. For 1.5 s after a grid change, white keys 1–9 show the grids in their colours
(bright = in use, medium = the scrolled-to grid while hopped away, dim = others).

## Layers

Each engine can play **two sample banks at once**. A layer is a bank plus its own sound:
sample start / end, envelope, pitch, loop / sustain, volume, pan, filter and reducer.
The two layers share the engine's 8 voices (the oldest note is cut when a ninth starts)
and the delay / reverb / compressor.

- One layer is **in view**: the knobs edit it, the keys play it, new notes go to it, and
  the step view shows its notes.
- In the **step view**, the **3rd black key from the right** shows layer 1 and the **2nd
  from the right** layer 2. The layer in view is white; the other is dim white if it has
  a bank, dark if not. Press a lit one to switch; each layer's knob values come back.
- **Picking a bank** (CHOMPI + white key):
  - Key view: replaces the layer in view immediately (its notes switch with it), as in
    TEMPO.
  - Step view, layer in view has no notes: replaces it.
  - Step view, layer 2 is empty: the bank goes to layer 2, which comes into view.
  - Step view, both layers in use: the bank **waits** (its key blinks in the shift menu)
    and takes over the layer in view, notes and all, the next time you play or place a
    note on that engine. Picking the bank the layer already plays cancels it.
- At power-on each engine has one layer; layer 2 comes into use the first time it gets a
  bank.

## Loop slots

Every sample bank of each engine has two loop slots, **A** and **B** (TEMPO's snapshot
keys). The A / B keys always refer to the bank **layer 1** plays, whichever layer is in
view.

A slot holds the engine's whole loop (both layers' notes) and the sound it was saved
with: each layer's bank and knob values, the Chroma transpose, the effects (magic knob,
magic mix, randomness, feedback, compressor), the tempo, and its offset against the
reference loop.

- **Tap A or B:** switch to that slot.
  - The loop you leave is kept in its slot for the session (until power-off) — only a
    hold writes it to the card.
  - A slot with a loop is recalled with its sound, both layers' banks and its tempo, and
    drops in where song time puts it (counting down if its entry hasn't come yet in this
    reference pass). The layer in view stays where it is, unless the slot doesn't use it,
    in which case the view moves to layer 1.
  - An empty slot starts as a **copy of what's playing**, so nothing changes in what you
    hear; edit from there.
- **Hold A or B for 1 s:** save the current loop, sound and tempo into that slot, and to
  the card. Its key flashes green.
- **Tempo:** recalling a slot sets the tempo it was saved at, on the internal clock only
  (with MIDI clock the incoming clock decides). Tempo is global, so this also changes the
  tempo of the other engine's loop. Slots saved before tempos were stored keep the
  current tempo.
- **Bank save and copy** (shift menu) carry the source bank's two slots to the
  destination; **erase** clears them. Copying between Chroma and Slice leaves slots
  alone (a Chroma loop means nothing to Slice).
- **On the card:** one file per slot in `LOOPS`, e.g. `LOOPS/C03A.LOP` = Chroma, bank 3,
  slot A (`S` for Slice). Files are read back at boot, once the samples have loaded, and
  written / deleted in the background from TEMPO's SD timer. Version-1 files (update 6
  before the bank fix) are converted at boot and rewritten; slots that had been saved
  with layer 2 in view stay filed under layer 2's bank (their banks recall correctly).
  Files that don't match the expected format are skipped, so a format change can't load
  garbage.

## Step view

Hold Play + Loop for a second to switch the keys from playing notes to showing and
editing the current engine's loop (layer in view); the same hold switches back.

- **The window:** the 15 white keys are 15 consecutive steps of the current grid (1/16
  when the grid is off). Notes light in their grid colour, the playhead is red. A bar is
  always 4/4: 4 steps at 1/4, 16 at 1/16, 24 at 1/16T, 48 at 1/32T.
- **Moving:** the rightmost black key moves forward, the leftmost back. Green = reveal
  the rest of this bar; purple = next / previous bar; red (forward, at the loop's end) =
  append empty bars to fill the window (4 at 1/4, 3 at 1/4T, 2 at 1/8 and 1/8T, 1 at
  1/16 and finer); dark = nothing that way.
- **Dormant bars:** appended bars aren't part of the loop until a note lands in one;
  then the loop grows to include it. Unused ones disappear when you navigate back out or
  leave the view; undoing the note that grew the loop shrinks it again.
- **Following:** when the playhead leaves the window, the window follows it, except for
  1.5 s after you navigate. The playhead shown is the current engine's own.
- **Programming:** press a dark white key to place a note at that step (one step long);
  press a lit one to erase the step's notes (layer in view only). Each press is its own
  undo layer. The keys held when the view opened are what presses place (a chord if
  several); with none held, each press places a random white key's note. Chroma notes
  take the current transpose; Slice notes their slice at the current slot window.
- **No loop yet:** the first note you place creates a loop long enough to fill the
  window. If the other engine's reference loop is playing, the new loop joins it on a
  bar line.
- Switching engines in the step view shows the other engine's loop (its dormant bars
  are dropped). The other middle black keys are reserved and do nothing.

## Other behaviour

**Live quantize** (on by default): while a loop runs, a note you play waits for the next
line of the current grid before it sounds, and is recorded there. Notes sound right away
on a line, with the transport stopped, with no loop, or with the grid off.

**Note lengths** are kept in real time, exactly as held, at any tempo. This is
deliberate: a sample is never cut shorter than you played it. A loop played much faster
gets smoother (notes overlap more); slower, more detached. Note *positions* are in beats,
so the rhythm always scales with the tempo.

**Chroma key transpose:** the plain pitch knob moves the keys in fifths and fourths
(0, +7, +12 …; 0, −5, −12 …), four detents a step, up to four octaves. Only notes played
or placed afterwards are affected. Looped notes light the key that plays their pitch
now. The pitch knob's LED shows it (yellow→red up, blue→purple down); pressing the knob
in the shift menu resets it. Saved with presets and loop slots.

**Slice slot window:** the sample is cut into 16 slices; the 15 white keys show 15 of
them. The end black keys slide the keyboard one slice; the one with somewhere to go
glows dim purple. A note remembers its slice, so moving the window never changes the
loop; looped notes light the key that plays their slice now.

**MIDI:** incoming notes are recorded (on the layer in view) and live-quantized.
Played and looped notes are sent to MIDI out; notes that came in over MIDI aren't
echoed. In external-clock mode, MIDI Start restarts song time on the first clock tick and
MIDI Stop pauses (when the transport-in option allows); a new loop's first note snaps to
the incoming clock's nearest beat.

**Load meter:** hold the volume knob; the white keys show the longest audio block of the
last second as a bar (one key per 1/15 of the 500 µs budget; keys 1–9 green, 10–12
yellow, 13–15 red). Measured worst case with both layers on both engines and heavy
effects: 10–11 keys. Past that the audio still keeps time; key handling slows first.

### options.json

| Name | Values | Default |
|---|---|---|
| `Loop Quantize Grid` | grid at power-on, in notes per whole note: 4, 6 (1/4T), 8, 12 (1/8T), 16, 24 (1/16T), 32, 48 (1/32T), or 0 = off | 16 |
| `Loop Quantize Strength` | 0–100 (%): how far each note start is pulled toward the grid | 100 |
| `Loop Live Quantize` | `true`: notes you play wait for the next grid line and are recorded there. `false`: notes sound at once; timing is pulled to the grid on playback | `true` |
| `MIDI Note Out` | `false`: no note on / off on MIDI out (clock, Start / Stop and CCs unaffected) | `true` |

TEMPO's `Pitch Quantize In Shift Menu` is still read and written but has no effect.

## Testing checklist

Send back the memory table (or the first `error:` line) from the "Build the firmware"
step, and:

- Boot: orange keys 1–4 after the rainbow. Saved slots show on their banks' A / B LEDs.
- Song time: a 1-bar Chroma loop started partway through a 2-bar Slice loop comes back in
  at the same point after stop / start; its first note landed on a Slice beat.
- Play hold: stops / starts just the engine you're on; the Play LED goes dim teal for the
  stopped engine.
- Layers: a second bank picked in the step view plays alongside the first; knobs follow
  the layer in view; a third bank waits and then takes over.
- Slots: empty slot = copy (nothing changes); switching A / B keeps both versions; hold
  saves (green flash); recall restores banks, sound and tempo; power-cycle and recall.
- Tempo readout: 125 = key 1 ×1, key 2 ×2, key 5 ×3; 95 = key 9 ×1, key 5 ×2.
- Old slots (saved before tempos): load and recall without changing the tempo.
- Everything from update 5: step view, dormant bars, grid colours, Slice window, MIDI,
  load meter.

## Known limitations

- MIDI sync-through (passing incoming clock / Start / Stop to MIDI out) didn't work in
  hardware testing. Parked.
- Step edits made while overdubbing share an undo layer with notes overdubbed after
  them, until the next edit.
- A bank waiting to take over a layer is applied by key presses and step placements, not
  by MIDI-in notes.
- Each layer's remembered knob values update when you switch layers; after an engine
  switch the layer in view shows the values TEMPO kept for that engine.
- Recalling a slot sets the global tempo, which also changes the other engine's loop.
- Slot files converted from version 1 that were saved with layer 2 in view are filed
  under layer 2's bank. Re-save them from their layer-1 bank to file them by layer 1.
- Writing a large slot to the card happens in TEMPO's SD timer and can briefly delay the
  LEDs.
- The Loop key alone does nothing yet. The arpeggiator has been removed; in the shift
  menu the Play and Loop key LEDs stay teal. TEMPO's A / B settings snapshots are
  replaced by loop slots.
- Holding the Tempo knob still shows TEMPO's clock-division colours on the tempo LEDs.
- Bars are 4/4. Each loop is capped at 60 bars and 1,024 notes (erased notes count until
  the loop is cleared). Each engine has 8 voices shared by its two layers; repeating the
  same key quickly retriggers its voice.
- In internal-clock mode the clock realigns to a first note within 1/24 beat.
- The Chroma transpose is a single setting (not per layer).
- Rare: if the transpose changes while the same pitch overlaps from two sources, one
  voice can be released early or late.
- `Loop Live Quantize`, `Loop Quantize Strength` and `MIDI Note Out` are set in
  `options.json` only.

## Troubleshooting: the unit won't boot (dark panel, Seed's red LED on)

Units ship with the v6.2 bootloader, which doesn't restore the QSPI flash's status
register at start-up; if that gets corrupted, the unit stops booting with any firmware.
The open-source **v6.4 (beta)** bootloader does, and fixed this on a unit that failed
this way. Install it over the Daisy's micro-USB with the STM32 ROM bootloader (hold
BOOT, tap RESET), e.g. with the browser tool at https://devanlai.github.io/webdfu/dfu-util/:
first **upload** a backup from `0x08000000`, 131,072 bytes, then **download**
`chompi_bootloader_v6_4.bin` to `0x08000000`. Build it with
`.github/workflows/build-chompi-bootloader.yml`; a build on GitHub's Linux runners is
119,612 bytes like the release but its md5 differs (file link order), which is expected.
Don't use flash.daisy.audio's bootloader option: it installs Electrosmith's generic
bootloader, without CHOMPI's power and LED handling.

## Roadmap

- Clear gestures (this engine's notes / everything), and undo back to an original.
- Effects on the reserved middle black keys.
- Optional: recalling a slot without changing the tempo while the other engine plays.
- A guard against the firmware's start-up low-battery hang when charging a flat battery.
- Parked: Loop-key lengthen / shorten (partly covered by dormant bars), multiply /
  divide, copy / paste, quantize strength on the hardware, same-note voice stacking,
  MIDI sync-through.

## Developer notes

- `LoopCore.h`: all looper logic, plain C++ with no libDaisy dependencies, tested on the
  host. Units of 1/768 beat. Sounds live notes (so live quantize can hold them), step
  edits (`EnsureLoop`, `BeginEditPass`, `HasNotesIn`, `EraseRange`, `InsertNote`,
  `StepGrid`), dormant bars (`AppendDormantBar`, `TrimDormantBars`, `EditLength`), and
  `StartAt` (start at any position; negative = count down to the downbeat).
- `NoteLooper.h`: two `LoopCore`s (one per engine) and song time (`song_`, the reference
  `ref_`, each engine's `offset_`; `TrackLoops` notices loops starting / going away;
  `StartAtSong` places an engine). Joining a reference sets the core's sync info so its
  first note snaps to a song-time beat. A note's layer travels in its engine code
  (`engine | layer << 1`) and, to the engines, in its key id (+ `kLayerKeyOffset`). Slot
  saves / loads go through the input FIFO (`SaveSlot`, `LoadSlot`). Runs the step view.
- `LoopSlots.h`: `LoopSlot` (one engine's loop and sound, both banks, tempo) and the SDRAM
  `loop_store` (2 engines × 15 banks × A / B, about 1.2 MB) with write / erase request
  masks.
- `LoopFiles.h`: reads every slot back at boot and writes / deletes flagged slots, one
  file per call from TEMPO's SD timer, through a small internal-RAM buffer. Version 2;
  converts version 1.
- `Layers.h`: the layer constants. `SampleEngine.h` / `SliceEngine.h` (forked): two
  layers each (`Layer`: sample, settings, mix bus), every setter acts on the edit layer,
  a voice takes its layer's settings at note start, the second bus runs only once layer 2
  has a bank. Slice keeps its 16-slice table per layer and the slot window.
- `NormalPage.h`: grid palette, step-view and key-view drawing, Play / Loop / tempo LEDs,
  black-key routing (navigation, layer keys, Slice window), pending-bank trigger, build
  signature.
- `MenuPage.h`: the shift menu, which is also the `LayerSwitcher` (per-layer knob values,
  bank picking with the pending rule), loop slots (A / B tap / hold, settings in / out,
  bank save / copy / erase), and the tempo readout.
- `ArpeggiatorSequencer.h` (stub): TEMPO's arpeggiator removed; every query is a
  compile-time "off", so the compiler drops the arp paths. Freed about 14 KB.
- `chompi_main.cpp`: includes the audio path (engines, effects, clock, `LoopCore`) at the
  build's `-O3`, then everything else at `-Os` with `#pragma GCC optimize`, which freed
  about 32 KB. Runs the loop files from the SD timer; load meter.
- `ui.h`, `MidiManager.h`, `OptionsManager.h`, `clockManager.h`, `PresetManager.h`,
  `StateSaver.h`: key routing to the looper, MIDI routing, looper options, the shared
  clock timeline, transpose storage.
- `tests/test_loopcore.cpp`: 34 host tests for `LoopCore`, run by the cloud build before
  every firmware build.

**Code space** at the last measured build: 256,028 of 288,768 bytes (`SRAM_EXEC`),
about 32 KB free; internal RAM about 23 KB free.