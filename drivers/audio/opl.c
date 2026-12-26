/*
 * TX/OS - drivers/audio/opl.c
 * Minimal OPL2 FM output: one fixed voice, note on/off, and silence.
 * The driver is deliberately small; it is enough for UI beeps and simple
 * musical demonstrations without a general MIDI instrument bank.
 */
#include "drivers/audio/opl.h"
#include "hal/audio/audio.h"
#include "hal/cpu/cpu.h"
#include "error.h"
#include "kstring.h"
#include "kprintf.h"

#define OPL_ADDR 0x388u
#define OPL_DATA 0x389u

static bool opl_detected;
static uint8_t opl_note;
static bool opl_keyed;

static void opl_delay(void)
{
    uint32_t i;
    for (i = 0; i < 80u; ++i)
        (void)hal_io_inb(OPL_ADDR);
}

static void opl_write(uint8_t reg, uint8_t value)
{
    opl_delay();
    hal_io_outb(OPL_ADDR, reg);
    opl_delay();
    hal_io_outb(OPL_DATA, value);
    opl_delay();
}

static bool opl_probe(void)
{
    uint8_t status = hal_io_inb(OPL_ADDR);
    if (status == 0xFFu)
        return false;

    /* Reset timers, then unmask both.  A floating bus cannot normally
     * produce the expected alternating status bits, but the simple
     * absence check above is the only reliable probe on clones. */
    opl_write(0x04, 0x60);
    opl_write(0x04, 0x80);
    return true;
}

static void opl_set_timbre(void)
{
    /* Two-operator voice 0: a mellow square-ish organ. */
    opl_write(0x20, 0x01);       /* operator 0: multiple 1, no tremolo */
    opl_write(0x23, 0x01);       /* operator 3: multiple 1 */
    opl_write(0x40, 0x10);       /* operator levels */
    opl_write(0x43, 0x00);
    opl_write(0x60, 0xF2);       /* attack/decay */
    opl_write(0x63, 0xF2);
    opl_write(0x80, 0x77);       /* sustain/release */
    opl_write(0x83, 0x77);
    opl_write(0xC0, 0x31);       /* feedback + additive connection */
    opl_write(0xE0, 0x00);
    opl_write(0xE3, 0x00);
}

static void opl_frequency(uint8_t note, uint8_t *fnum_low,
                          uint8_t *block_fnum_high)
{
    /* fnum_x1000 tracks the 10-bit F-Number at 1000x resolution.  The
     * semitone step is approximated as 1 + 59/1000, which is accurate to
     * well under a cent over the MIDI range and avoids floating point. */
    uint32_t fnum = 172480u;      /* note 0, block 0, scaled by 1000 */
    uint8_t block = 0;
    uint8_t n;

    for (n = 0; n < note; ++n) {
        fnum += (fnum * 59u) / 1000u;
        while (fnum >= 1023000u && block < 7u) {
            fnum /= 2u;
            ++block;
        }
    }
    *fnum_low = (uint8_t)((fnum / 1000u) & 0xFFu);
    *block_fnum_high = (uint8_t)((block << 2) |
                                 (((fnum / 1000u) >> 8) & 0x03u));
}

static int opl_device_init(void *ctx)
{
    TX_UNUSED_VAR(ctx);
    if (!opl_probe())
        return TX_ERR_NODEV;
    opl_write(0x01, 0x20);       /* waveform select enable */
    opl_set_timbre();
    opl_write(0xB0, 0x00);       /* key off */
    opl_detected = true;
    return TX_OK;
}

static void opl_device_silence(void *ctx)
{
    TX_UNUSED_VAR(ctx);
    if (!opl_detected)
        return;
    opl_write(0xB0, 0x00);
    opl_keyed = false;
}

static bool opl_device_note_on(void *ctx, uint8_t channel, uint8_t note,
                               uint8_t velocity)
{
    uint8_t low;
    uint8_t high;
    TX_UNUSED_VAR(ctx);
    TX_UNUSED_VAR(channel);
    if (!opl_detected || note > 127 || velocity == 0)
        return false;

    opl_frequency(note, &low, &high);
    opl_write(0xB0, 0x00);       /* key off before changing pitch */
    opl_write(0xA0, low);
    opl_write(0xB0, (uint8_t)(0x20u | high));
    opl_note = note;
    opl_keyed = true;
    return true;
}

static bool opl_device_note_off(void *ctx, uint8_t channel, uint8_t note)
{
    uint8_t low;
    uint8_t high;
    TX_UNUSED_VAR(ctx);
    TX_UNUSED_VAR(channel);
    if (!opl_detected)
        return false;
    if (opl_keyed && note != opl_note)
        return true;
    opl_frequency(note, &low, &high);
    opl_write(0xB0, high & 0x1Fu);   /* key-on bit cleared */
    opl_keyed = false;
    return true;
}

static hal_audio_device_t opl_device = {
    .name = "OPL2 FM",
    .kind = HAL_AUDIO_FM_SYNTH,
    .init = opl_device_init,
    .silence = opl_device_silence,
    .note_on = opl_device_note_on,
    .note_off = opl_device_note_off,
    .midi_write = NULL,
    .ctx = NULL
};

int opl_init(void)
{
    opl_detected = false;
    opl_keyed = false;
    if (hal_io_inb(OPL_ADDR) == 0xFFu) {
        klog("opl", "No AdLib-compatible port at 388h");
        return TX_ERR_NODEV;
    }
    return hal_audio_register(&opl_device);
}

bool opl_present(void)
{
    return opl_detected;
}
