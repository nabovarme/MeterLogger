/*
 * wifi.c
 */
#include <esp8266.h>
#include <lwip/ip.h>
#include <lwip/udp.h>
#include <lwip/tcp_impl.h>
#include <netif/etharp.h>
#include <lwip/netif.h>
#include <lwip/lwip_napt.h>
#include <lwip/dns.h>
#include <lwip/app/dhcpserver.h>
#include <lwip/opt.h>
#include <espconn.h>

#include "wifi.h"
#include "mqtt_msg.h"
#include "mqtt_utils.h"
#include "debug.h"
#include "user_config.h"
#include "config.h"
#include "led.h"
#include "tinyprintf.h"
#include "unix_time.h"
#include "icmp_ping.h"

static os_timer_t wifi_scan_timer;
static os_timer_t wifi_scan_timeout_timer;
static os_timer_t wifi_get_rssi_timer;
static os_timer_t delayed_reconnect_timer;

WifiCallback wifi_cb = NULL;
wifi_scan_result_event_cb_t wifi_scan_result_cb = NULL;
static WifiFallbackRetryCallback wifi_fallback_retry_cb = NULL;

uint8_t channel = 0;
bool wifi_present = false;
volatile bool wifi_fallback_present = false;
bool wifi_fallback_last_present = false;
volatile bool wifi_fallback_active = false;
volatile bool wifi_fallback_mqtt_connected = false;
volatile bool wifi_scan_runnning = false;
//volatile bool wifi_reconnect = false;
volatile sint8_t rssi = 31;	// set rssi to fail state at init time
volatile bool get_rssi_running = false;
volatile bool wifi_default_ok = false;
volatile uint32_t wifi_default_status = REASON_UNSPECIFIED;
volatile bool my_auto_connect = true;
volatile bool radio_busy_connecting = false;

uint32_t disconnect_count = 0;
uint64_t last_uptime = 0;

wifi_test_ctx_t wifi_test_ctx;
static os_timer_t wifi_test_timeout_timer;
static os_timer_t wifi_test_start_timer;

static netif_input_fn orig_input_ap;
static netif_linkoutput_fn orig_output_ap;

static ip_addr_t sta_network_addr;
static ip_addr_t sta_network_mask;
static ip_addr_t ap_network_addr;
static ip_addr_t dns_ip;

ICACHE_FLASH_ATTR
err_t my_input_ap(struct pbuf *p, struct netif *inp) {
	err_t err;

	if (acl_check_packet(p)) {
		err = orig_input_ap(p, inp);
	}
	else {
		pbuf_free(p);
		return ERR_ABRT;
	}
	return err;
}

ICACHE_FLASH_ATTR
err_t my_output_ap(struct netif *outp, struct pbuf *p) {
	err_t err;
	err = orig_output_ap(outp, p);
	return err;
}


ICACHE_FLASH_ATTR
static void patch_netif_ap(netif_input_fn ifn, netif_linkoutput_fn ofn, bool nat) {
	struct netif *nif;
	ip_addr_t ap_ip;

	ap_ip = ap_network_addr;
	ip4_addr4(&ap_ip) = 1;

	for (nif = netif_list; nif != NULL && nif->ip_addr.addr != ap_ip.addr; nif = nif->next) {
		// skip
	}
	if (nif == NULL) {
		return;
	}

	nif->napt = nat ? 1 : 0;
	if (nif->input != ifn) {
		orig_input_ap = nif->input;
		nif->input = ifn;
	}
	if (nif->linkoutput != ofn) {
		orig_output_ap = nif->linkoutput;
		nif->linkoutput = ofn;
	}
#ifdef DEBUG
	printf("patched!\n");
#endif
}

ICACHE_FLASH_ATTR
bool acl_check_packet(struct pbuf *p) {
	struct eth_hdr *mac_h;
	struct ip_hdr *ip_h;
	uint8_t proto;
	struct udp_hdr *udp_h;
	struct tcp_hdr *tcp_h;
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
	uint16_t src_port = 0;
#pragma GCC diagnostic pop
	uint16_t dest_port = 0;
	uint8_t *packet;
	uint8_t ip_hlen;
	ip_addr_t dest_ip;
#ifdef DEBUG
	ip_addr_t src_ip;
#endif

	if (p->len < sizeof(struct eth_hdr)) {
		return false;
	}

	mac_h = (struct eth_hdr *)p->payload;

	// Allow ARP
	if (ntohs(mac_h->type) == ETHTYPE_ARP) {
		 return true;
	}

	// Drop anything else if not IPv4
	if (ntohs(mac_h->type) != ETHTYPE_IP) {
		return false;
	}

	if (p->len < sizeof(struct eth_hdr)+sizeof(struct ip_hdr)) {
		return false;
	}

	packet = (uint8_t*)p->payload;
	ip_h = (struct ip_hdr *)&packet[sizeof(struct eth_hdr)];
	proto = IPH_PROTO(ip_h);

	// Calculate actual IP header length (Header Length field is in 32-bit words, so multiply by 4)
	ip_hlen = IPH_HL(ip_h) * 4;

	switch (proto) {
		case IP_PROTO_UDP:
			if (p->len < sizeof(struct eth_hdr) + ip_hlen + sizeof(struct udp_hdr)) {
				return false;
			}
			udp_h = (struct udp_hdr *)&packet[sizeof(struct eth_hdr) + ip_hlen];
			os_memcpy(&src_port, &udp_h->src, sizeof(src_port));
			os_memcpy(&dest_port, &udp_h->dest, sizeof(dest_port));
			src_port = ntohs(src_port);
			dest_port = ntohs(dest_port);
			break;

		case IP_PROTO_TCP:
			if (p->len < sizeof(struct eth_hdr) + ip_hlen + sizeof(struct tcp_hdr)) {
				return false;
			}
			tcp_h = (struct tcp_hdr *)&packet[sizeof(struct eth_hdr) + ip_hlen];
			os_memcpy(&src_port, &tcp_h->src, sizeof(src_port));
			os_memcpy(&dest_port, &tcp_h->dest, sizeof(dest_port));
			src_port = ntohs(src_port);
			dest_port = ntohs(dest_port);
			break;

		case IP_PROTO_ICMP:
			src_port = dest_port = 0;
			break;
	}

	// Safely copy unaligned 32-bit IPs into aligned stack variables
	os_memcpy(&dest_ip.addr, &ip_h->dest.addr, sizeof(dest_ip.addr));
#ifdef DEBUG
	os_memcpy(&src_ip.addr, &ip_h->src.addr, sizeof(src_ip.addr));
#endif

	// allow dhcp requests to broadcast network
	if ((dest_ip.addr == IPADDR_BROADCAST) && (dest_port == 67)) {
		return true;
	}

	// allow dns requests to nameserver on uplink network
	if ((dest_ip.addr == dns_ip.addr) && (dest_port == 53)) {
		return true;
	}

	// deny connections to hosts on uplink network
	if ((dest_ip.addr & sta_network_mask.addr) == sta_network_addr.addr) {
#ifdef DEBUG
		printf("dropping packet to uplink network: src: %d.%d.%d.%d dst: %d.%d.%d.%d proto: %s sport:%d dport:%d\n",
			IP2STR(&src_ip), IP2STR(&dest_ip),
			proto == IP_PROTO_TCP ? "TCP" : proto == IP_PROTO_UDP ? "UDP" : "IP4", src_port, dest_port);
#endif
		return false;
	}

	// default allow everything else
	return true;
}

ICACHE_FLASH_ATTR
void wifi_init_napt(void) {
	// Allocate global NAPT and portmap tables in memory
	ip_napt_init(IP_NAPT_MAX, IP_PORTMAP_MAX);
}

// static functions
ICACHE_FLASH_ATTR
static bool wifi_is_connected_to_fallback(void);

ICACHE_FLASH_ATTR
static
void wifi_get_rssi_timer_func(void *arg);

ICACHE_FLASH_ATTR
static
void wifi_scan_timer_func(void *arg);

ICACHE_FLASH_ATTR
static
void wifi_scan_timeout_timer_func(void *arg);

ICACHE_FLASH_ATTR
static void wifi_test_restore_saved_station(void) {
	struct station_config stationConf;

	memset(&stationConf, 0, sizeof(struct station_config));

	strncpy((char*)stationConf.ssid,
			wifi_test_ctx.saved_ssid,
			WIFI_TEST_SSID_MAX_LEN - 1);

	strncpy((char*)stationConf.password,
			wifi_test_ctx.saved_pwd,
			WIFI_TEST_PWD_MAX_LEN - 1);

	stationConf.ssid[WIFI_TEST_SSID_MAX_LEN - 1] = '\0';
	stationConf.password[WIFI_TEST_PWD_MAX_LEN - 1] = '\0';

	my_auto_connect = false;

	wifi_station_disconnect();
	wifi_station_set_config_current(&stationConf);

	my_auto_connect = true;
	radio_busy_connecting = true;

	wifi_station_connect();
}

ICACHE_FLASH_ATTR
static void wifi_test_timeout_timer_func(void *arg) {
	INFO("Wi-Fi Test: Done/Timeout. Reverting...\n");

	// If is_testing is still true, it means we either timed out or failed immediately
	if (wifi_test_ctx.is_testing) {
		wifi_test_ctx.is_testing = false;
		wifi_test_ctx.pending_report = true;

		// If it timed out or failed, calculate the duration now
		if (wifi_test_ctx.test_result_status == 0) {
			wifi_test_ctx.attempt_time_ms = (system_get_time() - wifi_test_ctx._start_time) / 1000;
		}
	}

	// Always restore the station connection that was active before the test.
	INFO("Wi-Fi Test: Restoring saved station config...\n");
	wifi_test_restore_saved_station();

	if (fallback_ap_is_running) {
		// The temporary fallback AP is still running.
		// Restore only the AP side here; keep the scanner stopped.
		INFO("Wi-Fi Test: Fallback AP still active.\n");

		wifi_set_opmode_current(STATIONAP_MODE);
		wifi_softap_config((uint8_t*)STA_FALLBACK_SSID,
		                   (uint8_t*)STA_FALLBACK_PASS,
		                   AP_MESH_TYPE);
		wifi_softap_ip_config();

		led_stop_pattern();
		led_pattern_d();
	}
	else {
		// Temporary fallback AP has expired.
		INFO("Wi-Fi Test: Fallback AP finished.\n");

		wifi_present = false;
		wifi_fallback_force_reset_state();

		led_stop_pattern();

		// Resume background scanning.
		wifi_start_scan(WIFI_SCAN_INTERVAL_LONG);
	}
}

ICACHE_FLASH_ATTR
static void wifi_test_start_timer_func(void *arg) {
	struct station_config test_conf;

	memset(&test_conf, 0, sizeof(struct station_config));
	strncpy(test_conf.ssid, wifi_test_ctx.target_ssid, WIFI_TEST_SSID_MAX_LEN - 1);
	strncpy(test_conf.password, wifi_test_ctx.target_pwd, WIFI_TEST_PWD_MAX_LEN - 1);
	test_conf.ssid[WIFI_TEST_SSID_MAX_LEN - 1] = '\0';
	test_conf.password[WIFI_TEST_PWD_MAX_LEN - 1] = '\0';

	my_auto_connect = false; // Prevent reconnect loops during transition
	os_timer_disarm(&delayed_reconnect_timer);

	wifi_station_disconnect();
	wifi_station_set_config_current(&test_conf);

	os_timer_disarm(&wifi_test_timeout_timer);
	os_timer_setfn(&wifi_test_timeout_timer, (os_timer_func_t *)wifi_test_timeout_timer_func, NULL);
	os_timer_arm(&wifi_test_timeout_timer, WIFI_TEST_TIMEOUT_MS, 0);

	wifi_test_ctx._start_time = system_get_time(); // Record exact start time
	radio_busy_connecting = true;
#ifdef DEBUG
	os_printf("[WIFI_TEST] opmode=%d ssid='%s' (len=%d) pwd='%s' (len=%d) bssid_set=%d\n",
		wifi_get_opmode(),
		test_conf.ssid, strlen(test_conf.ssid),
		test_conf.password, strlen(test_conf.password),
		test_conf.bssid_set);
#endif
	wifi_station_connect();
}

ICACHE_FLASH_ATTR
static void delayed_reconnect_timer_func(void *arg) {
	if (my_auto_connect) {
		// Do not assassinate an active scan! Wait 1 second instead.
		if (wifi_scan_is_running()) {
#ifdef DEBUG
			printf("Scan active. Deferring reconnect.\n");
#endif
			os_timer_disarm(&delayed_reconnect_timer);
			os_timer_setfn(&delayed_reconnect_timer, (os_timer_func_t *)delayed_reconnect_timer_func, NULL);
			os_timer_arm(&delayed_reconnect_timer, WIFI_SCAN_DEFER_DELAY_MS, 0);
			return;
		}
		radio_busy_connecting = true;
		wifi_station_connect();
	}
}

ICACHE_FLASH_ATTR
void wifi_handle_event_cb(System_Event_t *evt) {
	uint8_t wifi_status;
//	static uint8_t wifi_event;
#ifdef DEBUG
	uint8_t mac_str[20];
#endif
	struct station_config stationConf;
	uint32_t hold_ms;

	wifi_status = wifi_station_get_connect_status();
//	wifi_event = evt->event;

	memset(&stationConf, 0, sizeof(struct station_config));
	wifi_station_get_config(&stationConf);

	if (wifi_test_ctx.is_testing) {
		if (evt->event == EVENT_STAMODE_GOT_IP) {
			os_timer_disarm(&wifi_test_timeout_timer);
			wifi_test_ctx.tested_rssi = wifi_station_get_rssi();
			wifi_test_ctx.test_result_status = 1; // Success
			wifi_test_ctx.fail_reason = 0;
			wifi_test_ctx.attempt_time_ms = (system_get_time() - wifi_test_ctx._start_time) / 1000;

			// Mark testing complete and flag pending report
			wifi_test_ctx.is_testing = false;
			wifi_test_ctx.pending_report = true;

			INFO("Wi-Fi Test: Connected successfully! RSSI: %d\n", wifi_test_ctx.tested_rssi);

			// Always allow a minimal 5-second window for MQTT to send the result report
			hold_ms = (wifi_test_ctx.stay_time_ms > 5000) ? wifi_test_ctx.stay_time_ms : 5000;

			os_timer_disarm(&wifi_test_timeout_timer);
			os_timer_setfn(&wifi_test_timeout_timer, (os_timer_func_t *)wifi_test_timeout_timer_func, NULL);
			os_timer_arm(&wifi_test_timeout_timer, hold_ms, 0);

			// Fallthrough to standard GOT_IP logic so MQTT connects & sends report!
		}
		else if (evt->event == EVENT_STAMODE_DISCONNECTED) {
			// REASON_ASSOC_LEAVE (8) is generated intentionally when we call wifi_station_disconnect()
			// to tear down the old network. We ignore it so the test can proceed.
			if (evt->event_info.disconnected.reason == REASON_ASSOC_LEAVE) {
				// Fall through to let MQTT_Disconnect() run cleanly!
			} else {
				// This is a REAL test failure on the new network.
				// Capture specific fail reason
				wifi_test_ctx.fail_reason = evt->event_info.disconnected.reason;
				wifi_test_ctx.test_result_status = 0; // Fail
				wifi_test_ctx.attempt_time_ms = (system_get_time() - wifi_test_ctx._start_time) / 1000;

				// Mark testing finished and flag pending report so RPC loop reports failure!
				wifi_test_ctx.is_testing = false;
				wifi_test_ctx.pending_report = true;

				// Disarm timeout timer and trigger revert sequence immediately
				os_timer_disarm(&wifi_test_timeout_timer);
				wifi_test_timeout_timer_func(NULL);
				return;
			}
		}
		else {
			return; // Skip normal logic for intermediate events
		}
	}

#ifdef DEBUG
//	printf("E%dW%dR%d\n", evt->event, wifi_status, evt->event_info.disconnected.reason);
#endif
	switch (evt->event) {
		case EVENT_STAMODE_CONNECTED:
#ifdef DEBUG
			printf("connected to ssid %s\n", evt->event_info.connected.ssid);
#endif
			// set default network status
			if (memcmp(stationConf.ssid, sys_cfg.sta_ssid, strlen(sys_cfg.sta_ssid) + 1) == 0) {
				wifi_default_ok = true;
				wifi_default_status = 0;
			}
			break;

		case EVENT_STAMODE_DISCONNECTED:
			radio_busy_connecting = false;
#ifdef DEBUG
			printf("disconnected from ssid %s, reason %d\n",
				evt->event_info.disconnected.ssid,
				evt->event_info.disconnected.reason);
#endif
			// set default network status
			if (memcmp(stationConf.ssid, sys_cfg.sta_ssid, strlen(sys_cfg.sta_ssid) + 1) == 0) {
				wifi_default_ok = false;
				wifi_default_status = evt->event_info.disconnected.reason;

				if (!wifi_fallback_present) {
					// only count disconnects if fallback network is not present
					disconnect_count++;
				}
#ifdef DEBUG
				printf("disconnect_count: %u\n", disconnect_count);
#endif
			}
			if (my_auto_connect) {
#ifdef DEBUG
				printf("reconnecting on disconnect (delayed)\n");
#endif
				wifi_station_disconnect();	// Clear the stuck connecting state
				os_timer_disarm(&delayed_reconnect_timer);
				os_timer_setfn(&delayed_reconnect_timer, (os_timer_func_t *)delayed_reconnect_timer_func, NULL);
				os_timer_arm(&delayed_reconnect_timer, WIFI_RECONNECT_DELAY_MS, 0);
			}
			else {
#ifdef DEBUG
				printf("autoconnect not enabled!\n\r");
#endif
			}

			// Notify the main app that the network dropped so it can clear stale sockets
			if (wifi_cb) {
				wifi_cb(STATION_IDLE);
			}

			break;

		case EVENT_STAMODE_AUTHMODE_CHANGE:
#ifdef DEBUG
			printf("mode: %d -> %d\n",
				evt->event_info.auth_change.old_mode,
				evt->event_info.auth_change.new_mode);
#endif
			break;

		case EVENT_STAMODE_GOT_IP:
			radio_busy_connecting = false;
			// set default/fallback network status
#ifdef DEBUG
			printf("got ip:" IPSTR ", netmask:" IPSTR "\n",
				IP2STR(&evt->event_info.got_ip.ip),
				IP2STR(&evt->event_info.got_ip.mask));
#endif
			if (memcmp(stationConf.ssid, sys_cfg.sta_ssid, strlen(sys_cfg.sta_ssid) + 1) == 0) {
				wifi_default_ok = true;
				wifi_default_status = 0;
				wifi_fallback_active = false;
				wifi_fallback_mqtt_connected = false;
			}
			else if (memcmp(stationConf.ssid, STA_FALLBACK_SSID, strlen(STA_FALLBACK_SSID) + 1) == 0) {
				wifi_fallback_active = true;
			}
			// set ap_network_addr from uplink
			sta_network_addr = evt->event_info.got_ip.ip;
			sta_network_mask = evt->event_info.got_ip.mask;
			sta_network_addr.addr &= sta_network_mask.addr;

			wifi_softap_ip_config();

			wifi_station_set_auto_connect(0);	// disale auto connect, we handle reconnect with this event handler
			wifi_station_set_reconnect_policy(0);
			wifi_cb(wifi_status);
			break;

		case EVENT_STAMODE_DHCP_TIMEOUT:
			radio_busy_connecting = false;
#ifdef DEBUG
			printf("dhcp timeout\n");
#endif
			// set default network status
			if (memcmp(stationConf.ssid, sys_cfg.sta_ssid, strlen(sys_cfg.sta_ssid) + 1) == 0) {
				wifi_default_ok = false;
				wifi_default_status = REASON_HANDSHAKE_TIMEOUT;

				disconnect_count++;
#ifdef DEBUG
				printf("disconnect_count: %u\n", disconnect_count);
#endif
			}
			if (my_auto_connect) {
#ifdef DEBUG
				printf("reconnecting on dhcp timeout (delayed)\n");
#endif
				wifi_station_disconnect();
				os_timer_disarm(&delayed_reconnect_timer);
				os_timer_setfn(&delayed_reconnect_timer, (os_timer_func_t *)delayed_reconnect_timer_func, NULL);
				os_timer_arm(&delayed_reconnect_timer, WIFI_RECONNECT_DELAY_MS, 0);
			}
			break;

		case EVENT_SOFTAPMODE_STACONNECTED:
#ifdef DEBUG
			sprintf(mac_str, MACSTR, MAC2STR(evt->event_info.sta_connected.mac));
			printf("station: %s join, AID = %d\n",
				mac_str, evt->event_info.sta_connected.aid);
#endif
			patch_netif_ap(my_input_ap, my_output_ap, true);
			break;

		case EVENT_SOFTAPMODE_STADISCONNECTED:
#ifdef DEBUG
			sprintf(mac_str, MACSTR, MAC2STR(evt->event_info.sta_disconnected.mac));
			printf("station: %s disconnected, AID = %d\n",
				mac_str, evt->event_info.sta_disconnected.aid);
#endif
			break;

		default:
			break;
	}
}

ICACHE_FLASH_ATTR
static bool wifi_is_connected_to_fallback(void) {
	struct station_config stationConf;

	memset(&stationConf, 0, sizeof(struct station_config));
	wifi_station_get_config(&stationConf);

	return (memcmp(stationConf.ssid, STA_FALLBACK_SSID, strlen(STA_FALLBACK_SSID) + 1) == 0) &&
		(wifi_station_get_connect_status() == STATION_GOT_IP);
}

ICACHE_FLASH_ATTR
static
void wifi_get_rssi_timer_func(void *arg) {
	get_rssi_running = true;
	if (wifi_default_ok) {	// only get rssi if connected to configured ssid
		rssi = wifi_station_get_rssi();
	}
	get_rssi_running = false;
}

ICACHE_FLASH_ATTR
static void wifi_scan_timer_func(void *arg) {
//	struct scan_config config;
#ifdef DEBUG
	printf ("\t-> %s()\n\r", __FUNCTION__);
#endif

	// scan for fallback network
	if (!wifi_scan_runnning) {
		// Do not scan if the radio is actively trying to connect
		if (radio_busy_connecting) {
#ifdef DEBUG
			printf("Radio busy reconnecting. Deferring scan.\n");
#endif
			// Break harmonic resonance by deferring for 1s instead of 5s
			wifi_start_scan(WIFI_SCAN_DEFER_DELAY_MS);
			return;
		}

		// Safe to scan
		wifi_scan_runnning = true;
//		channel = wifi_get_channel();	// save channel nummber

#ifdef DEBUG
		printf("RSSI: %d\n", wifi_get_rssi());		// DEBUG: should not be here at all
#endif

		// start wifi scan timeout timer
		// hack to avoid wifi_station_scan() sometimes doesnt calling the callback
		os_timer_disarm(&wifi_scan_timeout_timer);
		os_timer_setfn(&wifi_scan_timeout_timer, (os_timer_func_t *)wifi_scan_timeout_timer_func, NULL);
		os_timer_arm(&wifi_scan_timeout_timer, WIFI_SCAN_TIMEOUT, 0);

		if (wifi_station_scan(NULL, wifi_scan_done_cb) == false) {
			// something went wrong, restart scanner
#ifdef DEBUG
			printf("wifi_station_scan() returned false, restarting scanner\n");
#endif
			wifi_scan_runnning = false;
//			led_pattern_a();	// DEBUG slow led blink to show if wifi_station_scan() returned false (indicates scanner restarting)
			wifi_start_scan(WIFI_SCAN_INTERVAL);
		}
		else {
//			led_pattern_b();	// DEBUG fast led blink to show if wifi_scan_done_cb() returned true (indicates wifi scanner running)
		}
//		printf("scan running\n");
	}
}

ICACHE_FLASH_ATTR
static void wifi_scan_timeout_timer_func(void *arg) {
#ifdef DEBUG
	printf ("\t-> %s()\n\r", __FUNCTION__);
	printf("scan timeout called\n");
#endif
//	wifi_set_channel(channel);	// restore channel number
	wifi_scan_runnning = false;
	os_timer_disarm(&wifi_scan_timeout_timer);
//	led_stop_pattern();	// DEBUG

	// start wifi scan timer again
	wifi_start_scan(WIFI_SCAN_INTERVAL);
}

ICACHE_FLASH_ATTR
void wifi_scan_done_cb(void *arg, STATUS status) {
	struct bss_info *info;
	bool switched_network = false;
	static uint8_t fallback_miss_count = 0;
#ifdef DEBUG
	uint8_t s;
#endif

	// If a scan was aborted mid-flight (e.g. by wifi_stop_scan or a timeout),
	// wifi_scan_runnning will be false. Abort immediately to prevent chaining.
	if (!wifi_scan_runnning) {
#ifdef DEBUG
		printf("wifi_scan_done_cb: Scan was aborted, breaking timer chain.\n\r");
#endif
		return;
	}

#ifdef DEBUG
	printf ("\t-> %s(%x, %d)\n\r", __FUNCTION__, arg == NULL ? 0 : (unsigned int)arg, status);
#endif
	wifi_present = false;
	wifi_fallback_present = false;

	// check if fallback network is present
	if ((arg != NULL) && (status == OK)) {
		info = (struct bss_info *)arg;

		while (info != NULL) {
			if ((info != NULL) && (info->ssid != NULL) &&
				(info->ssid_len == strlen(sys_cfg.sta_ssid)) &&
				(memcmp(info->ssid, sys_cfg.sta_ssid, info->ssid_len) == 0)) {
				wifi_present = true;
				channel = info->channel;
			}

			// Only flag fallback as present if we are NOT currently active as a fallback network.
			// This prevents nodes in fallback mode from connecting to each other in circular loops.
			if (!wifi_fallback_active) {
				if ((info != NULL) && (info->ssid != NULL) &&
					(info->ssid_len == strlen(STA_FALLBACK_SSID)) &&
					(memcmp(info->ssid, STA_FALLBACK_SSID, info->ssid_len) == 0)) {
					wifi_fallback_present = true;
				}
			}

//#ifdef DEBUG
//			printf("channel: %d, ssid: %s, bssid %02x:%02x:%02x:%02x:%02x:%02x, rssi: %d, freq_offset: %d, freqcal_val: %d\n\r", info->channel,
//				info->ssid,
//				info->bssid[0],
//				info->bssid[1],
//				info->bssid[2],
//				info->bssid[3],
//				info->bssid[4],
//				info->bssid[5],
//				info->rssi,
//				info->freq_offset,
//				info->freqcal_val
//			);
//#endif

			// handle sending scan results via mqtt
			if (wifi_scan_result_cb) {
				wifi_scan_result_cb(info);
			}

			info = info->next.stqe_next;
		}
		wifi_scan_result_cb_unregister();	// done sending via mqtt

		// Hysteresis and Scanner Back-off
		if (wifi_fallback_present) {
			fallback_miss_count = 0; // Reset miss counter when seen
			if (!wifi_fallback_last_present) {
				// First detection of fallback AP: switch to it and let the
				// normal GOT_IP callback establish the MQTT connection.
				wifi_fallback();
				led_pattern_a();
				switched_network = true;
				wifi_fallback_last_present = true;
			}
			else if (!wifi_fallback_mqtt_connected) {
				// Fallback AP is still visible, but MQTT has not successfully
				// connected. Retry the current layer instead of waiting for
				// the network watchdog.
				if (wifi_is_connected_to_fallback()) {
#ifdef DEBUG
					printf("fallback present but MQTT not connected - retrying MQTT\n");
#endif
					if (wifi_fallback_retry_cb) {
						wifi_fallback_retry_cb();
					}
				}
				else {
#ifdef DEBUG
					printf("fallback present but WiFi not connected - retrying fallback WiFi\n");
#endif
					wifi_fallback();
				}
				switched_network = true;
			}
		}
		else if (wifi_fallback_last_present) {
			fallback_miss_count++;
			// Only abort back to default if we miss the AP 3 scans in a row (15-20 seconds)
			if (fallback_miss_count >= 3) {
				wifi_default();
				led_stop_pattern();
				switched_network = true;
				wifi_fallback_last_present = false;
				fallback_miss_count = 0;
			}
		}

#ifdef DEBUG
		s = wifi_station_get_connect_status();
		printf("wifi present: %s\n", (wifi_present ? "yes" : "no"));
		printf("wifi fallback present: %s\n", (wifi_fallback_present ? "yes" : "no"));
		printf("wifi status: %s (%u)\n", (s == STATION_GOT_IP) ? "connected" : "not connected", s);
#endif
	}

//	wifi_set_channel(channel);	// restore channel number
	wifi_scan_runnning = false;
//	printf("scan done\n");
	os_timer_disarm(&wifi_scan_timeout_timer);
//	led_stop_pattern();	// DEBUG

	// start wifi scan timer again
	// If we just switched networks, give it 20 seconds to do DHCP/MQTT
	// before interrupting the radio with another scan!
	if (switched_network) {
		wifi_start_scan(WIFI_SCAN_INTERVAL_LONG);
	}
	else {
		wifi_start_scan(WIFI_SCAN_INTERVAL);
	}
}

ICACHE_FLASH_ATTR
void wifi_default() {
	struct station_config stationConf;

	wifi_fallback_active = false;
	wifi_fallback_mqtt_connected = false;

	// go back to saved network
#ifdef DEBUG
	printf("DEFAULT_SSID\r\n");
#endif
	my_auto_connect = false;		// handle_event_cb() based auto connect
	wifi_station_disconnect();
	if (sys_cfg.ap_enabled == true) {
		wifi_set_opmode_current(STATIONAP_MODE);
	}
	else {
		wifi_set_opmode_current(STATION_MODE);
	}
	memset(&stationConf, 0, sizeof(struct station_config));
	wifi_station_get_config(&stationConf);

	tfp_snprintf(stationConf.ssid, 32, "%s", sys_cfg.sta_ssid);
	tfp_snprintf(stationConf.password, 64, "%s", sys_cfg.sta_pwd);

	wifi_station_set_config_current(&stationConf);
	my_auto_connect = true;		// handle_event_cb() based auto connect
	radio_busy_connecting = true;
//	wifi_set_channel(channel);	// restore channel number
	wifi_station_connect();	// reconnect

	// start wifi rssi timer
	os_timer_disarm(&wifi_get_rssi_timer);
	os_timer_setfn(&wifi_get_rssi_timer, (os_timer_func_t *)wifi_get_rssi_timer_func, NULL);
	os_timer_arm(&wifi_get_rssi_timer, RSSI_CHECK_INTERVAL, 1);
}

ICACHE_FLASH_ATTR
void wifi_fallback() {
	struct station_config stationConf;

	wifi_fallback_active = true;
	wifi_fallback_mqtt_connected = false;

	// try fallback network
#ifdef DEBUG
	printf("FALLBACK_SSID\r\n");
#endif
	my_auto_connect = false;		// handle_event_cb() based auto connect
	wifi_station_disconnect();
	if (sys_cfg.ap_enabled == true) {
		wifi_set_opmode_current(STATIONAP_MODE);
	}
	else {
		wifi_set_opmode_current(STATION_MODE);
	}
	memset(&stationConf, 0, sizeof(struct station_config));
	wifi_station_get_config(&stationConf);

	tfp_snprintf(stationConf.ssid, 32, "%s", STA_FALLBACK_SSID);
	tfp_snprintf(stationConf.password, 64, "%s", STA_FALLBACK_PASS);

	wifi_station_set_config_current(&stationConf);

	my_auto_connect = true;		// handle_event_cb() based auto connect
	radio_busy_connecting = true;
	wifi_station_connect();	// reconnect
}

ICACHE_FLASH_ATTR
void wifi_connect(WifiCallback cb) {
	struct station_config stationConf;

	INFO("WIFI_INIT\r\n");
	wifi_set_opmode_current(NULL_MODE);

	if (sys_cfg.ap_enabled) {
		wifi_set_opmode_current(STATIONAP_MODE);
	}
	else {
		wifi_set_opmode_current(STATION_MODE);
	}

	wifi_cb = cb;

	memset(&stationConf, 0, sizeof(struct station_config));

	tfp_snprintf(stationConf.ssid, 32, "%s", sys_cfg.sta_ssid);
	tfp_snprintf(stationConf.password, 64, "%s", sys_cfg.sta_pwd);

	// Shut down all aggressive SDK internal reconnect loops on boot
	wifi_station_set_auto_connect(0);
	wifi_station_set_reconnect_policy(0);

	wifi_station_set_config(&stationConf);	// save to flash so it will reconnect at boot
	wifi_station_set_config_current(&stationConf);

	// start wifi scan timer
	wifi_start_scan(WIFI_SCAN_INTERVAL_LONG);	// longer time to let it connect to wifi first

	wifi_set_event_handler_cb(wifi_handle_event_cb);
	my_auto_connect = true;	// handle_event_cb() based auto connect
	radio_busy_connecting = true;

//	wifi_set_channel(channel);	// restore channel number
	wifi_station_connect();

	if (wifi_station_dhcpc_status() == DHCP_STOPPED) {
#ifdef DEBUG
		printf("starting dhcp client\n\r");
#endif
		wifi_station_dhcpc_set_maxtry(255);
		wifi_station_dhcpc_start();
	}

	// start wifi rssi timer
	os_timer_disarm(&wifi_get_rssi_timer);
	os_timer_setfn(&wifi_get_rssi_timer, (os_timer_func_t *)wifi_get_rssi_timer_func, NULL);
	os_timer_arm(&wifi_get_rssi_timer, RSSI_CHECK_INTERVAL, 1);

//	led_stop_pattern();
}

ICACHE_FLASH_ATTR
void wifi_softap_config(uint8_t* ssid, uint8_t* pass, uint8_t authmode) {
	struct softap_config ap_conf;

	wifi_softap_get_config(&ap_conf);

	memset(ap_conf.ssid, 0, sizeof(ap_conf.ssid));
	memset(ap_conf.password, 0, sizeof(ap_conf.password));
	tfp_snprintf(ap_conf.ssid, 32, "%s", ssid);
	tfp_snprintf(ap_conf.password, 64, "%s", pass);
	ap_conf.authmode = authmode;
	ap_conf.ssid_len = strlen((char*)ap_conf.ssid);
	ap_conf.beacon_interval = 100;
	ap_conf.channel = channel;
	ap_conf.max_connection = 8;
	ap_conf.ssid_hidden = 0;

	wifi_softap_set_config(&ap_conf);
}

ICACHE_FLASH_ATTR
void wifi_softap_ip_config(void) {
	struct ip_info info;
	struct dhcps_lease dhcp_lease;
	struct netif *nif;

	// find the netif of the AP (that with num != 0)
	for (nif = netif_list; nif != NULL && nif->num == 0; nif = nif->next) {
		// skip
	}
	if (nif == NULL) {
		return;
	}
	// if is not 1, set it to 1.
	// kind of a hack, but the Espressif-internals expect it like this (hardcoded 1).
	nif->num = 1;

	// configure AP dhcp
	wifi_softap_dhcps_stop();

	// if we have not got an ip set ap ip to default
	if (ap_network_addr.addr == 0) {
		UTILS_StrToIP(AP_NETWORK, &ap_network_addr);
	}
	// increment ap_network_addr if same as sta_network_addr
	if (ip_addr_cmp(&sta_network_addr, &ap_network_addr)) {
		ip4_addr3(&ap_network_addr) += 1;
	}

	// if we have not got a dns server set to default
	dns_ip = dns_getserver(0);
	if (dns_ip.addr == 0) {
		// Google's DNS as default, as long as we havn't got one from DHCP
		IP4_ADDR(&dns_ip, 8, 8, 8, 8);
	}
	dhcps_set_DNS(&dns_ip);
	espconn_dns_setserver(0, &dns_ip);
#ifdef DEBUG
	printf("sta net:" IPSTR ",ap net:" IPSTR ",dns:" IPSTR "\n", IP2STR(&sta_network_addr), IP2STR(&ap_network_addr), IP2STR(&dns_ip));
#endif

	info.ip = ap_network_addr;
	ip4_addr4(&info.ip) = 1;
	info.gw = info.ip;
	IP4_ADDR(&info.netmask, 255, 255, 255, 0);

	wifi_set_ip_info(nif->num, &info);

	dhcp_lease.start_ip = ap_network_addr;
	ip4_addr4(&dhcp_lease.start_ip) = 2;
	dhcp_lease.end_ip = ap_network_addr;
	ip4_addr4(&dhcp_lease.end_ip) = 254;
	wifi_softap_set_dhcps_lease(&dhcp_lease);

	wifi_softap_dhcps_start();
}

ICACHE_FLASH_ATTR
sint8_t wifi_get_rssi() {
	while (get_rssi_running == true) {
		// wait for lock
	}
	return rssi;
}

ICACHE_FLASH_ATTR
uint32_t wifi_get_status() {
	return wifi_default_status;
}

ICACHE_FLASH_ATTR
void wifi_start_scan(uint32_t interval) {
	uint64_t uptime;
#ifdef DEBUG
	printf ("\t-> %s(%s)\n\r", __FUNCTION__, (interval == WIFI_SCAN_INTERVAL) ? "WIFI_SCAN_INTERVAL" : "WIFI_SCAN_INTERVAL_LONG");
#endif
	// update network_quality before we scan
	// only ping once a minute
	uptime = get_uptime();
	if (last_uptime + 60 < uptime) {
		icmp_ping_mqtt_host();
		last_uptime = uptime;
	}

	// start wifi scan timer
	os_timer_disarm(&wifi_scan_timer);
	os_timer_setfn(&wifi_scan_timer, (os_timer_func_t *)wifi_scan_timer_func, NULL);
	os_timer_arm(&wifi_scan_timer, interval, 0);
}

ICACHE_FLASH_ATTR
void wifi_stop_scan() {
#ifdef DEBUG
	printf ("\t-> %s()\n\r", __FUNCTION__);
#endif
	// stop wifi scan timeout timer and wifi scan timer
	os_timer_disarm(&wifi_scan_timeout_timer);
	os_timer_disarm(&wifi_scan_timer);
	wifi_scan_runnning = false;
}

ICACHE_FLASH_ATTR
bool wifi_scan_is_running() {
	return wifi_scan_runnning;
}

ICACHE_FLASH_ATTR
bool wifi_fallback_is_present() {
	return wifi_fallback_present;
}

ICACHE_FLASH_ATTR
void wifi_fallback_force_reset_state() {
	// helper function to let watchdog reset the state of the wifi_fallback_*
	wifi_fallback_present = false;
	wifi_fallback_last_present = false;
	wifi_fallback_active = false;
	wifi_fallback_mqtt_connected = false;
}

ICACHE_FLASH_ATTR
void set_my_auto_connect(bool enabled) {
	my_auto_connect = enabled;
}

ICACHE_FLASH_ATTR
void wifi_destroy() {
	// only call this before restarting system_restart() to stop all timers
	wifi_stop_scan();
	os_timer_disarm(&wifi_get_rssi_timer);
	os_timer_disarm(&delayed_reconnect_timer);
	os_timer_disarm(&wifi_test_timeout_timer);
	os_timer_disarm(&wifi_test_start_timer);
}

ICACHE_FLASH_ATTR
void wifi_scan_result_cb_register(wifi_scan_result_event_cb_t cb) {
	wifi_scan_result_cb = cb;
}

ICACHE_FLASH_ATTR
void wifi_scan_result_cb_unregister() {
	wifi_scan_result_cb = NULL;
}

ICACHE_FLASH_ATTR
void wifi_set_fallback_retry_cb(WifiFallbackRetryCallback cb) {
	wifi_fallback_retry_cb = cb;
}

ICACHE_FLASH_ATTR
bool wifi_test_ssid_pwd(const char *ssid, const char *pwd, uint32_t stay_time_ms) {
	struct station_config current_conf;
	uint32_t hold_ms;

	memset(&current_conf, 0, sizeof(struct station_config));
	wifi_station_get_config(&current_conf);

	// If already testing or connected to this target SSID, update stay duration directly
	if ((wifi_test_ctx.is_testing || wifi_station_get_connect_status() == STATION_GOT_IP) &&
		strncmp((char*)current_conf.ssid, ssid, WIFI_TEST_SSID_MAX_LEN) == 0) {

#ifdef DEBUG
		INFO("Wi-Fi Test: Already connected/testing SSID '%s'. Updating stay duration to %u ms.\n", ssid, stay_time_ms);
#endif
		wifi_test_ctx.stay_time_ms = stay_time_ms;

		// Disarm the active timeout timer
		os_timer_disarm(&wifi_test_timeout_timer);
		// If connected, re-arm with the updated stay duration (minimum 5s)

		if (wifi_station_get_connect_status() == STATION_GOT_IP) {
			hold_ms = (stay_time_ms > 5000) ? stay_time_ms : 5000;
			os_timer_setfn(&wifi_test_timeout_timer, (os_timer_func_t *)wifi_test_timeout_timer_func, NULL);
			os_timer_arm(&wifi_test_timeout_timer, hold_ms, 0);
		}

		return true;
	}

	if (wifi_test_ctx.is_testing) {
		return false;
	}

	// Stop the background scanner from interfering with our test connection!
	wifi_stop_scan();

	memset(&wifi_test_ctx, 0, sizeof(wifi_test_ctx));

	strncpy(wifi_test_ctx.saved_ssid, (char*)current_conf.ssid, sizeof(wifi_test_ctx.saved_ssid) - 1);
	wifi_test_ctx.saved_ssid[sizeof(wifi_test_ctx.saved_ssid) - 1] = '\0';

	strncpy(wifi_test_ctx.saved_pwd, (char*)current_conf.password, sizeof(wifi_test_ctx.saved_pwd) - 1);
	wifi_test_ctx.saved_pwd[sizeof(wifi_test_ctx.saved_pwd) - 1] = '\0';

	strncpy(wifi_test_ctx.target_ssid, ssid, sizeof(wifi_test_ctx.target_ssid) - 1);
	wifi_test_ctx.target_ssid[sizeof(wifi_test_ctx.target_ssid) - 1] = '\0';

	if (pwd != NULL) {
		strncpy(wifi_test_ctx.target_pwd, pwd, sizeof(wifi_test_ctx.target_pwd) - 1);
		wifi_test_ctx.target_pwd[sizeof(wifi_test_ctx.target_pwd) - 1] = '\0';
	}

	wifi_test_ctx.test_result_status = 0; // Default to fail
	wifi_test_ctx.tested_rssi = 0;
	wifi_test_ctx.fail_reason = 255; // Default unknown/timeout
	wifi_test_ctx.attempt_time_ms = 0;
	wifi_test_ctx.stay_time_ms = stay_time_ms;
	wifi_test_ctx.is_testing = true;
	wifi_test_ctx.pending_report = false;

	// Arm a short delay timer to let MQTT send the QoS 2 PUBCOMP ACK!
	os_timer_disarm(&wifi_test_start_timer);
	os_timer_setfn(&wifi_test_start_timer, (os_timer_func_t *)wifi_test_start_timer_func, NULL);
	os_timer_arm(&wifi_test_start_timer, 5000, 0); // 5 seconds delay

	return true;
}

ICACHE_FLASH_ATTR
const char* wifi_get_reason_desc(uint8_t reason) {
	switch (reason) {
		case 0: return "none"; // Used when test is successful
		case REASON_UNSPECIFIED: return "unspecified";
		case REASON_AUTH_EXPIRE: return "auth_expire";
		case REASON_AUTH_LEAVE: return "auth_leave";
		case REASON_ASSOC_EXPIRE: return "assoc_expire";
		case REASON_ASSOC_TOOMANY: return "assoc_toomany";
		case REASON_NOT_AUTHED: return "not_authed";
		case REASON_NOT_ASSOCED: return "not_assoced";
		case REASON_ASSOC_LEAVE: return "assoc_leave";
		case REASON_ASSOC_NOT_AUTHED: return "assoc_not_authed";
		case REASON_DISASSOC_PWRCAP_BAD: return "disassoc_pwrcap_bad";
		case REASON_DISASSOC_SUPCHAN_BAD: return "disassoc_supchan_bad";
		case REASON_IE_INVALID: return "ie_invalid";
		case REASON_MIC_FAILURE: return "mic_failure";
		case REASON_4WAY_HANDSHAKE_TIMEOUT: return "4way_handshake_timeout";
		case REASON_GROUP_KEY_UPDATE_TIMEOUT: return "group_key_update_timeout";
		case REASON_IE_IN_4WAY_DIFFERS: return "ie_in_4way_differs";
		case REASON_GROUP_CIPHER_INVALID: return "group_cipher_invalid";
		case REASON_PAIRWISE_CIPHER_INVALID: return "pairwise_cipher_invalid";
		case REASON_AKMP_INVALID: return "akmp_invalid";
		case REASON_UNSUPP_RSN_IE_VERSION: return "unsupp_rsn_ie_version";
		case REASON_INVALID_RSN_IE_CAP: return "invalid_rsn_ie_cap";
		case REASON_802_1X_AUTH_FAILED: return "802_1x_auth_failed";
		case REASON_CIPHER_SUITE_REJECTED: return "cipher_suite_rejected";
		case REASON_BEACON_TIMEOUT: return "beacon_timeout";
		case REASON_NO_AP_FOUND: return "no_ap_found";
		case REASON_AUTH_FAIL: return "auth_fail";
		case REASON_ASSOC_FAIL: return "assoc_fail";
		case REASON_HANDSHAKE_TIMEOUT: return "handshake_timeout";
		case 255: return "timeout"; // Our custom timeout code
		default: return "unknown";
	}
}

#ifdef ENABLE_LED_OPTICAL
ICACHE_FLASH_ATTR
bool led_optical_log_wifi(void) {
	return led_optical_printf("%s %uB", wifi_get_reason_desc(wifi_get_status()), system_get_free_heap_size());
}
#endif

#ifdef DEBUG
ICACHE_FLASH_ATTR
void debug_print_wifi_ip() {
	struct netif *nif;

	for (nif = netif_list; nif != NULL; nif = nif->next) {
		printf("nif %c%c%d (mac: %02x:%02x:%02x:%02x:%02x:%02x): " IPSTR "%s%s\n",
			nif->name[0],
			nif->name[1],
			nif->num,
			nif->hwaddr[0],
			nif->hwaddr[1],
			nif->hwaddr[2],
			nif->hwaddr[3],
			nif->hwaddr[4],
			nif->hwaddr[5],
			IP2STR(&nif->ip_addr.addr),
			nif->dhcp != NULL ? ", dhcp enabled" : "",
			nif->num == netif_default->num ? ", default" : ""
		);
	}
}

ICACHE_FLASH_ATTR
void debug_print_wifi_config() {
	printf("ssid: %s, pass: %s\n\r", sys_cfg.sta_ssid, sys_cfg.sta_pwd);
}
#endif	// DEBUG
