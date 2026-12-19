#ifndef BCL_BOARD_H
#define BCL_BOARD_H

/* Move the IR-cut filter in front of the sensor (true colours by day). */
int board_ircut_day(void);
void board_ir_leds(int on);
void board_status_led(int on);

#endif
