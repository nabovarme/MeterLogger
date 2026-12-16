#include <esp8266.h>

#include "led.h"
#include "ac_out.h"
#include "config.h"

#ifdef CURRENT_SENSE
#define AC_CAL_DEFER_DELAY_MS	250

extern bool ac_cal_in_progress;

typedef enum {
	AC_DEFER_NONE = 0,
	AC_DEFER_THERMO_OPEN,
	AC_DEFER_THERMO_CLOSE,
	AC_DEFER_THERMO_PWM,
	AC_DEFER_TEST,
	AC_DEFER_MOTOR_OPEN,
	AC_DEFER_MOTOR_CLOSE,
	AC_DEFER_OFF
} ac_defer_action_t;

static os_timer_t ac_cal_defer_timer;
static ac_defer_action_t pending_defer_action = AC_DEFER_NONE;
static unsigned int pending_pwm_duty_cycle = 0;

static void ac_defer_timer_func(void *arg);
#endif

static os_timer_t ac_test_timer;
static os_timer_t ac_out_off_timer;
static os_timer_t ac_pwm_timer;

unsigned int ac_pwm_duty_cycle;
typedef enum {ON, OFF} ac_pwm_state_t;
ac_pwm_state_t ac_pwm_state = OFF;

#ifdef CURRENT_SENSE
ICACHE_FLASH_ATTR
static void schedule_deferred_action(ac_defer_action_t action, unsigned int duty_cycle) {
	pending_defer_action = action;
	if (action == AC_DEFER_THERMO_PWM) {
		pending_pwm_duty_cycle = duty_cycle;
	}
	os_timer_disarm(&ac_cal_defer_timer);
	os_timer_setfn(&ac_cal_defer_timer, (os_timer_func_t *)ac_defer_timer_func, NULL);
	os_timer_arm(&ac_cal_defer_timer, AC_CAL_DEFER_DELAY_MS, 0);
}

ICACHE_FLASH_ATTR
static void ac_defer_timer_func(void *arg) {
	ac_defer_action_t action;
	unsigned int duty;

	if (ac_cal_in_progress) {
		os_timer_disarm(&ac_cal_defer_timer);
		os_timer_setfn(&ac_cal_defer_timer, (os_timer_func_t *)ac_defer_timer_func, NULL);
		os_timer_arm(&ac_cal_defer_timer, AC_CAL_DEFER_DELAY_MS, 0);
		return;
	}

	action = pending_defer_action;
	duty = pending_pwm_duty_cycle;
	pending_defer_action = AC_DEFER_NONE;

	switch (action) {
		case AC_DEFER_THERMO_OPEN:
			ac_thermo_open();
			break;
		case AC_DEFER_THERMO_CLOSE:
			ac_thermo_close();
			break;
		case AC_DEFER_THERMO_PWM:
			ac_thermo_pwm(duty);
			break;
		case AC_DEFER_TEST:
			ac_test();
			break;
		case AC_DEFER_MOTOR_OPEN:
			ac_motor_valve_open();
			break;
		case AC_DEFER_MOTOR_CLOSE:
			ac_motor_valve_close();
			break;
		case AC_DEFER_OFF:
			ac_off();
			break;
		default:
			break;
	}
}
#endif

ICACHE_FLASH_ATTR
void ac_out_init() {
	//Set GPIO14 and GPIO15 to output mode
	PIN_FUNC_SELECT(PERIPHS_IO_MUX_MTMS_U, FUNC_GPIO14);
	PIN_FUNC_SELECT(PERIPHS_IO_MUX_MTDO_U, FUNC_GPIO15);
}

ICACHE_FLASH_ATTR
void static ac_test_timer_func(void *arg) {
	// do blinky stuff
	if (GPIO_REG_READ(GPIO_OUT_ADDRESS) & BIT14) {
		//Set GPI14 to LOW
		gpio_output_set(0, BIT14, BIT14, 0);
#ifdef LED_ON_AC
		led_pattern_b();
#endif
	}
	else {
		//Set GPI14 to HIGH
		gpio_output_set(BIT14, 0, BIT14, 0);
#ifdef LED_ON_AC
		led_pattern_a();
#endif
	}
	
//	if (GPIO_REG_READ(GPIO_OUT_ADDRESS) & BIT15) {
//		//Set GPI15 to LOW
//		gpio_output_set(0, BIT15, BIT15, 0);
//	}
//	else {
//		//Set GPI15 to HIGH
//		gpio_output_set(BIT15, 0, BIT15, 0);
//	}
}

ICACHE_FLASH_ATTR void static ac_out_off_timer_func(void *arg) {
#ifdef DEBUG
	os_printf("\n\rac 1 and 2 off\n\r");
#endif
	
	//Set GPI14 to LOW
	gpio_output_set(0, BIT14, BIT14, 0);
	
#ifdef THERMO_ON_AC_2
	//Set GPI15 to LOW
	gpio_output_set(0, BIT15, BIT15, 0);
#endif

	led_stop_pattern();
#ifdef LED_ON_AC
	led_off();
#endif
}

ICACHE_FLASH_ATTR void static ac_pwm_timer_func(void *arg) {
#ifdef CURRENT_SENSE
	if (ac_cal_in_progress) {
		schedule_deferred_action(AC_DEFER_THERMO_PWM, ac_pwm_duty_cycle);
		return;
	}
#endif

	// do ac 1 pwm
	if (ac_pwm_state == OFF) {
		ac_pwm_state = ON;
		if (ac_pwm_duty_cycle > 0) {
#ifdef LED_ON_AC
			led_on();
#endif
#ifdef THERMO_NO	
			//Set GPI14 to LOW
			gpio_output_set(0, BIT14, BIT14, 0);
#else	// THERMO_NC
			//Set GPI14 to HIGH
			gpio_output_set(BIT14, 0, BIT14, 0);
#endif
		}
		// reload timer
		os_timer_disarm(&ac_pwm_timer);
		os_timer_setfn(&ac_pwm_timer, (os_timer_func_t *)ac_pwm_timer_func, NULL);
		os_timer_arm(&ac_pwm_timer, ac_pwm_duty_cycle * 10, 1);		// pwm frequency 10 second
	}
	else if (ac_pwm_state == ON) {
		ac_pwm_state = OFF;
		if (ac_pwm_duty_cycle < 1000) {
#ifdef LED_ON_AC
			led_off();
#endif
#ifdef THERMO_NO
			//Set GPI14 to HIGHT
			gpio_output_set(BIT14, 0, BIT14, 0);
#else	// THERMO_NC
			//Set GPI14 to LOW
			gpio_output_set(0, BIT14, BIT14, 0);
#endif
		}
		// reload timer
		os_timer_disarm(&ac_pwm_timer);
		os_timer_setfn(&ac_pwm_timer, (os_timer_func_t *)ac_pwm_timer_func, NULL);
		os_timer_arm(&ac_pwm_timer, (1000 - ac_pwm_duty_cycle) * 10, 1);		// pwm frequency 10 second
	}
}

ICACHE_FLASH_ATTR
void ac_test() {
#ifdef CURRENT_SENSE
	if (ac_cal_in_progress) {
		schedule_deferred_action(AC_DEFER_TEST, 0);
		return;
	}
#endif

#ifdef DEBUG
	os_printf("\n\rac test on\n\r");
#endif
#ifdef LED_ON_AC
	led_pattern_a();
#endif
	
	// set GPIO14 high and GPIO15 low
	gpio_output_set(BIT14, 0, BIT14, 0);
#ifdef THERMO_ON_AC_2
	gpio_output_set(0, BIT15, BIT15, 0);
#endif
	
	os_timer_disarm(&ac_test_timer);
	os_timer_setfn(&ac_test_timer, (os_timer_func_t *)ac_test_timer_func, NULL);
	os_timer_arm(&ac_test_timer, AC_TEST_TIMER_INTERVAL, 1);
}

ICACHE_FLASH_ATTR
void ac_motor_valve_open() {
#ifdef CURRENT_SENSE
	if (ac_cal_in_progress) {
		schedule_deferred_action(AC_DEFER_MOTOR_OPEN, 0);
		return;
	}
#endif

#ifdef DEBUG
	os_printf("\n\rac 1 on\n\r");
#endif
	ac_off();
#ifdef LED_ON_AC
	led_pattern_a();
#endif
	
	//Set GPI14 to HIGH
	gpio_output_set(BIT14, 0, BIT14, 0);
	
	// wait 60 seconds and turn ac output off
	os_timer_disarm(&ac_out_off_timer);
	os_timer_setfn(&ac_out_off_timer, (os_timer_func_t *)ac_out_off_timer_func, NULL);
	os_timer_arm(&ac_out_off_timer, 60000, 0);
}

ICACHE_FLASH_ATTR
void ac_motor_valve_close() {
#ifdef CURRENT_SENSE
	if (ac_cal_in_progress) {
		schedule_deferred_action(AC_DEFER_MOTOR_CLOSE, 0);
		return;
	}
#endif

#ifdef DEBUG
	os_printf("\n\rac 2 on\n\r");
#endif
	ac_off();
#ifdef LED_ON_AC
	led_pattern_b();
#endif
	
	//Set GPI15 to HIGH
//	gpio_output_set(BIT15, 0, BIT15, 0);
	
	// wait 60 seconds and turn ac output off
	os_timer_disarm(&ac_out_off_timer);
	os_timer_setfn(&ac_out_off_timer, (os_timer_func_t *)ac_out_off_timer_func, NULL);
	os_timer_arm(&ac_out_off_timer, 60000, 0);
}

ICACHE_FLASH_ATTR
void ac_thermo_open() {
	if (!sys_cfg.ac_thermo_state) {	// only save if state changed
		sys_cfg.ac_thermo_state = 1;
		cfg_save_defered();
	}

#ifdef CURRENT_SENSE
	if (ac_cal_in_progress) {
		schedule_deferred_action(AC_DEFER_THERMO_OPEN, 0);
		return;
	}
#endif

#ifdef DEBUG
	os_printf("\n\rac 1 open\n\r");
#endif
#ifdef LED_ON_AC
	led_pattern_b();
#endif

#ifdef THERMO_NO	
	//Set GPI14 to LOW
	gpio_output_set(0, BIT14, BIT14, 0);
#ifdef THERMO_ON_AC_2
	//Set GPI15 to LOW
	gpio_output_set(0, BIT15, BIT15, 0);
#endif
#else	// THERMO_NC
	//Set GPI14 to HIGH
	gpio_output_set(BIT14, 0, BIT14, 0);
#ifdef THERMO_ON_AC_2
	//Set GPI15 to HIGH
	gpio_output_set(BIT15, 0, BIT15, 0);
#endif
#endif
}

ICACHE_FLASH_ATTR
void ac_thermo_close() {
	if (sys_cfg.ac_thermo_state) {	// only save if state changed
		sys_cfg.ac_thermo_state = 0;
		cfg_save_defered();
	}

#ifdef CURRENT_SENSE
	if (ac_cal_in_progress) {
		schedule_deferred_action(AC_DEFER_THERMO_CLOSE, 0);
		return;
	}
#endif

#ifdef DEBUG
	os_printf("\n\rac 1 close\n\r");
#endif
#ifdef LED_ON_AC
	led_pattern_a();
#endif
	
#ifdef THERMO_NO
	//Set GPI14 to HIGHT
	gpio_output_set(BIT14, 0, BIT14, 0);
#ifdef THERMO_ON_AC_2
	//Set GPI15 to HIGH
	gpio_output_set(BIT15, 0, BIT15, 0);
#endif
#else	// THERMO_NC
	//Set GPI14 to LOW
	gpio_output_set(0, BIT14, BIT14, 0);
#ifdef THERMO_ON_AC_2
	//Set GPI15 to LOW
	gpio_output_set(0, BIT15, BIT15, 0);
#endif
#endif
}

ICACHE_FLASH_ATTR
void ac_thermo_set_deenergized(void) {
	// Outputs LOW when de-energized regardless of whether the actuator is NC or NO
	gpio_output_set(0, BIT14 | BIT15, BIT14 | BIT15, 0);
}

ICACHE_FLASH_ATTR
void ac_thermo_restore_state(void) {
	if (sys_cfg.ac_thermo_state) {
#ifdef THERMO_NO
		gpio_output_set(0, BIT14 | BIT15, BIT14 | BIT15, 0);
#else
		gpio_output_set(BIT14 | BIT15, 0, BIT14 | BIT15, 0);
#endif
	}
	else {
#ifdef THERMO_NO
		gpio_output_set(BIT14 | BIT15, 0, BIT14 | BIT15, 0);
#else
		gpio_output_set(0, BIT14 | BIT15, BIT14 | BIT15, 0);
#endif
	}
}

ICACHE_FLASH_ATTR
void ac_thermo_pwm(unsigned int duty_cycle) {
	ac_pwm_duty_cycle = duty_cycle;

#ifdef CURRENT_SENSE
	if (ac_cal_in_progress) {
		schedule_deferred_action(AC_DEFER_THERMO_PWM, duty_cycle);
		return;
	}
#endif

#ifdef DEBUG
	os_printf("\n\rac 1 pwm\n\r");
#endif
#ifdef LED_ON_AC
	led_stop_pattern();
#endif
	os_timer_disarm(&ac_pwm_timer);
	os_timer_setfn(&ac_pwm_timer, (os_timer_func_t *)ac_pwm_timer_func, NULL);
	os_timer_arm(&ac_pwm_timer, 0, 0);	// fire now once, ac_pwm_timer start itself
}

ICACHE_FLASH_ATTR
void ac_off() {
#ifdef CURRENT_SENSE
	if (ac_cal_in_progress) {
		schedule_deferred_action(AC_DEFER_OFF, 0);
		return;
	}
#endif

	// turn ac output off
	os_timer_disarm(&ac_test_timer);
	os_timer_disarm(&ac_out_off_timer);
	os_timer_setfn(&ac_out_off_timer, (os_timer_func_t *)ac_out_off_timer_func, NULL);
	os_timer_arm(&ac_out_off_timer, 0, 0);
}
