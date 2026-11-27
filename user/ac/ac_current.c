#ifdef CURRENT_SENSE

#include <esp8266.h>
#include <math.h>
#include "ac/ac_current.h"
#include "config.h"
#include "mqtt.h"
#include "mqtt_rpc.h"
#include "user_main.h"

// ACS722LLCTR-05AB-T: 264 mV/A * (10k / (22k + 10k)) = 82.5 mV/A
// ESP8266 ADC: 1000 mV / 1024 counts = 0.9765625 mV/count
// Counts per Amp = 82.5 / 0.9765625 = 84.48 counts/A
#define ADC_COUNTS_PER_AMP		84.48f
#define ADC_SAMPLES_PER_CYCLE	40		// 40 samples * 500 us = 20 ms (1 full 50 Hz cycle)
#define ADC_RMS_AVERAGES		20		// Average 20 single-cycle RMS measurements over 2 seconds

extern bool ota_in_progress;

static os_timer_t ac_current_timer;
static float rms_sum_a = 0.0f;
static uint32_t sample_cycle_count = 0;
static float last_rms_a = 0.0f;
static bool has_valid_rms = false;

static uint32_t watchdog_tick_count = 0;
static uint32_t zero_current_count = 0;
static bool zero_current_fault_reported = false;

ICACHE_FLASH_ATTR
static float measure_single_cycle_rms(void) {
	uint16_t samples[ADC_SAMPLES_PER_CYCLE];
	uint32_t sum = 0;
	float mean;
	float sum_sq = 0.0f;
	float diff;
	float rms_counts;
	int i;

	// Sample 1 full 50 Hz cycle (20 ms)
	for (i = 0; i < ADC_SAMPLES_PER_CYCLE; i++) {
		samples[i] = system_adc_read();
		sum += samples[i];
		os_delay_us(500);
	}

	// Dynamic DC midpoint eliminates offset drift from 1.65V reference / resistor tolerances
	mean = (float)sum / (float)ADC_SAMPLES_PER_CYCLE;

	for (i = 0; i < ADC_SAMPLES_PER_CYCLE; i++) {
		diff = (float)samples[i] - mean;
		sum_sq += diff * diff;
	}

	rms_counts = sqrtf(sum_sq / (float)ADC_SAMPLES_PER_CYCLE);
	return rms_counts / ADC_COUNTS_PER_AMP;
}

ICACHE_FLASH_ATTR
float ac_current_read_rms(void) {
	// Return cached 20-cycle averaged RMS if available
	if (has_valid_rms) {
		return last_rms_a;
	}

	// Fallback single 20 ms cycle before first 2s window completes
	return measure_single_cycle_rms();
}

ICACHE_FLASH_ATTR
static void ac_current_timer_func(void *arg) {
	if (ota_in_progress) {
		return;
	}

	// Compute RMS per 20 ms cycle immediately so phase drift between ticks cannot cancel signal
	rms_sum_a += measure_single_cycle_rms();
	sample_cycle_count++;

	if (sample_cycle_count >= ADC_RMS_AVERAGES) {
		last_rms_a = rms_sum_a / (float)sample_cycle_count;
		has_valid_rms = true;
		rms_sum_a = 0.0f;
		sample_cycle_count = 0;
	}

	// Evaluate watchdog every 2 seconds (20 * 100 ms)
	watchdog_tick_count++;
	if (watchdog_tick_count < AC_CURRENT_WATCHDOG_TICKS) {
		return;
	}
	watchdog_tick_count = 0;

	// Only monitor when thermo output is commanded open
	if (!sys_cfg.ac_thermo_state) {
		zero_current_count = 0;
		zero_current_fault_reported = false;
		return;
	}

	if (!has_valid_rms) {
		return;
	}

	if (last_rms_a < AC_CURRENT_ZERO_THRESHOLD_A) {
		zero_current_count++;

		if (zero_current_count >= AC_CURRENT_WATCHDOG_MAX_COUNT && !zero_current_fault_reported) {
			zero_current_fault_reported = true;
#ifdef DEBUG
			os_printf("WATCHDOG ALERT: Triac open but current is 0 A (%.3f A)!\n", last_rms_a);
#endif
			if (mqtt_client.pCon != NULL) {
				mqtt_rpc_current_watchdog(&mqtt_client, last_rms_a);
			}
		}
	}
	else {
		zero_current_count = 0;
		zero_current_fault_reported = false;
	}
}

ICACHE_FLASH_ATTR
void ac_current_init(void) {
	rms_sum_a = 0.0f;
	sample_cycle_count = 0;
	last_rms_a = 0.0f;
	has_valid_rms = false;
	watchdog_tick_count = 0;
	zero_current_count = 0;
	zero_current_fault_reported = false;

	os_timer_disarm(&ac_current_timer);
	os_timer_setfn(&ac_current_timer, (os_timer_func_t *)ac_current_timer_func, NULL);
	os_timer_arm(&ac_current_timer, AC_CURRENT_SAMPLE_INTERVAL_MS, 1);
}

ICACHE_FLASH_ATTR
void ac_current_destroy(void) {
	os_timer_disarm(&ac_current_timer);
}

#endif /* CURRENT_SENSE */
