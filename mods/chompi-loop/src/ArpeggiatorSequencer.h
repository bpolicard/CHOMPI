#pragma once
/** LOOPER: TEMPO's arpeggiator / sequencer, removed.
 *
 *  The looper replaced it, and nothing in the mod can turn it on any more. This stub
 *  keeps the class's interface so the rest of TEMPO compiles unchanged, but every
 *  query answers "off" as a compile-time constant, so the compiler deletes the
 *  arpeggiator paths in the pages and MIDI code. Only isKeyPlaying() still does
 *  real work: the key LEDs use it to ask the engine which keys are sounding.
 */
#include <vector>
#include "clockManager.h"
#include "SampleEngine.h"
#include "SliceEngine.h"
#include "EngineBase.h"
#include "hardware.h"
#include "OptionsManager.h"

struct NoteInfo {
    int8_t key_;
    float transpose_nn_;
    uint8_t order_;
    uint32_t timestamp_;
    int8_t key_number_;
    bool remove_;
};

constexpr size_t kNumEngines = 2;

enum patternMode {
    SEQUENCE,
    ARP_UP,
    ARP_DOWN,
    ARP_PP,
    ARP_RANDOM
};

enum restMode {
    NONE,
    LAST,
    SECOND_LAST,
    MIDDLE_TWO,
    ONLY_FIRST
};

class ArpeggiatorSequencer {
    public:
    ArpeggiatorSequencer() {}
    ~ArpeggiatorSequencer() {}

    void Init(BaseEngine **engines, clockManager *, Hardware *, OptionsManager *) {
        engines_ = engines;
        engine_type_ = 0;
    }

    // ---- the one live function: which keys are sounding, for the key LEDs ----
    void setEngine(bool chroma) { engine_type_ = chroma ? 0 : 1; }
    bool isKeyPlaying(size_t key) { return engines_[engine_type_]->isKeyPlaying(key); }

    // ---- everything below is permanently off ----
    void Prepare() {}
    void setClockEdge(size_t) {}

    bool getPlay(size_t) const { return false; }
    size_t getPlayType() const { return 0; }
    bool getLatch() const { return false; }
    bool getSustain() const { return false; }
    bool getEngineSustain(size_t) const { return false; }
    size_t getLatchType(size_t) const { return 0; }
    bool getLeftLights() const { return false; }
    bool checkNotePlaying(float) const { return false; }
    bool isKeyInSeq(size_t, size_t) const { return false; }
    bool isRestPlaying(size_t) const { return false; }
    void getColors(float *leds) const { leds[0] = leds[1] = leds[2] = 0.f; }
    uint8_t getPattern() const { return SEQUENCE; }
    uint8_t getRestMode() const { return NONE; }

    void setPlay(bool) {}
    void setLatch(bool) {}
    void setPlayDirect(size_t, bool) {}
    void setPlayTransport(bool) {}
    void setLatchDirect(size_t, size_t) {}
    void setPattern(size_t, size_t) {}
    void setRestMode(size_t, size_t) {}
    void setRandomness(float, size_t) {}
    void incrementPattern() {}
    void incrementRestMode() {}
    void setTempNote() {}
    void checkTempNote() {}
    void setSequence(size_t, std::vector<NoteInfo> *) {}
    std::vector<NoteInfo> *getSequence(size_t) { return &empty_; }

    // Still pushed to by code the compiler can't prove unreachable; never read.
    FIFO<KeyRequest, 4> request_fifo;

    private:
    BaseEngine **engines_ = nullptr;
    uint8_t engine_type_ = 0;
    std::vector<NoteInfo> empty_;
};