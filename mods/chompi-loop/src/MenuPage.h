#include "hardware.h"
#include "StateSaver.h"
#include "temp_led_stuff.h"

constexpr uint8_t kSlotNone = 100;

namespace chompi
{
    class MenuPage : public daisy::UiPage, public LayerSwitcher
    {
    public:

        enum class PresetMode
        {
            NONE = 0,
            ERASE_SEL,
            ERASING,
            COPY_SRC,
            COPY_DEST,
            COPYING,
            SAVE_SEL,
            SAVING,
            LAST,
        };

        void Init(fxEngine *fx, clockManager *clock_manager, Hardware *hw, ArpeggiatorSequencer *arpSeq, 
                    float** enc_arr, const float** def_arr, uint8_t* page, PresetManager* pre, bool ps_quant, 
                    StateSaver *stateSaver, BaseEngine **engines, OptionsManager *options)
        {
            hw_ = hw;
            engines_ = engines;
            fx_ = fx;
            clock_manager_ = clock_manager;
            arpSeq_ = arpSeq;
            presets_ = pre;
            state_ = stateSaver;
            enc_values = enc_arr;
            enc_defaults = def_arr;
            knob_page = page;
            
            midi_channel[0] = options->midi_ch_out_chroma;
            midi_channel[1] = options->midi_ch_out_slice;
            // LOOPER: CHOMPI + Pitch is fixed per engine (Chroma stepped, Slice
            // continuous), whatever "Pitch Quantize In Shift Menu" says. Kept for the
            // fine / coarse step logic only.
            quantized_pitch_ = ps_quant;

            input_toggled_ = false;

            key_color = &purple[0];

            last_blink = System::GetNow();

            chompi_key_pressed = false;

            preset_mode = PresetMode::NONE;

            pre_quantized_amount = .5;
            window_encoder_counter = 0;

            final_comp = 0.f;
            randomness = 0.f;
            feedback = .3f;
            atk = rel = 0.f;
            pan = .5f;
            sustain = 1.f;
            loop = 1.f;
            reduce = 0.f;
            arp_randomness = 0.f;

            // LAYERS
            pending_bank_[0] = pending_bank_[1] = 0;
            for (auto &e : layer_ui_) {
                for (auto &l : e) {
                    l.valid = false;
                }
            }

            // LOOP SLOTS
            ab_down_ = -1;
            ab_saved_ = false;
            ab_time_ = 0;
            loaded_bank_[0] = loaded_bank_[1] = 0;
            loaded_slot_[0] = loaded_slot_[1] = 0;
            flash_slot_ = -1;
            flash_time_ = 0;

            // TEMPO readout
            tempo_show_ = false;
            tempo_cycle_start_ = 0;
            tempo_cycle_len_ = 0;
            tempo_ndig_ = 0;

            fx_->setGranularFeedback(feedback);

            InitStatesFromDefault();
        }

        void Draw(const daisy::UiCanvasDescriptor &canvasDescriptor) override
        {
            /** PTH leds */
            float r, g, b;
            uint32_t now = System::GetNow();

            if(now - last_blink > 250)
            {
                blink_state = !blink_state;
                last_blink = now;
            }

            if (now - transport_blink > 125 && transport_blinking) {
                transport_blink_state = !transport_blink_state;
                transport_blink = now;
                if (now - transport_blink_timer > 500) {
                    transport_blink_state = false;
                    transport_blinking = false;
                }
            }

            if (now - transport_timer > 1000 && transport_pressed) {
                transport_pressed = false;
                clock_manager_->toggleClockMode();
                transport_blink_state = true;
                transport_blink = transport_blink_timer = System::GetNow();
                transport_blinking = true;
            }

            // LOOP SLOTS: A / B held for a second saves the loop into that slot
            if (ab_down_ >= 0 && !ab_saved_ && now - ab_time_ > 1000) {
                SaveLoopSlot(ab_down_);
                ab_saved_ = true;
            }

            // chompi key
            if (chompi_key_pressed && preset_mode == PresetMode::NONE)
            {
                r = .67f;
                g = 0.f;
                b = 1.f;
            }
            else if (
                    (preset_mode == PresetMode::SAVE_SEL
                    || preset_mode == PresetMode::ERASE_SEL
                    || preset_mode == PresetMode::COPY_DEST)
                    && selected_slot != kSlotNone)
            {
                r = blink_state;
                g = b = 0.f;
            }
            else if (preset_mode == PresetMode::SAVING 
                        || preset_mode == PresetMode::COPYING 
                        || preset_mode == PresetMode::ERASING)
            {
                r = g = b = blink_state;
            }
            else
            {
                r = g = b = 0.f;
            }
            SetPthLedFloat(0, r, g, b);
        
            // play / overdub keys
            if(preset_mode == PresetMode::NONE)
            {   
                if (transport_blink_state) {
                    if (clock_manager_->getClockMode() == clockMode::SYNC) {
                        SetPthLedFloat(5, purple[0], purple[1], purple[2]);
                        SetPthLedFloat(6, purple[0], purple[1], purple[2]);
                    }
                    else {
                        SetPthLedFloat(5, pink[0], pink[1], pink[2]);
                        SetPthLedFloat(6, pink[0], pink[1], pink[2]);
                    }
                }
                else {
                    SetPthLedFloat(5, arp_randomness, arp_randomness, arp_randomness);
                    SetPthLedFloat(6, arp_randomness, arp_randomness, arp_randomness);
                }
            }

            else if (preset_mode == PresetMode::COPY_SRC || preset_mode == PresetMode::COPY_DEST)
            {          
                if(selected_slot == 16)
                {
                    SetPthLedFloat(7, blue[0], blue[1], blue[2]);
                    SetPthLedFloat(8, blue[0], blue[1], blue[2]);
                }
                else if(copy_src == 16)
                {
                    SetPthLedFloat(7, green[0], green[1], green[2]);
                    SetPthLedFloat(8, green[0], green[1], green[2]);
                }
                else if(!blink_state)
                {
                    SetPthLedFloat(7, 0.f, 0.f, 0.f);
                    SetPthLedFloat(8, 0.f, 0.f, 0.f);
                }
            }
            else
            {
                SetPthLedFloat(7, 0.f, 0.f, 0.f);
                SetPthLedFloat(8, 0.f, 0.f, 0.f);                
            }

            uint8_t ptn = arpSeq_->getPattern();

            switch (ptn) {
                case SEQUENCE: {
                    r = teal[0];
                    g = teal[1];
                    b = teal[2];
                }
                break;
                case ARP_UP: {
                    r = green[0];
                    g = green[1];
                    b = green[2];
                }
                break;
                case ARP_DOWN: {
                    r = yellow[0];
                    g = yellow[1];
                    b = yellow[2];
                }
                break;
                case ARP_PP: {
                    r = orange[0];
                    g = orange[1];
                    b = orange[2];
                }
                break;
                case ARP_RANDOM: {
                    r = red[0];
                    g = red[1];
                    b = red[2];
                }
                break;
            }

            SetPthLedFloat(led_map[33], r, g, b);

            ptn = arpSeq_->getRestMode();

            switch (ptn) {
                case NONE: {
                    r = teal[0];
                    g = teal[1];
                    b = teal[2];
                }
                break;
                case LAST: {
                    r = green[0];
                    g = green[1];
                    b = green[2];
                }
                break;
                case SECOND_LAST: {
                    r = yellow[0];
                    g = yellow[1];
                    b = yellow[2];
                }
                break;
                case MIDDLE_TWO: {
                    r = orange[0];
                    g = orange[1];
                    b = orange[2];
                }
                break;
                case ONLY_FIRST: {
                    r = red[0];
                    g = red[1];
                    b = red[2];
                }
                break;
            }

            SetPthLedFloat(led_map[34], r, g, b);

            // shift encoder display
            if(chompi_key_pressed)
            {
                // FX
                if(fx_reset)
                {
                    SetPthLedFloat(4, 1.f, 1.f, 1.f);
                }
                else if(knob_page[3] == 0) // random
                {
                    SetPthLedFloat(4, randomness, randomness, randomness);
                }
                else // feedback
                {
                    const float thresh = 0.4f;
                    if (feedback <= thresh) {
                        r = g = b = feedback;
                    } else {
                        float t = (feedback - thresh) / (1.f - thresh); // 0..1
                        float mix_r = (1.f - t) + t * purple[0];
                        float mix_g = (1.f - t) + t * purple[1];
                        float mix_b = (1.f - t) + t * purple[2];
                        r = mix_r * feedback;
                        g = mix_g * feedback;
                        b = mix_b * feedback;
                    }
                    SetPthLedFloat(4, r, g, b);
                }


                // headphone os gain
                if (input_toggled_) {
                    switch (fx_->getMonitorMode()) {
                        case 0:
                            r = orange[0];
                            g = orange[1];
                            b = orange[2];
                            break;
                        case 1:
                            r = blue[0];
                            g = blue[1];
                            b = blue[2];
                            break;
                        case 2:
                            r = yellow[0];
                            g = yellow[1];
                            b = yellow[2];
                        break;
                    }
                }
                else {
                    r = med_blue[0] * (final_comp * .9f + .1f);
                    g = med_blue[1] * (final_comp * .9f + .1f);
                    b = med_blue[2] * (final_comp * .9f + .1f);
                }

                SetPthLedFloat(9, r, g, b);

                // pitch knob: the sample's pitch (stepped in Chroma, continuous in Slice)
                if(pitch_reset)
                {
                    r = g = b = 1.f;
                }
                else if(knob_page[0] == 0)
                {
                    float idx = enc_values[0][0] < .5f ? enc_values[0][0] * 2.f : (1.f - enc_values[0][0]) * 2.f; // 0 - 1 - 0
                    r = color_quad_xfade(med_blue[0], green[0], yellow[0], red[0], idx);
                    g = color_quad_xfade(med_blue[1], green[1], yellow[1], red[1], idx);
                    b = color_quad_xfade(med_blue[2], green[2], yellow[2], red[2], idx);
                }
                else if(knob_page[0] == 1)
                {
                    r = color_triple_xfade(teal[0], blue[0], green[0], pan);
                    g = color_triple_xfade(teal[1], blue[1], green[1], pan);
                    b = color_triple_xfade(teal[2], blue[2], green[2], pan);
                }
                else {
                    r = color_xfade(purple[0] * .1f, purple[0], reduce);
                    g = color_xfade(purple[0] * .1f, purple[0], reduce);
                    b = color_xfade(purple[0] * .1f, purple[0], reduce);
                }

                SetPthLedFloat(1, r, g, b);

                if (knob_page[1] == 0) {
                    r = color_xfade(yellow[0], orange[0], enc_values[0][1]);
                    g = color_xfade(yellow[1], orange[1], enc_values[0][1]);
                    b = color_xfade(yellow[2], orange[2], enc_values[0][1]);
                }
                else {
                    r = loop > .5f ? med_blue[0] : 0.f;
                    g = loop > .5f ? med_blue[1] : 0.f;
                    b = loop > .5f ? med_blue[2] : 0.f;
                }

                SetPthLedFloat(2, r, g, b);

                if (knob_page[2] == 0) {
                    r = color_xfade(orange[0], red[0], enc_values[0][2]);
                    g = color_xfade(orange[1], red[1], enc_values[0][2]);
                    b = color_xfade(orange[2], red[2], enc_values[0][2]);
                }
                else {
                    r = sustain > .5f ? med_blue[0] : 0.f;
                    g = sustain > .5f ? med_blue[1] : 0.f;
                    b = sustain > .5f ? med_blue[2] : 0.f;
                }

                SetPthLedFloat(3, r, g, b);
            }

            // save key
            if((preset_mode == PresetMode::SAVE_SEL 
                || preset_mode == PresetMode::SAVING
                || preset_mode == PresetMode::NONE)
                && !no_sd_card_)
            {
                SetSmtLedFloat(9, blue[0], blue[1], blue[2]);
            }
            else
            {
                SetSmtLedFloat(9, 0.f, 0.f, 0.f);
            }

            // copy key
            if((preset_mode == PresetMode::COPY_SRC 
                || preset_mode == PresetMode::COPY_DEST
                || preset_mode == PresetMode::COPYING
                || preset_mode == PresetMode::NONE)
                && !no_sd_card_)
            {
                SetSmtLedFloat(8, green[0], green[1], green[2]); // copy
            }
            else
            {
                SetSmtLedFloat(8, 0.f, 0.f, 0.f);
            }

            // erase key
            if((preset_mode == PresetMode::ERASE_SEL 
                || preset_mode == PresetMode::ERASING
                || preset_mode == PresetMode::NONE)
                && !no_sd_card_)
            {
                SetSmtLedFloat(7, red[0], red[1], red[2]); // erase
            }
            else
            {
                SetSmtLedFloat(7, 0.f, 0.f, 0.f);
            }

            // LOOP SLOTS: the A / B keys, for layer 1's bank. Bright yellow: the slot
            // you're in. Dim yellow: a slot that holds a loop. Off: empty. Green flash:
            // saved.
            {
                const size_t eng = fx_->getEngine();
                const uint8_t bank = SlotBank(eng);
                for (int s = 0; s < 2; s++) {
                    const int led = 5 + s;
                    if (flash_slot_ == s && now - flash_time_ < 1000) {
                        const float on = ((now - flash_time_) / 125) % 2 == 0 ? 1.f : 0.f;
                        SetSmtLedFloat(led, 0.f, on, 0.f);
                    }
                    else if (loaded_bank_[eng] == bank && loaded_slot_[eng] == s) {
                        SetSmtLedFloat(led, yellow[0], yellow[1], yellow[2]);
                    }
                    else if (LoopSlotStore::InRange(bank) && loop_store.At(eng, bank, s).valid) {
                        SetSmtLedFloat(led, .2f * yellow[0], .2f * yellow[1], .2f * yellow[2]);
                    }
                    else {
                        SetSmtLedFloat(led, 0.f, 0.f, 0.f);
                    }
                }
            }
        
            // Input select
            int led_sel = 2;
            led_sel += fx_->getInputSource();
            SetSmtLedFloat(2, 0.f, 0.f, 0.f);
            SetSmtLedFloat(3, 0.f, 0.f, 0.f);
            SetSmtLedFloat(4, 0.f, 0.f, 0.f);
            SetSmtLedFloat(led_sel, pink[0], .7f * pink[1], .7f * pink[2]);

            // white keys
            const uint8_t pending = pending_bank_[fx_->getEngine() & 1]; // LAYERS
            for (size_t i = 1; i < 16; i++)
            {
                if(no_sd_card_ && i != 15)
                    SetSmtLedFloat(25 - i, red[0], red[1], red[2]);
                else if(preset_mode == PresetMode::SAVE_SEL && i == 15)
                    SetSmtLedFloat(25 - i, pink[0], pink[1], pink[2]);
                else if(selected_slot == i && preset_mode == PresetMode::SAVE_SEL)
                    SetSmtLedFloat(25 - i, blue[0], blue[1], blue[2]);
                else if(selected_slot == i && preset_mode == PresetMode::ERASE_SEL)
                    SetSmtLedFloat(25 - i, red[0], red[1], red[2]);
                else if(selected_slot == i && preset_mode == PresetMode::COPY_DEST)
                    SetSmtLedFloat(25 - i, blue[0], blue[1], blue[2]);
                else if((selected_slot == i && preset_mode == PresetMode::COPY_SRC) || (copy_src == i && preset_mode == PresetMode::COPY_DEST))
                    SetSmtLedFloat(25 - i, green[0], green[1], green[2]);
                else if(pending == i && preset_mode == PresetMode::NONE) // LAYERS: waiting bank blinks
                    SetSmtLedFloat(25 - i, blink_state, blink_state, blink_state);
                else if(engines_[fx_->getEngine()]->getVoiceSlot() == i && preset_mode == PresetMode::NONE)
                    SetSmtLedFloat(25 - i, 1.f, 1.f, 1.f);
                else if (
                    preset_mode == PresetMode::SAVE_SEL 
                    || preset_mode == PresetMode::ERASE_SEL
                    || preset_mode == PresetMode::COPY_SRC
                    || preset_mode == PresetMode::COPY_DEST
                )
                {
                    if (!blink_state)
                        SetSmtLedFloat(25 - i, 0.f, 0.f, 0.f);
                    else if(preset_mode == PresetMode::ERASE_SEL && i == 15)
                        SetSmtLedFloat(25 - i, 0.f, 0.f, 0.f);
                    else if (i == 15 && engines_[0]->isValidSample(i))
                        SetSmtLedFloat(25 - i, .4f * pink[0], .4f * pink[1], .4f * pink[2]);
                    else if(engines_[0]->isValidSample(i) && fx_->getEngine() == CHROMATIC)
                        SetSmtLedFloat(25 - i, .4f * purple[0], .4f * purple[1], .4f * purple[2]);
                    else if (engines_[1]->isValidSample(i) && fx_->getEngine() == SLICE)
                        SetSmtLedFloat(25 - i, .4f * med_green[0], .4f * med_green[1], .4f * med_green[2]);
                    else if (
                        preset_mode == PresetMode::SAVE_SEL
                        || preset_mode == PresetMode::COPY_DEST
                    )
                    {
                        SetSmtLedFloat(25 - i, .4f, .4f, .4f);
                    }
                    else
                        SetSmtLedFloat(25 - i, 0.f, 0.f, 0.f);
                }
                else if (i == 15 && engines_[0]->isValidSample(i))
                        SetSmtLedFloat(25 - i, pink[0], pink[1], pink[2]);
                else if(engines_[0]->isValidSample(i) && fx_->getEngine() == CHROMATIC)
                        SetSmtLedFloat(25 - i, purple[0], purple[1], purple[2]);
                else if (engines_[1]->isValidSample(i) && fx_->getEngine() == SLICE)
                        SetSmtLedFloat(25 - i, med_green[0], med_green[1], med_green[2]);
                else
                    SetSmtLedFloat(25 - i, 0.f, 0.f, 0.f);
            }

            // banks
            SetSmtLedFloat(0, 0.f, 0.f, 0.f);
            SetSmtLedFloat(1, 0.f, 0.f, 0.f);
            int e = fx_->getEngine();

            if(!no_sd_card_) {
                SetSmtLedFloat(e, orange[0], orange[1], orange[2]);
            }

            // LOOPER: quantize grid display (overrides the keys for a moment)
            DrawLooperGrid(looper_);

            // TEMPO: CHOMPI + Play held shows the tempo on the white keys
            if (tempo_show_) {
                DrawTempo(now);
            }

            // ========   send the data   =========
            fill_led_data();
        }


        bool OnEncoderTurned(uint16_t encoderID,
                             int16_t turns,
                             uint16_t stepsPerRevolution) override
        {
            uint8_t page = knob_page[encoderID];
            float inc = turns * kEncoderCoarseStep;

            if (encoderID == 0 && page == 0 && !quantized_pitch_) {
                inc = turns * kEncoderFineStep;
            }

            // we're receiving a knob position via CC
            if(stepsPerRevolution > 0)
                return false; // fall through to normalpage

            float r, g, b;
            if(preset_mode == PresetMode::NONE)
            {
                switch (encoderID) {
                    case 0:
                    {
                        if(page == 0) // sample pitch
                        {
                            // LOOPER: CHOMPI + Pitch re-pitches the sample. Chroma: stepped,
                            // in fifths and fourths (the key transpose is on the plain knob).
                            // Slice: continuous, as in TEMPO.
                            if (fx_->getEngine() == CHROMATIC) {
                                enc_values[0][0] = engines_[fx_->getEngine()]->setGlobalPitchQuantized(turns, enc_values[0][0]);
                            }
                            else {
                                enc_values[0][0] += turns * kEncoderFineStep;
                                enc_values[0][0] = fclamp(enc_values[0][0], 0.f, 1.f);
                                engines_[fx_->getEngine()]->setGlobalPitchFree(enc_values[0][0]);
                            }
                        }
                        else if(page == 1) // pan
                        {
                            pan += inc;
                            pan = fclamp(pan, 0.f, 1.f);
                            engines_[fx_->getEngine()]->setPan(pan);
                        }
                        else { // sample rate reducer
                            reduce += inc;
                            reduce = fclamp(reduce, 0.f, 1.f);
                            engines_[fx_->getEngine()]->setSampleReducer(reduce);
                        }
                    }
                    break;
                    case 1:
                    {
                        if (page == 0) {
                            //move window
                            float pre_range = enc_values[0][2] - enc_values[0][1];
                            float range = fminf(pre_range, .01f) * turns;
                            enc_values[0][1] += range;
                            enc_values[0][2] += range;
                            enc_values[0][1] = fclamp(enc_values[0][1], 0.f, 1.f - pre_range);
                            enc_values[0][2] = fclamp(enc_values[0][2], pre_range, 1.f);
                            engines_[fx_->getEngine()]->setStartPoint(enc_values[0][1]);
                            engines_[fx_->getEngine()]->setEndPoint(enc_values[0][2]);
                        }
                        else {
                            loop += inc;
                            loop = fclamp(loop, 0.f, 1.f);
                            engines_[fx_->getEngine()]->setLoop(loop);
                        }
                    }
                    break;
                    case 2:
                    {
                        if (page == 0) {
                            //move window
                            window_encoder_counter += turns;
                            if (window_encoder_counter < -6 || window_encoder_counter > 6) {
                                window_encoder_counter = 0;

                                float start = enc_values[0][1];
                                float end = enc_values[0][2];
                                float window = end - start;
                                if (turns < 0) {
                                    enc_values[0][2] = start + window * 0.5f;
                                }
                                else {
                                    enc_values[0][2] = fclamp(start + window * 2.0f, start + kEncoderFineStep, 1.0f);
                                }
                                enc_values[0][2] = fclamp(enc_values[0][2], start + kEncoderFineStep, 1.f);
                                engines_[fx_->getEngine()]->setEndPoint(enc_values[0][2]);
                            }
                        }
                        else {
                            sustain += inc;
                            sustain = fclamp(sustain, 0.f, 1.f);
                            engines_[fx_->getEngine()]->setSustain(sustain);
                        }
                    }
                    break;
                    case 3:
                    {
                        if(page == 0) // Granular randomness
                        {
                            randomness += inc;
                            randomness = fclamp(randomness, 0.f, 1.f);
                            fx_->setGranularAlt(randomness);
                        }
                        else // Chorus
                        {
                            feedback += inc;
                            feedback = fclamp(feedback, 0.f, 1.f);
                            fx_->setGranularFeedback(feedback);
                        }
                    }
                    break;
                    case 4:
                    {
                        // LOOPER: shift + turn the tempo knob hops to the nearest
                        // straight / triplet grid (replaces the arp randomness)
                        if (looper_ && turns != 0) {
                            looper_->FlipGrid(turns > 0 ? 1 : -1);
                        }
                    }
                    break;
                    case 5:
                    {
                        final_comp += inc;
                        final_comp = fclamp(final_comp, 0.f, 1.f);
                        fx_->setFinalComp(final_comp);

                        input_toggled_ = false;
                    }

                }
                // move sample window (both start and end pos)
            }


            return true;
        }

        void DumpValuePresets(uint8_t slot)
        {
            size_t mode = fx_->getEngine();
            presets_->SetValue(enc_values[0][0], mode, slot, 0); // pitch
            presets_->SetValue(enc_values[1][0], mode, slot, 1); // sample volume
            presets_->SetValue(enc_values[2][0], mode, slot, 2); // filter
            presets_->SetValue(enc_values[0][1], mode, slot, 3); // sample start
            presets_->SetValue(enc_values[1][1], mode, slot, 4); // attack
            presets_->SetValue(enc_values[0][2], mode, slot, 5); // sample end
            presets_->SetValue(enc_values[1][2], mode, slot, 6); // release
            presets_->SetValue(pan, mode, slot, 7);              // pan
            presets_->SetValue(reduce, mode, slot, 8);          // sample rate reduction
            presets_->SetValue(loop, mode, slot, 9);            // loop
            presets_->SetValue(sustain, mode, slot, 10);         // sustain
            // LOOPER: Chroma key transpose, in semitones (0 for Slice)
            presets_->SetValue(mode == CHROMATIC && looper_ ? static_cast<float>(looper_->Transpose()) : 0.f,
                               mode, slot, 11);
        }

        void SetVoiceSlot(size_t slot)
        {
            size_t mode = fx_->getEngine();
            engines_[fx_->getEngine()]->setSample(slot);

            if(slot == 14)
            {
                enc_values[0][0] = presets_->getDefault(0); // pitch
                enc_values[1][0] = presets_->getDefault(1); // sample volume
                enc_values[2][0] = presets_->getDefault(2); // filter
                enc_values[0][1] = presets_->getDefault(3); // sample start
                enc_values[1][1] = presets_->getDefault(4); // attack
                enc_values[0][2] = presets_->getDefault(5); // sample end
                enc_values[1][2] = presets_->getDefault(6); // release
                pan = presets_->getDefault(7);              // pan
                reduce = presets_->getDefault(8);          // sample rate reduction
                loop = presets_->getDefault(9);            // loop
                sustain = presets_->getDefault(10);         // sustain
                if (mode == CHROMATIC && looper_) {
                    looper_->SetTranspose(0);              // LOOPER: transpose
                }
            }
            else
            {
                enc_values[0][0] = presets_->GetValue(mode, slot, 0); // pitch
                enc_values[1][0] = presets_->GetValue(mode, slot, 1); // sample volume
                enc_values[2][0] = presets_->GetValue(mode, slot, 2); // filter
                enc_values[0][1] = presets_->GetValue(mode, slot, 3); // sample start
                enc_values[1][1] = presets_->GetValue(mode, slot, 4); // attack
                enc_values[0][2] = presets_->GetValue(mode, slot, 5); // sample end
                enc_values[1][2] = presets_->GetValue(mode, slot, 6); // release
                pan = presets_->GetValue(mode, slot, 7);              // pan
                reduce = presets_->GetValue(mode, slot, 8);          // sample rate reduction
                loop = presets_->GetValue(mode, slot, 9);            // loop
                sustain = presets_->GetValue(mode, slot, 10);         // sustain
                if (mode == CHROMATIC && looper_) {                  // LOOPER: transpose
                    const float t = presets_->GetValue(mode, slot, 11);
                    looper_->SetTranspose(static_cast<int>(t + (t < 0.f ? -.5f : .5f)));
                }
            }
            engines_[mode]->setGlobalPitchFree(enc_values[0][0]);
            engines_[mode]->setSampleVolume(enc_values[1][0]);
            engines_[mode]->setMasterCutoff(enc_values[2][0]);
            engines_[mode]->setStartPoint(enc_values[0][1]);
            engines_[mode]->setAttack(enc_values[1][1]);
            engines_[mode]->setEndPoint(enc_values[0][2]);
            engines_[mode]->setRelease(enc_values[1][2]);
            engines_[mode]->setPan(pan);
            engines_[mode]->setSampleReducer(reduce);
            engines_[mode]->setLoop(loop);
            engines_[mode]->setSustain(sustain);
        }

        /** LOOPER (LAYERS: the shift menu also handles layer switches and pending banks) */
        void SetLooper(NoteLooper *looper)
        {
            looper_ = looper;
            if (looper_) {
                looper_->SetLayerSwitcher(this);
            }
        }

        // ---------------- LAYERS ----------------

        /** Show and edit another layer of the engine you're on: the knobs swap to that
         *  layer's values, the engine's settings follow it, and new notes go to it. */
        void SwitchLayer(uint8_t eng, int layer) override
        {
            layer = layer > 0 ? 1 : 0;
            if (!looper_ || eng != fx_->getEngine()) {
                return;
            }
            const int cur = looper_->ViewLayer(eng);
            if (cur == layer) {
                return;
            }
            StoreLayerUi(eng, cur);
            if (layer_ui_[eng & 1][layer].valid) {
                LoadLayerUi(eng, layer);
            }
            EngineSetEditLayer(engines_, eng, layer);
            looper_->SetViewLayer(eng, layer);
        }

        /** A sample of the engine is about to be triggered: a bank picked in the step
         *  view that was waiting takes over the layer in view (its notes move with it). */
        void ApplyPendingBank(uint8_t eng) override
        {
            if (eng != fx_->getEngine()) {
                return;
            }
            const uint8_t slot = pending_bank_[eng & 1];
            if (slot == 0) {
                return;
            }
            pending_bank_[eng & 1] = 0;
            if (engines_[eng]->isValidSample(slot)) {
                SetVoiceSlot(slot - 1);
            }
        }

        bool OnButton(uint16_t buttonID,
                uint8_t numberOfPresses,
                bool isRetriggering) override
        {
            if(isRetriggering)
                return true;

            bool rising = numberOfPresses == 1;
            switch (buttonID)
            {
            // NO CONNECT, SKIP THESE
            case static_cast<uint16_t>(Hardware::SwId::NC_1): // fall through
            case static_cast<uint16_t>(Hardware::SwId::NC_2): // fall through
            case static_cast<uint16_t>(Hardware::SwId::NC_3): // fall through
            case static_cast<uint16_t>(Hardware::SwId::NC_4): // fall through
            case static_cast<uint16_t>(Hardware::SwId::NC_5): // fall through
            // case static_cast<uint16_t>(Hardware::SwId::NC_6): // caught in ui.h
                break;


            case static_cast<uint16_t>(Hardware::SwId::ENC_4_SW): // pitch knob
            {
                const int page = knob_page[0];
                pitch_reset = rising;

                if(rising)
                {
                    if(page == 0)
                    {
                        enc_values[0][0] = enc_defaults[0][0];
                        engines_[fx_->getEngine()]->setGlobalPitchFree(enc_values[0][0]);
                        engines_[fx_->getEngine()]->resetGlobalPitchQuant();
                        pre_quantized_amount = .5f;
                        if (fx_->getEngine() == CHROMATIC && looper_) {
                            looper_->SetTranspose(0); // LOOPER: back to the untransposed keys
                        }
                    }
                    else if(page == 1)
                    {
                        enc_values[1][0] = enc_defaults[1][0];
                        pan = .5f;
                        engines_[fx_->getEngine()]->setSampleVolume(enc_values[1][0]);
                        engines_[fx_->getEngine()]->setPan(pan);
                    }
                    else {
                        enc_values[2][0] = enc_defaults[2][0];
                        reduce = 0.f;
                        engines_[fx_->getEngine()]->setMasterCutoff(enc_values[2][0]);
                        engines_[fx_->getEngine()]->setSampleReducer(reduce);
                    }

                    //DumpValuePresets();
                    SetPthLedFloat(1, 1.f, 1.f, 1.f);
                }
            break;
            }

            // reset the looper pitch via fall through
            case ENC_5_SW: {
                if (rising) {
                    transport_pressed = true;
                    transport_timer = System::GetNow();
                }
                else {
                    transport_pressed = false;
                }
            }
            break;

            case static_cast<uint16_t>(Hardware::SwId::ENC_1_SW): // attack knob
            {
                if (knob_page[1] == 0) {
                    enc_values[0][1] = enc_defaults[0][1];
                    engines_[fx_->getEngine()]->setStartPoint(enc_values[0][1]);
                }
                else {
                    enc_values[1][1] = enc_defaults[1][1];
                    engines_[fx_->getEngine()]->setAttack(enc_values[1][1]);
                }
            }
            break;

            case static_cast<uint16_t>(Hardware::SwId::ENC_2_SW): // decay knob
            {
                if (knob_page[2] == 0) {
                    enc_values[0][2] = enc_defaults[0][2];
                    engines_[fx_->getEngine()]->setEndPoint(enc_values[0][2]);
                }
                else {
                    enc_values[1][2] = enc_defaults[1][2];
                    engines_[fx_->getEngine()]->setRelease(enc_values[1][2]);
                }
            }
            break;

            case static_cast<uint16_t>(Hardware::SwId::ENC_6_SW): // volume
                if(rising)
                {
                    input_toggled_ = true;
                    fx_->incrementMonitorMode();
                }
            break;

            case static_cast<uint16_t>(Hardware::SwId::ENC_3_SW): // magic wand
            {
                fx_reset = rising;
                if(rising)
                {
                    switch (knob_page[3]) {
                        case 0: {
                            enc_values[0][3] = enc_defaults[0][3];
                            fx_->setGranularMain(enc_values[0][3]);
                            randomness = 0.f;
                            fx_->setGranularAlt(randomness);
                        }
                        break;
                        case 1: {
                            enc_values[1][3] = enc_defaults[1][3];
                            fx_->setGranularMix(enc_values[1][3], fx_->getEngine());
                            feedback = .3f;
                            fx_->setGranularFeedback(feedback);
                        }
                        break;
                    }
                    fx_->setBufferFreeze(false);
                }
            }

            case static_cast<uint16_t>(Hardware::SwId::SW_TOG): // toggle (no longer used, here for safety)
                break;

            case static_cast<uint16_t>(Hardware::SwId::KEY_26): // chompi
            {
                chompi_key_pressed = rising;

                if(rising && selected_slot != kSlotNone)
                {
                    const size_t eng = fx_->getEngine();
                    if(preset_mode == PresetMode::SAVE_SEL)
                    {

                        blink_startt = System::GetNow();

                        preset_mode = PresetMode::SAVING;
                        const uint8_t src_bank = engines_[eng]->getVoiceSlot(); // LOOP SLOTS
                        const bool layer1_in_view = !looper_ || looper_->ViewLayer(eng) == 0;
                        DumpValuePresets(selected_slot);
                        presets_->Save(fx_->getEngine(), selected_slot);
                        engines_[fx_->getEngine()]->saveFileToSlot(static_cast<size_t>(selected_slot));
                        engines_[fx_->getEngine()]->setSample(static_cast<size_t>(selected_slot - 1));
                        // LOOP SLOTS: the bank's A / B loops go with it. If layer 1 is in
                        // view, layer 1 now plays the new bank, so the slot you're in
                        // moves with it.
                        CopyLoopSlots(eng, src_bank, selected_slot);
                        if (layer1_in_view && loaded_bank_[eng] == src_bank) {
                            loaded_bank_[eng] = selected_slot;
                        }
                    }
                    else if(preset_mode == PresetMode::COPY_DEST)
                    {

                        blink_startt = System::GetNow();

                        preset_mode = PresetMode::COPYING;
                        DumpValuePresets(selected_slot);
                        presets_->Save(fx_->getEngine(), selected_slot);
                        if (copy_src != selected_slot) {
                            engines_[fx_->getEngine()]->copySlot(copy_src, selected_slot, cs_engine, 0);
                        }
                        // LOOP SLOTS: the source bank's A / B loops go with it (same engine only)
                        if (cs_engine == eng) {
                            CopyLoopSlots(eng, copy_src, selected_slot);
                        }
                    }
                    else if(preset_mode == PresetMode::ERASE_SEL)
                    {
                        // if a voice is playing that slot, stop it

                        preset_mode = PresetMode::ERASING;
            
                        blink_startt = System::GetNow();

                        engines_[fx_->getEngine()]->deleteSlot(static_cast<size_t>(selected_slot));
                        engines_[fx_->getEngine()]->setSample(14);
                        EraseLoopSlots(eng, selected_slot); // LOOP SLOTS
                    }
                }
                return false;
                break;
            }

            // TEMPO: CHOMPI + Play held shows the tempo on the white keys (see
            // DrawTempo). Play still does nothing to the transport in the shift menu.
            case static_cast<uint16_t>(Hardware::SwId::KEY_27): { //Play
                tempo_show_ = rising;
                if (rising) {
                    tempo_cycle_len_ = 0; // start a fresh readout now
                }
            }
            break;

            case static_cast<uint16_t>(Hardware::SwId::KEY_28): { //Loop
                // LOOPER: shift + Loop is undo (tap) / clear (hold), handled by
                // NoteLooper. The arp rest patterns that lived here are gone.
            }
            break;

            case static_cast<uint16_t>(Hardware::SwId::KEY_16): // Jammi mode bank, fall through
            case static_cast<uint16_t>(Hardware::SwId::KEY_17): // Cubbi mode bank
            {                
                if(rising && !no_sd_card_)
                {
                    // LOOPER: TEMPO silenced every voice of the engine you were leaving
                    // here (unless its arpeggiator was playing), so a key held across the
                    // switch couldn't hang. With the looper, key releases reach both
                    // engines' loops and end the right note, so nothing is silenced: a
                    // held key sounds until you let go, and the other engine's loop
                    // plays on untouched.
                    if(buttonID == static_cast<uint16_t>(Hardware::SwId::KEY_16)) { // This will happen repeatedly (bad)
                        fx_->setEngine(CHROMATIC);
                        saveState(1, state_->getState());
                        recallState(0, state_->getState(), false);
                        arpSeq_->setEngine(true);
                    }
                    else {
                        fx_->setEngine(SLICE);
                        saveState(0, state_->getState());
                        recallState(1, state_->getState(), false);
                        arpSeq_->setEngine(false);
                    }
                }
                else if(!rising)
                    return false; // note off falls through

            }
            break;

            case static_cast<uint16_t>(Hardware::SwId::KEY_18): // mic in, fall through
            case static_cast<uint16_t>(Hardware::SwId::KEY_19): // aux in, fall through
            case static_cast<uint16_t>(Hardware::SwId::KEY_20): // resample
            {
                if(rising)
                {
                    InputSource source;
                    if(buttonID == static_cast<uint16_t>(Hardware::SwId::KEY_18))
                        source = InputSource::MIC;
                    else if(buttonID == static_cast<uint16_t>(Hardware::SwId::KEY_19))
                        source = InputSource::LINE_IN;
                    else
                        source = InputSource::RESAMPLE;
                    fx_->SetInputSource(source);
                }
                else if(!rising)
                    return false; // note off falls through

                break;
            }

            // LOOP SLOTS: A / B. Tap switches to that slot of layer 1's bank (an empty
            // one starts as a copy of what's playing); hold for a second saves the
            // loop into it (see Draw).
            case static_cast<uint16_t>(Hardware::SwId::KEY_21): // A, fall through
            case static_cast<uint16_t>(Hardware::SwId::KEY_22): // B
            {
                const int s = buttonID == static_cast<uint16_t>(Hardware::SwId::KEY_21) ? 0 : 1;
                if (rising) {
                    ab_down_ = s;
                    ab_time_ = System::GetNow();
                    ab_saved_ = false;
                }
                else if (ab_down_ == s) {
                    if (!ab_saved_) {
                        SwitchLoopSlot(s);
                    }
                    ab_down_ = -1;
                }
                break;
            }


            case static_cast<uint16_t>(Hardware::SwId::KEY_23): // erase
            {
                if(rising && !no_sd_card_)
                {
                    if(preset_mode == PresetMode::NONE)
                        preset_mode = PresetMode::ERASE_SEL;
                    else if(preset_mode == PresetMode::ERASE_SEL)
                        preset_mode = PresetMode::NONE;
                    else
                        break;

                    selected_slot = kSlotNone;
                }
                else if(!rising)
                    return false; // note off falls through

                break;
            }

            case static_cast<uint16_t>(Hardware::SwId::KEY_24): // copy
            {
                if(rising && !no_sd_card_)
                {                    
                    if(preset_mode == PresetMode::NONE)
                        preset_mode = PresetMode::COPY_SRC;
                    else if(preset_mode == PresetMode::COPY_SRC 
                            || preset_mode == PresetMode::COPY_DEST)
                        preset_mode = PresetMode::NONE;
                    else
                        break;

                    copy_src = kSlotNone;
                    selected_slot = kSlotNone;
                    cs_engine = kSlotNone;

                }
                else if(!rising)
                    return false; // note off falls through

                break;
            }

            case static_cast<uint16_t>(Hardware::SwId::KEY_25): // save
            {
                if(rising && !no_sd_card_)
                {
                    if(preset_mode == PresetMode::NONE)
                        preset_mode = PresetMode::SAVE_SEL;
                    else if(preset_mode == PresetMode::SAVE_SEL)
                        preset_mode = PresetMode::NONE;
                    else
                        break;

                    selected_slot = kSlotNone;
                }                
                else if(!rising)
                    return false; // note off falls through

                break;
            }

            // white keys and play/pause
            default:
                if (rising)
                {
                    size_t slot_req = KeyToSlot(buttonID);
                    if(buttonID == 33 || buttonID == 34)
                        slot_req = 16;

                    if(slot_req == kSlotNone)
                    {
                        // do nothing
                    }
                    else if(slot_req == 16)
                    {
                        if (preset_mode == PresetMode::COPY_DEST && copy_src != 16)
                        {
                            selected_slot = slot_req;
                        }
                    }
                    else if(preset_mode == PresetMode::COPY_SRC && engines_[fx_->getEngine()]->isValidSample(slot_req))
                    {
                        copy_src = slot_req;
                        cs_engine = fx_->getEngine();
                        preset_mode = PresetMode::COPY_DEST;
                    }
                    else if(preset_mode == PresetMode::COPY_DEST)
                    {
                        selected_slot = slot_req;
                    }
                    else if(preset_mode == PresetMode::NONE && engines_[fx_->getEngine()]->isValidSample(slot_req)
                            && !no_sd_card_)
                    {
                        selected_slot = slot_req;
                        PickBank(static_cast<uint8_t>(slot_req)); // LAYERS
                    }
                    else if(preset_mode == PresetMode::ERASE_SEL && slot_req != 15 && 
                            engines_[fx_->getEngine()]->isValidSample(slot_req))
                    {
                        selected_slot = slot_req;
                    }
                    else if(preset_mode == PresetMode::SAVE_SEL && slot_req != 15)
                    {
                        selected_slot = slot_req;
                    }
                }
                else if(buttonID < 29) // white keys, no play / pause
                {
                    return false; // allow releasing notes in shift menu
                }
                break;
            }

            return true;
        }

        void OnFocusGained() override
        {
            fx_reset = false;
            pitch_reset = false;
            chompi_key_pressed = true;

            input_toggled_ = false;

            copy_src = kSlotNone;
            preset_mode = PresetMode::NONE;

            ab_down_ = -1;       // LOOP SLOTS
            tempo_show_ = false; // TEMPO
        }

        inline void SetSwitchState(bool state) { switch_state = state; }

        bool IsClosable()
        { 
            if(
                System::GetNow() - blink_startt > 1000                              // animation done AND
                && ((preset_mode == PresetMode::SAVING)    // (finished saving OR
                || (preset_mode == PresetMode::COPYING)    // finished copying OR
                || (preset_mode == PresetMode::ERASING)        // finished erasing OR
                || (preset_mode == PresetMode::NONE && !chompi_key_pressed))        // did nothing
            )
            {
                return true;
            }

            return false;
        }

        size_t const KeyToSlot(size_t buttonID)
        {
            if (buttonID == 7)
                return kSlotNone;
            else if (buttonID < 12)
                return buttonID - 6;
            else if (buttonID < 15)
                return kSlotNone;
            else if (buttonID == 15)
                return 1;
            else if (buttonID < 21)
                return buttonID - 10;
            else if (buttonID < 24)
                return kSlotNone;
            else if (buttonID < 29)
                return buttonID - 13;
    
            return kSlotNone;
        }

        void InitStatesFromDefault() {
            SavedState default_state;
            for (size_t page = 0; page < 2; ++page) {
                for (size_t enc = 0; enc < 4; ++enc) {
                    default_state.enc_values[page][enc] = enc_values[page][enc];
                }
            }
            default_state.filter = enc_values[2][0];
            default_state.pan = pan;
            default_state.redux = reduce;
            default_state.loop = true;
            default_state.sustain = true;
            default_state.randomness = randomness;
            default_state.feedback = feedback;
            default_state.out_gain = enc_values[0][5];
            default_state.comp = final_comp;
            default_state.in_gain = enc_values[1][5];
            default_state.sample_slot = 15;
            default_state.monitor_mode = fx_->getMonitorMode();
            default_state.pattern = 0;
            default_state.rest_pattern = 0;
            default_state.clock_div = clock_manager_->getClockDivPos(0);
            default_state.play = false;
            default_state.latch_state = 0;
            default_state.arp_randomness = arp_randomness;
            default_state.transpose = 0; // LOOPER
            default_state.sequence = {};
            for (size_t i = 0; i < StateSaver::StateSlot::LAST; ++i) {
                state_->Save(i, &default_state, nullptr);
            }
        }

        void saveState(size_t eng, StateSaver::State st) __attribute__((optimize("-O0"))) {
            SavedState myState;
            for (size_t page = 0; page < 2; ++page) {
                for (size_t enc = 0; enc < 4; ++enc) {
                    myState.enc_values[page][enc] = enc_values[page][enc];
                }
            }
            myState.filter = enc_values[2][0];
            myState.pan = pan;
            myState.redux = reduce;
            myState.loop = loop;
            myState.sustain = sustain;
            myState.randomness = randomness;
            myState.feedback = feedback;
            myState.out_gain = enc_values[0][5];
            myState.comp = final_comp;
            myState.in_gain = enc_values[1][5];
            myState.sample_slot = engines_[eng]->getVoiceSlot();
            myState.monitor_mode = fx_->getMonitorMode();
            myState.pattern = arpSeq_->getPattern();
            myState.rest_pattern = arpSeq_->getRestMode();
            myState.clock_div = clock_manager_->getClockDivPos(eng);
            myState.play = arpSeq_->getPlay(eng);
            myState.latch_state = arpSeq_->getLatchType(eng);
            myState.arp_randomness = arp_randomness;
            myState.transpose = (eng == CHROMATIC && looper_) ? static_cast<int8_t>(looper_->Transpose()) : 0; // LOOPER
            std::vector<NoteInfo> *seq = arpSeq_->getSequence(eng);
            size_t slot = eng * 2 + static_cast<size_t>(st);
            state_->Save(slot, &myState, seq);
        }

        void recallState(size_t eng, StateSaver::State st, bool apply_params) {
            size_t slot = eng * 2 + static_cast<size_t>(st);
            SavedState *foregroundState = state_->Recall(slot);
            for (size_t page = 0; page < 2; ++page) {
                for (size_t enc = 0; enc < 4; ++enc) {
                    enc_values[page][enc] = foregroundState->enc_values[page][enc];
                }
            }
            enc_values[2][0] = foregroundState->filter;
            reduce = foregroundState->redux;
            pan = foregroundState->pan;
            loop = foregroundState->loop;
            sustain = foregroundState->sustain;
            randomness = foregroundState->randomness;
            feedback = foregroundState->feedback;
            enc_values[0][5] = foregroundState->out_gain;
            final_comp = foregroundState->comp;
            enc_values[1][5] = foregroundState->in_gain;
            arp_randomness = foregroundState->arp_randomness;
            // Maybe a check if anything has actually changed?
            if (apply_params) {
                SavedState *backgroundState = state_->Recall(slot > 1 ? slot - 2 : slot + 2);
                size_t fg_idx = eng;
                size_t bg_idx = eng ^ 1;
                applyEngineParams(fg_idx, foregroundState);
                applyEngineParams(bg_idx, backgroundState);
                fx_->setGranularMain(enc_values[0][3]);
                fx_->setGranularMix(enc_values[1][3], fg_idx);
                fx_->setGranularAlt(randomness);
                fx_->setGranularFeedback(feedback);
                fx_->setGain(enc_values[0][5]);
                fx_->setFinalComp(final_comp);
                fx_->setInputGain(enc_values[1][5]);
                fx_->setMonitorMode(foregroundState->monitor_mode);
                clock_manager_->changeTempo(0);
            }
        }

        void applyEngineParams(size_t eng, SavedState *state) {
            engines_[eng]->setGlobalPitchFree(state->enc_values[0][0]);
            engines_[eng]->setSample(state->sample_slot - 1);
            engines_[eng]->setAttack(state->enc_values[1][1]);
            engines_[eng]->setRelease(state->enc_values[1][2]);
            engines_[eng]->setStartPoint(state->enc_values[0][1]);
            engines_[eng]->setEndPoint(state->enc_values[0][2]);
            engines_[eng]->setMasterCutoff(state->filter);
            engines_[eng]->setPan(state->pan);
            engines_[eng]->setSampleReducer(state->redux);
            engines_[eng]->setSampleVolume(state->enc_values[1][0]);
            engines_[eng]->setLoop(state->loop);
            engines_[eng]->setSustain(state->sustain);
            arpSeq_->setSequence(eng, &state->sequence);
            arpSeq_->setPattern(eng, state->pattern);
            arpSeq_->setRestMode(eng, state->rest_pattern);
            arpSeq_->setPlayDirect(eng, state->play);
            arpSeq_->setLatchDirect(eng, state->latch_state);
            arpSeq_->setRandomness(state->arp_randomness, eng);
            clock_manager_->setDiv(eng, state->clock_div);
            if (eng == CHROMATIC && looper_) {
                looper_->SetTranspose(state->transpose); // LOOPER
            }
        }

        void resetAfterRecording() {
            pan = .5f;
            reduce = 0.f;
            engines_[fx_->getEngine()]->setPan(pan);
            engines_[fx_->getEngine()]->setSampleReducer(reduce);
        }

        bool no_sd_card_ = false;
        inline void NoSDCard() { no_sd_card_ = true; }

    private:
        // ---------------- LAYERS ----------------

        /** A layer's knob values, kept while another layer is in view. */
        struct LayerUi {
            float pitch, start, end;          // enc_values[0][0..2]
            float volume, attack, release;    // enc_values[1][0..2]
            float filter;                     // enc_values[2][0]
            float pan, reduce, loop, sustain; // the shift menu's own
            bool valid;
        };

        void StoreLayerUi(size_t eng, int layer)
        {
            LayerUi &u = layer_ui_[eng & 1][layer & 1];
            u.pitch = enc_values[0][0];
            u.start = enc_values[0][1];
            u.end = enc_values[0][2];
            u.volume = enc_values[1][0];
            u.attack = enc_values[1][1];
            u.release = enc_values[1][2];
            u.filter = enc_values[2][0];
            u.pan = pan;
            u.reduce = reduce;
            u.loop = loop;
            u.sustain = sustain;
            u.valid = true;
        }

        void LoadLayerUi(size_t eng, int layer)
        {
            const LayerUi &u = layer_ui_[eng & 1][layer & 1];
            enc_values[0][0] = u.pitch;
            enc_values[0][1] = u.start;
            enc_values[0][2] = u.end;
            enc_values[1][0] = u.volume;
            enc_values[1][1] = u.attack;
            enc_values[1][2] = u.release;
            enc_values[2][0] = u.filter;
            pan = u.pan;
            reduce = u.reduce;
            loop = u.loop;
            sustain = u.sustain;
        }

        /** Shift + white key picked a bank. Key view: it replaces the layer in view, as
         *  in TEMPO. Step view: if the layer in view has no notes, it replaces it; if the
         *  other layer is still empty, the bank goes there and it comes into view;
         *  otherwise the bank waits, and takes over the layer in view (its notes move
         *  with it) when you next trigger a sample on this engine. */
        void PickBank(uint8_t slot)
        {
            const size_t eng = fx_->getEngine();
            if (!looper_ || !looper_->InStepView()) {
                pending_bank_[eng & 1] = 0;
                SetVoiceSlot(slot - 1);
                return;
            }
            const int view = looper_->ViewLayer(eng);
            const int other = view ^ 1;
            if (engines_[eng]->getVoiceSlot() == slot) {
                pending_bank_[eng & 1] = 0; // already playing it: cancel a waiting bank
                return;
            }
            if (!looper_->LayerHasNotes(eng, view)) {
                pending_bank_[eng & 1] = 0;
                SetVoiceSlot(slot - 1);
                return;
            }
            if (!EngineLayerAssigned(engines_, eng, other)) {
                pending_bank_[eng & 1] = 0;
                SwitchLayer(eng, other);
                SetVoiceSlot(slot - 1);
                return;
            }
            pending_bank_[eng & 1] = slot;
        }

        /** The bank (1-15) one of an engine's layers plays. */
        uint8_t EngineLayerSlot(size_t eng, int layer)
        {
            if (eng == CHROMATIC) {
                return static_cast<sampleEngine *>(engines_[CHROMATIC])->getLayerSlot(layer);
            }
            return static_cast<sliceEngine *>(engines_[SLICE])->getLayerSlot(layer);
        }

        // ---------------- TEMPO readout ----------------

        /** Read the tempo, rounded to whole BPM, into the digits to show, in order,
         *  leaving out a leading zero. The first digit shown flashes once, the second
         *  twice, the third three times. Also works out how long one pass of the
         *  readout takes. */
        void BuildTempoDigits()
        {
            const int bpm = (clock_manager_->getTempo() + 1) / 2; // clock units are 2 x BPM
            const int hundreds = (bpm / 100) % 10;
            tempo_ndig_ = 0;
            if (hundreds != 0) {
                tempo_digit_[tempo_ndig_++] = static_cast<uint8_t>(hundreds);
            }
            tempo_digit_[tempo_ndig_++] = static_cast<uint8_t>((bpm / 10) % 10);
            tempo_digit_[tempo_ndig_++] = static_cast<uint8_t>(bpm % 10);
            for (int i = 0; i < tempo_ndig_; i++) {
                tempo_place_[i] = static_cast<uint8_t>(i + 1); // flashes: its position in the number
            }

            tempo_cycle_len_ = kTempoRestMs;
            for (int i = 0; i < tempo_ndig_; i++) {
                tempo_cycle_len_ += tempo_place_[i] * (kTempoOnMs + kTempoOffMs) + kTempoGapMs;
            }
        }

        /** The tempo, one digit at a time, in order: the digit's white key (key 10 for
         *  0) flashes once for the first digit, twice for the second, three times for
         *  the third; then a pause, and again, re-reading the tempo each pass. The other
         *  white keys are dark. */
        void DrawTempo(uint32_t now)
        {
            if (tempo_cycle_len_ == 0 || now - tempo_cycle_start_ >= tempo_cycle_len_) {
                BuildTempoDigits();
                tempo_cycle_start_ = now;
            }
            uint32_t p = now - tempo_cycle_start_;
            int lit = -1;
            for (int i = 0; i < tempo_ndig_; i++) {
                const uint32_t flashes = tempo_place_[i] * (kTempoOnMs + kTempoOffMs);
                if (p < flashes) {
                    if (p % (kTempoOnMs + kTempoOffMs) < kTempoOnMs) {
                        lit = tempo_digit_[i] == 0 ? 10 : tempo_digit_[i];
                    }
                    break;
                }
                p -= flashes;
                if (p < kTempoGapMs) {
                    break;
                }
                p -= kTempoGapMs;
            }
            for (int key = 1; key <= 15; key++) {
                SetSmtLedFloat(25 - key, 0.f, 0.f, 0.f); // white key n is LED 25 - n
            }
            if (lit > 0) {
                SetSmtLedFloat(25 - lit, 1.f, 1.f, 1.f);
            }
        }

        static constexpr uint32_t kTempoOnMs   = 180;  // a flash
        static constexpr uint32_t kTempoOffMs  = 180;  // between flashes
        static constexpr uint32_t kTempoGapMs  = 600;  // between digits
        static constexpr uint32_t kTempoRestMs = 1200; // before the readout repeats

        // ---------------- LOOP SLOTS ----------------

        /** The bank whose A / B slots the keys act on: the one layer 1 plays, whichever
         *  layer is in view. */
        uint8_t SlotBank(size_t eng) { return EngineLayerSlot(eng, 0); }

        static void LayerUiToArray(const LayerUi &u, float *v)
        {
            v[0] = u.pitch;
            v[1] = u.start;
            v[2] = u.end;
            v[3] = u.volume;
            v[4] = u.attack;
            v[5] = u.release;
            v[6] = u.filter;
            v[7] = u.pan;
            v[8] = u.reduce;
            v[9] = u.loop;
            v[10] = u.sustain;
        }

        static void ArrayToLayerUi(const float *v, LayerUi &u)
        {
            u.pitch = v[0];
            u.start = v[1];
            u.end = v[2];
            u.volume = v[3];
            u.attack = v[4];
            u.release = v[5];
            u.filter = v[6];
            u.pan = v[7];
            u.reduce = v[8];
            u.loop = v[9];
            u.sustain = v[10];
            u.valid = true;
        }

        /** Put a slot's values for one layer on the engine's edit layer, playing bank. */
        void ApplyLayerValues(size_t eng, uint8_t bank, const float *v)
        {
            if (engines_[eng]->isValidSample(bank)) {
                engines_[eng]->setSample(bank - 1);
            }
            engines_[eng]->setGlobalPitchFree(v[0]);
            engines_[eng]->resetGlobalPitchQuant();
            engines_[eng]->setStartPoint(v[1]);
            engines_[eng]->setEndPoint(v[2]);
            engines_[eng]->setSampleVolume(v[3]);
            engines_[eng]->setAttack(v[4]);
            engines_[eng]->setRelease(v[5]);
            engines_[eng]->setMasterCutoff(v[6]);
            engines_[eng]->setPan(v[7]);
            engines_[eng]->setSampleReducer(v[8]);
            engines_[eng]->setLoop(v[9]);
            engines_[eng]->setSustain(v[10]);
        }

        /** The settings a slot keeps: each layer's bank and values, the transpose, the
         *  effects and the tempo (and, for reference, the layer in view). (The notes
         *  come from the looper.) */
        void FillSlotSettings(LoopSlot &d)
        {
            const size_t eng = fx_->getEngine();
            const int view = looper_ ? looper_->ViewLayer(eng) : 0;
            StoreLayerUi(eng, view);
            for (int l = 0; l < kNumLayers; l++) {
                const bool assigned = EngineLayerAssigned(engines_, eng, l);
                const bool ok = assigned && layer_ui_[eng & 1][l].valid;
                d.bank[l] = assigned ? EngineLayerSlot(eng, l) : 0;
                d.layer_ok[l] = ok ? 1 : 0;
                if (ok) {
                    LayerUiToArray(layer_ui_[eng & 1][l], d.layer[l]);
                }
            }
            d.view_layer = static_cast<uint8_t>(view);
            d.v1_other_bank = 0;
            d.transpose = (eng == CHROMATIC && looper_) ? static_cast<int8_t>(looper_->Transpose()) : 0;
            d.fx[0] = enc_values[0][3];
            d.fx[1] = enc_values[1][3];
            d.fx[2] = randomness;
            d.fx[3] = feedback;
            d.fx[4] = final_comp;
            // TEMPO: the tempo running now (internal, or the incoming MIDI clock's)
            const int tempo = clock_manager_->getTempo();
            d.tempo_x2 = static_cast<uint16_t>(tempo < 0 ? 0 : (tempo > 65535 ? 65535 : tempo));
        }

        /** Bring back a slot's settings: each layer back on its own bank with its own
         *  values, the transpose, the effects and the tempo. The layer in view stays
         *  where it is, unless the slot doesn't use it (layer 2 on a one-layer loop):
         *  then the view falls back to layer 1, so the knobs never point at an empty
         *  layer. */
        void ApplySlotSettings(const LoopSlot &t)
        {
            const size_t eng = fx_->getEngine();
            for (int l = 0; l < kNumLayers; l++) {
                const uint8_t b = t.bank[l];
                if (!LoopSlotStore::InRange(b) || !t.layer_ok[l]) {
                    continue;
                }
                EngineSetEditLayer(engines_, eng, l);
                ApplyLayerValues(eng, b, t.layer[l]);
                ArrayToLayerUi(t.layer[l], layer_ui_[eng & 1][l]);
            }
            int view = looper_ ? looper_->ViewLayer(eng) : 0;
            if (!LoopSlotStore::InRange(t.bank[view]) || !t.layer_ok[view]) {
                view = 0;
            }
            EngineSetEditLayer(engines_, eng, view);
            if (looper_) {
                looper_->SetViewLayer(eng, view);
            }
            if (layer_ui_[eng & 1][view].valid) {
                LoadLayerUi(eng, view);
            }
            if (eng == CHROMATIC && looper_) {
                looper_->SetTranspose(t.transpose);
            }
            enc_values[0][3] = t.fx[0];
            enc_values[1][3] = t.fx[1];
            randomness = t.fx[2];
            feedback = t.fx[3];
            final_comp = t.fx[4];
            fx_->setGranularMain(enc_values[0][3]);
            fx_->setGranularMix(enc_values[1][3], eng);
            fx_->setGranularAlt(randomness);
            fx_->setGranularFeedback(feedback);
            fx_->setFinalComp(final_comp);
            // TEMPO: a slot that has one (0 = saved before tempos were) sets the tempo,
            // on the internal clock only (with MIDI clock the incoming clock decides).
            // The tempo knob's position follows (TEMPO's 160-480 range).
            if (t.tempo_x2 != 0 && clock_manager_->getClockMode() == FREE) {
                int tempo = t.tempo_x2;
                tempo = tempo < 160 ? 160 : (tempo > 480 ? 480 : tempo);
                clock_manager_->setTempo(static_cast<size_t>(tempo));
                enc_values[0][4] = static_cast<float>(tempo - 160) / 320.f;
            }
            pending_bank_[eng & 1] = 0;
        }

        /** Hold A / B: save the current loop and settings into that slot of layer 1's
         *  bank, and flag it for the card. */
        void SaveLoopSlot(int s)
        {
            const size_t eng = fx_->getEngine();
            const uint8_t bank = SlotBank(eng);
            if (!looper_ || !LoopSlotStore::InRange(bank)) {
                return;
            }
            FillSlotSettings(loop_store.At(eng, bank, s));
            looper_->QueueSlotSave(eng, bank, s, true);
            loaded_bank_[eng] = bank;
            loaded_slot_[eng] = s;
            flash_slot_ = static_cast<int8_t>(s);
            flash_time_ = System::GetNow();
        }

        /** Tap A / B: keep the loop you're leaving in its slot (for the session), then
         *  recall this slot of layer 1's bank, or, if it's empty, start it as a copy
         *  of what's playing. */
        void SwitchLoopSlot(int s)
        {
            const size_t eng = fx_->getEngine();
            const uint8_t bank = SlotBank(eng);
            if (!looper_ || !LoopSlotStore::InRange(bank)) {
                return;
            }
            if (loaded_bank_[eng] == bank && loaded_slot_[eng] == s) {
                return; // already there
            }
            if (LoopSlotStore::InRange(loaded_bank_[eng])) {
                FillSlotSettings(loop_store.At(eng, loaded_bank_[eng], loaded_slot_[eng]));
                looper_->QueueSlotSave(eng, loaded_bank_[eng], loaded_slot_[eng], false);
            }
            LoopSlot &t = loop_store.At(eng, bank, s);
            if (t.valid) {
                ApplySlotSettings(t);
                looper_->QueueSlotLoad(eng, bank, s);
            }
            else {
                FillSlotSettings(t);
                looper_->QueueSlotSave(eng, bank, s, false);
            }
            loaded_bank_[eng] = bank;
            loaded_slot_[eng] = s;
        }

        /** Bank save / copy: a bank's two slots go to another bank (and to the card). */
        void CopyLoopSlots(size_t eng, int from, int to)
        {
            if (from == to || !LoopSlotStore::InRange(from) || !LoopSlotStore::InRange(to)) {
                return;
            }
            for (int s = 0; s < 2; s++) {
                LoopSlot &dst = loop_store.At(eng, to, s);
                dst = loop_store.At(eng, from, s);
                // A layer that played the source bank plays the destination in the copy.
                for (int l = 0; l < kNumLayers; l++) {
                    if (dst.bank[l] == from) {
                        dst.bank[l] = static_cast<uint8_t>(to);
                    }
                }
                if (dst.valid) {
                    loop_store.RequestWrite(eng, to, s);
                }
                else {
                    loop_store.RequestErase(eng, to, s);
                }
            }
        }

        /** Bank erase: its two slots are emptied (and deleted from the card). */
        void EraseLoopSlots(size_t eng, int bank)
        {
            if (!LoopSlotStore::InRange(bank)) {
                return;
            }
            for (int s = 0; s < 2; s++) {
                loop_store.At(eng, bank, s).valid = 0;
                loop_store.RequestErase(eng, bank, s);
            }
            if (loaded_bank_[eng] == bank) {
                loaded_bank_[eng] = 0;
            }
        }

        LayerUi layer_ui_[2][kNumLayers]; // per engine, per layer
        uint8_t pending_bank_[2];         // per engine: bank (1-15) waiting, 0 = none

        // LOOP SLOTS
        int8_t   ab_down_;        // A (0) / B (1) held, -1 = neither
        bool     ab_saved_;       // this hold already saved
        uint32_t ab_time_;        // when it went down
        uint8_t  loaded_bank_[2]; // per engine: layer 1's bank when the loop's slot was
                                  // last recalled / saved, 0 = none
        uint8_t  loaded_slot_[2]; // per engine: that slot (A / B)
        int8_t   flash_slot_;     // slot whose key flashes green after a save, -1 = none
        uint32_t flash_time_;

        // TEMPO readout (CHOMPI + Play held)
        bool     tempo_show_;
        uint32_t tempo_cycle_start_; // when this pass of the readout began
        uint32_t tempo_cycle_len_;   // how long a pass lasts, 0 = start a new one
        uint8_t  tempo_digit_[3];    // digits to show, in order
        uint8_t  tempo_place_[3];    // flashes for each: 1 for the first digit, 2, 3
        int      tempo_ndig_;

        NoteLooper *looper_ = nullptr; // LOOPER
        clockManager *clock_manager_;
        BaseEngine **engines_;
        fxEngine *fx_;
        Hardware *hw_;
        ArpeggiatorSequencer *arpSeq_;
        PresetManager* presets_;
        StateSaver *state_;
        float** enc_values;
        const float** enc_defaults;
        uint8_t* knob_page;

        bool quantized_pitch_;

        bool input_toggled_;

        const float* key_color;

        bool transport_pressed = false;
        uint32_t transport_timer, transport_blink, transport_blink_timer;
        bool transport_blink_state, transport_blinking;

        bool chompi_key_pressed = false;
        bool blink_state = true;
        uint32_t blink_startt;
        uint32_t last_blink;

        int32_t window_encoder_counter;

        uint8_t midi_channel[kNumEngines] = {0, 0};

        float feedback;
        float randomness;
        float atk, rel;
        float pan;
        float loop, sustain;
        float pre_quantized_amount;
        float final_comp;
        float wavetable_idx;
        float reduce;
        float arp_randomness;

        bool fx_reset = false;
        bool pitch_reset = false;

        uint8_t selected_slot = kSlotNone;
        uint8_t copy_src = kSlotNone;
        uint8_t cs_engine = kSlotNone;
        bool switch_state;

        PresetMode preset_mode = PresetMode::NONE;
    };
} // namespace chompi