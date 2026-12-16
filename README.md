# MeterLogger

MeterLogger is a custom daughterboard you can insert in Kamstrup Meters and get them to transmit their samples 
to a remote MQTT server.
MeterLogger is part of the [**Nabovarme**](https://github.com/nabovarme) organization.

Check out the [WIKI](https://github.com/nabovarme/MeterLogger/wiki) for more details!

## 🚀 Modern GUI-Based Flashing & Rebuilding

You no longer need local compilers, toolchains, or command-line flash utilities on your host machine. Building and flashing are now fully virtualized via Docker and executed directly from your web browser.

### How to Flash:
1. Navigate to the **Firmware Flash Tool** tab on your MeterLoggerWeb dashboard
2. Connect your ESP8266/MeterLogger board via USB.
3. Select your desired firmware profile from the search bar (tied directly to your meter serial).
4. Click **Flash Device**. Your browser will request access to the USB serial port via the **WebSerial API** and write the firmware directly at up to 1.5 Mbps.

### How to Rebuild Custom Firmware:
If you need custom parameters (e.g., turning an EN61107 meter into an Impulse meter or disabling Auto-Close):
1. Expand the **Custom Firmware Build Settings** panel.
2. Select your targets (e.g., Protocol, Valve overrides, debug flags).
3. Click **Rebuild Firmware**.
4. This dispatches an asynchronous build task to the Dockerized `firmware_builder` service on your host. Once compiled (usually < 30 seconds), the new image is indexed and immediately ready to be flashed in the selector above.

## Build details (old procedure)

To build and flash for KMP type meter (Multical 601):  
```
KEY=ef500c9268cf749016d26d6cbfaaf7bf make clean all flashall
```
 
To build and flash for EN61107, sub type Multical 66 C:  
```
EN61107=1 KEY=ef500c9268cf749016d26d6cbfaaf7bf make clean all flashall
```
 
To build and flash for EN61107, sub type Multical 66 B:  
```
MC_66B=1 KEY=ef500c9268cf749016d26d6cbfaaf7bf make clean all flashall
```
 
To build and flash for KMP/EN61107 type, forced as flow meter:  
```
FLOW_METER=1 KEY=ef500c9268cf749016d26d6cbfaaf7bf make clean all flashall
```
 
To build and flash for impulse-based electricity meter:  
```
IMPULSE=1 KEY=ef500c9268cf749016d26d6cbfaaf7bf make clean all flashall
```
 
To configure wireless network:  
```
SERIAL=9999999 KEY=ef500c9268cf749016d26d6cbfaaf7bf make wifisetup
```
 
**BUILD OPTIONS**  

DEBUG=1  
enable serial debugging  

DEBUG_NO_METER=1  
don't wait for meter to answer serial. Build for nodemcu board  

IMPULSE_DEV_BOARD=1  
build for nodemcu board  

DEBUG_SHORT_WEB_CONFIG_TIME=1  
don't wait for web config  

IMPULSE=1  
meter type is impulse-based (100 mS)  

EN61107=0  
meter type is KMP (Multical 601)  

EN61107=1  
meter type is EN61107, sub type Multical 66 C  

MC_66B=1  
meter type is EN61107, sub type Multical 66 B  

FLOW_METER=1  
meter is forced to run as a flow meter and close when volume is reached  

AUTO_CLOSE=1  
automatically check if energy is larger than the value set by open_until MQTT command  

DEBUG_STACK_TRACE=1  
Enable exception stack trace dump to flash at address STACK_TRACE_SEC * SPI_FLASH_SEC_SIZE (0x80000), STACK_TRACE_N bytes  

DISABLE_LED=1  
completely disable LED blinking routines and hardware setup while keeping API stub functions intact  

CURRENT_SENSE=1  
enable ACS725 AC current sensing on ADC and zero-current watchdog monitoring when triacs are open

NO_CRON=1  
disable cron stuff and save 2688 bytes of RAM. Reconfiguration is needed after changing this  

THERMO_NO=0  
thermo actuator is normally closed  

THERMO_NO=1  
thermo actuator is normally open  

THERMO_ON_AC_2  
thermo actuator connected on AC 2  

LED_ON_AC=1  
use LED to indicate AC state  

AC_TEST=1  
run a test pattern on AC out and blink LED  

SERIAL=9999999  
serial number for meter used for device's SSID: IMPULSE meters EL_9999999 and other Kamstrup meters KAM_9999999. Used in make wifisetup target and if DEBUG_NO_METER=1  

KEY=ef500c9268cf749016d26d6cbfaaf7bf  
master key for crypto, 16 bytes  
First 8 bytes hex encoded (ef500c9268cf7490) is Wi-Fi setup password. Master key is SHA256 hashed to 32 bytes and first 16 bytes is AES key and last 16 bytes is HMAC SHA256 key.

```
master key                            wifi key (first 16 bytes)
+--------------------------------+    +----------------+
|ef500c9268cf749016d26d6cbfaaf7bf| -> |ef500c9268cf7490| 
+--------------------------------+    +----------------+
                |
          [sha256 hash]
                |
                v
+----------------------------------------------------------------+
|89a5d4f82ad86bc9ec27427e246fd15481663afea8c463d93cc93c967c9b31be|
+----------------------------------------------------------------+
                |                                        |
aes key         v                   hmac sha256 key      v
+--------------------------------+  +--------------------------------+
|89a5d4f82ad86bc9ec27427e246fd154|  |81663afea8c463d93cc93c967c9b31be|
+--------------------------------+  +--------------------------------+

```

Crypto is applied on MQTT packages like this:
1) at 32 bytes offset in mqtt_message contains IV, 16 bytes random bytes used for AES128 CBC encryption.

2) cleartext (0-terminated) is AES128 CBC encrypted, with AES key and IV. Result is written to mqtt_message at 32 + 16 bytes offset (binary data not 0-terminated).

3) HMAC SHA256 checksum is calculated on topic + IV + encrypted data and written to first 32 bytes.

```
hmac sha256                                                       IV                               encrypted data
+----------------------------------------------------------------+--------------------------------+------------------------------------+
|b218d7ec2f7977c942b5bf16d535de3cb5f0e012638148e5a7fc6e09efe440a7|54cd3d04f024e7e5c4876248cc146c41|9616bb291182861b7a5ea238a0c267115...|
+--------------------------------------------------------------------------------------------------------------------------------------+


IV
+--------------------------------+
|54cd3d04f024e7e5c4876248cc146c41| 
+--------------------------------+

cleartext message (null terminated)
+-----------------------------------------------------------------------------------------------------------------+
|heap=21376&t1=23.61 C&t2=22.19 C&tdif=1.42 K&flow1=0 l/h&effect1=0.0 kW&hr=73327 h&v1=1321.27 m3&e1=56.726 MWh&\0|
+-----------------------------------------------------------------------------------------------------------------+

+

hmac sha256 key
```


## Flash Memory Map (1MB ESP07)

The firmware relies on a strict dual-ROM partition layout to support rBoot Over-The-Air (OTA) updates and a dedicated LittleFS/ESPFS webserver filesystem. It is critical that configuration blocks and crash logs do not overlap with executable ROM spaces.

| Start Address | End Address | Size (KB) | Purpose |
| :--- | :--- | :--- | :--- |
| `0x00000` | `0x00FFF` | 4 KB | **rBoot Bootloader** (`rboot.bin`) |
| `0x01000` | `0x01FFF` | 4 KB | **rBoot Configuration** (`blank.bin`) |
| `0x02000` | `0x75FFF` | 464 KB | **ROM 0** (`user1.bin` / Primary Firmware Slot) |
| `0x76000` | `0x7BFFF` | 24 KB | **System Configuration** (`CFG_LOCATION` / Wi-Fi credentials & states) |
| `0x7C000` | `0x81FFF` | 24 KB | **Web UI Filesystem** (`webpages.espfs` / HTML/CSS/JS assets) |
| `0x82000` | `0xF7FFF` | 472 KB | **ROM 1** (`user2.bin` / Secondary OTA Firmware Slot) |
| `0xF8000` | `0xFBFFF` | 16 KB | **Stack Trace Crash Log** (`STACK_TRACE_SEC` / Exception Handler dumps) |
| `0xFC000` | `0xFDFFF` | 8 KB | **ESP8266 System Init Data** (`esp_init_data_default_112th_byte_0x03.bin`) |
| `0xFE000` | `0xFFFFF` | 8 KB | **System Blank** (`blank.bin`) |

*Note: The `STACK_TRACE_SEC` must be strictly set to `0xF8` in `user_config.h` to prevent the crash logger from corrupting ROM 1 or the web filesystem during exception handling.*


**MQTT format for messages sent _to_ meter**  

| Topic                                               | Message                                                                                                                                            |
| :-------------------------------------------------- | :------------------------------------------------------------------------------------------------------------------------------------------------- |
| /config/v2/9999999/[unix time]/open_until           | [kWh when meter should close (only write to flash if changed and not negative value)]                                                              |
| /config/v2/9999999/[unix time]/open_until_delta     | [[kWh when meter should close as delta (only write to flash if changed and not negative value)]                                                    |
| /config/v2/9999999/[unix time]/set_cron             | minute=30&hour=*&day_of_month=*&month=*&day_of_week=*&command=[open\|close\|set_ssid_pwd...\|clear_cron]                                           |
| /config/v2/9999999/[unix time]/read_stack_trace     | [offset=0] Requests a chunk of the saved exception handler crash log.                                                                              |
| /config/v2/9999999/[unix time]/set_ssid             | [ssid]                                                                                                                                             |
| /config/v2/9999999/[unix time]/set_pwd              | [pwd]                                                                                                                                              |
| /config/v2/9999999/[unix time]/set_ssid_pwd         | [ssid=name&pwd=secret]                                                                                                                             |
| /config/v2/9999999/[unix time]/test_ssid_pwd        | [ssid=name&pwd=secret&stay=seconds]                                                                                                                |
| /config/v2/9999999/[unix time]/set_ap_mesh_pwd      | [pwd]                                                                                                                                              |
| /config/v2/9999999/[unix time]/start_fallback_ap    | [seconds] temporarily broadcasts the fallback rescue network (no flash write)                                                                      |
| /config/v2/9999999/[unix time]/ota_update           | [url=http://domain.com/api&version=20261013_001000&sha256_user1=<64-char_hex_hash>&sha256_user2=<64-char_hex_hash>] (all optional; meter selects correct hash based on target slot) OR [action=confirm] (permanently commits) |
| /config/v2/9999999/[unix time]/set_key              | [key=new_32_char_hex_key]                                                                                                                          |
| /config/v2/9999999/[unix time]/set_mqtt_host        | [MQTT hostname, e.g. nabovarme.meterlogger.net; saved to flash and device restarts after replying]                                                 |
| &nbsp;                                              | &nbsp;                                                                                                                                             |
| /config/v2/9999999/[unix time]/ping                 |                                                                                                                                                    |
| /config/v2/9999999/[unix time]/open                 |                                                                                                                                                    |
| /config/v2/9999999/[unix time]/close                |                                                                                                                                                    |
| /config/v2/9999999/[unix time]/status               |                                                                                                                                                    |
| /config/v2/9999999/[unix time]/ac_current           | *(requires `CURRENT_SENSE=1`)*                                                                                                                     |
| /config/v2/9999999/[unix time]/ac_power             | *(requires `CURRENT_SENSE=1`)*                                                                                                                     |
| /config/v2/9999999/[unix time]/cron                 |                                                                                                                                                    |
| /config/v2/9999999/[unix time]/clear_cron           |                                                                                                                                                    |
| /config/v2/9999999/[unix time]/version              |                                                                                                                                                    |
| /config/v2/9999999/[unix time]/uptime               |                                                                                                                                                    |
| /config/v2/9999999/[unix time]/rssi                 |                                                                                                                                                    |
| /config/v2/9999999/[unix time]/ssid                 |                                                                                                                                                    |
| /config/v2/9999999/[unix time]/scan                 |                                                                                                                                                    |
| /config/v2/9999999/[unix time]/wifi_status          |                                                                                                                                                    |
| /config/v2/9999999/[unix time]/start_ap             |                                                                                                                                                    |
| /config/v2/9999999/[unix time]/stop_ap              |                                                                                                                                                    |
| /config/v2/9999999/[unix time]/fallback_status      |                                                                                                                                                    |
| /config/v2/9999999/[unix time]/ap_status            |                                                                                                                                                    |
| /config/v2/9999999/[unix time]/reconnect            |                                                                                                                                                    |
| /config/v2/9999999/[unix time]/disconnect_count     |                                                                                                                                                    |
| /config/v2/9999999/[unix time]/network_quality      |                                                                                                                                                    |
| /config/v2/9999999/[unix time]/mem                  |                                                                                                                                                    |
| /config/v2/9999999/[unix time]/chip_id              |                                                                                                                                                    |
| /config/v2/9999999/[unix time]/flash_id             |                                                                                                                                                    |
| /config/v2/9999999/[unix time]/flash_size           |                                                                                                                                                    |
| /config/v2/9999999/[unix time]/crypto               |                                                                                                                                                    |
| /config/v2/9999999/[unix time]/reset_reason         |                                                                                                                                                    |
| /config/v2/9999999/[unix time]/restart              |                                                                                                                                                    |

**MQTT format for messages sent _from_ meter**  

| Topic | Message |
| :--- | :--- |
| /sample/v2/9999999/[unix time]                      | heap=20000&t1=25.00 C&t2=15.00 C&tdif=10.00 K&flow1=0 l/h&effect1=0.0 kW&hr=0 h&v1=0.00 m3&e1=0 kWh&                                               |
| /cron/v2/9999999/[unix time]                        | [number of active cron jobs]                                                                                                                       |
| /ping/v2/9999999/[unix time]                        |                                                                                                                                                    |
| /version/v2/9999999/[unix time]                     | [sdk version]-[git version]-[lwip version]-[hardware model]                                                                                        |
| /open/v2/9999999/[unix time]                        | [open\|close]                                                                                                                                      |
| /close/v2/9999999/[unix time]                       | [open\|close]                                                                                                                                      |
| /status/v2/9999999/[unix time]                      | [open\|close]                                                                                                                                      |
| /ac_current/v2/9999999/[unix time]                  | [measured 50 Hz AC RMS current, e.g. `0.009 A`] *(requires `CURRENT_SENSE=1`)*                                                                     |
| /ac_power/v2/9999999/[unix time]                    | [calculated AC power at 230 V nominal, e.g. `2.1 W`] *(requires `CURRENT_SENSE=1`)*                                                                |
| /ac_current_baseline/v2/9999999/[unix time]         | `current=[0.0017 A]&power=[0.40 W]` calibrated unloaded baseline at startup and daily with random jitter *(requires `CURRENT_SENSE=1`)*          |
| /ac_current_watchdog/v2/9999999/[unix time]         | `error=zero_current&current=[0.002 A]&power=[0.5 W]&thermo=[0\|1]` on open-load/blown-fuse fault; `error=ok&current=[0.009 A]&power=[2.1 W]&thermo=[0\|1]` on recovery *(requires `CURRENT_SENSE=1`)* |
| /open_until/v2/9999999/[unix time]                  | [kWh when meter should close]                                                                                                                      |
| /open_until_delta/v2/9999999/[unix time]            | [kWh when meter should close]                                                                                                                      |
| /uptime/v2/9999999/[unix time]                      | [uptime in seconds]                                                                                                                                |
| /stack_trace_result/v2/9999999/[unix time]          | [offset=0&data=Stack%20dump%3A%0A...] URL-escaped block of the recorded stack trace. Returns empty data if end of log is reached.                  |
| /rssi/v2/9999999/[unix time]                        | [rssi of the wifi it is connected to (in dBm, 31 if fail)]                                                                                         |
| /ssid/v2/9999999/[unix time]                        | [ssid of the wifi it is connected to]                                                                                                              |
| /set_ssid/v2/9999999/[unix time]                    | [ssid of the wifi it is set to connect to]                                                                                                         |
| /set_pwd/v2/9999999/[unix time]                     | [password for the wifi it is set to connect to]                                                                                                    |
| /set_ssid_pwd/v2/9999999/[unix time]                | ssid=[name]&pwd=[secret]                                                                                                                           |
| /test_ssid_pwd/v2/9999999/[unix time]               | ssid=[name]&pwd=[secret]&stay=[seconds]                                                                                                            |
| /test_ssid_pwd_result/v2/9999999/[unix time]        | [status=ok&ssid=the_ssid&rssi=-62&reason=none&time_ms=3100] (or status=failed&ssid=the_ssid&rssi=0&reason=4way_handshake_timeout&time_ms=15000)    |
| /set_ap_mesh_pwd/v2/9999999/[unix time]             | [password for the mesh-[serial] itself]                                                                                                            |
| /scan/v2/9999999/[unix time]                        | [empty reply to acknowledge scan command]                                                                                                          |
| /scan_result/v2/9999999/[unix time]                 | [ssid=Loppen Public&bssid=xx:xx:xx:xx:xx:xx&rssi=-51&channel=11&auth_mode=...&pairwise_cipher=...&group_cipher=...&phy_11b=...&phy_11g=...&phy_11n=...&wps=...] |
| /start_fallback_ap/v2/9999999/[unix time]           | [seconds] immediate parameter echo                                                                                                                 |
| /fallback_status/v2/9999999/[unix time]             | [active\|inactive]                                                                                                                                 |
| /wifi_status/v2/9999999/[unix time]                 | [connected|<disconnect_reason_string>] (e.g., connected, no_ap_found, auth_expire)                                                                 |
| /ap_status/v2/9999999/[unix time]                   | [started\|stopped]                                                                                                                                 |
| /disconnect_count/v2/9999999/[unix time]            | [number of disconnects]                                                                                                                            |
| /network_quality/v2/9999999/[unix time]             | ping_response_time=[2.000 mS\|unknown]&ping_average_packet_loss=[0.00%\|unknown]&disconnect_count=[0]                                              |
| /cnx_csa_fn_called/v2/9999999/[unix time]           | count=[number of intercepted CSA calls]                                                                                                            |
| /flash_error/v2/9999999/[unix time]                 | calculated_crc=[0x...]&saved_crc=[0x...]                                                                                                           |
| /mem/v2/9999999/[unix time]                         | heap=9672                                                                                                                                          |
| /flash_id/v2/9999999/[unix time]                    | 0x164020                                                                                                                                           |
| /flash_size/v2/9999999/[unix time]                  | 4096 kB                                                                                                                                            |
| /reset_reason/v2/9999999/[unix time]                | reason=[int]&exccause=[int]&epc1=[0x...]&epc2=[0x...]&epc3=[0x...]&excvaddr=[0x...]&depc=[0x...]                                                   |
| /restart/v2/9999999/[unix time]                     |                                                                                                                                                    |
| /ota_update/v2/9999999/[unix time]                  | [status=started&target_rom=1\|2] (Progress: status=flashing_10%..90%. Success: status=success&target_rom=1\|2, status=restarting_in_22s, status=self_test_passed_committed, status=already_committed. Errors: status=error\_...) |
| /set_key/v2/9999999/[unix time]                     | [status=ok (or status=error_invalid_key)]                                                                                                          |
| /set_mqtt_host/v2/9999999/[unix time]               | [status=ok (or status=error_invalid_host)]                                                                                                         |

**Secure OTA Updates with Dual SHA-256 Validation:**  
The OTA (Over-The-Air) firmware update process now features streaming cryptographic verification to prevent corrupted downloads from soft-bricking the device. Because the ESP8266 rBoot bootloader requires two separate memory slots, user1.bin and user2.bin are compiled with different memory layouts and consequently have completely different SHA-256 hashes.

To ensure safety without requiring the server to track which slot the meter is currently using, the MQTT RPC payload accepts both hashes (sha256_user1 and sha256_user2). As the meter streams the HTTP download into flash, it calculates the SHA-256 hash on the fly. Before switching the boot slot, it verifies the downloaded file against both provided hashes. If the checksum does not match, the update is aborted, an error is reported over MQTT, and the device safely reboots into the existing valid firmware.

**Note on Wi-Fi Test Reason Codes:**  
The `reason` field in the `/test_ssid_pwd_result` payload maps to ESP8266 SDK disconnect codes. The most common are:
* **none**: Success (No error)
* **4way_handshake_timeout**: Wrong Password 
* **no_ap_found**: Network Not Found / Out of Range
* **auth_expire**: AP Rejected Authentication 
* **timeout**: Custom code for internal timeout (Test took longer than 15 seconds)
