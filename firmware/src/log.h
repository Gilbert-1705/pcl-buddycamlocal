/* Logging to stdout/stderr; the boot script appends both to the log file on
 * the SD card and caps its size. Never log secrets (passwords, tokens). */
#ifndef BCL_LOG_H
#define BCL_LOG_H

#include <stdio.h>

const char *log_clock(void);

#define LOG(fmt, ...) fprintf(stdout, "%s camd: " fmt "\n", log_clock(), ##__VA_ARGS__)
#define ERR(fmt, ...) fprintf(stderr, "%s camd: error: " fmt "\n", log_clock(), ##__VA_ARGS__)

#endif
