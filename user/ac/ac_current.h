#ifndef AC_CURRENT_H
#define AC_CURRENT_H

#ifdef CURRENT_SENSE

#include <esp8266.h>

#define AC_CURRENT_SAMPLE_INTERVAL_MS	1000	// Sample 1x 50 Hz cycle (20 ms) every 1 second (2% duty cycle)
#define AC_CURRENT_WATCHDOG_MAX_COUNT	3		// 3 consecutive seconds below threshold triggers alarm (~3s)
#define AC_CURRENT_ZERO_THRESHOLD_A		0.0065f	// Separates 0 W ADC noise (~5.8 mA) from 1 W (~7.3 mA) and 2 W (~10.5 mA)

ICACHE_FLASH_ATTR float ac_current_read_rms(void);
ICACHE_FLASH_ATTR void ac_current_init(void);
ICACHE_FLASH_ATTR void ac_current_destroy(void);

#endif /* CURRENT_SENSE */

#endif /* AC_CURRENT_H */
