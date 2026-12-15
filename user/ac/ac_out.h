#define AC_TEST_TIMER_INTERVAL	12000

ICACHE_FLASH_ATTR void ac_out_init();
ICACHE_FLASH_ATTR void ac_test();
ICACHE_FLASH_ATTR void ac_motor_valve_open();
ICACHE_FLASH_ATTR void ac_motor_valve_close();
ICACHE_FLASH_ATTR void ac_thermo_open();
ICACHE_FLASH_ATTR void ac_thermo_close();
ICACHE_FLASH_ATTR void ac_thermo_set_deenergized(void);
ICACHE_FLASH_ATTR void ac_thermo_restore_state(void);
ICACHE_FLASH_ATTR void ac_thermo_pwm(unsigned int pwm);
ICACHE_FLASH_ATTR void ac_off();
