#ifndef MQTT_RPC_H_
#define MQTT_RPC_H_

ICACHE_FLASH_ATTR void mqtt_rpc_ping(MQTT_Client *client);
ICACHE_FLASH_ATTR void mqtt_rpc_version(MQTT_Client *client);
ICACHE_FLASH_ATTR void mqtt_rpc_uptime(MQTT_Client *client);
ICACHE_FLASH_ATTR void mqtt_rpc_rssi(MQTT_Client *client);
ICACHE_FLASH_ATTR void mqtt_rpc_ssid(MQTT_Client *client);
ICACHE_FLASH_ATTR void mqtt_rpc_scan(MQTT_Client *client);
ICACHE_FLASH_ATTR void mqtt_rpc_set_ssid(MQTT_Client *client, char *ssid);
ICACHE_FLASH_ATTR void mqtt_rpc_set_pwd(MQTT_Client *client, char *password);
ICACHE_FLASH_ATTR void mqtt_rpc_set_ssid_pwd(MQTT_Client *client, char *ssid_pwd);
ICACHE_FLASH_ATTR void mqtt_rpc_set_ap_mesh_pwd(MQTT_Client *client, char *ap_mesh_pwd);
ICACHE_FLASH_ATTR void mqtt_rpc_test_ssid_pwd(MQTT_Client *client, char *params);
ICACHE_FLASH_ATTR void mqtt_rpc_reconnect(MQTT_Client *client);
ICACHE_FLASH_ATTR void mqtt_rpc_disconnect_count(MQTT_Client *client);
ICACHE_FLASH_ATTR void mqtt_rpc_network_quality(MQTT_Client *client);
ICACHE_FLASH_ATTR void mqtt_rpc_wifi_status(MQTT_Client *client);
ICACHE_FLASH_ATTR void mqtt_rpc_ap_status(MQTT_Client *client);
ICACHE_FLASH_ATTR void mqtt_rpc_start_ap(MQTT_Client *client, char *mesh_ssid);
ICACHE_FLASH_ATTR void mqtt_rpc_stop_ap(MQTT_Client *client);
ICACHE_FLASH_ATTR void mqtt_rpc_start_fallback_ap(MQTT_Client *client, char *params, char *mesh_ssid);
ICACHE_FLASH_ATTR void mqtt_rpc_fallback_status(MQTT_Client *client);
ICACHE_FLASH_ATTR void mqtt_rpc_mem(MQTT_Client *client);
ICACHE_FLASH_ATTR void mqtt_rpc_chip_id(MQTT_Client *client);
ICACHE_FLASH_ATTR void mqtt_rpc_flash_id(MQTT_Client *client);
ICACHE_FLASH_ATTR void mqtt_rpc_flash_size(MQTT_Client *client);
ICACHE_FLASH_ATTR void mqtt_rpc_reset_reason(MQTT_Client *client);
ICACHE_FLASH_ATTR void mqtt_rpc_restart(MQTT_Client *client);
ICACHE_FLASH_ATTR void mqtt_rpc_ota_update(MQTT_Client *client, char *params);
ICACHE_FLASH_ATTR void mqtt_rpc_ota_status(MQTT_Client *client, const char *status);
ICACHE_FLASH_ATTR void mqtt_rpc_set_key(MQTT_Client *client, char *params);
ICACHE_FLASH_ATTR void mqtt_rpc_set_mqtt_host(MQTT_Client *client, char *params);
#ifdef DEBUG_STACK_TRACE
ICACHE_FLASH_ATTR void mqtt_rpc_read_stack_trace(MQTT_Client *client, char *params);
#endif	// DEBUG_STACK_TRACE
#ifndef NO_CRON
ICACHE_FLASH_ATTR void mqtt_rpc_set_cron(MQTT_Client *client, char *query);
ICACHE_FLASH_ATTR void mqtt_rpc_clear_cron(MQTT_Client *client);
ICACHE_FLASH_ATTR void mqtt_rpc_cron(MQTT_Client *client);
#endif	// NO_CRON
ICACHE_FLASH_ATTR void mqtt_rpc_open(MQTT_Client *client);
ICACHE_FLASH_ATTR void mqtt_rpc_open_until(MQTT_Client *client, char *value);
ICACHE_FLASH_ATTR void mqtt_rpc_open_until_delta(MQTT_Client *client, char *value);
ICACHE_FLASH_ATTR void mqtt_rpc_close(MQTT_Client *client);
ICACHE_FLASH_ATTR void mqtt_rpc_status(MQTT_Client *client);
#ifdef CURRENT_SENSE
ICACHE_FLASH_ATTR void mqtt_rpc_ac_current(MQTT_Client *client);
ICACHE_FLASH_ATTR void mqtt_rpc_ac_power(MQTT_Client *client);
ICACHE_FLASH_ATTR void mqtt_rpc_ac_current_watchdog(MQTT_Client *client, float current_a);
ICACHE_FLASH_ATTR void mqtt_rpc_ac_current_watchdog_recovered(MQTT_Client *client, float current_a);
ICACHE_FLASH_ATTR void mqtt_rpc_ac_current_baseline(MQTT_Client *client, float baseline_a);
#endif	// CURRENT_SENSE
#ifdef ENABLE_LED_OPTICAL
ICACHE_FLASH_ATTR void mqtt_rpc_optical_log(MQTT_Client *client, const char *text);
#endif
#ifdef DEBUG_SERIAL
ICACHE_FLASH_ATTR void mqtt_rpc_debug(MQTT_Client *client, const char *error_reason);
#endif // DEBUG_SERIAL

#endif /* MQTT_RPC_H_ */
