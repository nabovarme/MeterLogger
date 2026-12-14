#ifndef AC_CURRENT_H
#define AC_CURRENT_H

#ifdef CURRENT_SENSE

#include <esp8266.h>

#define AC_CURRENT_SAMPLE_INTERVAL_MS	1000	// Sample 1x 50 Hz cycle (20 ms) every 1 second (2% duty cycle)
#define AC_CURRENT_WATCHDOG_MAX_COUNT	3		// 3 consecutive seconds below threshold triggers alarm (~3s)
#define AC_CURRENT_ZERO_THRESHOLD_A		0.0055f	// Separates ~2.5 mA 50 Hz noise floor from 2 W actuator (~8.7 mA @ 230 V)
#define AC_NOMINAL_VOLTAGE_V			230.0f

ICACHE_FLASH_ATTR float ac_current_read_rms(void);
ICACHE_FLASH_ATTR float ac_current_read_watt(void);
ICACHE_FLASH_ATTR void ac_current_init(void);
ICACHE_FLASH_ATTR void ac_current_destroy(void);

#endif /* CURRENT_SENSE */

#endif /* AC_CURRENT_H */
