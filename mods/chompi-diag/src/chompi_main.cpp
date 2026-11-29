/** CHOMPI hardware diagnostic.
 *
 *  Built like the looper mod (BOOT_SRAM, loaded from the card by the bootloader).
 *  Put the .bin on the card as the only .bin, connect the Daisy Seed's micro-USB to
 *  a computer, open a serial terminal on the port that appears (any baud rate), and
 *  power the CHOMPI from its USB-C. Prints a report once a second.
 *
 *  Reads only: it never writes to the card or to the charger chip.
 */
#include "hardware.h"
#include "temp_led_stuff.h"
#include "fatfs.h"

using namespace daisy;
using namespace chompi;

Hardware       hw;
SdmmcHandler   sdmmc;
FatFSInterface fsi;

static const char *kSwName[40] = {
    "ENC1sw", "ENC2sw", "ENC3sw", "ENC4sw", "NC6", "CHOMPI", "TOGGLE", "K16",
    "K2",     "K3",     "K4",     "K5",     "K17", "K18",    "K19",    "K1",
    "K6",     "K7",     "K8",     "K9",     "K10", "K20",    "K21",    "K22",
    "K11",    "K12",    "K13",    "K14",    "K15", "K23",    "K24",    "K25",
    "ENC6sw", "PLAY",   "LOOP",   "NC1",    "NC2", "NC3",    "NC4",    "NC5"};

/** Read the MP2722's registers 0x00-0x1F. Same addressing as the stock firmware. */
static bool ReadCharger(uint8_t *regs, size_t n)
{
    uint8_t start = 0x00;
    if(hw.i2c.TransmitBlocking(0x3F, &start, 1, 100) != I2CHandle::Result::OK)
        return false;
    return hw.i2c.ReceiveBlocking(0x3F | 0B10000000, regs, n, 100) == I2CHandle::Result::OK;
}

static void ListDir(const char *path, int max_files)
{
    DIR     dir;
    FILINFO fno;
    if(f_opendir(&dir, path) != FR_OK)
    {
        hw.seed.PrintLine("  %s: can't open", path);
        return;
    }
    int n = 0;
    while(f_readdir(&dir, &fno) == FR_OK && fno.fname[0] != 0)
    {
        if(n < max_files)
            hw.seed.PrintLine("  %s/%s  %lu bytes%s", path, fno.fname, (unsigned long)fno.fsize,
                              (fno.fattrib & AM_DIR) ? "  [dir]" : "");
        n++;
    }
    if(n > max_files)
        hw.seed.PrintLine("  ... %d more", n - max_files);
    f_closedir(&dir);
}

int main(void)
{
    hw.Init();
    hw.seed.StartLog(false); // serial over the Seed's micro-USB; false = don't wait for a terminal
    LedSetup();

    // give the terminal a moment to attach after enumeration
    for(int i = 0; i < 30; i++)
    {
        hw.seed.PrintLine("CHOMPI diagnostic starting in %d...", 30 - i);
        System::Delay(100);
    }
    hw.seed.PrintLine("==== CHOMPI hardware diagnostic ====");

    // ---- SD card ----
    SdmmcHandler::Config sd_cfg;
    sd_cfg.speed = SdmmcHandler::Speed::VERY_FAST;
    sd_cfg.width = SdmmcHandler::BusWidth::BITS_4;
    sdmmc.Init(sd_cfg);
    fsi.Init(FatFSInterface::Config::MEDIA_SD);
    const FRESULT mount = f_mount(&fsi.GetSDFileSystem(), fsi.GetSDPath(), 1);
    hw.seed.PrintLine("SD card: mount %s (FRESULT %d)", mount == FR_OK ? "OK" : "FAILED", (int)mount);
    if(mount == FR_OK)
    {
        ListDir("", 20);
        ListDir("Chromatic", 20);
        ListDir("Slice", 20);
        ListDir("Buffer", 5);
    }

    int32_t  enc_total[6] = {0, 0, 0, 0, 0, 0};
    uint32_t last_report  = 0;
    int      chase        = 0;

    while(1)
    {
        hw.ProcessAllControls();
        for(int i = 0; i < 6; i++)
            enc_total[i] += hw.enc[i].Increment();

        const uint32_t now = System::GetNow();
        if(now - last_report >= 1000)
        {
            last_report = now;
            hw.seed.PrintLine("");
            hw.seed.PrintLine("---- t = %lu s ----", (unsigned long)(now / 1000));

            // ---- charger ----
            uint8_t regs[32];
            if(ReadCharger(regs, sizeof(regs)))
            {
                char line[128];
                int  p = 0;
                for(int i = 0; i < 16; i++)
                    p += sprintf(line + p, "%02X ", regs[i]);
                hw.seed.PrintLine("MP2722 regs 00-0F: %s", line);
                p = 0;
                for(int i = 16; i < 32; i++)
                    p += sprintf(line + p, "%02X ", regs[i]);
                hw.seed.PrintLine("MP2722 regs 10-1F: %s", line);

                // the bits the stock firmware decides from (status block at 0x11)
                const uint8_t *s        = &regs[0x11];
                const bool     iindpm   = s[0] & 1;
                const bool     vin_gd   = (s[1] >> 6) & 1;
                const bool     vin_rdy  = (s[1] >> 5) & 1;
                const bool     legacy   = (s[1] >> 4) & 1;
                const uint8_t  chg_stat = (s[2] >> 5) & 7;
                const uint8_t  faults   = s[3];
                const bool     batt_low = (s[5] >> 4) & 1;
                hw.seed.PrintLine("charger: input good=%d  input ready=%d  legacy/weak cable=%d  "
                                  "input current limited=%d",
                                  vin_gd, vin_rdy, legacy, iindpm);
                hw.seed.PrintLine("charger: charge state=%d%d%d (101 = done)  faults=0x%02X (0 = none)  "
                                  "battery low=%d",
                                  (chg_stat >> 2) & 1, (chg_stat >> 1) & 1, chg_stat & 1, faults,
                                  batt_low);
                if(batt_low && (legacy || iindpm))
                    hw.seed.PrintLine("=> stock firmware would SLEEP here (battery low + weak input)");
                else if(batt_low && !vin_gd)
                    hw.seed.PrintLine("=> stock firmware would go to SHIPPING MODE (battery low, unplugged)");
                else
                    hw.seed.PrintLine("=> stock firmware would boot normally as far as power goes");
            }
            else
            {
                hw.seed.PrintLine("MP2722: no I2C response (charger unpowered, or I2C fault)");
            }

            // ---- switches and encoders ----
            char sw[200];
            int  p = 0;
            for(int i = 0; i < 40; i++)
                if(hw.button_sr.State(i))
                    p += sprintf(sw + p, "%s ", kSwName[i]);
            hw.seed.PrintLine("switches down: %s", p ? sw : "(none)");
            hw.seed.PrintLine("mode switch: %s   encoders: %ld %ld %ld %ld %ld %ld   line-in jack: %d",
                              hw.GetToggleState() ? "down (shift)" : "up (record)", (long)enc_total[0],
                              (long)enc_total[1], (long)enc_total[2], (long)enc_total[3],
                              (long)enc_total[4], (long)enc_total[5], hw.jack_detect.Read() ? 1 : 0);

            // ---- LED chase: one key LED and one knob LED, moving every second ----
            hw.LedsOff();
            SetSmtLedFloat(chase % kNumSmtLeds, 1.f, 1.f, 1.f);
            SetPthLedFloat(chase % kNumPthLeds, 1.f, 1.f, 1.f);
            fill_led_data();
            hw.seed.PrintLine("LEDs: key LED %d and knob LED %d should be white", chase % kNumSmtLeds,
                              chase % kNumPthLeds);
            chase++;
        }
        System::DelayUs(500);
    }
}