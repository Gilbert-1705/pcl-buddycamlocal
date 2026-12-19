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

SRCS     := src/main.c src/log.c src/config.c src/http.c src/picture.c src/camera.c src/server.c src/board.c
HDRS     := $(wildcard src/*.h)
CAMD     := $(BUILD)/camd

.PHONY: all camd test sdcard clean print-sdk-commit check-conf

all: camd
camd: $(CAMD)

$(SDK)/.commit:
	scripts/fetch-sdk.sh $(SDK) $(SDK_COMMIT)

$(CAMD): $(SRCS) $(HDRS) | $(SDK)/.commit
	@mkdir -p $(BUILD)
	@test "$$(cat $(SDK)/.commit)" = "$(SDK_COMMIT)" || { echo "SDK is not at $(SDK_COMMIT)"; exit 1; }
	$(CROSS)gcc $(CFLAGS) $(ARMFLAGS) -o $@ $(SRCS) $(LDFLAGS) $(LDLIBS)
	$(CROSS)strip $@

# Host tests: parser, authentication, picture sharing. Built with the host
# compiler and sanitizers; no camera code is involved.
TEST_SRCS := tests/test_main.c src/log.c src/config.c src/http.c src/picture.c
test:
	@mkdir -p $(BUILD)
	$(CC) -O1 -g -std=gnu11 $(WARN) -fsanitize=address,undefined -fno-omit-frame-pointer \
		-Isrc -o $(BUILD)/tests $(TEST_SRCS) -lpthread
	$(BUILD)/tests
	$(CC) -O1 -g -std=gnu11 $(WARN) -fsanitize=address,undefined -fno-omit-frame-pointer \
		-Isrc -o $(BUILD)/server_main tests/server_main.c src/server.c src/log.c src/config.c src/http.c \
		src/picture.c -lpthread
	tests/server.sh $(BUILD)/server_main
	tests/bootscript.sh

sdcard: $(CAMD)
	rm -rf $(OUT)
	mkdir -p $(OUT)/buddycam/bin
	cp sdcard/lp_app.sh $(OUT)/lp_app.sh
	cp sdcard/camera.conf.example $(OUT)/camera.conf.example
	cp $(CAMD) $(OUT)/buddycam/bin/camd
	echo "$(VERSION)" > $(OUT)/buddycam/VERSION
	cd $(OUT) && find . -type f ! -name SHA256SUMS | sort | xargs sha256sum > SHA256SUMS

# check-conf FILE=camera.conf: camd's parser on a settings file
check-conf:
	@mkdir -p $(BUILD)
	$(CC) -O1 -std=gnu11 $(WARN) -Isrc -o $(BUILD)/check_conf tests/check_conf.c src/log.c src/config.c
	$(BUILD)/check_conf $(FILE)

print-sdk-commit:
	@echo $(SDK_COMMIT)

clean:
	rm -rf $(BUILD) out
