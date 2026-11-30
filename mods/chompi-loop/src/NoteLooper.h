/** NoteLooper
 *  Connects the looper logic to CHOMPI: the sample engines, MIDI out, the shared
 *  clock timeline, options.json, and the CHOMPI / Loop / Play key gestures.
 *
 *  Each engine has its own loop (a LoopCore each): its own length, overdub, undo
 *  and dormant bars. The CHOMPI / Loop gestures and the step view act on the engine
 *  the UI is on.
 *
 *  Song time: one position that counts from Play. The loop that was playing first is
 *  the reference: its beat 1 is song time 0. The other loop keeps an offset: where
 *  its beat 1 falls inside the reference loop. On Play the reference starts from its
 *  top and the other loop enters at its offset, from its own top; after that both
 *  loop freely. A loop started while the reference plays snaps its beat 1 to the
 *  nearest beat of song time. Play tap: both engines. Play held for a second: only
 *  the engine you're on.
 *
 *  Loop slots: every sample bank of each engine has two loop slots, A and B, kept in
 *  SDRAM (loop_store). A slot holds one engine's loop (both layers), its offset, and
 *  the settings it was saved with (filled in by the shift menu). Saving and loading
 *  go through the input FIFO, so they happen between audio blocks.
 *
 *  Layers: each engine plays up to two sample banks at once. A note's layer travels
 *  in its engine code (engine | layer << 1), so the loops keep each layer's notes
 *  apart, and in its key id to the engine (+ kLayerKeyOffset for layer 2). Notes you
 *  play or place go to the layer in view of their engine.
 *
 *  Plain notes you play (keyboard or MIDI in, with no arpeggiator involved) are
 *  sounded by the looper rather than sent straight to the engines, so that with
 *  live quantize they can wait for the next grid line.
 *
 *  It also holds the Chroma key transpose and the Slice slot window, and maps every
 *  note to the key that plays it now, so the key LEDs follow the pitches / slices.
 *
 *  And it runs the step view: Play + Loop held for a second switches the keys from
 *  playing notes to showing and editing the current engine's loop (the layer in
 *  view). The 15 white keys are a window of 15 steps of the current grid; the end
 *  black keys slide the window and can append dormant bars past the loop's end.
 *
 *  Threading: two contexts talk to the looper.
 *   - Main loop (UI pages): Queue...() calls and the Set...() / ...Grid() setters.
 *     Notes, edits, navigation and slot loads / saves go through a FIFO.
 *   - Audio callback (ui.GenerateEvents, MidiManager, AudioCallback): everything else,
 *     called directly. Process() runs once per audio block in the same context.
 */
#pragma once
#include "daisy.h"
#include "EngineBase.h"
#include "hardware.h"
#include "clockManager.h"
#include "OptionsManager.h"
#include "LoopCore.h"
#include "Layers.h"

static_assert(looper::kUnitsPerTick == kTimelineUnitsPerTick,
              "looper and clock timeline units must match");

namespace looper_ui
{
/** The 25 keys left to right (Hardware::SwId values): key 1 (C3 in Chroma), the
 *  black key above it, key 2, ... key 15 (C5). Same order as ui.h's midi2key for
 *  MIDI notes 48-72. */
static const int8_t kKeyOrder[25]
    = {15, 7, 8, 12, 9, 10, 13, 11, 14, 16, 21, 17, 18, 22, 19, 23, 20, 24, 29, 25, 30, 26, 31, 27, 28};

/** The 15 white keys left to right (white key i plays slice i + the slot window in
 *  Slice), and the 10 black keys left to right. */
static const int8_t kWhiteKeys[15] = {15, 8, 9, 10, 11, 16, 17, 18, 19, 20, 24, 25, 26, 27, 28};
static const int8_t kBlackKeys[10] = {7, 12, 13, 14, 21, 22, 23, 29, 30, 31};
static const int8_t kBlackFirst    = 7;  // leftmost black key: back
static const int8_t kBlackLast     = 31; // rightmost black key: forward
static const int8_t kLayerKey[2]   = {29, 30}; // 3rd / 2nd from the right: layer 1 / 2 view

static inline bool IsBlackKey(int id)
{
    for(int i = 0; i < 10; i++)
        if(kBlackKeys[i] == id)
            return true;
    return false;
}

/** Index of a white key (0-14), or -1. */
static inline int WhiteIndex(int id)
{
    for(int i = 0; i < 15; i++)
        if(kWhiteKeys[i] == id)
            return i;
    return -1;
}
} // namespace looper_ui

// ------------- loop slots -------------

/** Values kept per layer in a slot: pitch, start, end, volume, attack, release,
 *  filter, pan, reducer, loop, sustain (knob positions, 0-1). */
constexpr int kSlotLayerValues = 11;
/** Effect values kept in a slot: magic knob, magic mix, randomness, feedback,
 *  compressor. */
constexpr int kSlotFxValues = 5;
constexpr int kNumBanks     = 15; // sample banks per engine (1-15)

/** A saved loop: one engine's notes (both layers) and the sound it was saved with. */
struct LoopSlot
{
    uint8_t  valid;       // holds a loop
    uint8_t  was_ref;     // was the reference loop when saved (offset 0)
    uint8_t  view_layer;  // layer in view when saved; it played the slot's bank
    uint8_t  other_bank;  // bank (1-15) the other layer played, 0 = none
    int8_t   transpose;   // Chroma key transpose
    uint8_t  layer_ok[2]; // layer values below are set
    uint8_t  reserved;
    int32_t  len;         // loop length in units
    int32_t  offset;      // where its beat 1 fell in the reference loop
    uint32_t n;           // notes
    float    layer[2][kSlotLayerValues];
    float    fx[kSlotFxValues];
    looper::Event ev[looper::kMaxEvents]; // positions already quantized
};

/** Every bank's A / B slots, for both engines, plus which ones need writing to /
 *  erasing from the SD card (one bit per bank and slot: (bank - 1) * 2 + slot). */
struct LoopSlotStore
{
    LoopSlot          slots[2][kNumBanks][2];
    volatile uint32_t write_req[2];
    volatile uint32_t erase_req[2];

    static bool InRange(int bank) { return bank >= 1 && bank <= kNumBanks; }
    LoopSlot   &At(int engine, int bank, int slot) { return slots[engine & 1][bank - 1][slot & 1]; }
    static uint32_t Bit(int bank, int slot) { return 1u << ((bank - 1) * 2 + (slot & 1)); }
    void RequestWrite(int engine, int bank, int slot)
    {
        erase_req[engine & 1] &= ~Bit(bank, slot);
        write_req[engine & 1] |= Bit(bank, slot);
    }
    void RequestErase(int engine, int bank, int slot)
    {
        write_req[engine & 1] &= ~Bit(bank, slot);
        erase_req[engine & 1] |= Bit(bank, slot);
    }
};

/** In SDRAM (zeroed at boot): about 1.2 MB. */
static LoopSlotStore loop_store __attribute__((section(".sdram_bss")));

/** The shift menu, which keeps each layer's knob values and the pending bank. The
 *  normal page reaches it through the looper. */
class LayerSwitcher
{
  public:
    /** Show and edit another layer of an engine (the knobs follow it). */
    virtual void SwitchLayer(uint8_t engine, int layer) = 0;
    /** A sample of the engine is about to be triggered: apply a bank picked in the
     *  step view that was waiting for that. */
    virtual void ApplyPendingBank(uint8_t engine) = 0;
};

struct LooperInput
{
    enum class Type : uint8_t
    {
        NOTE_ON,
        NOTE_OFF,
        STEP_EDIT,
        STEP_NAV,
        SLOT_SAVE,
        SLOT_LOAD,
    };
    Type    type;
    uint8_t engine; // NOTE_ON / STEP_EDIT: engine code (engine | layer << 1). SLOT_*: engine
    int8_t  key;    // SLOT_*: bank (1-15)
    int8_t  nn;
    uint8_t note;
    int8_t  step;  // STEP_EDIT: step on the page. STEP_NAV: +1 forward, -1 back. SLOT_*: slot
    bool    sound; // NOTE_ON: the looper sounds the note (and stops it on NOTE_OFF)
                   // STEP_EDIT: first note of this press (decides erase vs. add)
                   // SLOT_SAVE: write it to the card too
};

class NoteLooper : public looper::Output
{
  public:
    static constexpr uint32_t kTapMaxMs       = 400;  // longer than this isn't a tap
    static constexpr uint32_t kClearHoldMs    = 1000; // shift + hold Loop
    static constexpr uint32_t kViewHoldMs     = 1000; // Play + Loop: step view
    static constexpr uint32_t kPlayHoldMs     = 1000; // Play held alone: just this engine
    static constexpr uint32_t kGridShowMs     = 1500; // grid display after a change
    static constexpr uint32_t kNavHoldMs      = 1500; // no playhead-follow after a nav press
    static constexpr int      kViewSteps      = 15;   // the white keys
    static constexpr int      kFirstKey       = 7;    // Hardware::SwId range of the 25 keys
    static constexpr int      kLastKey        = 31;
    static constexpr int      kNumKeyIds      = 40;   // engine voice / key ids with an LED

    /** What the end black keys will do, for their LEDs. */
    enum class Nav : uint8_t
    {
        OFF,    // nothing there
        WITHIN, // green: reveal the hidden part of this bar
        PAGE,   // purple: to the next / previous bar
        ADD,    // red: append dormant bars (forward only)
    };

    void Init(BaseEngine           **engines,
              chompi::Hardware      *hw,
              clockManager          *cm,
              chompi::OptionsManager *options)
    {
        engines_ = engines;
        hw_      = hw;
        cm_      = cm;

        midi_ch_[0]   = options->midi_ch_out_chroma;
        midi_ch_[1]   = options->midi_ch_out_slice;
        transport_out_ = options->transport_type == 0 || options->transport_type == 1;

        grid_home_       = GridIndexFromNotes(options->loop_quantize_grid);
        grid_offset_     = 0;
        grid_changed_ms_ = 0;
        grid_shown_      = false;
        for(auto &c : core_)
        {
            c.Init(this);
            c.SetStrength(options->loop_quantize_strength);
            c.SetLiveQuantize(options->loop_live_quantize);
            c.SetRecordGrid(ActiveGridIndex());
        }
        view_layer_[0] = view_layer_[1] = 0;

        // song time
        song_          = 0;
        song_running_  = false;
        song_have_tl_  = false;
        song_last_tl_  = 0;
        ref_           = -1;
        ref_len_       = 0;
        offset_[0] = offset_[1] = 0;
        had_loop_[0] = had_loop_[1] = false;

        chompi_down_ = chompi_candidate_ = chompi_other_ = false;
        loop_down_ = loop_shift_ = loop_clear_fired_ = false;
        play_down_ = play_tap_ok_ = view_armed_ = view_fired_ = false;
        play_press_ms_     = 0;
        step_view_         = false;
        selected_          = 0;
        swallowed_         = 0;
        view_tick_         = 0;
        view_start_        = 0;
        view_core_         = 0;
        view_mask_         = 0;
        view_play_         = -1;
        view_active_steps_ = 0;
        nav_fwd_ = nav_back_ = Nav::OFF;
        nav_ms_            = 0;
        play_in_view_      = false;
        slice_offset_      = 0;
        for(auto &g : view_grid_)
            g = -1;
        for(auto &g : key_grid_)
            g = -1;
        for(int l = 0; l < kNumLayers; l++)
            for(int k = 0; k < 32; k++)
                slice_voice_[l][k] = static_cast<int16_t>(k);
        edit_ok_ = edit_erase_ = false;

        initialized_ = true;
    }

    /** True once the looper is set up. From then on it sounds the plain notes you
     *  play (no arpeggiator), so they can wait for the grid: callers hand those notes
     *  to it with sound = true instead of starting / stopping the engines themselves. */
    bool SoundsLiveNotes() const { return initialized_; }

    // ------------- layers (main loop) -------------

    /** The shift menu, which handles layer switches and pending banks. */
    void SetLayerSwitcher(LayerSwitcher *s) { switcher_ = s; }

    /** The layer in view of an engine (0 or 1): new notes go to it, the step view
     *  shows it, the knobs edit it. */
    int ViewLayer(uint8_t engine) const { return view_layer_[engine & 1]; }

    /** Set by the shift menu when it switches layers. */
    void SetViewLayer(uint8_t engine, int layer)
    {
        view_layer_[engine & 1] = layer > 0 ? 1 : 0;
        view_tick_              = 0; // redraw the step view now
    }

    /** The view keys: ask the shift menu to switch (it moves the knob values too). */
    void RequestViewLayer(uint8_t engine, int layer)
    {
        if(switcher_)
            switcher_->SwitchLayer(engine, layer);
    }

    /** About to trigger a sample on an engine: a bank waiting in the step view
     *  takes over the layer in view first. */
    void ApplyPendingBank(uint8_t engine)
    {
        if(switcher_)
            switcher_->ApplyPendingBank(engine);
    }

    /** Does a layer of an engine have notes in its loop? */
    bool LayerHasNotes(uint8_t engine, int layer) const
    {
        return core_[engine & 1].HasNotesIn(Code(engine, layer), -looper::kMaxLength, 2 * looper::kMaxLength);
    }

    // ------------- loop slots (main loop) -------------

    /** Copy an engine's loop into a bank's slot (the caller fills in the settings).
     *  write: flag it for writing to the SD card. An engine without a closed loop
     *  leaves the slot as it was. */
    void QueueSlotSave(uint8_t engine, int bank, int slot, bool write)
    {
        LooperInput in{LooperInput::Type::SLOT_SAVE,
                       static_cast<uint8_t>(engine & 1),
                       static_cast<int8_t>(bank),
                       0,
                       0,
                       static_cast<int8_t>(slot & 1),
                       write};
        input_fifo_.PushBack(in);
    }

    /** Replace an engine's loop with a bank's slot, placed where song time puts it.
     *  (The caller applies the slot's settings.) */
    void QueueSlotLoad(uint8_t engine, int bank, int slot)
    {
        LooperInput in{LooperInput::Type::SLOT_LOAD,
                       static_cast<uint8_t>(engine & 1),
                       static_cast<int8_t>(bank),
                       0,
                       0,
                       static_cast<int8_t>(slot & 1),
                       false};
        input_fifo_.PushBack(in);
    }

    // ------------- main loop side (UI pages) -------------

    /** A key press, on the layer in view of its engine. nn / note: the pitch to
     *  play, with the Chroma transpose already applied (the note is recorded at that
     *  pitch). In Slice, nn is the slice + 1 (0 = whatever the key plays now).
     *  sound: the looper sounds it (and stops it on the release); otherwise it's
     *  only recorded (something else is sounding it). */
    void QueueNoteOn(uint8_t engine, int key, float nn, uint8_t note, bool sound)
    {
        LooperInput in{LooperInput::Type::NOTE_ON,
                       ViewCode(engine),
                       static_cast<int8_t>(key),
                       static_cast<int8_t>(nn),
                       note,
                       0,
                       sound};
        input_fifo_.PushBack(in);
    }

    void QueueNoteOff(int key)
    {
        LooperInput in{LooperInput::Type::NOTE_OFF, 0, static_cast<int8_t>(key), 0, 0, 0, false};
        input_fifo_.PushBack(in);
    }

    /** Step view: a step key was pressed. One call per note to place (a chord is
     *  several calls with the same step, first = true on the first). nn / note as
     *  for QueueNoteOn; placed on the layer in view. If the step already has notes
     *  of that layer, the press erases them instead. */
    void QueueStepEdit(uint8_t engine, int step, int key, float nn, uint8_t note, bool first)
    {
        LooperInput in{LooperInput::Type::STEP_EDIT,
                       ViewCode(engine),
                       static_cast<int8_t>(key),
                       static_cast<int8_t>(nn),
                       note,
                       static_cast<int8_t>(step),
                       first};
        input_fifo_.PushBack(in);
    }

    /** Step view: slide the window (+1 forward, -1 back). */
    void QueueStepNav(int dir)
    {
        LooperInput in{LooperInput::Type::STEP_NAV, 0, 0, 0, 0, static_cast<int8_t>(dir > 0 ? 1 : -1), false};
        input_fifo_.PushBack(in);
    }

    /** The Slice slot window (0 or 1): key i plays slice i + offset. A looped note
     *  lights the key that plays its slice at the current window. */
    void SetSliceOffset(int off) { slice_offset_ = off > 0 ? 1 : 0; }

    /** Press + turn the tempo knob: scroll through every grid
     *  (1/4, 1/4T, 1/8, 1/8T, 1/16, 1/16T, 1/32, 1/32T, off). */
    void ScrollGrid(int turns)
    {
        int h = grid_home_ + turns;
        h     = h < 0 ? 0 : (h >= looper::kNumGrids ? looper::kNumGrids - 1 : h);
        grid_home_   = static_cast<int8_t>(h);
        grid_offset_ = 0;
        MarkGridChanged();
        if(cm_)
            cm_->cancelTap(); // a press used for turning shouldn't count toward tap tempo
    }

    /** Shift + turn the tempo knob: hop to the nearest straight / triplet grid
     *  just above or below the scrolled-to grid, and back. */
    void FlipGrid(int dir)
    {
        int o = grid_offset_ + (dir > 0 ? 1 : -1);
        o     = o < -1 ? -1 : (o > 1 ? 1 : o);
        const int a = grid_home_ + o;
        if(a >= 0 && a < looper::kNumGrids)
            grid_offset_ = static_cast<int8_t>(o);
        MarkGridChanged();
    }

    /** Grid used for new notes (index into looper::kGridUnits) */
    int ActiveGridIndex() const
    {
        const int a = grid_home_ + grid_offset_;
        return a < 0 ? 0 : (a >= looper::kNumGrids ? looper::kNumGrids - 1 : a);
    }
    int HomeGridIndex() const { return grid_home_; }

    /** True for a moment after the grid changes, so the keys can show it */
    bool ShowGrid() const
    {
        return grid_shown_ && daisy::System::GetNow() - grid_changed_ms_ < kGridShowMs;
    }

    /** Where we are within the bar (0 .. kUnitsPerBar - 1), for the tempo and grid
     *  LEDs. Follows the current engine's loop if it's playing, then the other
     *  engine's, then song time, then the clock since it was started. Updated once
     *  per audio block. */
    int32_t BarPhaseUnits() const { return bar_phase_; }

    // ------------- Chroma key transpose (main loop) -------------
    //
    // In Chroma, the pitch knob moves the keys instead of re-pitching the sample: a
    // key plays (and sends over MIDI) its note plus the transpose. Steps alternate a
    // fifth and a fourth, like TEMPO's stepped pitch, so two clicks make an octave:
    // 0, +7, +12, +19, +24 ... and 0, -5, -12, -17, -24 ..., up to 4 octaves either
    // way. Only notes you play (or place) from then on are affected; the loop keeps
    // its pitches.

    static constexpr int kMaxTransposeSteps = 8;  // 4 octaves
    static constexpr int kMaxTranspose      = 48; // semitones
    static constexpr int kKnobTurnsPerStep  = 4;  // detents per step, as TEMPO's knob

    int Transpose() const { return transpose_; }

    /** Set the transpose outright (from a preset, an A / B state or a loop slot). */
    void SetTranspose(int semis)
    {
        semis = semis < -kMaxTranspose ? -kMaxTranspose : (semis > kMaxTranspose ? kMaxTranspose : semis);
        transpose_step_ = StepForSemis(semis);
        transpose_      = static_cast<int8_t>(SemisForStep(transpose_step_));
        knob_turns_     = 0;
    }

    /** Turn the pitch knob in Chroma. */
    void StepTranspose(int turns)
    {
        knob_turns_ += turns;
        while(knob_turns_ >= kKnobTurnsPerStep)
        {
            knob_turns_ -= kKnobTurnsPerStep;
            if(transpose_step_ < kMaxTransposeSteps)
                transpose_step_++;
        }
        while(knob_turns_ <= -kKnobTurnsPerStep)
        {
            knob_turns_ += kKnobTurnsPerStep;
            if(transpose_step_ > -kMaxTransposeSteps)
                transpose_step_--;
        }
        transpose_ = static_cast<int8_t>(SemisForStep(transpose_step_));
    }

    // ------------- step view (main loop reads, audio callback writes) -------------
    //
    // The 15 white keys show 15 consecutive steps of the current quantize grid
    // (1/16 when the grid is off) of the current engine's loop, layer in view,
    // starting at view_start_. The end black keys slide the window: by the hidden
    // part of the current bar (green), to the next or previous bar (purple), or
    // past the loop's end into new dormant bars (red).

    /** Which engine the UI is on: the gestures, the step view and the Loop LED
     *  follow it. */
    void SetViewEngine(uint8_t engine) { view_engine_ = engine > 1 ? 1 : engine; }

    bool InStepView() const { return step_view_; }

    /** Grid the step view uses: the active grid, or 1/16 when that's "off". */
    int ViewGridIndex() const
    {
        const int a = ActiveGridIndex();
        return a == looper::kGridOff ? looper::kGridSixteenth : a;
    }
    int32_t ViewGridUnits() const { return looper::kGridUnits[ViewGridIndex()]; }

    /** Steps shown: always the 15 white keys. */
    int ViewSteps() const { return kViewSteps; }

    /** Bit i: a note of the view engine / layer starts in step i of the window. */
    uint32_t StepMask() const { return view_mask_; }
    /** Grid (index into kGridUnits) of the note(s) starting in step i, -1 if none. */
    int StepGridAt(int i) const { return i >= 0 && i < kViewSteps ? view_grid_[i] : -1; }
    /** Step of the window the playhead is in, -1 when off the window or stopped. */
    int PlayStep() const { return view_play_; }
    /** Steps of the window that are inside the loop or a dormant bar (editable). */
    int ActiveSteps() const { return view_active_steps_; }
    /** What the forward / back black keys will do. */
    Nav NavForward() const { return nav_fwd_; }
    Nav NavBack() const { return nav_back_; }

    /** The step (0-based, in the window) a white key stands for, or -1. */
    int StepIndexOfKey(int key) const { return looper_ui::WhiteIndex(key); }

    /** Keys (bit = Hardware::SwId) whose notes a step press places. Empty = none
     *  were held when the step view opened: the UI picks a random one per press. */
    uint32_t SelectedKeys() const { return selected_; }

    // ------------- audio callback side -------------

    /** A MIDI note in, for the engine it's played on (layer in view). sound: the
     *  looper sounds it (and stops it on the note-off); otherwise it's only recorded. */
    void MidiNoteOn(uint8_t engine, int key, float nn, uint8_t note, bool sound)
    {
        if(initialized_)
            core_[engine & 1].NoteOn(ViewCode(engine),
                                     static_cast<int8_t>(key),
                                     static_cast<int8_t>(nn),
                                     note,
                                     true,
                                     sound);
    }

    /** A MIDI note off. Returns true if the looper is sounding that note and stops
     *  it itself; false if the caller should stop it. Goes to both loops: the note
     *  may have started on the engine you were on before. */
    bool MidiNoteOff(int key)
    {
        if(!initialized_)
            return false;
        const bool a = core_[0].NoteOff(static_cast<int8_t>(key));
        const bool b = core_[1].NoteOff(static_cast<int8_t>(key));
        return a || b;
    }

    /** External MIDI Start / Stop (only called when following MIDI transport). */
    void ExternalStart()
    {
        if(!initialized_)
            return;
        // The downbeat is the first clock tick after Start: song time begins that
        // far in the future (negative now), and the loops count down to it.
        const uint32_t units = cm_->getTimelineUnits();
        const uint32_t into  = units % kTimelineUnitsPerTick;
        song_                = -static_cast<int32_t>(kTimelineUnitsPerTick - into);
        song_running_        = true;
        StartAtSong(0);
        StartAtSong(1);
    }
    void ExternalStop()
    {
        if(!initialized_)
            return;
        core_[0].Stop();
        core_[1].Stop();
        song_running_ = false;
    }

    /** CHOMPI key edge.
     *  shift_mode: mode switch down (the key is shift).
     *  opened_menu: this press opened the shift menu from the normal page
     *  (false while confirming a save / copy / erase, so those never count as taps). */
    void OnChompiKey(bool pressed, bool shift_mode, bool opened_menu)
    {
        if(!initialized_)
            return;
        if(pressed)
        {
            chompi_down_      = true;
            chompi_shift_     = shift_mode;
            chompi_candidate_ = shift_mode && opened_menu;
            chompi_other_     = false;
            chompi_press_ms_  = daisy::System::GetNow();
            chompi_press_pos_ = cm_->getTimelineUnits();
        }
        else
        {
            chompi_down_ = false;
            if(chompi_candidate_ && !chompi_other_
               && daisy::System::GetNow() - chompi_press_ms_ < kTapMaxMs)
            {
                Core().ChompiTap(chompi_press_pos_);
            }
            chompi_candidate_ = false;
        }
    }

    /** Loop key edge. */
    void OnLoopKey(bool pressed)
    {
        if(!initialized_)
            return;
        if(pressed)
        {
            loop_down_ = true;
            if(chompi_down_ && chompi_shift_)
            {
                // shift + Loop: undo (tap) or clear (hold), on the current engine's loop
                chompi_other_     = true;
                loop_shift_       = true;
                loop_clear_fired_ = false;
                loop_press_ms_    = daisy::System::GetNow();
            }
            else if(play_down_)
                StartViewHold(); // Play + Loop: step view after a second
        }
        else
        {
            loop_down_  = false;
            view_armed_ = false;
            if(loop_shift_ && !loop_clear_fired_)
            {
                Core().Undo();
                view_tick_ = 0; // show the result right away
            }
            loop_shift_ = false;
        }
    }

    /** Play key edge. A tap (released within a second, with nothing else involved)
     *  starts / stops both engines on the release. Held alone for a second it starts /
     *  stops only the engine you're on; held together with Loop for a second it
     *  toggles the step view instead. Ignored in the shift menu. */
    void OnPlayKey(bool pressed)
    {
        if(!initialized_)
            return;
        if(pressed)
        {
            play_down_     = true;
            play_tap_ok_   = !(chompi_down_ && chompi_shift_);
            play_press_ms_ = daisy::System::GetNow();
            if(loop_down_ && !loop_shift_)
                StartViewHold();
        }
        else
        {
            play_down_  = false;
            view_armed_ = false;
            if(play_tap_ok_)
                TogglePlay();
            play_tap_ok_ = false;
        }
    }

    /** One of the 25 keys went down / up. Returns true if the looper took the event:
     *  while Play + Loop are held, keys only choose what the step view will place, so
     *  they mustn't sound (or be released) through the UI. */
    bool OnKeyEdge(int key, bool pressed)
    {
        if(!initialized_ || key < kFirstKey || key > kLastKey)
            return false;
        const uint32_t bit = 1u << key;
        if(pressed)
        {
            if(!view_armed_)
                return false;
            swallowed_ = swallowed_ | bit;
            if(view_fired_ && step_view_)
                selected_ = selected_ | bit; // added to the selection after the view opened
            return true;
        }
        if(swallowed_ & bit)
        {
            swallowed_ = swallowed_ & ~bit;
            return true;
        }
        return false;
    }

    /** Any other key, encoder press, or encoder turn (cancels a CHOMPI tap). */
    void OnOtherInput()
    {
        if(chompi_down_)
            chompi_other_ = true;
    }

    /** Once per audio block, before the engines' Prepare(). */
    void Process()
    {
        if(!initialized_)
            return;

        const bool     sync     = cm_->getClockMode() == SYNC;
        const uint32_t timeline = cm_->getTimelineUnits();
        const uint32_t now_ms   = daisy::System::GetNow();
        const uint32_t now_us   = daisy::System::GetUs();

        // song time follows the same timeline as the loops
        if(song_have_tl_)
        {
            const int32_t d = static_cast<int32_t>(timeline - song_last_tl_);
            if(d > 0)
            {
                song_last_tl_ = timeline;
                if(song_running_)
                    song_ += d > looper::kUnitsPerBar ? looper::kUnitsPerBar : d;
            }
        }
        else
        {
            song_last_tl_ = timeline;
            song_have_tl_ = true;
        }

        // A new loop snaps its beat 1 to the nearest beat: of the MIDI clock, or of
        // song time when it joins a reference loop that's playing.
        const int32_t clock_ph = cm_->getBeatPhaseUnits();
        for(int i = 0; i < 2; i++)
        {
            const bool join = song_running_ && ref_ >= 0 && ref_ != i && HasPlayhead(core_[ref_]);
            core_[i].SetSyncInfo(sync || join, sync ? clock_ph : Mod(song_, looper::kUnitsPerBeat));
            core_[i].SetRecordGrid(ActiveGridIndex());
            core_[i].Process(timeline, now_us);
        }

        while(!input_fifo_.IsEmpty())
        {
            const LooperInput in = input_fifo_.PopFront();
            switch(in.type)
            {
                case LooperInput::Type::NOTE_ON:
                    core_[in.engine & 1].NoteOn(in.engine, in.key, in.nn, in.note, false, in.sound);
                    break;
                case LooperInput::Type::NOTE_OFF:
                    // to both loops: the key may have started on the other engine
                    core_[0].NoteOff(in.key);
                    core_[1].NoteOff(in.key);
                    break;
                case LooperInput::Type::STEP_EDIT: StepEdit(in); break;
                case LooperInput::Type::STEP_NAV: StepNav(in.step, now_ms); break;
                case LooperInput::Type::SLOT_SAVE: SaveSlot(in.engine & 1, in.key, in.step, in.sound); break;
                case LooperInput::Type::SLOT_LOAD: LoadSlot(in.engine & 1, in.key, in.step); break;
            }
        }

        // loops that started or went away since the last block
        TrackLoops();

        // first note with nothing else playing (free clock): realign the clock's beat
        bool reset = core_[0].ConsumeClockResetRequest();
        reset      = core_[1].ConsumeClockResetRequest() || reset;
        if(reset)
        {
            cm_->setNow(0);
            cm_->setNow(1);
            cm_->setNow(2);
            clock_origin_units_ = timeline;
        }

        // bar phase for the LEDs: the current engine's loop, the other one's, song
        // time, or the clock since it started
        {
            const looper::LoopCore *src = nullptr;
            if(HasPlayhead(Core()) && Core().IsRunning())
                src = &Core();
            else if(HasPlayhead(Other()) && Other().IsRunning())
                src = &Other();
            int32_t p;
            if(src)
                p = src->GetPosition();
            else if(song_running_)
                p = song_;
            else
                p = static_cast<int32_t>(
                    timeline - (sync ? cm_->getSongOriginUnits() : clock_origin_units_));
            bar_phase_ = Mod(p, looper::kUnitsPerBar);
        }

        // Play held alone for a second: just the engine you're on
        if(play_down_ && play_tap_ok_ && !loop_down_ && now_ms - play_press_ms_ >= kPlayHoldMs)
        {
            play_tap_ok_ = false;
            ToggleEngine(view_engine_ & 1);
        }

        // Play + Loop held for a second: switch views
        if(view_armed_ && !view_fired_ && now_ms - view_press_ms_ >= kViewHoldMs)
        {
            view_fired_ = true;
            ToggleStepView();
        }

        // keep the step display current (every 8th block is plenty)
        if(step_view_)
        {
            if((view_tick_ & 7) == 0)
                UpdateStepView(now_ms);
            view_tick_++;
        }

        // shift + hold Loop: clear the current engine's loop
        if(loop_shift_ && loop_down_ && !loop_clear_fired_
           && now_ms - loop_press_ms_ >= kClearHoldMs)
        {
            Core().Clear();
            loop_clear_fired_ = true;
        }
    }

    // ------------- state for LEDs etc. -------------

    /** The transport: song time running (MIDI clock out follows it). */
    bool IsRunning() const { return initialized_ && song_running_; }
    /** Is this engine's loop playing (or counting down to its entry)? */
    bool EngineRunning(uint8_t engine) const { return initialized_ && core_[engine & 1].IsRunning(); }
    /** The current engine's loop. */
    looper::State GetState() const { return Core().GetState(); }
    bool          HasLoop() const { return Core().HasLoop(); }
    bool          IsFull() const { return Core().IsFull(); }

    /** Grid of the looped note last started on an engine voice / key id (0-39) of the
     *  layer in view, or -1 if that key was last played by hand. For the key LEDs. */
    int KeyGrid(int key) const { return key >= 0 && key < kNumKeyIds ? key_grid_[key] : -1; }

    // ------------- looper::Output -------------

    void LoopNoteOn(const looper::Event &e) override
    {
        const uint8_t eng   = e.engine & 1;
        const int     layer = (e.engine >> 1) & 1;
        const int     v     = StartVoice(eng, layer, e.key, e.nn, e.note);
        engines_[eng]->request_fifo.PushBack(KeyRequest(KeyRequest::Type::START,
                                                        static_cast<float>(e.nn),
                                                        v + kLayerKeyOffset * layer,
                                                        127.f,
                                                        KeyRequest::Source::SEQUENCER));
        if(v >= 0 && v < kNumKeyIds && layer == view_layer_[eng])
            key_grid_[v] = static_cast<int8_t>(e.grid);
        if(!(e.flags & looper::kFlagFromMidi))
            hw_->queueMidiNote(midi_ch_[eng], e.note, 127, NoteOn);
    }

    void LoopNoteOff(uint8_t engine, int8_t key, uint8_t note, bool from_midi) override
    {
        const uint8_t eng   = engine & 1;
        const int     layer = (engine >> 1) & 1;
        engines_[eng]->request_fifo.PushBack(KeyRequest(KeyRequest::Type::STOP,
                                                        0.f,
                                                        VoiceOf(eng, layer, key, note) + kLayerKeyOffset * layer,
                                                        127.f,
                                                        KeyRequest::Source::SEQUENCER));
        if(!from_midi)
            hw_->queueMidiNote(midi_ch_[eng], note, 127, NoteOff);
    }

    /** A note you played starts sounding. Sent as Source::USER, exactly like a key
     *  press: the engines keep a voice going while either your hand (USER) or the
     *  loop (SEQUENCER) wants it, so a looped note ending can't cut a held key. */
    void LiveNoteOn(const looper::Event &e) override
    {
        const uint8_t eng   = e.engine & 1;
        const int     layer = (e.engine >> 1) & 1;
        const int     v     = StartVoice(eng, layer, e.key, e.nn, e.note);
        engines_[eng]->request_fifo.PushBack(KeyRequest(KeyRequest::Type::START,
                                                        static_cast<float>(e.nn),
                                                        v + kLayerKeyOffset * layer,
                                                        127.f,
                                                        KeyRequest::Source::USER));
        if(v >= 0 && v < kNumKeyIds && layer == view_layer_[eng])
            key_grid_[v] = -1; // played by hand: white
        if(!(e.flags & looper::kFlagFromMidi))
            hw_->queueMidiNote(midi_ch_[eng], e.note, 127, NoteOn);
    }

    void LiveNoteOff(const looper::Event &e) override
    {
        const uint8_t eng   = e.engine & 1;
        const int     layer = (e.engine >> 1) & 1;
        engines_[eng]->request_fifo.PushBack(KeyRequest(KeyRequest::Type::STOP,
                                                        static_cast<float>(e.nn),
                                                        VoiceOf(eng, layer, e.key, e.note) + kLayerKeyOffset * layer,
                                                        127.f,
                                                        KeyRequest::Source::USER));
        if(!(e.flags & looper::kFlagFromMidi))
            hw_->queueMidiNote(midi_ch_[eng], e.note, 127, NoteOff);
    }

  private:
    static constexpr int kLowestKeyNote  = 48; // MIDI note of key 1 (C3) in Chroma
    static constexpr int kHighestKeyNote = 72; // MIDI note of key 15 (C5)

    static int32_t Mod(int32_t a, int32_t m)
    {
        int32_t r = a % m;
        return r < 0 ? r + m : r;
    }

    /** Engine code: an engine and one of its layers, as the loops store it. */
    static uint8_t Code(uint8_t engine, int layer)
    {
        return static_cast<uint8_t>((engine & 1) | ((layer & 1) << 1));
    }
    uint8_t ViewCode(uint8_t engine) const { return Code(engine, view_layer_[engine & 1]); }

    /** The current engine's loop, and the other one. */
    looper::LoopCore       &Core() { return core_[view_engine_ & 1]; }
    const looper::LoopCore &Core() const { return core_[view_engine_ & 1]; }
    looper::LoopCore       &Other() { return core_[(view_engine_ & 1) ^ 1]; }
    const looper::LoopCore &Other() const { return core_[(view_engine_ & 1) ^ 1]; }

    static bool HasPlayhead(const looper::LoopCore &c)
    {
        const looper::State st = c.GetState();
        return st == looper::State::RECORDING || st == looper::State::PLAYING
               || st == looper::State::OVERDUB;
    }

    // ------------- song time -------------

    /** Where an engine's beat 1 falls in song time, within the reference loop
     *  (the reference's own offset is 0). */
    int32_t Offset(int i) const
    {
        if(i == ref_)
            return 0;
        return ref_len_ > 0 ? Mod(offset_[i], ref_len_) : offset_[i];
    }

    /** Start an engine where song time puts it. Its loop's position is song time
     *  minus its offset: negative means its beat 1 is still to come in this
     *  reference pass, so it counts down silently and enters on its beat. An engine
     *  without a loop just runs, so its first notes follow the grid. */
    void StartAtSong(int i)
    {
        if(!HasPlayhead(core_[i]))
        {
            core_[i].Start();
            return;
        }
        core_[i].StartAt(song_ - Offset(i));
    }

    /** Notice loops that began (a first note, or the step view creating one) or went
     *  away (cleared, or the first take undone) since the last block. */
    void TrackLoops()
    {
        if(ref_ >= 0 && core_[ref_].GetLength() > 0)
            ref_len_ = core_[ref_].GetLength();

        for(int i = 0; i < 2; i++)
        {
            const bool has = HasPlayhead(core_[i]);
            if(has && !had_loop_[i])
                NewLoop(i);
            else if(!has && had_loop_[i])
                LoopGone(i);
            had_loop_[i] = has;
        }

        // the transport runs: an engine without a loop runs with it
        if(song_running_)
            for(int i = 0; i < 2; i++)
                if(!HasPlayhead(core_[i]) && !core_[i].IsRunning())
                    core_[i].Start();
    }

    /** Engine i's loop just began. */
    void NewLoop(int i)
    {
        const int o = i ^ 1;
        if(song_running_ && ref_ == o && HasPlayhead(core_[o]))
        {
            // joining the reference: remember where our beat 1 falls in it
            offset_[i] = song_ - core_[i].GetPosition();
        }
        else if(!song_running_ && HasPlayhead(core_[o]))
        {
            // the transport starts with this new loop, and the other engine's loop
            // (the reference) starts with it from its top
            ref_         = o;
            offset_[o]   = 0;
            offset_[i]   = 0;
            song_        = core_[i].GetPosition();
            song_running_ = true;
            if(core_[o].GetLength() > 0)
                ref_len_ = core_[o].GetLength();
            StartAtSong(o);
        }
        else
        {
            // nothing else: this loop is the reference, its beat 1 is song time 0
            ref_          = i;
            offset_[i]    = 0;
            song_         = core_[i].GetPosition();
            song_running_ = true;
        }
    }

    /** Engine i's loop went away. If it was the reference, the other loop becomes
     *  the reference, and song time shifts so that nothing you hear jumps. */
    void LoopGone(int i)
    {
        if(ref_ == i)
        {
            const int o = i ^ 1;
            if(HasPlayhead(core_[o]))
            {
                song_ -= Offset(o);
                offset_[o] = 0;
                ref_       = o;
                ref_len_   = core_[o].GetLength();
            }
            else
            {
                ref_     = -1;
                ref_len_ = 0;
            }
        }
        offset_[i] = 0;
    }

    /** Play tap: start both engines (the reference from its top, the other at its
     *  offset), or stop everything. */
    void TogglePlay()
    {
        const bool start = !song_running_;
        if(start)
        {
            song_         = 0;
            song_running_ = true;
            StartAtSong(0);
            StartAtSong(1);
        }
        else
        {
            core_[0].Stop();
            core_[1].Stop();
            song_running_ = false;
        }
        TransportChanged(start);
    }

    /** Play held for a second: start or stop just this engine. Stopping the last
     *  running engine stops the transport; starting one from silence starts song
     *  time where this engine's beat 1 sits, so the other comes in aligned later. */
    void ToggleEngine(int e)
    {
        looper::LoopCore &c = core_[e];
        if(c.IsRunning())
        {
            c.Stop();
            if(!core_[e ^ 1].IsRunning())
            {
                song_running_ = false;
                TransportChanged(false);
            }
        }
        else if(song_running_)
        {
            StartAtSong(e);
        }
        else
        {
            song_         = HasPlayhead(c) ? Offset(e) : 0;
            song_running_ = true;
            StartAtSong(e);
            TransportChanged(true);
        }
    }

    /** The transport started or stopped: realign the internal clock's beat and send
     *  MIDI Start / Stop (internal-clock mode). */
    void TransportChanged(bool start)
    {
        if(cm_->getClockMode() == FREE)
        {
            if(start)
            {
                // restart the clock's beat so the delay and MIDI clock line up
                cm_->setNow(0);
                cm_->setNow(1);
                cm_->setNow(2);
                clock_origin_units_ = cm_->getTimelineUnits();
            }
            if(transport_out_)
                hw_->queueMidiTransport(midi_ch_[0], start);
        }
    }

    // ------------- loop slots (audio callback) -------------

    /** Copy engine e's loop into a slot: its notes (positions quantized, erased and
     *  still-held notes left out), length, and offset. */
    void SaveSlot(int e, int bank, int slot, bool write)
    {
        if(!LoopSlotStore::InRange(bank))
            return;
        const looper::LoopCore &c = core_[e];
        if(c.GetLength() <= 0 || !HasPlayhead(c))
            return; // no closed loop: the slot stays as it was
        LoopSlot &d = loop_store.At(e, bank, slot);
        uint32_t  n = 0;
        for(size_t i = 0; i < c.GetNumEvents() && n < looper::kMaxEvents; i++)
        {
            const looper::Event &ev = c.GetEvent(i);
            if(ev.flags & (looper::kFlagHeld | looper::kFlagErased))
                continue;
            looper::Event x = ev;
            x.pos           = c.Quantized(ev);
            x.flags         = looper::kFlagSnapped;
            d.ev[n++]       = x;
        }
        d.n       = n;
        d.len     = c.GetLength();
        d.offset  = Offset(e);
        d.was_ref = ref_ == e ? 1 : 0;
        d.valid   = 1;
        if(write)
            loop_store.RequestWrite(e, bank, slot);
    }

    /** Replace engine e's loop with a slot's, placed where song time puts it: as the
     *  reference if the other engine has no loop, otherwise at the slot's offset
     *  (counting down if its entry hasn't come yet in this reference pass). */
    void LoadSlot(int e, int bank, int slot)
    {
        if(!LoopSlotStore::InRange(bank))
            return;
        const LoopSlot &s = loop_store.At(e, bank, slot);
        if(!s.valid || s.len <= 0)
            return;
        looper::LoopCore &c = core_[e];
        const int         o = e ^ 1;

        c.Clear();
        c.EnsureLoop(0, s.len / looper::kUnitsPerBar);
        c.ConsumeClockResetRequest(); // a recalled loop doesn't move the clock
        c.BeginEditPass();
        for(uint32_t i = 0; i < s.n && i < looper::kMaxEvents; i++)
        {
            const looper::Event &ev = s.ev[i];
            c.InsertNote(ev.engine, ev.key, ev.nn, ev.note, ev.pos, ev.dur_us, ev.grid);
        }

        if(!HasPlayhead(core_[o]))
        {
            ref_        = e;
            offset_[e]  = 0;
            ref_len_    = c.GetLength();
        }
        else if(ref_ == e)
        {
            offset_[e] = 0;
            ref_len_   = c.GetLength();
        }
        else
        {
            ref_       = o;
            offset_[e] = s.was_ref ? 0 : s.offset;
        }
        had_loop_[e] = true;

        if(song_running_)
            c.StartAt(song_ - Offset(e));
        else
            c.Stop();
        view_tick_ = 0;
    }

    // ------------- notes to voices -------------

    /** Transpose in semitones for a knob step: fifths and fourths, two steps an octave. */
    static int SemisForStep(int step)
    {
        const int m = step < 0 ? -step : step;
        const int t = 12 * (m / 2) + ((m & 1) ? (step > 0 ? 7 : 5) : 0);
        return step < 0 ? -t : t;
    }

    /** The knob step nearest a transpose in semitones (inverse of SemisForStep). */
    static int StepForSemis(int semis)
    {
        const int m = semis < 0 ? -semis : semis;
        const int s = 2 * (m / 12) + ((m % 12) ? 1 : 0);
        return semis < 0 ? -s : s;
    }

    /** The engine voice for a note (without the layer offset): the key that plays it
     *  right now, so that key's LED lights. Chroma: the key that plays this pitch at
     *  the current transpose. Slice: the key that plays this slice at the current slot
     *  window. A pitch / slice no key reaches right now gets a voice id of its own
     *  (no LED). */
    int VoiceForNote(uint8_t engine, int8_t key, int8_t nn, uint8_t note) const
    {
        if(engine != 0)
        {
            int slice = -1;
            if(nn >= 1)
                slice = nn - 1;
            else
            {
                const int i = looper_ui::WhiteIndex(key);
                if(i >= 0)
                    slice = i + slice_offset_;
            }
            if(slice < 0)
                return key; // not a slice key (the engine ignores it)
            const int i = slice - slice_offset_;
            if(i >= 0 && i < kViewSteps)
                return looper_ui::kWhiteKeys[i];
            return 200 + slice; // off the keyboard right now: unique, no LED
        }
        const int n = static_cast<int>(note) - transpose_;
        if(n >= kLowestKeyNote && n <= kHighestKeyNote)
            return looper_ui::kKeyOrder[n - kLowestKeyNote];
        return 200 + n + kMaxTranspose; // off the keyboard: unique, no LED (ids > 40)
    }

    /** Pick the voice for a note that starts now, and remember it for its note-off
     *  (the transpose or slot window may change in between). Per layer. */
    int StartVoice(uint8_t engine, int layer, int8_t key, int8_t nn, uint8_t note)
    {
        const int v = VoiceForNote(engine, key, nn, note);
        if(engine == 0)
            chroma_voice_[layer][note & 127] = static_cast<int16_t>(v);
        else if(key >= 0 && key < 32)
            slice_voice_[layer][key] = static_cast<int16_t>(v);
        return v;
    }

    int VoiceOf(uint8_t engine, int layer, int8_t key, uint8_t note) const
    {
        if(engine == 0)
            return chroma_voice_[layer][note & 127];
        return key >= 0 && key < 32 ? slice_voice_[layer][key] : key;
    }

    /** options.json grid value (notes per whole note, 0 = off) -> grid index */
    static int8_t GridIndexFromNotes(uint8_t notes)
    {
        for(int i = 0; i < looper::kNumGrids; i++)
            if(looper::kGridNotes[i] == notes)
                return static_cast<int8_t>(i);
        return looper::kGridSixteenth;
    }

    void MarkGridChanged()
    {
        grid_changed_ms_ = daisy::System::GetNow();
        grid_shown_      = true;
    }

    // ------------- step view -------------

    /** Play and Loop are both down: start the one-second count. */
    void StartViewHold()
    {
        view_armed_    = true;
        view_fired_    = false;
        view_press_ms_ = daisy::System::GetNow();
        play_tap_ok_   = false; // this Play press is part of a gesture, not a tap
    }

    void ToggleStepView()
    {
        step_view_ = !step_view_;
        if(step_view_)
        {
            // the keys held right now are what step presses will place
            uint32_t sel = 0;
            for(int k = kFirstKey; k <= kLastKey; k++)
                if(hw_->button_sr.State(k))
                    sel |= 1u << k;
            selected_     = sel;
            view_tick_    = 0;
            nav_ms_       = 0;
            view_core_    = view_engine_ & 1;
            view_start_   = FollowStart(PlayheadUnits());
            play_in_view_ = false;
        }
        else
        {
            // leaving the view drops dormant bars
            core_[0].TrimDormantBars(0);
            core_[1].TrimDormantBars(0);
        }
    }

    /** Steps per bar at the view grid. */
    int32_t StepsPerBar() const { return looper::kUnitsPerBar / ViewGridUnits(); }

    /** Bars a new loop needs to fill the 15-key window. */
    int32_t SeedBars() const
    {
        const int32_t spb = StepsPerBar();
        return (kViewSteps + spb - 1) / spb;
    }

    /** How far the step view may reach in the current engine's loop: its length plus
     *  its dormant bars, the bars recorded so far on a first pass, or enough empty
     *  bars to fill the window when there's no loop yet. */
    int32_t EditLimit() const
    {
        const looper::LoopCore &c = Core();
        if(c.GetLength() > 0)
            return c.EditLength();
        if(c.GetState() == looper::State::RECORDING)
        {
            int32_t p = c.GetPosition();
            if(p < 0)
                p = 0;
            return (p / looper::kUnitsPerBar + 1) * looper::kUnitsPerBar;
        }
        return SeedBars() * looper::kUnitsPerBar;
    }

    /** Where the playhead is for the view: the current engine's loop position, or
     *  the bar phase when it has no loop yet. */
    int32_t PlayheadUnits() const
    {
        const looper::LoopCore &c = Core();
        int32_t pos = HasPlayhead(c) ? c.GetPosition() : (IsRunning() ? bar_phase_ : 0);
        return pos < 0 ? 0 : pos;
    }

    /** Is the playhead the view shows moving? (The current engine's loop playing, or
     *  the transport when it has no loop yet.) */
    bool ViewRunning() const
    {
        const looper::LoopCore &c = Core();
        return HasPlayhead(c) ? c.IsRunning() && c.GetPosition() >= 0 : IsRunning();
    }

    /** Window start that shows `pos`: its bar's start, or, when the bar is wider
     *  than the window, a window ending on its step. */
    int32_t FollowStart(int32_t pos) const
    {
        const int32_t g = ViewGridUnits();
        const int32_t w = kViewSteps * g;
        int32_t s = (pos / looper::kUnitsPerBar) * looper::kUnitsPerBar;
        if(pos >= s + w)
            s = (pos / g - (kViewSteps - 1)) * g;
        return ClampStart(s);
    }

    /** Keep a window start on the grid and inside the editable range. */
    int32_t ClampStart(int32_t s) const
    {
        const int32_t g = ViewGridUnits();
        int32_t max_start = EditLimit() - kViewSteps * g;
        if(max_start < 0)
            max_start = 0;
        if(s > max_start)
            s = max_start;
        if(s < 0)
            s = 0;
        return s - (s % g);
    }

    /** What the end keys would do from the current window. */
    void UpdateNav()
    {
        const looper::LoopCore &c = Core();
        const int32_t g     = ViewGridUnits();
        const int32_t w     = kViewSteps * g;
        const int32_t bar   = looper::kUnitsPerBar;
        const int32_t limit = EditLimit();
        const int32_t end   = view_start_ + w;

        if(end >= limit)
        {
            const bool can_add = c.GetLength() > 0 && c.GetState() != looper::State::RECORDING
                                 && limit / bar < looper::kMaxBars;
            nav_fwd_ = can_add ? Nav::ADD : Nav::OFF;
        }
        else
        {
            const int32_t bar_end = ((end - 1) / bar + 1) * bar;
            nav_fwd_              = end < bar_end ? Nav::WITHIN : Nav::PAGE;
        }

        if(view_start_ <= 0)
            nav_back_ = Nav::OFF;
        else
        {
            const int32_t bar_start = (view_start_ / bar) * bar;
            nav_back_               = view_start_ > bar_start ? Nav::WITHIN : Nav::PAGE;
        }
    }

    /** A forward / back press (audio callback). */
    void StepNav(int dir, uint32_t now_ms)
    {
        if(!step_view_)
            return;
        UpdateNav();
        const int32_t g   = ViewGridUnits();
        const int32_t w   = kViewSteps * g;
        const int32_t bar = looper::kUnitsPerBar;
        if(dir > 0)
        {
            const int32_t end = view_start_ + w;
            switch(nav_fwd_)
            {
                case Nav::WITHIN:
                {
                    const int32_t bar_end = ((end - 1) / bar + 1) * bar;
                    const int32_t hidden  = bar_end - end;
                    view_start_ += hidden < w ? hidden : w;
                }
                break;
                case Nav::PAGE: view_start_ = ((end - 1) / bar + 1) * bar; break;
                case Nav::ADD:
                {
                    // enough dormant bars to fill the window, like seeding a new loop
                    const int32_t old_limit = EditLimit();
                    int32_t       added     = 0;
                    for(int32_t i = 0; i < SeedBars(); i++)
                        if(Core().AppendDormantBar())
                            added++;
                    if(added > 0)
                        view_start_ = old_limit; // the first new bar's start
                }
                break;
                default: break;
            }
        }
        else
        {
            switch(nav_back_)
            {
                case Nav::WITHIN:
                {
                    const int32_t bar_start = (view_start_ / bar) * bar;
                    const int32_t hidden    = view_start_ - bar_start;
                    view_start_ -= hidden < w ? hidden : w;
                }
                break;
                case Nav::PAGE: view_start_ -= w; break;
                default: break;
            }
        }
        view_start_ = ClampStart(view_start_);
        TrimDormantToView();
        view_start_ = ClampStart(view_start_);
        nav_ms_       = now_ms;
        play_in_view_ = false;
        view_tick_    = 0; // redraw now
    }

    /** Dormant bars the window no longer reaches are dropped. */
    void TrimDormantToView()
    {
        looper::LoopCore &c   = Core();
        const int32_t     len = c.GetLength();
        if(len <= 0 || c.GetDormantBars() == 0)
            return;
        const int32_t end = view_start_ + kViewSteps * ViewGridUnits();
        int32_t keep = 0;
        if(end > len)
            keep = (end - 1) / looper::kUnitsPerBar + 1 - len / looper::kUnitsPerBar;
        c.TrimDormantBars(keep);
    }

    void UpdateStepView(uint32_t now_ms)
    {
        // the engine changed: drop the old loop's dormant bars, show the new one's
        // playhead
        if(view_core_ != (view_engine_ & 1))
        {
            core_[view_core_].TrimDormantBars(0);
            view_core_    = view_engine_ & 1;
            nav_ms_       = 0;
            view_start_   = FollowStart(PlayheadUnits());
            play_in_view_ = false;
        }

        const looper::LoopCore &c    = Core();
        const uint8_t           code = ViewCode(view_engine_);
        const int32_t g       = ViewGridUnits();
        const int32_t w       = kViewSteps * g;
        const bool    has     = HasPlayhead(c);
        const int32_t pos     = PlayheadUnits();
        const bool    running = ViewRunning();

        view_start_ = ClampStart(view_start_);

        // follow the playhead when it runs off the window, unless you've just navigated
        const bool in_view = running && pos >= view_start_ && pos < view_start_ + w;
        if(running && !in_view && play_in_view_ && now_ms - nav_ms_ >= kNavHoldMs)
        {
            view_start_ = FollowStart(pos);
            TrimDormantToView();
            view_start_ = ClampStart(view_start_);
        }
        play_in_view_ = running && pos >= view_start_ && pos < view_start_ + w;

        const int32_t limit = EditLimit();
        int n               = static_cast<int>((limit - view_start_) / g);
        view_active_steps_  = n < 0 ? 0 : (n > kViewSteps ? kViewSteps : n);

        uint32_t mask = 0;
        for(int i = 0; i < kViewSteps; i++)
        {
            const int32_t from = view_start_ + i * g;
            const int grid = has ? c.StepGrid(code, from, from + g) : -1;
            view_grid_[i]  = static_cast<int8_t>(grid);
            if(grid >= 0)
                mask |= 1u << i;
        }
        view_mask_ = mask;
        view_play_ = play_in_view_ ? static_cast<int8_t>((pos - view_start_) / g) : -1;

        UpdateNav();
    }

    /** One step of a step press (several for a chord, first = the first), in the
     *  loop of the engine the note belongs to, on its layer. */
    void StepEdit(const LooperInput &in)
    {
        looper::LoopCore &c    = core_[in.engine & 1];
        const int32_t     g    = ViewGridUnits();
        const int32_t     from = view_start_ + static_cast<int32_t>(in.step) * g;
        if(in.sound) // first note of this press: decide between erase and add
        {
            edit_ok_ = in.step >= 0 && in.step < view_active_steps_; // past the end: inert
            if(edit_ok_)
            {
                c.EnsureLoop(bar_phase_, SeedBars());
                c.BeginEditPass();
                edit_erase_ = c.HasNotesIn(in.engine, from, from + g);
                if(edit_erase_)
                    c.EraseRange(in.engine, from, from + g);
            }
        }
        if(edit_ok_ && !edit_erase_)
            c.InsertNote(in.engine, in.key, in.nn, in.note, from, StepDurUs(g),
                         static_cast<uint8_t>(ViewGridIndex()));
        view_tick_ = 0; // show it right away
    }

    /** Length of one step at the current tempo, in µs. (clockManager's interval is
     *  half a beat, so a step of g units is g * interval / 384.) */
    uint32_t StepDurUs(int32_t g) const
    {
        return static_cast<uint32_t>(g) * static_cast<uint32_t>(cm_->getInterval()) / 384u;
    }

    looper::LoopCore core_[2]; // one loop per engine: [0] Chroma, [1] Slice
    LayerSwitcher   *switcher_ = nullptr;
    volatile uint8_t view_layer_[2]; // layer in view, per engine

    // song time: set and read in the audio callback
    int32_t  song_;          // units since the reference loop's beat 1 (Play)
    bool     song_running_;  // the transport
    bool     song_have_tl_;
    uint32_t song_last_tl_;
    int8_t   ref_;           // the reference engine (its beat 1 is song time 0), -1 none
    int32_t  ref_len_;       // its length, once known
    int32_t  offset_[2];     // where each engine's beat 1 falls in song time (raw)
    bool     had_loop_[2];   // had a loop last block

    BaseEngine       **engines_ = nullptr;
    chompi::Hardware  *hw_      = nullptr;
    clockManager      *cm_      = nullptr;

    daisy::FIFO<LooperInput, 64> input_fifo_;

    uint8_t midi_ch_[2];
    bool    transport_out_;
    bool    initialized_ = false;

    // quantize grid: set from the UI (main loop), read in the audio callback
    volatile int8_t grid_home_   = looper::kGridSixteenth;
    volatile int8_t grid_offset_ = 0;
    uint32_t        grid_changed_ms_ = 0;
    bool            grid_shown_      = false;

    // bar phase for the LEDs: set in the audio callback, read by the UI (main loop)
    volatile int32_t bar_phase_          = 0;
    uint32_t         clock_origin_units_ = 0; // timeline position the clock last started at

    // Chroma key transpose: set from the UI (main loop), read in the audio callback
    volatile int8_t transpose_      = 0; // semitones
    int             transpose_step_ = 0; // knob steps from 0
    int             knob_turns_     = 0; // detents toward the next step
    int16_t         chroma_voice_[kNumLayers][128] = {}; // voice used for each Chroma note, per layer
    volatile int8_t key_grid_[kNumKeyIds];   // grid of the note on each key id, -1 = by hand

    // Slice slot window (set from the UI), and the voice each Slice key's note uses
    volatile int8_t slice_offset_;
    int16_t         slice_voice_[kNumLayers][32];

    // CHOMPI key gesture
    bool     chompi_down_;
    bool     chompi_shift_;
    bool     chompi_candidate_;
    bool     chompi_other_;
    uint32_t chompi_press_ms_;
    uint32_t chompi_press_pos_;

    // Loop key gesture
    bool     loop_down_;
    bool     loop_shift_;
    bool     loop_clear_fired_;
    uint32_t loop_press_ms_;

    // Play key: tap = both engines, hold = this engine, + Loop = step view
    bool     play_down_;
    bool     play_tap_ok_;   // release toggles the transport; also gates the hold
    uint32_t play_press_ms_;
    bool     view_armed_;    // Play and Loop both down
    bool     view_fired_;    // this hold already switched views
    uint32_t view_press_ms_;

    // step view: written in the audio callback, read by the UI
    volatile bool     step_view_;
    volatile uint8_t  view_engine_ = 0; // the engine the UI is on
    uint8_t           view_core_;       // the loop the step view last showed
    volatile uint32_t selected_;        // keys whose notes a step press places (bit = SwId)
    uint32_t          swallowed_;       // keys taken while Play + Loop are held
    uint8_t           view_tick_;
    int32_t           view_start_;      // loop position of the window's first step
    volatile uint32_t view_mask_;
    volatile int8_t   view_grid_[kViewSteps]; // grid of each step's note(s), -1 = none
    volatile int8_t   view_play_;
    int               view_active_steps_; // steps of the window inside the editable range
    volatile Nav      nav_fwd_;
    volatile Nav      nav_back_;
    uint32_t          nav_ms_;            // last nav press
    bool              play_in_view_;      // the playhead was inside the window last update
    bool              edit_ok_;           // current press: within the editable range
    bool              edit_erase_;        // current press: erasing rather than adding
};