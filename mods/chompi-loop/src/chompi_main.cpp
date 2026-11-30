#include "hardware.h"
#include "temp_led_stuff.h"
#include "daisysp.h"
#include "fatfs.h"
#include "diskio.h"

// LOOPER: code space. The audio path is included first and compiled at the build's
// -O3: the engines, the sample player, the effects, the clock and the looper core.
// Everything after the push (pages, menus, MIDI, options, presets, the looper's
// glue, the loop files) is compiled for size: it runs a few times a second, not per
// sample. (#pragma once in each header means the later includes don't recompile them.)
#include "EngineBase.h"
#include "SampleManager.h"
#include "SampleEngine.h"
#include "SliceEngine.h"
#include "clockManager.h"
#include "granularDelay.h"
#include "reverb.h"
#include "FxEngine.h"
#include "LoopCore.h"

#pragma GCC push_options
#pragma GCC optimize("Os")
#include "OptionsManager.h"
#include "ArpeggiatorSequencer.h"
#include "StateSaver.h"
#include "NoteLooper.h"
#include "LoopFiles.h"
#include "MidiManager.h"
#include "ui.h"
#pragma GCC pop_options

#define MAX_CYCLES 256
#define MAX_SAMPLES_PER_CYCLE 2048
constexpr size_t kBufferSize = 480000; // 10 sec @ 48kHz mono

using namespace daisy;
using namespace chompi;

Hardware hw;
UserInterface ui;

float __attribute__((section(".sdram_bss"))) granularBuffer[kBufferSize * 2]; // *2 for stereo so 10 sec stereo
float __attribute__((section(".sdram_bss"))) frozenBuffer[kBufferSize * 2]; // *2 for stereo so 10 sec stereo

SdmmcHandler sdmmc;
FatFSInterface fsi;
PresetManager presets;
OptionsManager options;
sampleEngine sEngine;
sliceEngine slice;
sampleManager sManager;
fxEngine fx;
FileStreamingManager file_manager;
ArpeggiatorSequencer arpSeq;
clockManager cManager;
MidiManager midi;
NoteLooper noteLooper; // (not "looper": that name is the looper code's namespace)
loop_files::Service loopFiles; // LOOPER: loop slots on the SD card
granularDelay delay;
StateSaver stateSaver;
BaseEngine* engines[2] = { &sEngine, &slice };
Reverb __attribute__((section(".dtcmram_bss"))) reverb;
TimerHandle midi_clock_timer;

size_t tim_base_freq;

size_t testThingy;

float chromaBuffer[2][48];
float sliceBuffer[2][48];

float *chromaPtr[2] = { chromaBuffer[0], chromaBuffer[1] };
float *slicePtr[2] = { sliceBuffer[0], sliceBuffer[1] };

volatile uint32_t testTimer;

// LOOPER: load meter. The longest audio callback since the main loop last read it,
// in µs. The budget is one block: 24 samples at 48 kHz = 500 µs.
volatile uint32_t loadPeakUs = 0;
constexpr uint32_t kBlockBudgetUs = 500;

bool testLoad; //To make sure wavetables don't get loaded until later
bool testSDLoaded;

void *sample_ram_start = (void *)0xC0000000;

daisysp::Oscillator osc;

// CpuLoadMeter meter;
uint32_t pret, sd_checkt;
// bool log_batt;
bool booting = true;
bool loading_screen = true;
size_t loading_screen_time = 0;
bool rainbow_done = false;

/** breakdown:
 *  Inputs:
 *  Channel 1 - Microphone
 *  Channel 2 - X
 *  Channel 3 - Aux L
 *  Channel 3 - Aux R
 *
 *  Outputs:
 *  Channel 1 - Headphone L
 *  Channel 2 - Headphone R
 *  Channel 3 - Master L
 *  Channel 4 - Master R
 */
bool line_in_state;

void AudioCallback(AudioHandle::InputBuffer in, AudioHandle::OutputBuffer out, size_t size)
{
    // meter.OnBlockStart();
    uint32_t point1 = System::GetUs();

    for(size_t i = 0; i < size; i++) {
        out[0][i] = out[1][i] = out[2][i] = out[3][i] = 0.f;
    }

    if((booting || loading_screen) && !ui.InTestMode())
    {
        hw.ProcessAllControls();
        ui.GenerateEvents();
        ui.DoEvents();

        return;
    }

    midi.ProcessMidiIn();
    cManager.averageMidiClock();

    hw.ProcessAllControls();
    ui.GenerateEvents();
    if (cManager.checkIntervalExpired(0)) {
        arpSeq.setClockEdge(0);
        delay.setClockEdge();
    }
    if (cManager.checkIntervalExpired(1)) {
        arpSeq.setClockEdge(1);
    }
    cManager.checkIntervalExpired(2);
    noteLooper.Process(); // before the engines' Prepare() so looper notes start this block
    arpSeq.Prepare();
    for (size_t i = 0; i < kNumEngines; ++i) {
        engines[i]->Prepare();
    }

    if(hw.jack_detect.Read() != line_in_state)
    {
        if(hw.jack_detect.Read())
            fx.SetInputSource(InputSource::LINE_IN);
        else
            fx.SetInputSource(InputSource::MIC);
    }
    line_in_state = hw.jack_detect.Read();

    if(ui.InTestMode() && ui.GetToggleState())
    {
        for(size_t i = 0; i < size; i++)
        {
            out[0][i] = out[1][i] = out[2][i] = out[3][i] = osc.Process();
        }
    }
    else {
    }

    if (testSDLoaded) {

        engines[0]->Process(in, chromaPtr, size);
        engines[1]->Process(in, slicePtr, size);

        for (size_t i = 0; i < size; ++i) {
            out[0][i] = chromaBuffer[0][i] + sliceBuffer[0][i];
            out[1][i] = chromaBuffer[1][i] + sliceBuffer[1][i];
        }

        fx.Process(in, out, size, chromaPtr, slicePtr);
        fx.ApplyOutputFX(in, out, size);
    }
    else {
        for(size_t i = 0; i < size; i++)
        {
            out[0][i] = out[1][i] = out[2][i] = out[3][i] = 0.f;
        }
    }

    testTimer = System::GetUs() - point1;
    if (testTimer > loadPeakUs) {
        loadPeakUs = testTimer; // LOOPER: load meter
    }

    // meter.OnBlockEnd();
}

void MidiClockCallback(void* ctx)
{
    // Called at the timer frequency
    if (noteLooper.IsRunning() && options.midi_clock_out && cManager.getClockMode() == FREE) {
        midi.QueueMidiClock();
    }
    cManager.incrementCounters();
    delay.setClockPulse();
}

void InitMidiClockTimer()
{
    TimerHandle::Config tim_cfg;

    // Pick a timer not used by libDaisy or audio
    tim_cfg.periph = TimerHandle::Config::Peripheral::TIM_16; // better choice than TIM_2
    tim_cfg.dir    = TimerHandle::Config::CounterDir::UP;
    tim_cfg.enable_irq = true;

    float bpm = 160.f;
    float midi_clock_hz = bpm * 24.f / 60.f; // 24 PPQN
    uint32_t timer_tick_rate = 1000000;     // 1 MHz
    uint32_t prescaler = ((tim_base_freq * 2) / timer_tick_rate) - 1;
    uint32_t arr = static_cast<uint32_t>(timer_tick_rate / midi_clock_hz) - 1;

    midi_clock_timer.Init(tim_cfg);
    midi_clock_timer.SetPrescaler(239);
    midi_clock_timer.SetPeriod(15624);
    midi_clock_timer.SetCallback(MidiClockCallback, nullptr);
    midi_clock_timer.Start();
}

void ZeroSDRAM()
{
    uint32_t *beg, *end;
    size_t    size_in_words = (1024 * 1024 * 64) / sizeof(uint32_t);
    beg                     = (uint32_t*)0xc0000000;
    end                     = (uint32_t*)(beg + size_in_words);
    std::fill(beg, end, 0);
}

bool no_sd_card = false;
void CheckSDCardMounted()
{
    DSTATUS res = disk_status(0);
    // lost the SD card, must reboot
    if(res != RES_OK)
    {
        no_sd_card = true;
        ui.NoSDCard();

        const uint32_t start_time = System::GetNow();
        while(System::GetNow() - start_time < 3000)
        {
            ui.NoSDCardAnimation(true);
            ui.DoEvents();
            System::Delay(1);
        }

        ui.NoSDCardAnimation(false);
    }
}

void SDCallback(void* data)
{
    const uint32_t now = System::GetNow();
    if (now - sd_checkt > 1000 && !no_sd_card && !booting)
    {
        sd_checkt = now;
        CheckSDCardMounted();
    }
    else if(no_sd_card)
        return;

    file_manager.ProcessRequests();

    // LOOPER: loop slot files (read at boot, then saved / copied / erased slots)
    loopFiles.Process();

    if(now - pret > 50)
    {
        pret = now;
        ui.WritePresets();
    }    
}

uint32_t uit, now, pre_startt;

#if !NO_BATT
uint32_t batt;
#endif

uint8_t preset = 0;
uint8_t bank = 0; 
uint8_t mode = 0;

/** LOOPER: load meter display. While the volume knob is held, the white keys show
 *  the longest audio block of the last second as a bar: one key per 1/15 of the
 *  500 µs budget; keys 1-9 green, 10-12 yellow, 13-15 red. Drawn after the page, so
 *  it sits on top of whatever the page drew this frame. */
static uint32_t shown_peak_us = 0;
static uint32_t peak_window_ms = 0;
static void DrawLoadMeter()
{
    if (now - peak_window_ms >= 1000) {
        peak_window_ms = now;
        shown_peak_us = loadPeakUs;
        loadPeakUs = 0;
    }
    if (!hw.button_sr.State(static_cast<int>(Hardware::SwId::ENC_6_SW)) || ui.InTestMode()) {
        return;
    }
    int lit = static_cast<int>((shown_peak_us * 15 + kBlockBudgetUs - 1) / kBlockBudgetUs);
    if (lit > 15) lit = 15;
    for (int i = 0; i < 15; i++) {
        const int led = led_map[static_cast<int>(looper_ui::kWhiteKeys[i])];
        if (i >= lit) {
            SetSmtLed(led, 0, 0, 0);
        }
        else if (i < 9) {
            SetSmtLedFloat(led, 0.f, 1.f, 0.f);
        }
        else if (i < 12) {
            SetSmtLedFloat(led, 1.f, .95f, .05f);
        }
        else {
            SetSmtLedFloat(led, 1.f, 0.f, 0.f);
        }
    }
    fill_led_data();
}

void MainLoop(void* data)
{
    if(booting)
    {
        hw.LowBatteryLockoutCheck();
        booting = false;
    }
    else if(!rainbow_done && !loading_screen)
    {
        ui.StopBootAnimation();
        ui.RainbowWave();
        rainbow_done = true;
    }

    midi.ProcessMidiOut(); // We want midi checks to happen every 10uS for more precise timing

    // volatile float avg_load = meter.GetAvgCpuLoad();
    // volatile float max_load = meter.GetMaxCpuLoad();
    now = daisy::System::GetNow();
    testThingy = now;

    if (now - uit > 1)
    {
        ui.DoEvents();
        DrawLoadMeter(); // LOOPER
        //ui.ProcessMidi();
        uit = now;
    }

    if (now - pre_startt > 1000) {
        if (!testLoad) {
            sManager.loadFileData();
            testLoad = true;
        }
    }

    if (!testSDLoaded) {
        if (sManager.checkLoaded()) {
            testSDLoaded = true;
            if (!sManager.isValidSample(15, 0)) {
                //sManager.fillDefaultSample(hw.seed.AudioSampleRate());
            }
            for (size_t i = 0; i < kNumEngines; ++i) {
                engines[i]->setSample(14);
            }
            loading_screen_time = System::GetNow();
            loopFiles.Begin(); // LOOPER: samples are in; read the loop slots back
        }
    }
    if (loading_screen_time) {
        if (System::GetNow() - loading_screen_time > 250) {
            loading_screen = false;
            loading_screen_time = 0;
        }
    }

    if (now - pre_startt > 5000)
    {
        ui.TestPresets();
        pre_startt = now;
    }

    // update now to actually be now
    now = daisy::System::GetNow();

    #if !NO_BATT

    if(ui.InRainbows())
    {
        batt = now;
    }
    else if(now - batt > 20)
    {
        hw.LowBatteryLockoutCheck();
        batt = now;
    }

    if(ui.InTestMode())
    {
        hw.MpReadAll();

        while (!hw.read_ready) {
            System::Delay(1);
        }
        ui.TestPowerCable(hw.mp_buff_[1] >> 5 & 1); //VIN_RDY

        // Normal NTC_MISSING, BATT_MISSING, NTC1_FAULT, and NTC2_FAULT
        ui.TestBMC(hw.mp_buff_[3] == 0); 
    }

    #endif

    System::DelayUs(10);
}

int main(void)
{
    hw.Init();
    // System::Delay(100);
    midi.Init(&cManager, &ui, &hw, &fx, &arpSeq, engines);

    hw.MpWrite(0x0c, 0B01010001); // set BATT_LOW to 3V, turn on 

    hw.MpReadAll();

    for(size_t i = 0; i < 10; i++)
    {
        hw.LowBatteryLockoutCheck();
        System::Delay(10);
    }

    /** SDMMC Init */
    System::Delay(100);
    SdmmcHandler::Config sd_cfg;
    sd_cfg.speed = SdmmcHandler::Speed::VERY_FAST;
    sd_cfg.width = SdmmcHandler::BusWidth::BITS_4;
    // sd_cfg.clock_powersave = true;
    sdmmc.Init(sd_cfg);
    System::Delay(100);
    fsi.Init(FatFSInterface::Config::MEDIA_SD);
    System::Delay(100);
    f_mount(&fsi.GetSDFileSystem(), fsi.GetSDPath(), 1);

    options.Init();
    tim_base_freq = System::GetPClk2Freq();

    reverb.Init(hw.seed.AudioSampleRate());
    fx.Init(&sManager, hw.seed.AudioSampleRate(), &delay, &reverb, options.monitor_position);
    delay.Init(granularBuffer, frozenBuffer, kBufferSize, &cManager, options.delay_mute);
    sManager.Init(sample_ram_start, &file_manager, hw.seed.AudioSampleRate());
    for (size_t i = 0; i < kNumEngines; ++i) {
        engines[i]->Init(&sManager, hw.seed.AudioSampleRate());
    }

    // delete the battery log if it exists
    char filename[32];
    sprintf(filename, ".batt_log.txt");
    f_unlink(filename);

    // macos makes a copy
    sprintf(filename, "._.batt_log.txt");
    f_unlink(filename);

    InitMidiClockTimer();
    cManager.Init(&midi_clock_timer, tim_base_freq);
    noteLooper.Init(engines, &hw, &cManager, &options);
    LedSetup();
    ui.Init(&fx, &cManager, &arpSeq, &sManager, &hw, &presets, options.pitch_shift_quantization, 
        engines, &stateSaver, &options);

    arpSeq.Init(engines, &cManager, &hw, &options);
    ui.SetLooper(&noteLooper);
    midi.SetLooper(&noteLooper);
    hw.setMidiCCOut(options.midi_cc_out);
    midi.setMidiOptions(options.midi_ch_in, options.midi_cc_in, options.transport_type,
                        options.midi_clock_out, options.midi_note_out);

    stateSaver.Init();

    hw.StartLowPriorityCallback(SDCallback, 1000);
    hw.StartAudio(AudioCallback);

    ZeroSDRAM();

    testLoad = false;
    testSDLoaded = false;

    // meter.Init(hw.seed.AudioSampleRate(), hw.seed.AudioBlockSize());
    
    osc.Init(hw.seed.AudioSampleRate());
    osc.SetAmp(.2f);

    now = daisy::System::GetNow();
    uit = now;
    pret = now;
    pre_startt = now;

    #if !NO_BATT
    batt = now;
    #endif

    // get any junk out of the SRs, takes .5s
    uint32_t vol_state = 0;
    uint32_t sleep_state = 0;

    for(int i = 0; i < 5000; i++)
    {
        hw.ProcessAllControls();
        vol_state += hw.button_sr.State(int(Hardware::SwId::ENC_6_SW));
        sleep_state += hw.button_sr.State(int(Hardware::SwId::KEY_26))
                        && hw.button_sr.State(int(Hardware::SwId::KEY_27))
                        && hw.button_sr.State(int(Hardware::SwId::KEY_28));

        System::DelayUs(100);
    }

    if(sleep_state > 4000)
        hw.MpWrite(0x08, 0B10111111); // SHIPPING MODE
    else if(vol_state > 4000)
        ui.TestMode();

    hw.usb_sw.Write(false);     // give USB control
    daisy::System::Delay(1); // Wait a sec
    hw.MpWrite(0x0a, 0B00100100); // AutoDPDM
    daisy::System::Delay(1); // Wait a sec
    hw.usb_sw.Write(true);     // take USB control

    while (1)
    {
        MainLoop(nullptr);
    }
}