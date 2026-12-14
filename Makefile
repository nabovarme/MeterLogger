ESPTOOL_CHIP ?= esp8266

# Define OTA flag (defaults to 0 / Factory Build)
OTA ?= 0

ifeq ($(OTA), 1)
	BUILD_BASE = build_ota
	FW_BASE = firmware_ota
else
	BUILD_BASE = build
	FW_BASE = firmware
endif

RELEASE_BASE = release
ESPTOOL = python3 -m esptool

# name for the target project
TARGET		= app

# rboot Linker scripts (Place rom0.ld and rom1.ld in your project's ld/ folder)
LD_SCRIPT_SLOT0 = ld/rom0.ld
LD_SCRIPT_SLOT1 = ld/rom1.ld

# Output rboot OTA Binaries
USER1_BIN = $(FW_BASE)/user1.bin
USER2_BIN = $(FW_BASE)/user2.bin

# EspFS sector placed between Slot 0 (500KB) and Slot 1 (500KB)
ESPFS	= 0x7C000

# Append -DESPFS_POS to CFLAGS:
CFLAGS += -DESPFS_POS=$(ESPFS)

FLAVOR ?= release

# Base Git version string
GIT_VERSION_RAW := $(shell git rev-parse --abbrev-ref HEAD)-$(shell git rev-list HEAD --count)-$(shell git describe --abbrev=4 --dirty --always)

# Fallback GIT_VERSION for standard builds (no UNIQUE_DIR unless explicitly passed)
GIT_VERSION ?= $(if $(UNIQUE_DIR),$(GIT_VERSION_RAW)-$(UNIQUE_DIR),$(GIT_VERSION_RAW))

# For OTA=1, clear the keys so they aren't transmitted over Wi-Fi. (Device reads from flash)
ifeq ($(OTA), 1)
	CUSTOM_KEY = "{ 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 }"
	CUSTOM_AP_PASSWORD = ""
else
	CUSTOM_KEY = $(shell perl -e 'my $$key = qq[$(KEY)]; print(q["{ ] . join(q[, ], (map(qq[0x$$_], $$key =~ /(..)/g))) . q[ }"])')
	CUSTOM_AP_PASSWORD = $(shell perl -e 'print substr(qq[$(KEY)], 0, 16)')
endif

#############################################################
# Linux Build Environment Configuration
#
SDK_BASE ?= $(HOME)/esp8266/esp-open-sdk/sdk

CCFLAGS += -Os -ffunction-sections -fdata-sections -fno-jump-tables
AR = xtensa-lx106-elf-ar
AS = xtensa-lx106-elf-as
CC = xtensa-lx106-elf-gcc
LD = xtensa-lx106-elf-gcc
NM = xtensa-lx106-elf-nm
CPP = xtensa-lx106-elf-cpp
OBJCOPY = xtensa-lx106-elf-objcopy
OBJDUMP = xtensa-lx106-elf-objdump
SIZE = xtensa-lx106-elf-size
#############################################################

GIT_LWIP_VERSION := $(shell cd $(SDK_BASE)/../esp-open-lwip ; git rev-parse --abbrev-ref HEAD)-$(shell cd $(SDK_BASE)/../esp-open-lwip ; git rev-list HEAD --count)-$(shell cd $(SDK_BASE)/../esp-open-lwip ; git describe --abbrev=4 --dirty --always)

# which modules (subdirectories) of the project to include in compiling
MODULES			= driver mqtt modules user user/crypto rboot
EXTRA_INCDIR	= . \
				include \
				rboot \
				lib/heatshrink \
				user/crypto \
				user/kamstrup \
				user/61107 \
				$(SDK_BASE)/../include \
				$(SDK_BASE)/../lx106-hal/include \
				$(SDK_BASE)/../esp-open-lwip/include

# libraries used in this project, mainly provided by the SDK
LIBS			= main net80211 wpa pp phy hal ssl lwip_open gcc c

# compiler flags using during compilation of source files
CFLAGS			+= -Os -Wpointer-arith -Wundef -Wall -Wno-pointer-sign -Wno-comment -Wno-switch -Wno-unknown-pragmas -Wl,-EL -fno-inline-functions -nostdlib -mlongcalls -mtext-section-literals -D__ets__ -DICACHE_FLASH -DVERSION=\"$(GIT_VERSION)\" -DLWIP_VERSION=\"$(GIT_LWIP_VERSION)\" -DECB=0 -DKEY=$(CUSTOM_KEY) -DAP_PASSWORD=\"$(CUSTOM_AP_PASSWORD)\" -mforce-l32 -DCONFIG_ENABLE_IRAM_MEMORY=1 -DLWIP_OPEN_SRC

CFLAGS += -DBOOT_RTC_ENABLED

# linker flags used to generate the main object file
LDFLAGS =	-nostdlib -Wl,--no-check-sections -u call_user_start -Wl,-static \
			-Wl,-Map,app.map -Wl,--cref -Wl,--gc-sections \
			-Wl,--wrap=cnx_csa_fn \
			-Wl,--wrap=system_get_sdk_version \
			-Wl,--wrap=wifi_station_scan \
			-Lld -L$(SDK_BASE)/ld

ifeq ($(FLAVOR),debug)
    CFLAGS += -g -O2
    LDFLAGS += -g -O2
endif

ifeq ($(FLAVOR),release)
    CFLAGS += -O2 -g
    LDFLAGS += -O2 -g
endif

ifeq ($(DEBUG), 1)
    CFLAGS += -DDEBUG
    CFLAGS += -DDEBUG -DPRINTF_DEBUG
endif

# Define OTA_FW only when building secondary OTA packages
ifeq ($(OTA), 1)
    CFLAGS += -DOTA_FW
endif

ifdef SERIAL
    CFLAGS += -DDEFAULT_METER_SERIAL=\"$(SERIAL)\"
else
    SERIAL = 9999999
    CFLAGS += -DDEFAULT_METER_SERIAL=\"$(SERIAL)\"
endif

ifeq ($(DEBUG_NO_METER), 1)
    CFLAGS += -DDEBUG_NO_METER
endif

ifeq ($(DEBUG_SHORT_WEB_CONFIG_TIME), 1)
    CFLAGS += -DDEBUG_SHORT_WEB_CONFIG_TIME
endif

ifneq ($(DEBUG_STACK_TRACE), 0)
    CFLAGS += -DDEBUG_STACK_TRACE
endif

ifeq ($(MC_66B), 1)
    EN61107 = 1
	CFLAGS += -DMC_66B -DEN61107
endif

ifeq ($(FLOW_METER), 1)
	CFLAGS += -DFLOW_METER
endif

ifeq ($(EN61107), 1)
    CFLAGS += -DEN61107
    MODULES += user/en61107 user/cron user/ac
    WIFI_SSID = "KAM_$(SERIAL)"
else
    CFLAGS += -DKMP
    MODULES += user/kamstrup user/cron user/ac
    WIFI_SSID = "KAM_$(SERIAL)"
endif

ifneq ($(AUTO_CLOSE), 0)
    CFLAGS += -DAUTO_CLOSE=1
endif

ifeq ($(NO_CRON), 1)
    CFLAGS += -DNO_CRON=1
endif

ifeq ($(THERMO_NO), 1)
    CFLAGS += -DTHERMO_NO
endif

ifeq ($(THERMO_ON_AC_2), 1)
    CFLAGS += -DTHERMO_ON_AC_2
endif

ifeq ($(LED_ON_AC), 1)
    CFLAGS += -DLED_ON_AC
endif

ifeq ($(AC_TEST), 1)
    CFLAGS += -DLED_ON_AC -DAC_TEST
endif

# Option to completely disable LED logic at compile time while preserving stubs
ifeq ($(DISABLE_LED), 1)
	CFLAGS += -DDISABLE_LED
endif

ifeq ($(DEBUG_SERIAL), 1)
	CFLAGS += -DDEBUG_SERIAL
endif

# Option to enable optical LED telemetry on GPIO2
ifeq ($(ENABLE_LED_OPTICAL), 1)
	CFLAGS += -DENABLE_LED_OPTICAL
endif

# Option to enable ACS725 AC current sensing and zero-current watchdog
ifeq ($(CURRENT_SENSE), 1)
	CFLAGS += -DCURRENT_SENSE
	LIBS += m
endif

# various paths from the SDK used in this project
SDK_LIBDIR	= lib
SDK_LDDIR	= ld
SDK_INCDIR	= include include/json

####
#### no user configurable options below here
####
FW_TOOL		?= $(ESPTOOL)
SRC_DIR		:= $(MODULES)
BUILD_DIR	:= $(addprefix $(BUILD_BASE)/,$(MODULES))

SDK_LIBDIR	:= $(addprefix $(SDK_BASE)/,$(SDK_LIBDIR))
SDK_INCDIR	:= $(addprefix -I$(SDK_BASE)/,$(SDK_INCDIR))

AS_SRC		:= $(foreach sdir,$(SRC_DIR),$(wildcard $(sdir)/*.S))
C_SRC		:= $(foreach sdir,$(SRC_DIR),$(wildcard $(sdir)/*.c))
AS_OBJ		:= $(patsubst %.S,%.o,$(AS_SRC))
C_OBJ		:= $(patsubst %.c,%.o,$(C_SRC))
OBJ			:= $(patsubst %.o,$(BUILD_BASE)/%.o,$(AS_OBJ) $(C_OBJ))
LIBS		:= $(addprefix -l,$(LIBS))
APP_AR		:= $(addprefix $(BUILD_BASE)/,$(TARGET)_app.a)

TARGET_OUT_SLOT0 := $(addprefix $(BUILD_BASE)/,$(TARGET)_slot0.out)
TARGET_OUT_SLOT1 := $(addprefix $(BUILD_BASE)/,$(TARGET)_slot1.out)

INCDIR	:= $(addprefix -I,$(SRC_DIR))
EXTRA_INCDIR	:= $(addprefix -I,$(EXTRA_INCDIR))
MODULE_INCDIR	:= $(addsuffix /include,$(INCDIR))

V ?= $(VERBOSE)
ifeq ("$(V)","1")
Q :=
vecho := @true
else
Q := @
vecho := @echo
endif

vpath %.S $(SRC_DIR)
vpath %.c $(SRC_DIR)

define compile-objects
$1/%.o: %.S | checkdirs
	$(vecho) "ASM $$<"
	$(Q) $(CC) $(INCDIR) $(MODULE_INCDIR) $(EXTRA_INCDIR) $(SDK_INCDIR) $(CFLAGS) -D__ASSEMBLER__ -c $$< -o $$@
$1/%.o: %.c | checkdirs
	$(vecho) "CC $$<"
	$(Q) $(CC) $(INCDIR) $(MODULE_INCDIR) $(EXTRA_INCDIR) $(SDK_INCDIR) $(CFLAGS)  -c $$< -o $$@
endef

.PHONY: all checkdirs clean ota_bins release custom_release size objdump rebuild

all: release

ota_bins: $(USER1_BIN) $(USER2_BIN)
	$(vecho) "rboot OTA Slot 0 (user1.bin) and Slot 1 (user2.bin) compiled successfully."

$(TARGET_OUT_SLOT0): $(APP_AR)
	$(vecho) "LD $@ (Slot 0)"
	$(Q) $(LD) -L$(SDK_LIBDIR) -T$(LD_SCRIPT_SLOT0) $(LDFLAGS) -Wl,--start-group $(LIBS) $(APP_AR) -Wl,--end-group -o $@

$(USER1_BIN): $(TARGET_OUT_SLOT0)
	$(vecho) "FW $@"
	$(Q) $(ESPTOOL) elf2image --version=2 -o $@ $<

$(TARGET_OUT_SLOT1): $(APP_AR)
	$(vecho) "LD $@ (Slot 1)"
	$(Q) $(LD) -L$(SDK_LIBDIR) -T$(LD_SCRIPT_SLOT1) $(LDFLAGS) -Wl,--start-group $(LIBS) $(APP_AR) -Wl,--end-group -o $@

$(USER2_BIN): $(TARGET_OUT_SLOT1)
	$(vecho) "FW $@"
	$(Q) $(ESPTOOL) elf2image --version=2 -o $@ $<

$(APP_AR): $(OBJ)
	$(vecho) "AR $@"
	$(Q) $(AR) cru $@ $^

checkdirs: $(BUILD_DIR) $(FW_BASE)

$(BUILD_DIR):
	$(Q) mkdir -p $@

$(FW_BASE):
	$(Q) mkdir -p $@

release:
	$(vecho) "--- 1/3: Building Factory Firmware (with embedded keys) ---"
	$(Q) $(MAKE) ota_bins webpages.espfs OTA=0
	$(vecho) "--- 2/3: Building OTA Firmware (generic / no keys) ---"
	$(Q) $(MAKE) ota_bins OTA=1
	$(vecho) "--- 3/3: Packaging Release for $(SERIAL) ---"
	$(Q) mkdir -p $(RELEASE_BASE)/$(SERIAL)
	$(Q) cp rboot/rboot.bin $(RELEASE_BASE)/$(SERIAL)/rboot.bin
	$(Q) cp firmware/user1.bin $(RELEASE_BASE)/$(SERIAL)/user1.bin
	$(Q) cp firmware/user2.bin $(RELEASE_BASE)/$(SERIAL)/user2.bin
	$(Q) cp firmware_ota/user1.bin $(RELEASE_BASE)/$(SERIAL)/user1.ota.bin
	$(Q) cp firmware_ota/user2.bin $(RELEASE_BASE)/$(SERIAL)/user2.ota.bin
	$(Q) cp webpages.espfs $(RELEASE_BASE)/$(SERIAL)/webpages.espfs
	$(Q) cp firmware/esp_init_data_default_112th_byte_0x03.bin $(RELEASE_BASE)/$(SERIAL)/esp_init_data_default_112th_byte_0x03.bin
	$(Q) cp firmware/blank.bin $(RELEASE_BASE)/$(SERIAL)/blank.bin
	$(vecho) "--- Generating SHA-256 Checksum Files ---"
	$(Q) sha256sum $(RELEASE_BASE)/$(SERIAL)/user1.bin > $(RELEASE_BASE)/$(SERIAL)/user1.bin.sha256
	$(Q) sha256sum $(RELEASE_BASE)/$(SERIAL)/user2.bin > $(RELEASE_BASE)/$(SERIAL)/user2.bin.sha256
	$(Q) sha256sum $(RELEASE_BASE)/$(SERIAL)/user1.ota.bin > $(RELEASE_BASE)/$(SERIAL)/user1.ota.bin.sha256
	$(Q) sha256sum $(RELEASE_BASE)/$(SERIAL)/user2.ota.bin > $(RELEASE_BASE)/$(SERIAL)/user2.ota.bin.sha256
	$(vecho) "Release populated in $(RELEASE_BASE)/$(SERIAL)/ successfully."

# Target-specific variables for custom_release
custom_release: UNIQUE_DIR ?= $(shell date +%Y%m%d_%H%M%S)
custom_release: GIT_VERSION = $(GIT_VERSION_RAW)-$(UNIQUE_DIR)
custom_release:
	$(vecho) "--- 1/3: Building Factory Firmware for $(SERIAL) ---"
	$(Q) $(MAKE) ota_bins webpages.espfs OTA=0 GIT_VERSION="$(GIT_VERSION)"
	$(vecho) "--- 2/3: Building OTA Firmware for $(SERIAL) ---"
	$(Q) $(MAKE) ota_bins OTA=1 GIT_VERSION="$(GIT_VERSION)"
	$(vecho) "--- 3/3: Packaging Release for $(SERIAL) in $(RELEASE_BASE)/$(SERIAL)/$(UNIQUE_DIR) ---"
	$(Q) mkdir -p $(RELEASE_BASE)/$(SERIAL)/$(UNIQUE_DIR)
	$(Q) cp rboot/rboot.bin $(RELEASE_BASE)/$(SERIAL)/$(UNIQUE_DIR)/rboot.bin
	$(Q) cp firmware/user1.bin $(RELEASE_BASE)/$(SERIAL)/$(UNIQUE_DIR)/user1.bin
	$(Q) cp firmware/user2.bin $(RELEASE_BASE)/$(SERIAL)/$(UNIQUE_DIR)/user2.bin
	$(Q) cp firmware_ota/user1.bin $(RELEASE_BASE)/$(SERIAL)/$(UNIQUE_DIR)/user1.ota.bin
	$(Q) cp firmware_ota/user2.bin $(RELEASE_BASE)/$(SERIAL)/$(UNIQUE_DIR)/user2.ota.bin
	$(Q) cp webpages.espfs $(RELEASE_BASE)/$(SERIAL)/$(UNIQUE_DIR)/webpages.espfs
	$(Q) cp firmware/esp_init_data_default_112th_byte_0x03.bin $(RELEASE_BASE)/$(SERIAL)/$(UNIQUE_DIR)/esp_init_data_default_112th_byte_0x03.bin
	$(Q) cp firmware/blank.bin $(RELEASE_BASE)/$(SERIAL)/$(UNIQUE_DIR)/blank.bin
	$(vecho) "--- Generating SHA-256 Checksum Files ---"
	$(Q) sha256sum $(RELEASE_BASE)/$(SERIAL)/$(UNIQUE_DIR)/user1.bin > $(RELEASE_BASE)/$(SERIAL)/$(UNIQUE_DIR)/user1.bin.sha256
	$(Q) sha256sum $(RELEASE_BASE)/$(SERIAL)/$(UNIQUE_DIR)/user2.bin > $(RELEASE_BASE)/$(SERIAL)/$(UNIQUE_DIR)/user2.bin.sha256
	$(Q) sha256sum $(RELEASE_BASE)/$(SERIAL)/$(UNIQUE_DIR)/user1.ota.bin > $(RELEASE_BASE)/$(SERIAL)/$(UNIQUE_DIR)/user1.ota.bin.sha256
	$(Q) sha256sum $(RELEASE_BASE)/$(SERIAL)/$(UNIQUE_DIR)/user2.ota.bin > $(RELEASE_BASE)/$(SERIAL)/$(UNIQUE_DIR)/user2.ota.bin.sha256
	$(vecho) "Release packaged in $(RELEASE_BASE)/$(SERIAL)/$(UNIQUE_DIR) successfully."
	$(Q) if [ -d /firmware ]; then \
		mkdir -p /firmware/$(SERIAL); \
		cp -a $(RELEASE_BASE)/$(SERIAL)/$(UNIQUE_DIR) /firmware/$(SERIAL)/; \
		echo "Release copied to /firmware/$(SERIAL)/$(UNIQUE_DIR)/"; \
	fi
	@echo "--------------------------------------------------------------------------------"
	@echo "OTA Upgrade Notice:"
	@echo "This firmware can be flashed OTA via MQTT RPC for meter serial: $(SERIAL)"
	@echo "Function: ota_upgrade"
	@echo "Payload: version=$(UNIQUE_DIR)&sha1=$$(sha256sum $(RELEASE_BASE)/$(SERIAL)/$(UNIQUE_DIR)/user1.ota.bin | awk '{print $$1}')&sha2=$$(sha256sum $(RELEASE_BASE)/$(SERIAL)/$(UNIQUE_DIR)/user2.ota.bin | awk '{print $$1}')"
	@echo "Firmware VERSION macro set to: $(GIT_VERSION)"
	@echo "--------------------------------------------------------------------------------"

webpages.espfs: html/ html/wifi/ mkespfsimage/mkespfsimage
	$(Q) cd html; find | ../mkespfsimage/mkespfsimage > ../webpages.espfs; cd ..
	$(Q) if [ $$(stat -c '%s' webpages.espfs) -gt $$(( 0x2E000 )) ]; then echo "webpages.espfs too big!"; false; fi

mkespfsimage/mkespfsimage: mkespfsimage/
	$(Q) make -C mkespfsimage

size:
	$(Q) $(SIZE) -A -t -d $(APP_AR) | tee $(BUILD_BASE)/../app_app.size
	$(Q) $(SIZE) -B -t -d $(APP_AR) | tee -a $(BUILD_BASE)/../app_app.size

objdump:
	test -s $(TARGET_OUT_SLOT0) || echo "Need to make all first" && exit
	$(OBJDUMP) -f -s -d --source $(TARGET_OUT_SLOT0) > $(TARGET).S

rebuild: clean all

clean:
	$(Q) rm -f app_app.size
	$(Q) rm -f $(TARGET).S
	$(Q) rm -rf build build_ota
	$(Q) rm -f firmware/user*.bin firmware_ota/user*.bin
	$(Q) rm -f $(TARGET_OUT_SLOT0) $(TARGET_OUT_SLOT1)
	$(Q) rm -f $(APP_AR)
	$(Q) rm -f webpages.espfs

foo:
	@echo $(GIT_LWIP_VERSION)

$(foreach bdir,$(BUILD_DIR),$(eval $(call compile-objects,$(bdir))))
