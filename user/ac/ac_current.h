#ifndef AC_CURRENT_H
#define AC_CURRENT_H

#ifdef CURRENT_SENSE

#include <esp8266.h>

#define AC_CURRENT_SAMPLE_INTERVAL_MS		1000	// Sample 1x 50 Hz cycle (20 ms) every 1 second (2% duty cycle)
#define AC_CURRENT_WATCHDOG_MAX_COUNT		5		// 5 consecutive cycles below threshold to confirm fault (~5s)
#define AC_NOMINAL_VOLTAGE_V				230.0f
#define AC_CURRENT_WATCHDOG_MIN_WATT		0.4f	// Tuned for low-wattage load (~0.4 W reference)
#define AC_CURRENT_ZERO_THRESHOLD_A			(0.6f * (AC_CURRENT_WATCHDOG_MIN_WATT / AC_NOMINAL_VOLTAGE_V)) // ~0.00104 A (~0.24 W)
#define AC_CURRENT_RECOVERY_MIN_WATT		0.55f	// Must exceed ~0.55 W to clear a confirmed zero_current fault
#define AC_CURRENT_RECOVERY_THRESHOLD_A		(AC_CURRENT_RECOVERY_MIN_WATT / AC_NOMINAL_VOLTAGE_V) // ~0.00239 A (~0.55 W)

#define AC_BASELINE_CAL_SAMPLES				8		// Number of 50 Hz cycles averaged for baseline calibration
#define AC_BASELINE_DAY_SEC					86400U	// 24 hours in seconds
#define AC_BASELINE_MIN_INTERVAL_SEC		3600U	// Minimum 1 hour between periodic re-calibrations
#define AC_BASELINE_JITTER_MAX_SEC			82800U	// Up to +23 hours random spread -> 1h..24h interval

ICACHE_FLASH_ATTR float ac_current_read_rms(void);
ICACHE_FLASH_ATTR float ac_current_read_watt(void);
ICACHE_FLASH_ATTR void ac_current_init(void);
ICACHE_FLASH_ATTR void ac_current_destroy(void);

#endif /* CURRENT_SENSE */

#endif /* AC_CURRENT_H */