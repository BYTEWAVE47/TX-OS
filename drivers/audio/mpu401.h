/*
 * TX/OS - drivers/audio/mpu401.h
 * Roland MPU-401 / UART-mode MIDI output.
 */
#ifndef TXOS_DRIVERS_AUDIO_MPU401_H
#define TXOS_DRIVERS_AUDIO_MPU401_H

#include "types.h"

int  mpu401_init(void);
bool mpu401_present(void);

#endif /* TXOS_DRIVERS_AUDIO_MPU401_H */
