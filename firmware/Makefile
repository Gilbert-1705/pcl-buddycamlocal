# pcl-buddycamlocal firmware
#
#   make          fetch the SDK subset (first time) and build camd
#   make test     host tests (no camera, no SDK needed)
#   make sdcard   camd + boot script + example settings in out/sdcard/
#   make clean    remove build output (keeps the SDK)
#
# SDK=/path/to/luckfox-pico uses an existing checkout of the pinned commit.

VERSION  ?= $(shell cat ../VERSION 2>/dev/null || echo dev)
SDK_COMMIT := 824b817f889c2cbff1d48fcdb18ab494a68f69d1
SDK      ?= .sdk
DEPS     ?= .deps
BUILD    := build
OUT      := out/sdcard

TC       := $(SDK)/tools/linux/toolchain/arm-rockchip830-linux-uclibcgnueabihf
CROSS    := $(TC)/bin/arm-rockchip830-linux-uclibcgnueabihf-
ROCKIT   := $(SDK)/media/rockit/rockit
AIQ      := $(SDK)/media/isp/release_camera_engine_rkaiq_rv1106_arm-rockchip830-linux-uclibcgnueabihf
AIQ_INC  := $(AIQ)/include/rkaiq

WARN     := -Wall -Wextra -Wformat=2 -Wshadow -Wno-unused-parameter
CFLAGS   := -O2 -std=gnu11 $(WARN) -fstack-protector-strong -D_FORTIFY_SOURCE=2 \
	-DBCL_VERSION='"$(VERSION)"'
ARMFLAGS := -march=armv7-a -mfpu=neon -mfloat-abi=hard -ffunction-sections -fdata-sections \
	-DISP_HW_V32 -I$(ROCKIT)/mpi/sdk/include \
	-I$(AIQ_INC) -I$(AIQ_INC)/uAPI2 -I$(AIQ_INC)/common -I$(AIQ_INC)/xcore \
	-I$(AIQ_INC)/algos -I$(AIQ_INC)/iq_parser -I$(AIQ_INC)/iq_parser_v2
# Link against the SDK's libraries, run with the camera's own (/oem/usr/lib).
LDFLAGS  := -Wl,--gc-sections -Wl,--allow-shlib-undefined -Wl,-z,relro -Wl,-z,now \
	-Wl,-rpath,/oem/usr/lib:/usr/lib -L$(ROCKIT)/lib/lib32 -L$(AIQ)/lib
LDLIBS   := -lrockit -lrkaiq -lpthread

SRCS     := src/main.c src/log.c src/config.c src/http.c src/picture.c src/camera.c src/server.c src/board.c \
	src/json.c src/overlay.c src/tls.c src/pcl.c src/update.c src/update_parse.c src/clock.c src/video.c src/rtsp.c src/rtsp_server.c
HDRS     := $(wildcard src/*.h) src/third_party/bcl_mbedtls_config.h
CAMD     := $(BUILD)/camd

# Mbed TLS and jsmn, pinned in scripts/fetch-deps.sh, built in statically.
MBEDTLS  := $(DEPS)/mbedtls
DEPFLAGS := -I$(MBEDTLS)/include -Isrc/third_party -I$(DEPS)/jsmn \
	-DMBEDTLS_CONFIG_FILE='"bcl_mbedtls_config.h"'
MBED_ARM  := $(BUILD)/arm/libmbedtls.a

.PHONY: all camd test sdcard clean print-sdk-commit check-conf deps pcl-host

all: camd
camd: $(CAMD)

$(SDK)/.commit:
	scripts/fetch-sdk.sh $(SDK) $(SDK_COMMIT)

deps $(DEPS)/mbedtls/.commit $(DEPS)/jsmn/.commit:
	scripts/fetch-deps.sh $(DEPS)

# The library once per target; the third-party code is built as it comes,
# without our warning flags.
$(MBED_ARM): src/third_party/bcl_mbedtls_config.h | $(SDK)/.commit $(DEPS)/mbedtls/.commit
	@rm -rf $(BUILD)/arm/mbedtls && mkdir -p $(BUILD)/arm/mbedtls
	@echo "  mbedtls (arm)"
	@cd $(BUILD)/arm/mbedtls && for f in $(abspath $(MBEDTLS))/library/*.c; do \
		$(abspath $(CROSS))gcc -O2 -march=armv7-a -mfpu=neon -mfloat-abi=hard -ffunction-sections \
		-fdata-sections -fstack-protector-strong -D_FORTIFY_SOURCE=2 \
		$(patsubst -I%,-I$(abspath .)/%,$(filter -I%,$(DEPFLAGS))) $(filter -D%,$(DEPFLAGS)) \
		-c $$f || exit 1; done
	$(CROSS)ar rcs $@ $(BUILD)/arm/mbedtls/*.o

$(CAMD): $(SRCS) $(HDRS) $(MBED_ARM) | $(SDK)/.commit $(DEPS)/jsmn/.commit
	@mkdir -p $(BUILD)
	@test "$$(cat $(SDK)/.commit)" = "$(SDK_COMMIT)" || { echo "SDK is not at $(SDK_COMMIT)"; exit 1; }
	$(CROSS)gcc $(CFLAGS) $(ARMFLAGS) $(DEPFLAGS) -o $@ $(SRCS) $(MBED_ARM) $(LDFLAGS) $(LDLIBS)
	$(CROSS)strip $@

MBED_HOST := $(BUILD)/host/libmbedtls.a
RTSP_SRCS := src/rtsp_server.c src/rtsp.c src/video.c src/picture.c src/http.c src/config.c src/log.c

# Host tests: parser, authentication, picture sharing, video. Built with the host
# compiler and sanitizers; no camera code is involved.
TEST_SRCS := tests/test_main.c src/log.c src/config.c src/http.c src/picture.c src/json.c src/overlay.c src/pcl.c \
	src/update_parse.c src/clock.c src/video.c src/rtsp.c
test: $(MBED_HOST) | $(DEPS)/jsmn/.commit
	@mkdir -p $(BUILD)
	$(CC) -O1 -g -std=gnu11 $(WARN) -fsanitize=address,undefined -fno-omit-frame-pointer \
		-DPCL_HOST_TEST $(DEPFLAGS) -Isrc -o $(BUILD)/tests $(TEST_SRCS) $(MBED_HOST) -lpthread
	$(BUILD)/tests
	$(CC) -O1 -g -std=gnu11 $(WARN) -fsanitize=address,undefined -fno-omit-frame-pointer \
		-Isrc -o $(BUILD)/server_main tests/server_main.c src/server.c src/log.c src/config.c src/http.c \
		src/picture.c -lpthread
	tests/server.sh $(BUILD)/server_main
	$(CC) -O1 -g -std=gnu11 $(WARN) -fsanitize=address,undefined -fno-omit-frame-pointer \
		$(DEPFLAGS) -Isrc -o $(BUILD)/rtsp_main tests/rtsp_main.c $(RTSP_SRCS) $(MBED_HOST) -lpthread
	tests/rtsp.sh $(BUILD)/rtsp_main
	tests/bootscript.sh

sdcard: $(CAMD)
	rm -rf $(OUT)
	mkdir -p $(OUT)/buddycam/bin
	cp sdcard/lp_app.sh $(OUT)/lp_app.sh
	cp sdcard/camera.conf.example $(OUT)/camera.conf.example
	cp $(CAMD) $(OUT)/buddycam/bin/camd
	mkdir -p $(OUT)/buddycam/licenses
	cp $(MBEDTLS)/LICENSE $(OUT)/buddycam/licenses/mbedtls-LICENSE.txt
	cp $(DEPS)/jsmn/LICENSE $(OUT)/buddycam/licenses/jsmn-LICENSE.txt
	cp ../LICENSE $(OUT)/buddycam/licenses/pcl-buddycamlocal-LICENSE.txt
	echo "$(VERSION)" > $(OUT)/buddycam/VERSION
	@# UPDATE_PUB=<file>: the release key; without it the camera takes no updates.
	if [ -n "$(UPDATE_PUB)" ]; then cp "$(UPDATE_PUB)" $(OUT)/buddycam/update.pub; fi
	cd $(OUT) && find . -type f ! -name SHA256SUMS | sort | xargs sha256sum > SHA256SUMS

# The Connect Local client on the host, for tests/pcl-e2e.sh (needs a
# Connect Local with the extension; see that script).
$(MBED_HOST): src/third_party/bcl_mbedtls_config.h | $(DEPS)/mbedtls/.commit
	@rm -rf $(BUILD)/host/mbedtls && mkdir -p $(BUILD)/host/mbedtls
	@echo "  mbedtls (host)"
	@cd $(BUILD)/host/mbedtls && for f in $(abspath $(MBEDTLS))/library/*.c; do \
		$(CC) -O1 -g $(patsubst -I%,-I$(abspath .)/%,$(filter -I%,$(DEPFLAGS))) $(filter -D%,$(DEPFLAGS)) \
		-c $$f || exit 1; done
	ar rcs $@ $(BUILD)/host/mbedtls/*.o

pcl-host: $(MBED_HOST) | $(DEPS)/jsmn/.commit
	$(CC) -O1 -g -std=gnu11 $(WARN) -fsanitize=address,undefined -fno-omit-frame-pointer $(DEPFLAGS) -Isrc \
		-o $(BUILD)/pcl_main tests/pcl_main.c src/pcl.c src/tls.c src/json.c src/config.c src/log.c src/update.c \
		src/update_parse.c src/clock.c $(MBED_HOST) -lpthread

# check-conf FILE=camera.conf: camd's parser on a settings file
check-conf:
	@mkdir -p $(BUILD)
	$(CC) -O1 -std=gnu11 $(WARN) -Isrc -o $(BUILD)/check_conf tests/check_conf.c src/log.c src/config.c
	$(BUILD)/check_conf $(FILE)

print-sdk-commit:
	@echo $(SDK_COMMIT)

clean:
	rm -rf $(BUILD) out
