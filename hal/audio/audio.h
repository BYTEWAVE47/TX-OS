/*
 * TX/OS - hal/audio/audio.h
 * Tiny audio-device HAL.  Devices are either FM synthesizers or MIDI
 * outputs; there is no software mixer or streaming DMA layer in v1.
 */
#ifndef TXOS_HAL_AUDIO_H
#define TXOS_HAL_AUDIO_H

#include "types.h"

#define HAL_AUDIO_MAX_DEVICES 4u
#define HAL_AUDIO_NAME_MAX    24u

enum hal_audio_kind {
    HAL_AUDIO_FM_SYNTH = 1,
    HAL_AUDIO_MIDI_OUT = 2
};

typedef struct hal_audio_device {
    char     name[HAL_AUDIO_NAME_MAX];
    uint8_t  kind;
    bool     present;
    int      (*init)(void *ctx);
    void     (*silence)(void *ctx);
    bool     (*note_on)(void *ctx, uint8_t channel, uint8_t note,
                        uint8_t velocity);
    bool     (*note_off)(void *ctx, uint8_t channel, uint8_t note);
    bool     (*midi_write)(void *ctx, const uint8_t *data, uint32_t length);
    void    *ctx;
} hal_audio_device_t;

int  hal_audio_init(void);
int  hal_audio_register(hal_audio_device_t *device);
uint32_t hal_audio_count(void);
hal_audio_device_t *hal_audio_get(uint32_t index);
hal_audio_device_t *hal_audio_find(const char *name);
hal_audio_device_t *hal_audio_first(uint8_t kind);

void hal_audio_silence_all(void);
bool hal_audio_note_on(uint8_t channel, uint8_t note, uint8_t velocity);
bool hal_audio_note_off(uint8_t channel, uint8_t note);

#endif /* TXOS_HAL_AUDIO_H */
