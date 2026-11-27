#ifndef AC_CURRENT_H_
#define AC_CURRENT_H_

#ifdef CURRENT_SENSE

#include <esp8266.h>

// Zero-current threshold in Amps (accounts for ADC noise floor ~1-2 counts)
#define AC_CURRENT_ZERO_THRESHOLD_A		0.08f
// Timer polling interval in ms
#define AC_CURRENT_WATCHDOG_INTERVAL_MS	2000
// Consecutive zero-current checks with open triac before triggering alert (5 * 2000 ms = 10 s)
#define AC_CURRENT_WATCHDOG_MAX_COUNT	5

ICACHE_FLASH_ATTR void ac_current_init(void);
ICACHE_FLASH_ATTR void ac_current_destroy(void);
ICACHE_FLASH_ATTR float ac_current_read_rms(void);
ICACHE_FLASH_ATTR bool ac_current_is_any_triac_open(void);

#endif /* CURRENT_SENSE */

#endif /* AC_CURRENT_H_ */
