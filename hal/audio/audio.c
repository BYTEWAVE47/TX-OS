/*
 * TX/OS - hal/audio/audio.c
 * Audio-device registry.  Notes are sent to the first FM device (or, if no
 * FM hardware exists, to the first MIDI output).
 */
#include "hal/audio/audio.h"
#include "kstring.h"
#include "kprintf.h"
#include "error.h"

static hal_audio_device_t *devices[HAL_AUDIO_MAX_DEVICES];
static uint32_t device_count;

int hal_audio_register(hal_audio_device_t *device)
{
    uint32_t i;
    if (!device)
        return TX_ERR_INVAL;
    if (device_count >= HAL_AUDIO_MAX_DEVICES)
        return TX_ERR_FULL;
    for (i = 0; i < device_count; ++i) {
        if (kstricmp(devices[i]->name, device->name) == 0)
            return TX_ERR_EXIST;
    }
    devices[device_count++] = device;
    return TX_OK;
}

int hal_audio_init(void)
{
    uint32_t i;
    uint32_t ready = 0;
    for (i = 0; i < device_count; ++i) {
        hal_audio_device_t *d = devices[i];
        d->present = d->init ? (d->init(d->ctx) == TX_OK) : true;
        if (d->present) {
            ++ready;
            klog("audio", "%s ready", d->name);
        }
    }
    return ready ? TX_OK : TX_ERR_NODEV;
}

uint32_t hal_audio_count(void) { return device_count; }

hal_audio_device_t *hal_audio_get(uint32_t index)
{
    return index < device_count ? devices[index] : NULL;
}

hal_audio_device_t *hal_audio_find(const char *name)
{
    uint32_t i;
    if (!name)
        return NULL;
    for (i = 0; i < device_count; ++i) {
        if (kstricmp(devices[i]->name, name) == 0)
            return devices[i];
    }
    return NULL;
}

hal_audio_device_t *hal_audio_first(uint8_t kind)
{
    uint32_t i;
    for (i = 0; i < device_count; ++i) {
        if (devices[i]->present && devices[i]->kind == kind)
            return devices[i];
    }
    return NULL;
}

void hal_audio_silence_all(void)
{
    uint32_t i;
    for (i = 0; i < device_count; ++i) {
        if (devices[i]->present && devices[i]->silence)
            devices[i]->silence(devices[i]->ctx);
    }
}

bool hal_audio_note_on(uint8_t channel, uint8_t note, uint8_t velocity)
{
    hal_audio_device_t *d = hal_audio_first(HAL_AUDIO_FM_SYNTH);
    if (!d)
        d = hal_audio_first(HAL_AUDIO_MIDI_OUT);
    if (!d || !d->note_on)
        return false;
    return d->note_on(d->ctx, channel, note, velocity);
}

bool hal_audio_note_off(uint8_t channel, uint8_t note)
{
    hal_audio_device_t *d = hal_audio_first(HAL_AUDIO_FM_SYNTH);
    if (!d)
        d = hal_audio_first(HAL_AUDIO_MIDI_OUT);
    if (!d || !d->note_off)
        return false;
    return d->note_off(d->ctx, channel, note);
}
