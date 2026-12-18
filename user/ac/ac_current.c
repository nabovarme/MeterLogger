#ifdef CURRENT_SENSE

#include <esp8266.h>
#include <math.h>
#include <string.h>
#include "ac/ac_current.h"
#include "ac/ac_out.h"
#include "config.h"
#include "mqtt.h"
#include "mqtt_rpc.h"
#include "user_main.h"
#include "utils.h"

// ACS722LLCTR-05AB-T: 264 mV/A * (10k / (22k + 10k)) = 82.5 mV/A
// ESP8266 ADC: 1000 mV / 1024 counts = 0.9765625 mV/count
// Counts per Amp = 82.5 / 0.9765625 = 84.48 counts/A
#define ADC_COUNTS_PER_AMP		84.48f
#define ADC_SAMPLES_PER_CYCLE	40		// 40 points across 1 full 50 Hz cycle (20 ms)
#define ADC_OVERSAMPLES			8		// Burst-average 8 ADC reads per point to suppress RF/ADC noise
#define ADC_RMS_WINDOW_SIZE		20		// Sliding window of 20 single-cycle RMS measurements

#define MAINS_FREQ_HZ			50.0f
#define TWO_PI					6.28318530718f
#define SQRT2					1.41421356237f

#define AC_MQTT_DISPATCH_DELAY_MS	10
#define AC_MQTT_RETRY_DELAY_MS		500
#define AC_WATCHDOG_GRACE_SEC		10

typedef enum {
	AC_WATCHDOG_EVT_NONE = 0,
	AC_WATCHDOG_EVT_FAULT,
	AC_WATCHDOG_EVT_RECOVERED
} ac_watchdog_event_t;

typedef enum {
	AC_CAL_IDLE = 0,
	AC_CAL_RUNNING
} ac_cal_state_t;

#ifdef THERMO_NO
#define AC_THERMO_ENERGIZED		(!sys_cfg.ac_thermo_state)
#else
#define AC_THERMO_ENERGIZED		(sys_cfg.ac_thermo_state)
#endif

bool ac_cal_in_progress = false;

extern bool ota_in_progress;

static os_timer_t ac_current_timer;
static os_timer_t ac_current_mqtt_timer;

static float rms_window[ADC_RMS_WINDOW_SIZE];
static float rms_window_sum = 0.0f;
static uint32_t rms_window_idx = 0;
static uint32_t rms_window_count = 0;

static float baseline_current_a = 0.0f;
static bool pending_baseline_report = false;
static uint32_t seconds_since_cal = 0;
static uint32_t next_recal_interval_sec = AC_BASELINE_DAY_SEC;

static ac_cal_state_t cal_state = AC_CAL_IDLE;
static float cal_acc = 0.0f;
static uint32_t cal_sample_count = 0;
static bool cal_queue_mqtt_report = false;

static uint32_t zero_current_count = 0;
static bool zero_current_fault_reported = false;
static uint32_t watchdog_grace_sec = AC_WATCHDOG_GRACE_SEC;
static bool boot_watchdog_report_pending = false;

static ac_watchdog_event_t pending_watchdog_event = AC_WATCHDOG_EVT_NONE;
static float pending_watchdog_current_a = 0.0f;

ICACHE_FLASH_ATTR
static uint32_t pick_random_daily_interval_sec(void) {
	uint32_t rnd = 0;
	os_get_random((unsigned char *)&rnd, sizeof(rnd));
	return AC_BASELINE_MIN_INTERVAL_SEC + (rnd % (AC_BASELINE_JITTER_MAX_SEC + 1U));
}

ICACHE_FLASH_ATTR
static float measure_single_cycle_rms(void) {
	float samples[ADC_SAMPLES_PER_CYCLE];
	uint32_t timestamps_us[ADC_SAMPLES_PER_CYCLE];
	float sum = 0.0f;
	float mean;
	float real_sum = 0.0f;
	float imag_sum = 0.0f;
	float t_sec;
	float theta;
	float val;
	float mag_peak_counts;
	float rms_counts;
	uint32_t t0_us;
	uint32_t burst_sum;
	int i, j;

	t0_us = system_get_time();

	// Sample 1 full 50 Hz cycle (20 ms) with 8x burst oversampling and exact timestamps
	for (i = 0; i < ADC_SAMPLES_PER_CYCLE; i++) {
		timestamps_us[i] = system_get_time() - t0_us;
		burst_sum = 0;
		for (j = 0; j < ADC_OVERSAMPLES; j++) {
			burst_sum += system_adc_read();
		}
		samples[i] = (float)burst_sum / (float)ADC_OVERSAMPLES;
		sum += samples[i];
		os_delay_us(390);
	}

	// Remove DC offset (~512 counts) before 50 Hz correlation
	mean = sum / (float)ADC_SAMPLES_PER_CYCLE;

	// Single-bin 50 Hz DFT (Goertzel / quadrature correlation) rejects wideband RF/ADC noise
	for (i = 0; i < ADC_SAMPLES_PER_CYCLE; i++) {
		t_sec = (float)timestamps_us[i] * 1e-6f;
		theta = TWO_PI * MAINS_FREQ_HZ * t_sec;
		val = samples[i] - mean;
		real_sum += val * cosf(theta);
		imag_sum += val * sinf(theta);
	}

	// Peak amplitude of the 50 Hz fundamental = (2 / N) * sqrt(Re^2 + Im^2)
	mag_peak_counts = (2.0f / (float)ADC_SAMPLES_PER_CYCLE) * sqrtf(real_sum * real_sum + imag_sum * imag_sum);
	rms_counts = mag_peak_counts / SQRT2;

	return rms_counts / ADC_COUNTS_PER_AMP;
}

ICACHE_FLASH_ATTR
static float apply_baseline_compensation(float raw_current_a) {
	float net_a = raw_current_a - baseline_current_a;
	return (net_a > 0.0f) ? net_a : 0.0f;
}

ICACHE_FLASH_ATTR
static float read_compensated_cycle_rms(void) {
	return apply_baseline_compensation(measure_single_cycle_rms());
}

ICACHE_FLASH_ATTR
static float calc_window_median_a(void) {
	float buf[ADC_RMS_WINDOW_SIZE];
	uint32_t n = rms_window_count;
	uint32_t i, j;

	if (n == 0) {
		return 0.0f;
	}

	for (i = 0; i < n; i++) {
		buf[i] = rms_window[i];
	}

	for (i = 1; i < n; i++) {
		float key = buf[i];
		j = i;
		while (j > 0 && buf[j - 1] > key) {
			buf[j] = buf[j - 1];
			j--;
		}
		buf[j] = key;
	}

	if (n % 2 == 1) {
		return buf[n / 2];
	}

	return 0.5f * (buf[(n / 2) - 1] + buf[n / 2]);
}

ICACHE_FLASH_ATTR
static void ac_current_start_calibration(bool queue_mqtt_report) {
	if (ota_in_progress) {
		return;
	}

	cal_state = AC_CAL_RUNNING;
	ac_cal_in_progress = true;
	cal_acc = 0.0f;
	cal_sample_count = 0;
	cal_queue_mqtt_report = queue_mqtt_report;

	// Reset sliding window and count while calibrating, but keep fault state intact
	memset(rms_window, 0, sizeof(rms_window));
	rms_window_sum = 0.0f;
	rms_window_idx = 0;
	rms_window_count = 0;
	zero_current_count = 0;
	watchdog_grace_sec = AC_WATCHDOG_GRACE_SEC;
	pending_watchdog_event = AC_WATCHDOG_EVT_NONE;

	// Put thermo outputs into de-energized state via ac_out helpers so baseline is unloaded
	ac_thermo_set_deenergized();
}

ICACHE_FLASH_ATTR
static void ac_current_step_calibration(void) {
	if (ota_in_progress) {
		cal_state = AC_CAL_IDLE;
		ac_cal_in_progress = false;
		ac_thermo_restore_state();
		return;
	}

	ac_thermo_set_deenergized();
	cal_acc += measure_single_cycle_rms();
	cal_sample_count++;

	if (cal_sample_count >= AC_BASELINE_CAL_SAMPLES) {
		baseline_current_a = clamp_positive_float(cal_acc / (float)AC_BASELINE_CAL_SAMPLES);
		seconds_since_cal = 0;
		next_recal_interval_sec = pick_random_daily_interval_sec();
		cal_state = AC_CAL_IDLE;
		ac_cal_in_progress = false;
		cal_acc = 0.0f;
		cal_sample_count = 0;
		watchdog_grace_sec = AC_WATCHDOG_GRACE_SEC;

		ac_thermo_restore_state();

#ifdef DEBUG
		os_printf("AC baseline calibrated: %.4f A (%.2f W), next in %u s\n",
			baseline_current_a,
			baseline_current_a * AC_NOMINAL_VOLTAGE_V,
			(unsigned int)next_recal_interval_sec);
#endif

		if (cal_queue_mqtt_report) {
			cal_queue_mqtt_report = false;
			pending_baseline_report = true;
			os_timer_disarm(&ac_current_mqtt_timer);
			os_timer_arm(&ac_current_mqtt_timer, AC_MQTT_DISPATCH_DELAY_MS, 0);
		}
	}
}

ICACHE_FLASH_ATTR
float ac_current_read_rms(void) {
	if (rms_window_count > 0) {
		return rms_window_sum / (float)rms_window_count;
	}

	return read_compensated_cycle_rms();
}

ICACHE_FLASH_ATTR
float ac_current_read_watt(void) {
	return ac_current_read_rms() * AC_NOMINAL_VOLTAGE_V;
}

ICACHE_FLASH_ATTR
static void ac_current_mqtt_timer_func(void *arg) {
	ac_watchdog_event_t evt;
	float current_a;

	if (ota_in_progress) {
		return;
	}

	if (mqtt_client.pCon == NULL || mqtt_client.connState != MQTT_DATA) {
		if (pending_baseline_report || pending_watchdog_event != AC_WATCHDOG_EVT_NONE) {
			os_timer_disarm(&ac_current_mqtt_timer);
			os_timer_arm(&ac_current_mqtt_timer, AC_MQTT_RETRY_DELAY_MS, 0);
		}
		return;
	}

	if (pending_baseline_report) {
		pending_baseline_report = false;
		baseline_current_a = clamp_positive_float(baseline_current_a);
#ifdef DEBUG
		os_printf("AC baseline reported via MQTT: %.4f A (%.2f W)\n",
			baseline_current_a, baseline_current_a * AC_NOMINAL_VOLTAGE_V);
#endif
		mqtt_rpc_ac_current_baseline(&mqtt_client, baseline_current_a);
	}

	evt = pending_watchdog_event;
	if (evt == AC_WATCHDOG_EVT_NONE) {
		return;
	}

	current_a = pending_watchdog_current_a;
	pending_watchdog_event = AC_WATCHDOG_EVT_NONE;

	if (evt == AC_WATCHDOG_EVT_FAULT) {
		zero_current_fault_reported = true;
#ifdef DEBUG
		os_printf("WATCHDOG ALERT: Actuator energized but current is 0 A (%.3f A)!\n", current_a);
#endif
		mqtt_rpc_ac_current_watchdog(&mqtt_client, current_a);
	}
	else if (evt == AC_WATCHDOG_EVT_RECOVERED) {
		zero_current_fault_reported = false;
#ifdef DEBUG
		os_printf("WATCHDOG RECOVERED: Current restored (%.3f A).\n", current_a);
#endif
		mqtt_rpc_ac_current_watchdog_recovered(&mqtt_client, current_a);
	}

	if (pending_baseline_report || pending_watchdog_event != AC_WATCHDOG_EVT_NONE) {
		os_timer_disarm(&ac_current_mqtt_timer);
		os_timer_arm(&ac_current_mqtt_timer, AC_MQTT_DISPATCH_DELAY_MS, 0);
	}
}

ICACHE_FLASH_ATTR
static void ac_current_timer_func(void *arg) {
	float sample_a;
	float med_a;

	if (ota_in_progress) {
		if (cal_state == AC_CAL_RUNNING) {
			cal_state = AC_CAL_IDLE;
			ac_cal_in_progress = false;
			ac_thermo_restore_state();
		}
		return;
	}

	if (cal_state == AC_CAL_RUNNING) {
		ac_current_step_calibration();
		watchdog_grace_sec = AC_WATCHDOG_GRACE_SEC;
		return;
	}

	seconds_since_cal += (AC_CURRENT_SAMPLE_INTERVAL_MS / 1000);
	if (seconds_since_cal >= next_recal_interval_sec) {
		ac_current_start_calibration(true);
		ac_current_step_calibration();
		watchdog_grace_sec = AC_WATCHDOG_GRACE_SEC;
		return;
	}

	// Reset window when actuator is de-energized so unpowered samples don't delay detection
	if (!AC_THERMO_ENERGIZED) {
		os_timer_disarm(&ac_current_mqtt_timer);
		rms_window_sum = 0.0f;
		rms_window_idx = 0;
		rms_window_count = 0;
		zero_current_count = 0;
		zero_current_fault_reported = false;
		watchdog_grace_sec = AC_WATCHDOG_GRACE_SEC;
		pending_watchdog_event = AC_WATCHDOG_EVT_NONE;
		return;
	}

	sample_a = read_compensated_cycle_rms();

	if (rms_window_count == ADC_RMS_WINDOW_SIZE) {
		rms_window_sum -= rms_window[rms_window_idx];
	}
	else {
		rms_window_count++;
	}

	rms_window[rms_window_idx] = sample_a;
	rms_window_sum += sample_a;
	rms_window_idx = (rms_window_idx + 1) % ADC_RMS_WINDOW_SIZE;

	med_a = calc_window_median_a();

	if (watchdog_grace_sec > 0) {
		watchdog_grace_sec -= (AC_CURRENT_SAMPLE_INTERVAL_MS / 1000);
	}
	else if (rms_window_count >= ADC_RMS_WINDOW_SIZE) {
		if (boot_watchdog_report_pending) {
			boot_watchdog_report_pending = false;
			pending_watchdog_current_a = med_a;
			if (med_a < AC_CURRENT_ZERO_THRESHOLD_A) {
				zero_current_count = AC_CURRENT_WATCHDOG_MAX_COUNT;
				pending_watchdog_event = AC_WATCHDOG_EVT_FAULT;
			}
			else if (!zero_current_fault_reported || med_a >= AC_CURRENT_RECOVERY_THRESHOLD_A) {
				zero_current_count = 0;
				pending_watchdog_event = AC_WATCHDOG_EVT_RECOVERED;
			}
		}
		else if (med_a < AC_CURRENT_ZERO_THRESHOLD_A) {
			zero_current_count++;

			if (zero_current_count >= AC_CURRENT_WATCHDOG_MAX_COUNT && !zero_current_fault_reported) {
				pending_watchdog_current_a = med_a;
				pending_watchdog_event = AC_WATCHDOG_EVT_FAULT;
			}
		}
		else if (!zero_current_fault_reported || med_a >= AC_CURRENT_RECOVERY_THRESHOLD_A) {
			zero_current_count = 0;
			if (zero_current_fault_reported) {
				pending_watchdog_current_a = med_a;
				pending_watchdog_event = AC_WATCHDOG_EVT_RECOVERED;
			}
		}
	}

	if (pending_watchdog_event != AC_WATCHDOG_EVT_NONE || pending_baseline_report) {
		os_timer_disarm(&ac_current_mqtt_timer);
		os_timer_arm(&ac_current_mqtt_timer, AC_MQTT_DISPATCH_DELAY_MS, 0);
	}
}

ICACHE_FLASH_ATTR
void ac_current_init(void) {
	memset(rms_window, 0, sizeof(rms_window));
	rms_window_sum = 0.0f;
	rms_window_idx = 0;
	rms_window_count = 0;
	baseline_current_a = 0.0f;
	pending_baseline_report = false;
	seconds_since_cal = 0;
	next_recal_interval_sec = pick_random_daily_interval_sec();
	cal_state = AC_CAL_IDLE;
	ac_cal_in_progress = false;
	cal_acc = 0.0f;
	cal_sample_count = 0;
	cal_queue_mqtt_report = false;
	zero_current_count = 0;
	zero_current_fault_reported = false;
	watchdog_grace_sec = AC_WATCHDOG_GRACE_SEC;
	boot_watchdog_report_pending = true;
	pending_watchdog_event = AC_WATCHDOG_EVT_NONE;
	pending_watchdog_current_a = 0.0f;

	os_timer_disarm(&ac_current_mqtt_timer);
	os_timer_setfn(&ac_current_mqtt_timer, (os_timer_func_t *)ac_current_mqtt_timer_func, NULL);

	os_timer_disarm(&ac_current_timer);
	os_timer_setfn(&ac_current_timer, (os_timer_func_t *)ac_current_timer_func, NULL);
	os_timer_arm(&ac_current_timer, AC_CURRENT_SAMPLE_INTERVAL_MS, 1);

	ac_current_start_calibration(true);
}

ICACHE_FLASH_ATTR
void ac_current_destroy(void) {
	if (cal_state == AC_CAL_RUNNING) {
		cal_state = AC_CAL_IDLE;
		ac_cal_in_progress = false;
		ac_thermo_restore_state();
	}
	os_timer_disarm(&ac_current_timer);
	os_timer_disarm(&ac_current_mqtt_timer);
	pending_watchdog_event = AC_WATCHDOG_EVT_NONE;
	pending_baseline_report = false;
	boot_watchdog_report_pending = false;
}

#endif /* CURRENT_SENSE */
