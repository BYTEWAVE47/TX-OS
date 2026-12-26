/*
 * TX/OS - drivers/audio/opl.h
 * AdLib/OPL2-compatible FM synthesizer.
 */
#ifndef TXOS_DRIVERS_AUDIO_OPL_H
#define TXOS_DRIVERS_AUDIO_OPL_H

#include "types.h"

int  opl_init(void);
bool opl_present(void);

#endif /* TXOS_DRIVERS_AUDIO_OPL_H */
