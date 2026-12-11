#pragma once
/** LOOPER: loop slots. Every sample bank of each engine has two loop slots, A and B,
 *  kept in SDRAM (loop_store) and on the SD card (LoopFiles.h). A slot belongs to the
 *  bank layer 1 plays when it's saved or recalled. It holds one engine's loop (both
 *  layers), its offset against the reference loop, and the sound it was saved with:
 *  each layer's bank and knob values, the Chroma transpose, the effects and the
 *  tempo. */
#include <cstdint>
#include "LoopCore.h"

/** Values kept per layer in a slot: pitch, start, end, volume, attack, release,
 *  filter, pan, reducer, loop, sustain (knob positions, 0-1). */
constexpr int kSlotLayerValues = 11;
/** Effect values kept in a slot: magic knob, magic mix, randomness, feedback,
 *  compressor. */
constexpr int kSlotFxValues = 5;
constexpr int kNumBanks     = 15; // sample banks per engine (1-15)

/** A saved loop: one engine's notes (both layers) and the sound it was saved with.
 *  The layout up to `bank` is the version-1 file format; `bank` and `tempo_x2` were
 *  added in version 2 (LoopFiles.h converts version-1 files). `tempo_x2` took the
 *  place of two reserved bytes that every earlier version-2 file has as zero, so
 *  those files load unchanged and simply have no tempo. */
struct LoopSlot
{
    uint8_t  valid;         // holds a loop
    uint8_t  was_ref;       // was the reference loop when saved (offset 0)
    uint8_t  view_layer;    // layer in view when saved (for reference; recall keeps the view)
    uint8_t  v1_other_bank; // version-1 files only: the bank of the layer not in view
    int8_t   transpose;     // Chroma key transpose
    uint8_t  layer_ok[2];   // layer values below are set
    uint8_t  reserved;
    int32_t  len;           // loop length in units
    int32_t  offset;        // where its beat 1 fell in the reference loop
    uint32_t n;             // notes
    float    layer[2][kSlotLayerValues];
    float    fx[kSlotFxValues];
    // ---- version 2 ----
    uint8_t  bank[2];       // bank (1-15) each layer played, 0 = none
    uint16_t tempo_x2;      // tempo when saved, in TEMPO's clock units (2 x BPM);
                            // 0 = not saved (older files)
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