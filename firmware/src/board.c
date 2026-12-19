/* Board details of the camera: green status LED, IR LEDs, IR-cut filter.
 *
 * Pin numbers and the IR-cut driver protocol are documented in
 * docs/hardware.md, with where they come from. The IR-cut filter is a
 * bistable coil on a TMI8150B motor driver behind /dev/spidev0.0: a short
 * pulse in one direction moves it in front of the sensor (day), the other
 * direction moves it away (night). */
#include "board.h"

#include <fcntl.h>
#include <linux/spi/spidev.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "log.h"

enum {
	GPIO_IRCUT_ENABLE = 54,
	GPIO_IR_LED = 55,
	GPIO_STATUS_LED = 56,
	SPI_SPEED_HZ = 1000000,  /* the driver garbles data at the 50 MHz default */
	REG_CHIP_ID = 0x00,
	CHIP_ID = 0x81,
	REG_GLOBAL = 0x02,
	GLOBAL_ENABLE = 0x08,
	REG_COIL = 0x11,
	COIL_ON = 0x80,
	COIL_REVERSE = 0x08,     /* filter in front of the sensor */
	PULSE_MS = 200,
};

static int write_file(const char *path, const char *value)
{
	int fd = open(path, O_WRONLY | O_CLOEXEC);
	ssize_t n;

	if (fd < 0)
		return -1;
	n = write(fd, value, strlen(value));
	close(fd);
	return n == (ssize_t)strlen(value) ? 0 : -1;
}

static int gpio_set(int pin, int value)
{
	char path[64], num[8];
	struct stat sb;

	snprintf(path, sizeof(path), "/sys/class/gpio/gpio%d", pin);
	if (stat(path, &sb)) {
		snprintf(num, sizeof(num), "%d", pin);
		write_file("/sys/class/gpio/export", num);
	}
	snprintf(path, sizeof(path), "/sys/class/gpio/gpio%d/direction", pin);
	if (write_file(path, value ? "high" : "low"))
		return -1;
	return 0;
}

static int spi_xfer(int fd, unsigned char a, unsigned char b, unsigned char *rx)
{
	unsigned char tx[2] = { a, b }, in[2] = { 0, 0 };
	struct spi_ioc_transfer t;

	memset(&t, 0, sizeof(t));
	t.tx_buf = (unsigned long)tx;
	t.rx_buf = (unsigned long)in;
	t.len = 2;
	t.speed_hz = SPI_SPEED_HZ;
	t.bits_per_word = 8;
	if (ioctl(fd, SPI_IOC_MESSAGE(1), &t) < 0)
		return -1;
	if (rx)
		*rx = in[1];
	return 0;
}

static int reg_write(int fd, unsigned char reg, unsigned char val)
{
	return spi_xfer(fd, (unsigned char)(0x80 | reg), val, NULL);
}

static int reg_read(int fd, unsigned char reg, unsigned char *val)
{
	return spi_xfer(fd, reg, 0, val);
}

int board_ircut_day(void)
{
	unsigned char mode = SPI_MODE_0, id = 0, global = 0;
	int fd, ok = -1;

	if (gpio_set(GPIO_IRCUT_ENABLE, 1)) {
		ERR("ircut: enable pin");
		return -1;
	}
	if ((fd = open("/dev/spidev0.0", O_RDWR | O_CLOEXEC)) < 0) {
		ERR("ircut: no SPI device");
		return -1;
	}
	if (ioctl(fd, SPI_IOC_WR_MODE, &mode) < 0 || reg_read(fd, REG_CHIP_ID, &id) || id != CHIP_ID) {
		ERR("ircut: driver not found (id 0x%02x)", id);
		close(fd);
		return -1;
	}
	/* outputs are disabled after power-up */
	if (reg_read(fd, REG_GLOBAL, &global) || reg_write(fd, REG_GLOBAL, global | GLOBAL_ENABLE))
		goto out;
	if (reg_write(fd, REG_COIL, COIL_ON | COIL_REVERSE))
		goto out;
	usleep(PULSE_MS * 1000);
	ok = reg_write(fd, REG_COIL, 0);
	if (!ok)
		LOG("ircut: filter in front (day)");
out:
	if (ok)
		ERR("ircut: SPI transfer failed");
	close(fd);
	return ok;
}

void board_ir_leds(int on)
{
	if (gpio_set(GPIO_IR_LED, on))
		ERR("ir leds: pin");
}

void board_status_led(int on)
{
	gpio_set(GPIO_STATUS_LED, on);
}
