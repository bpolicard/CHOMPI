#pragma once
#include "EngineBase.h"
#include "SampleManager.h"
#include "daisysp.h"
#include "daisy.h"
#include "MicFilter.h"
#include "Effects/sampleratereducer.h"
#include "hardware.h"
#include "Layers.h"

enum class InputSource
{
    MIC = 0,
    LINE_IN,
    RESAMPLE,
    LAST,
};

class sampleVoice {
    public:

    sampleVoice() {}
    ~sampleVoice() {}

    void Init(float sample_rate) {
        player_.Init(sample_rate);
        amp_env.Init(sample_rate);
        amp_env.SetSustainLevel(1.f);
        amp_env.SetAttackTime(.005f);
        amp_env.SetReleaseTime(.005f);

        sustain = true;
        layer = 0; // LOOPER
    }

    void setFrequency(float freq) {
        player_.setFrequency(freq);
    }

    void Process(float *sigl, float *sigr) {
        float l = 0.f;
        float r = 0.f;
        if (amp_env.IsRunning()) {
            player_.PopStereoSamps(&l, &r);
        }
        if (!sustain && amp_env.GetCurrentSegment() == daisysp::ADSR_SEG_DECAY) {
            gate = false;
        }
        float amp = amp_env.Process(gate);
        *sigl += l * amp;
        *sigr += r * amp;
    }

    int prioroty;
    float frequency;
    int key;
    float nn;
    bool gate;
    float cutoff_position;
    DjFilter filter_;
    Adsr amp_env;
    Adsr filt_env;
    bool activeFromUser;
    bool activeFromSequencer;
    bool sustain;
    int layer; // LOOPER: which layer's sample and settings this voice plays

    samplePlayer player_;

    private:
};

/** LOOPER: the Chroma engine with two layers. Every setting function acts on the
 *  edit layer (the layer in view); a voice takes its layer's settings when a note
 *  starts on it; each layer has its own mix bus (volume, pan, reducer, filter). */
class sampleEngine : public BaseEngine {
    public:

    sampleVoice myVoices[NUM_VOICES];

    sampleEngine() {}
    ~sampleEngine() {}

    void Init(sampleManager *sample_manager, float sample_rate) override {
        sample_manager_ = sample_manager;
        sample_rate_ = sample_rate;

        for (size_t i = 0; i < NUM_VOICES; ++i) {
            myVoices[i].Init(sample_rate);
            myVoices[i].key = -1;
            myVoices[i].prioroty = i + 1;
            myVoices[i].gate = false;
            myVoices[i].activeFromUser = false;
            myVoices[i].activeFromSequencer = false;
        }

        lim_l_.Init();
        lim_r_.Init();

        for (int l = 0; l < kNumLayers; ++l) {
            InitLayer(l);
        }
        edit_layer_ = 0;

        encoder_chunk = 0;
        masterCutoff = .5f;
    }

    void Process(const float *const *in, float **out, size_t size) override {
        float bus_l[kNumLayers][48];
        float bus_r[kNumLayers][48];
        if (size > 48) {
            size = 48;
        }
        // the second bus only runs once layer 2 has a bank
        const int nl = layers_[1].sample ? 2 : 1;

        for (size_t i = 0; i < size; ++i) {
            float sl[kNumLayers] = {0.f, 0.f};
            float sr[kNumLayers] = {0.f, 0.f};
            for (size_t voice = 0; voice < NUM_VOICES; ++voice) {
                const int l = myVoices[voice].layer & 1;
                myVoices[voice].Process(&sl[l], &sr[l]);
            }
            for (int l = 0; l < nl; ++l) {
                Layer &L = layers_[l];
                fonepole(L.vol, L.vol_target, .001f);
                fonepole(L.pan, L.pan_target, .001f);
                const float pan_l = (1.f - L.pan) * 2.f;
                const float pan_r = L.pan * 2.f;
                bus_l[l][i] = sl[l] * .125f * L.vol * pan_l;
                bus_r[l][i] = sr[l] * .125f * L.vol * pan_r;
            }
        }

        for (int l = 0; l < nl; ++l) {
            Layer &L = layers_[l];
            for (size_t i = 0; i < size; ++i) {
                if (L.reduce) {
                    bus_l[l][i] = L.rd_l.Process(bus_l[l][i]);
                    bus_r[l][i] = L.rd_r.Process(bus_r[l][i]);
                }
                else {
                    L.rd_l.Process(bus_l[l][i]);
                    L.rd_r.Process(bus_r[l][i]);
                }
            }
            L.filter.SetControl(L.master_cutoff);
            for (size_t i = 0; i < size; ++i) {
                L.filter.Process(bus_l[l][i], bus_r[l][i], &bus_l[l][i], &bus_r[l][i]);
            }
        }

        for (size_t i = 0; i < size; ++i) {
            out[0][i] = bus_l[0][i] + (nl > 1 ? bus_l[1][i] : 0.f);
            out[1][i] = bus_r[0][i] + (nl > 1 ? bus_r[1][i] : 0.f);
        }
    }

    void Prepare() override {
        ProcessKeyReqs();
    }

    void ProcessKeyReqs() {
        while (!request_fifo.IsEmpty())
        {
            KeyRequest req = request_fifo.PopFront();
            
            if (req.type_ == KeyRequest::Type::START) {
                StartPlayback(req.transpose_nn_, req.key_, req.vel_, req.src_);
            }
            else if (req.type_ == KeyRequest::Type::STOP) {
                StopPlayback(req.key_, req.src_);
            }
        }
    }

    void StartPlayback(float transpose_nn, int key, float vel, KeyRequest::Source src) {
        // LOOPER: the key id carries the layer; a layer with no bank yet plays nothing
        const int layer = LayerOfKey(key);
        if (!layers_[layer].sample) {
            return;
        }

        // Find if the key is already being played
        int idx = -1;
        for (int i = 0; i < NUM_VOICES; ++i) {
            if (myVoices[i].key == key) {
                idx = i;
                break;
            }
        }
        
        // Retrigger a voice already playing
        if (idx != -1) {
            int p;
            myVoices[idx].gate = true;
            if (transpose_nn != myVoices[idx].nn) {
                myVoices[idx].setFrequency(keyToFrequency(transpose_nn));
                myVoices[idx].nn = transpose_nn;
            }
            myVoices[idx].player_.resetPlayer(myVoices[idx].amp_env.IsRunning());
            p = myVoices[idx].prioroty;
            myVoices[idx].prioroty = 0;  // Reset priority for this voice
            if (src == KeyRequest::Source::USER) {
                myVoices[idx].activeFromUser = true;
            }
            else {
                myVoices[idx].activeFromSequencer = true;
            }
            // Shift other priorities
            for (int i = 0; i < NUM_VOICES; ++i) {
                if (myVoices[i].prioroty < p) {
                    myVoices[i].prioroty++;
                }
            }
        }
        // If the key isn't playing, take the lowest priority voice with gate off, or the oldest if all gates are on
        else {
            int voiceToSteal = -1;
            int oldestVoice = -1;
            int maxPriority = -1;

            for (int i = 0; i < NUM_VOICES; ++i) {
                // Find the lowest priority voice with the gate off
                if (!myVoices[i].gate && myVoices[i].prioroty > maxPriority) {
                    voiceToSteal = i;
                    maxPriority = myVoices[i].prioroty;
                }
                // Track the oldest voice (highest priority) in case all gates are on
                if (myVoices[i].prioroty == NUM_VOICES) {
                    oldestVoice = i;
                }
            }

            // If all voices are playing (gates on), steal the oldest one
            if (voiceToSteal == -1) {
                voiceToSteal = oldestVoice;
            }

            // Assign the new note to the selected voice
            if (voiceToSteal != -1) {
                sampleVoice &v = myVoices[voiceToSteal];
                ApplyLayerToVoice(v, layer); // LOOPER: this layer's sample and settings
                v.setFrequency(keyToFrequency(transpose_nn));
                v.key = key;
                v.nn = transpose_nn;
                v.gate = true;
                v.player_.resetPlayer(v.amp_env.IsRunning());
                v.prioroty = 0;  // Reset priority
                v.activeFromUser = false;
                v.activeFromSequencer = false;
                if (src == KeyRequest::Source::USER) {
                    v.activeFromUser = true;
                }
                else {
                    v.activeFromSequencer = true;
                }
            }

            // Increase the priority for all other voices
            for (int i = 0; i < NUM_VOICES; ++i) {
                if (i != voiceToSteal) {
                    myVoices[i].prioroty++;
                }
            }
        }
    }

    void StopPlayback(int key, KeyRequest::Source src) {
        for (int i = 0; i < NUM_VOICES; ++i) {
            if (myVoices[i].key == key) {
                if (src == KeyRequest::Source::USER) {
                    myVoices[i].activeFromUser = false;
                }
                else {
                    myVoices[i].activeFromSequencer = false;
                }
                if (!myVoices[i].activeFromUser && !myVoices[i].activeFromSequencer) {
                    myVoices[i].gate = false;
                }
                break;
            }
        }
    }

    float keyToFrequency(int transpose_nn) {
        const float referenceFrequency = 440.f; // your base (A4)
        
        // treat transpose_nn=0 as "no shift", +1 = up one semitone, -1 = down one semitone
        return referenceFrequency * pow(2.f, transpose_nn / 12.f);
    }

    void setGlobalPitchFree(float val) override {
        Layer &L = layers_[edit_layer_];
        val = val < .5f ? (.5f - val) * -2.f : (val - .5f) * 2.f; // 1 - 0 - 1

        float pitch;
        float inv = val < 0.f ? -1.f : 1.f;
        if(fabsf(val) < .33f) // .01x - .5x
            pitch = val * 1.484848f + .01f * inv;
        else if (fabsf(val) < .66f ) // .5x - 1x
            pitch = (val - .33f * inv) * 1.515151 + .5f * inv;
        else // 1x - 2x
            pitch = (val - .66 * inv) * 2.941176 + 1.f * inv;

        L.global_pitch = pitch;
        L.reverse = pitch < 0.f;
        for (size_t i = 0; i < NUM_VOICES; ++i) {
            if (myVoices[i].layer != edit_layer_) continue;
            myVoices[i].player_.setReverse(pitch < 0.f);
            myVoices[i].player_.setGlobalFrequency(fabs(pitch));
        }
    }

    float setGlobalPitchQuantized(int16_t turns, float enc_pos) override {
        Layer &L = layers_[edit_layer_];
        L.encoder_chunk += turns * .25f;
            if(L.encoder_chunk >= 1.f || L.encoder_chunk <= -1.f) {
                // get current semi
                L.encoder_chunk = round(L.encoder_chunk);

                float pitch = L.global_pitch;
                float orig_pitch = pitch;

                // snap to fifths and octaves
                // calculate the consts via 2^(x/12) e.g. 2^(-5/12) for down 5 semis
                float mul;
                if(!L.reverse)
                {
                    if(L.fifth)
                        mul = L.encoder_chunk < 0 ? .667419927085f : 1.33483985417f;
                    else
                        mul = L.encoder_chunk < 0 ? .749153538438f : 1.49830707688f;
                }
                else
                {
                    if(L.fifth)
                        mul = L.encoder_chunk < 0 ? 1.33483985417f : .667419927085f;
                    else
                        mul = L.encoder_chunk < 0 ? 1.49830707688f : .749153538438f;                            
                }

                // jump, then do nothing if we've gone over the end
                pitch *= mul;
                if(pitch > 2.f || pitch < -2.f)
                    return enc_pos;

                L.fifth = !L.fifth;
                L.encoder_chunk = 0.f;

                // handle direction change
                if(pitch < .0625)
                {
                    // we weren't already in the turn-around zone
                    if(orig_pitch > .0625)
                    {
                        L.fifth = !L.fifth;
                        pitch = orig_pitch;
                        L.reverse = !L.reverse;
                        for (size_t i = 0; i < NUM_VOICES; ++i) {
                            if (myVoices[i].layer != edit_layer_) continue;
                            myVoices[i].player_.setReverse(L.reverse);
                        }
                    }
                    // we were already in the zone, and we're headed over the middle
                    else if((L.reverse && turns > 0) || (!L.reverse && turns < 0))
                    {
                        L.fifth = !L.fifth;
                        pitch = orig_pitch;
                        L.reverse = !L.reverse;
                        for (size_t i = 0; i < NUM_VOICES; ++i) {
                            if (myVoices[i].layer != edit_layer_) continue;
                            myVoices[i].player_.setReverse(L.reverse);
                        }
                    }
                }

                for (size_t i = 0; i < NUM_VOICES; ++i) {
                    if (myVoices[i].layer != edit_layer_) continue;
                    myVoices[i].player_.setGlobalFrequency(fabs(pitch));
                }
                L.global_pitch = pitch;

                if(pitch < .5f) // 0 - .33
                    pitch = (pitch - .01) * 0.673469f;
                else if (pitch < 1.f ) // .33 - .66
                    pitch = (pitch - .5f) * .66f + .33f;
                else // .66 - 1
                    pitch = (pitch - 1.f) * .34f + .66f;
                
                return L.reverse ? (1.f - pitch) * .5f : pitch * .5f + .5f;
            }

        return enc_pos;
    }

    void resetGlobalPitchQuant() override {
        layers_[edit_layer_].encoder_chunk = 0.f;
        layers_[edit_layer_].fifth = false;
    }

    /** Is a key of the layer in view sounding? (For the key LEDs.) */
    bool isKeyPlaying(size_t key) override {
        const int k = static_cast<int>(key) + kLayerKeyOffset * edit_layer_;
        for (int i = 0; i < NUM_VOICES; ++i) {
            if (myVoices[i].key == k && myVoices[i].amp_env.IsRunning()) {
                return true;
            }
        }
        return false;
    }

    void setSample(size_t slot) override {
        Layer &L = layers_[edit_layer_];
        L.sample = sample_manager_->getNextSample(slot, 0);
        L.size = sample_manager_->getNextSampleSize(slot, 0);
        for (size_t i = 0; i < NUM_VOICES; ++i) {
            if (myVoices[i].layer != edit_layer_) continue;
            myVoices[i].player_.setSample(L.sample, L.size);
        }
        L.voice_slot = slot + 1;
    }

    void saveFileToSlot(size_t slot) override {
        sample_manager_->saveSlot(slot, 0);
    }

    void deleteSlot(size_t slot) override {
        sample_manager_->deleteSlot(slot, 0);
    }

    void copySlot(size_t src, size_t dst, size_t src_engine, size_t dst_engine) override {
        sample_manager_->copySlot(src, dst, src_engine, dst_engine);
    }

    bool isValidSample(size_t slot) override {
        return sample_manager_->isValidSample(slot, 0);
    }

    void setAttack(float amount) override {
        float curved = powf(amount, 3.f);
        float attack = (0.001f + curved * (1.f - 0.001f)) * 5.f;
        layers_[edit_layer_].attack_s = attack;
        for (int i = 0; i < NUM_VOICES; ++i) {
            if (myVoices[i].layer != edit_layer_) continue;
            myVoices[i].amp_env.SetAttackTime(attack, 1.f);
        }
    }

    void setRelease(float amount) override {
        if (amount < .008) {
            amount = .005;
        }
        layers_[edit_layer_].release_s = amount;
        for (int i = 0; i < NUM_VOICES; ++i) {
            if (myVoices[i].layer != edit_layer_) continue;
            myVoices[i].amp_env.SetReleaseTime(amount);
        }
    }

    void setStartPoint(float val) override {
        layers_[edit_layer_].start = val;
        for (size_t i = 0; i < NUM_VOICES; ++i) {
            if (myVoices[i].layer != edit_layer_) continue;
            myVoices[i].player_.setStartPoint(val);
        }
    }

    void setEndPoint(float val) override {
        layers_[edit_layer_].end = val;
        for (size_t i = 0; i < NUM_VOICES; ++i) {
            if (myVoices[i].layer != edit_layer_) continue;
            myVoices[i].player_.setEndPoint(val);
        }
    }

    void setMasterCutoff(float amount) override {
        Layer &L = layers_[edit_layer_];
        if (amount > .45 && amount < .55) {
            //dead zone
            L.master_cutoff = .5;
            setMasterRes(0.f);
        }
        else {
            L.master_cutoff = amount < .45 ? amount * 1.111111111f : (amount - .1) * 1.111111111f; //scale back
            L.master_cutoff = fclamp(L.master_cutoff, 0.f, 1.f);
            if ((amount > .4 && amount < .45) || (amount > .55 && amount < .6)) {
                setMasterRes(fabsf(0.5f - amount) * 9.f - 0.45f);
            }
            else {
                setMasterRes(.45f);
            }
        }
    }

    void setMasterRes(float amount) override {
        amount = fclamp(amount, 0.f, .99f); //This has to be limited
        layers_[edit_layer_].filter.SetRes(amount);
    }

    void setPan(float amount) override {
        layers_[edit_layer_].pan_target = amount;
    }

    void setSampleReducer(float amount) override {
        Layer &L = layers_[edit_layer_];
        if (amount > 0.f) {
            amount = (1.0f - amount) * 0.45f;
            amount = fclamp(amount, .01f, 1.f);
            L.rd_l.SetFreq(amount);
            L.rd_r.SetFreq(amount);
            L.reduce = true;
        }
        else {
            L.reduce = false;
        }
    }

    void setSampleVolume(float amount) override {
        layers_[edit_layer_].vol_target = amount;
    }

    uint8_t getVoiceSlot() override {
        return layers_[edit_layer_].voice_slot;
    }

    void setLoop(float amount) override {
        Layer &L = layers_[edit_layer_];
        const bool want = amount > .5f;
        if (L.loop != want) {
            L.loop = want;
            for (size_t i = 0; i < NUM_VOICES; ++i) {
                if (myVoices[i].layer != edit_layer_) continue;
                myVoices[i].player_.setLoop(want);
            }
        }
    }

    void setSustain(float amount) override {
        Layer &L = layers_[edit_layer_];
        const bool want = amount > .5f;
        if (L.sustain != want) {
            L.sustain = want;
            for (size_t i = 0; i < NUM_VOICES; ++i) {
                if (myVoices[i].layer != edit_layer_) continue;
                myVoices[i].sustain = want;
            }
        }
    }

    void handleRetrigEnv(bool on, size_t key) override {
        size_t idx = 0;
        for (size_t i = 0; i < NUM_VOICES; ++i) {
            if (myVoices[i].key == static_cast<int>(key)) {
                idx = i;
                break;
            }
        }
        if (on) {
            myVoices[idx].amp_env.SetReleaseTime(.005);
        }
        else {
            myVoices[idx].amp_env.SetReleaseTime(layers_[myVoices[idx].layer & 1].release_s);
        }
    }

    void getActiveKeys(uint16_t *activeKeys, float *nns) override {
        size_t j = 0;
        for (size_t i = 0; i < NUM_VOICES; ++i) {
            if (myVoices[i].gate) {
                activeKeys[j] = myVoices[i].key;
                nns[j] = myVoices[i].nn;
                ++j;
            }
        }
    }

    float chokeVoice(size_t voice) override {
        if (myVoices[voice].gate) {
            myVoices[voice].gate = false;
            return myVoices[voice].nn;
        }
        return -99.f;
    }

    void setLastSlice(bool t) {
        return;
    }

    // ---- LOOPER: layers ----

    /** The layer the setting functions act on (the layer in view). */
    void setEditLayer(int layer) { edit_layer_ = layer > 0 ? 1 : 0; }
    int getEditLayer() const { return edit_layer_; }
    /** A layer has a bank once a sample has been set on it. */
    bool layerAssigned(int layer) const { return layers_[layer & 1].sample != nullptr; }
    /** The bank (1-15) a layer plays. */
    uint8_t getLayerSlot(int layer) const { return layers_[layer & 1].voice_slot; }

    float masterCutoff;
    float encoder_chunk; // (TEMPO's; unused — each layer keeps its own)

    private:

    /** Everything a layer plays its notes with. */
    struct Layer {
        void *sample;
        size_t size;
        uint8_t voice_slot;
        float start, end;
        float attack_s, release_s;
        float global_pitch;
        bool reverse, fifth;
        float encoder_chunk;
        bool loop, sustain;
        float vol, vol_target;
        float pan, pan_target;
        float master_cutoff;
        bool reduce;
        DjFilter filter;
        SampleRateReducer rd_l, rd_r;
    };

    void InitLayer(int l) {
        Layer &L = layers_[l];
        L.sample = nullptr;
        L.size = 0;
        L.voice_slot = 1;
        L.start = 0.f;
        L.end = 1.f;
        L.attack_s = .005f;
        L.release_s = .005f;
        L.global_pitch = 1.f;
        L.reverse = L.fifth = false;
        L.encoder_chunk = 0.f;
        L.loop = true;
        L.sustain = true;
        L.vol = L.vol_target = .6f;
        L.pan = L.pan_target = .5f;
        L.reduce = false;
        L.filter.Init(sample_rate_);
        L.rd_l.Init();
        L.rd_l.SetFreq(1.f);
        L.rd_r.Init();
        L.rd_r.SetFreq(1.f);
        const int keep = edit_layer_;
        edit_layer_ = l;
        setMasterCutoff(.5f);
        setMasterRes(0.f);
        edit_layer_ = keep;
    }

    /** A voice about to play a note of layer l takes that layer's sample and settings. */
    void ApplyLayerToVoice(sampleVoice &v, int l) {
        const Layer &L = layers_[l];
        v.layer = l;
        v.player_.setSample(L.sample, L.size);
        v.player_.setStartPoint(L.start);
        v.player_.setEndPoint(L.end);
        v.player_.setReverse(L.reverse);
        v.player_.setGlobalFrequency(fabsf(L.global_pitch));
        v.player_.setLoop(L.loop);
        v.sustain = L.sustain;
        v.amp_env.SetAttackTime(L.attack_s, 1.f);
        v.amp_env.SetReleaseTime(L.release_s);
    }

    chompi::Limiter lim_l_;
    chompi::Limiter lim_r_;
    Layer layers_[kNumLayers];
    int edit_layer_ = 0;
    float sample_rate_ = 48000.f;
    sampleManager *sample_manager_;
};