/*
 * TX/OS - drivers/audio/mpu401.c
 * Polled MPU-401 UART-mode MIDI transmitter.  No synth or input support;
 * this is the traditional external-MIDI path for a DOS-era machine.
 */
#include "drivers/audio/mpu401.h"
#include "hal/audio/audio.h"
#include "hal/cpu/cpu.h"
#include "error.h"
#include "kprintf.h"

#define MPU401_DATA    0x330u
#define MPU401_STATUS  0x331u
#define MPU401_COMMAND 0x331u
#define MPU401_BASE2   0x320u
#define MPU401_STATUS2 0x321u

static bool mpu_detected;
static uint16_t mpu_base;

static bool mpu_wait_write(uint16_t base)
{
    uint32_t spins;
    uint8_t status;
    for (spins = 0; spins < 100000u; ++spins) {
        status = hal_io_inb(base + 1u);
        if (status == 0xFFu)
            return false;
        if ((status & 0x40u) == 0)       /* output data register empty */
            return true;
    }
    return false;
}

static bool mpu_wait_read(uint16_t base, uint8_t *data)
{
    uint32_t spins;
    for (spins = 0; spins < 100000u; ++spins) {
        uint8_t status = hal_io_inb(base + 1u);
        if (status == 0xFFu)
            return false;
        if (status & 0x80u) {            /* data available */
            *data = hal_io_inb(base);
            return true;
        }
    }
    return false;
}

static bool mpu_send_byte(uint16_t base, uint8_t byte)
{
    if (!mpu_wait_write(base))
        return false;
    hal_io_outb(base, byte);
    return true;
}

static bool mpu_probe(uint16_t base)
{
    uint8_t reply;

    if (hal_io_inb(base + 1u) == 0xFFu)
        return false;
    hal_io_outb(base + 1u, 0xFFu);       /* reset */
    if (!mpu_wait_read(base, &reply) || reply != 0xFEu)
        return false;
    hal_io_outb(base + 1u, 0x3Fu);       /* UART mode */
    if (!mpu_wait_read(base, &reply) || reply != 0xFEu)
        return false;
    return true;
}

static int mpu_device_init(void *ctx)
{
    TX_UNUSED_VAR(ctx);
    if (!mpu_detected)
        return TX_ERR_NODEV;
    return TX_OK;
}

static void mpu_device_silence(void *ctx)
{
    TX_UNUSED_VAR(ctx);
    if (!mpu_detected)
        return;
    /* All notes off on all 16 MIDI channels, plus sustain off. */
    {
        uint8_t channel;
        for (channel = 0; channel < 16u; ++channel) {
            (void)mpu_send_byte(mpu_base, (uint8_t)(0xB0u | channel));
            (void)mpu_send_byte(mpu_base, 0x7Bu);
            (void)mpu_send_byte(mpu_base, 0x00);
            (void)mpu_send_byte(mpu_base, 0x40u);
            (void)mpu_send_byte(mpu_base, 0x00);
        }
    }
}

static bool mpu_device_note_on(void *ctx, uint8_t channel, uint8_t note,
                               uint8_t velocity)
{
    TX_UNUSED_VAR(ctx);
    if (!mpu_detected || channel > 15u || note > 127u)
        return false;
    return mpu_send_byte(mpu_base, (uint8_t)(0x90u | channel)) &&
           mpu_send_byte(mpu_base, note) &&
           mpu_send_byte(mpu_base, velocity);
}

static bool mpu_device_note_off(void *ctx, uint8_t channel, uint8_t note)
{
    TX_UNUSED_VAR(ctx);
    if (!mpu_detected || channel > 15u || note > 127u)
        return false;
    return mpu_send_byte(mpu_base, (uint8_t)(0x80u | channel)) &&
           mpu_send_byte(mpu_base, note) &&
           mpu_send_byte(mpu_base, 0x40u);
}

/* Raw MIDI is not exposed by the audio HAL struct in v1; this helper is
 * retained for a future MIDI-file player. */
bool mpu401_write(const uint8_t *data, uint32_t length)
{
    uint32_t i;
    if (!mpu_detected || !data)
        return false;
    for (i = 0; i < length; ++i) {
        if (!mpu_send_byte(mpu_base, data[i]))
            return false;
    }
    return true;
}

static hal_audio_device_t mpu_device = {
    .name = "MPU-401 MIDI",
    .kind = HAL_AUDIO_MIDI_OUT,
    .init = mpu_device_init,
    .silence = mpu_device_silence,
    .note_on = mpu_device_note_on,
    .note_off = mpu_device_note_off,
    .midi_write = NULL,
    .ctx = NULL
};

int mpu401_init(void)
{
    uint16_t bases[2] = { MPU401_DATA, MPU401_BASE2 };
    uint32_t i;

    mpu_detected = false;
    mpu_base = 0;
    for (i = 0; i < 2; ++i) {
        if (mpu_probe(bases[i])) {
            mpu_base = bases[i];
            mpu_detected = true;
            break;
        }
    }
    if (!mpu_detected) {
        klog("mpu", "No MPU-401 at 330h or 320h");
        return TX_ERR_NODEV;
    }
    return hal_audio_register(&mpu_device);
}

bool mpu401_present(void)
{
    return mpu_detected;
}
