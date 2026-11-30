#pragma once
/** LOOPER: loop slots on the SD card.
 *
 *  One file per slot in the LOOPS folder: LOOPS/C03A.LOP is Chroma, bank 3, slot A
 *  (S for Slice, banks 01-15, A / B). A file is a small header, the slot's settings
 *  and offset (LoopSlot up to its notes), then its notes.
 *
 *  Everything runs from the SD callback (TEMPO's low-priority SD timer, where its
 *  own sample and preset writing happens), one file per call: first every slot is
 *  read back at boot, once the samples have loaded (Begin), then the slots flagged
 *  in loop_store are written or deleted as they come up. Data goes through a small
 *  buffer in internal RAM, never straight from SDRAM.
 */
#include <cstddef>
#include <cstdio>
#include <cstring>
#include "fatfs.h"
#include "NoteLooper.h"

namespace loop_files
{

struct Header
{
    char     magic[4];    // "CLP1"
    uint16_t version;
    uint16_t event_size;  // sizeof(looper::Event): a different build's layout won't load
    uint32_t prefix_size; // bytes of LoopSlot before the notes
};

constexpr uint16_t kVersion    = 1;
constexpr size_t   kPrefixSize = offsetof(LoopSlot, ev);
constexpr int      kNumFiles   = 2 * kNumBanks * 2; // engines x banks x A / B
constexpr size_t   kChunk      = 512;

class Service
{
  public:
    /** The samples have loaded: start reading the slot files back. */
    void Begin()
    {
        ready_     = true;
        next_load_ = 0;
    }

    /** From the SD callback: at most one file per call. */
    void Process()
    {
        if(!ready_)
            return;

        // boot: read every slot back
        if(next_load_ < kNumFiles)
        {
            if(next_load_ == 0)
                f_mkdir("LOOPS");
            const int i = next_load_++;
            Load(i / (kNumBanks * 2), (i % (kNumBanks * 2)) / 2 + 1, i % 2);
            return;
        }

        // then whatever has been saved, copied or erased
        for(int e = 0; e < 2; e++)
        {
            int bit = TakeRequest(loop_store.write_req[e]);
            if(bit >= 0)
            {
                Write(e, bit / 2 + 1, bit % 2);
                return;
            }
            bit = TakeRequest(loop_store.erase_req[e]);
            if(bit >= 0)
            {
                char path[24];
                Path(path, e, bit / 2 + 1, bit % 2);
                f_unlink(path);
                return;
            }
        }
    }

  private:
    static void Path(char *buf, int engine, int bank, int slot)
    {
        sprintf(buf, "LOOPS/%c%02d%c.LOP", engine ? 'S' : 'C', bank, slot ? 'B' : 'A');
    }

    /** Take the lowest flagged slot off a request mask (with interrupts held off,
     *  so a request the audio callback adds at the same moment isn't lost). */
    static int TakeRequest(volatile uint32_t &mask)
    {
        const uint32_t pm = __get_PRIMASK();
        __disable_irq();
        const uint32_t m = mask;
        int            bit = -1;
        if(m)
        {
            bit  = __builtin_ctz(m);
            mask = m & ~(1u << bit);
        }
        __set_PRIMASK(pm);
        return bit;
    }

    bool WriteBytes(const void *src, size_t n)
    {
        const uint8_t *p = static_cast<const uint8_t *>(src);
        while(n > 0)
        {
            const size_t k = n < kChunk ? n : kChunk;
            memcpy(buf_, p, k);
            UINT bw = 0;
            if(f_write(&fil_, buf_, k, &bw) != FR_OK || bw != k)
                return false;
            p += k;
            n -= k;
        }
        return true;
    }

    bool ReadBytes(void *dst, size_t n)
    {
        uint8_t *p = static_cast<uint8_t *>(dst);
        while(n > 0)
        {
            const size_t k = n < kChunk ? n : kChunk;
            UINT br = 0;
            if(f_read(&fil_, buf_, k, &br) != FR_OK || br != k)
                return false;
            memcpy(p, buf_, k);
            p += k;
            n -= k;
        }
        return true;
    }

    void Write(int engine, int bank, int slot)
    {
        const LoopSlot &d = loop_store.At(engine, bank, slot);
        char path[24];
        Path(path, engine, bank, slot);
        if(!d.valid)
        {
            f_unlink(path);
            return;
        }
        if(f_open(&fil_, path, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK)
            return;
        const Header h = {{'C', 'L', 'P', '1'},
                          kVersion,
                          static_cast<uint16_t>(sizeof(looper::Event)),
                          static_cast<uint32_t>(kPrefixSize)};
        const uint32_t n = d.n < looper::kMaxEvents ? d.n : looper::kMaxEvents;
        bool ok = WriteBytes(&h, sizeof(h));
        ok      = ok && WriteBytes(&d, kPrefixSize);
        ok      = ok && WriteBytes(d.ev, n * sizeof(looper::Event));
        f_close(&fil_);
        if(!ok)
            f_unlink(path); // don't leave half a file behind
    }

    void Load(int engine, int bank, int slot)
    {
        LoopSlot &d = loop_store.At(engine, bank, slot);
        d.valid     = 0;
        char path[24];
        Path(path, engine, bank, slot);
        if(f_open(&fil_, path, FA_READ) != FR_OK)
            return; // no file: an empty slot
        Header h;
        bool   ok = ReadBytes(&h, sizeof(h)) && memcmp(h.magic, "CLP1", 4) == 0
                  && h.version == kVersion && h.event_size == sizeof(looper::Event)
                  && h.prefix_size == kPrefixSize;
        ok = ok && ReadBytes(&d, kPrefixSize);
        ok = ok && d.n <= looper::kMaxEvents && d.len > 0 && d.len <= looper::kMaxLength;
        ok = ok && ReadBytes(d.ev, d.n * sizeof(looper::Event));
        f_close(&fil_);
        d.valid = ok ? 1 : 0;
    }

    bool    ready_     = false;
    int     next_load_ = 0;
    FIL     fil_;
    alignas(32) uint8_t buf_[kChunk];
};

} // namespace loop_files