#ifndef AC_CURRENT_H
#define AC_CURRENT_H

#ifdef CURRENT_SENSE

#include <esp8266.h>

#define AC_CURRENT_SAMPLE_INTERVAL_MS	1000	// Sample 1x 50 Hz cycle (20 ms) every 1 second (2% duty cycle)
#define AC_CURRENT_WATCHDOG_MAX_COUNT	3		// 3 consecutive seconds below threshold triggers alarm (~3s)
#define AC_NOMINAL_VOLTAGE_V			230.0f
#define AC_CURRENT_WATCHDOG_MIN_WATT	2.0f	// Minimum expected load (2 W wax thermo-actuator)
#define AC_CURRENT_ZERO_THRESHOLD_A		(0.6f * (AC_CURRENT_WATCHDOG_MIN_WATT / AC_NOMINAL_VOLTAGE_V))	// ~0.0052 A

ICACHE_FLASH_ATTR float ac_current_read_rms(void);
ICACHE_FLASH_ATTR float ac_current_read_watt(void);
ICACHE_FLASH_ATTR void ac_current_init(void);
ICACHE_FLASH_ATTR void ac_current_destroy(void);

#endif /* CURRENT_SENSE */

#endif /* AC_CURRENT_H */
