# CHOMPI LOOP — update 5: black-key navigation, grid colours, Slice slot window

A standalone firmware based on TEMPO. TEMPO's latching arpeggiator is replaced by a
polyphonic, quantized note-event looper that follows the internal clock or MIDI clock.
The loop records *notes* (which key, when, how long it was held), not audio, so
samples are retriggered fresh on every pass and tempo changes never alter pitch or
cut notes short. A step view lets you see and program the loop on the keys.

`chompi-loop` is a placeholder name. Rename the folder and `.bin` to whatever you like.

## Getting the .bin

The firmware is built in the cloud by GitHub Actions in your fork. The workflow takes
stock TEMPO from `firmware/chompi-tempo`, copies every file in `mods/chompi-loop/src`
on top (a file with the same name as a stock file replaces it for the build), runs the
looper's host tests, builds with GCC 13.3, and offers `CHOMPI_LOOP.bin` for download.

To change the mod, edit or replace files in `mods/chompi-loop/src` and commit;
a new build starts automatically. Check that the push actually reached GitHub (the
commit shows on the repo page and an Actions run starts) before testing a new build.

**Build signature:** for 3 seconds after the boot rainbow, white keys 1–4 light
**green**. That's update 5. If they don't, the card isn't running this build.

## SD card

Use your existing TEMPO-style card. Remove the current `.bin` (keep a copy on your
computer) and add `CHOMPI_LOOP.bin`; only one `.bin` can be on the card. The
`chromatic`, `slice`, and `buffer` folders, `presets.json`, and `options.json` stay
as they are. Other folders (like `FRIZZ`) are ignored. To go back, swap the `.bin`.

On first boot the firmware rewrites `options.json` with four new entries
(see below). Stock TEMPO ignores them, so the card still works with TEMPO.

## Controls in this build

Mode switch **down** (the CHOMPI key is shift):

| Gesture | Action |
|---|---|
| CHOMPI tap, no loop | Arm. Loop LED blinks red. Keys still play normally. |
| CHOMPI tap, armed | Disarm. |
| First note while armed | Loop starts; that note is beat 1. Starts the transport if it was stopped. |
| CHOMPI tap while recording | Close, rounded to the nearest bar (measured from when you pressed). Notes played before the bar line are still recorded. |
| CHOMPI tap while playing | Open for overdubbing (Loop LED pink). Tap again to close. Length never changes. |
| CHOMPI + Loop, tap | Undo the most recent recording pass or step edit (undoing the first take clears). Bars a step edit opened close again. |
| CHOMPI + Loop, hold 1 s | Clear the loop. |
| Play (tap) | Start / stop the loop and clock, when you let go of the key. Restarts a loop from the top. Sends MIDI Start/Stop in internal-clock mode (per the existing transport option). |
| Play + Loop, hold 1 s | Switch between the key view and the **step view** (see below). Either order. Keys held when the second is up pick the note(s) the step view places. |
| Press + turn Tempo knob | Scroll the quantize grid: 1/4, 1/4T, 1/8, 1/8T, 1/16, 1/16T, 1/32, 1/32T, off. (Replaces TEMPO's clock division.) |
| CHOMPI + turn Tempo knob | Hop to the nearest straight / triplet grid just above or below the one you scrolled to, and back. (Replaces TEMPO's arp randomness.) |
| Pitch knob | Chroma: transposes the keys in fifths and fourths; the loop keeps its pitch. Slice: steps the sample's pitch in fifths and fourths. Pressing the knob still switches its pages. |
| CHOMPI + Pitch knob | Chroma: steps the sample's pitch in fifths and fourths, so the loop and keys re-pitch together. Slice: the continuous pitch, as in TEMPO. |
| Slice, key view: leftmost / rightmost black key | Slide the 15 white keys over the 16 slices (see below). |

A "tap" is a press shorter than 0.4 s with no other key or knob touched; anything else
is a normal shift function. Play held together with Loop never toggles the transport.
Mode switch **up**: the CHOMPI key records audio samples exactly as in TEMPO.

### Grid colours

Every quantize grid has a colour. A note keeps the colour of the grid it was played or
placed on, wherever it appears, so you can see which grid each note belongs to after
the grid has changed. Red is reserved for the playhead.

| 1/4 | 1/4T | 1/8 | 1/8T | 1/16 | 1/16T | 1/32 | 1/32T | off |
|---|---|---|---|---|---|---|---|---|
| green | teal | blue | purple | white | pink | orange | yellow | dim white |

- **Key view:** a key the loop is playing lights in its note's grid colour; a key you
  play by hand lights white.
- **Grid display:** for 1.5 s after a grid change, white keys 1–9 show the grids in
  their colours. Bright = the grid new notes will use; medium = the grid you scrolled
  to, while you've hopped away from it with CHOMPI + Tempo; dim = the others. While the
  transport runs, each key pulses at its own subdivision's rate.
- **Tempo LEDs:** the right LED is the beat: always green, pulsing on every beat while
  the transport runs. The left LED is the grid: its colour, pulsing at its rate. At 1/4
  both pulse together and match. Stopped, both glow dim. (The tempo colour gradient is
  gone.)

**Live quantize** (on by default): while the loop is running, a note you play waits for
the next line of the current grid before it sounds, and is recorded where it sounded.
A hit even slightly after a line waits for the following one. Notes sound right away
when a hit lands exactly on a line, when the transport is stopped, when there's no loop
yet, and when the grid is off.

**Loop LED:** blinking red = armed, red = recording, pink = overdub, green = playing
(dim when stopped), blinking yellow = note memory full.
**Play LED:** teal while the transport runs; white in the step view (dim white when
stopped in the step view).

**Chroma key transpose:** in Chroma, the plain pitch knob moves the *keys* instead of
re-pitching the sample. Each key plays, records and sends over MIDI its own note plus
the transpose. Steps are fifths and fourths (0, +7, +12, +19, +24 …; 0, −5, −12, −17,
−24 …), four detents per step, up to four octaves either way. The pitch knob's LED
shows it: yellow toward red going up, blue toward purple going down. Pressing the knob
in the shift menu resets it to 0 along with the sample's pitch. Only notes you play or
place from then on are affected. A looped note lights the key that would play its pitch
*now*. The transpose is saved with presets (a 12th value in `presets.json`, which stock
TEMPO ignores) and with the A / B states. `Pitch Quantize In Shift Menu` is still read
and written but has no effect.

### Slice: 16 slices on 15 keys

The sample is cut into 16 slices; the 15 white keys show 15 of them at a time. The
rightmost black key slides the keyboard one slice right (key 1 plays slice 2, key 15
plays slice 16); the leftmost slides it back. The black key that still has somewhere to
go glows dim purple. Key 15 plays one slice only.

A note remembers the slice it played, so moving the window never changes your loop.
Looped notes light the key that plays their slice at the current window, the way
Chroma's do with the transpose; a slice no key reaches right now still plays, with no
LED.

### Step view

Hold Play + Loop for a second (in either order) to switch the keys from playing notes to
showing and editing the loop; the same hold switches back. The Play LED turns white.

- **The window.** The 15 white keys are 15 consecutive steps of the current quantize
  grid (1/16 when the grid is off). A note lights its step in its grid colour, the
  playhead is red, everything else is dark. Flip the engine and the view flips with it.
  A bar is always 4/4: 4 steps at 1/4, 16 at 1/16, 24 at 1/16T, 48 at 1/32T.
- **Moving the window.** The rightmost black key moves forward, the leftmost back. Each
  shows what a press will do:
  - **green**: reveal the rest of this bar, only as far as needed (at 1/16, one step;
    at 1/32, 15 steps then 2);
  - **purple**: jump to the next / previous bar;
  - **red** (forward only, at the loop's end): append empty bars, enough to fill the
    window (4 at 1/4, 3 at 1/4T, 2 at 1/8 and 1/8T, 1 at 1/16 and finer), and show them.
  - dark: nothing that way.
- **Dormant bars.** Appended bars are not part of the loop yet: it keeps wrapping at its
  old length while you look at them. Place a note in one and the loop grows to include
  it (and any bars before it). Navigate back out of them or leave the step view and
  unused ones disappear. Undoing the note that grew the loop shrinks it again.
- **Following the playhead.** When the playhead runs off the window, the window follows
  it, except for 1.5 s after you've navigated, so you can work on a bar the playhead
  isn't in.
- **Programming.** Press a dark white key to place a note at the start of that step,
  one step long. Press a lit one to erase every note of the current engine that starts
  in that step. Each press is its own undo layer (CHOMPI + Loop tap takes it back;
  erased notes come back). Edits work with or without overdub, and with the transport
  stopped.
- **Which note.** The keys you're holding when the Play + Loop hold completes are what
  step presses place: one key for a single note, several for a chord. Keys pressed
  after Play and Loop are both down don't sound; they only add to the selection. With no
  key held, each press places a random white key's note. Chroma notes take the
  transpose at the moment you place them; Slice notes take their slice at the current
  slot window.
- **No loop yet.** The first note you place creates a loop long enough to fill the
  window (as for red, above) and starts it: aligned to the last bar line if the
  transport was running, or starting that moment if it wasn't.
- The middle eight black keys do nothing in the step view yet (reserved).
- MIDI-in notes still play and record normally in the step view. The shift menu works as
  usual on top of it.

**MIDI:** incoming notes are recorded and live-quantized too. Notes you play are sent to
MIDI out when they sound, and so is their loop playback; notes that came in over MIDI are
not echoed back. In external-clock mode, MIDI Start restarts the loop on the first clock
tick and MIDI Stop pauses it (when the transport-in option allows). The first note's start
snaps to the nearest beat of the incoming clock.

**MIDI sync through** (not working on hardware yet): in external-clock mode the incoming
clock is meant to be passed on to MIDI out when `MIDI Clock Out` is on, and Start / Stop
when the transport option includes "out". `MIDI Note Out` = `false` sends clock,
Start / Stop and CCs but no notes.

### options.json

| Name | Values | Default |
|---|---|---|
| `Loop Quantize Grid` | grid at power-on, in notes per whole note: 4, 6 (1/4T), 8, 12 (1/8T), 16, 24 (1/16T), 32, 48 (1/32T), or 0 = off | 16 |
| `Loop Quantize Strength` | 0–100 (%): how far each note start is pulled toward the grid | 100 |
| `Loop Live Quantize` | `true`: while the loop runs, notes you play wait for the next grid line and are recorded there. `false`: notes sound the moment you play them; your timing is recorded and pulled to the nearest line on playback | `true` |
| `MIDI Note Out` | `false`: no note on / off on MIDI out (clock, Start / Stop and CCs are unaffected) | `true` |

Note *lengths* are kept exactly as you held them. With live quantize, a note's length
counts from when it actually sounds. If you stop the transport while a note is waiting
for its line, it sounds right away if you're still holding the key, and is dropped if
you've let go.

## Testing checklist

Send back the memory table (or the first `error:` line) from the "Build the firmware"
step, and the results of:

- Boot: green keys 1–4 for 3 s after the rainbow.
- Tempo LEDs: right green on the beat; left in the grid colour, green and in step at 1/4.
- Key view: record at 1/8T, change to 1/16: those notes still light purple; keys played
  by hand light white.
- Step view at 1/16: forward key green → one step; then red → a dormant bar; place a
  note → the loop is two bars; CHOMPI + Loop tap → one bar again; leave and re-enter →
  no dormant bars.
- Step view at 1/4 with no loop: placing a note makes a 4-bar loop. At 1/32 forward is
  green twice before purple / red.
- Slice: the slot window slides, its LED follows, recorded notes keep their slices and
  light the right keys after the window moves.
- Shift menu: preset save / copy / erase, A / B states, shift + knobs as in TEMPO.

## Known limitations

- MIDI sync through did not work in hardware testing. Parked.
- Step edits made while overdubbing share an undo layer with the notes you overdub
  after them, until the next edit.
- Note lengths are in time, not beats: a placed note is one step long at the tempo when
  you placed it, and a loop played much faster or slower keeps its notes' lengths in
  seconds.
- The Loop key alone does nothing yet. The arpeggiator has been removed; in the shift
  menu the Play and Loop key LEDs (which showed its pattern and rest mode) stay teal.
- Holding the Tempo knob still shows TEMPO's clock-division colours on the tempo LEDs.
- The middle eight black keys are reserved and do nothing.
- Bars are 4/4. Loops are capped at 60 bars and 1,024 notes (erased notes count until
  the loop is cleared). Both engines share one loop: one length, one overdub, one undo.
- Repeating the same key quickly retriggers its voice; each engine has 8 voices.
- In internal-clock mode the clock realigns to your first note to within 1/24 beat.
- Transpose is a single setting for Chroma (not per A / B state while you're in Slice).
- Rare: if the transpose changes while the same pitch overlaps from two sources, one
  voice can be released early or late.
- `Loop Live Quantize` and `MIDI Note Out` are set in `options.json` only.

## Troubleshooting: the unit won't boot (dark panel, Seed's red LED on)

Units ship with the v6.2 bootloader, which doesn't restore the QSPI flash's status
register at start-up; if that gets corrupted, the unit stops booting with any firmware.
The open-source **v6.4 (beta)** bootloader does, and fixed this on a unit that failed
this way. It's installed over the Daisy's micro-USB with the STM32 ROM bootloader
(hold BOOT, tap RESET), e.g. with the browser tool at
https://devanlai.github.io/webdfu/dfu-util/: first **upload** a backup from `0x08000000`,
131,072 bytes, then **download** `chompi_bootloader_v6_4.bin` to `0x08000000`. Build it
with `.github/workflows/build-chompi-bootloader.yml`. A build on GitHub's Linux runners
is 119,612 bytes like the release but its md5 differs (file link order); that's
expected. Don't use flash.daisy.audio's bootloader option: it installs Electrosmith's
generic bootloader, without CHOMPI's power and LED handling.

## Roadmap (agreed design)

**Next — loop slots and layers**
- Each sample bank gets two loop slots, **A** and **B** (TEMPO's snapshot keys).
  CHOMPI + press A / B recalls that slot's loop with its settings (sample start / end,
  ADSR, pitch, filter, effects); CHOMPI + hold A / B saves the current loop into it.
  Slots are saved on the SD card with the bank (28 per engine) and follow the shift
  menu's bank save / copy / erase.
- Layers: in the step view, CHOMPI + white key picks a new bank for new notes without
  changing the samples existing notes play. Up to two layers per engine; black keys
  2nd and 3rd from the right switch the step view between them. Picking a third bank
  replaces the layer in view once a sample from it is triggered, and that layer's notes
  move to the new bank as they are. Key view plays the layer in view.
- To decide: one loop per engine (independent lengths, overdub and undo) or both
  engines sharing one, as now.

**Then**
- Clear gestures (current engine's notes / everything), undo back to an original,
  effects on the middle black keys, and a guard against the firmware's start-up
  low-battery hang when charging a flat battery.

**Parked (earlier ideas, not scheduled)**
- Loop-key lengthen / shorten (partly covered by dormant bars), multiply / divide, copy /
  paste, quantize strength on the hardware, same-note voice stacking.

## Developer notes

- `LoopCore.h`: all looper logic, plain C++ with no libDaisy dependencies. Timing is in
  units of 1/768 beat. It sounds the notes you play ("live notes"), which is what lets
  live quantize hold a note back until its grid line. Step edits: `EnsureLoop` (seeds a
  loop of N bars), `BeginEditPass`, `HasNotesIn`, `EraseRange`, `InsertNote`, `StepMask`,
  `StepGrid`. Dormant bars: `AppendDormantBar`, `TrimDormantBars`, `EditLength`; a note
  inserted past the end wakes bars through it and credits them to the edit pass
  (`bar_pass_`), so `Undo` closes them again.
- `NoteLooper.h`: connects LoopCore to the engines, MIDI, clock, options and the key
  gestures. Looped notes go to the engines as `Source::SEQUENCER`, live notes as
  `Source::USER`. Picks each note's engine voice from the key that plays it now (Chroma:
  pitch − transpose; Slice: slice − slot window), which is what moves the key LEDs, and
  records each voice's grid (`KeyGrid`) for their colours. Runs the step view: the 15-step
  window (`view_start_`), navigation (`StepNav`, `UpdateNav`), playhead follow, and edits.
- `NormalPage.h`: the grid palette (`kGridColor`), step-view and key-view drawing, the
  tempo LEDs, black-key routing (step-view navigation; Slice slot window in key view),
  and Slice notes carrying their slice in `nn` (slice + 1).
- `SliceEngine.h` (forked): the slot window (`setSliceOffset`); a request names its slice
  in `transpose_nn` when ≥ 1; voices remember their slice; key ids above 31 are accepted
  when the request names its slice; key 15 no longer alternates.
- `ArpeggiatorSequencer.h` (stub): TEMPO's arpeggiator removed. The class keeps its
  interface with every query a compile-time "off", so the compiler deletes the arp paths
  elsewhere; `isKeyPlaying` still asks the engine, for the key LEDs. Freed about 14 KB.
- `MenuPage.h`: CHOMPI + Pitch; transpose saved with presets (value 11) and A / B states.
- `ui.h`: feeds Play to the looper, lets it swallow key presses while Play + Loop are
  held, and shows the build signature after the rainbow.
- `OptionsManager.h`, `MidiManager.h`, `clockManager.h`, `PresetManager.h`,
  `StateSaver.h`, `chompi_main.cpp`: looper options, MIDI routing and sync through, the
  shared clock timeline, transpose storage, wiring.
- `tests/test_loopcore.cpp`: 33 tests for LoopCore, run by the cloud build before every
  firmware build.

**Code space:** 268,684 of 288,768 bytes (`SRAM_EXEC`) after removing the arpeggiator.