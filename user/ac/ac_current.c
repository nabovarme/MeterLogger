#ifdef CURRENT_SENSE

#include <esp8266.h>
#include <math.h>
#include "ac/ac_current.h"
#include "config.h"
#include "mqtt.h"
#include "mqtt_rpc.h"
#include "user_main.h"

// ACS725LLCTR-20AB-T: 66 mV/A * (10k / (22k + 10k)) = 20.625 mV/A
// ESP8266 ADC: 1000 mV / 1024 counts = 0.9765625 mV/count
// Counts per Amp = 20.625 / 0.9765625 = 21.12 counts/A
#define ADC_COUNTS_PER_AMP	21.12f
#define ADC_SAMPLE_COUNT	80		// ~40 ms at ~500 us/sample (2 full 50 Hz cycles)

extern bool ota_in_progress;

static os_timer_t ac_current_watchdog_timer;
static uint32_t zero_current_count = 0;
static bool zero_current_fault_reported = false;

ICACHE_FLASH_ATTR
float ac_current_read_rms(void) {
	uint16_t samples[ADC_SAMPLE_COUNT];
	uint32_t sum = 0;
	float mean;
	float sum_sq = 0.0f;
	float diff;
	float rms_counts;
	int i;

	// Sample over ~40 ms (2 full 50 Hz mains cycles)
	for (i = 0; i < ADC_SAMPLE_COUNT; i++) {
		samples[i] = system_adc_read();
		sum += samples[i];
		os_delay_us(500);
	}

	// Dynamic DC midpoint eliminates offset drift from 1.65V reference / resistor tolerances
	mean = (float)sum / (float)ADC_SAMPLE_COUNT;

	for (i = 0; i < ADC_SAMPLE_COUNT; i++) {
		diff = (float)samples[i] - mean;
		sum_sq += diff * diff;
	}

	rms_counts = sqrtf(sum_sq / (float)ADC_SAMPLE_COUNT);
	return rms_counts / ADC_COUNTS_PER_AMP;
}

ICACHE_FLASH_ATTR
static void ac_current_watchdog_timer_func(void *arg) {
	float current_a;

	if (ota_in_progress) {
		return;
	}

	// Only monitor when thermo output is commanded open
	if (!sys_cfg.ac_thermo_state) {
		zero_current_count = 0;
		zero_current_fault_reported = false;
		return;
	}

	current_a = ac_current_read_rms();

	if (current_a < AC_CURRENT_ZERO_THRESHOLD_A) {
		zero_current_count++;

		if (zero_current_count >= AC_CURRENT_WATCHDOG_MAX_COUNT && !zero_current_fault_reported) {
			zero_current_fault_reported = true;
#ifdef DEBUG
			os_printf("WATCHDOG ALERT: Triac open but current is 0 A (%.3f A)!\n", current_a);
#endif
			if (mqtt_client.pCon != NULL) {
				mqtt_rpc_current_watchdog(&mqtt_client, current_a);
			}
		}
	}
	else {
		// Current is flowing normally; reset counter and fault latch
		zero_current_count = 0;
		zero_current_fault_reported = false;
	}
}

ICACHE_FLASH_ATTR
void ac_current_init(void) {
	zero_current_count = 0;
	zero_current_fault_reported = false;

	os_timer_disarm(&ac_current_watchdog_timer);
	os_timer_setfn(&ac_current_watchdog_timer, (os_timer_func_t *)ac_current_watchdog_timer_func, NULL);
	os_timer_arm(&ac_current_watchdog_timer, AC_CURRENT_WATCHDOG_INTERVAL_MS, 1);
}

ICACHE_FLASH_ATTR
void ac_current_destroy(void) {
	os_timer_disarm(&ac_current_watchdog_timer);
}

#endif /* CURRENT_SENSE */
